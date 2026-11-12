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
#include "settings.hpp"
#include "terrain_heightfield.hpp"
#include "imgui.h"
#include "backends/imgui_impl_win32.h"
#include "backends/imgui_impl_dx11.h"
#include <commctrl.h>
#include <cmath>
#include <cstring>
#include <stdexcept>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
LRESULT CALLBACK GuiWindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
{
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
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
		SetSettingD("Shading Variable", initSetting.graphics.surfaceShading.shadingVariable);
		
		SetSettingD("Terrain Texture", initSetting.graphics.terrainTexture.type);
		SetSettingD("Skybox", initSetting.graphics.skyboxType);
		
		SetSettingD("fov", initSetting.graphics.camera.fov);
		SetSettingD("sun_alt", initSetting.graphics.lighting.sun_altitude);
		SetSettingD("sun_az", initSetting.graphics.lighting.sun_azimuth);
		SetSettingD("ambient", initSetting.graphics.lighting.ambientLight); //Default was 0.75
		SetSettingD("Vertical_Scale", initSetting.graphics.verticalScale);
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
		SetSettingD("Dissipation Intensity", initSetting.graphics.surfaceShading.showDissipation);
		SetSettingD("Inundated Area", initSetting.graphics.surfaceShading.showInundatedArea);
		SetSettingD("Dissipation Threshold", initSetting.graphics.surfaceShading.dissipationThreshold);
		SetSettingD("Whitewater Decay", initSetting.graphics.surfaceShading.whiteWaterDecay);
    }
}

GuiManager::GuiManager(IDXGISwapChain* chain, ID3D11Device* device, ID3D11DeviceContext* ctx, int panelWidth)
    : context(ctx), hwnd(nullptr), width(panelWidth)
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
        if (GetFileAttributesA(font.c_str()) != INVALID_FILE_ATTRIBUTES)
            ImGui::GetIO().Fonts->AddFontFromFileTTF(font.c_str(), 16.0f, nullptr, glyphs);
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
    RemoveWindowSubclass(hwnd, GuiWindowProc, 1);
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
}

bool GuiManager::mapCursor(POINT& pixel) const
{
    return GetCursorPos(&pixel) && WindowFromPoint(pixel) == hwnd &&
           ScreenToClient(hwnd, &pixel) && !capturesMouse();
}

bool GuiManager::capturesKeyboard() const { return ImGui::GetIO().WantCaptureKeyboard; }
bool GuiManager::capturesMouse() const { return ImGui::GetIO().WantCaptureMouse; }

bool GuiManager::getCameraReset(float& x, float& y, float& z, float& pitch, float& yaw)
{
    if (!resetCamera) return false;
    const auto& c = initSetting.graphics.camera;
    x = c.x; y = c.y; z = c.z; pitch = c.pitch; yaw = c.yaw;
    resetCamera = false;
    return true;
}

namespace {
void DrawGauges()
{
    ImGui::Text("Gauges: %d", initSetting.countOfGauges);
    ImGui::Text("Logging: %s", initSetting.doLog ? "enabled" : "disabled");
    if (initSetting.doLog) ImGui::Text("Write every %d steps", initSetting.logStep);
    ImGui::TextWrapped("Gauge output: %s", initSetting.gaugesFilename.c_str());
    if (!ImGui::BeginTable("gauges", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) return;
    ImGui::TableSetupColumn("Gauge");
    ImGui::TableSetupColumn(initSetting.gaugesAreGeo ? "Longitude" : "Grid x");
    ImGui::TableSetupColumn(initSetting.gaugesAreGeo ? "Latitude" : "Grid y");
    ImGui::TableHeadersRow();
    ImGuiListClipper rows;
    rows.Begin(initSetting.countOfGauges);
    while (rows.Step()) for (int i = rows.DisplayStart; i < rows.DisplayEnd; ++i) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0); ImGui::Text("G%d", i + 1);
        ImGui::TableSetColumnIndex(1);
        if (initSetting.gaugesAreGeo) ImGui::Text("%.5f", initSetting.logGaugeLonLat[i].lon_deg);
        else ImGui::Text("%d", initSetting.logGauges[i].x);
        ImGui::TableSetColumnIndex(2);
        if (initSetting.gaugesAreGeo) ImGui::Text("%.5f", initSetting.logGaugeLonLat[i].lat_deg);
        else ImGui::Text("%d", initSetting.logGauges[i].y);
    }
    ImGui::EndTable();
}

