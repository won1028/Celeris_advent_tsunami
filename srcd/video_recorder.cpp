#define NOMINMAX
#include "video_recorder.hpp"
#include "video_timing.hpp"
#include <d3d10.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mftransform.h>
#include <mferror.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "ole32.lib")

namespace {
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
constexpr unsigned RingSize = 3;

void check(HRESULT hr, const char* operation)
{
    if (FAILED(hr)) {
        std::ostringstream message;
        message << operation << " (HRESULT 0x" << std::hex << static_cast<unsigned long>(hr) << ")";
        throw std::runtime_error(message.str());
    }
}

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

class ComApartment {
public:
    ComApartment() { check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"Cannot initialize encoder COM"); }
    ~ComApartment() { CoUninitialize(); }
};
class MediaFoundation {
public:
    MediaFoundation() { check(MFStartup(MF_VERSION),"Cannot start Media Foundation"); }
    ~MediaFoundation() { MFShutdown(); }
};

struct Size { UINT width, height; };

// NV12 requires even dimensions. A selected resolution bounds the original
// map viewport within a 16:9 box, without stretching or upscaling. Zero
// keeps the actual viewport size. The MP4 retains its initial frame size.
Size videoSize(UINT width, UINT height, unsigned resolution)
{
    const double scale = resolution ?
        std::min(1.0,std::min((16.0*resolution/9.0)/width,double(resolution)/height)) : 1.0;
    return {std::max(2u,UINT(std::lround(width*scale))&~1u),std::max(2u,UINT(std::lround(height*scale))&~1u)};
}

// Fit changed viewport sizes into the initial MP4 dimensions without stretch.
RECT fitRect(Size input, Size output)
{
    const double scale = std::min(double(output.width)/input.width,double(output.height)/input.height);
    const LONG w=LONG(std::min(output.width,std::max(2u,UINT(input.width*scale)&~1u)));
    const LONG h=LONG(std::min(output.height,std::max(2u,UINT(input.height*scale)&~1u)));
    const LONG x=(LONG(output.width)-w)/2, y=(LONG(output.height)-h)/2;
    return {x,y,x+w,y+h};
}

LONGLONG frameStamp(std::uint64_t frame, unsigned fps)
{
    return VideoTiming::timestamp(frame,fps);
}

std::wstring widePath(const std::string& path)
{
    const int count = MultiByteToWideChar(CP_ACP,0,path.c_str(),-1,nullptr,0);
    require(count>0,"Invalid video output path");
    std::wstring name(size_t(count),L'\0');
    require(MultiByteToWideChar(CP_ACP,0,path.c_str(),-1,&name[0],count)!=0,
            "Cannot convert video output path");
    name.resize(size_t(count-1));
    // Media Foundation accepts absolute local file paths. Normalize the
    // project's mixed path separators before opening its byte stream.
    const DWORD needed=GetFullPathNameW(name.c_str(),0,nullptr,nullptr);
    require(needed>0,"Cannot resolve video output path");
    std::wstring absolute(size_t(needed),L'\0');
    const DWORD length=GetFullPathNameW(name.c_str(),needed,&absolute[0],nullptr);
    require(length>0 && length<needed,"Cannot resolve video output path");
    absolute.resize(length);
    return absolute;
}

// Create only the configured capture directory and its missing parents.
void ensureDirectory(const std::string& directory)
{
    if (directory.empty()) return;
    DWORD attrs=GetFileAttributesA(directory.c_str());
    if (attrs!=INVALID_FILE_ATTRIBUTES) {
        require((attrs&FILE_ATTRIBUTE_DIRECTORY)!=0,"Video output path is not a directory");
        return;
    }
    const auto slash=directory.find_last_of("/\\");
    if (slash!=std::string::npos && slash>0) ensureDirectory(directory.substr(0,slash));
    if (!CreateDirectoryA(directory.c_str(),nullptr)) {
        attrs=GetFileAttributesA(directory.c_str());
        require(attrs!=INVALID_FILE_ATTRIBUTES && (attrs&FILE_ATTRIBUTE_DIRECTORY)!=0,
                "Cannot create video output directory");
    }
}
// Persist errors after the simulation window (and its Capture tab) closes.
// This log is best-effort and must never prevent a simulation or recording.
void appendVideoLog(const std::string& directory,const std::string& message) noexcept
{
    try {
        ensureDirectory(directory);
        std::ofstream log(directory+"/video_status.log",std::ios::app);
        SYSTEMTIME now={};
        GetLocalTime(&now);
        log<<std::setfill('0')<<std::setw(4)<<now.wYear<<'-'
           <<std::setw(2)<<now.wMonth<<'-'<<std::setw(2)<<now.wDay<<' '
           <<std::setw(2)<<now.wHour<<':'<<std::setw(2)<<now.wMinute<<':'
           <<std::setw(2)<<now.wSecond<<"  "<<message<<'\n';
    } catch (...) {}
}

