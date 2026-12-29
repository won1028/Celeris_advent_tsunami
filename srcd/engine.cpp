/*
 * FILE:
 *   engine.cpp
 *
 * AUTHORS:
 *	 Sasan Tavakkol <tavakkol@usc.edu> or <sasantavakkol@yahoo.com>
 *   Stephen Thompson <stephen@solarflare.org.uk>
 *
 * LAST UPDATE:
 *	 26-Aug-2016
 * CREATED:
 *   24-Oct-2011
 *
 COPYRIGHT:
 *   Copyright (C) 2016, Sasan Tavakkol.
 *   Copyright (C) 2012, Stephen Thompson.
 *
 *   This file is part of Celeris software. Celeris is an interactive
 *	 Boussinesq-type, coastal wave solver and visualizer.
 *
 *   Celeris is free software: you can redistribute it
 *   and/or modify it under the terms of the GNU General Public
 *   License as published by the Free Software Foundation, either
 *   version 3 of the License, or (at your option) any later version.
 *
 *   The Shallow Water Demo is distributed in the hope that it will be
 *   useful, but WITHOUT ANY WARRANTY; without even the implied
 *   warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 *   See the GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with the Shallow Water Demo. If not, see
 *   <http://www.gnu.org/licenses/>.
 *
 */

#include "engine.hpp"
#include "settings.hpp"
#include "terrain_heightfield.hpp"
#include "startup_progress.hpp"
#include "okada.hpp"

#include <iostream>
#include <complex>
#include <future>
#include <cstdio>
#include <cstdint>
#include <climits>
#include <map>
#include <iomanip>
#include <locale>
#include <cstring>
#include <stdexcept>
#include <vector>
#include <array>
#include <utility>

#include "coercri/dx11/core/dx_error.hpp"
#include "coercri/gfx/load_bmp.hpp"
#include "coercri/gfx/pixel_array.hpp"

#include "boost/scoped_array.hpp"
#include "coercri/timer/generic_timer.hpp"

#include <d3d11.h>
#include <wincodec.h>
#include <wrl/client.h>
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#include <d3dx11.h>
#include <d3dcompiler.h>
#include <d3dx10math.h>
#include <xnamath.h>

#include <cmath>
#include <boost/math/special_functions/gamma.hpp>

#include <fstream>
#include <string>


#include <iostream>
#include <sstream>
#include <math.h>

#include <time.h>


#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif

// Turning off USE_KP07 activates an experimental Lax-Wendroff solver.
// Unfortunately this is buggy and unstable currently, so leaving USE_KP07
// on is recommended.
#define USE_KP07

// Debugging switches
//#define DUMP_TO_FILE
//#define RUN_CHECKS

#if defined(DUMP_TO_FILE) || defined(RUN_CHECKS)
#include <iomanip>
#include <locale>
#endif

namespace {

    // State alpha is RGBA32F storage, but the wet/dry classifications are integers.
    // Keep these values equal to MASK_WET, MASK_FRONT and MASK_DRY in compute.hlsl.
    enum class WetDryMask : int { Wet = -1, Front = 0, Dry = 1 };

    const float PI = 4.0f * std::atan(1.0f);
	const float BCOEF=1/15.0f;

	void solitaryWave (const float waterDepth, const float param_H, const float theta, const float x_zero, const float y_zero, float x, float y, float *eta, float *hu, float *hv){

		const float param_K = sqrt(0.75f * abs(param_H)/pow(waterDepth,3));
		const float param_C = sqrt (GetSetting("gravity") * (param_H+waterDepth));

		const float temp_eta = param_H * 1.0f/pow(cosh(param_K * ((x - x_zero) * cos(theta) + (y - y_zero) * sin(theta))),2);
		*eta =  temp_eta; // stillwater elevation is asumed to be zero. this is eta!
		*hu = ( param_C * cos(theta) * temp_eta);
		*hv = ( param_C * sin(theta) * temp_eta);
	}

    class MapTexture {
    public:
        MapTexture(ID3D11DeviceContext &cxt, ID3D11Texture2D & tex)
            : context(cxt), texture(tex)
        {
            HRESULT hr = context.Map(&texture, 0, D3D11_MAP_READ, 0, &msr);
            if (FAILED(hr)) {
                throw Coercri::DXError("Map failed", hr);
            }
        }

        ~MapTexture()
        {
            context.Unmap(&texture, 0);
        }

        // allow access to the pointer / pitch values
        D3D11_MAPPED_SUBRESOURCE msr;

    private:
        ID3D11DeviceContext &context;
        ID3D11Texture2D &texture;  // must be a staging texture
    };

    // VS input for water/terrain rendering
    struct MeshVertex {
        int x, y;
    };

    // Const buffer for water/terrain rendering
    struct MyConstBuffer {


        XMMATRIX tex_to_clip;   // transforms (tex_x, tex_y, world_z, 1) into clip space
        XMFLOAT3 light_dir;         // in world space
        float ambient;
        XMFLOAT3 eye_mult;
        float pack6;
        XMFLOAT3 eye_trans;
        float pack7;
        XMFLOAT2 terrain_tex_scale;
        float pack8, pack9;
        XMMATRIX skybox_mtx;
        float world_mult_x, world_mult_y, world_trans_x, world_trans_y;
        float world_to_grass_tex_x, world_to_grass_tex_y;
        float grass_tex_of_origin_x, grass_tex_of_origin_y;

        float fresnel_coeff, fresnel_exponent;
        float specular_intensity, specular_exponent;
        float refractive_index;
        float attenuation_1, attenuation_2;

        int nx_plus_1, ny_plus_1;
		//float dx, dy;


        float deep_r, deep_g, deep_b;

		float zScale;
		float seaLevel;

		int water_shading;
		int terrain_shading;

		float water_colormap_min;
		float water_colormap_max;

		float terrain_colormap_min;
		float terrain_colormap_max;

		int isGridOn; //passing bool as integer.

		float sqrt_sqrt_epsilon;
		float drylandDepthOfInundation;
        float graphics_pad;
    };

	struct WaveParam {
		float amplitude, period, theta, phase;
	};

    // Const buffer used for the simulation
    struct SimConstBuffer {
		float PI_sim; // SOON
        float two_theta;
        float two_over_nx_plus_four;
        float two_over_ny_plus_four;
        float g;
        float half_g;
		float Bcoef_g;
        float g_over_dx;
        float g_over_dy;
		float dx_global; // SOON
		float dy_global; // SOON
        float one_over_dx;
        float one_over_dy;
        float dt;
		float dt_old;
		float dt_old_old;
        float epsilon;      // usually dx^4
        int nx;
		int ny;
		float earth_radius; // jewon
        float friction;  // m s^-2
		int isManning;
		float seaLevel;

		int NumberOfMakingWaves; // SOON
		WaveParam   wavesMaking[1000]; // SOON

		float alpha; // SOON
		float alpha1; // SOON
		float delta_width; // SOON
		int XAXIS; // SOON
		int YAXIS; // SOON
		float NStart; // SOON
		float NEnd; // SOON

		int isBoussinesq; // jewon
		float pad_bouss0;
		float pad_bouss1;
		float pad_bouss2;
    };


    // Const buffer used for boundary conditions
    struct BoundaryConstBuffer {
		float PI;
        float boundary_epsilon;
		int boundary_nx, boundary_ny;  // number of cells, including ghost zones
		float dx, dy;
        int reflect_x, reflect_y;
		int northBoundaryWidth, eastBoundaryWidth, westBoundaryWidth, southBoundaryWidth;
		float northSeaLevel, eastSeaLevel, westSeaLevel, southSeaLevel;
		float eastAmplitude_or_eta, eastPeriod_or_hu, eastTheta_or_hv; // SOON
		float westAmplitude_or_eta, westPeriod_or_hu, westTheta_or_hv; // SOON
		float northAmplitude_or_eta, northPeriod_or_hu, northTheta_or_hv; // SOON
		float southAmplitude_or_eta, southPeriod_or_hu, southTheta_or_hv; // SOON
        int solid_wall_flag;
        int inflow_x_min, inflow_x_max;
        float sea_level, inflow_height, inflow_speed;
        float g;
		float boundary_dt;
        float total_time;
        float sa1, skx1, sky1, so1;
        float sa2, skx2, sky2, so2;
        float sa3, skx3, sky3, so3;
        float sa4, skx4, sky4, so4;
        float sdecay;
    };

	// Const buffer for setting time integration scheme.
	struct TimeIntegrationConstBuffer{
		int tScheme;
	};

	struct IrregularWavesDataConstBuffer{
		WaveParam   wavesWest[MAX_NUM_OF_IRREGULAR_WAVES],
					wavesEast[MAX_NUM_OF_IRREGULAR_WAVES],
					wavesSouth[MAX_NUM_OF_IRREGULAR_WAVES],
					wavesNorth[MAX_NUM_OF_IRREGULAR_WAVES];
		int numberOfWavesWest, numberOfWavesEast, numberOfWavesSouth, numberOfWavesNorth; // This is the number of sinewaves to be superposed.
	};

	struct IrregularWavesColumnRowConstBuffer{
		int columnNumber;
		int rowNumber;
	};

	// Const buffer for adding solitary wave.
	struct SolitaryWaveConstBuffer{

		float g;

		float dx;
		float dy;

		float param_H;
		float x_zero;
		float y_zero;
		float theta;
	};

    float CalcEpsilon()
    {
        const float W = GetSetting("valley_width");
        const float L = GetSetting("valley_length");
        const float nx = GetSetting("mesh_size_x");
        const float ny = GetSetting("mesh_size_y");
        const float dx = W / (nx-1);
        const float dy = L / (ny-1);
        return std::min(initSetting.epsilon, std::pow(std::max(dx, dy), 4.0f));
    }

    float CalcU(float h, float hu)
    {
        float epsilon = CalcEpsilon();
        float h2 = h*h;
        float h4 = h2*h2;
        float divide_by_h = sqrt(2.0f) * h / sqrt(h4 + std::max(h4, epsilon));
        return divide_by_h * hu;
    }

    bool CorrectorEnabled()
    {
        return initSetting.correctionStepsNum > 0;
    }

    // Coordinate, equation and corrector choices are fixed for the simulation
    // shader and GPU resource lifetime (until the next remesh).
    std::array<D3D_SHADER_MACRO, 4> SimulationShaderDefines()
    {
        return {{
            {"SPHERICAL_GRID", initSetting.isCartesianGrid ? "0" : "1"},
            {"ENABLE_BSNQ", initSetting.isBoussinesq ? "1" : "0"},
            {"ENABLE_CORRECTOR", CorrectorEnabled() ? "1" : "0"},
            {nullptr, nullptr}
        }};
    }

    void CompileShader(const char *filename,
                       const char *entry_point,
                       const char *profile,
                       Coercri::ComPtrWrapper<ID3DBlob> &compiled_code,
                       DWORD extra_flags = 0,
                       const D3D_SHADER_MACRO* defines = nullptr)
    {
        DWORD compile_flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS | extra_flags;
#ifdef _DEBUG
        compile_flags |= D3DCOMPILE_DEBUG;
#endif

        ID3DBlob *output_blob = 0;
        ID3DBlob *error_blob = 0;

        HRESULT hr = D3DX11CompileFromFile(filename,
                                           defines,
                                           0,   // include handler
                                           entry_point,
                                           profile,
                                           compile_flags,
                                           0,  // effect flags (ignored)
                                           0,  // thread pump
                                           &output_blob,
                                           &error_blob,
                                           0);    // used for async compilation only

        compiled_code.reset(output_blob);
        Coercri::ComPtrWrapper<ID3DBlob> error_sentinel(error_blob);

        if (FAILED(hr)) {
            std::string msg = "D3DX11CompileFromFile failed";
            if (error_blob) {
                OutputDebugStringA((char*)error_blob->GetBufferPointer());
                msg += "\n\n";
                msg += (char*)error_blob->GetBufferPointer();
            }
            throw Coercri::DXError(msg, hr);
        }
    }

    void CreateVertexShader(ID3D11Device *device,
                            const char *filename,
                            const char *entry_point,
                            Coercri::ComPtrWrapper<ID3DBlob> &bytecode,
                            Coercri::ComPtrWrapper<ID3D11VertexShader> &output,
                            const D3D_SHADER_MACRO* defines = nullptr)
    {
        const char * vs_profile = "vs_4_0";

        CompileShader(filename, entry_point, vs_profile, bytecode, 0, defines);

        ID3D11VertexShader *vert_shader = 0;
        HRESULT hr = device->CreateVertexShader(bytecode->GetBufferPointer(),
                                                bytecode->GetBufferSize(),
                                                0,
                                                &vert_shader);
        if (FAILED(hr)) {
            throw Coercri::DXError("CreateVertexShader failed", hr);
        }
        output.reset(vert_shader);
    }

    void CreatePixelShader(ID3D11Device *device,
                           const char *filename,
                           const char *entry_point,
                           Coercri::ComPtrWrapper<ID3D11PixelShader> &output,
                           DWORD extra_flags = 0,
                           const D3D_SHADER_MACRO* defines = nullptr)
    {
        const char * ps_profile = "ps_4_0";

        Coercri::ComPtrWrapper<ID3DBlob> bytecode;
        CompileShader(filename, entry_point, ps_profile, bytecode, extra_flags, defines);

        ID3D11PixelShader *pixel_shader = 0;
        HRESULT hr = device->CreatePixelShader(bytecode->GetBufferPointer(),
                                               bytecode->GetBufferSize(),
                                               0,
                                               &pixel_shader);
        if (FAILED(hr)) {
            throw Coercri::DXError("CreatePixelShader failed", hr);
        }
        output.reset(pixel_shader);
    }

    void GetTextureSize(ID3D11Texture2D *tex, int &width, int &height)
    {
        D3D11_TEXTURE2D_DESC td;
        tex->GetDesc(&td);

        width = td.Width;
        height = td.Height;
    }

    void GetRenderTargetSize(ID3D11RenderTargetView *view, int &width, int &height)
    {
        ID3D11Resource *resource;
        view->GetResource(&resource);
        Coercri::ComPtrWrapper<ID3D11Resource> psResource(resource);

        ID3D11Texture2D *texture;
        resource->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&texture));
        Coercri::ComPtrWrapper<ID3D11Texture2D> psTexture(texture);

        GetTextureSize(texture, width, height);
    }

    void CreateTextureImpl(ID3D11Device *device,
                           const D3D11_TEXTURE2D_DESC &td,
                           const D3D11_SUBRESOURCE_DATA *srd,
                           Coercri::ComPtrWrapper<ID3D11Texture2D> &out_tex,
                           Coercri::ComPtrWrapper<ID3D11ShaderResourceView> *out_srv,
                           Coercri::ComPtrWrapper<ID3D11RenderTargetView> *out_rtv)
    {
        ID3D11Texture2D *pTexture;
        HRESULT hr = device->CreateTexture2D(&td, srd, &pTexture);
        if (FAILED(hr)) {
            throw Coercri::DXError("Failed to create texture", hr);
        }
        out_tex.reset(pTexture);

        if (out_srv) {
            D3D11_SHADER_RESOURCE_VIEW_DESC sd;
            memset(&sd, 0, sizeof(sd));
            sd.Format = td.Format;
            sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            sd.Texture2D.MipLevels = td.MipLevels;

            ID3D11ShaderResourceView *pSRV;
            hr = device->CreateShaderResourceView(pTexture, &sd, &pSRV);
            if (FAILED(hr)) {
                throw Coercri::DXError("Failed to create shader resource view for texture", hr);
            }
            out_srv->reset(pSRV);
        }

        if (out_rtv) {
            D3D11_RENDER_TARGET_VIEW_DESC rd;
            memset(&rd, 0, sizeof(rd));
            rd.Format = td.Format;
            rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;

            ID3D11RenderTargetView *rtv;
            HRESULT hr = device->CreateRenderTargetView(pTexture, &rd, &rtv);
            if (FAILED(hr)) {
                throw Coercri::DXError("Failed to create render target view", hr);
            }
            out_rtv->reset(rtv);
        }
    }


    // Creates a texture, with optional initial data,
    // and creates optional shader resource view, and optional render target view
    void CreateTexture(ID3D11Device * device,
                       int width,
                       int height,
                       const D3D11_SUBRESOURCE_DATA *initial_data,
                       DXGI_FORMAT format,
                       bool staging,
                       Coercri::ComPtrWrapper<ID3D11Texture2D> &out_tex,
                       Coercri::ComPtrWrapper<ID3D11ShaderResourceView> *out_srv,
                       Coercri::ComPtrWrapper<ID3D11RenderTargetView> *out_rtv)
    {
        D3D11_TEXTURE2D_DESC td;
        memset(&td, 0, sizeof(td));
        td.Width = width;
        td.Height = height;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = format;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;

        if (out_srv) td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (out_rtv) td.BindFlags |= D3D11_BIND_RENDER_TARGET;

        if (staging) {
            td.Usage = D3D11_USAGE_STAGING;
            td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        }

        CreateTextureImpl(device, td, initial_data, out_tex, out_srv, out_rtv);
    }

    int GetNumMipLevels(int width, int height)
    {
        int num_levels = 1;
        while (width > 1 && height > 1) {
            width /= 2;
            height /= 2;
            ++num_levels;
        }
        return num_levels;
    }

    int TexIndex(int x, int y, int component, int width)
    {
        return (y * width + x)*4 + component;
    }

    // creates an IMMUTABLE texture and auto generates the mip maps.
    void CreateTextureWithMips(ID3D11Device *device,
                               int width,
                               int height,
                               const unsigned char * initial_data,  // 32-bit RGBA (8-bit per channel)
                               Coercri::ComPtrWrapper<ID3D11Texture2D> &out_tex,
                               Coercri::ComPtrWrapper<ID3D11ShaderResourceView> &out_view)
    {
        const int num_mip_levels = GetNumMipLevels(width, height);

        D3D11_TEXTURE2D_DESC td;
        memset(&td, 0, sizeof(td));
        td.Width = width;
        td.Height = height;
        td.MipLevels = num_mip_levels;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        boost::scoped_array<D3D11_SUBRESOURCE_DATA> srd(new D3D11_SUBRESOURCE_DATA[num_mip_levels]);
        boost::scoped_array<std::vector<unsigned char> > pixels(new std::vector<unsigned char>[num_mip_levels]);

        srd[0].pSysMem = initial_data;
        srd[0].SysMemPitch = width * 4;

        for (int level = 1; level < num_mip_levels; ++level) {

            const int prev_width = width;
            width = std::max(width/2, 1);
            height = std::max(height/2, 1);

            pixels[level].resize(width*height*4);
            unsigned char * out = &pixels[level][0];

            const unsigned char * in;
            if (level == 1) {
                in = initial_data;
            } else {
                in = &pixels[level-1][0];
            }

            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < height; ++x) {
                    for (int component = 0; component < 4; ++component) {

                        const int in1 = in[TexIndex(2*x,   2*y,   component, prev_width)];
                        const int in2 = in[TexIndex(2*x+1, 2*y,   component, prev_width)];
                        const int in3 = in[TexIndex(2*x,   2*y+1, component, prev_width)];
                        const int in4 = in[TexIndex(2*x+1, 2*y+1, component, prev_width)];

                        const int avg = (in1 + in2 + in3 + in4 + 2) / 4;

                        *out++ = avg;
                    }
                }
            }

            srd[level].pSysMem = &pixels[level][0];
            srd[level].SysMemPitch = width * 4;
        }

        CreateTextureImpl(device, td, &srd[0], out_tex, &out_view, 0);
    }

    void CreateSimBuffer(ID3D11Device *device, Coercri::ComPtrWrapper<ID3D11Buffer> &vert_buf,
                         int i_left, int i_top, int i_right, int i_bottom)
    {
        // assumes viewport of (nx+4) * (ny+4),
        // and renders all pixels from (left,top) (inclusive) to (right,bottom) (exclusive).

        // the tex coords sent to the pixel shader are e.g. (0.5f, 0.5f) for the top left pixel in the render target.

        const float left = float(i_left);
        const float right = float(i_right);
        const float top = float(i_top);
        const float bottom = float(i_bottom);

        const float vertices[12] = {
            left, top,
            right, top,
            left, bottom,
            right, top,
            right, bottom,
            left, bottom
        };

        // create the vertex buffer
        D3D11_BUFFER_DESC bd;
        memset(&bd, 0, sizeof(bd));
        bd.ByteWidth = 12 * sizeof(float);
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;

        D3D11_SUBRESOURCE_DATA sd;
        memset(&sd, 0, sizeof(sd));
        sd.pSysMem = &vertices[0];

        ID3D11Buffer *pBuffer;
        HRESULT hr = device->CreateBuffer(&bd, &sd, &pBuffer);
        if (FAILED(hr)) {
            throw Coercri::DXError("Failed to create vertex buffer for the simulation", hr);
        }
        vert_buf.reset(pBuffer);
    }

    int RoundUpTo16(int x)
    {
        return (x + 15) & (~15);
    }

	void setTimeIntegrationScheme(ID3D11DeviceContext *context, TimeIntegrationScheme *ts, ID3D11Buffer *cbuffer){

		TimeIntegrationConstBuffer t_cBuffer;
		t_cBuffer.tScheme = (int) (*ts);

		context->UpdateSubresource(cbuffer, 0, 0, &t_cBuffer, 0, 0);
		ID3D11Buffer *t_cst_buf = cbuffer;
	    context->PSSetConstantBuffers(1, 1, &t_cst_buf);
	}
    int boundaryStripWidth(const BoundarySetting& boundary)
    {
        // A zero-width sponge still supplies the two extrapolated ghost cells.
        return boundary.type == "Sponge" ? std::max(2, boundary.width) : boundary.width;
    }

    // Create result directories lazily, including nested output paths.
    void ensureOutputDirectory(const std::string& path)
    {
        if (path.empty()) return;
        const DWORD attrs = GetFileAttributesA(path.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES) {
            if (!(attrs & FILE_ATTRIBUTE_DIRECTORY))
                throw std::runtime_error("Output path is not a directory: " + path);
            return;
        }
        const auto slash = path.find_last_of("/\\");
        if (slash != std::string::npos && slash > 0)
            ensureOutputDirectory(path.substr(0,slash));
        if (!CreateDirectoryA(path.c_str(),nullptr)) {
            const DWORD actual = GetFileAttributesA(path.c_str());
            if (actual == INVALID_FILE_ATTRIBUTES || !(actual & FILE_ATTRIBUTE_DIRECTORY))
                throw std::runtime_error("Cannot create output directory: " + path);
        }
    }

    std::string resultDirectory()
    {
        if (!initSetting.logPath.empty() && initSetting.logPath != "NA")
            return initSetting.logPath;
        const auto& path = initSetting.initCMLName;
        return path.substr(0,path.find_last_of("/\\")+1) + "output";
    }

    // Reserve all members of a result together, even for simultaneous runs.
    // The callback can vary the prefix of each field while sharing a suffix.
    template<class Names>
    std::vector<std::string> reservePaths(Names names)
    {
        for (unsigned suffix = 0; ; ++suffix) {
            const auto paths = names(suffix);
            const auto slash = paths.front().find_last_of("/\\");
            if (slash != std::string::npos) ensureOutputDirectory(paths.front().substr(0,slash));
            std::vector<std::string> reserved;
            DWORD error = ERROR_SUCCESS;
            for (const auto& path : paths) {
                HANDLE handle = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                            FILE_ATTRIBUTE_NORMAL, nullptr);
                if (handle == INVALID_HANDLE_VALUE) { error = GetLastError(); break; }
                CloseHandle(handle);
                reserved.push_back(path);
            }
            if (error == ERROR_SUCCESS) return paths;
            for (const auto& path : reserved) DeleteFileA(path.c_str());
            if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS)
                throw std::runtime_error("Cannot create output: " + paths[reserved.size()]);
        }
    }

    std::string numberedStem(const std::string& stem, unsigned suffix)
    {
        return suffix ? stem + "(" + std::to_string(suffix) + ")" : stem;
    }

    std::string reserveGroup(const std::string& stem, const std::vector<std::string>& endings)
    {
        const auto paths = reservePaths([&](unsigned suffix) {
            const auto base = numberedStem(stem,suffix);
            std::vector<std::string> result;
            for (const auto& ending : endings) result.push_back(base+ending);
            return result;
        });
        return paths.front().substr(0,paths.front().size()-endings.front().size());
    }

    std::string extensionOf(const std::string& path)
    {
        const auto dot = path.find_last_of('.');
        const auto slash = path.find_last_of("/\\");
        if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
        return path.substr(dot);
    }

    std::map<std::string,std::string> runPaths;
    struct GaugeCsvState {
        int columns = 0;
        int lastStep = -1;
    };
    std::map<std::string,GaugeCsvState> gaugeCsvStates;
    std::string runBase(const std::string& role, const std::string& stem, const std::vector<std::string>& endings)
    {
        const auto key = role + "|" + stem + "|" + endings.front();
        auto found = runPaths.find(key);
        if (found != runPaths.end()) return found->second;
        return runPaths[key] = reserveGroup(stem, endings);
    }

    std::string logOutput(const std::string& role, const std::string& path, bool timeAxes)
    {
        const auto ext = extensionOf(path);
        std::vector<std::string> endings{ext};
        if (timeAxes) {
            endings.push_back(ext + ".time.txt");
            endings.push_back(ext + ".time-elapsed.txt");
        }
        return runBase(role, path.substr(0,path.size()-ext.size()), endings) + ext;
    }

    // All full-grid outputs use the same two-layer ghost-cell policy.
    // The input dimensions are physical; the CPU/GPU pitch remains nx + 4.
    struct GridOutputExtent {
        const int offset;
        const int nx, ny;
        GridOutputExtent(int physicalNx, int physicalNy)
            : offset(initSetting.debugEnabled ? 0 : 2),
              nx(physicalNx + 4 - 2 * offset),
              ny(physicalNy + 4 - 2 * offset) {}
    };

    // Signed water-surface displacement; dry terrain is not a wave.
    float outputEta(float w, float bed)
    {
        // A subsided, formerly dry cell may be below still water but
        // contain no water yet. Do not report its bed elevation as eta.
        if (initSetting.okada_enabled && initSetting.okadaBottomDeform)
            return w > bed ? w - initSetting.stillWaterElevation : 0.0f;
        return (bed < initSetting.stillWaterElevation || w > bed)
            ? w - initSetting.stillWaterElevation : 0.0f;
    }

    std::string csvField(const std::string& value)
    {
        std::string result = "\"";
        for (char c : value) {
            if (c == '"') result += '"';
            result += c;
        }
        return result + '"';
    }

    const float* mappedCell(const MapTexture& map, int i, int j)
    {
        const char* row = static_cast<const char*>(map.msr.pData) + size_t(j)*map.msr.RowPitch;
        return reinterpret_cast<const float*>(row) + 4*i;
    }

    // Wide gauge CSV: extend the schema on placement, padding historical
    // rows. Replace atomically, and merge placements at the same step.
    void writeGaugeCsv(const std::string& fileName, int first, int count,
                       float time, int step, const MapTexture& map, bool packed, int nx)
    {
        auto& state = gaugeCsvStates[fileName];
        if (count <= 0) return;
        if (state.columns == count && state.lastStep == step) return;
        if (count < state.columns)
            throw std::runtime_error("Gauge CSV column count cannot shrink during a run");
        std::ostringstream header, row;
        if (state.columns != count) header << "time,timestep";
        row << std::setprecision(9) << time << ',' << step;
        for (int k = 0; k < count; ++k) {
            const int g = first + k;
            if (state.columns != count) header << ',' << csvField(initSetting.gaugeNames.at(g));
            const int j = initSetting.logGauges[g].x, i = initSetting.logGauges[g].y;
            const float* p = mappedCell(map, packed ? k : i, packed ? 0 : j);
            const float bed = g_bottom[size_t(j)*(nx+4)+i].BA;
            row << ',' << outputEta(p[0], bed);
        }
        if (state.columns > 0 && count != state.columns) {
            const std::string temp = fileName + "." + std::to_string(GetCurrentProcessId()) + ".gauge.tmp";
            try {
                std::ifstream old(fileName);
                std::ofstream next(temp, std::ios::trunc);
                std::string line, pending;
                if (!old || !next || !std::getline(old, line))
                    throw std::runtime_error("Cannot extend gauge CSV: " + fileName);
                next << header.str() << '\n';
                const std::string blanks(size_t(count-state.columns), ',');
                while (std::getline(old, line)) {
                    if (!pending.empty()) next << pending << blanks << '\n';
                    pending.swap(line);
                }
                if (!old.eof() || old.bad())
                    throw std::runtime_error("Cannot read gauge CSV: " + fileName);
                if (!pending.empty() && state.lastStep != step)
                    next << pending << blanks << '\n';
                next << row.str() << '\n';
                old.close();
                next.close();
                if (!next || !MoveFileExA(temp.c_str(), fileName.c_str(), MOVEFILE_REPLACE_EXISTING))
                    throw std::runtime_error("Cannot replace gauge CSV: " + fileName);
            } catch (...) {
                std::remove(temp.c_str());
                throw;
            }
        } else {
            std::ofstream out(fileName, std::ios::app);
            if (!out) throw std::runtime_error("Cannot open gauge CSV: " + fileName);
            if (state.columns == 0) out << header.str() << '\n';
            out << row.str() << '\n';
            out.close();
            if (!out) throw std::runtime_error("Cannot finish gauge CSV: " + fileName);
        }
        state.columns = count;
        state.lastStep = step;
    }

    // The same matrix writer accepts both the contiguous CPU initial state and
    // a GPU staging texture, whose rows may include alignment padding.
    struct OutputGridView {
        const void* data;
        size_t rowPitch;
        const float* cell(int i, int j) const
        {
            const char* row = static_cast<const char*>(data) + size_t(j)*rowPitch;
            return reinterpret_cast<const float*>(row) + 4*i;
        }
    };

    // RG32F peak readback has two floats per cell; do not use the RGBA state stride.
    struct PeakGridView {
        const void* data;
        size_t rowPitch;
        const float* cell(int i, int j) const
        {
            const char* row = static_cast<const char*>(data) + size_t(j)*rowPitch;
            return reinterpret_cast<const float*>(row) + 2*i;
        }
    };

    std::string snapshotTimeTag(double time)
    {
        if (!std::isfinite(time) || time < 0)
            throw std::runtime_error("Invalid snapshot time");
        // Round to FP32-scale significant digits, but always retain at least
        // one fractional digit. Never use a dot or scientific notation.
        const int digits = time == 0 ? 1 :
            std::max(1,6-int(std::floor(std::log10(time))));
        std::ostringstream name;
        name.imbue(std::locale::classic());
        name << std::fixed << std::setprecision(digits) << time;
        std::string tag = name.str();
        const auto dot = tag.find('.');
        while (tag.size() > dot+2 && tag.back() == '0') tag.pop_back();
        tag[dot] = 'p';
        if (dot < 6) tag.insert(0,6-dot,'0');
        return tag + 's';
    }

    // Matrix format shared by full, initial, regional and maximum outputs:
    // 8-byte magic, uint32 nx/ny, float64 snapshot time, row-major float32 grid.
    // Windows targets are little-endian. Write the header fields separately
    // to avoid compiler-dependent padding.
    void writeGridHeader(std::ostream& out, int nx, int ny, double time)
    {
        static_assert(sizeof(float)==4 && sizeof(double)==8,"Unexpected grid float format");
        const std::uint32_t dims[] = {std::uint32_t(nx),std::uint32_t(ny)};
        out.write("CELGRD01",8);
        out.write(reinterpret_cast<const char*>(dims),sizeof dims);
        out.write(reinterpret_cast<const char*>(&time),sizeof time);
    }

    void writeFloatRow(std::ostream& out, const std::vector<float>& row)
    {
        out.write(reinterpret_cast<const char*>(row.data()),row.size()*sizeof(float));
    }

    void writeMatrixBin(const std::string& path, const std::string& role, int step,
                        double time, float solverTime, const OutputGridView& grid, int nx, int ny,
                        const Point& lo, const Point& hi, bool huhv, bool regional)
    {
        if (lo.x < 0 || lo.y < 0 || hi.x >= nx+4 || hi.y >= ny+4 ||
            hi.x < lo.x || hi.y < lo.y)
            throw std::runtime_error("Output matrix is outside the simulation texture");

        const auto stem = path.substr(0,path.size()-extensionOf(path).size());
        const auto base = runBase(role,stem,{".index.csv"});
        const auto tag = "_t_" + snapshotTimeTag(time) + ".bin";
        const auto directory = stem.substr(0,stem.find_last_of("/\\")+1);
        // Full snapshots use eta/hu/hv directly; ranges prefix their name.
        // Retain the index's run suffix without changing the time token.
        const auto prefix = regional ? base+"_" : directory;
        const auto runSuffix = regional ? std::string() : base.substr(stem.size());
        const auto paths = reservePaths([&](unsigned suffix) {
            auto fieldPath = [&](const std::string& field) {
                return prefix + numberedStem(field+runSuffix,suffix) + tag;
            };
            std::vector<std::string> result{fieldPath("eta")};
            if (huhv) {
                result.push_back(fieldPath("hu"));
                result.push_back(fieldPath("hv"));
            }
            return result;
        });
        const auto& etaPath = paths[0];
        const auto huPath = huhv ? paths[1] : std::string();
        const auto hvPath = huhv ? paths[2] : std::string();

        std::ofstream eta(etaPath,std::ios::binary|std::ios::trunc), hu, hv;
        if (huhv) {
            hu.open(huPath,std::ios::binary|std::ios::trunc);
            hv.open(hvPath,std::ios::binary|std::ios::trunc);
        }
        if (!eta || (huhv && (!hu || !hv)))
            throw std::runtime_error("Cannot open matrix snapshot: " + etaPath);

        const int width=hi.x-lo.x+1,height=hi.y-lo.y+1;
        writeGridHeader(eta,width,height,time);
        if (huhv) {
            writeGridHeader(hu,width,height,time);
            writeGridHeader(hv,width,height,time);
        }
        std::vector<float> etaRow(width), huRow(huhv ? width : 0), hvRow(huhv ? width : 0);
        // Match CBF ordering, using one contiguous float32 write per row.
        for (int j=lo.y; j<=hi.y; ++j) {
            for (int i=lo.x; i<=hi.x; ++i) {
                const float* p = grid.cell(i,j);
                const float bed = g_bottom[size_t(j)*(nx+4)+i].BA;
                etaRow[i-lo.x] = outputEta(p[0],bed);
                if (huhv) {
                    huRow[i-lo.x] = p[1];
                    hvRow[i-lo.x] = p[2];
                }
            }
            writeFloatRow(eta,etaRow);
            if (huhv) {
                writeFloatRow(hu,huRow);
                writeFloatRow(hv,hvRow);
            }
        }
        eta.close();
        if (huhv) {
            hu.close();
            hv.close();
        }
        if (!eta || (huhv && (!hu || !hv)))
            throw std::runtime_error("Cannot finish matrix snapshot: " + etaPath);

        // One sidecar per run, with one row per completed set of binary grids.
        const auto indexPath = base + ".index.csv";
        std::ofstream index(indexPath,std::ios::app|std::ios::ate);
        if (!index) throw std::runtime_error("Cannot open " + indexPath);
        index.imbue(std::locale::classic());
        if (index.tellp()==std::streampos(0)) {
            index << "time,timestep,file";
            if (regional) index << ",x_start,y_start";
            index << ",nx,ny";
            if (regional) index << ",lon_start,lat_start,lon_end,lat_end";
            index << ",hu_file,hv_file,snapshot_time\n";
        }
        // Preserve the existing solver timestamp for alignment with gauge logs.
        index << std::setprecision(17) << solverTime << ',' << step << ',' << csvField(etaPath);
        if (regional) index << ',' << lo.x-2 << ',' << lo.y-2;
        index << ',' << hi.x-lo.x+1 << ',' << hi.y-lo.y+1;
        if (regional) {
            double lon0=0,lat0=0,lon1=0,lat1=0;
            const bool geo=TerrainGetCellLonLat(lo.x,lo.y,lon0,lat0) &&
                           TerrainGetCellLonLat(hi.x,hi.y,lon1,lat1);
            if (geo) index << ',' << lon0 << ',' << lat0 << ',' << lon1 << ',' << lat1;
            else index << ",,,,";
        }
        index << ',' << csvField(huPath) << ',' << csvField(hvPath) << ',' << time << '\n';
        index.close();
        if (!index) throw std::runtime_error("Cannot finish " + indexPath);
    }

    void writeFullBin(const std::string& path, int step, double time, float solverTime,
                      const OutputGridView& grid, int nx, int ny, bool huhv)
    {
        const GridOutputExtent extent(nx,ny);
        writeMatrixBin(path,"full",step,time,solverTime,grid,nx,ny,
                       Point(extent.offset,extent.offset),
                       Point(extent.offset+extent.nx-1,extent.offset+extent.ny-1),
                       huhv,false);
    }

    void writeRangeBin(const Range& range, int region, int step, double time, float solverTime,
                       const OutputGridView& grid, int nx, int ny)
    {
        writeMatrixBin(range.name,"range"+std::to_string(region),step,time,solverTime,grid,nx,ny,
                       range.bottomLeft,range.topRight,initSetting.rangeHuHv,true);
    }

    // Intersect requested geographic bounds with physical grid centres.
    void resolveGeographicRanges()
    {
        const int nx=GetIntSetting("mesh_size_x"),ny=GetIntSetting("mesh_size_y");
        for (int r=0;r<initSetting.countOfRanges;++r) {
            auto& range=initSetting.logRange[r];
            if (!range.geographic) continue;
            double west,south,east,north;
            if (!TerrainGetCellLonLat(2,2,west,south) ||
                !TerrainGetCellLonLat(nx+1,ny+1,east,north) || east==west || north==south)
                throw std::runtime_error("Geographic ranges require domain lon/lat coordinates");
            auto bounds=[](double a,double b,double start,double end,int n) {
                const double p=(a-start)/(end-start)*(n-1);
                const double q=(b-start)/(end-start)*(n-1);
                const double lo=std::max(0.0,std::min(p,q)-1e-7);
                const double hi=std::min(double(n-1),std::max(p,q)+1e-7);
                if (lo>hi || std::ceil(lo)>std::floor(hi))
                    throw std::runtime_error("Output range contains no physical grid centres");
                return std::make_pair(2+int(std::ceil(lo)),2+int(std::floor(hi)));
            };
            const double shift=360.0*std::round(((west+east)-(range.lonMin+range.lonMax))/720.0);
            const auto x=bounds(range.lonMin+shift,range.lonMax+shift,west,east,nx);
            const auto y=bounds(range.latMin,range.latMax,south,north,ny);
            range.bottomLeft=Point(x.first,y.first);
            range.topRight=Point(x.second,y.second);
        }
    }

	void st_DumpToFile(ID3D11DeviceContext *context, ID3D11Texture2D *staging, ID3D11Texture2D *tex, ID3D11Texture2D *gaugeStaging, int nx, int ny, float total_time, double matrixTime, int step, bool gaugesDue, bool domainDue, bool rangesDue, bool sharedAxisDue)
	{ // Can get nx and ny using GetTextureSize(...)
        auto writeTimes = [total_time](const std::string& prefix) {
            std::ofstream model(prefix + ".txt", std::ios::app);
            std::ofstream wall(prefix + "-elapsed.txt", std::ios::app);
            if (!(model << total_time << "\n") || !(wall << GetSetting("elapsed time") << "\n"))
                throw std::runtime_error("Cannot write time axis: " + prefix);
        };
        const bool toml = initSetting.tomlCase;
        auto rangePath = [toml](const Range& range) {
            return toml ? range.name : initSetting.logPath + "/" + range.name + ".txt";
        };
        // Keep legacy CML station rows unchanged; new stations use a CSV.
        const int count = gaugesDue ? (toml ? initSetting.countOfGauges :
            initSetting.countOfGauges - initSetting.interactiveGaugeCount) : 0;
        std::string gaugeFile;
        if (count > 0) {
            gaugeFile = logOutput("gauges",toml ? initSetting.gaugeOutput :
                initSetting.logPath + "/" + initSetting.gaugesFilename + ".txt",false);
            // TOML gauge time and step are columns of the CSV itself.
        }
        if (!toml || sharedAxisDue) {
            const auto prefix = toml ? initSetting.sharedTimePrefix : initSetting.logPath + "/" + initSetting.timeAxisFilename;
            writeTimes(runBase("time",prefix,{".txt","-elapsed.txt"}));
        }
        const GridOutputExtent extent(nx, ny);
        const Point fullStart(extent.offset, extent.offset);
        const Point fullEnd(extent.offset+extent.nx-1, extent.offset+extent.ny-1);
        Range fullDomain(initSetting.fullDomainOutput, fullStart, fullEnd);
        fullDomain.fullDomain = true;
        const int rectangles = (!toml || rangesDue) ? initSetting.countOfRanges : 0;
        const int rangeCount = rectangles + int(domainDue);
        auto rectangle = [&](int index) -> Range {
            Range range = index < rectangles ? initSetting.logRange[index] : fullDomain;
            // Legacy full-domain logs also go through the full-grid writer.
            if (range.fullDomain) {
                range.bottomLeft = fullStart;
                range.topRight = fullEnd;
            }
            return range;
        };
        const bool packed = rangeCount == 0;
        if (!count && packed) return;

        // Range rectangles keep their original coordinates in the full staging
        // texture. Gauge-only logs pack one RGBA texel per gauge into one row.
        bool copiedDomain = false;
        for (int r = 0; r < rangeCount; ++r) {
            const Range& range = rectangle(r);
            if (range.bottomLeft.x < 0 || range.bottomLeft.y < 0 ||
                range.topRight.x >= nx+4 || range.topRight.y >= ny+4 ||
                range.topRight.x < range.bottomLeft.x || range.topRight.y < range.bottomLeft.y)
                throw std::runtime_error("Log range is outside the simulation texture");
            const D3D11_BOX box = {UINT(range.bottomLeft.x), UINT(range.bottomLeft.y), 0,
                                   UINT(range.topRight.x+1), UINT(range.topRight.y+1), 1};
            if (box.left == 0 && box.top == 0 && box.right == UINT(nx+4) && box.bottom == UINT(ny+4)) {
                if (!copiedDomain) context->CopyResource(staging, tex);
                copiedDomain = true;
            } else if (!copiedDomain) {
                context->CopySubresourceRegion(staging, 0, box.left, box.top, 0, tex, 0, &box);
            }
        }
        ID3D11Texture2D* target = packed ? gaugeStaging : staging;
        for (int g = 0; g < count; ++g) {
            const UINT x = UINT(initSetting.logGauges[g].y), y = UINT(initSetting.logGauges[g].x);
            if (x >= UINT(nx+4) || y >= UINT(ny+4))
                throw std::runtime_error("Gauge is outside the simulation texture");
            if (!copiedDomain) {
                const D3D11_BOX cell = {x, y, 0, x+1, y+1, 1};
                context->CopySubresourceRegion(target, 0, packed ? UINT(g) : x, packed ? 0 : y, 0, tex, 0, &cell);
            }
        }
        MapTexture m(*context, *target);
        const OutputGridView grid{m.msr.pData,m.msr.RowPitch};

		for (int r = 0; r < rangeCount; ++r){
			const Range& range = rectangle(r);
            const auto path = rangePath(range);
            if (range.fullDomain) {
                writeFullBin(path,step,matrixTime,total_time,grid,nx,ny,initSetting.fullDomainHuHv);
                continue;
            }
            if (toml) {
                writeRangeBin(range,r,step,matrixTime,total_time,grid,nx,ny);
                continue;
            }
            const auto fileName = logOutput("range" + std::to_string(r),path,toml);
            if (toml) writeTimes(fileName + ".time");
			std::ofstream myfile;
			if (!myfile.is_open()){
				myfile.open (fileName.c_str(),std::ios::out | std::ios::app);
			}
			if (!myfile) throw std::runtime_error("Cannot open output: " + fileName);
			for (int j = range.bottomLeft.y; j <= range.topRight.y; ++j) {
				for (int i = range.bottomLeft.x; i <= range.topRight.x; ++i) {
						const char *q = reinterpret_cast<const char*>(m.msr.pData) + j * m.msr.RowPitch;
						const float *p = reinterpret_cast<const float*>(q) + i * 4;
						myfile << i << "\t" << j << "\t" << p[0] << "\t" << p[1] << "\t" << p[2] << "\t" << p[3] << "\n";
				}
			}
            myfile.close();
            if (!myfile) throw std::runtime_error("Cannot finish " + fileName);
		}

        if (!count) return;
        const auto& fileName = gaugeFile;
        if (toml) {
            writeGaugeCsv(fileName, 0, count, total_time, step, m, packed, nx);
            return;
        }
        std::ofstream myfile(fileName, std::ios::app | std::ios::ate);
        if (!myfile) throw std::runtime_error("Cannot open output: " + fileName);
        if (myfile.tellp() == std::streampos(0)) myfile << "#\tlon\tlat\ti\tj\teta\tu\tv\n";
        myfile << std::setprecision(9);
        for (int g = 0; g < count; ++g) {
            const int j = initSetting.logGauges[g].x;
            const int i = initSetting.logGauges[g].y;
            const char* q = static_cast<const char*>(m.msr.pData) + (packed ? 0 : size_t(j) * m.msr.RowPitch);
            const float* p = reinterpret_cast<const float*>(q) + (packed ? g : i) * 4;
            double lon, lat;
            if (!TerrainGetCellLonLat(i, j, lon, lat)) lon = lat = -999.0;
            const float bed = g_bottom[j * (nx + 4) + i].BA;
            const float depth = std::max(0.0f, p[0] - bed);
            const float eta = p[0] - initSetting.stillWaterElevation;
            myfile << g << '\t' << lon << '\t' << lat << '\t' << i-2 << '\t' << j-2
                   << '\t' << eta << '\t' << CalcU(depth, p[1]) << '\t' << CalcU(depth, p[2]) << '\n';
        }
        myfile.close();
        if (!myfile) throw std::runtime_error("Cannot finish " + fileName);
	}

	void st_DumpToFileForDebug(ID3D11DeviceContext *context, ID3D11Texture2D *staging, ID3D11Texture2D *tex, int nx, int ny)
	{
		context->CopyResource(staging, tex);
		MapTexture m(*context, *staging);

		std::string fileName = resultDirectory() + "/debug.txt";
        ensureOutputDirectory(resultDirectory());
		std::ofstream myfile;
		if (!myfile.is_open()){
			myfile.open (fileName.c_str(),std::ios::out | std::ios::app);
		}

		for (int j = 0; j < ny + 4; ++j) {
			for (int i = 0; i < nx + 4; ++i) {
					const char *q = reinterpret_cast<const char*>(m.msr.pData) + j * m.msr.RowPitch;
					const float *p = reinterpret_cast<const float*>(q) + i * 4;
					myfile << i << "\t" << j << "\t" << p[0] << "\t" << p[1] << "\t" << p[2] << "\t" << p[3] << "\n";
			}
		}
	}

    void SeaWaveSettings(char c, float &sa, float &skx, float &sky, float &so)
    {
        using std::string;
        sa = GetSetting(string("sa") + c);
        float k = GetSetting(string("sk") + c);
        float kdir = GetSetting(string("sk") + c + "_dir");
        skx = k * std::cos(kdir);
        sky = k * std::sin(kdir);
        so = GetSetting(string("so") + c);
    }

}