void ApplyBoundary()
{
    BoundarySetting* sides[] = {&initSetting.westBoundary, &initSetting.eastBoundary,
                                &initSetting.southBoundary, &initSetting.northBoundary};
    const char* types[] = {"Solid","Sponge","Periodic","SineWave","IrregularWaves","UniformTimeSeries"};
    const int side = GetIntSetting("Boundary Side"), type = GetIntSetting("Boundary Type");
    if (side < 0 || side >= 4 || type < 0 || type >= 6) return;
    auto& b = *sides[side];
    b.type = types[type];
    b.width = GetIntSetting("width num");
    b.waterLevel = GetSetting("b. sea level");
    b.sineWaveSetting.amplitude = GetSetting("wave amplitude");
    b.sineWaveSetting.period = GetSetting("wave period");
    b.sineWaveSetting.theta = GetSetting("wave direction") * 0.01745329252f;
    b.IrrWaveSpectrumSetting.useSpectrum = GetIntSetting("Spectrum Wavemaker");
    b.IrrWaveSpectrumSetting.significant_waveheight = GetSetting("significant waveheight");
    b.IrrWaveSpectrumSetting.peak_period = GetSetting("peak period");
    b.IrrWaveSpectrumSetting.mean_theta = GetSetting("mean direction");
    b.IrrWaveSpectrumSetting.depth_at_source = GetSetting("depth at source");
    b.hasChanged = true;
    if (type == B_SPONGE) g_reset_type = R_MESH;
}

void DrawSetting(Setting& s)
{
    if (!*s.name) return;
    ImGui::PushID(&s);
    const char* choices = nullptr;
    int index = static_cast<int>(s.value);
    bool changed = false;
    switch (s.type) {
    case S_LABEL: ImGui::Text("%s: %.5g %s", s.name, s.value, s.unit); break;
    case S_CHECKBOX: {
        bool on = s.value != 0;
        if ((changed = ImGui::Checkbox(s.name, &on))) s.value = on;
        break;
    }
    case S_TEXTFIELD: {
        double value = s.value;
        if ((changed = ImGui::InputDouble(s.name, &value, 0, 0, "%.7g", ImGuiInputTextFlags_EnterReturnsTrue))) {
            if (!std::strncmp(s.name, "mesh_size_", 10) && value < 4) changed = false;
            if (changed) s.value = value;
        }
        break;
    }
    case S_SLIDER:
        changed = ImGui::SliderScalar(s.name, ImGuiDataType_Double, &s.value, &s.min, &s.max, "%.4g");
        break;
    case S_SLIDER_INT: case S_SLIDER_MULT_4:
        if ((changed = ImGui::SliderInt(s.name, &index, int(s.min), int(s.max))))
            s.value = s.type == S_SLIDER_MULT_4 ? ((index+3) & ~3) : index;
        break;
    case S_WATER_SURFACE_SHADING: choices = "Photorealistic\0Parula\0Jet\0Zebra\0Custom\0"; break;
    case S_WATER_SURFACE_SHADING_VARIABLE: choices = "Surface elevation\0East velocity\0North velocity\0Speed\0Vorticity\0Maximum surface elevation\0Scalar\0"; break;
    case S_TERRAIN_TEXTURE: choices = "Sand\0Grass\0Concrete\0Tiles 1\0Tiles 2\0Tiles 3\0Colormap\0Contours\0Custom\0"; break;
    case S_SKYBOX_TEXTURE: choices = "Thick clouds\0Clouds\0Ocean\0Sunset\0Desert\0Dark\0Light\0"; break;
    case S_LEFT_MOUSE_DROPDOWN: choices = "Add water\0Remove water\0Stir water\0Raise terrain\0Lower terrain\0Add scalar\0"; break;
    case S_BOUNDARY_DROPDOWN: choices = "West\0East\0South\0North\0"; break;
    case S_BOUNDARY_OPTIONS_DROPDOWN: choices = "Solid\0Sponge\0Periodic\0Sine wave\0Irregular waves\0Uniform time series\0"; break;
    default: ImGui::TextUnformatted(s.name); break;
    }
    if (choices && ImGui::Combo(s.name, &index, choices)) { s.value = index; changed = true; }
    if (changed) {
        g_reset_type = std::max(g_reset_type, s.reset_type);
        if (!std::strncmp(s.name, "mesh_size_", 10)) initSetting.rereadBathy = true;
    }
    ImGui::PopID();
}

void DrawControls()
{
    bool open = false;
    for (Setting* s = g_settings; s->name; ++s) {
        if (s->type == S_NEW_TAB) {
            if (!*s->name) break;
            open = ImGui::CollapsingHeader(!std::strcmp(s->name,"Dash") ? "Map interaction" : s->name);
            if (open && !std::strcmp(s->name, "Boundary") && ImGui::Button("Apply boundary")) ApplyBoundary();
            if (open && !std::strcmp(s->name, "Init.Cond.") && ImGui::Button("Add solitary wave")) {
                initSetting.solitons[initSetting.MAX_NUM_SOLITARY-1].setSoliton(GetSetting("wave height"),
                    GetSetting("wave direction "), GetSetting("x_0"), GetSetting("y_0"),
                    GetSetting("valley_width")+GetSetting("valley_length"));
                initSetting.is_there_new_solitary_wave = true;
            }
        } else if (open) DrawSetting(*s);
    }
}
}