// Create a writable Media Foundation stream directly, without reopening an
// empty Win32 placeholder. Atomically reserve each name and never overwrite
// an earlier recording.
std::string reserveVideo(const std::string& directory,ComPtr<IMFByteStream>& stream)
{
    ensureDirectory(directory);
    for (unsigned i=0;;++i) {
        const std::string path=directory+"/video"+(i ? "("+std::to_string(i)+")" : "")+".mp4";
        if (GetFileAttributesA(path.c_str())!=INVALID_FILE_ATTRIBUTES) continue;
        const auto name=widePath(path);
        const HRESULT hr=MFCreateFile(MF_ACCESSMODE_READWRITE,MF_OPENMODE_FAIL_IF_EXIST,MF_FILEFLAGS_NONE,
                                      name.c_str(),stream.ReleaseAndGetAddressOf());
        if (SUCCEEDED(hr)) return path;
        if (hr==HRESULT_FROM_WIN32(ERROR_FILE_EXISTS) || hr==HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS))
            continue;
        check(hr,("Cannot create video file: "+path).c_str());
    }
}

bool sameAdapter(const LUID& a,const LUID& b)
{
    return a.LowPart==b.LowPart && a.HighPart==b.HighPart;
}

LUID adapterLuid(ID3D11Device* device)
{
    ComPtr<IDXGIDevice> dxgi;
    check(device->QueryInterface(IID_PPV_ARGS(dxgi.GetAddressOf())),"Cannot query rendering GPU");
    ComPtr<IDXGIAdapter> adapter;
    check(dxgi->GetAdapter(adapter.GetAddressOf()),"Cannot find rendering adapter");
    DXGI_ADAPTER_DESC desc={};
    check(adapter->GetDesc(&desc),"Cannot identify rendering GPU");
    return desc.AdapterLuid;
}

ComPtr<IDXGIAdapter1> findAdapter(const LUID& luid)
{
    ComPtr<IDXGIFactory1> factory;
    check(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())),"Cannot enumerate video adapters");
    for (UINT i=0;;++i) {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT hr=factory->EnumAdapters1(i,adapter.GetAddressOf());
        if (hr==DXGI_ERROR_NOT_FOUND) break;
        check(hr,"Cannot enumerate video adapter");
        DXGI_ADAPTER_DESC1 desc={};
        check(adapter->GetDesc1(&desc),"Cannot inspect video adapter");
        if (sameAdapter(luid,desc.AdapterLuid) && !(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE))
            return adapter;
    }
    throw std::runtime_error("Rendering GPU does not expose a hardware video adapter");
}

std::wstring hardwareUrl(IMFAttributes* attributes)
{
    WCHAR* value=nullptr;
    UINT32 length=0;
    if (FAILED(attributes->GetAllocatedString(MFT_ENUM_HARDWARE_URL_Attribute,&value,&length)))
        return {};
    std::unique_ptr<WCHAR,decltype(&CoTaskMemFree)> owned(value,&CoTaskMemFree);
    return std::wstring(value,length);
}

std::vector<std::wstring> hardwareH264(const LUID& luid)
{
    ComPtr<IMFAttributes> attributes;
    check(MFCreateAttributes(attributes.GetAddressOf(),1),"Cannot create encoder search attributes");
    check(attributes->SetBlob(MFT_ENUM_ADAPTER_LUID,reinterpret_cast<const UINT8*>(&luid),sizeof luid),
          "Cannot select the rendering GPU for video encoding");
    MFT_REGISTER_TYPE_INFO output={MFMediaType_Video,MFVideoFormat_H264};
    IMFActivate** activates=nullptr;
    UINT32 count=0;
    const HRESULT hr=MFTEnum2(MFT_CATEGORY_VIDEO_ENCODER,MFT_ENUM_FLAG_HARDWARE|MFT_ENUM_FLAG_SORTANDFILTER,
                              nullptr,&output,attributes.Get(),&activates,&count);
    std::vector<std::wstring> urls;
    try {
        check(hr,"Cannot enumerate hardware H.264 encoders");
        for (UINT32 i=0;i<count;++i) {
            auto url=hardwareUrl(activates[i]);
            if (!url.empty()) urls.push_back(std::move(url));
        }
    } catch (...) {
        for (UINT32 i=0;i<count;++i) activates[i]->Release();
        CoTaskMemFree(activates);
        throw;
    }
    for (UINT32 i=0;i<count;++i) activates[i]->Release();
    CoTaskMemFree(activates);
    require(!urls.empty(),"No hardware H.264 Media Foundation encoder on the rendering GPU");
    return urls;
}