namespace {
    using FaultSchedule = std::vector<std::pair<double,std::string>>;

    void drawFullscreenPass(ID3D11DeviceContext* ctx, int width, int height,
                       ID3D11VertexShader* vs, ID3D11PixelShader* ps, ID3D11RenderTargetView* target,
                       ID3D11RenderTargetView* secondTarget = nullptr)
    {
        D3D11_VIEWPORT viewport = {0,0,float(width),float(height),0,1};
        ctx->RSSetViewports(1,&viewport);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs,nullptr,0);
        ctx->PSSetShader(ps,nullptr,0);
        ID3D11RenderTargetView* targets[] = {target, secondTarget};
        ctx->OMSetRenderTargets(secondTarget ? 2 : 1, targets, nullptr);
        ctx->Draw(3,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    }

    // Header: versioned magic, uint32 nx,ny. Payload: float metres, west to east,
    // south to north. Files live in a separate directory for every run/reset.
    void saveFault(const std::string& path, int nx, int ny, const float* first, size_t pitch)
    {
        std::ofstream out(path,std::ios::binary);
        const uint32_t header[] = {0x31444b4f,UINT(nx),UINT(ny)};
        out.write(reinterpret_cast<const char*>(header),sizeof(header));
        for (int j=0;j<ny;++j) {
            const float* row = first + j*pitch;
            for (int i=0;i<nx;++i)
                if (!std::isfinite(row[i])) throw std::runtime_error("Nonfinite Okada displacement: "+path);
            out.write(reinterpret_cast<const char*>(row),nx*sizeof(float));
        }
        out.close();
        if (!out) throw std::runtime_error("Cannot finish Okada map: "+path);
    }

    std::vector<float> readDueFaults(const FaultSchedule& schedule, size_t& next, double time, int nx, int ny)
    {
        std::vector<double> sum(size_t(nx)*ny,0);
        std::vector<float> row(nx);
        size_t end = next;
        while (end < schedule.size() && schedule[end].first <= time) {
            const auto& path = schedule[end++].second;
            std::ifstream in(path,std::ios::binary);
            uint32_t header[3] = {};
            in.read(reinterpret_cast<char*>(header),sizeof(header));
            if (!in || header[0]!=0x31444b4f || header[1]!=UINT(nx) || header[2]!=UINT(ny))
                throw std::runtime_error("Invalid Okada map: "+path);
            for (int j=0;j<ny;++j) {
                if (!in.read(reinterpret_cast<char*>(row.data()),nx*sizeof(float)))
                    throw std::runtime_error("Truncated Okada map: "+path);
                for (int i=0;i<nx;++i) sum[size_t(j)*nx+i] += row[i];
            }
        }
        next=end;
        return std::vector<float>(sum.begin(),sum.end());
    }

    std::string faultDirectory()
    {
        const std::string bin = resultDirectory()+"/bin";
        ensureOutputDirectory(bin);
        for (unsigned n=0;;++n) {
            const std::string path = bin+"/"+initSetting.project_name+"_okada_"+std::to_string(n);
            if (CreateDirectoryA(path.c_str(),nullptr)) return path;
            if (GetLastError()!=ERROR_ALREADY_EXISTS) throw std::runtime_error("Cannot create "+path);
        }
    }
}

void ShallowWaterEngine::prepareFaultMaps()
{
    StartupProgress::Stage progress(initSetting.okadaGpu ?
        "Preparing Okada rupture maps (GPU)..." : "Preparing Okada rupture maps (CPU)...");
    const int nx=GetIntSetting("mesh_size_x"), ny=GetIntSetting("mesh_size_y");
    double west,south,east,north;
    if (!TerrainGetCellLonLat(2,2,west,south) || !TerrainGetCellLonLat(nx+1,ny+1,east,north))
        throw std::runtime_error("Okada rupture maps require geographic grid coordinates");
    const double dlon=(east-west)/(nx-1), dlat=(north-south)/(ny-1);
    // The original mode evaluates Okada at cell centres. Moving-bottom
    // mode instead evaluates at corners so BA, BX and BY can share the
    // same reconstructed geometry.
    const bool deformBottom = initSetting.okadaBottomDeform;
    const int mapNx = nx + (deformBottom ? 1 : 0);
    const int mapNy = ny + (deformBottom ? 1 : 0);
    if (deformBottom) {
        west -= 0.5*dlon;
        south -= 0.5*dlat;
    }
    const double rad=std::acos(-1.0)/180, metres=6378137.0*rad;
    const std::string dir=faultDirectory();
    const auto shader=initSetting.exePath+"/shaders/okada.hlsl";
    Coercri::ComPtrWrapper<ID3DBlob> code;
    CreateVertexShader(device,shader.c_str(),"Fullscreen",code,faultVertex);
    // SM4 uses the IEEE compile flag rather than the SM5 precise qualifier.
    CreatePixelShader(device,shader.c_str(),deformBottom ? "ApplyBottomRupture" : "ApplyRupture",
                      faultApply,deformBottom ? D3DCOMPILE_IEEE_STRICTNESS : 0);
    Coercri::ComPtrWrapper<ID3D11PixelShader> compute;
    Coercri::ComPtrWrapper<ID3D11Texture2D> field, staging;
    Coercri::ComPtrWrapper<ID3D11RenderTargetView> target;
    Coercri::ComPtrWrapper<ID3D11Buffer> constants;
    if (initSetting.okadaGpu) {
        CreatePixelShader(device,shader.c_str(),"Displacement",compute);
        CreateTexture(device,mapNx,mapNy,nullptr,DXGI_FORMAT_R32_FLOAT,false,field,nullptr,&target);
        CreateTexture(device,mapNx,mapNy,nullptr,DXGI_FORMAT_R32_FLOAT,true,staging,nullptr,nullptr);
        D3D11_BUFFER_DESC desc = {};
        desc.ByteWidth=16*sizeof(float);
        desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        ID3D11Buffer* buffer=nullptr;
        const HRESULT hr=device->CreateBuffer(&desc,nullptr,&buffer);
        if (FAILED(hr)) throw Coercri::DXError("Cannot allocate Okada fault constants",hr);
        constants.reset(buffer);
        context->ClearState();
        context->PSSetConstantBuffers(0,1,&buffer);
    }
    for (size_t k=0;k<initSetting.okada_faults.size();++k) {
        const auto& f=initSetting.okada_faults[k];
        if (!f.enabled || (!deformBottom && !initSetting.okadaGpu && f.rupture_time_s==0)) continue;
        const std::string path=dir+"/fault_"+std::to_string(k+1)+".bin";
        const double eastScale=metres*std::cos(f.lat_deg*rad);
        if (initSetting.okadaGpu) {
            const double dip=f.dip_deg*rad, strike=f.strike_deg*rad, rake=f.rake_deg*rad;
            const float params[] = {
                float(west-f.lon_deg),float(south-f.lat_deg),float(dlon),float(dlat),
                float(eastScale),float(metres),float(std::sin(strike)),float(std::cos(strike)),
                float(std::sin(dip)),float(std::cos(dip)),f.length_m*0.5f,f.width_m,
                float(std::max(200.0,f.depth_m-0.5*f.width_m*std::sin(dip))),
                float(f.slip_m*std::cos(rake)),float(f.slip_m*std::sin(rake)),0
            };
            context->UpdateSubresource(constants.get(),0,nullptr,params,0,0);
            drawFullscreenPass(context,mapNx,mapNy,faultVertex.get(),compute.get(),target.get());
            context->CopyResource(staging.get(),field.get());
            MapTexture mapped(*context,*staging);
            saveFault(path,mapNx,mapNy,static_cast<const float*>(mapped.msr.pData),mapped.msr.RowPitch/sizeof(float));
        } else {
            std::vector<float> fieldCPU(size_t(mapNx)*mapNy);
            for (int j=0;j<mapNy;++j) for (int i=0;i<mapNx;++i) {
                double x=west-f.lon_deg+i*dlon;
                if (x>180) x-=360;
                if (x< -180) x+=360;
                fieldCPU[size_t(j)*mapNx+i]=float(okada::vertical_displacement(x*eastScale,
                                                (south-f.lat_deg+j*dlat)*metres,f));
            }
            saveFault(path,mapNx,mapNy,fieldCPU.data(),mapNx);
        }
        ruptureMaps.emplace_back(f.rupture_time_s,path);
    }
    std::stable_sort(ruptureMaps.begin(),ruptureMaps.end(),
                     [](const auto& a,const auto& b){ return a.first<b.first; });
}

void ShallowWaterEngine::uploadRuptureTerrain()
{
    const UINT pitch = (GetIntSetting("mesh_size_x")+4)*3*sizeof(float);
    context->UpdateSubresource(m_psBottomTexture.get(),0,nullptr,&g_bottom[0],pitch,0);
    context->UpdateSubresource(m_psTerrainTexture.get(),0,nullptr,&g_terrain_heightfield[0],pitch,0);
}

void ShallowWaterEngine::applyDueRuptures(double time,int stateIndex)
{
    if (nextRupture==ruptureMaps.size() || ruptureMaps[nextRupture].first>time) return;
    const int nx=GetIntSetting("mesh_size_x"), ny=GetIntSetting("mesh_size_y");
    const bool deformBottom = initSetting.okadaBottomDeform;
    const int corner = deformBottom ? 1 : 0;
    auto data=readDueFaults(ruptureMaps,nextRupture,time,nx+corner,ny+corner);
    if (deformBottom) {
        // CPU bathymetry is also used by outputs, the camera and BSNQ
        // coefficients. The GPU still holds the old bed for the state pass.
        ApplyTerrainDeformation(data);
        data.resize(size_t(nx)*ny);
        for (int j=0;j<ny;++j) for (int i=0;i<nx;++i)
            data[size_t(j)*nx+i] = g_bottom[size_t(j+2)*(nx+4)+i+2].BA;
    }
    Coercri::ComPtrWrapper<ID3D11Texture2D> field;
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> view;
    D3D11_SUBRESOURCE_DATA src = {data.data(),UINT(nx*sizeof(float)),0};
    CreateTexture(device,nx,ny,&src,DXGI_FORMAT_R32_FLOAT,false,field,&view,nullptr);
    context->ClearState();
    ID3D11ShaderResourceView* inputs[] = {m_psSimTextureView[stateIndex].get(),
                                          m_psBottomTextureView.get(),view.get()};
    context->PSSetShaderResources(0,3,inputs);
    // The other ping-pong slot is scratch after the completed step. Bootstrap
    // regenerates its reconstructed state before the next flux evaluation.
    drawFullscreenPass(context,nx+4,ny+4,faultVertex.get(),faultApply.get(),m_psSimRenderTargetView[otherStateSlot(stateIndex)].get());
    context->ClearState();
    context->CopyResource(m_psSimTexture[stateIndex].get(),m_psSimTexture[otherStateSlot(stateIndex)].get());
    if (deformBottom) {
        uploadRuptureTerrain();
        if (initSetting.isBoussinesq) createTridiagonalCoefTextures();
    }
    bootstrap_needed=true;
    timeScheme=euler;
    ruptureEulerSteps=2;
    correction_steps_count=initSetting.correctionStepsNum;
}

ShallowWaterEngine::ShallowWaterEngine(ID3D11Device *device_,
                                       ID3D11DeviceContext *context_)
    : device(device_), context(context_), current_timestep(0), old_timestep(0), old_old_timestep(0), total_time(0)
{
    // create D3D objects
    StartupProgress::Stage startup("Compiling shaders (initial setup)...");
    createShadersAndInputLayout();
    startup.next("Creating Direct3D constant buffers...");
    createConstantBuffers();
    startup.next("Loading graphics textures and skybox...");
    loadGraphics();
    createWaterRenderStates();
    loadSkybox(2); // 2 is the default skybox.
    startup.finish();

    // remesh already initializes terrain and state. Avoid the extra FP32
    // w -> h -> w round trip so eta_init matches the first solver state.
    remesh(R_MESH);
    //moveCamera(0, 0, .5, 0, 0, 100, 100);
}

void ShallowWaterEngine::remesh(ResetType reset_type)
{
    if (haveMaxWave || maxWaveDirty) dumpMaxWaveToFile();
    m_psPeakStagingTexture.reset(nullptr);
    runPaths.clear();
    gaugeCsvStates.clear();
    maxWavePath.clear();
    maxDepthPath.clear();
    ensureOutputDirectory(resultDirectory());
    haveMaxWave = false;
    maxWaveDirty = false;
    StartupProgress::Stage progress("Creating mesh vertices and indices...");
    createMeshBuffers();
    progress.next("Creating simulation and boundary vertex buffers...");
    createSimBuffers();
    progress.next("Allocating terrain GPU textures...");
    createTerrainTexture();
    progress.finish();
    fillTerrainTextureLite();
    progress.next("Configuring display limits and output ranges...");
    setMinMaxSetting();
    if (initSetting.tomlCase) resolveGeographicRanges();
	//ST_: I added createShadersAndInputLayout to make all the shaders each time we remesh.
    progress.next("Compiling shaders (mesh setup)...");
	createShadersAndInputLayout();
    progress.finish();
	createSimTextures(reset_type);


	myTimestep_count = 0;
	initSetting.initialized_timesteps = false;
	total_time = 0;
    matrixOutputTime = 0;

}
int ShallowWaterEngine::st_getCountOfMatrices(int n){   //returns the number of matrices for Cyclic Reduction
    int countOfMatrices = 1;
	while (n > 1) {
		n /= 2;
		++countOfMatrices;
	}
	return countOfMatrices;
}

// void ShallowWaterEngine::dumpBathymetryToFile()
// {
// 	const int nx = GetIntSetting("mesh_size_x");
// 	const int ny = GetIntSetting("mesh_size_y");

// 	time_t timer = time(0);
// 	struct tm * now = localtime(&timer);
// 	std::ostringstream s;
// 	s << now->tm_year + 1900 << "-" << now->tm_mon + 1 << "-" << now->tm_mday << " " << now->tm_hour << "-" << now->tm_min << "-" << now->tm_sec;


// 	std::string fileName = initSetting.logPath + "/" + s.str() +".cbf";
// 	std::ofstream myfile;
// 	if (!myfile.is_open()){
// 		myfile.open (fileName.c_str(),std::ios::out | std::ios::app);
// 	}
// 	myfile << "[nx] " << nx << "\n";
// 	myfile << "[ny] " << ny << "\n";
// 	myfile << "\n" << "\n";
// 	myfile << "====================================" << "\n";

// 	for (int j = 2; j < ny + 2; ++j) {
// 		for (int i = 2; i < nx + 2; ++i) {
// 			float z = g_bottom[(nx+4) * j + i].BA;
// 			myfile << z << "\t" ;
// 		}
// 		myfile << "\n";
// 	}
// 	myfile.close();
// }
void ShallowWaterEngine::dumpBathymetryToFile()
{
    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");

    const GridOutputExtent extent(nx, ny);
    const int offset = extent.offset;
    const int pitch = nx + 4;
    const int nx_out = extent.nx;
    const int ny_out = extent.ny;

    const std::string stem = resultDirectory() + "/bathymetry_t_" + snapshotTimeTag(matrixOutputTime);
    const std::string fileName = reserveGroup(stem,{".cbf"}) + ".cbf";
    std::ofstream myfile;
    if (!myfile.is_open()) {
        myfile.open(fileName.c_str(), std::ios::out);
    }

    myfile << (initSetting.hasDomainGeo ? "[nlon] " : "[nx] ") << nx_out << "\n";
    myfile << (initSetting.hasDomainGeo ? "[nlat] " : "[ny] ") << ny_out << "\n";
    myfile << "\n" << "\n";
    myfile << "====================================" << "\n";

    for (int j = 0; j < ny_out; ++j) {
        for (int i = 0; i < nx_out; ++i) {
            float z = g_bottom[pitch * (j + offset) + i + offset].BA;
            myfile << z;
            if (i < nx_out - 1) myfile << "\t";
        }
        myfile << "\n";
    }

    myfile.close();
}

// Peak readback needs a matching RG32F staging texture. Create it only when
// output is requested, reuse it for checkpoints and manual inundation exports,
// and release it after flushing the old run on remesh.
ID3D11Texture2D* ShallowWaterEngine::peakStagingFor(ID3D11Texture2D* source)
{
    D3D11_TEXTURE2D_DESC desc;
    source->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_R32G32_FLOAT)
        throw std::runtime_error("Expected RG32F peak texture");
    if (auto* staging = m_psPeakStagingTexture.get()) {
        D3D11_TEXTURE2D_DESC stagingDesc;
        staging->GetDesc(&stagingDesc);
        if (stagingDesc.Width == desc.Width && stagingDesc.Height == desc.Height)
            return staging;
        m_psPeakStagingTexture.reset(nullptr);
    }
    CreateTexture(device, int(desc.Width), int(desc.Height), nullptr,
                  DXGI_FORMAT_R32G32_FLOAT, true, m_psPeakStagingTexture, nullptr, nullptr);
    return m_psPeakStagingTexture.get();
}

void ShallowWaterEngine::dumpInundationToFile(ID3D11DeviceContext *context, ID3D11Texture2D *tex)
{
 	const int nx = GetIntSetting("mesh_size_x");
	const int ny = GetIntSetting("mesh_size_y");

    // Read the G channel (h_max) of the active RG32F peak texture.
    ID3D11Texture2D* staging = peakStagingFor(tex);
    context->CopyResource(staging, tex);
    MapTexture m(*context, *staging);
    const PeakGridView grid{m.msr.pData, m.msr.RowPitch};


    const std::string stem = resultDirectory() + "/inundation_t_" + snapshotTimeTag(matrixOutputTime);
    const std::string fileName = reserveGroup(stem,{".txt"}) + ".txt";
	std::ofstream myfile;
	if (!myfile.is_open()){
		myfile.open (fileName.c_str(),std::ios::out | std::ios::app);
	}

	myfile << "[nx] " << nx << "\n";
	myfile << "[ny] " << ny << "\n";
	myfile << "\n" << "\n";
	myfile << "# This file contains the maximum depth of inundation on each point, in meters.";
	myfile << "\n" << "\n";
	myfile << "====================================" << "\n";

	for (int j = 2; j < ny + 2; ++j) {
		for (int i = 2; i < nx + 2; ++i) {
			myfile << grid.cell(i,j)[1] << "\t" ;
		}
		myfile << "\n";
	}
}

namespace {
std::string maxWaveBase()
{
    return runBase("max",resultDirectory()+"/eta_max",{".index.csv"});
}

// Replace the last complete file only after the new file closes successfully.
class PendingOutput {
public:
    explicit PendingOutput(const std::string& name)
        : destination(name), temp(name + "." + std::to_string(GetCurrentProcessId()) + ".tmp") {}
    ~PendingOutput() { std::remove(temp.c_str()); }
    void publish() {
        if (!MoveFileExA(temp.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING))
            throw std::runtime_error("Cannot replace " + destination);
    }
    const std::string destination, temp;
};
}

// Save the final cold-start state after all t=0 sources have been added.
void ShallowWaterEngine::dumpInitialEtaToFile(const float* ic, int nx, int ny)
{
    const auto path = initSetting.fullDomainOutput.empty()
        ? resultDirectory()+"/output_full.bin" : initSetting.fullDomainOutput;
    const OutputGridView grid{ic,size_t(nx+4)*4*sizeof(float)};
    // Use exactly the full-domain eta schema and index, without initial hu/hv.
    writeFullBin(path,0,0,0,grid,nx,ny,false);
}

// Xflux is dead after the boundary/reconstruction passes and is cleared
// before Pass 2. Exchange the whole texture/SRV/RTV triplet so the logical
// State slot and the reconstructed H slot retain their original cycle.
// This avoids a full-grid CopyResource and any new persistent texture.
void ShallowWaterEngine::swapStateWithFluxScratch(int stateIndex)
{
    m_psSimTexture[stateIndex].swap(m_psSimTexture[TEX_XFLUX]);
    m_psSimTextureView[stateIndex].swap(m_psSimTextureView[TEX_XFLUX]);
    m_psSimRenderTargetView[stateIndex].swap(m_psSimRenderTargetView[TEX_XFLUX]);
}

// Intermediate corrector states and interactive wave additions do not
// advance peak history, but still need a mask from the updated state.
void ShallowWaterEngine::refreshStateWetDryMask(int stateIndex)
{
    const int nx=GetIntSetting("mesh_size_x"),ny=GetIntSetting("mesh_size_y");
    context->ClearState();
    ID3D11ShaderResourceView* inputs[]={m_psSimTextureView[stateIndex].get(),m_psBottomTextureView.get()};
    context->PSSetShaderResources(0,2,inputs);
    ID3D11Buffer* cst=m_psSimConstantBuffer.get();
    context->PSSetConstantBuffers(0,1,&cst);
    drawFullscreenPass(context,nx+4,ny+4,peakVertex.get(),stateWetDryMaskPixel.get(),
                  m_psSimRenderTargetView[TEX_XFLUX].get());
    context->ClearState();
    swapStateWithFluxScratch(stateIndex);
}

void ShallowWaterEngine::updatePeak(int stateIndex, bool resetDepth)
{
    const int nx=GetIntSetting("mesh_size_x"),ny=GetIntSetting("mesh_size_y");
    context->ClearState();
    ID3D11ShaderResourceView* inputs[]={m_psSimTextureView[stateIndex].get(),m_psBottomTextureView.get()};
    context->PSSetShaderResources(0,2,inputs);
    ID3D11ShaderResourceView* previous=m_psSimTextureView[peak_index].get();
    context->PSSetShaderResources(17,1,&previous);
    ID3D11Buffer* cst=m_psSimConstantBuffer.get();
    context->PSSetConstantBuffers(0,1,&cst);
    drawFullscreenPass(context,nx+4,ny+4,peakVertex.get(),
                  resetDepth ? peakResetDepthPixel.get() : peakPixel.get(),
                  m_psSimRenderTargetView[peak_scratch_index].get(),
                  m_psSimRenderTargetView[TEX_XFLUX].get());
    context->ClearState();
    // Both outputs become the next read textures without full-grid copies.
    std::swap(peak_index, peak_scratch_index);
    swapStateWithFluxScratch(stateIndex);
    // A manual depth reset also changes the exported h_max channel.
    if (initSetting.saveMaxWave) maxWaveDirty=true;
}