void GuiManager::draw(ID3D11RenderTargetView* target, float simulationTime, POINT cursorPixel, float bed)
{
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    const ImGuiIO& io = ImGui::GetIO();
    SetSetting("fps", io.Framerate);
    const float panelWidth = std::min(float(width), io.DisplaySize.x);
    ImGui::SetNextWindowPos(ImVec2(shown ? io.DisplaySize.x - panelWidth : 8, shown ? 0 : 8));
    ImGui::SetNextWindowSize(shown ? ImVec2(panelWidth, io.DisplaySize.y) : ImVec2(0,0));
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove;
    if (shown) flags &= ~ImGuiWindowFlags_NoScrollbar;
    ImGui::Begin("Tsunami simulation", nullptr, flags);
    if (!shown) {
        if (ImGui::Button("Show controls")) shown = true;
    } else {
        ImGui::TextWrapped("%s", initSetting.project_name.c_str());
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
        ImGui::TextWrapped(u8"Resolution %d X %d | \u0394x %.6g %s | \u0394y %.6g %s", nx, ny, dx, unit, dy, unit);
        ImGui::SeparatorText("Source and domain");
        ImGui::TextWrapped("Case: %s", initSetting.initCMLName.c_str());
        ImGui::TextWrapped("Bathymetry: %s", initSetting.bathymetryFileName.c_str());
        ImGui::Text("Okada source: %s  |  Faults: %d", initSetting.okada_enabled ? "on" : "off", int(initSetting.okada_faults.size()));
        if (initSetting.gaussianHump.enabled)
            ImGui::Text("Gaussian source: %.3g m high, %.3g km diameter",
                initSetting.gaussianHump.height_m, initSetting.gaussianHump.diameter_m / 1000.0f);
        ImGui::SeparatorText("Simulation Info");
        if (initSetting.simulationTime >= 0)
            ImGui::Text("Simulation time: %.1f s / %.1f s", simulationTime, initSetting.simulationTime);
        else ImGui::Text("Simulation time: %.1f s / unlimited", simulationTime);
        const float ratio = GetSetting("time_ratio");
        ImGui::Text(u8"\u0394t %.4g s | CFL %.3f |", GetSetting("timestep"), GetSetting("cfl_number"));
        ImGui::SameLine();
        if (paused) ImGui::TextUnformatted("Paused");
        else if (std::isfinite(ratio) && ratio > 0) ImGui::Text(u8"%.1f\u00d7 real time", ratio);
        else ImGui::TextUnformatted("-- real time");
        if (initSetting.simulationTime > 0)
            ImGui::ProgressBar(simulationTime / initSetting.simulationTime, ImVec2(-1,0));
        if (ImGui::Button(paused ? "Resume" : "Pause")) switchPause();
        ImGui::SameLine();
        if (ImGui::Button("Reset run")) { initSetting.rereadBathy = true; g_reset_type = R_MESH; }
        ImGui::SameLine();
        if (ImGui::Button("Hide controls")) shown = false;
        ImGui::SameLine();
        if (ImGui::Button(fixedView ? "Return" : "Fixed view")) fixedView = !fixedView;
        if (ImGui::BeginTabBar("simulation")) {
            if (ImGui::BeginTabItem("Cursor")) {
                if (GetSetting("depth") >= 0) {
                    const float x = GetSetting("x"), y = GetSetting("y");
                    double lon, lat;
                    if (TerrainWorldLonLat(x, y, lon, lat))
                        ImGui::Text(u8"\u03c8 %.5f deg | \u03c6 %.5f deg", lon, lat);
                    else ImGui::Text("x %.2f m | y %.2f m", x, y);
                    ImGui::Text(u8"\u03b7 %.4f m | h %.4f m | B %.4f m",
                                GetSetting("z"), GetSetting("depth"), bed);
                    ImGui::Text("u %.4f m/s | v %.4f m/s", GetSetting("u"), GetSetting("v"));
                } else ImGui::TextDisabled("Move the cursor over the simulation domain.");
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Gauges")) { DrawGauges(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Controls")) { DrawControls(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Output")) {
                ImGui::TextWrapped("Log path: %s", initSetting.logPath.c_str());
                if (ImGui::Button("Save bathymetry")) initSetting.saveBathymetry = true;
                if (ImGui::Button("Save inundation")) initSetting.saveInundation = true;
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
    if (GetSetting("depth") >= 0 && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow)) {
        // This pixel's ray hit the model domain at eta = 0.
        const ImVec2 center(cursorPixel.x + 0.5f, cursorPixel.y + 0.5f);
        ImGui::GetBackgroundDrawList()->AddCircle(center, 6.0f, IM_COL32(0,0,0,255), 24, 2.0f);
    }
    ImGui::Render();
    context->OMSetRenderTargets(1, &target, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    context->OMSetRenderTargets(0, nullptr, nullptr);
}