// Enabling hardware MFTs alone still allows a software fallback. Inspect
// the selected transform and match its hardware device URL to the list from
// MFTEnum2 on our adapter. This also works without the Windows 11 25H2-only
// MF_READWRITE_USE_ONLY_HARDWARE_TRANSFORMS setting.
void confirmHardwareEncoder(IMFSinkWriter* writer,DWORD stream,const std::vector<std::wstring>& urls)
{
    ComPtr<IMFSinkWriterEx> extended;
    check(writer->QueryInterface(IID_PPV_ARGS(extended.GetAddressOf())),"Cannot inspect the selected H.264 encoder");
    for (DWORD i=0;;++i) {
        GUID category={};
        ComPtr<IMFTransform> transform;
        if (FAILED(extended->GetTransformForStream(stream,i,&category,transform.GetAddressOf()))) break;
        if (category!=MFT_CATEGORY_VIDEO_ENCODER) continue;
        ComPtr<IMFAttributes> attributes;
        check(transform->GetAttributes(attributes.GetAddressOf()),"Cannot identify the H.264 encoder");
        const auto url=hardwareUrl(attributes.Get());
        require(!url.empty() && std::find(urls.begin(),urls.end(),url)!=urls.end(),
                "Selected H.264 encoder is not verified hardware on the rendering GPU");
        return;
    }
    throw std::runtime_error("Cannot verify hardware H.264 encoding");
}

// All worker-side D3D interfaces live on a separate, multithread-protected
// device on the same adapter; the solver's SINGLETHREADED device is untouched.
class Encoder {
public:
    Encoder(const LUID& luid,Size size,unsigned rate,std::uint32_t requestedBitrate,const std::string& directory)
        : output(size),fps(rate)
    {
        const auto hardware=hardwareH264(luid);
        appendVideoLog(directory,"Found "+std::to_string(hardware.size())+" hardware H.264 encoder(s) on the rendering adapter");
        auto adapter=findAdapter(luid);
        D3D_FEATURE_LEVEL feature={};
        check(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,
                                D3D11_CREATE_DEVICE_BGRA_SUPPORT|D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
                                nullptr,0,D3D11_SDK_VERSION,device.GetAddressOf(),&feature,context.GetAddressOf()),
              "Cannot create hardware video device");
        ComPtr<ID3D10Multithread> protection;
        if (FAILED(context.As(&protection)))
            check(device.As(&protection),"Cannot enable video-device multithread protection");
        protection->SetMultithreadProtected(TRUE);
        check(device.As(&videoDevice),"GPU does not expose a D3D11 video processor");
        check(context.As(&videoContext),"GPU does not expose a D3D11 video context");