void ShallowWaterEngine::writeMaxWaveCheckpoint()
{
    ID3D11Texture2D* peaks = m_psSimTexture[peak_index].get();
    D3D11_TEXTURE2D_DESC desc;
    peaks->GetDesc(&desc);
    const GridOutputExtent extent(int(desc.Width) - 4, int(desc.Height) - 4);
    const auto etaStem = resultDirectory()+"/eta_max";
    const auto base = maxWaveBase();
    const auto depthBase = resultDirectory()+"/h_max"+base.substr(etaStem.size());
    const auto tag = "_t_" + snapshotTimeTag(matrixOutputTime) + ".bin";
    const auto paths = reservePaths([&](unsigned suffix) {
        return std::vector<std::string>{numberedStem(base,suffix)+tag,
                                        numberedStem(depthBase,suffix)+tag};
    });
    const std::string nextMax = paths[0], nextDepth = paths[1];
    try {
        PendingOutput peakFile(nextMax), depthFile(nextDepth), indexFile(base+".index.csv");
        std::ofstream peak(peakFile.temp,std::ios::binary|std::ios::trunc);
        std::ofstream depth(depthFile.temp,std::ios::binary|std::ios::trunc);
        if (!peak || !depth) throw std::runtime_error("Cannot open maximum grid output");
        writeGridHeader(peak,extent.nx,extent.ny,matrixOutputTime);
        writeGridHeader(depth,extent.nx,extent.ny,matrixOutputTime);
        ID3D11Texture2D* staging = peakStagingFor(peaks);
        context->CopyResource(staging, peaks);
        {
            MapTexture map(*context, *staging);
            const PeakGridView grid{map.msr.pData,map.msr.RowPitch};
            std::vector<float> etaRow(extent.nx), depthRow(extent.nx);
            for (int j=0; j<extent.ny; ++j) {
                const float* src = grid.cell(extent.offset,j+extent.offset);
                for (int i=0; i<extent.nx; ++i) {
                    etaRow[i] = src[2*i];
                    depthRow[i] = src[2*i+1];
                }
                writeFloatRow(peak,etaRow);
                writeFloatRow(depth,depthRow);
            }
        }
        peak.close(); depth.close();
        if (!peak || !depth) throw std::runtime_error("Cannot finish maximum grid output");
        // Index identifies the current complete cumulative checkpoint.
        std::ofstream index(indexFile.temp,std::ios::trunc);
        index.imbue(std::locale::classic());
        index << "time,timestep,file,nx,ny,h_max_file,snapshot_time\n";
        index << std::setprecision(17) << total_time << ',' << timestep_count-1 << ','
              << csvField(nextMax) << ',' << extent.nx << ',' << extent.ny << ','
              << csvField(nextDepth) << ',' << matrixOutputTime << '\n';
        index.close();
        if (!index) throw std::runtime_error("Cannot finish maximum grid index");
        peakFile.publish();
        depthFile.publish();
        indexFile.publish();
    } catch (...) {
        DeleteFileA(nextMax.c_str());
        DeleteFileA(nextDepth.c_str());
        throw;
    }
    // Keep only the latest checkpoint of this run, as before. Never remove
    // files from a previous run; replace only after both new grids publish.
    if (!maxWavePath.empty()) DeleteFileA(maxWavePath.c_str());
    if (!maxDepthPath.empty()) DeleteFileA(maxDepthPath.c_str());
    maxWavePath = nextMax;
    maxDepthPath = nextDepth;
    haveMaxWave = true;
    maxWaveDirty = false;
    lastMaxWaveSave = GetTickCount64();
}

void ShallowWaterEngine::dumpMaxWaveToFile()
{
    if (!haveMaxWave && !maxWaveDirty) return; // maximum output disabled
    // Checkpoints are already in the final binary format; no CBF conversion.
    if (maxWaveDirty) writeMaxWaveCheckpoint();
}

void ShallowWaterEngine::newTerrainSettings()
{
    fillTerrainTexture();
}

// Project a point on eta=0 with the same view and perspective as tex_to_clip.
bool ShallowWaterEngine::projectSeaLevel(double x, double y, float& px, float& py) const
{
    const double dx = x - camera_x, dy = y - camera_y;
    const double right = cos(yaw) * dx - sin(yaw) * dy;
    const double horizontal = sin(yaw) * dx + cos(yaw) * dy;
    const double forward = cos(pitch) * horizontal - sin(pitch) * camera_z;
    if (!(forward > near_plane_dist && forward < far_plane_dist)) return false;
    const double up = -sin(pitch) * horizontal - cos(pitch) * camera_z;
    const double cx = right * xpersp / forward, cy = up * ypersp / forward;
    if (!(std::abs(cx) <= 1 && std::abs(cy) <= 1) || vp_width <= 0 || vp_height <= 0) return false;
    px = float((1 + cx) * 0.5 * vp_width);
    py = float((1 - cy) * 0.5 * vp_height);
    return true;
}

namespace {
void cameraPerspective(int vw, int vh, float& xp, float& yp)
{
    const float fov = GetSetting("fov"); // horizontal field of view in degrees
    const float fov_r = fov / 45.0f * std::atan(1.0f);
    xp = 1.0f / std::tan(fov_r * 0.5f);
    yp = float(std::max(1, vw)) / float(std::max(1, vh)) * xp;
}
}

float ShallowWaterEngine::cameraGroundClearance() const
{
    const float dx = GetSetting("valley_width") / std::max(1.0f, GetSetting("mesh_size_x") - 1.0f);
    const float dy = GetSetting("valley_length") / std::max(1.0f, GetSetting("mesh_size_y") - 1.0f);
    return std::max(0.001f, 0.5f * std::min(dx, dy));
}

void ShallowWaterEngine::getFixedViewCamera(float& x, float& y, float& z,
                                           float& yaw_, float& pitch_, int vw, int vh) const
{
    float xp, yp;
    cameraPerspective(vw, vh, xp, yp);
    const float width = GetSetting("valley_width");
    const float length = GetSetting("valley_length");
    const float scale = GetSetting("Vertical Scale");
    const float top = std::max(initSetting.max_positive_bathy, initSetting.stillWaterElevation) * scale;
    // Fit both projected spans, with the same margin for fixed and initial free view.
    const float distance = 0.51f * std::max(width * xp, length * yp);
    x = 0.0f;
    y = length * 0.5f;
    z = top + std::max(distance, 2.0f * cameraGroundClearance());
    pitch_ = -2.0f * std::atan(1.0f);
    yaw_ = 0.0f;
}

void ShallowWaterEngine::moveCamera(float x, float y, float z, float yaw_, float pitch_, int vw, int vh, bool fixedView)
{
    pitch = pitch_;
    yaw = yaw_;
    camera_x = x;
    camera_y = y;
    camera_z = z;
    vp_width = vw;
    vp_height = vh;

    if (fixedView)
        getFixedViewCamera(camera_x, camera_y, camera_z, yaw, pitch, vw, vh);

    cameraPerspective(vw, vh, xpersp, ypersp);

    // Fit the view-depth interval of the domain's bounding box. A fixed
    // five-domain-width far plane clips distant views; expanding it alone
    // also wastes depth precision. Use an adaptive near/far pair instead.
    const double width = GetSetting("valley_width");
    const double length = GetSetting("valley_length");
    const double span = std::max(width, length);
    const double scale = GetSetting("Vertical Scale");
    const double clearance = cameraGroundClearance();
    const double margin = std::max(0.02 * span, std::max(100.0 * std::abs(scale), 4.0 * clearance));
    const double sea_z = double(initSetting.stillWaterElevation) * scale;
    const double top = std::max(double(initSetting.max_positive_bathy) * scale, sea_z) + margin;
    const double bottom = std::min(double(initSetting.min_negative_bathy) * scale, sea_z) - margin;

    // Camera forward axis, consistent with projectSeaLevel and tex_to_clip.
    const double fx = std::cos(double(pitch)) * std::sin(double(yaw));
    const double fy = std::cos(double(pitch)) * std::cos(double(yaw));
    const double fz = std::sin(double(pitch));
    const double centerDepth = fx * (-double(camera_x))
        + fy * (0.5 * length - double(camera_y))
        + fz * (0.5 * (top + bottom) - double(camera_z));
    const double halfDepth = std::abs(fx) * 0.5 * width
        + std::abs(fy) * 0.5 * length
        + std::abs(fz) * 0.5 * (top - bottom);

    // If the entire domain is ahead of the camera, move the near plane
    // farther out without clipping it (important for FP32 and depth precision).
    const double firstDepth = centerDepth - halfDepth;
    const double lastDepth = centerDepth + halfDepth;
    near_plane_dist = float(std::max(clearance, 0.5 * firstDepth));
    // No fixed upper distance: the far plane follows the farthest domain point.
    far_plane_dist = float(std::max(double(near_plane_dist) + margin,
                                    std::max(span, lastDepth + margin)));

    fillConstantBuffers();
}

