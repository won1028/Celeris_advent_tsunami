/*
 * FILE:
 *   gui_manager.cpp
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

#define NOMINMAX
#include "gui_manager.hpp"
#include "video_recorder.hpp"
#include "startup_progress.hpp"
#include "engine.hpp"
#include "settings.hpp"
#include <algorithm>
#include <vector>
#include <cstdio>
#include <ctime>
#include <limits>
#include "terrain_heightfield.hpp"
#include "imgui.h"
#include "backends/imgui_impl_win32.h"
#include "backends/imgui_impl_dx11.h"
#include <commctrl.h>
#include <cmath>
#include <cfloat>
#include <cstring>
#include <stdexcept>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
LRESULT CALLBACK GuiWindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data)
{
    if (data && msg == WM_CLOSE) {
        *reinterpret_cast<bool*>(data) = true;
        return 0;
    }
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
    return DefSubclassProc(hwnd, msg, wp, lp);
}
// The map legend has its own context only while the controls are detached.
LRESULT CALLBACK ColorbarWindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data)
{
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(reinterpret_cast<ImGuiContext*>(data));
    const LRESULT handled = ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp);
    ImGui::SetCurrentContext(previous);
    if (handled) return 1;
    return DefSubclassProc(hwnd, msg, wp, lp);
}
    void SetupFlatPlane()
    {

        SetSettingD("gravity", 9.81);
		SetSettingD("friction", initSetting.friction);
		SetSettingD("Theta", initSetting.theta);
		SetSettingD("target cfl", 0.2);
        SetSettingD("timesteps_per_frame", initSetting.timesteps_per_frame);
        //SetSettingD("time_acceleration", 1);

		SetSettingD("Surface Shading",  initSetting.graphics.surfaceShading.type);
        SetSettingD("Water Transparency", initSetting.graphics.surfaceShading.transparency);
		SetSettingD("Shading Variable", initSetting.graphics.surfaceShading.shadingVariable);

		SetSettingD("Terrain Texture", initSetting.graphics.terrainTexture.type);
		SetSettingD("Skybox", initSetting.graphics.skyboxType);

		SetSettingD("fov", initSetting.graphics.camera.fov);
		SetSettingD("sun_alt", initSetting.graphics.lighting.sun_altitude);
		SetSettingD("sun_az", initSetting.graphics.lighting.sun_azimuth);
		SetSettingD("ambient", initSetting.graphics.lighting.ambientLight); //Default was 0.75
		SetSettingD("Vertical Scale", initSetting.graphics.verticalScale);
		SetSettingD("fresnel_coeff", initSetting.graphics.fresnelCoef); // Default was 0.983
        //SetSettingD("fresnel_exponent", 5);
        //SetSettingD("specular_intensity", 1);
        //SetSettingD("specular_exponent", 15);
		SetSettingD("refractive_index", initSetting.graphics.refractive_index); // Default was 1.33
		SetSettingD("attenuation_1", initSetting.graphics.att_1); // Default was 0.08
		SetSettingD("attenuation_2", initSetting.graphics.att_2); // Default was 0.08
        SetSettingD("deep_r", 0.05);
        SetSettingD("deep_g", 0.1);
        SetSettingD("deep_b", 0.2);

		SetSettingD("mesh_size_x", initSetting.nx);
		SetSettingD("mesh_size_y", initSetting.ny);
		SetSettingD("valley_length", initSetting.length);
		SetSettingD("valley_width", initSetting.width);
        //SetSettingD("clip_camera", 0);
		//SetSettingD("sea_level", initSetting.stillWaterElevation);
		SetSettingD("Tide/Surge/SLR", initSetting.tideSurgeSLR.setValue);
		//SetSettingD("use_sea_level", 1);
		SetSettingD("Grid Scale", initSetting.graphics.gridScale);
		SetSettingD("Grid", initSetting.graphics.gridOn);
		SetSettingD("Inundated Area", initSetting.graphics.surfaceShading.showInundatedArea);
    }
}

GuiManager::GuiManager(IDXGISwapChain* chain, ID3D11Device* device, ID3D11DeviceContext* ctx, int panelWidth)
    : context(ctx), hwnd(nullptr), width(panelWidth), device(device), mainChain(chain)
{
    DXGI_SWAP_CHAIN_DESC desc = {};
    if (FAILED(chain->GetDesc(&desc))) throw std::runtime_error("Cannot access simulation window.");
    hwnd = desc.OutputWindow;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    // The built-in bitmap font lacks the Greek labels used by the solver UI.
    static const ImWchar glyphs[] = {0x20, 0xFF, 0x370, 0x3FF, 0};
    char windowsDir[MAX_PATH] = {};
    const UINT pathLength = GetWindowsDirectoryA(windowsDir, MAX_PATH);
    if (pathLength && pathLength < MAX_PATH) {
        const std::string font = std::string(windowsDir) + "/Fonts/segoeui.ttf";
        if (GetFileAttributesA(font.c_str()) != INVALID_FILE_ATTRIBUTES &&
            ImGui::GetIO().Fonts->AddFontFromFileTTF(font.c_str(), 20.0f, nullptr, glyphs))
            titleFont = ImGui::GetIO().Fonts->AddFontFromFileTTF(font.c_str(), 44.0f, nullptr, glyphs);
    }
    if (ImGui::GetIO().Fonts->Fonts.empty()) {
        ImFontConfig fallback;
        fallback.SizePixels = 20.0f;
        ImGui::GetIO().Fonts->AddFontDefault(&fallback);
    }
    if (!titleFont) {
        ImFontConfig fallback;
        fallback.SizePixels = 44.0f;
        titleFont = ImGui::GetIO().Fonts->AddFontDefault(&fallback);
    }
    ImGui::StyleColorsLight();
    ImGuiStyle& style = ImGui::GetStyle();
    style.FrameRounding = 4;
    style.WindowPadding = ImVec2(14, 12);
    style.Colors[ImGuiCol_WindowBg] = ImVec4(1, 1, 1, 1);
    style.Colors[ImGuiCol_Text] = ImVec4(0, 0, 0, 1);
    style.Colors[ImGuiCol_Button] = ImVec4(0.82f, 0.89f, 0.94f, 1);
    bool win32 = ImGui_ImplWin32_Init(hwnd);
    bool dx11 = win32 && ImGui_ImplDX11_Init(device, ctx);
    if (!dx11 || !SetWindowSubclass(hwnd, GuiWindowProc, 1, 0)) {
        if (dx11) ImGui_ImplDX11_Shutdown();
        if (win32) ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        throw std::runtime_error("Cannot initialize the tsunami simulation interface.");
    }
    SetupFlatPlane();
    g_reset_type = R_SQUARE;
}

GuiManager::~GuiManager()
{
    resetVideo();
    destroyColorbarContext();
    RemoveWindowSubclass(popup ? popup : hwnd, GuiWindowProc, 1);
    if (popup) DestroyWindow(popup);
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
}

void GuiManager::resetVideo()
{
    videoRecorder.reset(); // Drain the bounded queue and finalize the MP4.
    videoStatus.clear();
    videoInitFailed = false;
}

void GuiManager::prepareVideo()
{
    if (!initSetting.videoEnabled || videoRecorder || videoInitFailed) return;
    try {
        videoRecorder.reset(new ScreenVideoRecorder(ShallowWaterEngine::captureOutputDirectory(),unsigned(initSetting.videoFps),
            initSetting.videoBitrateBps,unsigned(initSetting.videoResolution),initSetting.videoSpeedup,
            initSetting.simulationTime,initSetting.videoLengthSeconds));
    } catch (const std::exception& e) {
        videoStatus = std::string("Video disabled: ") + e.what();
        videoInitFailed = true;
    } catch (...) {
        videoStatus = "Video disabled: cannot initialize recorder";
        videoInitFailed = true;
    }
}

bool GuiManager::videoCaptureDue(double modelTime)
{
    if (!initSetting.videoEnabled || !initSetting.videoSpeedup) return false;
    prepareVideo();
    return videoRecorder && videoRecorder->captureDue(modelTime);
}

void GuiManager::changePanelHost()
{
    switchHost = false;
    HWND next = hwnd;
    if (!popup) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.lpszClassName = L"CelerisControlPanel";
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            MessageBoxW(hwnd, L"Windows could not register the control window.", L"Celeris", MB_ICONERROR);
            return;
        }
        RECT bounds;
        GetWindowRect(hwnd, &bounds);
        next = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"Celeris controls",
            WS_OVERLAPPEDWINDOW, bounds.right - width, bounds.top, width,
            std::max(320L, bounds.bottom - bounds.top), hwnd, nullptr, wc.hInstance, nullptr);
        if (!next) {
            MessageBoxW(hwnd, L"Windows could not open the control window.", L"Celeris", MB_ICONERROR);
            return;
        }
        Microsoft::WRL::ComPtr<IDXGIFactory> factory;
        DXGI_SWAP_CHAIN_DESC desc = {};
        desc.BufferCount = 1;
        desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.OutputWindow = next;
        desc.SampleDesc.Count = 1;
        desc.Windowed = TRUE;
        if (FAILED(mainChain->GetParent(IID_PPV_ARGS(factory.GetAddressOf()))) ||
            FAILED(factory->CreateSwapChain(device, &desc, popupChain.GetAddressOf()))) {
            DestroyWindow(next);
            MessageBoxW(hwnd, L"DirectX could not create the control window surface.", L"Celeris", MB_ICONERROR);
            return;
        }
    }
    HWND old = popup ? popup : hwnd;
    if (popup) destroyColorbarContext();
    RemoveWindowSubclass(old, GuiWindowProc, 1);
    ImGui_ImplWin32_Shutdown();
    ImGui::GetIO().ClearInputKeys();
    ImGui::GetIO().ClearInputMouse();
    if (!ImGui_ImplWin32_Init(next) || !SetWindowSubclass(next, GuiWindowProc, 1,
        next == hwnd ? 0 : reinterpret_cast<DWORD_PTR>(&switchHost)))
        throw std::runtime_error("Could not switch the control window input.");
    if (popup) {
        popupTarget.Reset();
        popupChain.Reset();
        DestroyWindow(popup);
        popup = nullptr;
        popupWidth = popupHeight = 0;
        SetFocus(hwnd);
    } else {
        popup = next;
        createColorbarContext();
        ShowWindow(popup, SW_SHOWNORMAL);
    }
    colorbarReposition = true;
}

void GuiManager::createColorbarContext()
{
    ImGuiContext* previous = ImGui::GetCurrentContext();
    const ImGuiStyle panelStyle = ImGui::GetStyle();
    colorbarContext = ImGui::CreateContext();
    ImGui::SetCurrentContext(colorbarContext);
    ImGui::GetIO().IniFilename = nullptr;
    char windowsDir[MAX_PATH] = {};
    const UINT pathLength = GetWindowsDirectoryA(windowsDir, MAX_PATH);
    if (pathLength && pathLength < MAX_PATH) {
        const std::string font = std::string(windowsDir) + "/Fonts/segoeui.ttf";
        if (GetFileAttributesA(font.c_str()) != INVALID_FILE_ATTRIBUTES)
            ImGui::GetIO().Fonts->AddFontFromFileTTF(font.c_str(), 20.0f);
    }
    if (ImGui::GetIO().Fonts->Fonts.empty()) {
        ImFontConfig fallback;
        fallback.SizePixels = 20.0f;
        ImGui::GetIO().Fonts->AddFontDefault(&fallback);
    }
    // Match the attached context's title bar and light background.
    ImGui::GetStyle() = panelStyle;
    const bool win32 = ImGui_ImplWin32_Init(hwnd);
    const bool dx11 = win32 && ImGui_ImplDX11_Init(device, context);
    if (!dx11 || !SetWindowSubclass(hwnd, ColorbarWindowProc, 1,
                                    reinterpret_cast<DWORD_PTR>(colorbarContext))) {
        if (dx11) ImGui_ImplDX11_Shutdown();
        if (win32) ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(colorbarContext);
        colorbarContext = nullptr;
        ImGui::SetCurrentContext(previous);
        throw std::runtime_error("Could not initialize the simulation colorbar overlay.");
    }
    ImGui::SetCurrentContext(previous);
}

void GuiManager::destroyColorbarContext()
{
    if (!colorbarContext) return;
    RemoveWindowSubclass(hwnd, ColorbarWindowProc, 1);
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(colorbarContext);
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext(colorbarContext);
    colorbarContext = nullptr;
    ImGui::SetCurrentContext(previous);
}

void GuiManager::resizePopup()
{
    RECT r = {};
    GetClientRect(popup, &r);
    const UINT w = r.right, h = r.bottom;
    if (!w || !h || (w == popupWidth && h == popupHeight)) return;
    popupTarget.Reset();
    Microsoft::WRL::ComPtr<ID3D11Texture2D> buffer;
    if (FAILED(popupChain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0)) ||
        FAILED(popupChain->GetBuffer(0, IID_PPV_ARGS(buffer.GetAddressOf()))) ||
        FAILED(device->CreateRenderTargetView(buffer.Get(), nullptr, popupTarget.GetAddressOf())))
        throw std::runtime_error("Could not resize the control window render surface.");
    popupWidth = w;
    popupHeight = h;
}

bool GuiManager::mapCursor(POINT& pixel) const
{
    return GetCursorPos(&pixel) && WindowFromPoint(pixel) == hwnd &&
           ScreenToClient(hwnd, &pixel) && !capturesMouse();
}

bool GuiManager::capturesKeyboard() const { return !popup && ImGui::GetIO().WantCaptureKeyboard; }
bool GuiManager::capturesMouse() const
{
    // Immediate screen-space hit test also protects the first click on a legend
    // from the camera and the Add Gauge mouse tool.
    POINT p = {};
    if (colorbarEnabled && colorbarVisible && GetCursorPos(&p) && ScreenToClient(hwnd, &p) &&
        p.x >= colorbarX-5 && p.x <= colorbarX+colorbarWidth+5 &&
        p.y >= colorbarY-5 && p.y <= colorbarY+colorbarHeight+5)
        return true;
    if (!popup) return ImGui::GetIO().WantCaptureMouse;
    if (!colorbarEnabled || !colorbarContext) return false;
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(colorbarContext);
    const bool capture = ImGui::GetIO().WantCaptureMouse;
    ImGui::SetCurrentContext(previous);
    return capture;
}

bool GuiManager::getCameraReset(float& x, float& y, float& z, float& pitch, float& yaw)
{
    if (!resetCamera) return false;
    const auto& c = initSetting.graphics.camera;
    x = c.x; y = c.y; z = c.z; pitch = c.pitch; yaw = c.yaw;
    resetCamera = false;
    return true;
}

namespace {
bool FormatFinishTime(char (&text)[32], std::time_t now, double current, double end, double speed)
{
    if (now < 0 || !std::isfinite(current) || !std::isfinite(end) || end < 0 ||
        !std::isfinite(speed) || speed <= 0) return false;
    const double secondsLeft = std::ceil(std::max(0.0, end - current) / speed);
    const double finish = double(now) + secondsLeft;
    if (finish >= double(std::numeric_limits<std::time_t>::max())) return false;
    const std::time_t timestamp = static_cast<std::time_t>(finish);
    std::tm local = {};
    return localtime_s(&local, &timestamp) == 0 &&
           std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S", &local) != 0;
}

struct Station {
    int id;
    double x, y;
};

void DrawGauges(const ShallowWaterEngine& engine, POINT cursor, ImDrawList* map, bool& placingGauge)
{
    ImGui::Text("Gauges: %d", initSetting.countOfGauges);
    const bool logging = initSetting.doLog || initSetting.interactiveGaugeCount > 0;
    ImGui::Text("Logging: %s", logging ? "enabled" : "disabled");
    if (logging) ImGui::Text("Write every %d steps", initSetting.logStep);
    if (ImGui::Button(placingGauge ? "Cancel gauge placement" : "Add Gauge"))
        placingGauge = !placingGauge;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Left-click at the desired location to place a gauge");
    if (placingGauge)
        ImGui::TextWrapped("Left-click on the map to add gauges.");
    ImGui::TextWrapped("Gauge output: %s", initSetting.gaugesFilename.c_str());
    if (!initSetting.tomlCase && !initSetting.interactiveGaugeOutput.empty())
        ImGui::TextWrapped("New gauge output: %s", initSetting.interactiveGaugeOutput.c_str());
    const int nx = GetIntSetting("mesh_size_x"), ny = GetIntSetting("mesh_size_y");
    const double w = GetSetting("valley_width"), l = GetSetting("valley_length");
    const bool geo = initSetting.gaugesAreGeo || TerrainGeo();
    std::vector<Station> rows;
    int hover = -1;
    float best = 8.0f * 8.0f;
    for (int g = 0; g < initSetting.countOfGauges; ++g) {
        const int i = initSetting.logGauges[g].y, j = initSetting.logGauges[g].x;
        Station row = {g, double(i), double(j)};
        if (initSetting.gaugesAreGeo) {
            row.x = initSetting.logGaugeLonLat[g].lon_deg;
            row.y = initSetting.logGaugeLonLat[g].lat_deg;
        } else if (geo) TerrainGetCellLonLat(i, j, row.x, row.y);
        rows.push_back(row);
        if (i < 2 || i > nx+1 || j < 2 || j > ny+1 || nx < 2 || ny < 2) continue;
        float px, py;
        if (!engine.projectSeaLevel((i-2)*w/(nx-1)-w/2, (j-2)*l/(ny-1), px, py)) continue;
        const ImVec2 tip(px, py-6.0f), left(px-5.5f, py+4.0f), right(px+5.5f, py+4.0f);
        map->AddTriangleFilled(tip, left, right, IM_COL32(255, 255, 0, 255));
        map->AddTriangle(tip, left, right, IM_COL32_BLACK, 1.2f);
        const float dx = cursor.x + 0.5f - px, dy = cursor.y + 0.5f - py;
        const float d2 = dx*dx + dy*dy;
        if (cursor.x >= 0 && cursor.y >= 0 && d2 < best) { best = d2; hover = g; }
    }
    if (hover >= 0) {
        const auto label = initSetting.gaugeNames.empty() ? "G"+std::to_string(hover+1) : initSetting.gaugeNames[hover];
        const char* name = label.c_str();
        const ImVec2 sz = ImGui::CalcTextSize(name);
        const ImVec2 limit = map->GetClipRectMax();
        const ImVec2 pos(std::max(2.f, std::min(cursor.x+10.f, limit.x-sz.x-4)),
                         std::max(2.f, std::min(cursor.y+10.f, limit.y-sz.y-4)));
        map->AddRectFilled(ImVec2(pos.x-2,pos.y-2), ImVec2(pos.x+sz.x+2,pos.y+sz.y+2), IM_COL32_WHITE);
        map->AddText(pos, IM_COL32_BLACK, name);
    }
    if (!ImGui::BeginTable("stations", 3, ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg |
                           ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY,
                           ImVec2(0, std::max(120.f, ImGui::GetContentRegionAvail().y)))) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Gauge", ImGuiTableColumnFlags_DefaultSort);
    ImGui::TableSetupColumn(geo ? "Longitude" : "Grid x");
    ImGui::TableSetupColumn(geo ? "Latitude" : "Grid y");
    ImGui::TableHeadersRow();
    if (auto* specs = ImGui::TableGetSortSpecs()) {
        if (specs->SpecsCount) {
            const auto spec = specs->Specs[0];
            std::stable_sort(rows.begin(), rows.end(), [spec](const Station& a, const Station& b) {
                if (spec.ColumnIndex == 0 && !initSetting.gaugeNames.empty()) {
                    const auto& names=initSetting.gaugeNames;
                    return spec.SortDirection == ImGuiSortDirection_Descending ?
                        names[a.id] > names[b.id] : names[a.id] < names[b.id];
                }
                const double av = spec.ColumnIndex == 0 ? a.id : spec.ColumnIndex == 1 ? a.x : a.y;
                const double bv = spec.ColumnIndex == 0 ? b.id : spec.ColumnIndex == 1 ? b.x : b.y;
                return spec.SortDirection == ImGuiSortDirection_Descending ? av > bv : av < bv;
            });
        }
        specs->SpecsDirty = false;
    }
    ImGuiListClipper clipper;
    clipper.Begin(int(rows.size()));
    if (hover >= 0) {
        auto it = std::find_if(rows.begin(), rows.end(), [hover](const Station& row) { return row.id == hover; });
        clipper.IncludeItemByIndex(int(it-rows.begin()));
    }
    while (clipper.Step()) for (int k = clipper.DisplayStart; k < clipper.DisplayEnd; ++k) {
        const Station& row = rows[k];
        ImGui::TableNextRow();
        if (row.id == hover) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, IM_COL32(249,248,113,255));
        ImGui::TableSetColumnIndex(0);
        if (initSetting.gaugeNames.empty()) ImGui::Text("G%d", row.id+1);
        else ImGui::TextUnformatted(initSetting.gaugeNames[row.id].c_str());
        if (row.id == hover && !ImGui::IsItemVisible()) ImGui::SetScrollHereY(0.5f);
        ImGui::TableSetColumnIndex(1); ImGui::Text(geo ? "%.5f" : "%.0f", row.x);
        ImGui::TableSetColumnIndex(2); ImGui::Text(geo ? "%.5f" : "%.0f", row.y);
    }
    ImGui::EndTable();
}

void DrawSetting(Setting& s)
{
    if (!*s.name) return;
    ImGui::PushID(&s);
    const char* choices = nullptr;
    int index = static_cast<int>(s.value);
    int choice_base = 0;
    bool changed = false;
    switch (s.type) {
    case S_LABEL: ImGui::Text("%s: %.5g %s", s.name, s.value, s.unit); break;
    case S_CHECKBOX: {
        bool on = s.value != 0;
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32_BLACK);
        if ((changed = ImGui::Checkbox(s.name, &on))) s.value = on;
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        break;
    }
    case S_SLIDER: {
        ImGui::TextUnformatted(s.name);
        const float available = ImGui::GetContentRegionAvail().x;
        const float field = std::min(88.f, available * 0.33f);
        ImGui::SetNextItemWidth(std::max(1.f, available-field-ImGui::GetStyle().ItemSpacing.x));
        const ImU32 track = IM_COL32(169,219,255,255), handle = IM_COL32(46,108,164,255);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, track);
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, track);
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, track);
        ImGui::PushStyleColor(ImGuiCol_SliderGrab, handle);
        ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, handle);
        changed = ImGui::SliderScalar("##slider", ImGuiDataType_Double, &s.value, &s.min, &s.max,
                                      "", ImGuiSliderFlags_NoInput | ImGuiSliderFlags_NoRoundToFormat);
        ImGui::PopStyleColor(5);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(field);
        double value = s.value;
        if (ImGui::InputDouble("##value", &value, 0, 0, "%.7g") && std::isfinite(value)) {
            s.value = std::max(s.min, std::min(value, s.max));
            changed = true;
        }
        break;
    }
    case S_WATER_SURFACE_SHADING:
        choices = "RdBu_r\0Uniform water\0Parula\0Jet\0roma_r\0Custom\0balance\0vik\0";
        // Display RdBu_r first without changing the persisted IDs (1 and 0).
        if (index == RDBU_R_COLORMAP) index = 0;
        else if (index == PHOTOREALISTIC) index = 1;
        break;
    case S_WATER_SURFACE_SHADING_VARIABLE: choices = "Surface elevation\0East velocity\0North velocity\0Speed\0Vorticity\0Maximum surface elevation\0"; break;
    case S_TERRAIN_TEXTURE:
        choices = "topo\0bukavu\0oleron\0Custom\0";
        // Terrain IDs 6-9 are displayed as dropdown indices 0-3.
        choice_base = TERRAIN_TOPO;
        index = NormalizeTerrainTexture(index) - choice_base;
        break;
    case S_SKYBOX_TEXTURE: choices = "Thick clouds\0Clouds\0Ocean\0Sunset\0Desert\0Dark\0Light\0"; break;
    default: ImGui::TextUnformatted(s.name); break;
    }
    if (choices && ImGui::BeginTable("choice-row", 2)) {
        ImGui::TableSetupColumn("Option", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Selection", ImGuiTableColumnFlags_WidthStretch, 1.3f);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0); ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped("%s", s.name);
        ImGui::TableSetColumnIndex(1); ImGui::SetNextItemWidth(-1);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32_BLACK);
        if (ImGui::Combo("##choice", &index, choices)) {
            if (s.type == S_WATER_SURFACE_SHADING && index < 2)
                s.value = index == 0 ? RDBU_R_COLORMAP : PHOTOREALISTIC;
            else
                s.value = index + choice_base;
            changed = true;
        }
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        ImGui::EndTable();
    }
    if (changed) g_reset_type = std::max(g_reset_type, s.reset_type);
    ImGui::PopID();
}


float clampBar(float v, float lo, float hi)
{
    return std::max(lo, std::min(v, hi));
}

// Match graphics.fx: interpolate in scalar space, not in the bitmap's
// texture coordinates. Split out the clamped ends to preserve their colors.
void DrawPaletteSpan(ImDrawList* draw, ImTextureID texture,
                     float x0, float x1, float top, float bottom,
                     float u0, float u1)
{
    if (x1 <= x0) return;
    float t[4] = {0.0f, 1.0f, 0.0f, 0.0f};
    int n = 2;
    if (u1 != u0) {
        for (float limit : {0.01f, 0.99f}) {
            const float cross = (limit-u0)/(u1-u0);
            if (cross > 0.0f && cross < 1.0f) t[n++] = cross;
        }
    }
    std::sort(t, t+n);
    for (int i=0; i<n-1; ++i) {
        const float a = t[i], b = t[i+1];
        draw->AddImage(texture, ImVec2(x0+(x1-x0)*a,top),
            ImVec2(x0+(x1-x0)*b,bottom),
            ImVec2(clampBar(u0+(u1-u0)*a,0.01f,0.99f),0.5f),
            ImVec2(clampBar(u0+(u1-u0)*b,0.01f,0.99f),0.5f));
    }
}

const char* SurfaceColorbarTitle(int variable)
{
    switch (variable) {
    case 1: return "East velocity (m/s)";
    case 2: return "North velocity (m/s)";
    case 3: return "Speed (m/s)";
    case 4: return "Vorticity (1/s)";
    case 5: return "Maximum surface elevation (m)";
    default: return "Surface Water level (m)";
    }
}

struct ColorbarTick {
    double value;
    float fraction;
};

std::vector<ColorbarTick> MakeColorbarTicks(float lo, float hi)
{
    std::vector<ColorbarTick> ticks;
    if (!std::isfinite(lo) || !std::isfinite(hi)) return ticks;
    const double span = double(hi) - double(lo);
    for (int i=0; i<5; ++i)
        ticks.push_back({double(lo)+span*i/4.0, i/4.0f});
    return ticks;
}

void FormatColorbarTick(char (&label)[64], double value)
{
    std::snprintf(label, sizeof(label), "%.2f", std::abs(value) < 0.005 ? 0.0 : value);
}

float MaxTickLabelWidth(ImFont* font, float fontSize,
                        const std::vector<ColorbarTick>& ticks)
{
    float widest = 0.0f;
    for (const auto& tick : ticks) {
        char label[64];
        FormatColorbarTick(label,tick.value);
        widest = std::max(widest,font->CalcTextSizeA(fontSize,FLT_MAX,0,label).x);
    }
    return widest;
}

// Reserve enough width for each pair of adjacent labels.
float RequiredTickBarWidth(ImFont* font, float fontSize,
                           const std::vector<ColorbarTick>& ticks)
{
    float required = 0.0f;
    for (size_t i=1; i<ticks.size(); ++i) {
        char a[64], b[64];
        FormatColorbarTick(a,ticks[i-1].value);
        FormatColorbarTick(b,ticks[i].value);
        const float spacing = ticks[i].fraction-ticks[i-1].fraction;
        if (spacing > 0.0f) {
            const float textWidth = (font->CalcTextSizeA(fontSize,FLT_MAX,0,a).x+
                font->CalcTextSizeA(fontSize,FLT_MAX,0,b).x)*0.5f;
            required = std::max(required,(textWidth+2.0f)/spacing);
        }
    }
    return required;
}

void DrawColorbarRow(ImDrawList* draw, ImFont* font, float fontSize,
                     ImVec2 origin, float width, float rowHeight, float margin,
                     const char* title, const ID3D11ShaderResourceView* texture,
                     float lo, float hi, const char* inactive,
                     const std::vector<ColorbarTick>& ticks)
{
    const ImU32 ink = IM_COL32(25,25,25,255);

    // Keep both end labels within the legend.
    const float left = origin.x+margin, right = origin.x+width-margin;
    const float gap = fontSize*0.10f, tick = fontSize*0.25f;
    const float top = origin.y+fontSize+gap;
    const float bottom = top+std::max(2.0f, rowHeight-2.0f*fontSize-tick-3.0f*gap);
    const ImVec2 titleSize = font->CalcTextSizeA(fontSize, FLT_MAX, 0, title);
    draw->AddText(font,fontSize,ImVec2(origin.x+(width-titleSize.x)*0.5f,origin.y),ink,title);
    if (texture && !inactive) {
        const ImTextureID id = reinterpret_cast<ImTextureID>(texture);
        DrawPaletteSpan(draw,id,left,right,top,bottom,
            lo == hi ? 0.5f : 0.0f,lo == hi ? 0.5f : 1.0f);
    } else {
        // Inactive legends need no tick marks; give the message the remaining
        // row height so the larger UI font does not overlap the labels.
        const char* message = inactive ? inactive : "Colormap unavailable";
        const float inactiveBottom = origin.y+rowHeight-gap;
        draw->AddRectFilled(ImVec2(left,top),ImVec2(right,inactiveBottom),IM_COL32(235,235,235,255));
        draw->AddRect(ImVec2(left,top),ImVec2(right,inactiveBottom),ink);
        float messageFontSize = fontSize;
        const float messageWidth = font->CalcTextSizeA(messageFontSize,FLT_MAX,0,message).x;
        if (messageWidth > right-left-2.0f)
            messageFontSize *= (right-left-2.0f)/messageWidth;
        const ImVec2 sz = font->CalcTextSizeA(messageFontSize,FLT_MAX,0,message);
        draw->AddText(font,messageFontSize,ImVec2((left+right-sz.x)*0.5f,(top+inactiveBottom-sz.y)*0.5f),ink,message);
        return;
    }
    draw->AddRect(ImVec2(left,top),ImVec2(right,bottom),ink);
    for (const auto& t : ticks) {
        char label[64];
        FormatColorbarTick(label,t.value);
        const float x = left+(right-left)*t.fraction;
        draw->AddLine(ImVec2(x,bottom),ImVec2(x,bottom+tick),ink);
        const ImVec2 sz = font->CalcTextSizeA(fontSize,FLT_MAX,0,label);
        draw->AddText(font,fontSize,ImVec2(x-sz.x*0.5f,bottom+tick+gap),ink,label);
    }
}

void DrawSurfaceColorbar(ImDrawList* draw, ImFont* font, float fontSize, ImVec2 origin,
                         float width, float height, const ShallowWaterEngine& engine)
{
    fontSize = std::min(fontSize, height/3.0f);
    if (width <= 16.0f || fontSize <= 0.0f) return;
    const bool uniformWater = GetIntSetting("Surface Shading") == PHOTOREALISTIC;
    const float lo = GetSetting("Colormap Min"), hi = GetSetting("Colormap Max");
    const char* title = SurfaceColorbarTitle(GetIntSetting("Shading Variable"));
    const auto ticks = MakeColorbarTicks(lo,hi);
    const float longest = MaxTickLabelWidth(font,fontSize,ticks);
    const float needed = longest + RequiredTickBarWidth(font,fontSize,ticks);
    if (needed > width-2.0f) fontSize *= (width-2.0f)/needed;
    const float titleWidth = font->CalcTextSizeA(fontSize,FLT_MAX,0,title).x;
    if (titleWidth > width) fontSize *= width/titleWidth;
    const float margin = 1.0f+0.5f*MaxTickLabelWidth(font,fontSize,ticks);
    DrawColorbarRow(draw,font,fontSize,origin,width,height,margin,title,
        engine.surfaceColormapView(),lo,hi,uniformWater ? "Uniform water - scale inactive" : nullptr,ticks);
}

struct DomainCaptureLayout {
    int mapWidth, mapHeight, imageWidth, imageHeight, xOffset;
    float legendWidth, legendFont;
};

DomainCaptureLayout MakeDomainCaptureLayout(double width, double length, bool colorbar)
{
    if (!std::isfinite(width) || !std::isfinite(length) || width <= 0.0 || length <= 0.0)
        throw std::runtime_error("Invalid domain dimensions for capture.");
    // Preserve the physical aspect ratio at up to 3840 pixels on the longer
    // map axis. The optional white footer never covers simulation cells.
    const double longest = std::max(width,length);
    DomainCaptureLayout result = {};
    result.mapWidth = std::max(1,int(std::lround(3840.0*(width/longest))));
    result.mapHeight = std::max(1,int(std::lround(3840.0*(length/longest))));
    result.imageWidth = colorbar ? std::max(420,result.mapWidth) : result.mapWidth;
    result.imageHeight = result.mapHeight;
    result.xOffset = (result.imageWidth-result.mapWidth)/2;
    if (colorbar) {
        result.legendWidth = std::min(float(result.imageWidth)-16.0f,
                                      std::max(420.0f,0.4f*result.imageWidth));
        result.legendFont = std::min(48.0f,std::max(20.0f,result.legendWidth/21.0f));
        result.imageHeight += int(std::ceil(3.3f*result.legendFont+16.0f));
    }
    return result;
}

void DrawVisualOptions()
{
    bool graphics = false;
    for (Setting* s = g_settings; s->name; ++s) {
        if (s->type == S_NEW_TAB) {
            if (graphics) break;
            graphics = std::strcmp(s->name, "graphics") == 0;
        } else if (graphics) {
            // The unlit renderer has no light or optical material controls.
            if (!std::strcmp(s->name, "sun_alt") || !std::strcmp(s->name, "sun_az") ||
                !std::strcmp(s->name, "ambient") || !std::strcmp(s->name, "fresnel_coeff") ||
                !std::strcmp(s->name, "refractive_index") || !std::strcmp(s->name, "attenuation_1") ||
                !std::strcmp(s->name, "attenuation_2")) continue;
            DrawSetting(*s);
        }
    }
}
}

void GuiManager::drawColorbars(const ShallowWaterEngine& engine, float mapWidth, float mapHeight)
{
    colorbarVisible = false;
    if (!colorbarEnabled) return;
    // Keep the floating ImGui window entirely inside the simulation viewport.
    if (mapWidth < 120.0f || mapHeight < 50.0f) return;
    const float maxWidth = mapWidth-4.0f, maxHeight = mapHeight-4.0f;
    const float minWidth = std::min(260.0f,maxWidth), minHeight = std::min(72.0f,maxHeight);
    const float w = clampBar(colorbarWidth,minWidth,maxWidth);
    const float h = clampBar(colorbarHeight,minHeight,maxHeight);
    const ImVec2 pos(clampBar(colorbarX,0.0f,mapWidth-w),
                     clampBar(colorbarY,0.0f,mapHeight-h));
    if (colorbarReposition || w != colorbarWidth || h != colorbarHeight)
        ImGui::SetNextWindowSize(ImVec2(w,h),ImGuiCond_Always);
    if (colorbarReposition || pos.x != colorbarX || pos.y != colorbarY)
        ImGui::SetNextWindowPos(pos,ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(minWidth,minHeight),ImVec2(maxWidth,maxHeight));
    ImGui::SetNextWindowBgAlpha(0.94f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(4,4));
    const bool open = ImGui::Begin("##Colorbars",nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoNavInputs);
    const ImVec2 actualPos = ImGui::GetWindowPos(), actualSize = ImGui::GetWindowSize();
    colorbarX = actualPos.x; colorbarY = actualPos.y;
    colorbarWidth = actualSize.x; colorbarHeight = actualSize.y;
    colorbarVisible = true;
    colorbarReposition = false;
    if (open) {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        DrawSurfaceColorbar(ImGui::GetWindowDrawList(),ImGui::GetFont(),ImGui::GetFontSize(),
                            origin,avail.x,avail.y,engine);
        ImGui::Dummy(avail);
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

std::string GuiManager::saveDomainCapture(ShallowWaterEngine& engine)
{
    const DomainCaptureLayout layout = MakeDomainCaptureLayout(GetSetting("valley_width"),
        GetSetting("valley_length"),colorbarEnabled);
    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = UINT(layout.imageWidth); desc.Height = UINT(layout.imageHeight);
    desc.MipLevels = 1; desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1; desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> image;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
    if (FAILED(device->CreateTexture2D(&desc,nullptr,image.GetAddressOf())) ||
        FAILED(device->CreateRenderTargetView(image.Get(),nullptr,target.GetAddressOf())))
        throw std::runtime_error("Could not allocate the domain capture render target.");
    engine.renderDomain(target.Get(),layout.mapWidth,layout.mapHeight,layout.xOffset);
    if (colorbarEnabled) {
        // Use the real palette SRV and the same numeric labels as the popup.
        // The independent list lives only for this export and cannot alter its position.
        ImDrawList legend(ImGui::GetDrawListSharedData());
        legend._ResetForNewFrame();
        legend.PushTextureID(ImGui::GetIO().Fonts->TexID);
        legend.PushClipRect(ImVec2(0,0),ImVec2(float(layout.imageWidth),float(layout.imageHeight)));
        const ImVec2 origin((layout.imageWidth-layout.legendWidth)*0.5f,float(layout.mapHeight)+8.0f);
        DrawSurfaceColorbar(&legend,ImGui::GetFont(),layout.legendFont,origin,
                            layout.legendWidth,float(layout.imageHeight-layout.mapHeight)-16.0f,engine);
        legend.PopClipRect();
        legend.PopTextureID();
        ImDrawData data;
        data.Valid = true;
        data.DisplayPos = ImVec2(0,0);
        data.DisplaySize = ImVec2(float(layout.imageWidth),float(layout.imageHeight));
        data.FramebufferScale = ImVec2(1,1);
        data.AddDrawList(&legend);
        ID3D11RenderTargetView* renderTarget = target.Get();
        context->OMSetRenderTargets(1,&renderTarget,nullptr);
        ImGui_ImplDX11_RenderDrawData(&data);
        context->OMSetRenderTargets(0,nullptr,nullptr);
    }
    return engine.saveCaptureJpeg(target.Get(),desc.Width,desc.Height,true);
}

void GuiManager::draw(ID3D11RenderTargetView* target, ShallowWaterEngine& engine, float simulationTime, POINT cursorPixel, float bed)
{
    enum class CaptureRequest { None, Domain, Screen };
    CaptureRequest capture = CaptureRequest::None;
    RECT client = {};
    GetClientRect(hwnd, &client);
    // Build the detached legend before controls change settings, so its labels
    // and texture agree with the simulation image already rendered this frame.
    ImDrawData* colorbarFrame = nullptr;
    if (popup && colorbarContext) {
        ImGuiContext* previous = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(colorbarContext);
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        drawColorbars(engine,float(client.right),float(client.bottom));
        ImGui::Render();
        colorbarFrame = ImGui::GetDrawData();
        ImGui::SetCurrentContext(previous);
    }
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    const ImGuiIO& io = ImGui::GetIO();
    SetSetting("fps", io.Framerate);
    const float panelWidth = popup ? io.DisplaySize.x : std::min(float(width), io.DisplaySize.x);
    const float mapWidth = std::max(0.f, float(client.right) - (popup ? 0.f : panelWidth));
    ImDrawList* map = ImGui::GetBackgroundDrawList();
    map->PushClipRect(ImVec2(0,0), ImVec2(mapWidth, float(client.bottom)), false);
    if (!popup) drawColorbars(engine,mapWidth,float(client.bottom));
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x-panelWidth, 0));
    ImGui::SetNextWindowSize(ImVec2(panelWidth, io.DisplaySize.y));
    ImGui::Begin("Tsunami simulation", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse);
    ImGui::PushFont(titleFont);
    ImGui::TextWrapped("%s", initSetting.project_name.c_str());
    ImGui::PopFont();
    auto fitNextButton = [](const char* label, const char* following = nullptr) {
        const auto& style = ImGui::GetStyle();
        float needed = ImGui::CalcTextSize(label).x + 2*style.FramePadding.x;
        if (following) needed += style.ItemSpacing.x + ImGui::CalcTextSize(following).x + 2*style.FramePadding.x;
        if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + needed <=
            ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x) ImGui::SameLine();
    };
    if (ImGui::Button(paused ? "Resume" : "Pause")) switchPause();
    fitNextButton("Reset run");
    if (ImGui::Button("Reset run")) { initSetting.rereadBathy = true; g_reset_type = R_MESH; }
    fitNextButton(popup ? "Attach control" : "Popup control");
    if (ImGui::Button(popup ? "Attach control" : "Popup control")) switchHost = true;
    const char* cbarLabel = colorbarEnabled ? "Cbar Off" : "Cbar On";
    fitNextButton(fixedView ? "Return" : "Fixed view", cbarLabel);
    if (ImGui::Button(fixedView ? "Return" : "Fixed view")) fixedView = !fixedView;
    fitNextButton(cbarLabel);
    if (ImGui::Button(cbarLabel)) {
        colorbarEnabled = !colorbarEnabled;
        if (colorbarEnabled) colorbarReposition = true;
        else colorbarVisible = false;
    }
    if (ImGui::CollapsingHeader("Source and domain", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped("Case: %s", initSetting.initCMLName.c_str());
        ImGui::TextWrapped("Bathymetry: %s", initSetting.bathymetryFileName.c_str());
        ImGui::Text("Governing Eq: %s %s", initSetting.isCartesianGrid ? "Cartesian" : "Spherical",
                    initSetting.isBoussinesq ? "Boussinesq" : "NLSW");
        const int nx = GetIntSetting("mesh_size_x"), ny = GetIntSetting("mesh_size_y");
        const double w = GetSetting("valley_width"), l = GetSetting("valley_length");
        double dx = w / (nx - 1), dy = l / (ny - 1);
        const char* unit = "m";
        double west, south, east, north;
        if (!initSetting.isCartesianGrid && TerrainWorldLonLat(-w/2, 0, west, south) &&
            TerrainWorldLonLat(w/2, l, east, north)) {
            dx = std::abs(east - west) / (nx - 1);
            dy = std::abs(north - south) / (ny - 1);
            unit = "deg";
        }
        ImGui::TextWrapped(u8"Resolution %d X %d | \u0394x %.6g %s | \u0394y %.6g %s | \u0394t %.4g s",
                           nx, ny, dx, unit, dy, unit, GetSetting("timestep"));
        ImGui::Text("Okada source: %s  |  Faults: %d", initSetting.okada_enabled ? "on" : "off", int(initSetting.okada_faults.size()));
        if (initSetting.gaussianHump.enabled)
            ImGui::Text("Gaussian source: %.3g m high, %.3g km diameter",
                initSetting.gaussianHump.height_m, initSetting.gaussianHump.diameter_m / 1000.0f);
    }
    if (ImGui::CollapsingHeader("Simulation Info", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (initSetting.simulationTime >= 0)
            ImGui::Text("Simulation time: %.1f s / %.1f s", simulationTime, initSetting.simulationTime);
        else ImGui::Text("Simulation time: %.1f s / unlimited", simulationTime);
        const float ratio = GetSetting("time_ratio");
        ImGui::Text("FPS %.1f | CFL %.3f |", io.Framerate, GetSetting("cfl_number"));
        ImGui::SameLine();
        if (paused) ImGui::TextUnformatted("Paused");
        else if (std::isfinite(ratio) && ratio > 0) ImGui::Text(u8"%.1f\u00d7 real time", ratio);
        else ImGui::TextUnformatted("-- real time");
        char finish[32];
        const bool estimated = !paused && FormatFinishTime(finish, std::time(nullptr), simulationTime,
                                                           initSetting.simulationTime, ratio);
        ImGui::TextWrapped("Estimated finish (local): %s", estimated ? finish : "-");
        if (initSetting.simulationTime > 0) {
            ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(169,219,255,255));
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, IM_COL32(222,160,30,255));
            ImGui::ProgressBar(simulationTime / initSetting.simulationTime, ImVec2(-1,0));
            ImGui::PopStyleColor(2);
        }
    }
    if (ImGui::CollapsingHeader("Cursor", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped("Move the cursor over the simulation domain.");
        const float available = ImGui::GetContentRegionAvail().x;
        const float longestLabel = ImGui::CalcTextSize(u8"Surface elevation (\u03b7)").x;
        const float previousWidth = available * (1.55f / 2.55f);
        const float padding = ImGui::CalcTextSize("  ").x;
        const float labelWidth = std::min(available * 0.62f,
            longestLabel + 0.5f * std::max(0.0f, previousWidth - longestLabel - 2 * padding));
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(padding, ImGui::GetStyle().CellPadding.y));
        if (ImGui::BeginTable("cursor-values", 2, ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Quantity", ImGuiTableColumnFlags_WidthFixed, labelWidth);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.f);
            const bool hit = GetSetting("depth") >= 0 && cursorPixel.x >= 0;
            auto row = [](const char* label, bool valid, double value, const char* format) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0); ImGui::TextWrapped("%s", label);
                ImGui::TableSetColumnIndex(1);
                if (valid) ImGui::Text(format, value);
                else ImGui::TextUnformatted("-");
            };
            const float x = GetSetting("x"), y = GetSetting("y");
            if (TerrainGeo()) {
                double lon = 0, lat = 0;
                const bool geoHit = hit && TerrainWorldLonLat(x, y, lon, lat);
                row(u8"Longitude (\u03c8)", geoHit, lon, "%.5f deg");
                row(u8"Latitude (\u03c6)", geoHit, lat, "%.5f deg");
            } else {
                row("X coordinate (x)", hit, x, "%.2f m");
                row("Y coordinate (y)", hit, y, "%.2f m");
            }
            row(u8"Surface elevation (\u03b7)", hit, GetSetting("z") - initSetting.stillWaterElevation, "%.4f m");
            row("Water depth (h)", hit, GetSetting("depth"), "%.4f m");
            row("Bed elevation (B)", hit, bed, "%.4f m");
            row("X velocity (u)", hit, GetSetting("u"), "%.4f m/s");
            row("Y velocity (v)", hit, GetSetting("v"), "%.4f m/s");
            ImGui::EndTable();
        }
        ImGui::PopStyleVar();
    }
    if (ImGui::BeginTabBar("simulation")) {
        if (ImGui::BeginTabItem("Visual Options")) { DrawVisualOptions(); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Gauges")) { DrawGauges(engine, cursorPixel, map, placingGauge); ImGui::EndTabItem(); }
        else placingGauge = false;
        if (ImGui::BeginTabItem("Output")) {
            ImGui::TextWrapped("Log path: %s", initSetting.logPath.c_str());
            const auto startupTiming = StartupProgress::reportPath();
            if (!startupTiming.empty())
                ImGui::TextWrapped("Startup timing: %s", startupTiming.c_str());
            if (ImGui::Button("Save bathymetry")) initSetting.saveBathymetry = true;
            if (ImGui::Button("Save inundation")) initSetting.saveInundation = true;
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Capture")) {
            if (ImGui::Button("Domain Capture")) capture = CaptureRequest::Domain;
            if (ImGui::Button("Screen Capture")) capture = CaptureRequest::Screen;
            ImGui::TextWrapped("JPEG and video files are saved in the output captures folder.");
            if (initSetting.videoEnabled) {
                const auto status = videoRecorder ? videoRecorder->status() :
                    (videoStatus.empty() ? "Waiting for video recording" : videoStatus);
                ImGui::TextWrapped("%s",status.c_str());
            }
            if (!captureStatus.empty()) {
                if (captureFailed) ImGui::PushStyleColor(ImGuiCol_Text,IM_COL32(170,25,25,255));
                ImGui::TextWrapped("%s",captureStatus.c_str());
                if (captureFailed) ImGui::PopStyleColor();
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
    if (GetSetting("depth") >= 0 && cursorPixel.x >= 0)
        map->AddCircle(ImVec2(cursorPixel.x+0.5f, cursorPixel.y+0.5f), 6, IM_COL32_BLACK, 24, 2);
    map->PopClipRect();
    ImGui::Render();
    ImDrawData* frame = ImGui::GetDrawData();
    context->OMSetRenderTargets(1, &target, nullptr);
    if (!popup) {
        ImGui_ImplDX11_RenderDrawData(frame);
    } else {
        // The map overlay belongs to the simulation back buffer even when the panel
        // and its ImGui tooltips are rendered into an independent desktop window.
        ImDrawData overlay, panel;
        overlay.Valid = panel.Valid = true;
        overlay.DisplaySize = ImVec2(float(client.right), float(client.bottom));
        panel.DisplaySize = frame->DisplaySize;
        overlay.FramebufferScale = panel.FramebufferScale = frame->FramebufferScale;
        for (ImDrawList* list : frame->CmdLists) {
            if (list == map) overlay.AddDrawList(list);
            else panel.AddDrawList(list);
        }
        if (overlay.CmdListsCount) ImGui_ImplDX11_RenderDrawData(&overlay);
        if (colorbarEnabled && colorbarFrame && colorbarContext) {
            ImGuiContext* previous = ImGui::GetCurrentContext();
            ImGui::SetCurrentContext(colorbarContext);
            ImGui_ImplDX11_RenderDrawData(colorbarFrame);
            ImGui::SetCurrentContext(previous);
        }
        resizePopup();
        if (popupTarget && !IsIconic(popup)) {
            const float white[] = {1,1,1,1};
            context->ClearRenderTargetView(popupTarget.Get(), white);
            context->OMSetRenderTargets(1, popupTarget.GetAddressOf(), nullptr);
            ImGui_ImplDX11_RenderDrawData(&panel);
            if (FAILED(popupChain->Present(0,0))) throw std::runtime_error("Cannot present control window.");
        }
    }
    context->OMSetRenderTargets(0, nullptr, nullptr);
    if (initSetting.videoEnabled) {
        prepareVideo();
        if (videoRecorder)
            videoRecorder->capture(device,context,target,UINT(mapWidth),UINT(std::max(0L,client.bottom)),simulationTime);
    }
    // Capture after GUI composition, before Present; the Screen image therefore
    // matches the actual map viewport and colorbar without capturing the controls.
    if (capture != CaptureRequest::None) {
        try {
            std::string path;
            if (capture == CaptureRequest::Screen) {
                path = engine.saveCaptureJpeg(target,UINT(mapWidth),UINT(std::max(0L,client.bottom)),false);
            } else {
                path = saveDomainCapture(engine);
            }
            captureStatus = "Saved: "+path;
            captureFailed = false;
        } catch (const std::exception& e) {
            context->OMSetRenderTargets(0,nullptr,nullptr);
            captureStatus = std::string("Capture failed: ")+e.what();
            captureFailed = true;
        }
    }
    if (switchHost) changePanelHost();
}
