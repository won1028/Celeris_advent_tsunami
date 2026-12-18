/*
 * FILE:
 *   gui_manager.hpp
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

#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <string>
#include <memory>

class ScreenVideoRecorder;

class ShallowWaterEngine;
struct ImFont;
struct ImGuiContext;

class GuiManager {
public:
    GuiManager(IDXGISwapChain* chain, ID3D11Device* device, ID3D11DeviceContext* context, int width);
    ~GuiManager();
    GuiManager(const GuiManager&) = delete;
    GuiManager& operator=(const GuiManager&) = delete;
    void draw(ID3D11RenderTargetView* target, ShallowWaterEngine& engine, float simulationTime, POINT cursorPixel, float bed);
    bool isPause() const { return paused; }
    bool isPanelAttached() const { return popup == nullptr; }
    bool isFixedView() const { return fixedView; }
    bool isPlacingGauge() const { return placingGauge; }
    bool capturesKeyboard() const;
    bool capturesMouse() const;
    bool mapCursor(POINT& pixel) const;
    void resetVideo();
    bool videoCaptureDue(double modelTime);
    void switchPause() { paused = !paused; }
    bool getCameraReset(float&, float&, float&, float&, float&);
private:
    ID3D11DeviceContext* context;
    HWND hwnd;
    int width;
    ImFont* titleFont = nullptr;
    bool paused = false;
    void changePanelHost();
    void resizePopup();
    void drawColorbars(const ShallowWaterEngine& engine, float mapWidth, float mapHeight);
    std::string saveDomainCapture(ShallowWaterEngine& engine);
    std::string captureStatus;
    bool captureFailed = false;
    std::unique_ptr<ScreenVideoRecorder> videoRecorder;
    std::string videoStatus;
    bool videoInitFailed = false;
    void prepareVideo();
    void createColorbarContext();
    void destroyColorbarContext();
    // Detached controls use a second ImGui context for the simulation overlay.
    ImGuiContext* colorbarContext = nullptr;
    float colorbarX = 12.0f, colorbarY = 12.0f;
    float colorbarWidth = 420.0f, colorbarHeight = 72.0f;
    bool colorbarEnabled = false;
    bool colorbarReposition = true, colorbarVisible = false;
    HWND popup = nullptr;
    bool switchHost = false;
    ID3D11Device* device;
    IDXGISwapChain* mainChain;
    Microsoft::WRL::ComPtr<IDXGISwapChain> popupChain;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> popupTarget;
    UINT popupWidth = 0, popupHeight = 0;
    bool fixedView = false;
    bool placingGauge = false;
    bool resetCamera = true;
};