void ShallowWaterEngine::timestep()
{
    ///// Allow only a certain number of timesteps for debugging
#if 0
	static bool debug_flag = true;

	if(timestep_count == 0){
		debug_flag = true;
	}
	if (debug_flag) return;
#endif
    /////////////////////////////////////
    /*
	boost::shared_ptr<Coercri::Timer> timer(new Coercri::GenericTimer);

	float tr=GetSetting("time_ratio");
	float ta=GetSetting("time_acceleration");
	float myAlpha=(tr-ta);
	if (myAlpha<1){
		myAlpha=abs(myAlpha)*myAlpha;
	}

	myDelay+=myAlpha*(realworld_timestep-myDelay)/100.0f;
	if(myDelay<0){
		myDelay=0;
	}
	*/
	//timer->sleepMsec(1000.0f*myDelay);

    // Initial eta/range grids were written directly from the CPU state if enabled.
    // Gauges are resolved/placed after initialization, so keep their t=0 readback.
    if (timestep_count == 1 && total_time == 0 && initSetting.tomlCase && initSetting.doLog) {
        st_DumpToFile(context,m_psFullSizeStagingTexture.get(),m_psSimTexture[sim_idx].get(),
                      m_gaugeStaging.get(),GetIntSetting("mesh_size_x"),GetIntSetting("mesh_size_y"),
                      0,0,0,true,false,false,false);
    }
    if (timestep_count == 1 && total_time == 0 && !initSetting.tomlCase &&
        initSetting.interactiveGaugeCount > 0)
        recordGaugeSnapshot(m_psSimTexture[sim_idx].get(), 0, 0);

    // Get some resource pointers
    const bool useCorrector = CorrectorEnabled();
    ID3D11Buffer * cst_buf = m_psSimConstantBuffer.get();

    ID3D11ShaderResourceView * bottom_tex = m_psBottomTextureView.get();
	ID3D11ShaderResourceView * metric_tex = m_psMetricTextureView.get(); // jewon
    ID3D11ShaderResourceView * new_state_or_h_tex = m_psSimTextureView[otherStateSlot(sim_idx)].get();
	ID3D11ShaderResourceView * old_state_tex = m_psSimTextureView[sim_idx].get();
	ID3D11ShaderResourceView * old_gradients_tex = m_psSimTextureView[old_index].get();
	ID3D11ShaderResourceView * old_old_gradients_tex = m_psSimTextureView[old_old_index].get();
	ID3D11ShaderResourceView * scratch_gradients_tex = m_psSimTextureView[scratch_index].get();
	ID3D11ShaderResourceView * st_RHS_tex = st_psRHSTextureView.get();
	ID3D11ShaderResourceView * u_tex = m_psSimTextureView[TEX_U].get();
    ID3D11ShaderResourceView * v_tex = m_psSimTextureView[TEX_V].get();
    ID3D11ShaderResourceView * xflux_tex = m_psSimTextureView[TEX_XFLUX].get();
    ID3D11ShaderResourceView * yflux_tex = m_psSimTextureView[TEX_YFLUX].get();
	ID3D11ShaderResourceView * effective_depth_tex = m_psSimTextureView[TEX_EFFECTIVE_DEPTH].get();
	ID3D11ShaderResourceView* xfluxG_tex = m_psSimTextureView[TEX_XFLUX_G].get();
	ID3D11ShaderResourceView* yfluxG_tex = m_psSimTextureView[TEX_YFLUX_G].get();

	ID3D11RenderTargetView * new_state_or_h_target = m_psSimRenderTargetView[otherStateSlot(sim_idx)].get();
    ID3D11RenderTargetView * old_gradients_target = m_psSimRenderTargetView[old_index].get();
	ID3D11RenderTargetView * old_old_gradients_target = m_psSimRenderTargetView[old_old_index].get();
    ID3D11RenderTargetView * scratch_gradients_target = m_psSimRenderTargetView[scratch_index].get();
	ID3D11RenderTargetView * st_RHS_target = st_psRHSRenderTargetView.get();
    ID3D11RenderTargetView * u_target = m_psSimRenderTargetView[TEX_U].get();
    ID3D11RenderTargetView * v_target = m_psSimRenderTargetView[TEX_V].get();
    ID3D11RenderTargetView * xflux_target = m_psSimRenderTargetView[TEX_XFLUX].get();
    ID3D11RenderTargetView * yflux_target = m_psSimRenderTargetView[TEX_YFLUX].get();
	ID3D11RenderTargetView * effective_depth_target = m_psSimRenderTargetView[TEX_EFFECTIVE_DEPTH].get();
	ID3D11RenderTargetView* xfluxG_target = m_psSimRenderTargetView[TEX_XFLUX_G].get();
	ID3D11RenderTargetView* yfluxG_target = m_psSimRenderTargetView[TEX_YFLUX_G].get();

    // Common Settings

    context->ClearState();

    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetInputLayout(m_psSimInputLayout.get());

    context->VSSetShader(m_psSimVertexShader.get(), 0, 0);

    D3D11_VIEWPORT vp;
    memset(&vp, 0, sizeof(vp));
    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");
    vp.Width = float(nx + 4);
    vp.Height = float(ny + 4);
    vp.MinDepth = 0;
    vp.MaxDepth = 1;
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    context->RSSetViewports(1, &vp);

    context->VSSetConstantBuffers(0, 1, &cst_buf);
    context->PSSetConstantBuffers(0, 1, &cst_buf);
	setTimeIntegrationScheme(context,&timeScheme,m_psTimeIntegrationConstantBuffer.get());

    ID3D11Buffer *vert_buf;
    const UINT stride = 8;
    const UINT offset = 0;

    ID3D11ShaderResourceView *pNULL = 0;

	const int countOfMatricesXdirection = st_getCountOfMatrices(nx);
	const int countOfMatricesYdirection = st_getCountOfMatrices(ny);

    // Pass 1 must read the final, mask-refreshed State, not the temporary
    // State produced by Pass 3 or the boundary shaders. Reconstruct once
    // per RHS evaluation, after obtaining the current State SRV/RTV slots.
    const auto reconstructFaces = [&]() {
        // read: old_state; bottom; metric
        // write: h, u, v, effective depth (hx, hy)
		const float clear0[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		context->ClearRenderTargetView(m_psSimRenderTargetView[TEX_EFFECTIVE_DEPTH].get(), clear0);

        vert_buf = m_psSimVertexBuffer11.get();
        context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

		ID3D11RenderTargetView * p1_tgt[] = { new_state_or_h_target, u_target, v_target, effective_depth_target};
		context->OMSetRenderTargets(4, &p1_tgt[0], 0);

        context->PSSetShader(m_psSimPixelShader[0].get(), 0, 0);
        context->PSSetShaderResources(0, 1, &old_state_tex);
        context->PSSetShaderResources(1, 1, &bottom_tex);
        if (!initSetting.isCartesianGrid)
            context->PSSetShaderResources(18, 1, &metric_tex);

        context->Draw(6, 0);
    };

    if (bootstrap_needed) {
        StartupProgress::Stage reconstruction("Initial cell-face reconstruction (Pass 1, GPU submission)...");
        reconstructFaces();
        bootstrap_needed = false;
    } else {
        reconstructFaces();
    }

    // Pass 2
    // read: h, u, v, current State, bottom
    // write: xflux, yflux, gravitational fluxes

	// xflux and yflux are used as scratch texture elsewhere. Here we reset them to (0,0,0,0). Note that D1x[0] and D1y[0] are never used in this code, so they are all (0,0,0,0).
	// context->CopyResource(m_psSimTexture[TEX_XFLUX].get(),
	// 					  st_psTriDigTexture_D1x[0].get());
	// context->CopyResource(m_psSimTexture[TEX_YFLUX].get(),
	// 					  st_psTriDigTexture_D1y[0].get());
	// context->CopyResource(m_psSimTexture[TEX_YFLUX_G].get(),
	// 					  st_psTriDigTexture_D1x[0].get());
	const float clear0[4] = { 0.0f, 0.0f, 0.0f, 0.0f }; // jewon boussinesq
	context->ClearRenderTargetView(m_psSimRenderTargetView[TEX_XFLUX].get(), clear0);
	context->ClearRenderTargetView(m_psSimRenderTargetView[TEX_YFLUX].get(), clear0);
	context->ClearRenderTargetView(m_psSimRenderTargetView[TEX_XFLUX_G].get(), clear0);
	context->ClearRenderTargetView(m_psSimRenderTargetView[TEX_YFLUX_G].get(), clear0);

    vert_buf = m_psSimVertexBuffer10.get();
    context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

    // Release Pass 1 render targets before binding H/U/V as SRVs.
    ID3D11RenderTargetView * p2_tgt[] = {xflux_target, yflux_target, xfluxG_target, yfluxG_target};
    context->OMSetRenderTargets(4, &p2_tgt[0], 0);

    context->PSSetShaderResources(0, 1, &new_state_or_h_tex);
    context->PSSetShaderResources(1, 1, &u_tex);
    context->PSSetShaderResources(2, 1, &v_tex);
    // Pass 2 is coordinate-independent and does not sample the metric.
    // Existing State/Bottom resources at the Pass 2-only t19/t20 aliases.
    ID3D11ShaderResourceView* p2_wetdry_inputs[] = {old_state_tex, bottom_tex};
    context->PSSetShaderResources(19, 2, p2_wetdry_inputs);

    context->PSSetShader(m_psSimPixelShader[1].get(), 0, 0);

    context->Draw(6, 0);

    // Do not retain the aliases into subsequent passes or State-slot swaps.
    ID3D11ShaderResourceView* p2_wetdry_nulls[] = {nullptr, nullptr};
    context->PSSetShaderResources(19, 2, p2_wetdry_nulls);

	// Pass 3
    // read: old_state, bottom, xflux, yflux, effective depth
    // write: new_state

    // Pass 2 still has the reconstructed H texture bound at t0. Release it
    // BEFORE clearing or rebinding the same resource as the new-State RTV.
    context->PSSetShaderResources(0, 1, &pNULL);
    context->ClearRenderTargetView(new_state_or_h_target, clear0);

	vert_buf = m_psSimVertexBuffer00.get();
    context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

    // The NLSW Pass 3 shader has only two MRT outputs.
    ID3D11RenderTargetView* p3_tgt[] = {new_state_or_h_target, scratch_gradients_target, nullptr};
    if (initSetting.isBoussinesq)
        p3_tgt[2] = m_psSimRenderTargetView[F_G_star_scratch_index].get();
    context->OMSetRenderTargets(initSetting.isBoussinesq ? 3 : 2, p3_tgt, nullptr);
	context->PSSetShader(m_psSimPixelShader[2].get(), 0, 0);

	//TODO: remove these, taking care if they are used anywhere else.
	if(firstTimeStep){
		firstTimeStep = false;
		secondTimeStep = true;
	}
	else if (secondTimeStep){
		secondTimeStep = false;
	}

	// ID3D11ShaderResourceView * ABCx_tex = st_psTriDigTextureView_ABCx[0].get();
	// ID3D11ShaderResourceView * ABCy_tex = st_psTriDigTextureView_ABCy[0].get();
    context->PSSetShaderResources(0, 1, &old_state_tex);
    context->PSSetShaderResources(1, 1, &bottom_tex);
    context->PSSetShaderResources(2, 1, &xflux_tex);
    context->PSSetShaderResources(3, 1, &yflux_tex);
	context->PSSetShaderResources(4, 1, &old_gradients_tex);
	context->PSSetShaderResources(5, 1, &old_old_gradients_tex);

	ID3D11ShaderResourceView* ABCx_tex = nullptr; // jewon
	ID3D11ShaderResourceView* ABCy_tex = nullptr;
	if (initSetting.isBoussinesq) {
		ABCx_tex = st_psTriDigTextureView_ABCx[0].get();
		ABCy_tex = st_psTriDigTextureView_ABCy[0].get();
		context->PSSetShaderResources(6, 1, &ABCx_tex);
		context->PSSetShaderResources(7, 1, &ABCy_tex);
        ID3D11ShaderResourceView* fgHistory[] = {
            m_psSimTextureView[F_G_star_old_index].get(),
            m_psSimTextureView[F_G_star_old_old_index].get()
        };
        context->PSSetShaderResources(8, 2, fgHistory);
    }
	context->PSSetShaderResources(13, 1, &effective_depth_tex); // SOON
	context->PSSetShaderResources(14, 1, &xfluxG_tex); // SOON
	context->PSSetShaderResources(15, 1, &yfluxG_tex); // SOON
    if (!initSetting.isCartesianGrid)
        context->PSSetShaderResources(18, 1, &metric_tex);
    if (useCorrector && timeScheme == corrector)
    {
        ID3D11ShaderResourceView* predicted_gradients_tex = m_psSimTextureView[predicted_index].get();
        context->PSSetShaderResources(10, 1, &predicted_gradients_tex);
        if (initSetting.isBoussinesq) {
            ID3D11ShaderResourceView* fgPredicted = m_psSimTextureView[F_G_star_predicted_index].get();
            context->PSSetShaderResources(11, 1, &fgPredicted);
        }
		ID3D11ShaderResourceView * current_state = m_psSimTextureView[TEX_CURRENT_STATE].get();
		context->PSSetShaderResources(12, 1, &current_state);
	}

    context->Draw(6, 0);

    // Only a subsequent corrector consumes these predictor snapshots.
    if (useCorrector && (timeScheme == predictor || timeScheme == predictor_adaptive)) {
		context->CopyResource(m_psSimTexture[predicted_index].get(),
							  m_psSimTexture[scratch_index].get());
        if (initSetting.isBoussinesq) {
            context->CopyResource(m_psSimTexture[F_G_star_predicted_index].get(),
                                  m_psSimTexture[F_G_star_scratch_index].get());
        }

		context->CopyResource(m_psSimTexture[TEX_CURRENT_STATE].get(),
							  m_psSimTexture[sim_idx].get());
	}


	if (initSetting.isBoussinesq) { // jewon removing boussinesq

	// Run cyclic reduce on D1x (0) and get D1x(1). D1x(0) is read from new_state_or_h_tex
	//Note that here we have already set ABCx_tex = st_psTriDigTextureView_ABCx[0].get();

	ID3D11RenderTargetView * D1x_target = st_psTriDigRenderTargetView_D1x[1].get();

    vert_buf = st_psCyclicReductionX_VertexBuffer[1].get();
	context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
	ID3D11RenderTargetView * p4_tgt[] = {D1x_target,0};
	context->OMSetRenderTargets(2, &p4_tgt[0], 0);
	context->PSSetShader(st_psCyclicReduceDx_PixelShader.get(), 0, 0);
	context->PSSetShaderResources(6, 1, &ABCx_tex);
	context->PSSetShaderResources(1, 1, &new_state_or_h_tex);

	context->Draw(6, 0);

	// Run cyclic reduce on rest of D1x (i) and get D1x(i+1)

	for(int i=2;i<countOfMatricesXdirection;++i){
		//getting some pointers to resources and targets!
		ID3D11ShaderResourceView * ABCx_tex = st_psTriDigTextureView_ABCx[i-1].get();
		ID3D11ShaderResourceView * D1x_tex = st_psTriDigTextureView_D1x[i-1].get();

		ID3D11RenderTargetView * D1x_target = st_psTriDigRenderTargetView_D1x[i].get();

        vert_buf = st_psCyclicReductionX_VertexBuffer[i].get();
		context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
		ID3D11RenderTargetView * p4_tgt[] = {D1x_target,0};
		context->OMSetRenderTargets(2, &p4_tgt[0], 0);
		context->PSSetShader(st_psCyclicReduceDx_PixelShader.get(), 0, 0);
		context->PSSetShaderResources(6, 1, &ABCx_tex);
		context->PSSetShaderResources(1, 1, &D1x_tex);

		context->Draw(6, 0);
    }

	// Run cyclic reduce on D1y(0) and get D1y(1). D1y(0) is read from new_state_or_h_tex
	// Note that here we have ABCy_tex = st_psTriDigTextureView_ABCy[0].get();

	ID3D11RenderTargetView * D1y_target = st_psTriDigRenderTargetView_D1y[1].get();

    vert_buf = st_psCyclicReductionY_VertexBuffer[1].get();
	context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
	ID3D11RenderTargetView * D1y_tgt[] = {D1y_target,0};
	context->OMSetRenderTargets(2, &D1y_tgt[0], 0);
	context->PSSetShader(st_psCyclicReduceDy_PixelShader.get(), 0, 0);
	context->PSSetShaderResources(7, 1, &ABCy_tex);
	context->PSSetShaderResources(1, 1, &new_state_or_h_tex);

	context->Draw(6, 0);

	// Run cyclic reduce on rest of D1y (i) and get D1y(i+1)

	for(int i=2;i<countOfMatricesYdirection;++i){

		//getting some pointers to resources and targets!
		ID3D11ShaderResourceView * ABCy_tex = st_psTriDigTextureView_ABCy[i-1].get();
		ID3D11ShaderResourceView * D1y_tex = st_psTriDigTextureView_D1y[i-1].get();

		ID3D11RenderTargetView * D1y_target = st_psTriDigRenderTargetView_D1y[i].get();

        vert_buf = st_psCyclicReductionY_VertexBuffer[i].get();
		context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
		ID3D11RenderTargetView * p4_tgt[] = {D1y_target,0};
		context->OMSetRenderTargets(2, &p4_tgt[0], 0);
		context->PSSetShader(st_psCyclicReduceDy_PixelShader.get(), 0, 0);
		context->PSSetShaderResources(7, 1, &ABCy_tex);
		context->PSSetShaderResources(1, 1, &D1y_tex);

		context->Draw(6, 0);
    }

	//Backward Substitution
	//solving for x, the first step. x direction
	//getting some pointers to resources and targets!
	int myIndex=countOfMatricesXdirection-1;
	ABCx_tex = st_psTriDigTextureView_ABCx[myIndex].get();
	ID3D11ShaderResourceView * D1x_tex = st_psTriDigTextureView_D1x[myIndex].get();
	ID3D11ShaderResourceView * Xx_tex = st_psTriDigTextureView_D1x[myIndex+1].get(); //This is the first step, so we dont have X(i+1), but since a=c=0 for this step, it is safe to pass anything. Try passing null.
	ID3D11RenderTargetView * Xx_target = st_psTriDigRenderTargetView_D1xCopy[myIndex].get();

	vert_buf = st_psCyclicReductionX_VertexBuffer[myIndex].get();
	context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
	ID3D11RenderTargetView * p5_tgt[] = {Xx_target,0};
	context->OMSetRenderTargets(2, &p5_tgt[0], 0);
	context->PSSetShader(st_psCyclicSubstituteXx_PixelShader.get(), 0, 0);
	context->PSSetShaderResources(6, 1, &ABCx_tex);
	context->PSSetShaderResources(1, 1, &D1x_tex);
	context->PSSetShaderResources(2, 1, &Xx_tex);
	context->Draw(6, 0);

	// solving for x, the rest of steps.
	for(int i=countOfMatricesXdirection-1-1;i>=0;--i){
	//getting some pointers to resources and targets!
		ABCx_tex = st_psTriDigTextureView_ABCx[i].get();
		if(i!=0){
			D1x_tex = st_psTriDigTextureView_D1x[i].get();
		}
		else{
			D1x_tex = m_psSimTextureView[otherStateSlot(sim_idx)].get();
		}

		Xx_tex = st_psTriDigTextureView_D1xCopy[i+1].get(); // this is i+1, because we pass the Xx from the previous step as the resource.
		Xx_target = st_psTriDigRenderTargetView_D1xCopy[i].get();

		vert_buf = st_psCyclicReductionX_VertexBuffer[i].get();
		context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
		ID3D11RenderTargetView * p6_tgt[] = {Xx_target,0 };
		context->OMSetRenderTargets(2, &p6_tgt[0], 0);
		context->PSSetShader(st_psCyclicSubstituteXx_PixelShader.get(), 0, 0); // shader is set before, we don't need to do it here. done for clarity.
		context->PSSetShaderResources(6, 1, &ABCx_tex);
		context->PSSetShaderResources(1, 1, &D1x_tex);
		context->PSSetShaderResources(2, 1, &Xx_tex);
		context->Draw(6, 0);
    }
	// Backward Substitution
	// solving for X, the first step. y direction
	//getting some pointers to resources and targets!
	myIndex=countOfMatricesYdirection-1;
	ABCy_tex = st_psTriDigTextureView_ABCy[myIndex].get();
	ID3D11ShaderResourceView * D1y_tex = st_psTriDigTextureView_D1y[myIndex].get();
	ID3D11ShaderResourceView * Xy_tex = st_psTriDigTextureView_D1y[myIndex+1].get(); //This is the first step, so we dont have X(i+1), but since a=c=0 for this step, it is safe to pass anything. Try passing null.
	ID3D11RenderTargetView * Xy_target = st_psTriDigRenderTargetView_D1yCopy[myIndex].get();

	vert_buf = st_psCyclicReductionY_VertexBuffer[myIndex].get();
	context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
	ID3D11RenderTargetView * Xy_tgt[] = {Xy_target,0};
	context->OMSetRenderTargets(2, &Xy_tgt[0], 0);
	context->PSSetShader(st_psCyclicSubstituteXy_PixelShader.get(), 0, 0);
	context->PSSetShaderResources(7, 1, &ABCy_tex);
	context->PSSetShaderResources(1, 1, &D1y_tex);
	context->PSSetShaderResources(3, 1, &Xy_tex);
	context->Draw(6, 0);

	// solving for X, the rest of steps in y direction.
	for(int i=countOfMatricesYdirection-1-1;i>=0;--i){
	//getting some pointers to resources and targets!
		ABCy_tex = st_psTriDigTextureView_ABCy[i].get();

		if(i!=0){
			D1y_tex = st_psTriDigTextureView_D1y[i].get();
		}
		else{
			D1y_tex = m_psSimTextureView[otherStateSlot(sim_idx)].get();
		}

		Xy_tex = st_psTriDigTextureView_D1yCopy[i+1].get(); // this is i+1, because we pass the Xy from the previous step as the resource.
		Xy_target = st_psTriDigRenderTargetView_D1yCopy[i].get();

		vert_buf = st_psCyclicReductionY_VertexBuffer[i].get();
		context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
		ID3D11RenderTargetView * p6_tgt[] = {Xy_target,0 };
		context->OMSetRenderTargets(2, &p6_tgt[0], 0);
		context->PSSetShader(st_psCyclicSubstituteXy_PixelShader.get(), 0, 0); // shader is set before, we don't need to do it here. done for clarity.
		context->PSSetShaderResources(7, 1, &ABCy_tex);
		context->PSSetShaderResources(1, 1, &D1y_tex);
		context->PSSetShaderResources(3, 1, &Xy_tex);
		context->Draw(6, 0);
    }

//////////////////////////////
	// Copy values found for X (hu,hv) from Xx and Xy back to new_state_or_h_tex.
	Xx_tex = st_psTriDigTextureView_D1xCopy[0].get();
	Xy_tex = st_psTriDigTextureView_D1yCopy[0].get();
	vert_buf =st_psCyclicReductionX_VertexBuffer[0].get(); // [0] vertexbuffer is the same for x and y directions. so we can use either one.
    context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

	context->CopyResource(st_psRHSTexture.get(),
						  m_psSimTexture[otherStateSlot(sim_idx)].get());  // new_state_or_h. We can not set the target and the resource to new_state_or_h at the same time. Here I make a copy.
	context->OMSetRenderTargets(2, &p3_tgt[0], 0);  //this is the p3_tgt, defined before. p3_tgt[] = { new_state_or_h_target, 0 }
    context->PSSetShader(st_psCopyFromXxandXyPixelShader.get(), 0, 0);
	context->PSSetShaderResources(0, 1, &st_RHS_tex);
	context->PSSetShaderResources(2, 1, &Xx_tex);
	context->PSSetShaderResources(3, 1, &Xy_tex);
	context->Draw(6, 0);

	} // end of if boussinesq

    // Boundary Conditions
	createBoundaryShaders();

    BoundaryConstBuffer cb;
	cb.PI = PI;
    cb.boundary_epsilon = CalcEpsilon();
	cb.boundary_nx = nx + 4;
	cb.boundary_ny = ny + 4;
	cb.dx = GetSetting("valley_width") / (nx-1);
	cb.dy = GetSetting("valley_length") / (ny-1);

	cb.northBoundaryWidth = initSetting.northBoundary.width;
	cb.eastBoundaryWidth  = initSetting.eastBoundary.width;
	cb.westBoundaryWidth  = initSetting.westBoundary.width;
	cb.southBoundaryWidth = initSetting.southBoundary.width;

	cb.northSeaLevel = initSetting.northBoundary.waterLevel;
	cb.eastSeaLevel  = initSetting.eastBoundary.waterLevel;
	cb.westSeaLevel  = initSetting.westBoundary.waterLevel;
	cb.southSeaLevel = initSetting.southBoundary.waterLevel;

	if (initSetting.eastBoundary.type == "UniformTimeSeries") {
		float temp_eta = 0, temp_hu = 0, temp_hv = 0;
		eastUniformTimeSeries(temp_eta, temp_hu, temp_hv, total_time);

		cb.eastAmplitude_or_eta = temp_eta;
		cb.eastPeriod_or_hu = temp_hu;
		cb.eastTheta_or_hv = temp_hv;
	}
	else {
		cb.eastAmplitude_or_eta = initSetting.eastBoundary.sineWaveSetting.amplitude;
		cb.eastPeriod_or_hu = initSetting.eastBoundary.sineWaveSetting.period;
		cb.eastTheta_or_hv = initSetting.eastBoundary.sineWaveSetting.theta;
	}

	if (initSetting.westBoundary.type == "UniformTimeSeries") {
		float temp_eta = 0, temp_hu = 0, temp_hv = 0;
		westUniformTimeSeries(temp_eta, temp_hu, temp_hv, total_time);

		cb.westAmplitude_or_eta = temp_eta;
		cb.westPeriod_or_hu = temp_hu;
		cb.westTheta_or_hv = temp_hv;
	}
	else {
		cb.westAmplitude_or_eta = initSetting.westBoundary.sineWaveSetting.amplitude;
		cb.westPeriod_or_hu = initSetting.westBoundary.sineWaveSetting.period;
		cb.westTheta_or_hv = initSetting.westBoundary.sineWaveSetting.theta;
	}

	if (initSetting.northBoundary.type == "UniformTimeSeries") {
		float temp_eta = 0, temp_hu = 0, temp_hv = 0;
		northUniformTimeSeries(temp_eta, temp_hu, temp_hv, total_time);

		cb.northAmplitude_or_eta = temp_eta;
		cb.northPeriod_or_hu = temp_hu;
		cb.northTheta_or_hv = temp_hv;
	}
	else {
		cb.northAmplitude_or_eta = initSetting.northBoundary.sineWaveSetting.amplitude;
		cb.northPeriod_or_hu = initSetting.northBoundary.sineWaveSetting.period;
		cb.northTheta_or_hv = initSetting.northBoundary.sineWaveSetting.theta;
	}

	if (initSetting.southBoundary.type == "UniformTimeSeries") {
		float temp_eta = 0, temp_hu = 0, temp_hv = 0;
		southUniformTimeSeries(temp_eta, temp_hu, temp_hv, total_time);

		cb.southAmplitude_or_eta = temp_eta;
		cb.southPeriod_or_hu = temp_hu;
		cb.southTheta_or_hv = temp_hv;
	}
	else {
		cb.southAmplitude_or_eta = initSetting.southBoundary.sineWaveSetting.amplitude;
		cb.southPeriod_or_hu = initSetting.southBoundary.sineWaveSetting.period;
		cb.southTheta_or_hv = initSetting.southBoundary.sineWaveSetting.theta;
	}

    cb.reflect_x = 2*nx+2;
	cb.reflect_y = 2*ny+2;
    //cb.solid_wall_flag = (GetIntSetting("solid_walls") != 0);
	// cb.sea_level =  initSetting.isBoussinesq; // jewon boussinesq
	cb.sea_level = initSetting.stillWaterElevation;

    //const float inflow_width = GetSetting("inflow_width");
    //const float inflow_height = GetSetting("inflow_height");
    const float W = GetSetting("valley_width");
    const float dx = GetSetting("valley_width") / (nx-1);

    //cb.inflow_x_min = int((inflow_width + W/2)/dx) + 1;
    //cb.inflow_x_max = int((inflow_width + W/2)/dx) + 3;
    //cb.inflow_height = inflow_height;
    cb.inflow_speed = 0.01f;
    cb.g = GetSetting("gravity");
	cb.boundary_dt = current_timestep;
    cb.total_time = total_time;
    //SeaWaveSettings('1', cb.sa1, cb.skx1, cb.sky1, cb.so1);
    //SeaWaveSettings('2', cb.sa2, cb.skx2, cb.sky2, cb.so2);
    //SeaWaveSettings('3', cb.sa3, cb.skx3, cb.sky3, cb.so3);
    //SeaWaveSettings('4', cb.sa4, cb.skx4, cb.sky4, cb.so4);
    //cb.sdecay = 0.01f / ny * GetSetting("valley_length");


	const int NORTH = 0, EAST = 1, SOUTH = 2, WEST = 3;
	D3D11_BOX src_box;
	src_box.front = 0; //not used
    src_box.back = 1; //not used

    context->UpdateSubresource(m_psBoundaryConstantBuffer.get(), 0, 0, &cb, 0, 0);
    ID3D11Buffer *b_cst_buf = m_psBoundaryConstantBuffer.get();
    context->PSSetConstantBuffers(0, 1, &b_cst_buf);

	for (int i = 0; i < 3; ++i){
		context->PSSetShaderResources(1+i, 1, &pNULL);
	}

	//east
    // use XFLUX as scratch space, then we'll copy back to the main output
    context->OMSetRenderTargets(1, &xflux_target, 0);

    // now rebind the input as the output from the previous step (ie the new state).
    context->PSSetShaderResources(0, 1, &new_state_or_h_tex);
    context->PSSetShaderResources(1, 1, &bottom_tex);

	if (initSetting.eastBoundary.type == "IrregularWaves"){
		eastIrregularBoundary();
	} else {
		vert_buf = m_psBoundaryVertexBuffer[EAST].get();
		context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
		context->PSSetShader(m_psBoundaryPixelShader[EAST].get(), 0, 0);
		context->Draw(6, 0);
		src_box.top = 0;
		src_box.bottom = ny + 4;
		src_box.left = nx+4 - boundaryStripWidth(initSetting.eastBoundary);
		src_box.right = nx+4;
		context->CopySubresourceRegion(m_psSimTexture[otherStateSlot(sim_idx)].get(), 0, nx+4 - boundaryStripWidth(initSetting.eastBoundary), 0, 0, m_psSimTexture[TEX_XFLUX].get(), 0, &src_box);
	}

	//north
	// use XFLUX as scratch space, then we'll copy back to the main output
	context->OMSetRenderTargets(1, &xflux_target, 0);

	// now rebind the input as the output from the previous step (ie the new state).
	context->PSSetShaderResources(0, 1, &new_state_or_h_tex);
	context->PSSetShaderResources(1, 1, &bottom_tex);

	if (initSetting.northBoundary.type == "IrregularWaves"){
		northIrregularBoundary();
	} else {
		vert_buf = m_psBoundaryVertexBuffer[NORTH].get();
		context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
		context->PSSetShader(m_psBoundaryPixelShader[NORTH].get(), 0, 0);
		context->Draw(6, 0);
		src_box.left = 0;
		src_box.right = nx + 4;
		src_box.top = ny+4 - boundaryStripWidth(initSetting.northBoundary);
		src_box.bottom = ny+4;
		context->CopySubresourceRegion(m_psSimTexture[otherStateSlot(sim_idx)].get(), 0, 0, ny+4 - boundaryStripWidth(initSetting.northBoundary) , 0, m_psSimTexture[TEX_XFLUX].get(), 0, &src_box);
	}

	//west
	// use XFLUX as scratch space, then we'll copy back to the main output
	context->OMSetRenderTargets(1, &xflux_target, 0);

	// now rebind the input as the output from the previous step (ie the new state).
	context->PSSetShaderResources(0, 1, &new_state_or_h_tex);
	context->PSSetShaderResources(1, 1, &bottom_tex);

	if (initSetting.westBoundary.type == "IrregularWaves"){
 		westIrregularBoundary();
 	} else {
		context->PSSetShader(m_psBoundaryPixelShader[WEST].get(), 0, 0);
		vert_buf = m_psBoundaryVertexBuffer[WEST].get();
		context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
		context->Draw(6, 0);
		src_box.left = 0;
		src_box.right = boundaryStripWidth(initSetting.westBoundary);
		src_box.top = 0;
		src_box.bottom = ny + 4;
		context->CopySubresourceRegion(m_psSimTexture[otherStateSlot(sim_idx)].get(), 0, 0, 0, 0, m_psSimTexture[TEX_XFLUX].get(), 0, &src_box);
 	}

	//south
	// use XFLUX as scratch space, then we'll copy back to the main output
	context->OMSetRenderTargets(1, &xflux_target, 0);

	// now rebind the input as the output from the previous step (ie the new state).
	context->PSSetShaderResources(0, 1, &new_state_or_h_tex);
	context->PSSetShaderResources(1, 1, &bottom_tex);

	if (initSetting.southBoundary.type == "IrregularWaves"){
		southIrregularBoundary();
	} else {
		vert_buf = m_psBoundaryVertexBuffer[SOUTH].get();
		context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
		context->PSSetShader(m_psBoundaryPixelShader[SOUTH].get(), 0, 0);
		context->Draw(6, 0);
		src_box.left = 0;
		src_box.right = nx + 4;
		src_box.top = 0;
		src_box.bottom = boundaryStripWidth(initSetting.southBoundary);
		context->CopySubresourceRegion(m_psSimTexture[otherStateSlot(sim_idx)].get(),
									   0,  // subresource
									   0,  // dest x
									   0,   // dest y
									   0,  // dest z
									   m_psSimTexture[TEX_XFLUX].get(),  // xflux tex
									   0, // subresource
									   &src_box);
	}

    // Pass 1 is deferred until the next RHS evaluation, after the
    // final boundary/rupture state has received its wet/dry mask.

#if 1
	/*
	static bool bathymetry = true;
	if (initSetting.doLog == true && bathymetry == true){
		bathymetry = false;
		//char temp[100];
		//sprintf(temp, "/state%d.txt",myTimestep_count);
		std::string fileName = initSetting.logPath + "/bathymetry.txt";

		std::ofstream myfile;
		if (!myfile.is_open()){
			myfile.open (fileName.c_str(),std::ios::out | std::ios::app);
		}
		st_DumpToFile(myfile, context, m_psFullSizeStagingTexture.get(), m_psBottomTexture.get(),nx,ny);
		//myfile.close();
	}*/
#endif

	if (ruptureEulerSteps > 0) --ruptureEulerSteps;
    if (timestep_count >= 2 && ruptureEulerSteps == 0) {
		if (!useCorrector || correction_steps_count == initSetting.correctionStepsNum)
		{
			timeScheme = initSetting.time_scheme;
			correction_steps_count = 0;
		} else {
			timeScheme = corrector;
			correction_steps_count++;
		}
		setTimeIntegrationScheme(context,&timeScheme,m_psTimeIntegrationConstantBuffer.get()) ;
	}

	if (timeScheme == predictor || timeScheme == predictor_adaptive || timeScheme == euler)
	{
        const float stepEnd = total_time + current_timestep;
        matrixOutputTime += double(current_timestep);
        applyDueRuptures(stepEnd,otherStateSlot(sim_idx));
        updatePeak(otherStateSlot(sim_idx));
		//// Dumping to file ////
		const bool gaugesDue = initSetting.doLog && timestep_count % initSetting.logStep == 0;
        const bool domainDue = initSetting.fullDomainLog && timestep_count % initSetting.fullDomainStep == 0;
        const bool rangesDue = initSetting.tomlCase && initSetting.countOfRanges > 0 &&
                               timestep_count % initSetting.rangeLogStep == 0;
        const bool sharedAxisDue = !initSetting.sharedTimePrefix.empty() &&
                                   timestep_count % initSetting.rangeLogStep == 0;
        if (gaugesDue || domainDue || rangesDue || sharedAxisDue) {
			st_DumpToFile(context, m_psFullSizeStagingTexture.get(), m_psSimTexture[otherStateSlot(sim_idx)].get(), m_gaugeStaging.get(), nx, ny, stepEnd, matrixOutputTime, timestep_count, gaugesDue, domainDue, rangesDue, sharedAxisDue);
			//myfile.close();
		}
        if (!initSetting.tomlCase && initSetting.interactiveGaugeCount > 0 &&
            timestep_count % std::max(1, initSetting.logStep) == 0)
            recordGaugeSnapshot(m_psSimTexture[otherStateSlot(sim_idx)].get(), stepEnd, timestep_count);
		timestep_count++;
		/*
		context->CopyResource(m_psSimTexture[old_index].get(),
							  m_psSimTexture[scratch_index].get());
		context->CopyResource(m_psSimTexture[F_G_star_old_index].get(),
							  m_psSimTexture[F_G_star_scratch_index].get());
		*/
		//swapping indecies for the next time step.
		old_index = old_index + old_old_index + scratch_index;
		old_old_index     = old_index - (old_old_index + scratch_index);
		scratch_index = old_index - (old_old_index + scratch_index);
		old_index         = old_index - (old_old_index + scratch_index);

        if (initSetting.isBoussinesq) {
            F_G_star_old_index = F_G_star_old_index + F_G_star_old_old_index + F_G_star_scratch_index;
            F_G_star_old_old_index     = F_G_star_old_index - (F_G_star_old_old_index + F_G_star_scratch_index);
            F_G_star_scratch_index = F_G_star_old_index - (F_G_star_old_old_index + F_G_star_scratch_index);
            F_G_star_old_index         = F_G_star_old_index - (F_G_star_old_old_index + F_G_star_scratch_index);
        }

		// Shift timestep queue.
		old_old_timestep = old_timestep;
		old_timestep = current_timestep;

		// Keep track of virtual time.
		total_time += current_timestep;
	}
    else {
        // No peak accumulation until the time step is complete. Refresh the
        // intermediate state for the next predictor/corrector evaluation.
        refreshStateWetDryMask(otherStateSlot(sim_idx));
    }
	// Swap buffers.
	sim_idx = otherStateSlot(sim_idx);
    if (maxWaveDirty && (!haveMaxWave || GetTickCount64() - lastMaxWaveSave >= 60000)) {
        writeMaxWaveCheckpoint();
    }
}
void ShallowWaterEngine::afterTimestep()
{
	if (initSetting.saveBathymetry){
		dumpBathymetryToFile();
		initSetting.saveBathymetry = false;
	}

	if (initSetting.saveInundation){
		dumpInundationToFile(context, m_psSimTexture[peak_index].get());
		initSetting.saveInundation = false;
	}

}
void ShallowWaterEngine::resetTimestep(float realworld_dt, float elapsed_time)
{
    static float old_virtual_time = 1;
	static float old_real_time = 1;
	const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");
    realworld_timestep = realworld_dt;


	static float shift_terrain = GetSetting("Tide/Surge/SLR");
	if (shift_terrain != GetSetting("Tide/Surge/SLR")){

		shiftTerrainSlider(- GetSetting("Tide/Surge/SLR") + shift_terrain);

		updatePeak(sim_idx, true);

		shift_terrain  =  GetSetting("Tide/Surge/SLR");
	}

    // Run the GetStats pass
    // note: this uses the xflux, yflux textures as scratch space.

    ID3D11Buffer * cst_buf = m_psSimConstantBuffer.get();

    ID3D11ShaderResourceView * bottom_tex = m_psBottomTextureView.get();
    ID3D11ShaderResourceView * old_state_tex = m_psSimTextureView[sim_idx].get();
	ID3D11ShaderResourceView * metric_tex = m_psMetricTextureView.get();
    ID3D11RenderTargetView * render_targets[] = { m_psSimRenderTargetView[TEX_XFLUX].get(),     // xflux texture
                                                  m_psSimRenderTargetView[TEX_YFLUX].get(),     // yflux texture
                                                  m_psGetStatsRenderTargetView.get() }; // dedicated R32_FLOAT texture
    context->ClearState();

    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetInputLayout(m_psSimInputLayout.get());

    context->VSSetShader(m_psSimVertexShader.get(), 0, 0);

    D3D11_VIEWPORT vp;
    memset(&vp, 0, sizeof(vp));
    vp.Width = float(nx + 4);
    vp.Height = float(ny + 4);
    vp.MinDepth = 0;
    vp.MaxDepth = 1;
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    context->RSSetViewports(1, &vp);

    context->VSSetConstantBuffers(0, 1, &cst_buf);
    context->PSSetConstantBuffers(0, 1, &cst_buf);

    ID3D11Buffer *vert_buf;
    const UINT stride = 8;
    const UINT offset = 0;

    vert_buf = m_psGetStatsVertexBuffer.get();
    context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

    context->OMSetRenderTargets(3, render_targets, 0);

    context->PSSetShader(m_psGetStatsPixelShader.get(), 0, 0);
    context->PSSetShaderResources(0, 1, &old_state_tex);
    context->PSSetShaderResources(1, 1, &bottom_tex);
    if (!initSetting.isCartesianGrid)
        context->PSSetShaderResources(18, 1, &metric_tex);

    context->Draw(6, 0);

    // immediately read back the results.
    // (TODO: this will cause a pipeline stall... could run in a background thread to avoid this?)

    D3D11_BOX src_box;
    src_box.left = 0;
    src_box.right = nx/4;
    src_box.top = 0;
    src_box.bottom = ny/4;
    src_box.front = 0;
    src_box.back = 1;

    // copy first target into left part of the staging texture,
    // second target into right part.
    // third target goes into a separate staging texture.

    context->CopySubresourceRegion(m_psGetStatsStagingTexture4.get(),
                                   0,
                                   0,
                                   0,
                                   0,
                                   m_psSimTexture[TEX_XFLUX].get(),
                                   0,
                                   &src_box);

    context->CopySubresourceRegion(m_psGetStatsStagingTexture4.get(),
                                   0,
                                   nx/4,
                                   0,
                                   0,
                                   m_psSimTexture[TEX_YFLUX].get(),
                                   0,
                                   &src_box);

    context->CopySubresourceRegion(m_psGetStatsStagingTexture1.get(),
                                   0,
                                   0,
                                   0,
                                   0,
                                   m_psGetStatsTexture.get(),
                                   0,
                                   &src_box);

    float mass = 0;
    float x_mtm = 0, y_mtm = 0;
    float ke = 0, pe = 0;
    float max_speed = 0, max_depth = 0;
    float cfl = 0;
    float max_froude = 0.0f;

    {
        MapTexture m(*context, *m_psGetStatsStagingTexture4);

        for (int j = 0; j < ny/4; ++j) {
            const char *row_ptr = reinterpret_cast<const char *>(m.msr.pData) + j * m.msr.RowPitch;
            for (int i = 0; i < nx/4; ++i) {
                const float *col_ptr_1 = reinterpret_cast<const float*>(row_ptr) + i * 4;
                const float *col_ptr_2 = reinterpret_cast<const float*>(row_ptr) + (i+nx/4) * 4;

                mass += col_ptr_1[0];   // sum(h)
                pe += col_ptr_1[1];     // sum(B*h + 0.5 * h^2)
                x_mtm += col_ptr_1[2];  // sum(hu)
                y_mtm += col_ptr_1[3];  // sum(hv)
                ke += col_ptr_2[0];     // sum(h*(u2+v2))
                max_speed = std::max(max_speed, col_ptr_2[1]);   // max(u2+v2)
                max_depth = std::max(max_depth, col_ptr_2[2]);   // max(h)

				cfl = std::max(cfl, col_ptr_2[3]);  // max((|u|+c)/dx , (|v|+c)/dy)

            }
        }
    }

    {
        MapTexture m(*context, *m_psGetStatsStagingTexture1);

        for (int j = 0; j < ny/4; ++j) {
            const char *row_ptr = reinterpret_cast<const char*>(m.msr.pData) + j * m.msr.RowPitch;
            for (int i = 0; i < nx/4; ++i) {
                const float *p = reinterpret_cast<const float*>(row_ptr) + i;
                max_froude = std::max(max_froude, *p);   // max((u2+v2)/h)
            }
        }
    }

    const float DENSITY = 1000;   // kg m^-3
    const float AREA = GetSetting("valley_width") / float(nx-1)
        * GetSetting("valley_length") / float(ny-1);   // m^2 (area of one cell)

    const float g = GetSetting("gravity");
    mass *= DENSITY * AREA;
    x_mtm *= DENSITY * AREA;
    y_mtm *= DENSITY * AREA;
    ke *= 0.5f * DENSITY * AREA;
    pe *= g * DENSITY * AREA;
    max_speed = std::sqrt(max_speed);
    max_froude /= g;
    max_froude = std::sqrt(max_froude);
	static bool target_cfl_set = false;

	if (cfl > 0 && !target_cfl_set && initSetting.time_scheme == predictor_adaptive) {
		SetSetting("target cfl", initSetting.timestep * cfl);
		target_cfl_set = true;
	}
    // The CFL number is cfl * dt, and this must be less than safety_factor, so dt < safety_factor/cfl
    const float safety_factor = GetSetting("target cfl");

	float max_celerity = sqrt((initSetting.stillWaterElevation - initSetting.min_bathy)*GetSetting("gravity"));
    const float W = GetSetting("valley_width");
    const float L = GetSetting("valley_length");
	const float dx = W / (nx-1);
	const float dy = L / (ny-1);


	if (!initSetting.initialized_timesteps) {
		current_timestep = initSetting.timestep;
		cfl = safety_factor / current_timestep;
		old_old_timestep = current_timestep;
		old_timestep = current_timestep;
		initSetting.initialized_timesteps = true;
	}

	if (timeScheme == predictor_adaptive) {
		const float target_timestep = std::max(safety_factor / cfl, initSetting.timestep * initSetting.min_timestep_ratio); //std::min(dt * GetSetting("time_acceleration"), safety_factor / cfl);
		current_timestep = target_timestep > old_timestep ? initSetting.exponential_moving_average_alpha * target_timestep + (1 - initSetting.exponential_moving_average_alpha) *old_timestep : target_timestep;
		// current_timestep = target_timestep;
	}
	else {
		current_timestep = GetSetting("uniform time step");
	}

    // update the displays.
	SetSetting("mass", mass);
    SetSetting("x_momentum", x_mtm);
    SetSetting("y_momentum", y_mtm);
    SetSetting("kinetic_energy", ke);
    SetSetting("potential_energy", pe);
    SetSetting("total_energy", ke + pe);
    SetSetting("max_speed", max_speed);
    SetSetting("max_depth", max_depth);
    SetSetting("max_froude_number", max_froude);
	SetSetting("cfl_number", cfl * current_timestep);
    SetSetting("timestep", current_timestep);

	if (elapsed_time > old_real_time && total_time >= old_virtual_time)
        SetSetting("time_ratio", (total_time - old_virtual_time) / (elapsed_time - old_real_time));
    else if (elapsed_time < old_real_time || total_time < old_virtual_time)
        SetSetting("time_ratio", 0);
	SetSetting("virtual time", total_time);
	SetSetting("elapsed time", elapsed_time);
	old_virtual_time = total_time;
	old_real_time = elapsed_time;

    fillConstantBuffers();  // communicate new dt to the simulation.

	if(initSetting.is_there_new_solitary_wave){
		addSolitaryWave();
		initSetting.is_there_new_solitary_wave = false;
	}
}


// Sets min and max values for some of sliders in the GUI.
void ShallowWaterEngine::setMinMaxSetting() {
	// Surface display values and slider travel are independent.
	const float surfaceColormapMin = initSetting.graphics.surfaceShading.colormapMin;
	const float surfaceColormapMax = initSetting.graphics.surfaceShading.colormapMax;

	SetSettingMax("Colormap Max", 2.0f);
	SetSettingMax("Colormap Min", 2.0f);
	SetSettingMin("Colormap Max", -2.0f);
	SetSettingMin("Colormap Min", -2.0f);

	SetSettingMax("uniform time step", initSetting.time_scheme != predictor_adaptive ? initSetting.timestep * 10 : 0);
	SetSettingMin("uniform time step", initSetting.time_scheme != predictor_adaptive ? initSetting.timestep * .1f : 0);
	// SetSetting("uniform time step", initSetting.time_scheme != predictor_adaptive ? initSetting.timestep : 0);

	if (initSetting.time_scheme != predictor_adaptive) {
		SetSettingMax("target cfl", 0);
		SetSettingMin("target cfl", 0);
		SetSetting("target cfl", 0);
	}
	SetSetting("Colormap Max", surfaceColormapMax);
	SetSetting("Colormap Min", surfaceColormapMin);

	SetSettingMax("Colormap Max ", initSetting.graphics.terrainTexture.autoColormap ?
		1.5 * initSetting.max_positive_bathy :
		initSetting.graphics.terrainTexture.colormapMax);
	SetSettingMin("Colormap Max ", 0);

	SetSettingMax("Colormap Min ", 0);
	SetSettingMin("Colormap Min ", initSetting.graphics.terrainTexture.autoColormap ?
		1.5 * initSetting.min_negative_bathy :
		initSetting.graphics.terrainTexture.colormapMin);

	SetSetting("Colormap Max ", initSetting.max_positive_bathy);
	SetSetting("Colormap Min ", initSetting.min_negative_bathy);

    const float initialThreshold = initSetting.graphics.surfaceShading.drylandDepthOfInundation;
    const float epsDepth = sqrt(sqrt(initSetting.epsilon));
    const float autoMaximum = initSetting.graphics.surfaceShading.autoInundationDepth ?
        10.0f * epsDepth : initSetting.graphics.surfaceShading.maxInundation;
    SetSettingMax("Inundation threshold", std::max(initialThreshold, autoMaximum));
    SetSettingMin("Inundation threshold", std::min(initialThreshold, 0.5f * epsDepth));
    SetSetting("Inundation threshold", initialThreshold);

	SetSettingMax("Tide/Surge/SLR", initSetting.tideSurgeSLR.maxValue);
	SetSettingMin("Tide/Surge/SLR", initSetting.tideSurgeSLR.minValue);
	SetSetting("Tide/Surge/SLR", initSetting.tideSurgeSLR.setValue);
}


// BoundaryConstBuffer must be bound to b0 before using this function.
 void ShallowWaterEngine::westIrregularBoundary(){

	ID3D11ShaderResourceView * bottom_tex = m_psBottomTextureView.get();
	context->PSSetShaderResources(1, 1, &bottom_tex);

	// xflux is used as scratch texture elsewhere. Here we reset it to (0,0,0,0). Note that D1x[0] is never used in this code, so it is all (0,0,0,0).
	context->CopyResource(m_psSimTexture[TEX_XFLUX].get(),
						  st_psTriDigTexture_D1x[0].get());
	ID3D11RenderTargetView * xflux_target = m_psSimRenderTargetView[TEX_XFLUX].get();

	const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");
	const int countOfMatricesXdirection = st_getCountOfMatrices(nx);

	ID3D11Buffer *irr_cst_buf = m_psIrregularWavesDataConstantBuffer.get();
	context->PSSetConstantBuffers(1, 1, &irr_cst_buf);

	ID3D11Buffer *vert_buf;
    const UINT stride = 8;
    const UINT offset = 0;


	for(int col = 0; col < initSetting.westBoundary.width; ++col){

		IrregularWavesColumnRowConstBuffer irr_ColRow_cBuffer;
		irr_ColRow_cBuffer.columnNumber = col;
		irr_ColRow_cBuffer.rowNumber = 0;

		context->UpdateSubresource(m_psIrregularWavesColumnRowConstBuffer.get(), 0, 0, &irr_ColRow_cBuffer, 0, 0);

		ID3D11Buffer *irr_col_row_cst_buf = m_psIrregularWavesColumnRowConstBuffer.get();
		context->PSSetConstantBuffers(2, 1, &irr_col_row_cst_buf);

		context->OMSetRenderTargets(1, &xflux_target, 0);
		vert_buf = st_psCyclicReductionX_VertexBuffer[0].get();
		context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

		context->PSSetShader(m_psBoundaryPixelShader[3].get(), 0, 0);
		context->Draw(6, 0);

		context->PSSetShader(m_psColumnSumReduceShader.get(), 0, 0);
		for(int i = 1; i < countOfMatricesXdirection; ++i){

			// Target must be set before resource! Because the target in this step, is the resource in the next step
			// and a resource cannot be a target. So we need to set the new target to unbind the previous target, and bind it as resource!
			ID3D11RenderTargetView * next_target = st_psTriDigRenderTargetView_D1x[i].get();
			ID3D11RenderTargetView * _tgt[] = {next_target,0}; //CHECKME
			context->OMSetRenderTargets(2, &_tgt[0], 0);

			ID3D11ShaderResourceView * last_tex = (i == 1 ? m_psSimTextureView[TEX_XFLUX].get() : st_psTriDigTextureView_D1x[i-1].get());
			context->PSSetShaderResources(0, 1, &last_tex); // not to conflict with bottom texture

			vert_buf = st_psCyclicReductionX_VertexBuffer[i].get();
			context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

			context->Draw(6, 0);
		}

		D3D11_BOX src_box;
		src_box.front = 0;
		src_box.back = 1;

		src_box.left = 2; // skipping two ghost cells
		src_box.right = 2 + 1;
		src_box.top = 0;
		src_box.bottom = ny + 4;

		context->CopySubresourceRegion(m_psSimTexture[otherStateSlot(sim_idx)].get(), 0, col, 0, 0, st_psTriDigTexture_D1x[countOfMatricesXdirection - 1].get(), 0, &src_box);
	}
}

float lerp_coef(float x0, float x, float x1)
{
	return (x - x0)/(x1 - x0);
}

void timeSeriesHelper(float & temp_eta, float & temp_hu, float & temp_hv, float total_time, std::vector<std::vector<float>> & data_v, int & iter) {

	const int TIME = 0, ETA = 1, HU = 2, HV = 3;
	temp_eta = 0; temp_hu = 0; temp_hv = 0;

	int num_of_time_steps = data_v.size();

	while (iter < num_of_time_steps && data_v[iter][TIME] < total_time) {
		++iter;
	}
	if (iter >= num_of_time_steps) {
		return;
	}
	float m = lerp_coef(data_v[iter - 1][TIME], total_time, data_v[iter][TIME]);
	temp_eta = data_v[iter - 1][ETA] + (data_v[iter][ETA] - data_v[iter - 1][ETA]) * m;
	temp_hu = data_v[iter - 1][HU] + (data_v[iter][HU] - data_v[iter - 1][HU]) * m;
	temp_hv = data_v[iter - 1][HV] + (data_v[iter][HV] - data_v[iter - 1][HV]) * m;
}

void ShallowWaterEngine::westUniformTimeSeries(float & temp_eta, float & temp_hu, float & temp_hv, float total_time) {

	std::vector<std::vector<float>> & data_v = initSetting.westBoundary.uniformTimeSeries.data;
	int & iter = initSetting.westBoundary.uniformTimeSeries.iter;

	timeSeriesHelper(temp_eta, temp_hu, temp_hv, total_time, data_v, iter);
}

void ShallowWaterEngine::eastUniformTimeSeries(float & temp_eta, float & temp_hu, float & temp_hv, float total_time) {

	std::vector<std::vector<float>> & data_v = initSetting.eastBoundary.uniformTimeSeries.data;
	int & iter = initSetting.eastBoundary.uniformTimeSeries.iter;

	timeSeriesHelper(temp_eta, temp_hu, temp_hv, total_time, data_v, iter);
}

void ShallowWaterEngine::southUniformTimeSeries(float & temp_eta, float & temp_hu, float & temp_hv, float total_time) {

	std::vector<std::vector<float>> & data_v = initSetting.southBoundary.uniformTimeSeries.data;
	int & iter = initSetting.southBoundary.uniformTimeSeries.iter;

	timeSeriesHelper(temp_eta, temp_hu, temp_hv, total_time, data_v, iter);
}

void ShallowWaterEngine::northUniformTimeSeries(float & temp_eta, float & temp_hu, float & temp_hv, float total_time) {

	std::vector<std::vector<float>> & data_v = initSetting.northBoundary.uniformTimeSeries.data;
	int & iter = initSetting.northBoundary.uniformTimeSeries.iter;

	timeSeriesHelper(temp_eta, temp_hu, temp_hv, total_time, data_v, iter);
}

 // BoundaryConstBuffer must be bound to b0 before using this function.
void ShallowWaterEngine::eastIrregularBoundary(){

	ID3D11ShaderResourceView * bottom_tex = m_psBottomTextureView.get();
	context->PSSetShaderResources(1, 1, &bottom_tex);

	// xflux is used as scratch texture elsewhere. Here we reset it to (0,0,0,0). Note that D1x[0] is never used in this code, so it is all (0,0,0,0).
	context->CopyResource(m_psSimTexture[TEX_XFLUX].get(),
						  st_psTriDigTexture_D1x[0].get());
	ID3D11RenderTargetView * xflux_target = m_psSimRenderTargetView[TEX_XFLUX].get();

	const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");
	const int countOfMatricesXdirection = st_getCountOfMatrices(nx);

	ID3D11Buffer *irr_cst_buf = m_psIrregularWavesDataConstantBuffer.get();
	context->PSSetConstantBuffers(1, 1, &irr_cst_buf);

	ID3D11Buffer *vert_buf;
    const UINT stride = 8;
    const UINT offset = 0;

	for(int col = nx + 4 - initSetting.eastBoundary.width; col < nx + 4; ++col){

		IrregularWavesColumnRowConstBuffer irr_ColRow_cBuffer;
		irr_ColRow_cBuffer.columnNumber = col;
		irr_ColRow_cBuffer.rowNumber = 0;

		context->UpdateSubresource(m_psIrregularWavesColumnRowConstBuffer.get(), 0, 0, &irr_ColRow_cBuffer, 0, 0);

		ID3D11Buffer *irr_col_row_cst_buf = m_psIrregularWavesColumnRowConstBuffer.get();
		context->PSSetConstantBuffers(2, 1, &irr_col_row_cst_buf);

		context->OMSetRenderTargets(1, &xflux_target, 0);
		vert_buf = st_psCyclicReductionX_VertexBuffer[0].get();
		context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

		context->PSSetShader(m_psBoundaryPixelShader[1].get(), 0, 0); // 1 is east
		context->Draw(6, 0);

		context->PSSetShader(m_psColumnSumReduceShader.get(), 0, 0);
		for(int i = 1; i < countOfMatricesXdirection; ++i){

			// Target must be set before resource! Because the target in this step, is the resource in the next step
			// and a resource cannot be a target. So we need to set the new target to unbind the previous target, and bind it as resource!
			ID3D11RenderTargetView * next_target = st_psTriDigRenderTargetView_D1x[i].get();
			ID3D11RenderTargetView * _tgt[] = {next_target,0}; //CHECKME
			context->OMSetRenderTargets(2, &_tgt[0], 0);

			ID3D11ShaderResourceView * last_tex = (i == 1 ? m_psSimTextureView[TEX_XFLUX].get() : st_psTriDigTextureView_D1x[i-1].get());
			context->PSSetShaderResources(0, 1, &last_tex); // not to conflict with bottom texture

			vert_buf = st_psCyclicReductionX_VertexBuffer[i].get();
			context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

			context->Draw(6, 0);
		}

		D3D11_BOX src_box;
		src_box.front = 0;
		src_box.back = 1;

		src_box.left = 2; // skipping two ghost cells
		src_box.right = 2 + 1;
		src_box.top = 0;
		src_box.bottom = ny + 4;

		context->CopySubresourceRegion(m_psSimTexture[otherStateSlot(sim_idx)].get(), 0, col, 0, 0, st_psTriDigTexture_D1x[countOfMatricesXdirection - 1].get(), 0, &src_box);
	}
}

// BoundaryConstBuffer must be bound to b0 before using this function.
void ShallowWaterEngine::southIrregularBoundary(){

	ID3D11ShaderResourceView * bottom_tex = m_psBottomTextureView.get();
	context->PSSetShaderResources(1, 1, &bottom_tex);

	// xflux is used as scratch texture elsewhere. Here we reset it to (0,0,0,0). Note that D1x[0] is never used in this code, so it is all (0,0,0,0).
	context->CopyResource(m_psSimTexture[TEX_XFLUX].get(),
						  st_psTriDigTexture_D1y[0].get());
	ID3D11RenderTargetView * xflux_target = m_psSimRenderTargetView[TEX_XFLUX].get();

	const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");
	const int countOfMatricesYdirection = st_getCountOfMatrices(ny);

	ID3D11Buffer *irr_cst_buf = m_psIrregularWavesDataConstantBuffer.get();
	context->PSSetConstantBuffers(1, 1, &irr_cst_buf);

	ID3D11Buffer *vert_buf;
    const UINT stride = 8;
    const UINT offset = 0;

	for(int row = 0; row < initSetting.southBoundary.width; ++row){

		IrregularWavesColumnRowConstBuffer irr_ColRow_cBuffer;
		irr_ColRow_cBuffer.columnNumber = 0;
		irr_ColRow_cBuffer.rowNumber = row;

		context->UpdateSubresource(m_psIrregularWavesColumnRowConstBuffer.get(), 0, 0, &irr_ColRow_cBuffer, 0, 0);

		ID3D11Buffer *irr_col_row_cst_buf = m_psIrregularWavesColumnRowConstBuffer.get();
		context->PSSetConstantBuffers(2, 1, &irr_col_row_cst_buf);

		context->OMSetRenderTargets(1, &xflux_target, 0);
		vert_buf = st_psCyclicReductionY_VertexBuffer[0].get();
		context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

		context->PSSetShader(m_psBoundaryPixelShader[2].get(), 0, 0);
		context->Draw(6, 0);

		context->PSSetShader(m_psRowSumReduceShader.get(), 0, 0);
		for(int i = 1; i < countOfMatricesYdirection; ++i){

			// Target must be set before resource! Because the target in this step, is the resource in the next step
			// and a resource cannot be a target. So we need to set the new target to unbind the previous target, and bind it as resource!
			ID3D11RenderTargetView * next_target = st_psTriDigRenderTargetView_D1y[i].get();
			ID3D11RenderTargetView * _tgt[] = {next_target,0}; //CHECKME
			context->OMSetRenderTargets(2, &_tgt[0], 0);

			ID3D11ShaderResourceView * last_tex = (i == 1 ? m_psSimTextureView[TEX_XFLUX].get() : st_psTriDigTextureView_D1y[i-1].get());
			context->PSSetShaderResources(0, 1, &last_tex); // not to conflict with bottom texture

			vert_buf = st_psCyclicReductionY_VertexBuffer[i].get();
			context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

			context->Draw(6, 0);
		}

		D3D11_BOX src_box;
		src_box.front = 0;
		src_box.back = 1;

		src_box.top = 2; // skipping two ghost cells
		src_box.bottom = 2 + 1;
		src_box.left = 0;
		src_box.right = nx + 4;

		context->CopySubresourceRegion(m_psSimTexture[otherStateSlot(sim_idx)].get(), 0, 0, row, 0, st_psTriDigTexture_D1y[countOfMatricesYdirection - 1].get(), 0, &src_box);
	}
}



// BoundaryConstBuffer must be bound to b0 before using this function.
 void ShallowWaterEngine::northIrregularBoundary(){

	ID3D11ShaderResourceView * bottom_tex = m_psBottomTextureView.get();
	context->PSSetShaderResources(1, 1, &bottom_tex);

	// xflux is used as scratch texture elsewhere. Here we reset it to (0,0,0,0). Note that D1x[0] is never used in this code, so it is all (0,0,0,0).
	context->CopyResource(m_psSimTexture[TEX_XFLUX].get(),
						  st_psTriDigTexture_D1y[0].get());
	ID3D11RenderTargetView * xflux_target = m_psSimRenderTargetView[TEX_XFLUX].get();

	const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");
	const int countOfMatricesYdirection = st_getCountOfMatrices(ny);

	ID3D11Buffer *irr_cst_buf = m_psIrregularWavesDataConstantBuffer.get();
	context->PSSetConstantBuffers(1, 1, &irr_cst_buf);

	ID3D11Buffer *vert_buf;
    const UINT stride = 8;
    const UINT offset = 0;

	for(int row = ny + 4 - initSetting.northBoundary.width; row < ny + 4; ++row){

		IrregularWavesColumnRowConstBuffer irr_ColRow_cBuffer;
		irr_ColRow_cBuffer.columnNumber = 0;
		irr_ColRow_cBuffer.rowNumber = row;

		context->UpdateSubresource(m_psIrregularWavesColumnRowConstBuffer.get(), 0, 0, &irr_ColRow_cBuffer, 0, 0);

		ID3D11Buffer *irr_col_row_cst_buf = m_psIrregularWavesColumnRowConstBuffer.get();
		context->PSSetConstantBuffers(2, 1, &irr_col_row_cst_buf);

		context->OMSetRenderTargets(1, &xflux_target, 0);
		vert_buf = st_psCyclicReductionY_VertexBuffer[0].get();
		context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

		context->PSSetShader(m_psBoundaryPixelShader[0].get(), 0, 0);
		context->Draw(6, 0);

		context->PSSetShader(m_psRowSumReduceShader.get(), 0, 0);
		for(int i = 1; i < countOfMatricesYdirection; ++i){

			// Target must be set before resource! Because the target in this step, is the resource in the next step
			// and a resource cannot be a target. So we need to set the new target to unbind the previous target, and bind it as resource!
			ID3D11RenderTargetView * next_target = st_psTriDigRenderTargetView_D1y[i].get();
			ID3D11RenderTargetView * _tgt[] = {next_target,0}; //CHECKME
			context->OMSetRenderTargets(2, &_tgt[0], 0);

			ID3D11ShaderResourceView * last_tex = (i == 1 ? m_psSimTextureView[TEX_XFLUX].get() : st_psTriDigTextureView_D1y[i-1].get());
			context->PSSetShaderResources(0, 1, &last_tex); // not to conflict with bottom texture

			vert_buf = st_psCyclicReductionY_VertexBuffer[i].get();
			context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

			context->Draw(6, 0);
		}

		D3D11_BOX src_box;
		src_box.front = 0;
		src_box.back = 1;

		src_box.top = 2; // skipping two ghost cells
		src_box.bottom = 2 + 1;
		src_box.left = 0;
		src_box.right = nx + 4;

		context->CopySubresourceRegion(m_psSimTexture[otherStateSlot(sim_idx)].get(), 0, 0, row, 0, st_psTriDigTexture_D1y[countOfMatricesYdirection - 1].get(), 0, &src_box);
	}
}


void ShallowWaterEngine::addSolitaryWave(){

    const float W = GetSetting("valley_width");
    const float L = GetSetting("valley_length");
    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");

	SolitaryWaveConstBuffer sw_cBuffer;
	sw_cBuffer.dx = W / (nx-1);
	sw_cBuffer.dy = L / (ny-1);
	sw_cBuffer.g = GetSetting("gravity");

	Soliton tempSoliton = initSetting.solitons[initSetting.MAX_NUM_SOLITARY - 1];
	sw_cBuffer.param_H = tempSoliton.param_h;
	sw_cBuffer.theta = tempSoliton.theta * PI / 180.0f;
	sw_cBuffer.x_zero = tempSoliton.xc;
	sw_cBuffer.y_zero = tempSoliton.yc;

	context->UpdateSubresource(m_psSolitaryWaveConstantBuffer.get(), 0, 0, &sw_cBuffer, 0, 0);

	ID3D11ShaderResourceView * bottom_tex = m_psBottomTextureView.get();
	ID3D11ShaderResourceView * old_state_tex = m_psSimTextureView[sim_idx].get();
    ID3D11ShaderResourceView * xflux_tex = m_psSimTextureView[TEX_XFLUX].get();

    ID3D11RenderTargetView * old_state_or_h_target = m_psSimRenderTargetView[sim_idx].get();

	context->CopyResource(m_psSimTexture[TEX_XFLUX].get(), m_psSimTexture[sim_idx].get());

    context->ClearState();

    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->IASetInputLayout(m_psSimInputLayout.get());

    context->VSSetShader(m_psSimVertexShader.get(), 0, 0);

    D3D11_VIEWPORT vp;
    memset(&vp, 0, sizeof(vp));
    vp.Width = float(nx + 4);
    vp.Height = float(ny + 4);
    vp.MinDepth = 0;
    vp.MaxDepth = 1;
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    context->RSSetViewports(1, &vp);


	ID3D11Buffer *sw_cst_buf = m_psSolitaryWaveConstantBuffer.get();
	ID3D11Buffer * cst_buf = m_psSimConstantBuffer.get();
    context->VSSetConstantBuffers(0, 1, &cst_buf);
	context->PSSetConstantBuffers(0, 1, &sw_cst_buf);

    ID3D11Buffer *vert_buf;
    const UINT stride = 8;
    const UINT offset = 0;
    vert_buf = m_psSimVertexBuffer11.get();
    context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);

    ID3D11RenderTargetView * rtv = old_state_or_h_target;
    context->OMSetRenderTargets(1, &rtv, 0);

    context->PSSetShader(m_psAddSolitaryWaveShader.get(), 0, 0);
    context->PSSetShaderResources(0, 1, &xflux_tex);
    context->PSSetShaderResources(1, 1, &bottom_tex);

    context->Draw(6, 0);
    refreshStateWetDryMask(sim_idx);
}