        UINT resetToken=0;
        check(MFCreateDXGIDeviceManager(&resetToken,manager.GetAddressOf()),"Cannot create DXGI device manager");
        check(manager->ResetDevice(device.Get(),resetToken),"Cannot attach video device to Media Foundation");
        ComPtr<IMFAttributes> attributes;
        check(MFCreateAttributes(attributes.GetAddressOf(),4),"Cannot create sink writer attributes");
        check(attributes->SetUnknown(MF_SINK_WRITER_D3D_MANAGER,manager.Get()),"Cannot attach video device");
        check(attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS,TRUE),"Cannot enable hardware encoders");
        // MF_READWRITE_DISABLE_CONVERTERS must NOT be set together with
        // MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS (E_INVALIDARG). Only verify
        // the selected encoder after negotiation; do not forbid this WMF
        // pipeline setting. The application still supplies GPU NV12 frames.
        check(attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE,MFTranscodeContainerType_MPEG4),
              "Cannot select the MP4 container");
        // Keep SinkWriter's throttling on this worker, never on the solver.

        ComPtr<IMFMediaType> h264, nv12;
        check(MFCreateMediaType(h264.GetAddressOf()),"Cannot create H.264 media type");
        mediaType(h264.Get(),MFVideoFormat_H264);
        // Keep the previous 2–16 Mbps automatic range only when no explicit
        // bitrate was requested. A manual value is already validated in bps.
        const UINT32 bitrate=requestedBitrate ? requestedBitrate :
            UINT32(std::min(16000000ull,std::max(2000000ull,
                static_cast<unsigned long long>(output.width)*output.height*fps/8)));
        check(h264->SetUINT32(MF_MT_AVG_BITRATE,bitrate),"Cannot set H.264 bitrate");
        check(MFCreateMediaType(nv12.GetAddressOf()),"Cannot create NV12 media type");
        mediaType(nv12.Get(),MFVideoFormat_NV12);

        // A bounded pool owns NV12 samples until the encoder releases them.
        // It prevents overwriting textures retained asynchronously by the MFT.
        check(MFCreateVideoSampleAllocatorEx(IID_PPV_ARGS(allocator.GetAddressOf())),
              "Cannot create GPU sample allocator");
        check(allocator->SetDirectXManager(manager.Get()),"Cannot bind GPU sample pool");
        ComPtr<IMFAttributes> allocation;
        check(MFCreateAttributes(allocation.GetAddressOf(),2),"Cannot create sample pool attributes");
        check(allocation->SetUINT32(MF_SA_D3D11_USAGE,D3D11_USAGE_DEFAULT),"Cannot set GPU sample usage");
        check(allocation->SetUINT32(MF_SA_D3D11_BINDFLAGS,D3D11_BIND_RENDER_TARGET),"Cannot set GPU sample bind flags");
        check(allocator->InitializeSampleAllocatorEx(6,12,allocation.Get(),nv12.Get()),"Cannot allocate NV12 GPU samples");

        path=reserveVideo(directory,fileStream);
        try {
            appendVideoLog(directory,"Opening MP4: "+path+" ("+std::to_string(output.width)+"x"+
                std::to_string(output.height)+", "+std::to_string(fps)+" fps, target bitrate "+
                std::to_string(bitrate)+" bps"+(requestedBitrate ? " manual)" : " auto)"));
            check(MFCreateSinkWriterFromURL(nullptr,fileStream.Get(),attributes.Get(),writer.GetAddressOf()),
                  "Cannot create MP4 sink writer");
            check(writer->AddStream(h264.Get(),&stream),"Cannot add H.264 video stream");
            check(writer->SetInputMediaType(stream,nv12.Get(),nullptr),"Hardware H.264 encoder rejected NV12");
            check(writer->BeginWriting(),"Cannot start hardware H.264 encoding");
            confirmHardwareEncoder(writer.Get(),stream,hardware);
            appendVideoLog(directory,"Hardware encoder verified; MP4 sink writer started");
        } catch (...) {
            closeFile();
            DeleteFileA(path.c_str());
            throw;
        }
    }

    ~Encoder()
    {
        // Normal completion explicitly finalizes. On failure try to preserve
        // a playable partial video; remove empty/incomplete files instead.
        if (writer) {
            const HRESULT hr=writer->Finalize();
            closeFile();
            if (FAILED(hr) || !written) DeleteFileA(path.c_str());
        }
    }

    const std::string& filename() const { return path; }
    ID3D11Device* getDevice() const { return device.Get(); }

    void setSource(Size source,DXGI_FORMAT format)
    {
        if (processor && source.width==input.width && source.height==input.height && format==inputFormat)
            return;
        input=source; inputFormat=format;
        processor.Reset(); enumerator.Reset();
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc={};
        desc.InputFrameFormat=D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        desc.InputFrameRate.Numerator=fps; desc.InputFrameRate.Denominator=1;
        desc.InputWidth=input.width; desc.InputHeight=input.height;
        desc.OutputFrameRate=desc.InputFrameRate;
        desc.OutputWidth=output.width; desc.OutputHeight=output.height;
        desc.Usage=D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        check(videoDevice->CreateVideoProcessorEnumerator(&desc,enumerator.GetAddressOf()),"Cannot create video processor");
        UINT support=0;
        check(enumerator->CheckVideoProcessorFormat(format,&support),"Cannot check RGB video format");
        require((support&D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT)!=0,"Video processor does not accept screen RGB");
        check(enumerator->CheckVideoProcessorFormat(DXGI_FORMAT_NV12,&support),"Cannot check NV12 video format");
        require((support&D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT)!=0,"Video processor does not output NV12");
        check(videoDevice->CreateVideoProcessor(enumerator.Get(),0,processor.GetAddressOf()),"Cannot create RGB to NV12 processor");

        const RECT src={0,0,LONG(input.width),LONG(input.height)};
        const RECT target={0,0,LONG(output.width),LONG(output.height)};
        const RECT dest=fitRect(input,output);
        videoContext->VideoProcessorSetStreamFrameFormat(processor.Get(),0,D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        videoContext->VideoProcessorSetStreamAutoProcessingMode(processor.Get(),0,FALSE);
        videoContext->VideoProcessorSetStreamSourceRect(processor.Get(),0,TRUE,&src);
        videoContext->VideoProcessorSetStreamDestRect(processor.Get(),0,TRUE,&dest);
        videoContext->VideoProcessorSetOutputTargetRect(processor.Get(),TRUE,&target);
        D3D11_VIDEO_COLOR black={};
        black.RGBA.A=1.0f;
        videoContext->VideoProcessorSetOutputBackgroundColor(processor.Get(),FALSE,&black);
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb={}, yuv={};
        yuv.YCbCr_Matrix=1;
        yuv.Nominal_Range=D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        videoContext->VideoProcessorSetStreamColorSpace(processor.Get(),0,&rgb);
        videoContext->VideoProcessorSetOutputColorSpace(processor.Get(),&yuv);
    }

    ComPtr<ID3D11VideoProcessorInputView> inputView(ID3D11Texture2D* texture)
    {
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC desc={};
        desc.ViewDimension=D3D11_VPIV_DIMENSION_TEXTURE2D;
        ComPtr<ID3D11VideoProcessorInputView> view;
        check(videoDevice->CreateVideoProcessorInputView(texture,enumerator.Get(),&desc,view.GetAddressOf()),
              "Cannot open shared screen texture as video input");
        return view;
    }

    // Convert entirely in GPU memory. Null means sample pool exhausted.
    ComPtr<IMFSample> convert(ID3D11VideoProcessorInputView* source)
    {
        ComPtr<IMFSample> sample;
        const HRESULT hr=allocator->AllocateSample(sample.GetAddressOf());
        if (hr==MF_E_SAMPLEALLOCATOR_EMPTY) return {};
        check(hr,"Cannot acquire NV12 sample");
        ComPtr<IMFMediaBuffer> buffer;
        check(sample->GetBufferByIndex(0,buffer.GetAddressOf()),"Cannot get NV12 sample buffer");
        ComPtr<IMFDXGIBuffer> dxgi;
        check(buffer.As(&dxgi),"Video sample allocator returned a non-GPU buffer");
        ComPtr<ID3D11Texture2D> texture;
        check(dxgi->GetResource(IID_PPV_ARGS(texture.GetAddressOf())),"Cannot get NV12 texture");
        UINT subresource=0;
        check(dxgi->GetSubresourceIndex(&subresource),"Cannot get NV12 subresource");
        D3D11_TEXTURE2D_DESC td={};
        texture->GetDesc(&td);
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC v={};
        if (td.ArraySize==1) {
            v.ViewDimension=D3D11_VPOV_DIMENSION_TEXTURE2D;
            v.Texture2D.MipSlice=subresource%td.MipLevels;
        } else {
            v.ViewDimension=D3D11_VPOV_DIMENSION_TEXTURE2DARRAY;
            v.Texture2DArray.MipSlice=subresource%td.MipLevels;
            v.Texture2DArray.FirstArraySlice=subresource/td.MipLevels;
            v.Texture2DArray.ArraySize=1;
        }
        ComPtr<ID3D11VideoProcessorOutputView> dest;
        check(videoDevice->CreateVideoProcessorOutputView(texture.Get(),enumerator.Get(),&v,dest.GetAddressOf()),
              "Cannot create NV12 output view");
        D3D11_VIDEO_PROCESSOR_STREAM video={};
        video.Enable=TRUE; video.pInputSurface=source;
        check(videoContext->VideoProcessorBlt(processor.Get(),dest.Get(),0,1,&video),"GPU RGB to NV12 conversion failed");
        // Submit the read of the shared RGB surface before releasing its mutex.
        context->Flush();
        DWORD capacity=0;
        if (SUCCEEDED(buffer->GetMaxLength(&capacity)) && capacity)
            check(buffer->SetCurrentLength(capacity),"Cannot set NV12 sample length");
        return sample;
    }

    // Hold at most one sample to extend its duration across dropped frames.
    // Playback therefore follows the real-time camera, not the solver clock.
    void submit(ComPtr<IMFSample> sample,std::uint64_t frame)
    {
        if (!first) { first=true; firstFrame=frame; }
        const auto time=frameStamp(frame-firstFrame,fps);
        if (pending) writePending(time-pendingTime);
        check(sample->SetSampleTime(time),"Cannot timestamp video sample");
        pending=std::move(sample); pendingTime=time;
    }

    // Fixed-duration recording writes every scheduled frame, including
    // repeated images when one model step crosses several capture boundaries.
    void submitFixed(ComPtr<IMFSample> sample,std::uint64_t frame)
    {
        require(frame==written,"Non-contiguous fixed video frame sequence");
        const auto time=frameStamp(frame,fps);
        check(sample->SetSampleTime(time),"Cannot timestamp video sample");
        check(sample->SetSampleDuration(frameStamp(frame+1,fps)-time),"Cannot set video frame duration");
        check(writer->WriteSample(stream,sample.Get()),"Hardware H.264 encoder rejected frame");
        ++written;
    }

    void finish(std::uint64_t endFrame)
    {
        if (pending) {
            const auto end=frameStamp(std::max(endFrame,firstFrame+1)-firstFrame,fps);
            writePending(std::max(frameStamp(1,fps),end-pendingTime));
        }
        const HRESULT hr=writer->Finalize();
        closeFile();
        if (FAILED(hr) || !written) DeleteFileA(path.c_str());
        check(hr,"Cannot finalize MP4 file");
        require(written>0,"No video frames were encoded");
    }

    unsigned long long frames() const { return written; }

private:
    void closeFile() noexcept
    {
        writer.Reset();
        if (fileStream) {
            fileStream->Close();
            fileStream.Reset();
        }
    }

    void mediaType(IMFMediaType* type,const GUID& subtype)
    {
        check(type->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video),"Cannot set video major type");
        check(type->SetGUID(MF_MT_SUBTYPE,subtype),"Cannot set video subtype");
        check(type->SetUINT32(MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive),"Cannot set progressive video");
        check(type->SetUINT32(MF_MT_YUV_MATRIX,MFVideoTransferMatrix_BT709),"Cannot set BT.709 video color");
        check(type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE,MFNominalRange_16_235),"Cannot set video color range");
        check(MFSetAttributeSize(type,MF_MT_FRAME_SIZE,output.width,output.height),"Cannot set video dimensions");
        check(MFSetAttributeRatio(type,MF_MT_FRAME_RATE,fps,1),"Cannot set frame rate");
        check(MFSetAttributeRatio(type,MF_MT_PIXEL_ASPECT_RATIO,1,1),"Cannot set pixel aspect");
    }

    void writePending(LONGLONG duration)
    {
        check(pending->SetSampleDuration(duration),"Cannot set video frame duration");
        check(writer->WriteSample(stream,pending.Get()),"Hardware H.264 encoder rejected frame");
        ++written;
        pending.Reset();
    }

    Size output,input={};
    unsigned fps;
    DXGI_FORMAT inputFormat=DXGI_FORMAT_UNKNOWN;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VideoDevice> videoDevice;
    ComPtr<ID3D11VideoContext> videoContext;
    ComPtr<ID3D11VideoProcessorEnumerator> enumerator;
    ComPtr<ID3D11VideoProcessor> processor;
    ComPtr<IMFDXGIDeviceManager> manager;
    ComPtr<IMFVideoSampleAllocatorEx> allocator;
    ComPtr<IMFByteStream> fileStream;
    ComPtr<IMFSinkWriter> writer;
    ComPtr<IMFSample> pending;
    DWORD stream=0;
    std::string path;
    bool first=false;
    std::uint64_t firstFrame=0;
    LONGLONG pendingTime=0;
    unsigned long long written=0;
};
} // namespace