void ShallowWaterEngine::render(ID3D11RenderTargetView *render_target_view)
{
    renderScene(render_target_view, m_psConstantBuffer.get(), vp_width, vp_height, 0, true);
}

void ShallowWaterEngine::renderDomain(ID3D11RenderTargetView* rtv, int mapWidth, int mapHeight, int xOffset)
{
    // A separate constant buffer keeps the currently displayed camera and its
    // projection untouched. Only the on-demand capture uses the orthographic view.
    D3D11_BUFFER_DESC desc = {};
    m_psConstantBuffer.get()->GetDesc(&desc);
    Microsoft::WRL::ComPtr<ID3D11Buffer> captureBuffer;
    const HRESULT hr = device->CreateBuffer(&desc, nullptr, captureBuffer.GetAddressOf());
    if (FAILED(hr)) throw Coercri::DXError("Cannot create domain capture constants", hr);
    fillGraphicsConstantBuffer(captureBuffer.Get(), true);
    const float white[] = {1,1,1,1};
    context->ClearRenderTargetView(rtv, white);
    renderScene(rtv, captureBuffer.Get(), mapWidth, mapHeight, xOffset, false);
    context->OMSetRenderTargets(0, nullptr, nullptr);
}

void ShallowWaterEngine::renderScene(ID3D11RenderTargetView* render_target_view,
        ID3D11Buffer* graphicsBuffer, int mapWidth, int mapHeight, int xOffset, bool drawBackground)
{
    // Setup rendering state
    context->ClearState();

    ID3D11ShaderResourceView * heightfield_tex = m_psTerrainTextureView.get();
    ID3D11ShaderResourceView * water_tex = m_psSimTextureView[sim_idx].get();   // {w, hu, hv, wet/dry mask}
    ID3D11ShaderResourceView * skybox_tex = m_psSkyboxView.get();
    ID3D11ShaderResourceView * grass_tex = m_psGrassTextureView.get();
	ID3D11ShaderResourceView * peak_tex = m_psSimTextureView[peak_index].get();
	ID3D11ShaderResourceView * grid_tex = m_psGridTextureView.get();
	ID3D11ShaderResourceView * colormap_tex = m_psColormapTextureView.get();
    ID3D11SamplerState * linear_sampler = m_psLinearSamplerState.get();

    // input assembler
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // vertex shader resources
    context->VSSetShaderResources(0, 1, &heightfield_tex);
    context->VSSetShaderResources(1, 1, &water_tex);
	context->VSSetShaderResources(4, 1, &peak_tex);

    ID3D11Buffer * cst_buf = graphicsBuffer;
    context->VSSetConstantBuffers(0, 1, &cst_buf);

    // viewport
    D3D11_VIEWPORT vp;
    memset(&vp, 0, sizeof(vp));
    vp.Width = float(mapWidth);
    vp.Height = float(mapHeight);
    vp.MinDepth = 0;
    vp.MaxDepth = 1;
    vp.TopLeftX = float(xOffset);
    vp.TopLeftY = 0;
    context->RSSetViewports(1, &vp);

    // pixel shader resources
    context->PSSetShaderResources(0, 1, &grass_tex);
    context->PSSetShaderResources(1, 1, &skybox_tex);
	context->PSSetShaderResources(2, 1, &colormap_tex);
	context->PSSetShaderResources(3, 1, &grid_tex);

    context->PSSetConstantBuffers(0, 1, &cst_buf);
    context->PSSetSamplers(0, 1, &linear_sampler);

    // setup depth buffer if we need to
    int rw, rh;
    int dw = -999, dh = 0;
    GetRenderTargetSize(render_target_view, rw, rh);
    if (m_psDepthStencil.get()) GetTextureSize(m_psDepthStencil.get(), dw, dh);
    if (rw != dw || rh != dh) createDepthStencil(rw, rh);

    // clear the depth buffer
    context->ClearDepthStencilView(m_psDepthStencilView.get(), D3D11_CLEAR_DEPTH, 1.0f, 0);

    // set render target
    context->OMSetRenderTargets(1, &render_target_view, m_psDepthStencilView.get());

    const int mesh_width = GetIntSetting("mesh_size_x");
    const int mesh_height = GetIntSetting("mesh_size_y");
    const UINT index_count = 6 * (mesh_width - 1) * (mesh_height - 1);

    auto bindMesh = [&]() {
        context->IASetInputLayout(m_psInputLayout.get());
        ID3D11Buffer* vert_buf = m_psMeshVertexBuffer.get();
        const UINT stride = sizeof(MeshVertex), offset = 0;
        context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
        context->IASetIndexBuffer(m_psMeshIndexBuffer.get(), DXGI_FORMAT_R32_UINT, 0);
    };
    auto drawMesh = [&](ID3D11VertexShader* vs, ID3D11PixelShader* ps) {
        context->VSSetShader(vs, 0, 0);
        context->PSSetShader(ps, 0, 0);
        context->DrawIndexed(index_count, 0, 0);
    };
    auto drawSkybox = [&]() {
        // The skybox is at depth 1 and never writes depth; drawn last in the
        // opaque pass, it can fill only pixels not covered by the meshes.
        context->OMSetDepthStencilState(m_psBackgroundDepthState.get(), 0);
        context->IASetInputLayout(m_psSkyboxInputLayout.get());
        ID3D11Buffer* vert_buf = m_psSkyboxVertexBuffer.get();
        const UINT stride = 3 * sizeof(float), offset = 0;
        context->IASetVertexBuffers(0, 1, &vert_buf, &stride, &offset);
        context->VSSetShader(m_psSkyboxVertexShader.get(), 0, 0);
        context->PSSetShader(m_psSkyboxPixelShader.get(), 0, 0);
        context->Draw(36, 0);
        context->OMSetDepthStencilState(nullptr, 0);
    };

    const float transparency = ClampWaterTransparency(GetSetting("Water Transparency"));
    if (transparency <= 0.0f) {
        // Preserve the original opaque rendering order and depth-culling behavior.
        bindMesh();
        drawMesh(m_psWaterVertexShader.get(), m_psWaterPixelShader.get());
        drawMesh(m_psTerrainVertexShader.get(), m_psTerrainPixelShader.get());
        if (drawBackground) drawSkybox();
    } else {
        // Draw the background without writing depth, then the opaque terrain.
        // This gives the water pass the correct color and depth to blend over.
        if (drawBackground) drawSkybox();
        bindMesh();
        drawMesh(m_psTerrainVertexShader.get(), m_psTerrainPixelShader.get());

        if (transparency < 1.0f) {
            const float opacity = 1.0f - transparency;
            const FLOAT blend_factor[4] = {opacity, opacity, opacity, opacity};
            context->OMSetBlendState(m_psWaterBlendState.get(), blend_factor, 0xffffffff);
            drawMesh(m_psWaterVertexShader.get(), m_psWaterPixelShader.get());
            context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        }
    }
}



namespace {
void CheckCaptureResult(HRESULT hr, const char* operation)
{
    if (FAILED(hr)) throw Coercri::DXError(operation, hr);
}

class CaptureComApartment {
public:
    CaptureComApartment() : result(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))
    {
        if (FAILED(result) && result != RPC_E_CHANGED_MODE)
            CheckCaptureResult(result, "Cannot initialize JPEG encoder");
    }
    ~CaptureComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
private:
    HRESULT result;
};

std::wstring CaptureWidePath(const std::string& path)
{
    const int length = MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, nullptr, 0);
    if (length <= 0) throw std::runtime_error("Invalid capture output path.");
    std::wstring wide(size_t(length), L'\0');
    if (!MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, &wide[0], length))
        throw std::runtime_error("Invalid capture output path.");
    return wide;
}

void CopyCaptureBgr(const BYTE* source, UINT rowPitch, UINT width, UINT height,
                    bool rgba, BYTE* bgr)
{
    for (UINT y=0; y<height; ++y) {
        const BYTE* row = source+size_t(y)*rowPitch;
        BYTE* output = bgr+size_t(y)*width*3u;
        for (UINT x=0; x<width; ++x) {
            output[3*x]   = row[4*x+(rgba ? 2 : 0)];
            output[3*x+1] = row[4*x+1];
            output[3*x+2] = row[4*x+(rgba ? 0 : 2)];
        }
    }
}

void WriteCaptureJpeg(const std::string& path, UINT width, UINT height, std::vector<BYTE>& bgr)
{
    using Microsoft::WRL::ComPtr;
    CaptureComApartment com;
    ComPtr<IWICImagingFactory> factory;
    CheckCaptureResult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(factory.GetAddressOf())), "Cannot create WIC imaging factory");
    ComPtr<IWICStream> stream;
    CheckCaptureResult(factory->CreateStream(stream.GetAddressOf()), "Cannot create JPEG stream");
    const std::wstring wide = CaptureWidePath(path);
    CheckCaptureResult(stream->InitializeFromFilename(wide.c_str(), GENERIC_WRITE), "Cannot open JPEG output");
    ComPtr<IWICBitmapEncoder> encoder;
    CheckCaptureResult(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, encoder.GetAddressOf()),
        "Cannot create JPEG encoder");
    CheckCaptureResult(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), "Cannot initialize JPEG encoder");
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> properties;
    CheckCaptureResult(encoder->CreateNewFrame(frame.GetAddressOf(), properties.GetAddressOf()),
        "Cannot create JPEG frame");
    if (properties) {
        PROPBAG2 option = {};
        option.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT quality = {};
        quality.vt = VT_R4;
        quality.fltVal = 0.95f;
        CheckCaptureResult(properties->Write(1, &option, &quality), "Cannot set JPEG quality");
    }
    CheckCaptureResult(frame->Initialize(properties.Get()), "Cannot initialize JPEG frame");
    CheckCaptureResult(frame->SetSize(width,height), "Cannot set JPEG dimensions");
    WICPixelFormatGUID pixelFormat = GUID_WICPixelFormat24bppBGR;
    CheckCaptureResult(frame->SetPixelFormat(&pixelFormat), "Cannot set JPEG pixel format");
    if (!IsEqualGUID(pixelFormat, GUID_WICPixelFormat24bppBGR))
        throw std::runtime_error("The JPEG encoder does not support 24-bit BGR.");
    const UINT stride = width*3u;
    CheckCaptureResult(frame->WritePixels(height,stride,UINT(bgr.size()),bgr.data()), "Cannot write JPEG pixels");
    CheckCaptureResult(frame->Commit(), "Cannot finish JPEG frame");
    CheckCaptureResult(encoder->Commit(), "Cannot finish JPEG file");
}
}

std::string ShallowWaterEngine::captureOutputDirectory()
{
    return resultDirectory() + "/captures";
}

std::string ShallowWaterEngine::saveCaptureJpeg(ID3D11RenderTargetView* rtv, UINT width, UINT height, bool domain) const
{
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3D11Resource> resource;
    rtv->GetResource(resource.GetAddressOf());
    ComPtr<ID3D11Texture2D> source;
    CheckCaptureResult(resource.As(&source), "Capture target is not a 2D texture");
    D3D11_TEXTURE2D_DESC desc = {};
    source->GetDesc(&desc);
    if (width == 0 || height == 0 || width > desc.Width || height > desc.Height ||
        uint64_t(width)*height*3u > UINT_MAX)
        throw std::runtime_error("Invalid JPEG capture dimensions.");
    const bool rgba = desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM ||
                      desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    const bool bgra = desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
                      desc.Format == DXGI_FORMAT_B8G8R8X8_UNORM ||
                      desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
                      desc.Format == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
    if (!rgba && !bgra) throw std::runtime_error("Unsupported capture render-target format.");

    // Copy just the requested viewport. The attached control panel is not part
    // of a Screen Capture; the already composited colorbar is included as-is.
    context->OMSetRenderTargets(0,nullptr,nullptr);
    ComPtr<ID3D11Texture2D> resolved;
    if (desc.SampleDesc.Count > 1) {
        D3D11_TEXTURE2D_DESC rd = desc;
        rd.SampleDesc.Count = 1; rd.SampleDesc.Quality = 0;
        rd.Usage = D3D11_USAGE_DEFAULT; rd.BindFlags = 0;
        rd.CPUAccessFlags = 0; rd.MiscFlags = 0;
        CheckCaptureResult(device->CreateTexture2D(&rd,nullptr,resolved.GetAddressOf()), "Cannot resolve capture target");
        context->ResolveSubresource(resolved.Get(),0,source.Get(),0,desc.Format);
        source = resolved;
    }
    D3D11_TEXTURE2D_DESC stagingDesc = {};
    stagingDesc.Width = width; stagingDesc.Height = height;
    stagingDesc.MipLevels = 1; stagingDesc.ArraySize = 1;
    stagingDesc.Format = desc.Format; stagingDesc.SampleDesc.Count = 1;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    CheckCaptureResult(device->CreateTexture2D(&stagingDesc,nullptr,staging.GetAddressOf()), "Cannot create JPEG readback");
    const D3D11_BOX crop = {0,0,0,width,height,1};
    context->CopySubresourceRegion(staging.Get(),0,0,0,0,source.Get(),0,&crop);
    std::vector<BYTE> bgr(size_t(width)*height*3u);
    {
        MapTexture mapped(*context,*staging.Get());
        CopyCaptureBgr(static_cast<const BYTE*>(mapped.msr.pData),mapped.msr.RowPitch,
                       width,height,rgba,bgr.data());
    }
    const std::string stem = captureOutputDirectory() + "/" +
        (domain ? "domain_t_" : "screen_t_") + snapshotTimeTag(matrixOutputTime);
    const std::string path = reserveGroup(stem,{".jpg"})+".jpg";
    try {
        WriteCaptureJpeg(path,width,height,bgr);
    } catch (...) {
        DeleteFileA(path.c_str());
        throw;
    }
    return path;
}

void ShallowWaterEngine::createShadersAndInputLayout()
{
    Coercri::ComPtrWrapper<ID3DBlob> bytecode;
	std::string shallow_water_fx = initSetting.exePath + "/shaders/graphics.fx";
	CreateVertexShader(device, shallow_water_fx.c_str(), "TerrainVertexShader", bytecode, m_psTerrainVertexShader);
    CreatePixelShader(device, shallow_water_fx.c_str(), "TerrainPixelShader", m_psTerrainPixelShader);

    CreateVertexShader(device, shallow_water_fx.c_str(), "WaterVertexShader", bytecode, m_psWaterVertexShader);
    CreatePixelShader(device, shallow_water_fx.c_str(), "WaterPixelShader", m_psWaterPixelShader);

    D3D11_INPUT_ELEMENT_DESC layout[] = {
        { "INT_POSITION", 0, DXGI_FORMAT_R32G32_SINT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }
    };

    ID3D11InputLayout *input_layout = 0;
    HRESULT hr = device->CreateInputLayout(&layout[0],
                                           1,
                                           bytecode->GetBufferPointer(),
                                           bytecode->GetBufferSize(),
                                           &input_layout);
    if (FAILED(hr)) {
        throw Coercri::DXError("CreateInputLayout failed", hr);
    }
    m_psInputLayout.reset(input_layout);

	std::string compute_hlsl = initSetting.exePath + "/shaders/compute.hlsl";
    const auto shaderDefines = SimulationShaderDefines();

	// ColumnSumReduce is used to superpose sinwaves to generate irregular waves.
	CreatePixelShader(device, compute_hlsl.c_str(), "ColumnSumReduce", m_psColumnSumReduceShader, 0, shaderDefines.data());
	CreatePixelShader(device, compute_hlsl.c_str(), "RowSumReduce", m_psRowSumReduceShader, 0, shaderDefines.data());

    CreateVertexShader(device, compute_hlsl.c_str(), "SimVertexShader", bytecode, m_psSimVertexShader, shaderDefines.data());
    CreatePixelShader(device, compute_hlsl.c_str(), "Pass1", m_psSimPixelShader[0], 0, shaderDefines.data());
    CreatePixelShader(device, compute_hlsl.c_str(), "Pass2", m_psSimPixelShader[1], 0, shaderDefines.data());
    CreatePixelShader(device, compute_hlsl.c_str(), "Pass3Predictor", m_psSimPixelShader[2], 0, shaderDefines.data());
    Coercri::ComPtrWrapper<ID3DBlob> peakBytecode;
    CreateVertexShader(device, compute_hlsl.c_str(), "PeakFullscreen", peakBytecode, peakVertex, shaderDefines.data());
    CreatePixelShader(device, compute_hlsl.c_str(),
        initSetting.okada_enabled && initSetting.okadaBottomDeform ?
            "PeakUpdateMovingBottom" : "PeakUpdate", peakPixel, 0, shaderDefines.data());
    CreatePixelShader(device, compute_hlsl.c_str(), "PeakResetDepth", peakResetDepthPixel, 0, shaderDefines.data());
    CreatePixelShader(device, compute_hlsl.c_str(), "StateWetDryMask", stateWetDryMaskPixel, 0, shaderDefines.data());

	if (initSetting.isBoussinesq){ // jewon removeing SRV RTV for boussinesq shaders
	CreatePixelShader(device, compute_hlsl.c_str(), "CopyFromXxAndXy", st_psCopyFromXxandXyPixelShader, 0, shaderDefines.data());
	CreatePixelShader(device, compute_hlsl.c_str(), "CyclicReduceDx", st_psCyclicReduceDx_PixelShader, 0, shaderDefines.data());
	CreatePixelShader(device, compute_hlsl.c_str(), "CyclicReduceDy", st_psCyclicReduceDy_PixelShader, 0, shaderDefines.data());
	CreatePixelShader(device, compute_hlsl.c_str(), "CyclicSubstituteXx", st_psCyclicSubstituteXx_PixelShader, 0, shaderDefines.data());
	CreatePixelShader(device, compute_hlsl.c_str(), "CyclicSubstituteXy", st_psCyclicSubstituteXy_PixelShader, 0, shaderDefines.data());
	} else {  // jewon removeing SRV RTV for boussinesq shaders
		st_psCopyFromXxandXyPixelShader.reset(nullptr); // jewon
		st_psCyclicReduceDx_PixelShader.reset(nullptr); // jewon
		st_psCyclicReduceDy_PixelShader.reset(nullptr); // jewon
		st_psCyclicSubstituteXx_PixelShader.reset(nullptr); // jewon
		st_psCyclicSubstituteXy_PixelShader.reset(nullptr); // jewon
	}
	CreatePixelShader(device, compute_hlsl.c_str(), "AddSolitaryWave", m_psAddSolitaryWaveShader, 0, shaderDefines.data());

    CreatePixelShader(device, compute_hlsl.c_str(), "GetStats", m_psGetStatsPixelShader, 0, shaderDefines.data());

	createBoundaryShadersInit();

    D3D11_INPUT_ELEMENT_DESC sim_layout[] = {
        { "TEX_IDX", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }
    };

    hr = device->CreateInputLayout(&sim_layout[0],
                                   1,
                                   bytecode->GetBufferPointer(),
                                   bytecode->GetBufferSize(),
                                   &input_layout);
    if (FAILED(hr)) {
        throw Coercri::DXError("CreateInputLayout failed", hr);
    }
    m_psSimInputLayout.reset(input_layout);
}

void ShallowWaterEngine::createBoundaryShadersInit(){


	std::string compute_hlsl = initSetting.exePath + "/shaders/compute.hlsl";
    const auto shaderDefines = SimulationShaderDefines();

	if(initSetting.northBoundary.hasChanged){
		std::string northBoundary = "NorthBoundary" + initSetting.northBoundary.type;
		CreatePixelShader(device, compute_hlsl.c_str(), northBoundary.c_str(), m_psBoundaryPixelShader[0], 0, shaderDefines.data());
		initSetting.northBoundary.hasChanged = false;
	}
	if(initSetting.eastBoundary.hasChanged){
		std::string eastBoundary = "EastBoundary" + initSetting.eastBoundary.type;
		CreatePixelShader(device, compute_hlsl.c_str(), eastBoundary.c_str(), m_psBoundaryPixelShader[1], 0, shaderDefines.data());
		initSetting.eastBoundary.hasChanged = false;
	}
	if(initSetting.southBoundary.hasChanged){
		std::string southBoundary = "SouthBoundary" + initSetting.southBoundary.type;
		CreatePixelShader(device, compute_hlsl.c_str(), southBoundary.c_str(), m_psBoundaryPixelShader[2], 0, shaderDefines.data());
		initSetting.southBoundary.hasChanged = false;
	}
	if(initSetting.westBoundary.hasChanged){
		std::string westBoundary = "WestBoundary" + initSetting.westBoundary.type;
		CreatePixelShader(device, compute_hlsl.c_str(), westBoundary.c_str(), m_psBoundaryPixelShader[3], 0, shaderDefines.data());
		initSetting.westBoundary.hasChanged = false;
	}
}

void ShallowWaterEngine::createBoundaryShaders(){

	std::string compute_hlsl = initSetting.exePath + "/shaders/compute.hlsl";
    const auto shaderDefines = SimulationShaderDefines();

	if(initSetting.northBoundary.hasChanged){
		std::string northBoundary = "NorthBoundary" + initSetting.northBoundary.type;
		CreatePixelShader(device, compute_hlsl.c_str(), northBoundary.c_str(), m_psBoundaryPixelShader[0], 0, shaderDefines.data());

		if (initSetting.northBoundary.type == "IrregularWaves"){
			fillIrregularWavesDataConstantBuffer ("NORTH");
		}
		//fillUniformTimeSeriesMainMemoryBuffer ();

		initSetting.northBoundary.hasChanged = false;
	}
	if(initSetting.eastBoundary.hasChanged){
		std::string eastBoundary = "EastBoundary" + initSetting.eastBoundary.type;
		CreatePixelShader(device, compute_hlsl.c_str(), eastBoundary.c_str(), m_psBoundaryPixelShader[1], 0, shaderDefines.data());

		if (initSetting.eastBoundary.type == "IrregularWaves"){
			fillIrregularWavesDataConstantBuffer ("EAST");
		}
		//fillUniformTimeSeriesMainMemoryBuffer ();

		initSetting.eastBoundary.hasChanged = false;
	}
	if(initSetting.southBoundary.hasChanged){
		std::string southBoundary = "SouthBoundary" + initSetting.southBoundary.type;
		CreatePixelShader(device, compute_hlsl.c_str(), southBoundary.c_str(), m_psBoundaryPixelShader[2], 0, shaderDefines.data());

		if (initSetting.southBoundary.type == "IrregularWaves"){
			fillIrregularWavesDataConstantBuffer ("SOUTH");
		}
		//fillUniformTimeSeriesMainMemoryBuffer ();

		initSetting.southBoundary.hasChanged = false;
	}
	if(initSetting.westBoundary.hasChanged){
		std::string westBoundary = "WestBoundary" + initSetting.westBoundary.type;
		CreatePixelShader(device, compute_hlsl.c_str(), westBoundary.c_str(), m_psBoundaryPixelShader[3], 0, shaderDefines.data());

		if (initSetting.westBoundary.type == "IrregularWaves"){
			fillIrregularWavesDataConstantBuffer ("WEST");
		}
		//fillUniformTimeSeriesMainMemoryBuffer ();

		initSetting.westBoundary.hasChanged = false;
	}
}

// create the heightfield vertex and index buffers.
// (needs to be called again every time the mesh size changes.)
void ShallowWaterEngine::createMeshBuffers()
{
    const int width = GetIntSetting("mesh_size_x");
    const int height = GetIntSetting("mesh_size_y");

    // fill in the array of vertex positions
    // (these are texture indices -- add two to avoid the ghost zones)

    boost::scoped_array<MeshVertex> vertices(new MeshVertex[width*height]);

    for (int j = 0; j < height; ++j) {
        for (int i = 0; i < width; ++i) {
            MeshVertex &v = vertices[j * width + i];
            v.x = i + 2;
            v.y = j + 2;
        }
    }

    // create data for the index buffer
    boost::scoped_array<int> indices(new int[6 * (width-1) * (height-1)]);
    int *p = &indices[0];
    for (int j = 0; j < height - 1; ++j) {
        for (int i = 0; i < width - 1; ++i) {
            const int tl = (j+1) * width + i;
            const int bl = j * width + i;
            const int tr = (j+1) * width + i+1;
            const int br = j * width + i+1;

            // write triangles in clockwise order.
            *p++ = tl;
            *p++ = br;
            *p++ = bl;

            *p++ = tl;
            *p++ = tr;
            *p++ = br;
        }
    }

    // create the vertex buffer
    D3D11_BUFFER_DESC bd;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(MeshVertex) * width * height;
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;

    D3D11_SUBRESOURCE_DATA sd;
    memset(&sd, 0, sizeof(sd));
    sd.pSysMem = &vertices[0];

    ID3D11Buffer *pBuffer;
    HRESULT hr = device->CreateBuffer(&bd, &sd, &pBuffer);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create mesh vertex buffer", hr);
    }
    m_psMeshVertexBuffer.reset(pBuffer);

    // create the index buffer
    bd.ByteWidth = sizeof(int) * 6 * (width-1) * (height-1);
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    sd.pSysMem = &indices[0];
    sd.SysMemPitch = 0;

    hr = device->CreateBuffer(&bd, &sd, &pBuffer);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create mesh index buffer", hr);
    }
    m_psMeshIndexBuffer.reset(pBuffer);
}

void ShallowWaterEngine::createSimBuffers()
{
    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");

    CreateSimBuffer(device, m_psSimVertexBuffer11, 1, 1, nx + 3, ny + 3);   // single ghost layer around each side
    CreateSimBuffer(device, m_psSimVertexBuffer10, 1, 1, nx + 2, ny + 2);   // west/south ghost layer only
    CreateSimBuffer(device, m_psSimVertexBuffer00, 2, 2, nx + 2, ny + 2);   // interior zones only

    CreateSimBuffer(device, m_psGetStatsVertexBuffer, 0, 0, nx/4, ny/4);

	int northBoundaryWidth = boundaryStripWidth(initSetting.northBoundary);
	int eastBoundaryWidth  = boundaryStripWidth(initSetting.eastBoundary);
	int southBoundaryWidth = boundaryStripWidth(initSetting.southBoundary);
	int westBoundaryWidth  = boundaryStripWidth(initSetting.westBoundary);

    CreateSimBuffer(device, m_psBoundaryVertexBuffer[0], 0, ny+4 - northBoundaryWidth, nx+4, ny+4);  // north border
    CreateSimBuffer(device, m_psBoundaryVertexBuffer[1], nx+4 - eastBoundaryWidth, 0, nx+4, ny+4);  // east border
    CreateSimBuffer(device, m_psBoundaryVertexBuffer[2], 0, 0, nx+4, southBoundaryWidth);   // south border
    CreateSimBuffer(device, m_psBoundaryVertexBuffer[3], 0, 0, westBoundaryWidth, ny+4);   // west border

	if (initSetting.isBoussinesq){ // jewon boussinesq
	//ST_ creating vertex buffers for Cyclic reduction process
	const int countOfMatricesXdirection = st_getCountOfMatrices(nx);
	int arrayLength = nx;
	for(int i = 0; i < countOfMatricesXdirection; i++){
		CreateSimBuffer(device, st_psCyclicReductionX_VertexBuffer[i], 2, 2, arrayLength + 2, ny+2);   // interior zone in X direction. ghost zones are ignored.
		arrayLength/=2;
	}

	const int countOfMatricesYdirection = st_getCountOfMatrices(ny);
	arrayLength = ny;
	for(int i = 0; i < countOfMatricesYdirection; i++){
		CreateSimBuffer(device, st_psCyclicReductionY_VertexBuffer[i], 2, 2, nx+2, arrayLength + 2);   // interior zone in Y direction. ghost zones are ignored.
		arrayLength/=2;
	}
	} else { // jewon boussinesq
		for (int i =0; i<ST_MAX_CR_MATRIX_NUM_X; ++i){
			st_psCyclicReductionX_VertexBuffer[i].reset(nullptr); // jewon
		}
		for (int i =0; i<ST_MAX_CR_MATRIX_NUM_Y; ++i){
			st_psCyclicReductionY_VertexBuffer[i].reset(nullptr); // jewon
		}
	}

}

// Creates the terrain texture (leaving it uninitialized)
void ShallowWaterEngine::createTerrainTexture()
{
    // allow space for two ghost zones around each edge (four in total)
    CreateTexture(device,
                  GetIntSetting("mesh_size_x") + 4,
                  GetIntSetting("mesh_size_y") + 4,
                  0,  // initial data
                  DXGI_FORMAT_R32G32B32_FLOAT,
                  false,  // staging
                  m_psTerrainTexture,
                  &m_psTerrainTextureView,
                  0);

    CreateTexture(device,
                  GetIntSetting("mesh_size_x") + 4,
                  GetIntSetting("mesh_size_y") + 4,
                  0,  // initial data
                  DXGI_FORMAT_R32G32B32_FLOAT,
                  false,
                  m_psBottomTexture,
                  &m_psBottomTextureView,
                  0);

    if (!initSetting.isCartesianGrid) {
        CreateTexture(device,
                      GetIntSetting("mesh_size_y") + 4,
                      1,
                      0,  // initial data
                      DXGI_FORMAT_R32G32B32A32_FLOAT,
                      false,
                      m_psMetricTexture,
                      &m_psMetricTextureView,
                      0);
    } else {
        // The Cartesian shader has no metric SRV.
        m_psMetricTextureView.reset(nullptr);
        m_psMetricTexture.reset(nullptr);
    }
}



void ShallowWaterEngine::createTridiagonalCoefTextures()
{

    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");
	const int nx_plus_4=nx+4;
	const int ny_plus_4=ny+4;
	const float W = GetSetting("valley_width");
	const float L = GetSetting("valley_length");
	// const float delta_x = W / (nx-1);
	const float dx_global = W / (nx - 1); // jewon
	const float delta_y = L / (ny-1);
	// const float delta_x2 = delta_x * delta_x;
	const float delta_y2 = delta_y * delta_y;
	const float sea_level = initSetting.isBoussinesq ? initSetting.stillWaterElevation : -9999; // is model is not boussinesq set sea level to -9999 to make the coeffs ABC = (0,1,0);

	boost::scoped_array<float> matCoeffs[ST_MAX_CR_MATRIX_NUM_X];
	const int countOfMatricesXdirection = st_getCountOfMatrices(nx);
	int arrayLength=nx;

	for (int i=0; i<ST_MAX_CR_MATRIX_NUM_X;++i){  //ST_:This can be done till countOfMatricesXdirection, to be on the safe side, I intilize all the ST_MAX_CR_MATRIX_NUM_X scoped arrays.
		matCoeffs[i].reset(new float[(arrayLength+4) * (ny_plus_4) * 4]); //ST_: ny could be used instead of ny_plus_4
		arrayLength /= 2;
	}

/////////////

	//ST_: Making the first (num 0) MatCoeff of ABCx.
	int counter = 0;
	for (int i = 0; i < ny_plus_4; ++i) {
		const int ii = std::max(2, std::min(ny+1, i));

		double lon_deg_dummy = 0.0; // jewon
		double lat_deg = 0.0; // jewon
		TerrainGetCellLonLat(2, ii, lon_deg_dummy, lat_deg); // jewon

		const double lat_rad = lat_deg * 3.14159265358979323846 / 180.0; // jewon
		const float coslat = static_cast<float>(std::cos(lat_rad)); // jewon
		const float delta_x_local = dx_global * std::max(coslat, 1.0e-6f); // jewon
		const float delta_x2_local = delta_x_local * delta_x_local; // jewon

		for (int j = 0; j <= 1; ++j) { // set the Left Margin to (A,B,C)=(0,1,0)
	        //const int ii = std::max(2, std::min(nx+1, i));
			//const float B = g_bottom[(nx+4) * jj + ii].BA;
			matCoeffs[0][counter]=0; // .r=A
			counter++;
			matCoeffs[0][counter]=1; // .g=B
			counter++;
			matCoeffs[0][counter]=0; // .b=C
			counter++;
			matCoeffs[0][counter]=0; // .a=not used.
			counter++;
		}

		for (int j = 2; j <= nx_plus_4-2-1; ++j) {
			const int jj = std::max(2, std::min(nx+1, j));
			float d_here = std::max(0.0f, sea_level - g_bottom[(nx+4) * ii + jj].BA);
			float d_right_right = std::max(0.0f, sea_level - g_bottom[(nx+4) * ii + jj+2].BA);
			float d_right = std::max(0.0f, sea_level - g_bottom[(nx+4) * ii + jj+1].BA);
			float d_left = std::max(0.0f, sea_level - g_bottom[(nx+4) * ii + jj-1].BA);
			float d_left_left = std::max(0.0f, sea_level - g_bottom[(nx+4) * ii + jj-2].BA);

			// const float K1x = (BCOEF+1/3.0f) * (d_here * d_here /delta_x2); //delta_x2 is delta_x*delta_x
			// const float K2x = (d_here /delta_x2) * (-d_right_right + 8*d_right - 8*d_left + d_left_left); //delta_x2 is delta_x*delta_x
			const float K1x = (BCOEF + 1.0f / 3.0f) * (d_here * d_here / delta_x2_local); // jewon
			const float K2x = (d_here / delta_x2_local) * (-d_right_right + 8 * d_right - 8 * d_left + d_left_left); // jewon
			matCoeffs[0][counter] = -K1x + K2x/72.0f;//.1*(j+1-2); // .r=A
			if (j==2) {
				matCoeffs[0][counter] = 0; // .r=A  set the first meaningful A to zero.
			}
			counter++;
			matCoeffs[0][counter] = 1 + 2*K1x;//j+1-2; // .g=B
			counter++;
			matCoeffs[0][counter] = -(K1x + K2x/72.0f);//.1*(j+1-2)+0.05; // .b=C
			if (j==nx_plus_4-2-1) {
				matCoeffs[0][counter] = 0; // .b=C  set the last meaningful C to zero.
			}
			counter++;
			matCoeffs[0][counter] = 0; // .a=not used.
			counter++;
		}

		for (int j = 0; j <= 1; ++j) { // set the Right Margin to (A,B,C)=(0,1,0)
	        //const int jj = std::max(2, std::min(ny+1, j));
			//const float B = g_bottom[(nx+4) * jj + ii].BA;
			matCoeffs[0][counter]=0; // .r=A
			counter++;
			matCoeffs[0][counter]=1; // .g=B
			counter++;
			matCoeffs[0][counter]=0; // .b=C
			counter++;
			matCoeffs[0][counter]=0; // .a=not used.
			counter++;
		}
	}

	arrayLength = nx;

	//ST_: Buliding the rest of the matrices using CR.
	for (int k=1; k<countOfMatricesXdirection;++k){
		int counter=0;
		int previousCounter=8;
		int endX=arrayLength+4-2;
		for (int i = 0; i < ny_plus_4; ++i) {

			for (int j = 0; j <= 1; ++j) { // set the Left Margin to (A,B,C)=(0,1,0)
				matCoeffs[k][counter]=0; // .r=A
				counter++;
				matCoeffs[k][counter]=1; // .g=B
				counter++;
				matCoeffs[k][counter]=0; // .b=C
				counter++;
				matCoeffs[k][counter]=0; // .a=not used.
				counter++;
			}

			int startX=4; // skip the margin values.
			previousCounter=((startX-1)*4)+((i)*(arrayLength+4))*4;

			for (int j = startX; j <= endX ; j=j+2) {

				float k1= matCoeffs[k-1][previousCounter]/matCoeffs[k-1][previousCounter-4+1]; // A_i/B_(i-1)
				float k2= matCoeffs[k-1][previousCounter+1+1]/matCoeffs[k-1][previousCounter+4+1]; // C_i/B_(i+1)

				matCoeffs[k][counter]=-matCoeffs[k-1][previousCounter-4]*k1;  // .r=A   % aOut=-aInLeft*k1
				counter++;

				matCoeffs[k][counter]=matCoeffs[k-1][previousCounter+1]-matCoeffs[k-1][previousCounter+2-4]*k1-matCoeffs[k-1][previousCounter+4]*k2;  // .g=B  % bOut=bIn-cInLeft*k1-aInRight*k2
				counter++;

				matCoeffs[k][counter]=-matCoeffs[k-1][previousCounter+2+4]*k2;  // .b=C  % cOut=-cInRight*k2
				counter++;
				matCoeffs[k][counter]=0; // .a=not used.
				counter++;
				previousCounter=previousCounter+2*4; // two jumps to reach the next even/odd equation
			}

			for (int j = 0; j <= 1; ++j) { // set the Right Margin to (A,B,C)=(0,1,0)
				matCoeffs[k][counter]=0; // .r=A
				counter++;
				matCoeffs[k][counter]=1; // .g=B
				counter++;
				matCoeffs[k][counter]=0; // .b=C
				counter++;
				matCoeffs[k][counter]=0; // .a=not used.
				counter++;
			}
		}
		arrayLength/=2;
	}

	D3D11_SUBRESOURCE_DATA matCoeffSubData;
    memset(&matCoeffSubData, 0, sizeof(matCoeffSubData));
	arrayLength=nx;
	for (int k=0; k<countOfMatricesXdirection;++k){

		matCoeffSubData.pSysMem = &matCoeffs[k][0];
		matCoeffSubData.SysMemPitch = (arrayLength+4) * 4 * sizeof(float);
		CreateTexture(device,    //The Coeff matrix
					  arrayLength+4,
					  ny_plus_4,
					  &matCoeffSubData,
					  DXGI_FORMAT_R32G32B32A32_FLOAT,
					  false,
					  st_psTriDigTexture_ABCx[k],
					  &st_psTriDigTextureView_ABCx[k],
					  &st_psTriDigRenderTargetView_ABCx[k]);
		arrayLength/=2;
	}

	//st_DumpToFileForDebug(context, m_psFullSizeStagingTexture.get(), st_psTriDigTexture_ABCx[0].get(), nx, ny);

	boost::scoped_array<float> matCoeffs_y[ST_MAX_CR_MATRIX_NUM_Y];
	const int countOfMatricesYdirection = st_getCountOfMatrices(ny);
	arrayLength=ny;

	for (int i=0; i<ST_MAX_CR_MATRIX_NUM_Y;++i){  //ST_:This can be done till countOfMatricesYdirection, to be on the safe side, I intilize all the ST_MAX_CR_MATRIX_NUM_Y scoped arrays.
		matCoeffs_y[i].reset(new float[(arrayLength+4) * (nx_plus_4) * 4]); //ST_: ny can be used instead of ny_plus_4
		arrayLength/=2;
	}

	//ST_: Making the first (num 0) MatCoeff of ABCy.
	counter=0;
	for (int i = 0; i < ny_plus_4; ++i) {
		const int ii = std::max(2, std::min(ny+1, i));
		for (int j = 0; j < nx_plus_4; ++j) {
			if ((i==0 || i==1) || (i==ny_plus_4-2 || i==ny_plus_4-1) ){
				matCoeffs_y[0][counter]=0;//.1*(j+1-2); // .r=A
				counter++;
				matCoeffs_y[0][counter]=1;//j+1-2; // .g=B
				counter++;
				matCoeffs_y[0][counter]=0;//.1*(j+1-2)+0.05; // .b=C
				counter++;
				matCoeffs_y[0][counter]=0; // .a=not used.
				counter++;
			}
			else{
				const int jj = std::max(2, std::min(nx+1, j));

				float d_here = std::max(0.0f, sea_level - g_bottom[(nx+4) * ii + jj].BA);
				float d_up_up = std::max(0.0f, sea_level - g_bottom[(nx+4) * (ii+2) + jj].BA);
				float d_up = std::max(0.0f, sea_level - g_bottom[(nx+4) * (ii+1) + jj].BA);
				float d_down = std::max(0.0f, sea_level - g_bottom[(nx+4) * (ii-1) + jj].BA);
				float d_down_down = std::max(0.0f, sea_level - g_bottom[(nx+4) * (ii-2) + jj].BA);



				const float K1y = (BCOEF + 1/3.0f) * (d_here * d_here /delta_y2); //delta_y2 is delta_y*delta_y
				const float K2y = (d_here / delta_y2) * (-d_up_up + 8*d_up - 8*d_down + d_down_down); //delta_x2 is delta_x*delta_x

				matCoeffs_y[0][counter] = -K1y + K2y/72.0f;//.1*(i+1-2); // .r=A
				if (i==2) {
					matCoeffs_y[0][counter] = 0; // .r=A  set the first meaningful A to zero.
				}
				counter++;
				matCoeffs_y[0][counter] = 1 + 2*K1y;//i+1-2; // .g=B
				counter++;
				matCoeffs_y[0][counter] = -(K1y + K2y/72.0f);//.1*(i+1-2)+0.05; // .b=C
				if (i == ny_plus_4-2-1) {
					matCoeffs_y[0][counter] = 0; // .b=C  set the last meaningful C to zero.
				}
				counter++;
				matCoeffs_y[0][counter]=0; // .a=not used.
				counter++;
			}
		}
	}

	arrayLength=ny/2;

	//ST_: Buliding the rest of the matrices using CR.
	for (int k=1; k<countOfMatricesYdirection;++k){
		int counter=0;
		for (int i = 0; i < arrayLength+4; ++i) {
			for (int j = 0; j < nx_plus_4; ++j) {
				if ((i==0 || i==1) || (i==arrayLength+4-2 || i==arrayLength+4-1) ){
					matCoeffs_y[k][counter]=0;// .r=A
					counter++;
					matCoeffs_y[k][counter]=1; // .g=B
					counter++;
					matCoeffs_y[k][counter]=0; // .b=C
					counter++;
					matCoeffs_y[k][counter]=0; // .a=not used.
					counter++;
				}
				else{
					int counterBefore=((i-1)*2+1-1)*(nx+4)*4+j*4; //aInLeft
					int counterHere=((i-1)*2+1)*(nx+4)*4+j*4; //aIn
					int counterAfter=((i-1)*2+1+1)*(nx+4)*4+j*4; //aInRight


					float k1= matCoeffs_y[k-1][counterHere]/matCoeffs_y[k-1][counterBefore+1]; // A_i/B_(i-1)
					float k2= matCoeffs_y[k-1][counterHere+2]/matCoeffs_y[k-1][counterAfter+1]; // C_i/B_(i+1)

					matCoeffs_y[k][counter] = -matCoeffs_y[k-1][counterBefore]*k1;  // .r=A   % aOut=-aInLeft*k1
					counter++;

					matCoeffs_y[k][counter] = matCoeffs_y[k-1][counterHere+1]-matCoeffs_y[k-1][counterBefore+2]*k1-matCoeffs_y[k-1][counterAfter]*k2;  // .g=B  % bOut=bIn-cInLeft*k1-aInRight*k2
					counter++;

					matCoeffs_y[k][counter] = -matCoeffs_y[k-1][counterAfter+2]*k2;  // .b=C  % cOut=-cInRight*k2
					counter++;
					matCoeffs_y[k][counter] = 0; // .a=not used.
					counter++;
				}
			}
		}
		arrayLength/=2;
	}

    memset(&matCoeffSubData, 0, sizeof(matCoeffSubData));
	arrayLength=ny;
	for (int k=0; k<countOfMatricesYdirection;++k){

		matCoeffSubData.pSysMem = &matCoeffs_y[k][0];
		matCoeffSubData.SysMemPitch = (nx+4) * 4 * sizeof(float);
		CreateTexture(device,    //The Coeff matrix
					  nx_plus_4,
					  arrayLength+4,
					  &matCoeffSubData,
					  DXGI_FORMAT_R32G32B32A32_FLOAT,
					  false,
					  st_psTriDigTexture_ABCy[k],
					  &st_psTriDigTextureView_ABCy[k],
					  &st_psTriDigRenderTargetView_ABCy[k]);
		arrayLength/=2;
	}
}
// Creates and initializes the simulation textures
// Precondition: terrain heightfield is up to date
void ShallowWaterEngine::createSimTextures(ResetType reset_type)
{
	// *******************************************************************************
	// *******************************************************************************
	// ******************************** IMPORTANT NOTE *******************************
	//
	// Stephen (NLSW developer) used i and j as indices for x and y, respectively.
	// Sasan (Boussinesq developer) used i and j as indices for y and x, respectively.
	// Therefore in each [nested] loop you should double check
	// which index is used in what direction.
	//
	// ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
	// ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ READ THIS ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
	// ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");
	const int nx_plus_4=nx+4;
	const int ny_plus_4=ny+4;
	const float W = GetSetting("valley_width");
	const float L = GetSetting("valley_length");
	const float delta_x = W / (nx-1);
	const float delta_y = L / (ny-1);
	const float delta_x2 = delta_x * delta_x;
	const float delta_y2 = delta_y * delta_y;
	const float sea_level = initSetting.isBoussinesq ? initSetting.stillWaterElevation : -9999; // is model is not boussinesq set sea level to -9999 to make the coeffs ABC = (0,1,0);

	//const float dam_pos = GetSetting("dam_position");

	//some random numbers to generate initial condition
    const float xmin = -W/6;
    const float xmax = W/6;
    const float ymin = L/3;
    const float ymax = 2*L/3;

    float init_w = 0;
	/*
    if (reset_type == R_VALLEY) {
        // find the height of the lowest point along the dam
        float B_min = 99999999.f;
        for (float x = -W/2; x < W/2; x += W/(nx-1)) {
            B_min = std::min(B_min, GetTerrainHeight(x, dam_pos));
        }

        init_w = B_min + 1;
    } else if (reset_type == R_SEA) {
        init_w = initSetting.stillWaterElevation;
    }
	*/

    std::ifstream fileIn((initSetting.initWFileName).c_str());
    StartupProgress::Stage progress(fileIn ?
        "Reading hotstart and building initial state (CPU)..." :
        (!initSetting.okadaGpu && initSetting.okada_enabled && !initSetting.okada_faults.empty() ?
         "Building initial water state and Okada (CPU)..." :
         "Building initial water state (CPU)..."));
    boost::scoped_array<float> ic(new float[(nx+4) * (ny+4) * 4]);
    float *p = &ic[0];

	for (int j = 0; j < ny + 4; ++j) {

		for (int i = 0; i < nx + 4; ++i) {
			const int ii = std::max(2, std::min(nx + 1, i));
			const int jj = std::max(2, std::min(ny + 1, j));
			const float B = g_bottom[(nx + 4) * jj + ii].BA;
			const float waterDepth = std::max(0.0f, initSetting.stillWaterElevation - B);
			const float x = (ii - 2)*W / (nx - 1) - W / 2;
			const float y = (jj - 2)*L / (ny - 1);
			float w = B;
			float hu = 0;
			float hv = 0;
			float Bu, Br, Bd, Bl;
			float Bmax, Bmin;

			int xIndex, yIndex;
			float alphaIn;

			if (fileIn) //if there is a hotstart file.
			{
				fileIn >> xIndex >> yIndex >> w >> hu >> hv >> alphaIn;
			}
			else
			{
				w = std::max(initSetting.stillWaterElevation, B);
				Br = g_bottom[(nx + 4) * (jj + 0) + (ii + 0)].BX;
				Bl = g_bottom[(nx + 4) * (jj + 0) + (ii - 1)].BX;
				Bu = g_bottom[(nx + 4) * (jj + 0) + (ii + 0)].BY;
				Bd = g_bottom[(nx + 4) * (jj - 1) + (ii + 0)].BY;
				Bmax = std::max({ Br, Bl, Bu, Bd });
				Bmin = std::min({ Br, Bl, Bu, Bd });
				if (initSetting.stillWaterElevation < Bmax && initSetting.stillWaterElevation > Bmin) {
					w = initSetting.stillWaterElevation;
				}

				hu = 0; hv = 0;
			}

/*			Br = g_bottom[(nx + 4) * (jj + 0) + (ii + 0)].BX;
			Bl = g_bottom[(nx + 4) * (jj + 0) + (ii - 1)].BX;
			Bu = g_bottom[(nx + 4) * (jj + 0) + (ii + 0)].BY;
			Bd = g_bottom[(nx + 4) * (jj - 1) + (ii + 0)].BY;
			Bmax = std::max({ Br, Bl, Bu, Bd });
			Bmin = std::min({ Br, Bl, Bu, Bd });
			if (initSetting.stillWaterElevation < Bmax && initSetting.stillWaterElevation > Bmin) {
				w = initSetting.stillWaterElevation;
			}
*/
			for (int scounter = 0; scounter < initSetting.countOfSolitons; scounter++)
			{
				Soliton tempSoliton = initSetting.solitons[scounter];
				if (tempSoliton.param_h != 0) {


					float vert_dist_from_center = abs(sin(tempSoliton.theta) * (delta_x*i - tempSoliton.xc)) +
						abs(cos(tempSoliton.theta) * (delta_y*j - tempSoliton.yc));

					float tempState[4]; // SOON
					if (vert_dist_from_center > tempSoliton.length / 2.0f) {
						float temp_param_h = 0;
						/*
						const float x_for_temp_param_h = tempSoliton.xc + tempSoliton.length/2.0f * sin(tempSoliton.theta)
														 + (vert_dist_from_center - tempSoliton.length/2.0f) * cos(tempSoliton.theta);
						const float y_for_temp_param_h = tempSoliton.yc + tempSoliton.length/2.0f * cos(tempSoliton.theta)
														 - (vert_dist_from_center - tempSoliton.length/2.0f) * sin(tempSoliton.theta);

						solitaryWave (waterDepth, tempSoliton.param_h, tempSoliton.theta, tempSoliton.xc, tempSoliton.yc, x_for_temp_param_h, y_for_temp_param_h, &temp_param_h, &tempState[1], &tempState[2]);
						*/
						const float smoothing_length = PI / sqrt(0.75f * tempSoliton.param_h / pow(waterDepth, 3));
						if (vert_dist_from_center - tempSoliton.length / 2.0f < smoothing_length) {
							temp_param_h = tempSoliton.param_h * (0.5f * cos(PI / smoothing_length * (vert_dist_from_center - tempSoliton.length / 2.0f)) + 0.5f);
						}
						else {
							temp_param_h = 0;
						}
						solitaryWave(waterDepth, temp_param_h, tempSoliton.theta, tempSoliton.xc, tempSoliton.yc, delta_x*i, delta_y*j, &tempState[0], &tempState[1], &tempState[2]);
					}
					else {
						solitaryWave(waterDepth, tempSoliton.param_h, tempSoliton.theta, tempSoliton.xc, tempSoliton.yc, delta_x*i, delta_y*j, &tempState[0], &tempState[1], &tempState[2]);

					}
					w += tempState[0];
					hu += tempState[1];
					hv += tempState[2];
				}
			}

			// Gaussian Hump initial cond. jewon
			if (!fileIn && initSetting.gaussianHump.enabled)
			{
				double lon_deg = 0.0;
				double lat_deg = 0.0;

				if (TerrainGetCellLonLat(ii, jj, lon_deg, lat_deg))
				{
					const double R = 6378137.0;
					const double PI = std::acos(-1.0);

					const double lon0 = initSetting.gaussianHump.lon_deg;
					const double lat0 = initSetting.gaussianHump.lat_deg;

					double dlon_deg = (lon_deg - lon0);
					if (dlon_deg > 	180.0) dlon_deg -= 360.0;
					if (dlon_deg < -180.0) dlon_deg += 360.0;
					const double dlon = dlon_deg * (PI / 180.0);
					const double dlat = (lat_deg - lat0) * (PI / 180.0);
					const double lat0r = lat0 * (PI / 180.0);

					const double x_m = R * std::cos(lat0r) * dlon;
					const double y_m = R * dlat;
					const double r2 = x_m * x_m + y_m * y_m;

					const double sigma = std::max(1.0, (double)initSetting.gaussianHump.diameter_m * 0.25);
					const double one_over_2sigma2 = 1.0 / (2.0 * sigma * sigma);

					const double eta = (double)initSetting.gaussianHump.height_m * std::exp(-r2 * one_over_2sigma2);

					if (waterDepth > 0.0f) {
						w += (float)eta;
					}
				}
			}

			// Okada initial cond. jewon
			if (!fileIn && !initSetting.okadaGpu && !initSetting.okadaBottomDeform && initSetting.okada_enabled && !initSetting.okada_faults.empty())
			{
				double lon_deg = 0.0;
				double lat_deg = 0.0;

				if (TerrainGetCellLonLat(ii, jj, lon_deg, lat_deg))
				{
					const double R = 6378137.0;
					const double PI = std::acos(-1.0);

					double eta_okada_sum = 0.0;

					for (size_t k = 0; k < initSetting.okada_faults.size(); ++k)
					{
						const OkadaSetting& fault = initSetting.okada_faults[k];
                        if (fault.rupture_time_s > 0) continue;

						const double lon0 = fault.lon_deg;
						const double lat0 = fault.lat_deg;

						double dlon_deg = lon_deg - lon0;
						if (dlon_deg > 180.0) dlon_deg -= 360.0;
						if (dlon_deg < -180.0) dlon_deg += 360.0;

						const double dlon = dlon_deg * (PI / 180.0);
						const double dlat = (lat_deg - lat0) * (PI / 180.0);
						const double lat0r = lat0 * (PI / 180.0);

						const double x_m = R * std::cos(lat0r) * dlon;
						const double y_m = R * dlat;

						eta_okada_sum += okada::vertical_displacement(x_m, y_m, fault);
					}

					if (waterDepth > 0.0f) {
						w += static_cast<float>(eta_okada_sum);
					}
				}
			}


			// initial condition
			*p++ = w;  // w
			*p++ = hu;  // hu
			*p++ = hv;  // hv
            *p++ = static_cast<float>(WetDryMask::Wet); // mask initialized after sources and ghost cells
		}
	}
    // Apply the sum once before extending the physical cells into ghost layers.
    if (nextRupture < ruptureMaps.size() && ruptureMaps[nextRupture].first == 0) {
        progress.next("Reading and applying initial rupture maps (CPU)...");
        const bool deformBottom = initSetting.okadaBottomDeform;
        const int corner = deformBottom ? 1 : 0;
        auto delta = readDueFaults(ruptureMaps,nextRupture,0,nx+corner,ny+corner);
        if (deformBottom) {
            std::vector<float> oldBed(size_t(nx)*ny);
            for (int j=0;j<ny;++j) for (int i=0;i<nx;++i)
                oldBed[size_t(j)*nx+i] = g_bottom[size_t(j+2)*(nx+4)+i+2].BA;
            ApplyTerrainDeformation(delta);
            for (int j=0;j<ny;++j) for (int i=0;i<nx;++i) {
                const size_t cell = size_t(j+2)*(nx+4)+i+2;
                const float before = oldBed[size_t(j)*nx+i], after = g_bottom[cell].BA;
                float& w = ic[4*cell];
                const float moved = w + (after-before);
                w = w > before ? std::max(after,moved) :
                    w < before ? std::min(after,moved) : after;
            }
            context->ClearState();
            uploadRuptureTerrain();
        } else {
            for (int j=0; j<ny; ++j) for (int i=0; i<nx; ++i) {
                const size_t cell = size_t(j+2)*(nx+4)+i+2;
                if (initSetting.stillWaterElevation > g_bottom[cell].BA)
                    ic[4*cell] += delta[size_t(j)*nx+i];
            }
        }
    }
    progress.next("Filling initial ghost cells (CPU)...");
    // Extend the finished physical state, including hot starts, to the two outer layers.
    for (int j = 0; j < ny+4; ++j) {
        for (int i = 0; i < nx+4; ++i) {
            if (i >= 2 && i <= nx+1 && j >= 2 && j <= ny+1) continue;
            const int x = std::max(2,std::min(nx+1,i)), y = std::max(2,std::min(ny+1,j));
            std::copy_n(&ic[4*(y*(nx+4)+x)],4,&ic[4*(j*(nx+4)+i)]);
        }
    }
	fileIn.close();

    // State alpha uses the same depth/front definition as the GPU shader.
    // Compute it only after all t=0 sources and ghost cells are in place.
    progress.next("Initializing State wet-dry mask (CPU)...");
    const auto depthAt = [&](int i, int j) {
        const size_t cell = size_t(j)*(nx+4)+i;
        return ic[4*cell] - g_bottom[cell].BA;
    };
    for (int j=0; j<ny+4; ++j) for (int i=0; i<nx+4; ++i) {
        const size_t cell = size_t(j)*(nx+4)+i;
        const float h = depthAt(i,j);
        WetDryMask mask = WetDryMask::Dry;
        if (h > 0.0f) {
            const bool allWet =
                depthAt(std::max(0,i-1),j) > 0.0f &&
                depthAt(std::min(nx+3,i+1),j) > 0.0f &&
                depthAt(i,std::max(0,j-1)) > 0.0f &&
                depthAt(i,std::min(ny+3,j+1)) > 0.0f;
            mask = allWet ? WetDryMask::Wet : WetDryMask::Front;
        }
        ic[4*cell+3] = static_cast<float>(mask);
    }

    // Only eta_init writes the initial full-domain state. Regional outputs
    // retain their independent t=0 snapshot directly from the CPU state.
    if (initSetting.tomlCase && initSetting.countOfRanges>0) {
        progress.next("Writing initial range binary grids (CPU)...");
        const OutputGridView grid{&ic[0],size_t(nx+4)*4*sizeof(float)};
        for (int r=0; r<initSetting.countOfRanges; ++r)
            writeRangeBin(initSetting.logRange[r],r,0,0,0,grid,nx,ny);
    }

    // Record the actual initial state before any solver step modifies it.
    if (initSetting.saveInitialEta) {
        progress.next("Writing initial eta output...");
        dumpInitialEtaToFile(&ic[0], nx, ny);
    }

    progress.next("Allocating and uploading simulation GPU textures...");
    D3D11_SUBRESOURCE_DATA sd;
    memset(&sd, 0, sizeof(sd));
    sd.pSysMem = &ic[0];
    sd.SysMemPitch = (nx+4) * 4 * sizeof(float);

    const bool useCorrector = CorrectorEnabled();
    for (int i = 0; i < NUM_OF_TEXTURES; ++i) {
        const bool fgStarSlot = i >= TEX_FG_OLD && i <= TEX_FG_PREDICTED;
        const bool correctorSlot = i == TEX_CURRENT_STATE ||
                                   i == TEX_GRAD_PREDICTED ||
                                   i == TEX_FG_PREDICTED;
        if (i == TEX_RESERVED || (fgStarSlot && !initSetting.isBoussinesq) ||
            (correctorSlot && !useCorrector)) {
            // Keep slot indices stable and release stale optional resources on remesh.
            m_psSimRenderTargetView[i].reset(nullptr);
            m_psSimTextureView[i].reset(nullptr);
            m_psSimTexture[i].reset(nullptr);
            continue;
        }
        const DXGI_FORMAT format =
            (i == TEX_PEAK_A || i == TEX_PEAK_B || i == TEX_EFFECTIVE_DEPTH)
            ? DXGI_FORMAT_R32G32_FLOAT : DXGI_FORMAT_R32G32B32A32_FLOAT;
        CreateTexture(device,
                      nx + 4,
                      ny + 4,
                      (i == TEX_STATE_A || i == TEX_STATE_B) ? &sd : 0,
                      format,
                      false,
                      m_psSimTexture[i],
                      &m_psSimTextureView[i],
                      &m_psSimRenderTargetView[i]);
        if (fgStarSlot) {
            // F/G history (including its time channel) is read during bootstrap.
            const float clearFG[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            context->ClearRenderTargetView(m_psSimRenderTargetView[i].get(), clearFG);
        }
    }

    // The first two textures already contain the actual initial state.
    // Seed the active RG32F peak from t=0 (including signed lows). State
    // textures are already uploaded, so compact the CPU buffer in place:
    // the forward loop writes only to the current or an earlier state cell.
    // Every peak update overwrites the entire scratch texture.
    progress.next("Initializing peak tracking...");
    peak_index = TEX_PEAK_A;
    peak_scratch_index = TEX_PEAK_B;
    for (int j=0;j<ny+4;++j) for (int i=0;i<nx+4;++i) {
        const size_t cell=size_t(j)*(nx+4)+i;
        const float w=ic[4*cell], bed=g_bottom[cell].BA;
        const float h=std::max(0.0f,w-bed);
        ic[2*cell]=outputEta(w,bed);
        ic[2*cell+1]=h;
    }
    const UINT peakRowPitch=(nx+4)*2*sizeof(float);
    context->UpdateSubresource(m_psSimTexture[peak_index].get(),0,nullptr,
                               &ic[0],peakRowPitch,0);
    maxWaveDirty=initSetting.saveMaxWave;

	if (initSetting.isBoussinesq) { // jewon removeing SRV RTV for boussinesq shaders
        progress.next("Creating Boussinesq solver matrices...");
//// Initializing right hand side (RHS)
	boost::scoped_array<float> tempRHS;
	tempRHS.reset(new float[(nx_plus_4) * (ny_plus_4) * 4]);

	int counter=0;
	for (int j = 0; j < ny_plus_4; ++j) {
		for (int i = 0; i < nx_plus_4; ++i) {
			tempRHS[counter]=0; // .r=h
			counter++;
			tempRHS[counter]=0; // .g=D1x to find hu
			counter++;
			tempRHS[counter]=0; // .b=D1y to find hv
			counter++;
			tempRHS[counter]=0; // .a=not used
			counter++;
		}
	}

	sd.pSysMem = &tempRHS[0];
    sd.SysMemPitch = (nx_plus_4) * 4 * sizeof(float);
	CreateTexture(device,    //The main Coeff matrix
				  nx_plus_4,
				  ny_plus_4,
				  &sd,
				  DXGI_FORMAT_R32G32B32A32_FLOAT,
				  false,
				  st_psRHSTexture,
				  &st_psRHSTextureView,
				  &st_psRHSRenderTargetView);

	createTridiagonalCoefTextures();

	} else { // jewon removeing SRV RTV for boussinesq shaders
		st_psRHSTexture.reset(nullptr); // jewon
		st_psRHSTextureView.reset(nullptr); // jewon
		st_psRHSRenderTargetView.reset(nullptr); // jewon
	}

	const int countOfMatricesXdirection = st_getCountOfMatrices(nx);
	int arrayLength=nx;

	if (initSetting.isBoussinesq) { // jewon removeing SRV RTV for boussinesq shaders
	// Making D1x matrices.
	boost::scoped_array<float> D1x[ST_MAX_CR_MATRIX_NUM_X];

	arrayLength=nx;
	for (int i=0; i<ST_MAX_CR_MATRIX_NUM_X;++i){  //ST_:This can be done till countOfMatricesXdirection, to be on the safe side, I intilize all the ST_MAX_CR_MATRIX_NUM_X scoped arrays.
		D1x[i].reset(new float[(arrayLength+4) * (ny_plus_4)*4]); //ST_: ny can be used instead of ny_plus_4
		arrayLength/=2;
	}
	arrayLength=nx;
	for (int k=0; k<countOfMatricesXdirection;++k){
		float counter=0;
		for (int i = 0; i < ny_plus_4; ++i) {

			for (int j = 0; j <=1; ++j) {
				D1x[k][counter]=0; // .r=D1x
				counter++;
				D1x[k][counter]=0; // .r=not used
				counter++;
				D1x[k][counter]=0; // .r=not used
				counter++;
				D1x[k][counter]=0; // .r=not used
				counter++;

			}

			for (int j = 2; j <=arrayLength+4-2-1; ++j) {
				D1x[k][counter]=0;//(j-1)/2.0; // .r=D1x
				counter++;
				D1x[k][counter]=0; // .r=not used
				counter++;
				D1x[k][counter]=0; // .r=not used
				counter++;
				D1x[k][counter]=0; // .r=not used
				counter++;
			}

			for (int j = 0; j <=1; ++j) {
				D1x[k][counter]=0; // .r=D1x
				counter++;
				D1x[k][counter]=0; // .r=not used
				counter++;
				D1x[k][counter]=0; // .r=not used
				counter++;
				D1x[k][counter]=0; // .r=not used
				counter++;
			}
		}
		arrayLength/=2;
	}

	D3D11_SUBRESOURCE_DATA matCoeffSubData;
    memset(&matCoeffSubData, 0, sizeof(matCoeffSubData));
	arrayLength=nx;
	for (int k=0; k<countOfMatricesXdirection;++k){

		matCoeffSubData.pSysMem = &D1x[k][0];
		matCoeffSubData.SysMemPitch = (arrayLength+4) * 4 * sizeof(float);
		CreateTexture(device,    //The D1x matrix, //Initialization to zero!
				  arrayLength+4,
				  ny_plus_4,
				  &matCoeffSubData,
				  DXGI_FORMAT_R32G32B32A32_FLOAT,
				  false,
				  st_psTriDigTexture_D1x[k],
				  &st_psTriDigTextureView_D1x[k],
				  &st_psTriDigRenderTargetView_D1x[k]);

		CreateTexture(device,    //The D1x matrix copy, used to get the unkown values in Ax=D.
					  arrayLength+4,
					  ny_plus_4,
					  &matCoeffSubData,
					  DXGI_FORMAT_R32G32B32A32_FLOAT,
					  false,
					  st_psTriDigTexture_D1xCopy[k],
					  &st_psTriDigTextureView_D1xCopy[k],
					  &st_psTriDigRenderTargetView_D1xCopy[k]);

	    CreateTexture(device,
              arrayLength+4,
              ny + 4,
              0,
              DXGI_FORMAT_R32G32B32A32_FLOAT,
              true,
              st_psStagingTextureX[k],
              0,
              0);

		arrayLength/=2;
	}

	// Making D1y matrices.
	const int countOfMatricesYdirection = st_getCountOfMatrices(ny);
	boost::scoped_array<float> D1y[ST_MAX_CR_MATRIX_NUM_Y];

	arrayLength=ny;
	for (int i=0; i<ST_MAX_CR_MATRIX_NUM_Y;++i){
		D1y[i].reset(new float[(arrayLength+4) * (nx_plus_4)*4]); //ST_: ny could be used instead of ny_plus_4
		arrayLength/=2;
	}
	arrayLength=ny;
	for (int k=0; k<countOfMatricesYdirection;++k){
		float counter=0;
		for (int i = 0; i < arrayLength+4; ++i) {
			for (int j = 0; j <nx_plus_4; ++j) {
				if ((i==0 || i==1) || (i==arrayLength+4-2 || i==arrayLength+4-1) ){
					D1y[k][counter]=0; // .r=not used
					counter++;
					D1y[k][counter]=0; // .g=not used
					counter++;
					D1y[k][counter]=0; // .b=D1y
					counter++;
					D1y[k][counter]=0; // .a=not used
					counter++;

				}
				else{
					D1y[k][counter]=0; // .r=not used
					counter++;
					D1y[k][counter]=0; // .g=not used
					counter++;
					D1y[k][counter]=0;//(i-1)/2.0f; // .b=D1y
					counter++;
					D1y[k][counter]=0; // .a=not used
					counter++;
				}
			}
		}
		arrayLength/=2;
	}

    memset(&matCoeffSubData, 0, sizeof(matCoeffSubData));
	arrayLength=ny;
	for (int k=0; k<countOfMatricesYdirection;++k){

		matCoeffSubData.pSysMem = &D1y[k][0];
		matCoeffSubData.SysMemPitch = (nx+4) * 4 * sizeof(float);
		CreateTexture(device,    //The D1y matrix, //Initialization to zero!
				  nx_plus_4,
				  arrayLength+4,
				  &matCoeffSubData,
				  DXGI_FORMAT_R32G32B32A32_FLOAT,
				  false,
				  st_psTriDigTexture_D1y[k],
				  &st_psTriDigTextureView_D1y[k],
				  &st_psTriDigRenderTargetView_D1y[k]);

		CreateTexture(device,    //The D1y matrix copy, used to get the unkown values in Ax=D.
					  nx_plus_4,
					  arrayLength+4,
					  &matCoeffSubData,
					  DXGI_FORMAT_R32G32B32A32_FLOAT,
					  false,
					  st_psTriDigTexture_D1yCopy[k],
					  &st_psTriDigTextureView_D1yCopy[k],
					  &st_psTriDigRenderTargetView_D1yCopy[k]);

	    CreateTexture(device,
              nx + 4,
			  arrayLength+4,
              0,
              DXGI_FORMAT_R32G32B32A32_FLOAT,
              true,
              st_psStagingTextureY[k],
              0,
              0);

		arrayLength/=2;
	}

	} else { // jewon removeing SRV RTV for boussinesq shaders
		for (int k = 0; k < ST_MAX_CR_MATRIX_NUM_X; ++k) {
			st_psTriDigTexture_ABCx[k].reset(nullptr);
			st_psTriDigTextureView_ABCx[k].reset(nullptr);
			st_psTriDigRenderTargetView_ABCx[k].reset(nullptr);

			st_psTriDigTexture_D1x[k].reset(nullptr); // jewon
			st_psTriDigTextureView_D1x[k].reset(nullptr); // jewon
			st_psTriDigRenderTargetView_D1x[k].reset(nullptr); // jewon

			st_psTriDigTexture_D1xCopy[k].reset(nullptr); // jewon
			st_psTriDigTextureView_D1xCopy[k].reset(nullptr); // jewon
			st_psTriDigRenderTargetView_D1xCopy[k].reset(nullptr); // jewon

			st_psStagingTextureX[k].reset(nullptr); // jewon
		}
		for (int k = 0; k < ST_MAX_CR_MATRIX_NUM_Y; ++k) {
			    st_psTriDigTexture_ABCy[k].reset(nullptr);
				st_psTriDigTextureView_ABCy[k].reset(nullptr);
				st_psTriDigRenderTargetView_ABCy[k].reset(nullptr);

			st_psTriDigTexture_D1y[k].reset(nullptr); // jewon
			st_psTriDigTextureView_D1y[k].reset(nullptr); // jewon
			st_psTriDigRenderTargetView_D1y[k].reset(nullptr); // jewon

			st_psTriDigTexture_D1yCopy[k].reset(nullptr); // jewon
			st_psTriDigTextureView_D1yCopy[k].reset(nullptr); // jewon
			st_psTriDigRenderTargetView_D1yCopy[k].reset(nullptr); // jewon

			st_psStagingTextureY[k].reset(nullptr); // jewon
		}
	}

	// TODO: This has no need to be (nx+4) by (ny+4),
    // we only ever use the top left quarter of it ((nx/4) by (ny/4))...
    // (Perhaps could do two or three separate drawcalls in GetStats pass instead of one multiple-output drawcall.)
    CreateTexture(device,
                  nx + 4,
                  ny + 4,
                  0,
                  DXGI_FORMAT_R32_FLOAT,
                  false,
                  m_psGetStatsTexture,
                  0,
                  &m_psGetStatsRenderTargetView);

    sim_idx = TEX_STATE_A;
	myDelay = 0;
	old_index = TEX_GRAD_OLD;
	old_old_index = TEX_GRAD_OLD_OLD;
	scratch_index = TEX_GRAD_SCRATCH;
	predicted_index = TEX_GRAD_PREDICTED;
	F_G_star_old_index = TEX_FG_OLD;
	F_G_star_old_old_index = TEX_FG_OLD_OLD;
	F_G_star_scratch_index = TEX_FG_SCRATCH;
	F_G_star_predicted_index = TEX_FG_PREDICTED;
    bootstrap_needed = true;
	firstTimeStep = true;
	secondTimeStep = false;
	timeScheme = euler; //initialization
	timestep_count = 1;
	correction_steps_count = initSetting.correctionStepsNum;


    progress.next("Allocating GPU readback and gauge staging buffers...");
    // Create a staging texture so we can read the data back again when required
    // (e.g. for debugging, or when changing terrain level)
    // TODO: we should be able to get away without using this staging texture; that would save a bit of memory
    CreateTexture(device,
                  nx + 4,
                  ny + 4,
                  0,
                  DXGI_FORMAT_R32G32B32A32_FLOAT,
                  true,
                  m_psFullSizeStagingTexture,
                  0,
                  0);

    // Enough staging space for stations added during the run.
    CreateTexture(device, InitSetting::MAX_NUM_GAUGE, 1, 0, DXGI_FORMAT_R32G32B32A32_FLOAT,
                  true, m_gaugeStaging, 0, 0);
    CreateTexture(device, 1, 1, 0, DXGI_FORMAT_R32G32B32A32_FLOAT, true, m_cursorStaging, 0, 0);

    // Create another staging texture of size (NX/2) * (NY/4) for GetStats
    CreateTexture(device,
                  nx/2,
                  ny/4,
                  0,
                  DXGI_FORMAT_R32G32B32A32_FLOAT,
                  true,
                  m_psGetStatsStagingTexture4,
                  0,
                  0);

    // and another of size (NX/4) * (NY/4) with only one channel
    CreateTexture(device,
                  nx/4,
                  ny/4,
                  0,
                  DXGI_FORMAT_R32_FLOAT,
                  true,
                  m_psGetStatsStagingTexture1,
                  0,
                  0);
}



// Updates the terrain texture given current settings.
// Also updates the water state texture such that the water depth remains unchanged.
// NOTE: If size has changed then call createTerrainTexture first.
void ShallowWaterEngine::fillTerrainTexture()
{
    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");

    // Get the existing water state onto the CPU
    context->CopyResource(m_psFullSizeStagingTexture.get(), m_psSimTexture[sim_idx].get());

    // Now loop through and change w values into h values
    // TODO: it would probably be better to do this on the GPU (would avoid a copy / copy back; and could
    // save memory for the staging texture as well).
    {
        MapTexture m(*context, *m_psFullSizeStagingTexture);
        for (int j = 0; j < ny+4; ++j) {
            char * row_ptr = reinterpret_cast<char*>(m.msr.pData) + j * m.msr.RowPitch;
            const BottomEntry *B_row_ptr = &g_bottom[j * (nx+4)];

            for (int i = 0; i < nx+4; ++i) {
                float *col_ptr = reinterpret_cast<float*>(row_ptr) + i * 4;
                const BottomEntry *B_col_ptr = B_row_ptr + i;

                (*col_ptr) -= (B_col_ptr->BA);
            }
        }

        // Compute the new terrain heightfield
        UpdateTerrainHeightfield();
		setMinMaxSetting();

        // Write the new terrain textures
        context->UpdateSubresource(m_psTerrainTexture.get(),
                                   0,   // subresource
                                   0,   // overwrite whole resource
                                   &g_terrain_heightfield[0],
                                   (nx+4) * 12,
                                   0);  // slab pitch
        context->UpdateSubresource(m_psBottomTexture.get(),
                                   0,  // subresource
                                   0,  // overwrite whole resource
                                   &g_bottom[0],
                                   (nx+4) * 12,
                                   0); // slab pitch
        if (!initSetting.isCartesianGrid) {
            context->UpdateSubresource(m_psMetricTexture.get(),
                                       0,
                                       0,
                                       &g_metric[0],
                                       static_cast<UINT>((ny + 4) * sizeof(MetricEntry)),
                                       0);
        }

        // Loop through and change h values back into w values
        for (int j = 0; j < ny+4; ++j) {
            char * row_ptr = reinterpret_cast<char*>(m.msr.pData) + j * m.msr.RowPitch;
            const BottomEntry *B_row_ptr = &g_bottom[j * (nx+4)];

            for (int i = 0; i < nx+4; ++i) {
                float *col_ptr = reinterpret_cast<float*>(row_ptr) + i * 4;
                const BottomEntry *B_col_ptr = B_row_ptr + i;

                (*col_ptr) += (B_col_ptr->BA);
            }
        }
    }

    // Copy water texture back to the GPU
    context->CopyResource(m_psSimTexture[sim_idx].get(), m_psFullSizeStagingTexture.get());
    updatePeak(sim_idx, true);

    // need to re-bootstrap
    bootstrap_needed = true;
}

// Updates the terrain texture, but does not touch the water texture
void ShallowWaterEngine::fillTerrainTextureLite()
{
    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");

    // Reset/remesh starts from the original bathymetry, not the previous
    // run's accumulated rupture displacement.
    if (initSetting.okada_enabled && initSetting.okadaBottomDeform)
        initSetting.rereadBathy = true;
    StartupProgress::Stage progress("Reading Bathymetry...");
    ReadTerrainSource();
    progress.finish();
    ruptureMaps.clear();
    nextRupture = 0;
    ruptureEulerSteps = 0;
    if (initSetting.okada_enabled && !std::ifstream(initSetting.initWFileName) &&
        (initSetting.okadaGpu || initSetting.okadaBottomDeform || std::any_of(initSetting.okada_faults.begin(), initSetting.okada_faults.end(),
            [](const OkadaSetting& fault){ return fault.rupture_time_s > 0; }))) {
        // Only this thread touches the single-threaded D3D device/context.
        auto terrain = std::async(std::launch::async, []{ UpdateTerrainHeightfield(true); });
        prepareFaultMaps();
        terrain.get();
    } else {
        UpdateTerrainHeightfield(true);
    }

    progress.next(initSetting.isCartesianGrid ?
        "Uploading terrain to GPU..." : "Uploading terrain and spherical metrics to GPU...");
    // Write the new terrain textures
    context->UpdateSubresource(m_psTerrainTexture.get(),
                               0,   // subresource
                               0,   // overwrite whole resource
                               &g_terrain_heightfield[0],
                               (nx+4) * 12,
                               0);  // slab pitch
    context->UpdateSubresource(m_psBottomTexture.get(),
                               0,  // subresource
                               0,  // overwrite whole resource
                               &g_bottom[0],
                               (nx+4) * 12,
                               0); // slab pitch
    if (!initSetting.isCartesianGrid) {
        context->UpdateSubresource(m_psMetricTexture.get(),
                                   0,
                                   0,
                                   &g_metric[0],
                                   static_cast<UINT>((ny + 4) * sizeof(MetricEntry)),
                                   0);
    }

    // need to re-bootstrap
    bootstrap_needed = true;
}



// create the constant buffers, leaving them uninitialized
void ShallowWaterEngine::createConstantBuffers()
{
    D3D11_BUFFER_DESC bd;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = RoundUpTo16(sizeof(MyConstBuffer));
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;

    ID3D11Buffer *pBuffer;
    HRESULT hr = device->CreateBuffer(&bd, 0, &pBuffer);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create constant buffer", hr);
    }
    m_psConstantBuffer.reset(pBuffer);

    bd.ByteWidth = RoundUpTo16(sizeof(SimConstBuffer));
    hr = device->CreateBuffer(&bd, 0, &pBuffer);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create constant buffer", hr);
    }
    m_psSimConstantBuffer.reset(pBuffer);

    bd.ByteWidth = RoundUpTo16(sizeof(BoundaryConstBuffer));
    hr = device->CreateBuffer(&bd, 0, &pBuffer);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create constant buffer", hr);
    }
    m_psBoundaryConstantBuffer.reset(pBuffer);


	bd.ByteWidth = RoundUpTo16(sizeof(TimeIntegrationConstBuffer));
    hr = device->CreateBuffer(&bd, 0, &pBuffer);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create constant buffer", hr);
    }
    m_psTimeIntegrationConstantBuffer.reset(pBuffer);


	bd.ByteWidth = RoundUpTo16(sizeof(IrregularWavesDataConstBuffer));
    hr = device->CreateBuffer(&bd, 0, &pBuffer);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create constant buffer", hr);
    }
    m_psIrregularWavesDataConstantBuffer.reset(pBuffer);

	bd.ByteWidth = RoundUpTo16(sizeof(IrregularWavesColumnRowConstBuffer));
    hr = device->CreateBuffer(&bd, 0, &pBuffer);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create constant buffer", hr);
    }
    m_psIrregularWavesColumnRowConstBuffer.reset(pBuffer);

	bd.ByteWidth = RoundUpTo16(sizeof(SolitaryWaveConstBuffer));
    hr = device->CreateBuffer(&bd, 0, &pBuffer);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create constant buffer", hr);
    }
    m_psSolitaryWaveConstantBuffer.reset(pBuffer);

	fillIrregularWavesDataConstantBuffer ("ALL");
	fillUniformTimeSeriesMainMemoryBuffer ();
}