struct ScreenVideoRecorder::Impl {
    struct Slot {
        // These COM objects are only accessed on the render thread. The worker
        // opens its own texture interface using the legacy shared HANDLE.
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<IDXGIKeyedMutex> mutex;
        HANDLE handle=nullptr;
        bool busy=false;
    };
    struct Job {
        unsigned slot;
        HANDLE handle;
        std::uint64_t generation,frame,count;
        Size size;
        DXGI_FORMAT format;
    };
    struct WorkerSlot {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<IDXGIKeyedMutex> mutex;
        ComPtr<ID3D11VideoProcessorInputView> view;
    };

    Impl(const std::string& dir,unsigned rate,std::uint32_t bitrate,unsigned heightLimit,bool fixed,double duration,double length)
        : directory(dir),fps(rate),bitrateBps(bitrate),resolution(heightLimit),speedup(fixed),modelDuration(duration),
          targetFrames(fixed ? VideoTiming::frameCount(rate,length) : 0)
    {
        require(!speedup || (std::isfinite(modelDuration) && modelDuration>0),
                "Video speedup requires a finite positive simulation duration");
        appendVideoLog(directory,"New recording: "+std::to_string(fps)+" fps, bitrate "+
            (bitrateBps ? std::to_string(bitrateBps)+" bps" : "auto")+", resolution "+
            (resolution ? std::to_string(resolution)+"p limit" : "native")+
            (speedup ? ", fixed duration, target frames: "+std::to_string(targetFrames) : ", real time")+
            ", waiting for first screen frame");
    }
    bool captureDue(double modelTime) const noexcept
    {
        return speedup && !failed.load() &&
            VideoTiming::dueFrames(modelTime,modelDuration,targetFrames)>endFrame.load();
    }
    ~Impl() {
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            stopping=true;
        }
        ready.notify_one();
        if (worker.joinable()) worker.join(); // Only at reset or shutdown.
        else if (!failed.load()) appendVideoLog(directory,"No screen frames captured before recording stopped");
    }

    void setStatus(const std::string& text) {
        std::lock_guard<std::mutex> lock(statusMutex);
        message=text;
        appendVideoLog(directory,text);
    }

    std::string status() const {
        std::lock_guard<std::mutex> lock(statusMutex);
        if (speedup)
            return message+" | encoded: "+std::to_string(encoded.load())+"/"+std::to_string(targetFrames)+
                " | repeated: "+std::to_string(repeated.load());
        return message+" | frames skipped: "+std::to_string(skipped.load());
    }

    void fail(const std::string& reason) {
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            failed.store(true);
        }
        // Wake the lossless fixed-duration producer if the encoder failed.
        ready.notify_all();
        space.notify_all();
        setStatus("Video disabled: "+reason);
        OutputDebugStringA(("Celeris video: "+reason+"\n").c_str());
    }

    bool allocateRing(ID3D11Device* device,Size size,DXGI_FORMAT format)
    {
        if (generation && size.width==ringSize.width && size.height==ringSize.height && format==ringFormat)
            return true;
        // Keep existing textures alive until their queued jobs are consumed.
        for (const auto& slot:slots) if (slot.busy) return false;
        std::array<Slot,RingSize> replacement;
        D3D11_TEXTURE2D_DESC desc={};
        desc.Width=size.width; desc.Height=size.height;
        desc.MipLevels=1; desc.ArraySize=1; desc.Format=format;
        desc.SampleDesc.Count=1; desc.Usage=D3D11_USAGE_DEFAULT;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        desc.MiscFlags=D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
        for (auto& slot:replacement) {
            check(device->CreateTexture2D(&desc,nullptr,slot.texture.GetAddressOf()),"Cannot allocate shared screen ring");
            check(slot.texture.As(&slot.mutex),"Cannot synchronize screen texture");
            ComPtr<IDXGIResource> resource;
            check(slot.texture.As(&resource),"Cannot share screen texture");
            check(resource->GetSharedHandle(&slot.handle),"Cannot export GPU screen texture");
        }
        slots=std::move(replacement);
        ringSize=size; ringFormat=format; ++generation; nextSlot=0;
        return true;
    }

    void capture(ID3D11Device* device, ID3D11DeviceContext* context,
                 ID3D11RenderTargetView* target, UINT width, UINT height,double modelTime)
    {
        if (failed.load() || width<2 || height<2) return;
        std::uint64_t frame=0,count=1;
        if (speedup) {
            frame=endFrame.load();
            const auto due=VideoTiming::dueFrames(modelTime,modelDuration,targetFrames);
            if (due<=frame) return; // Includes paused and completed simulations.
            count=due-frame;
        } else {
            const auto now=Clock::now();
            if (!started) { start=now; started=true; }
            const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(now-start).count();
            frame=std::uint64_t(ns/1000000000)*fps+
                  std::uint64_t(ns%1000000000)*fps/1000000000;
            if (attempted && frame<=lastAttempt) return;
            if (attempted && frame>lastAttempt+1) skipped.fetch_add(frame-lastAttempt-1);
            attempted=true; lastAttempt=frame; endFrame.store(frame+1);
        }

        std::unique_lock<std::mutex> lock(queueMutex,std::defer_lock);
        if (speedup) lock.lock();
        else if (!lock.try_lock()) { ++skipped; return; }
        if (stopping || failed.load()) return;

        ComPtr<ID3D11Resource> resource;
        target->GetResource(resource.GetAddressOf());
        ComPtr<ID3D11Texture2D> source;
        check(resource.As(&source),"Screen render target is not a texture");
        D3D11_TEXTURE2D_DESC sd={}; source->GetDesc(&sd);
        const Size size={std::min(width,sd.Width)&~1u,std::min(height,sd.Height)&~1u};
        if (size.width<2 || size.height<2) { if (!speedup) ++skipped; return; }
        require(sd.SampleDesc.Count==1,"Multisampled screen recording is not supported");
        require(sd.Format==DXGI_FORMAT_R8G8B8A8_UNORM || sd.Format==DXGI_FORMAT_B8G8R8A8_UNORM,
                "Unsupported screen recording texture format");

        if (speedup) {
            // A complete, constant-FPS recording cannot discard frames when
            // encoding falls behind. Wait only when the bounded GPU ring is
            // full (or cannot yet be resized); real-time mode still skips.
            const auto available=[&] {
                if (stopping || failed.load()) return true;
                const bool resize=!generation || size.width!=ringSize.width ||
                    size.height!=ringSize.height || sd.Format!=ringFormat;
                unsigned free=0;
                for (const auto& slot:slots) if (!slot.busy) ++free;
                return resize ? free==RingSize : free>0;
            };
            require(space.wait_for(lock,std::chrono::seconds(30),available),
                    "Timed out waiting for a fixed-duration video buffer");
            if (stopping || failed.load()) return;
        }
        if (!allocateRing(device,size,sd.Format)) {
            if (speedup) throw std::runtime_error("Cannot allocate fixed-duration video ring");
            ++skipped; return;
        }
        if (!worker.joinable()) {
            const auto luid=adapterLuid(device);
            const auto output=videoSize(size.width,size.height,resolution);
            worker=std::thread([this,luid,output]{run(luid,output);});
        }
        for (unsigned k=0;k<RingSize;++k) {
            const unsigned i=(nextSlot+k)%RingSize;
            auto& slot=slots[i];
            if (slot.busy) continue;
            const HRESULT hr=slot.mutex->AcquireSync(0,speedup ? 1000 : 0);
            if (hr==WAIT_TIMEOUT) continue;
            require(hr==S_OK,"Cannot acquire screen ring texture");
            const D3D11_BOX box={0,0,0,size.width,size.height,1};
            context->CopySubresourceRegion(slot.texture.Get(),0,0,0,0,source.Get(),0,&box);
            context->Flush(); // Required for cross-device shared texture updates.
            check(slot.mutex->ReleaseSync(1),"Cannot publish shared screen texture");
            queue.push_back({i,slot.handle,generation,frame,count,size,sd.Format});
            slot.busy=true;
            if (speedup) {
                endFrame.store(frame+count);
                repeated.fetch_add(count-1);
            }
            nextSlot=(i+1)%RingSize;
            lock.unlock();
            ready.notify_one();
            return;
        }
        if (speedup) throw std::runtime_error("Cannot acquire fixed-duration video buffer");
        ++skipped;
    }

    void run(LUID luid,Size output) noexcept
    {
        try {
            ComApartment com;
            MediaFoundation mf;
            Encoder encoder(luid,output,fps,bitrateBps,directory);
            setStatus("Recording: "+encoder.filename());
            std::array<WorkerSlot,RingSize> opened;
            std::uint64_t workerGeneration=0;
            for (;;) {
                Job job={};
                {
                    std::unique_lock<std::mutex> lock(queueMutex);
                    ready.wait(lock,[&]{return stopping || failed.load() || !queue.empty();});
                    if (queue.empty()) break;
                    job=queue.front(); queue.pop_front();
                }
                if (workerGeneration!=job.generation) {
                    opened={};
                    encoder.setSource(job.size,job.format);
                    workerGeneration=job.generation;
                }
                auto& slot=opened[job.slot];
                if (!slot.texture) {
                    check(encoder.getDevice()->OpenSharedResource(job.handle,IID_PPV_ARGS(slot.texture.GetAddressOf())),
                          "Cannot open shared frame on video device");
                    check(slot.texture.As(&slot.mutex),"Cannot synchronize video input");
                }
                const HRESULT hr=slot.mutex->AcquireSync(1,2000);
                require(hr==S_OK,"Timed out waiting for GPU screen frame");
                bool locked=true;
                try {
                    if (!slot.view) slot.view=encoder.inputView(slot.texture.Get());
                    for (std::uint64_t offset=0;offset<job.count;++offset) {
                        auto sample=encoder.convert(slot.view.Get());
                        if (speedup && !sample) {
                            // The MFT may still hold all NV12 samples. Wait
                            // on the encoder worker, with a finite timeout.
                            const auto deadline=Clock::now()+std::chrono::seconds(30);
                            do {
                                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                                sample=encoder.convert(slot.view.Get());
                            } while (!sample && Clock::now()<deadline);
                            require(bool(sample),"Timed out waiting for a fixed-duration NV12 sample");
                        }
                        if (offset+1==job.count) {
                            // Conversion submitted all reads of this shared
                            // texture. Free it before the final WriteSample.
                            const auto released=slot.mutex->ReleaseSync(0);
                            locked=false;
                            check(released,"Cannot release shared video frame");
                            {
                                std::lock_guard<std::mutex> lock(queueMutex);
                                slots[job.slot].busy=false;
                            }
                            space.notify_one();
                        }
                        if (sample) {
                            if (speedup) {
                                encoder.submitFixed(std::move(sample),job.frame+offset);
                                encoded.store(encoder.frames());
                            } else encoder.submit(std::move(sample),job.frame);
                        } else ++skipped;
                    }
                } catch (...) {
                    if (locked) slot.mutex->ReleaseSync(0);
                    throw;
                }
            }
            if (speedup)
                require(encoder.frames()==endFrame.load(),"Incomplete fixed-duration frame sequence");
            encoder.finish(endFrame.load());
            if (!failed.load())
                setStatus((speedup && endFrame.load()<targetFrames ? "Saved partial recording: " : "Saved: ")+
                          encoder.filename()+" ("+std::to_string(encoder.frames())+" encoded frames)");
        } catch (const std::exception& e) {
            fail(e.what());
        } catch (...) {
            fail("Unknown hardware recording error");
        }
    }

    std::string directory;
    unsigned fps;
    const std::uint32_t bitrateBps;
    const unsigned resolution;
    const bool speedup;
    const double modelDuration;
    const std::uint64_t targetFrames;
    std::array<Slot,RingSize> slots;
    Size ringSize={};
    DXGI_FORMAT ringFormat=DXGI_FORMAT_UNKNOWN;
    unsigned nextSlot=0;
    std::uint64_t generation=0,lastAttempt=0;
    Clock::time_point start;
    bool started=false,attempted=false;
    std::atomic<std::uint64_t> skipped{0},endFrame{0},encoded{0},repeated{0};
    std::atomic<bool> failed{false};
    bool stopping=false;
    std::mutex queueMutex;
    std::condition_variable ready,space;
    std::deque<Job> queue;
    mutable std::mutex statusMutex;
    std::string message="Waiting for first screen frame";
    std::thread worker;
};

ScreenVideoRecorder::ScreenVideoRecorder(const std::string& directory,unsigned fps,std::uint32_t bitrateBps,
                                         unsigned resolution,bool speedup,double modelDuration,double videoLength)
    : impl(new Impl(directory,fps,bitrateBps,resolution,speedup,modelDuration,videoLength)) {}
bool ScreenVideoRecorder::captureDue(double modelTime) const noexcept
{
    return impl->captureDue(modelTime);
}
ScreenVideoRecorder::~ScreenVideoRecorder() = default;
void ScreenVideoRecorder::capture(ID3D11Device* device,ID3D11DeviceContext* context,
                                  ID3D11RenderTargetView* target,UINT width,UINT height,double modelTime) noexcept
{
    try {
        impl->capture(device,context,target,width,height,modelTime);
    } catch (const std::exception& e) {
        impl->fail(e.what());
    } catch (...) {
        impl->fail("Unknown screen recording error");
    }
}
std::string ScreenVideoRecorder::status() const { return impl->status(); }