void decodeLine2 (std::string* tag, std::string* value, std::string line) {
    unsigned int i = 0;
    bool tagDone = false;
	while (i < line.length() && !tagDone)
    {
        if (line[i] == ' ' || line[i] == '\t' ){
            //go
            i++;
        }
        else if (line[i] == '['){
            while (i<line.length() && !tagDone){

				*tag += line[i];
                if (line[i] == ']') {
                    tagDone = true;
                    i++;
                    while (i<line.length() && line[i] == ' '){
                        //go
                        i++;
                    }
                    while (i<line.length()) {
                        *value += line[i];
                        i++;
                    }
                }
                i++;
            }
            break;
        }
        else {
            break;
        }
    }

    if (!tagDone) {
        tag[0] = "Invalid";
        value[0] = "Invalid";
    }
}

int getNumberOfWavesFromFileStream (std::ifstream &in){
	int result = -1;
	if (in){
		std::string line = "-";
		std::string tag = "";
		std::string value = "";
		while (std::getline(in,line))
		{
			if (line[0] == '=')
			{
				break;
			} else if (line != "" && line[0] != '#'){
				tag.clear();
				value.clear();
				decodeLine2(&tag, &value, line);

				if (tag != "Invalid" && value != "Invalid" && value != "") {
					if (tag == "[NumberOfWaves]") {
						result = std::min(MAX_NUM_OF_IRREGULAR_WAVES,atoi(value.c_str()));
					}
				}
			}
		}
	}
	return result;
}

void skipCommentsInFileStream (std::ifstream &in){
	if (in){
		std::string line = "-";
		while (std::getline(in,line))
		{
			if (line[0] == '=')
			{
				break;
			}
		}
	}
}


std::string ShallowWaterEngine::generateSpectrumWaves(IrregularWaveSpectrumSetting inSpectrum, std::string boundarySide)
{
	if(inSpectrum.depth_at_source == 0 || inSpectrum.peak_period == 0 || inSpectrum.significant_waveheight == 0){
		return "NA";
	}
	// function file to create random wave input files (directional, TMA) for COULWAVE
	// Hs_o=2.; %Hmo at source depth in m
	// Tp=12; % peak period in s
	// Thetap=0;  %mean wave direction, relative to source line
	float gamma_s = 3.3f;  // frequency spreading factor for TMA spectrum
	float spread_o = 50.0f;  // direction spreading factor
	//float h = 10.0f;  // depth at source region in m
	float del_f = 0.005f; // frequency increment, time series will repeat at 1/del_f seconds
	float del_t = 5;  // direction increment

	float f_peak = 1/inSpectrum.peak_period;
	float Hs = inSpectrum.significant_waveheight;
	float g = GetSetting("gravity");
	float h = inSpectrum.depth_at_source;
	Hs = std::min(Hs, h * 0.5f);  // limit wave height to 1/2 of water depth at generation
	float Hs_old = Hs;

   // Shalllow water TMA spectrum
    float beta = 0.0624f/(0.23f+0.033f * gamma_s - 0.185f / (1.9f + gamma_s));

    // Calculate Energy Spectrum to Very Large Limits
	float f_start = std::max(del_f, f_peak - 5 * del_f);
    float f_end = f_peak + 5 * del_f;

	std::vector<float> f_array;
	float current_value = f_start;
    while(current_value <= f_end) {
        f_array.push_back(current_value);
        current_value += del_f;
    }

	std::vector<float> E_array;
	std::vector<std::vector<float>> D_matrix;
	for (int i = 0; i < f_array.size(); ++i){

		float omega_h = 2.0f * 3.1415f * f_array[i] * sqrt(h / g);
		float phiK = 0;
		if (omega_h > 2.0f){
			phiK = 1.0f;
		} else if (omega_h < 1) {
			phiK = 0.5 * omega_h;
		} else {
			phiK = 1.0f - 0.5f * (2.0f - omega_h) * (2.0f - omega_h);
		}

		float sigma = 0;
		if (f_array[i] <= f_peak){
            sigma = 0.07f;
		} else {
            sigma = 0.09f;
		}

        float frat = f_array[i] / f_peak;
		E_array.push_back(beta * Hs * Hs / (f_array[i] * pow(frat, 4))
							* exp(-1.25f / pow(frat, 4))
							* pow(gamma_s, (exp(-(frat - 1.0f) * (frat - 1.0f) / (2.0f * sigma * sigma)))));  // energy density
	}

	// Directional Spectrum to Very Large Limits
	std::vector<float> theta_array;
	current_value = -20 + inSpectrum.mean_theta;
	while( current_value <= 20 + inSpectrum.mean_theta) {
        theta_array.push_back(current_value);
        current_value += del_t;
    }

	for (int i = 0; i < f_array.size(); ++i){
		float theta_peak = inSpectrum.mean_theta;  // (degrees) Input some function here to determine the mean wave direction as a function of frequency
		float f_rat = f_array[i] / f_peak;
		float spread = 0;

		if (f_rat < 1.0f){
			spread = spread_o * pow(f_rat, 5);
		} else {
			spread = spread_o * pow(f_rat, -2.5f);
		}



		float beta_s = pow(2, (2 * spread - 1)) / 3.1415f * exp(2*boost::math::lgamma<float>(spread+1) - boost::math::lgamma<float>(2*spread+1));
		std::vector<float> Temp_array;
		for (int j = 0; j < theta_array.size(); ++j){

			Temp_array.push_back(beta_s * pow(cos(0.5f * ( (theta_array[j] - theta_peak) * 3.1415f / 180.0f)), (2.0f * spread)));  // Directional function
		}
		D_matrix.push_back(Temp_array);
	}

	for (int i = 0; i < f_array.size(); ++i){
		float sum = 0;
		for (int j = 0; j < theta_array.size(); ++j){
			sum = sum + D_matrix[i][j];  // Directional Energy Density function
		}
		for (int j = 0; j < theta_array.size(); ++j){
			D_matrix[i][j] = D_matrix[i][j] / sum;
		}

	}

	std::vector<std::vector<float>> E_D_matrix;

	for (int i = 0; i < f_array.size(); ++i){
		std::vector<float> Temp_array;
		for (int j = 0; j < theta_array.size(); ++j){
			Temp_array.push_back(E_array[i] * D_matrix[i][j]);  // Directional Energy Density function
		}
		E_D_matrix.push_back(Temp_array);
	}

	float Hmo = 0;

	for (int i = 0; i < f_array.size(); ++i){
		for (int j = 0; j < theta_array.size(); ++j){
			if (i == 0) {
				del_f = (f_array[2] - f_array[1]);
			} else if (i == f_array.size() - 1){
				del_f = (f_array[f_array.size() - 1] - f_array[f_array.size() - 2]);
			} else {
				del_f = (f_array[i+1] - f_array[i]) / 2.0f + (f_array[i] - f_array[i-1]) / 2.0f;
			}
			Hmo = Hmo + E_D_matrix[i][j] * del_f;
		}
	}

	float Hmo_full_spectrum = sqrt(Hmo) * 4.004f;

	// Truncate ends of spectrum at values of 5% of the max
	float trunc = 0.05;
/*
	%DO NOT CHANGE ANYTHING BELOW THIS LINE
	%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
*/

	int j = floor(theta_array.size() / 2.0f + + 0.5f); // + 0.5 turns the floor function to round.
	std::vector<float> f_num;
	std::vector<std::vector<float>> E_D_num;
	int count = 0;

	if (Hmo == 0){
		f_num.push_back(f_peak);
		float E_num = 0;
		float amp_max = 0;
		count = 1;
	} else {
		float max_E = f_array.size() > 0 ? E_D_matrix[0][j] : 0;
		for (int i = 0; i < f_array.size(); ++i){
			max_E = std::max(max_E, E_D_matrix[i][j]);
		}
		float min_E = trunc * max_E;
		count = 0;
		for (int i = 0; i < f_array.size(); ++i){
			if (E_D_matrix[i][j] > min_E){
				count = count + 1;
				f_num.push_back(f_array[i]);
				E_D_num.push_back (E_D_matrix[i]);
			}
		}
	}



	/////////////

	time_t timer = time(0);
	struct tm * now = localtime(&timer);
	std::ostringstream s;
	s << now->tm_year + 1900 << "-" << now->tm_mon + 1 << "-" << now->tm_mday << " " << now->tm_hour << "-" << now->tm_min << "-" << now->tm_sec;


	std::string fileName = reserveGroup(resultDirectory() + "/" + s.str() + "-Irr" + boundarySide,{".txt"}) + ".txt";
	std::ofstream myfile;
	if (!myfile.is_open()){
		myfile.open (fileName.c_str(),std::ios::out | std::ios::app);
	}

	myfile << "[Hs] " << inSpectrum.significant_waveheight << "\n";
	myfile << "[Tp] " << inSpectrum.peak_period << "\n";
	myfile << "[Theta_p] " << inSpectrum.mean_theta << "\n";
	myfile << "[h_source] " << inSpectrum.depth_at_source << "\n";
	myfile << "\n" << "\n";
	myfile << "# This file contains the sinewaves generated for the spectrum given above." << "\n\n";
	myfile << "[NumberOfWaves] " << count*theta_array.size() << "\n";
	myfile << "\n" << "\n";
	myfile << "====================================" << "\n";

	srand (time(0));
	float Hmo_truncated_spectrum = 0;
	float cur_ind = 0;
	for (int i = 0; i < count; ++i){
		if (i == 0){
			del_f = (f_array[1] - f_array[0]);
		} else if (i == count - 1) {
			del_f = (f_array[count - 1] - f_array[count - 2]);
		} else {
			del_f = (f_array[i + 1] - f_array[i]) / 2.0f + (f_array[i] - f_array[i - 1]) / 2.0f;
		}

		for (int j = 0; j < theta_array.size(); ++j){
			float amp = sqrt(2 * E_D_num[i][j] * del_f);
			++cur_ind;

			float period = 1 / f_num[i];
			float theta = theta_array[j] * 3.1415 / 180.0f;

			float rand_between_0_and_1 = (rand()%10000) / 10000.0f;
			float phase = rand_between_0_and_1 * 2 * 3.1415;
			myfile << amp << "\t" << period << "\t" << theta << "\t" << phase << "\n";
		}
	}
	myfile.close();

	return fileName;
}
void ShallowWaterEngine::fillIrregularWavesDataConstantBuffer (std::string boundarySide)
{

	IrregularWavesDataConstBuffer irr_cBuffer;
	bool doThisSide = false; // This could be chosen from an enum.

	doThisSide = boundarySide == "ALL" || boundarySide == "WEST";
	if (doThisSide && initSetting.westBoundary.type == "IrregularWaves"){
		std::string irrFilePath = "";
		if(initSetting.westBoundary.IrrWaveSpectrumSetting.useSpectrum){
			irrFilePath = generateSpectrumWaves(initSetting.westBoundary.IrrWaveSpectrumSetting, "West");
		} else {
			irrFilePath = initSetting.westIrrWaveFileName;
		}

		std::ifstream in (irrFilePath.c_str());
		irr_cBuffer.numberOfWavesWest = getNumberOfWavesFromFileStream (in);
		int count = 0;
		while (in && count <= irr_cBuffer.numberOfWavesWest) {
			in >> irr_cBuffer.wavesWest[count].amplitude >> irr_cBuffer.wavesWest[count].period >> irr_cBuffer.wavesWest[count].theta >> irr_cBuffer.wavesWest[count].phase;
			++count;
		}
	}

	doThisSide = boundarySide == "ALL" || boundarySide == "EAST";
	if (doThisSide && initSetting.eastBoundary.type == "IrregularWaves"){
		std::string irrFilePath = "";
		if(initSetting.eastBoundary.IrrWaveSpectrumSetting.useSpectrum){
			irrFilePath = generateSpectrumWaves(initSetting.eastBoundary.IrrWaveSpectrumSetting, "East");
		} else {
			irrFilePath = initSetting.eastIrrWaveFileName;
		}

		std::ifstream in (irrFilePath.c_str());
		irr_cBuffer.numberOfWavesEast = getNumberOfWavesFromFileStream (in);
		int count = 0;
		while (in && count <= irr_cBuffer.numberOfWavesEast) {
			in >> irr_cBuffer.wavesEast[count].amplitude >> irr_cBuffer.wavesEast[count].period >> irr_cBuffer.wavesEast[count].theta >> irr_cBuffer.wavesEast[count].phase;
			++count;
		}
	}

	doThisSide = boundarySide == "ALL" || boundarySide == "SOUTH";
	if (doThisSide && initSetting.southBoundary.type == "IrregularWaves"){
		std::string irrFilePath = "";
		if(initSetting.southBoundary.IrrWaveSpectrumSetting.useSpectrum){
			irrFilePath = generateSpectrumWaves(initSetting.southBoundary.IrrWaveSpectrumSetting, "South");
		} else {
			irrFilePath = initSetting.southIrrWaveFileName;
		}

		std::ifstream in (irrFilePath.c_str());
		irr_cBuffer.numberOfWavesSouth = getNumberOfWavesFromFileStream (in);
		int count = 0;
		while (in && count <= irr_cBuffer.numberOfWavesSouth) {
			in >> irr_cBuffer.wavesSouth[count].amplitude >> irr_cBuffer.wavesSouth[count].period >> irr_cBuffer.wavesSouth[count].theta >> irr_cBuffer.wavesSouth[count].phase;
			++count;
		}
	}

	doThisSide = boundarySide == "ALL" || boundarySide == "NORTH";
	if (doThisSide && initSetting.northBoundary.type == "IrregularWaves"){
		std::string irrFilePath = "";
		if(initSetting.northBoundary.IrrWaveSpectrumSetting.useSpectrum){
			irrFilePath = generateSpectrumWaves(initSetting.northBoundary.IrrWaveSpectrumSetting, "North");
		} else {
			irrFilePath = initSetting.northIrrWaveFileName;
		}

		std::ifstream in (irrFilePath.c_str());
		irr_cBuffer.numberOfWavesNorth = getNumberOfWavesFromFileStream (in);
		int count = 0;
		while (in && count <= irr_cBuffer.numberOfWavesNorth) {
			in >> irr_cBuffer.wavesNorth[count].amplitude >> irr_cBuffer.wavesNorth[count].period >> irr_cBuffer.wavesNorth[count].theta >> irr_cBuffer.wavesNorth[count].phase;
			++count;
		}
	}

	context->UpdateSubresource(m_psIrregularWavesDataConstantBuffer.get(), 0, 0, &irr_cBuffer, 0, 0);
}

void ShallowWaterEngine::fillUniformTimeSeriesMainMemoryBuffer ()
{

	if (initSetting.westBoundary.type == "UniformTimeSeries"){
		std::ifstream in ((initSetting.westBoundary.uniformTimeSeries.fileName).c_str());
		skipCommentsInFileStream(in);
		float temp_time, temp_eta, temp_hu, temp_hv;
		while (in) {
			in >> temp_time >> temp_eta >> temp_hu >> temp_hv;
			std::vector<float> tempValues;
			tempValues.push_back(temp_time); tempValues.push_back(temp_eta); tempValues.push_back(temp_hu); tempValues.push_back(temp_hv);
			initSetting.westBoundary.uniformTimeSeries.data.push_back(tempValues);
		}
	}

	if (initSetting.eastBoundary.type == "UniformTimeSeries"){
		std::ifstream in ((initSetting.eastBoundary.uniformTimeSeries.fileName).c_str());
		skipCommentsInFileStream(in);
		float temp_time, temp_eta, temp_hu, temp_hv;
		while (in) {
			in >> temp_time >> temp_eta >> temp_hu >> temp_hv;
			std::vector<float> tempValues;
			tempValues.push_back(temp_time); tempValues.push_back(temp_eta); tempValues.push_back(temp_hu); tempValues.push_back(temp_hv);
			initSetting.eastBoundary.uniformTimeSeries.data.push_back(tempValues);
		}
	}


	if (initSetting.northBoundary.type == "UniformTimeSeries"){
		std::ifstream in ((initSetting.northBoundary.uniformTimeSeries.fileName).c_str());
		skipCommentsInFileStream(in);
		float temp_time, temp_eta, temp_hu, temp_hv;
		while (in) {
			in >> temp_time >> temp_eta >> temp_hu >> temp_hv;
			std::vector<float> tempValues;
			tempValues.push_back(temp_time); tempValues.push_back(temp_eta); tempValues.push_back(temp_hu); tempValues.push_back(temp_hv);
			initSetting.northBoundary.uniformTimeSeries.data.push_back(tempValues);
		}
	}

	if (initSetting.southBoundary.type == "UniformTimeSeries"){
		std::ifstream in ((initSetting.southBoundary.uniformTimeSeries.fileName).c_str());
		skipCommentsInFileStream(in);
		float temp_time, temp_eta, temp_hu, temp_hv;
		while (in) {
			in >> temp_time >> temp_eta >> temp_hu >> temp_hv;
			std::vector<float> tempValues;
			tempValues.push_back(temp_time); tempValues.push_back(temp_eta); tempValues.push_back(temp_hu); tempValues.push_back(temp_hv);
			initSetting.southBoundary.uniformTimeSeries.data.push_back(tempValues);
		}
	}
}

inline bool isTerraingTextureColormap(int t){
	return t == TERRAIN_BUKAVU || t == TERRAIN_OLERON || t == TERRAIN_TOPO;
}
// Build the graphics constants independently from the solver constants.
void ShallowWaterEngine::fillGraphicsConstantBuffer(ID3D11Buffer* buffer, bool domainCapture)
{
    const float W = GetSetting("valley_width");
    const float L = GetSetting("valley_length");

    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");

    MyConstBuffer cb;

    const float sun_alt = GetSetting("sun_alt") * PI / 180.0f;
    const float sun_az = GetSetting("sun_az") * PI / 180.0f;
    cb.light_dir = XMFLOAT3(cos(sun_alt)*sin(sun_az), cos(sun_alt)*cos(sun_az), sin(sun_alt));
    cb.ambient = GetSetting("ambient");

    cb.eye_mult = XMFLOAT3(-W/(nx-1), -L/(ny-1), -1.0f);
    cb.eye_trans = XMFLOAT3(W/2 + 2*W/(nx-1) + camera_x, 2*L/(ny-1) + camera_y, camera_z);

    cb.world_mult_x = W/(nx-1);
    cb.world_mult_y = L/(ny-1);
    cb.world_trans_x = -W/2 - 2*W/(nx-1);
    cb.world_trans_y = -2*L/(ny-1);

	const float mesh_size = GetSetting("Grid Scale") * 8.0f; // 8 is the number of cells in the gird texture in each directions
    const float terrain_tex_width = W/(nx-1) * mesh_size; // width of the entire BMP in metres
	const float terrain_tex_length = L/(ny-1) * mesh_size; // width of the entire BMP in metres

	cb.isGridOn  = GetIntSetting("Grid");

	cb.terrain_tex_scale = XMFLOAT2(W / (nx-1) / terrain_tex_width, L / (ny-1) / terrain_tex_length);
    cb.world_to_grass_tex_x = 1.0f / terrain_tex_width;
    cb.world_to_grass_tex_y = 1.0f / terrain_tex_length;
    cb.grass_tex_of_origin_x = W/2 / terrain_tex_width;
    cb.grass_tex_of_origin_y = 0;

/*
	cb.terrain_tex_scale = XMFLOAT2(1.0f / (nx-1), 1.0f / (ny-1));
    cb.world_to_grass_tex_x = 1.0f / W ;
    cb.world_to_grass_tex_y = 1.0f / L;
    cb.grass_tex_of_origin_x = 1.0f/2.0f;
    cb.grass_tex_of_origin_y = 0;
*/
	cb.water_colormap_min = GetSetting("Colormap Min");
	cb.water_colormap_max =  GetSetting("Colormap Max");

	cb.terrain_colormap_min = GetSetting("Colormap Min ");
	cb.terrain_colormap_max =  GetSetting("Colormap Max ");


    /*
    cb.fresnel_exponent = GetSetting("fresnel_exponent");
    cb.specular_intensity = GetSetting("specular_intensity");
    cb.specular_exponent = GetSetting("specular_exponent");
    */

    cb.refractive_index = GetSetting("refractive_index");

	// HARDCODED GRAPHICS VALUES
	const float FRESNEL_EXPONENT = 5.0f;
	const float SPECULAR_INTENSITY = 1.0f;
	const float SPECULAR_EXPONENT = 15.0f;

//	const float ATTENUATION_1 = 0.08f;
//	const float ATTENUATION_2 = 0.08f;
	const float DEEP_R = 0.05f;
	const float DEEP_G = 0.1f;
	const float DEEP_B = 0.2f;


	cb.fresnel_exponent = FRESNEL_EXPONENT;
    cb.specular_intensity = SPECULAR_INTENSITY;
    cb.specular_exponent = SPECULAR_EXPONENT;

	cb.attenuation_1 = GetSetting("attenuation_1");

    cb.attenuation_2 = GetSetting("attenuation_2");
	/*
    cb.deep_r = GetSetting("deep_r");
    cb.deep_g = GetSetting("deep_g");
    cb.deep_b = GetSetting("deep_b");


	cb.attenuation_1 = ATTENUATION_1;
    cb.attenuation_2 = ATTENUATION_2;
	*/
    cb.deep_r = DEEP_R;
    cb.deep_g = DEEP_G;
    cb.deep_b = DEEP_B;

    cb.nx_plus_1 = nx + 1;
    cb.ny_plus_1 = ny + 1;
	cb.sqrt_sqrt_epsilon = sqrt(sqrt(abs(initSetting.epsilon)));
	cb.drylandDepthOfInundation =  GetSetting("Inundated Area")? GetSetting("Inundation threshold") : 0;
    cb.graphics_pad = 0.0f;
/*
	cb.dx =  W / (nx - 1);
    cb.dy =  L / (ny - 1);
*/
	cb.zScale = GetSetting("Vertical Scale");
	cb.seaLevel = initSetting.stillWaterElevation;

	static bool firstCall = true;
	static int shading_status = GetIntSetting("Surface Shading");
	if (shading_status != GetIntSetting("Surface Shading") || firstCall)
	{
		shading_status = GetIntSetting("Surface Shading");
		if (shading_status == PHOTOREALISTIC){
			SetSettingD("fresnel_coeff",initSetting.graphics.fresnelCoef);
		} else {
				loadColormap(shading_status);
				SetSettingD("fresnel_coeff",0);
		}

	}

	static int terrain_texture = GetIntSetting("Terrain Texture");
	if (terrain_texture != GetIntSetting("Terrain Texture") || firstCall)
	{
		terrain_texture = GetIntSetting("Terrain Texture");
		loadTerrainShading(terrain_texture);
	}

	static int skybox_texture = GetIntSetting("Skybox");
	if (skybox_texture != GetIntSetting("Skybox") || firstCall)
	{
		skybox_texture = GetIntSetting("Skybox");
		loadSkybox(skybox_texture);
		firstCall = false;
	}

	cb.water_shading = GetIntSetting("Surface Shading") ? GetIntSetting("Shading Variable") + 1 : 0;
	cb.terrain_shading = isTerraingTextureColormap(terrain_texture);
	cb.fresnel_coeff = GetSetting("fresnel_coeff");

    // setup matrix transforming (tex_x, tex_y, world_z, 1) into normalized device coordinates.

    const XMMATRIX tex_to_world( W / (nx - 1), 0,             0,  -W/2 - 2*W/(nx-1),
                                 0,            L / (ny - 1),  0,       - 2*L/(ny-1),
                                 0,            0,             1,  0,
                                 0,            0,             0,  1  );

    const XMMATRIX translate_camera_pos( 1, 0, 0, -camera_x,
                                         0, 1, 0, -camera_y,
                                         0, 0, 1, -camera_z,
                                         0, 0, 0, 1 );

    const XMMATRIX rotate_around_z( cos(yaw), -sin(yaw), 0, 0,
                                    sin(yaw), cos(yaw),  0, 0,
                                    0,        0,         1, 0,
                                    0,        0,         0, 1 );

    const XMMATRIX rotate_around_x( 1, 0,           0,          0,
                                    0, cos(pitch),  sin(pitch), 0,
                                    0, -sin(pitch), cos(pitch), 0,
                                    0, 0,           0,          1 );

    const XMMATRIX swap_y_and_z( 1, 0, 0, 0,
                                 0, 0, 1, 0,
                                 0, 1, 0, 0,
                                 0, 0, 0, 1 );

    const float far = far_plane_dist;
    const float near = near_plane_dist;
    const XMMATRIX perspective( xpersp, 0,      0,                  0,
                                0,      ypersp, 0,                  0,
                                0,      0,      far / (far - near), -near * far / (far - near),
                                0,      0,      1,                  0  );

    cb.tex_to_clip = perspective * swap_y_and_z * rotate_around_x
        * rotate_around_z * translate_camera_pos * tex_to_world;

    cb.skybox_mtx = perspective * swap_y_and_z * rotate_around_x * rotate_around_z;

    if (domainCapture) {
        // Physical vertices are indexed 2..nx+1, 2..ny+1. Map those
        // endpoints to the exact orthographic rectangle (no ghost cells).
        // Larger elevations are closer to the camera in D3D's [0,1] depth.
        const float sx = 2.0f / std::max(1, nx-1);
        const float sy = 2.0f / std::max(1, ny-1);
        const float maxElevation = std::max(std::abs(initSetting.stillWaterElevation),
            std::max(std::abs(initSetting.min_negative_bathy), std::abs(initSetting.max_positive_bathy)));
        const float extent = std::max(100.0f, (maxElevation+1000.0f)*std::abs(cb.zScale));
        cb.tex_to_clip = XMMATRIX(sx, 0, 0, -1.0f-2.0f*sx,
                                  0, sy, 0, -1.0f-2.0f*sy,
                                  0, 0, -0.5f/extent, 0.5f,
                                  0, 0, 0, 1);
    }

    // Write only the requested graphics buffer.
    context->UpdateSubresource(buffer,
                               0,     // subresource
                               0,     // overwrite whole resource
                               &cb,
                               0,     // row pitch
                               0);    // slab pitch
}

void ShallowWaterEngine::fillConstantBuffers()
{
    fillGraphicsConstantBuffer(m_psConstantBuffer.get(), false);
    const float W = GetSetting("valley_width");
    const float L = GetSetting("valley_length");
    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");

    // Now do the sim parameters
    SimConstBuffer sb;

    const float theta = GetSetting("Theta");  // 1=most dissipative, 2=most oscillatory, 1.3 = good default.
    const float g = GetSetting("gravity");
    const float dt = current_timestep;


    const float dx = W / (nx-1);
    const float dy = L / (ny-1);


	sb.two_theta = 2 * theta;
    sb.two_over_nx_plus_four = 2.0f / (nx+4);
    sb.two_over_ny_plus_four = 2.0f / (ny+4);
    sb.g = g;
    sb.half_g = 0.5f * g;
	sb.Bcoef_g=(BCOEF)*g;
    sb.g_over_dx = g / dx;
    sb.g_over_dy = g / dy;
	sb.dx_global = dx; // SOON
	sb.dy_global = dy; // SOON
	sb.one_over_dx = 1.0f / dx;
    sb.one_over_dy = 1.0f / dy;
	sb.dt = dt;
	sb.dt_old = old_timestep;
	sb.dt_old_old = old_old_timestep;
    sb.epsilon = CalcEpsilon();
    sb.nx = nx;
    sb.ny = ny;
	sb.earth_radius = 6378137.0f; // jewon
	sb.friction = GetSetting("friction");
	sb.isManning= initSetting.isManning;
	sb.seaLevel= initSetting.stillWaterElevation;

	sb.alpha = -0.39; // SOON
	sb.alpha1 = -0.39 + 1.0f / 3; // SOON
	sb.XAXIS = initSetting.XAXIS; // SOON
	sb.YAXIS = initSetting.YAXIS; // SOON
	sb.NStart = initSetting.NStart; // SOON
	sb.NEnd = initSetting.NEnd; // SOON
	sb.delta_width = initSetting.delta_width; // SOON

	sb.isBoussinesq = initSetting.isBoussinesq ? 1 : 0; // jewon
	sb.pad_bouss0 = 0.0f; // jewon
	sb.pad_bouss1 = 0.0f; // jewon
	sb.pad_bouss2 = 0.0f; // jewon

	std::string WaveMakerFilePath = ""; // SOON
	WaveMakerFilePath = initSetting.WaveMakerFileName; // SOON

	std::ifstream in(WaveMakerFilePath.c_str()); // SOON
	sb.NumberOfMakingWaves = getNumberOfWavesFromFileStream(in); // SOON
	int count = 0; // SOON
	while (in && count <= sb.NumberOfMakingWaves) { // SOON
		in >> sb.wavesMaking[count].amplitude >> sb.wavesMaking[count].period >> sb.wavesMaking[count].theta >> sb.wavesMaking[count].phase; // SOON
		++count; // SOON

	}

    // Now write it to the constant buffer
    context->UpdateSubresource(m_psSimConstantBuffer.get(),
                               0,  // subresource
                               0,  // overwrite whole buffer
                               &sb,
                               0,  // row pitch
                               0); // slab pitch
}

void ShallowWaterEngine::createDepthStencil(int w, int h)
{
    D3D11_TEXTURE2D_DESC td;
    memset(&td, 0, sizeof(td));
    td.Width = w;
    td.Height = h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL;

    ID3D11Texture2D *pDepthStencil = 0;
    HRESULT hr = device->CreateTexture2D(&td, 0, &pDepthStencil);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create depth stencil texture", hr);
    }
    m_psDepthStencil.reset(pDepthStencil);

    D3D11_DEPTH_STENCIL_VIEW_DESC vd;
    memset(&vd, 0, sizeof(vd));
    vd.Format = td.Format;
    vd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;

    ID3D11DepthStencilView *pDepthStencilView = 0;
    hr = device->CreateDepthStencilView(pDepthStencil, &vd, &pDepthStencilView);
    if (FAILED(hr)) {
        throw Coercri::DXError("failed to create depth stencil view", hr);
    }
    m_psDepthStencilView.reset(pDepthStencilView);
}

void ShallowWaterEngine::loadGraphics()
{
    loadTerrainShading(NormalizeTerrainTexture(initSetting.graphics.terrainTexture.type));
	loadTerrainGrid(0); // 0 is default shading.
	D3D11_SAMPLER_DESC sd;
    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;

    ID3D11SamplerState * sampler = 0;
    HRESULT hr = device->CreateSamplerState(&sd, &sampler);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create sampler state", hr);
    }
    m_psLinearSamplerState.reset(sampler);


}

void ShallowWaterEngine::loadTerrainGrid(int shading)
{

	std::ifstream str((initSetting.exePath + "/graphics/textures/grid.bmp").c_str(), std::ios::binary);
    boost::shared_ptr<Coercri::PixelArray> parr = Coercri::LoadBMP(str);

    CreateTextureWithMips(device,
                          parr->getWidth(),
                          parr->getHeight(),
                          reinterpret_cast<unsigned char *>(&(*parr)(0,0)),
                          m_psGridTexture,
                          m_psGridTextureView);

}
void ShallowWaterEngine::loadTerrainShading(int shading)
{

	std::string shading_filename;
    switch (NormalizeTerrainTexture(shading)) {
    case TERRAIN_BUKAVU:
        shading_filename = "bukavu.bmp";
        break;
    case TERRAIN_OLERON:
        shading_filename = "oleron.bmp";
        break;
    case TERRAIN_CUSTOM:
        shading_filename = "Custom.bmp";
        break;
    case TERRAIN_TOPO:
    default:
        shading_filename = "topo.bmp";
        break;
    }

    std::ifstream str((initSetting.exePath + "/graphics/textures/" + shading_filename).c_str(), std::ios::binary);
    boost::shared_ptr<Coercri::PixelArray> parr = Coercri::LoadBMP(str);

    CreateTextureWithMips(device,
                          parr->getWidth(),
                          parr->getHeight(),
                          reinterpret_cast<unsigned char *>(&(*parr)(0,0)),
                          m_psGrassTexture,
                          m_psGrassTextureView);

}



void ShallowWaterEngine::loadColormap(int shading)
{
	std::string shading_filename = "";

	switch (shading) {
	case PARULA:
		shading_filename = "parula.bmp";
        break;
    case JET:
        shading_filename = "jet.bmp";
        break;
    case ROMA_R_COLORMAP:
		shading_filename = "roma_r.bmp";
        break;
	case CUSTOM:
		shading_filename = "custom.bmp";
        break;
    case BALANCE_COLORMAP:
        shading_filename = "balance.bmp";
        break;
    case VIK_COLORMAP:
        shading_filename = "vik.bmp";
        break;
    case RDBU_R_COLORMAP:
    default:
        shading_filename = "RdBu_r.bmp";
        break;
    }
    std::ifstream str((initSetting.exePath + "/graphics/colormaps/" + shading_filename).c_str(), std::ios::binary);
    boost::shared_ptr<Coercri::PixelArray> parr = Coercri::LoadBMP(str);

    CreateTextureWithMips(device,
                          parr->getWidth(),
                          parr->getHeight(),
                          reinterpret_cast<unsigned char *>(&(*parr)(0,0)),
                          m_psColormapTexture,
                          m_psColormapTextureView);
}

void ShallowWaterEngine::createWaterRenderStates()
{
    // Water alpha compositing is controlled by the GUI blend factor.
    // C_out = opacity * C_water + (1 - opacity) * C_background.
    D3D11_BLEND_DESC bd = {};
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_BLEND_FACTOR;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_BLEND_FACTOR;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

    ID3D11BlendState* blend_state = nullptr;
    HRESULT hr = device->CreateBlendState(&bd, &blend_state);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create water blend state", hr);
    }
    m_psWaterBlendState.reset(blend_state);

    // The skybox lies at the far plane (depth 1). A read-only LESS_EQUAL
    // test permits it on the cleared background but rejects covered pixels.
    D3D11_DEPTH_STENCIL_DESC dd = {};
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    dd.StencilEnable = FALSE;
    dd.StencilReadMask = D3D11_DEFAULT_STENCIL_READ_MASK;
    dd.StencilWriteMask = D3D11_DEFAULT_STENCIL_WRITE_MASK;
    dd.FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
    dd.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
    dd.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
    dd.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
    dd.BackFace = dd.FrontFace;

    ID3D11DepthStencilState* depth_state = nullptr;
    hr = device->CreateDepthStencilState(&dd, &depth_state);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create background depth state", hr);
    }
    m_psBackgroundDepthState.reset(depth_state);
}

void ShallowWaterEngine::loadSkybox(int skybox_type)
{

	//TODO: Make a for loop to load all bmp files in the skybox directory.
	std::string shading_filename = "";

	switch (skybox_type) {
	case 0:
		shading_filename = "thick_clouds.dds";
        break;
    case 1:
        shading_filename = "clouds.dds";
        break;
	case 2:
        shading_filename = "ocean.dds";
        break;
	case 3:
        shading_filename = "sunset.dds";
        break;
	case 4:
        shading_filename = "desert.dds";
        break;
	case 5:
        shading_filename = "dark.dds";
        break;
	case 6:
        shading_filename = "light.dds";
        break;
    default:
        shading_filename = "clear_sky.dds";
        break;
    }

    // load the cube texture
    ID3D11ShaderResourceView * srv;
    HRESULT hr = D3DX11CreateShaderResourceViewFromFile(device, (initSetting.exePath + "/graphics/skyboxes/" + shading_filename).c_str(), 0, 0, &srv, 0);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to load the skybox", hr);
    }
    m_psSkyboxView.reset(srv);

    // create shaders
    Coercri::ComPtrWrapper<ID3DBlob> bytecode;
	std::string shallow_water_fx = initSetting.exePath + "/shaders/graphics.fx";
    CreateVertexShader(device, shallow_water_fx.c_str(), "SkyboxVertexShader", bytecode, m_psSkyboxVertexShader);
    CreatePixelShader(device, shallow_water_fx.c_str(), "SkyboxPixelShader", m_psSkyboxPixelShader);

    D3D11_INPUT_ELEMENT_DESC layout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }
    };

    // create vertex buffer input layout
    ID3D11InputLayout *input_layout = 0;
    hr = device->CreateInputLayout(&layout[0],
                                   1,
                                   bytecode->GetBufferPointer(),
                                   bytecode->GetBufferSize(),
                                   &input_layout);
    if (FAILED(hr)) {
        throw Coercri::DXError("CreateInputLayout (skybox) failed", hr);
    }
    m_psSkyboxInputLayout.reset(input_layout);

    // create vertex buffer

    const float vertices[6*6*3] = {

        // north (+Y)
        -0.5f, 0.5f, 0.5f,
        0.5f,  0.5f, 0.5f,
        0.5f,  0.5f, -0.5f,
        0.5f,  0.5f, -0.5f,
        -0.5f, 0.5f, -0.5f,
        -0.5f, 0.5f, 0.5f,

        // west (-X)
        -0.5f, -0.5f, 0.5f,
        -0.5f, 0.5f,  0.5f,
        -0.5f, 0.5f,  -0.5f,
        -0.5f, 0.5f,  -0.5f,
        -0.5f, -0.5f, -0.5f,
        -0.5f, -0.5f, 0.5f,

        // south (-Y)
        0.5f, -0.5f, 0.5f,
        -0.5f, -0.5f, 0.5f,
        -0.5f, -0.5f, -0.5f,
        -0.5f, -0.5f, -0.5f,
        0.5f, -0.5f, -0.5f,
        0.5f, -0.5f, 0.5f,

        // east (+X)
        0.5f, 0.5f, 0.5f,
        0.5f, -0.5f, 0.5f,
        0.5f, -0.5f, -0.5f,
        0.5f, -0.5f, -0.5f,
        0.5f, 0.5f, -0.5f,
        0.5f, 0.5f, 0.5f,

        // up (+Z)
        -0.5f, -0.5f, 0.5f,
        0.5f, -0.5f, 0.5f,
        0.5f, 0.5f, 0.5f,
        0.5f, 0.5f, 0.5f,
        -0.5f, 0.5f, 0.5f,
        -0.5f, -0.5f, 0.5f,

		// down (-Z)
        -0.5f, 0.5f, -0.5f,
        0.5f, 0.5f, -0.5f,
        0.5f, -0.5f, -0.5f,
        0.5f, -0.5f, -0.5f,
        -0.5f, -0.5f, -0.5f,
        -0.5f, 0.5f, -0.5f,
    };

    D3D11_BUFFER_DESC bd;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(vertices);
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;

    D3D11_SUBRESOURCE_DATA sd;
    memset(&sd, 0, sizeof(sd));
    sd.pSysMem = &vertices[0];

    ID3D11Buffer *pBuffer;
    hr = device->CreateBuffer(&bd, &sd, &pBuffer);
    if (FAILED(hr)) {
        throw Coercri::DXError("Failed to create vertex buffer for skybox", hr);
    }
    m_psSkyboxVertexBuffer.reset(pBuffer);
}


// mouse picking

// converts pixel position into a world point on the water surface

// returns true if there was a hit; in this case world_xyz will contain the hit point.
// otherwise, returns false (and corrupts world_xyz).

bool ShallowWaterEngine::mousePick(int mouse_x, int mouse_y,
                                   float &world_x, float &world_y, float &world_z, float &depth, float &u, float &v, float &bed)
{
	const float W = GetSetting("valley_width");
	const float L = GetSetting("valley_length");
	const int nx = GetIntSetting("mesh_size_x");
	const int ny = GetIntSetting("mesh_size_y");

    if (vp_width <= 0 || vp_height <= 0 || W <= 0 || L <= 0 || nx < 2 || ny < 2)
        return false;

    // Invert the camera rotation on a direction vector (no translation).
    // The ray intersects the reference surface at world z = 0.
    const double eyeX = (2.0 * (mouse_x + 0.5) / vp_width - 1.0) / xpersp;
    const double eyeUp = (1.0 - 2.0 * (mouse_y + 0.5) / vp_height) / ypersp;
    const double forward = cos(pitch) - sin(pitch) * eyeUp;
    const double dz = sin(pitch) + cos(pitch) * eyeUp;
    if (std::abs(dz) < 1e-12) return false;
    const double distance = -camera_z / dz;
    if (distance < near_plane_dist || distance > far_plane_dist) return false;
    world_x = float(camera_x + distance * (cos(yaw) * eyeX + sin(yaw) * forward));
    world_y = float(camera_y + distance * (-sin(yaw) * eyeX + cos(yaw) * forward));
    if (!(world_x >= -W/2 && world_x <= W/2 && world_y >= 0 && world_y <= L))
        return false;

    // Two ghost cells precede the physical grid. Read eta and both momenta
    // from the same nearest solver cell as its cell-centered bed elevation.
    const UINT ix = 2 + UINT(std::lround((double(world_x) / W + 0.5) * (nx-1)));
    const UINT iy = 2 + UINT(std::lround(double(world_y) / L * (ny-1)));
    const D3D11_BOX cell = {ix, iy, 0, ix+1, iy+1, 1};
    context->CopySubresourceRegion(m_cursorStaging.get(), 0, 0, 0, 0,
                                   m_psSimTexture[sim_idx].get(), 0, &cell);
    MapTexture sample(*context, *m_cursorStaging);
    const float* state = static_cast<const float*>(sample.msr.pData);
    world_z = state[0];
    bed = g_bottom[iy * (nx + 4) + ix].BA;
    depth = std::max(0.0f, world_z - bed);
    u = CalcU(depth, state[1]);
    v = CalcU(depth, state[2]);
    return true;
}

void ShallowWaterEngine::recordGaugeSnapshot(ID3D11Texture2D* state, float time, int step)
{
    const bool toml = initSetting.tomlCase;
    const int first = toml ? 0 : initSetting.countOfGauges - initSetting.interactiveGaugeCount;
    const int count = initSetting.countOfGauges - first;
    if (count <= 0) return;
    const int nx = GetIntSetting("mesh_size_x"), ny = GetIntSetting("mesh_size_y");
    const std::string fileName = logOutput(toml ? "gauges" : "interactive_gauges",
        toml ? initSetting.gaugeOutput : initSetting.interactiveGaugeOutput, false);
    for (int k = 0; k < count; ++k) {
        const int g = first + k;
        const UINT i = UINT(initSetting.logGauges[g].y), j = UINT(initSetting.logGauges[g].x);
        if (i >= UINT(nx+4) || j >= UINT(ny+4))
            throw std::runtime_error("Gauge is outside the simulation texture");
        const D3D11_BOX cell = {i, j, 0, i+1, j+1, 1};
        context->CopySubresourceRegion(m_gaugeStaging.get(), 0, UINT(k), 0, 0, state, 0, &cell);
    }
    MapTexture map(*context, *m_gaugeStaging.get());
    writeGaugeCsv(fileName, first, count, time, step, map, true, nx);
}

bool ShallowWaterEngine::addGaugeAtPixel(int mouse_x, int mouse_y)
{
    if (mouse_x < 0 || mouse_y < 0 || mouse_x >= vp_width || mouse_y >= vp_height)
        return false;
    if (initSetting.countOfGauges >= InitSetting::MAX_NUM_GAUGE)
        throw std::runtime_error("Maximum number of gauges reached");

    float wx, wy, wz, h, u, v, bed;
    if (!mousePick(mouse_x, mouse_y, wx, wy, wz, h, u, v, bed))
        return false;
    const float W = GetSetting("valley_width"), L = GetSetting("valley_length");
    const int nx = GetIntSetting("mesh_size_x"), ny = GetIntSetting("mesh_size_y");
    const int i = 2 + int(std::lround((double(wx)/W + 0.5)*(nx-1)));
    const int j = 2 + int(std::lround(double(wy)/L*(ny-1)));
    if (i < 2 || i > nx+1 || j < 2 || j > ny+1) return false;
    double lon = 0.0, lat = 0.0;
    if (initSetting.gaugesAreGeo && !TerrainGetCellLonLat(i, j, lon, lat))
        return false;

    const int id = initSetting.countOfGauges;
    // Legacy CML stations had implicit names.
    while (int(initSetting.gaugeNames.size()) < id)
        initSetting.gaugeNames.push_back("G" + std::to_string(initSetting.gaugeNames.size()+1));
    int serial = initSetting.nextInteractiveGaugeId;
    std::string name;
    do {
        name = "Gauge_new_" + std::to_string(serial++);
    } while (std::find(initSetting.gaugeNames.begin(),initSetting.gaugeNames.end(),name) != initSetting.gaugeNames.end());

    if (!initSetting.tomlCase && initSetting.interactiveGaugeOutput.empty()) {
        initSetting.interactiveGaugeOutput = resultDirectory() + "/gauges_ts.csv";
    }
    initSetting.logGauges[id] = Point(j,i);
    if (initSetting.gaugesAreGeo) initSetting.logGaugeLonLat[id] = GeoPoint(lon,lat);
    initSetting.gaugeNames.push_back(name);
    ++initSetting.countOfGauges;
    ++initSetting.interactiveGaugeCount;
    const bool previousLogging = initSetting.doLog;
    const int previousLogStep = initSetting.logStep;
    if (initSetting.tomlCase) initSetting.doLog = true;
    if (initSetting.logStep <= 0) initSetting.logStep = 100;

    try {
        // Record the displayed state immediately, including during pause.
        recordGaugeSnapshot(m_psSimTexture[sim_idx].get(), total_time, std::max(0, timestep_count-1));
    } catch (...) {
        --initSetting.countOfGauges;
        --initSetting.interactiveGaugeCount;
        initSetting.gaugeNames.pop_back();
        initSetting.doLog = previousLogging;
        initSetting.logStep = previousLogStep;
        throw;
    }
    initSetting.nextInteractiveGaugeId = serial;
    return true;
}

void ShallowWaterEngine::shiftTerrainSlider(float shift_up)
{
    // Do this on CPU as it is the easiest way -- just want to get this code written
    // quickly, don't care about efficiency at this point :)
    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");

/////////////

    context->CopySubresourceRegion(m_psFullSizeStagingTexture.get(),
                                   0,  // subresource
                                   0,  // dest x
                                   0,  // dest y
                                   0,  // dest z
                                   m_psSimTexture[sim_idx].get(),  // src texture -- current state
                                   0,  // subresource
                                   0);
	{
	MapTexture m(*context, *m_psFullSizeStagingTexture);


    // We are going to update the in-memory copy of BottomTexture and
    // upload it to the GPU via UpdateSubresource.

    for (int iy = 0; iy < ny + 4; ++iy) {

        BottomEntry * row_ptr_b = &g_bottom[iy * (nx+4)];
        TerrainEntry * row_ptr_t = &g_terrain_heightfield[iy * (nx+4)];
		char * row_ptr_w = static_cast<char*>(m.msr.pData) + m.msr.RowPitch * iy;
        for (int ix = 0; ix < nx + 4; ++ix) {

			BottomEntry * ptr_b = row_ptr_b + ix;
			float * ptr_w = reinterpret_cast<float*>(row_ptr_w) + 4 * ix;
			TerrainEntry * ptr_t = row_ptr_t + ix;

			if ((*ptr_w) - ptr_b->BA < 0.01){
				if (ptr_b->BA < initSetting.stillWaterElevation){
					*ptr_w = initSetting.stillWaterElevation;
				} else{
					*ptr_w += shift_up;
				}
			}

			ptr_b->BX += shift_up;
			ptr_b->BY += shift_up;
			ptr_b->BA += shift_up;


			ptr_t->B += shift_up;


        }
    }

	} // Unmap the edited state before copying it back to the GPU.

    context->UpdateSubresource(m_psBottomTexture.get(),  // dest texture
                               0,  // subresource
                               0,  // dest box
                               &g_bottom[0],  // src data
                               (nx+4) * 3 * sizeof(float),   // row pitch
                               0);  // depth pitch (unused)

    context->UpdateSubresource(m_psTerrainTexture.get(),  // dest texture
                               0,  // subresource
                               0,  // dest box
                               &g_terrain_heightfield[0],  // src data
                               (nx+4) * 3 * sizeof(float),   // row pitch
                               0);  // depth pitch (unused)

    context->CopySubresourceRegion(m_psSimTexture[sim_idx].get(),  // dest texture
                               0,  // subresource
                               0,  // dest x
                               0,  // dest y
                               0,  // dest z
                               m_psFullSizeStagingTexture.get(),  // src texture
                               0,  // subresource
                               0);

	if (initSetting.isBoussinesq){ // jewon boussinesq
	createTridiagonalCoefTextures();
	}
}



float ShallowWaterEngine::getWaterHeight(float world_x, float world_y)
{
    const float W = GetSetting("valley_width");
    const float L = GetSetting("valley_length");
    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");
    MapTexture m(*context, *m_psGetStatsStagingTexture4);
    const float tex_x = (world_x + W/2) / W;
    const float tex_y = (world_y) / L;
    int ix = int(tex_x * (nx/4));
    int iy = int(tex_y * (ny/4));
    if (ix < 0) ix = 0;
    if (iy < 0) iy = 0;
    const char *row_ptr = reinterpret_cast<const char*>(m.msr.pData) + iy * m.msr.RowPitch;
    const float *col_ptr = reinterpret_cast<const float*>(row_ptr) + ix * 4;
    const float avg_h = (*col_ptr) / 16.0f;
    const float B = GetTerrainHeight(world_x, world_y);
    return B + avg_h;
}
