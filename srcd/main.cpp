/*
 * FILE:
 *   main.cpp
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
#include "gui_manager.hpp"
#include "settings.hpp"
#include "toml_case.hpp"
#include "terrain_heightfield.hpp"
#include "startup_progress.hpp"
#include "window_layout.hpp"

#include "coercri/dx11/gfx/dx11_gfx_driver.hpp"
#include "coercri/dx11/gfx/dx11_window.hpp"
#include <stdexcept>
#include <sstream>
#include "coercri/gfx/window_listener.hpp"
#include "coercri/timer/generic_timer.hpp"

#include "tinyxml_2_6_2/tinyxml/tinyxml.h"
#include "tinyxml_2_6_2/tinyxml/tinystr.h"

#include <iostream>
#include <complex>

   
#include "boost/scoped_ptr.hpp"

#include <cmath>
#include <fstream>

// Following header and library are used to handle relative and absolute paths.
#pragma comment (lib, "Shlwapi.lib")
#include "Shlwapi.h"


const int GUI_WIDTH = 463;
int g_width = 500, g_height = 500;
bool g_quit = false;
bool g_resize = false;


// There is a little trick that you see below! The story behind it is interesting and I, Sasan, am going to share it here.
// InitSetting started as a small structure to encapsulate a few file paths. Then it grew and grew bigger.
// At some point, it was pretty large to keep it on the stack, so I decided to put it on the heap (new InitSetting()).
// But I did not wanted to change all initSetting.foo to initSetting->foo. So, that is the reason behind the below trick :)
InitSetting * p_initSetting = new InitSetting();
InitSetting& initSetting = *p_initSetting;

namespace {
    const float PI = std::atan(1.0f) * 4.0f;
	
	std::string ExePath() {
		char buffer[MAX_PATH];
		GetModuleFileName( NULL, buffer, MAX_PATH );
		std::string::size_type pos = std::string( buffer ).find_last_of( "\\/" );
		return std::string( buffer ).substr( 0, pos);
	}

	std::string extractPath(std::string path) {
		std::string::size_type pos = path.find_last_of( "\\/" );
		return path.substr( 0, pos);
	}

	bool IsCartesianGridString(const std::string& s)
	{
		return s == "Cartesian" || s == "cartesian" || s == "CARTESIAN";
	}
	
    // Fit the initial simulation client area to the physical domain. The
    // right-side control panel and non-client frame consume separate space.
    // Use the current monitor's work area (taskbar excluded), not its full
    // pixel dimensions, and keep the window centered on that monitor.
    bool FitInitialDomainWindow(Coercri::DX11Window& window,int panelWidth)
    {
        DXGI_SWAP_CHAIN_DESC desc={};
        if (FAILED(window.getSwapChain()->GetDesc(&desc)) || !desc.OutputWindow) return false;
        HWND hwnd=desc.OutputWindow;
        MONITORINFO monitor={};
        monitor.cbSize=sizeof(monitor);
        RECT outer={},client={};
        if (!GetMonitorInfo(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor) ||
            !GetWindowRect(hwnd,&outer) || !GetClientRect(hwnd,&client)) return false;

        const int frameWidth=std::max(0,int((outer.right-outer.left)-(client.right-client.left)));
        const int frameHeight=std::max(0,int((outer.bottom-outer.top)-(client.bottom-client.top)));
        const int workWidth=int(monitor.rcWork.right-monitor.rcWork.left);
        const int workHeight=int(monitor.rcWork.bottom-monitor.rcWork.top);
        const auto map=WindowLayout::fitDomain(GetSetting("valley_width"),GetSetting("valley_length"),
            workWidth-frameWidth-panelWidth,workHeight-frameHeight);
        if (map.width<=0 || map.height<=0) return false;
        const int fullWidth=map.width+panelWidth+frameWidth;
        const int fullHeight=map.height+frameHeight;
        const int x=monitor.rcWork.left+(workWidth-fullWidth)/2;
        const int y=monitor.rcWork.top+(workHeight-fullHeight)/2;
        // The existing WM_SIZE handler updates the DXGI swap-chain buffers.
        return SetWindowPos(hwnd,nullptr,x,y,fullWidth,fullHeight,SWP_NOZORDER|SWP_NOACTIVATE)!=FALSE;
    }

    void UpdateMousePick(int mx, int my, ShallowWaterEngine &engine, float &bed)
    {
        float wx, wy, wz, d, u, v;
        if (mx >= 0 && mx < g_width && my >= 0 && my < g_height
        && engine.mousePick(mx, my, wx, wy, wz, d, u, v, bed)) {
            SetSetting("x", wx);
            SetSetting("y", wy);
            SetSetting("z", wz);
            SetSetting("depth", d);
            SetSetting("u", u);
            SetSetting("v", v);

            const float spd = std::sqrt(u*u + v*v);
            const float c = std::sqrt(GetSetting("gravity") * d);
            SetSetting("froude", c > 0 ? spd / c : 0);
            
        } else {
            SetSetting("x", -1);
            SetSetting("y", -1);
            SetSetting("z", -1);
            SetSetting("depth", -1);
            SetSetting("u", -1);
            SetSetting("v", -1);
            SetSetting("froude", -1);
        }
    }
}

class MyListener : public Coercri::WindowListener {
public:
    MyListener(ShallowWaterEngine &e, GuiManager &g, Coercri::Window &w) : 
        engine(e), gui_manager(g), window(w),
        fwd(false), bwd(false), left(false), right(false), up(false), down(false),
        shift(false),
        cam_x(0), cam_y(0), cam_z(30),
        pitch(0), yaw(0),
        mx(-999), my(-999), right_mouse_down(false)
    { }

    void onLoseFocus() { fwd = bwd = left = right = up = down = shift = false; right_mouse_down = false; }
    
    void onClose() { g_quit = true; }
    void updateViewportSize(int w, int h) {
        const int gw = gui_manager.isPanelAttached() ? GUI_WIDTH : 0;
        g_width = std::max(0, w - gw);
        g_height = h;
    }
    void onResize(int w, int h) {
        updateViewportSize(w, h);
        g_resize = true;
    }

    void onRawKey(bool pressed, Coercri::RawKey rk)
    {
        if (pressed && gui_manager.capturesKeyboard()) return;
        switch (rk) {
        case Coercri::RK_W: fwd = pressed; break;
        case Coercri::RK_S: bwd = pressed; break;
        case Coercri::RK_A: left = pressed; break;
        case Coercri::RK_D: right = pressed; break;
        case Coercri::RK_PAGE_UP: up = pressed; break;
        case Coercri::RK_PAGE_DOWN: down = pressed; break;
		case Coercri::RK_P: if (pressed) gui_manager.switchPause(); break;
        case Coercri::RK_LEFT_SHIFT: case Coercri::RK_RIGHT_SHIFT: shift = pressed; break;
        }
    }

    void onMouseDown(int x, int y, Coercri::MouseButton mb)
    {
        if (x < 0 || y < 0 || x >= g_width || y >= g_height || gui_manager.capturesMouse()) return;
        if (mb == Coercri::MB_RIGHT) {
            mx = x;
            my = y;
            right_mouse_down = true;
            window.captureMouse(true);
			

        } else if (mb == Coercri::MB_LEFT && gui_manager.isPlacingGauge()) {
            try {
                engine.addGaugeAtPixel(x, y);
            } catch (const std::exception& error) {
                MessageBoxA(nullptr, error.what(), "Add Gauge", MB_OK | MB_ICONERROR);
            }
        }
    }

    void onMouseUp(int x, int y, Coercri::MouseButton mb)
    {
        if (mb == Coercri::MB_RIGHT) {
            right_mouse_down = false;
            window.captureMouse(false);
        }
    }

    void onMouseMove(int new_x, int new_y) 
    {
        if (right_mouse_down && !gui_manager.isFixedView()) {
            const int dx = new_x - mx;
            const int dy = new_y - my;

            const float angle_speed = 0.001f;

            yaw += dx * angle_speed;
            pitch -= dy * angle_speed;

            if (pitch > PI/2) pitch = PI/2;
            if (pitch < -PI/2) pitch = -PI/2;
        }

        mx = new_x;
        my = new_y;
    }

    void updateFreeCamera(float dt)
    {
        const float W = GetSetting("valley_width");
        const float L = GetSetting("valley_length");
		
        // move the camera
		const float speed_ = std::max(W,L)/10.0f;
        float speed = shift ? 10 * speed_ : speed_;
        speed *= dt;



        if (fwd) {
            cam_x += sin(yaw) * cos(pitch) * speed;
            cam_y += cos(yaw) * cos(pitch) * speed;
            cam_z += sin(pitch) * speed;
        }
        if (bwd) {
            cam_x -= sin(yaw) * cos(pitch) * speed;
            cam_y -= cos(yaw) * cos(pitch) * speed;
            cam_z -= sin(pitch) * speed;
        }
        if (left) {
            cam_x -= cos(yaw) * speed;
            cam_y += sin(yaw) * speed;
        }
        if (right) {
            cam_x += cos(yaw) * speed;
            cam_y -= sin(yaw) * speed;
        }
        if (up) {
            cam_z += cos(pitch) * speed;
            cam_x -= sin(pitch) * sin(yaw) * speed;
            cam_y -= sin(pitch) * cos(yaw) * speed;
        }
        if (down) {
            cam_z -= cos(pitch) * speed;
            cam_x += sin(pitch) * sin(yaw) * speed;
            cam_y += sin(pitch) * cos(yaw) * speed;
        }

        // clip camera position
        const float max_ratio = 1.0f;
        float max_clip = max_ratio*std::max(W,L);
        //if (GetIntSetting("clip_camera")) max_clip = 0;
        if (cam_x < -W/2 -max_clip) cam_x = -W/2 - max_clip;
        if (cam_x > W/2 + max_clip) cam_x = W/2 + max_clip;
        if (cam_y < -max_clip) cam_y = -max_clip;
        if (cam_y > L + max_clip) cam_y = L + max_clip;

        // Ground clearance depends on the grid, not the adaptive near plane.
        // Do not cap altitude: a fitted top-down camera may already be higher
        // than one domain width, and users must be able to zoom out from it.
        const float t_height = GetTerrainHeight(cam_x, cam_y) * GetSetting("Vertical Scale")
            + engine.cameraGroundClearance();
        cam_z = std::max(t_height, cam_z);
        
    }

    void update(float dt)
    {
        if (g_width <= 0 || g_height <= 0) return;

        // Start in free-camera mode at exactly the fitted Fixed view pose.
        // Keep this free pose separate while Fixed view is active, so Return
        // restores the user's last freely navigated camera position.
        const bool cameraReset = gui_manager.getCameraReset(cam_x, cam_y, cam_z, pitch, yaw);
        if (cameraReset)
            engine.getFixedViewCamera(cam_x, cam_y, cam_z, yaw, pitch, g_width, g_height);

        const bool fixedView = gui_manager.isFixedView();
        if (!fixedView && !cameraReset) updateFreeCamera(dt);
        engine.moveCamera(cam_x, cam_y, cam_z, yaw, pitch, g_width, g_height, fixedView);

        if (!gui_manager.mapCursor(cursorPixel)) cursorPixel = {-1, -1};
        UpdateMousePick(cursorPixel.x, cursorPixel.y, engine, cursorBed);


    }

    POINT cursorPixel = {-1, -1};
    float cursorBed = 0;
	void maximizeWindow() {
		window.maximizeWindow();
	}

private:

    ShallowWaterEngine &engine;
    GuiManager &gui_manager;
    Coercri::Window &window;

    bool fwd, bwd, left, right, up, down;
    bool shift;
        
    float cam_x, cam_y, cam_z;
    float pitch, yaw;

    int mx, my;
    bool right_mouse_down;
};

void reset_uniforrm_time_series_iters(){
	initSetting.westBoundary.uniformTimeSeries.reset_iter();
	initSetting.eastBoundary.uniformTimeSeries.reset_iter();
	initSetting.southBoundary.uniformTimeSeries.reset_iter();
	initSetting.northBoundary.uniformTimeSeries.reset_iter();
}

void update_geo_gauges_to_grid_indices() // jewon log
{
	if (!initSetting.gaugesAreGeo) return;
	if (initSetting.countOfGauges <= 0) return;

    if (initSetting.tomlCase) {
        const int nx = GetIntSetting("mesh_size_x"), ny = GetIntSetting("mesh_size_y");
        double west, south, east, north;
        if (!TerrainGetCellLonLat(2,2,west,south) || !TerrainGetCellLonLat(nx+1,ny+1,east,north) ||
            east == west || north == south)
            throw std::runtime_error("Geographic gauges require TOML domain coordinates or a legacy geographic CBF: " + initSetting.bathymetryFileName);
        for (int g=0; g<initSetting.countOfGauges; ++g) {
            const GeoPoint& point = initSetting.logGaugeLonLat[g];
            double lon = point.lon_deg;
            if (lon < std::min(west,east) || lon > std::max(west,east))
                lon += 360.0*std::round(((west+east)*0.5-lon)/360.0);
            const double x=(lon-west)/(east-west)*(nx-1);
            const double y=(point.lat_deg-south)/(north-south)*(ny-1);
            if (!(x>=-1e-7 && x<=nx-1+1e-7 && y>=-1e-7 && y<=ny-1+1e-7))
                throw std::runtime_error("Gauge outside CBF domain: " + initSetting.gaugeNames[g]);
            // At a half-cell tie use the lower index, like the original ordered scan.
            initSetting.logGauges[g]=Point(2+int(std::ceil(y-0.5)),2+int(std::ceil(x-0.5)));
        }
        return;
    }
	if (!TerrainGeo()) {
		MessageBox(0, "Gauge lon/lat logging requires bathymetry geo header ([minlon],[dlon],[nlon],[minlat],[dlat],[nlat]).", "Error!", MB_OK | (StartupProgress::active() ? MB_TOPMOST : 0));
		return;
	}

	const int nx = GetIntSetting("mesh_size_x");
	const int ny = GetIntSetting("mesh_size_y");

	for (int g = 0; g < initSetting.countOfGauges; ++g) {
		const double target_lon = initSetting.logGaugeLonLat[g].lon_deg;
		const double target_lat = initSetting.logGaugeLonLat[g].lat_deg;

		double best_d2 = 1.0e300;
		int best_i = 2;
		int best_j = 2;

		for (int j = 2; j <= ny + 1; ++j) {
			for (int i = 2; i <= nx + 1; ++i) {
				double lon_deg = 0.0;
				double lat_deg = 0.0;

				if (!TerrainGetCellLonLat(i, j, lon_deg, lat_deg))
					continue;

				double dlon = lon_deg - target_lon;
				if (dlon > 180.0) dlon -= 360.0;
				if (dlon < -180.0) dlon += 360.0;
				const double dlat = lat_deg - target_lat;

				const double d2 = dlon * dlon + dlat * dlat;
				if (d2 < best_d2) {
					best_d2 = d2;
					best_i = i;
					best_j = j;
				}
			}
		}

		initSetting.logGauges[g] = Point(best_j, best_i);
	}
}

int real_main()
{
    StartupProgress::begin();
    StartupProgress::Stage setup("Initializing Direct3D 11...");
    // Setup Direct3D

#ifdef _DEBUG
    const bool debug = true;
#else
    const bool debug = false;
#endif
    
    // using texture lookups in the vertex shader, therefore must have feature level >= 10.0.

    std::auto_ptr<Coercri::DX11GfxDriver> gfx_driver(new Coercri::DX11GfxDriver(D3D_DRIVER_TYPE_HARDWARE,
                                                                                D3D11_CREATE_DEVICE_SINGLETHREADED | (debug ? D3D11_CREATE_DEVICE_DEBUG : 0),
                                                                                D3D_FEATURE_LEVEL_10_0));
    boost::shared_ptr<Coercri::Timer> timer(new Coercri::GenericTimer);
#include "coercri/timer/generic_timer.hpp"

    setup.next("Creating simulation window and GUI...");
    // set up the gui
    std::auto_ptr<MyListener> listener;
    boost::shared_ptr<Coercri::DX11Window> window = 
        boost::static_pointer_cast<Coercri::DX11Window>(
            gfx_driver->createWindow(g_width + GUI_WIDTH, g_height, true, false, initSetting.project_name + " - Celeris AdventC (Korea Univ.)"));
    GuiManager gui_manager(window->getSwapChain(), gfx_driver->getDevice(), gfx_driver->getDeviceContext(), GUI_WIDTH);
	
    setup.finish();
    // Create the ShallowWaterEngine
    boost::scoped_ptr<ShallowWaterEngine> engine(
        new ShallowWaterEngine(gfx_driver->getDevice(), gfx_driver->getDeviceContext()));

    setup.next("Setting up camera and viewport...");
    listener.reset(new MyListener(*engine, gui_manager, *window));
    window->addWindowListener(listener.get());
	
    if (initSetting.graphics.maximized) {
        listener->maximizeWindow();
    } else {
        // Width/length are now authoritative: the terrain loader may have
        // replaced the TOML dimensions with the bathymetry's physical extents.
        gfx_driver->getDeviceContext()->OMSetRenderTargets(0,nullptr,nullptr);
        FitInitialDomainWindow(*window,GUI_WIDTH);
    }
    // The WM_SIZE notification is normally synchronous, but synchronize
    // explicitly before the first fitted camera move even if size is unchanged.
    int initialWidth=0,initialHeight=0;
    window->getSize(initialWidth,initialHeight);
    listener->updateViewportSize(initialWidth,initialHeight);

    setup.next("Resolving gauge locations...");
	update_geo_gauges_to_grid_indices(); // jewon log
    setup.finish();

    unsigned int last_draw = timer->getMsec();
    bool panelAttached = gui_manager.isPanelAttached();
    
    g_resize = true; // make sure it "resizes" first time
	
	unsigned int reference_time = timer->getMsec();
    while (!g_quit) {

        if (g_resize) {
            g_resize = false;
        }
		
        // see if updates need to be done
        switch (g_reset_type) {
        
		// R_MESH is currently used to reset simulation 
		case R_MESH:
            gui_manager.resetVideo();
            engine->remesh(g_reset_type);
			update_geo_gauges_to_grid_indices(); // jewon log
			if (initSetting.graphics.maximized){
				listener->maximizeWindow();
			}
			last_draw = timer->getMsec(); // jewon log
			reference_time = timer->getMsec();
			reset_uniforrm_time_series_iters();
            break;
        case R_TERRAIN:
            engine->newTerrainSettings();
			update_geo_gauges_to_grid_indices(); // jewon log
            break;
        };

		g_reset_type = R_NONE;

		float elapsed_time = 0;
        {
            StartupProgress::Stage initialStep("Initializing timestep and GPU statistics...");
            engine->resetTimestep(0.001f,elapsed_time);
        }
        int timestep_count = 0;
        // A capture can split a normal render batch. Keep the original
        // timestep-reset cadence (including adaptive dt) across the split.
        const bool fixedVideo = initSetting.videoEnabled && initSetting.videoSpeedup;
        int videoBatchRemaining = 0;
        unsigned int timer_at_zero_timesteps = timer->getMsec();
		
        
        while (!g_resize && g_reset_type == R_NONE && !g_quit) {

            const unsigned int frame_time = 1;  // in msec. acts as fps limiter.

            // see if dt needs to be reset
            const int steps_between_reset = 1;
            if (timestep_count >= steps_between_reset && (!fixedVideo || videoBatchRemaining == 0)) {
				
                unsigned int timer_now = timer->getMsec();
                float dt = float(timer_now - timer_at_zero_timesteps) / (1000.0f * steps_between_reset);
				elapsed_time = float(timer_now-reference_time)/(1000.0f);
				timestep_count = 0;
                timer_at_zero_timesteps = timer->getMsec();
                engine->resetTimestep(dt,elapsed_time);
            }
            
            gfx_driver->pollEvents();
            if (g_quit || g_resize) break;
		
            if (g_reset_type != R_NONE) break;  // don't continue if the settings are out of date
			
            const unsigned int time_now = timer->getMsec();
            const int time_since_last = int(time_now - last_draw);
            
            bool do_render = true; //int(time_now - last_draw) >= frame_time;
			if (window->needsRepaint()) {
				do_render = true;
			}
			
            
            if (do_render) {
                StartupProgress::Stage frame("Preparing initial camera and viewport...");

                last_draw = time_now;

                if (panelAttached != gui_manager.isPanelAttached()) {
                    panelAttached = gui_manager.isPanelAttached();
                    int w, h;
                    window->getSize(w, h);
                    listener->updateViewportSize(w, h);
                }
                // do update
                listener->update(float(time_since_last) / 1000.0f);
                frame.next("Computing first frame (initial solver steps)...");
				if (!gui_manager.isPause()){
					// do timestep
					const int timesteps_per_frame = GetIntSetting("timesteps_per_frame");
                    if (fixedVideo && videoBatchRemaining == 0)
                        videoBatchRemaining = timesteps_per_frame;
                    const int stepsThisFrame = fixedVideo ? videoBatchRemaining : timesteps_per_frame;
					for (int i = 0; i < stepsThisFrame; ++i) {
						engine->timestep();
						++timestep_count;
                        if (fixedVideo) --videoBatchRemaining;

						if (initSetting.simulationTime >= 0.0f &&
							engine->getTotalTime() >= initSetting.simulationTime) {

    						

							g_quit = true;
							break;
						}
                        // Fixed-duration video captures the first model step
                        // reaching each physical-time boundary. Do not change
                        // the solver timestep; only shorten this render batch.
                        if (fixedVideo && gui_manager.videoCaptureDue(engine->getTotalTime())) break;
					}
				}
				engine->afterTimestep();
                frame.next("Rendering and presenting the first frame...");

                // clear the screen
                const float rgba[] = { 0, 0, 0, 1 };
                gfx_driver->getDeviceContext()->ClearRenderTargetView(window->getRenderTargetView(), rgba);

                // draw the landscape & water
                engine->render(window->getRenderTargetView());

                gui_manager.draw(window->getRenderTargetView(), *engine, engine->getTotalTime(), listener->cursorPixel, listener->cursorBed);
                if (FAILED(window->getSwapChain()->Present(0, 0)))
                    throw std::runtime_error("Could not present the simulation frame.");

                window->cancelInvalidRegion();
                frame.finish();
                if (StartupProgress::active())
                    StartupProgress::finish(initSetting.initCMLName, true, initSetting.debugEnabled, initSetting.logPath);
            
            } else {
                const int time_to_next_frame = int(last_draw + frame_time - time_now);
                timer->sleepMsec(std::max(1, time_to_next_frame + 1));
            }
        }
    }

    gui_manager.resetVideo();
    engine->dumpMaxWaveToFile();
    return 0;
}

bool readInputCML();
bool browseInputCML(){
    // File chooser time is user input, not model initialization.
    if (StartupProgress::active()) StartupProgress::finish(initSetting.initCMLName, false, initSetting.debugEnabled, initSetting.logPath);

	OPENFILENAME ofn;       // common dialog box structure
	char szFile[260];       // buffer for file name
	// Initialize OPENFILENAME
	ZeroMemory(&ofn, sizeof(ofn));
	ofn.lStructSize = sizeof(ofn);
	//ofn.hwndOwner = hwnd;
	ofn.lpstrFile = szFile;
	// Set lpstrFile[0] to '\0' so that GetOpenFileName does not 
	// use the contents of szFile to initialize itself.
	ofn.lpstrFile[0] = '\0';
	ofn.nMaxFile = sizeof(szFile);
	ofn.lpstrTitle = "Open Input File";
	ofn.lpstrFilter = "Celeris case (*.toml, *.cml)\0*.toml;*.cml\0All types (*.*)\0*.*\0\0";
	ofn.nFilterIndex = 1;
	ofn.lpstrFileTitle = NULL;
	ofn.nMaxFileTitle = 0;
	ofn.lpstrInitialDir = NULL;
	ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;

	// Display the Open dialog box. 
	if (GetOpenFileName(&ofn) ==  TRUE){
		initSetting.initCMLName = ofn.lpstrFile;
		return readInputCML();
	} else {
		return 1;
	}
/*
	std::ofstream fileOut;
	fileOut.open ((initSetting.exePath + "setting.init").c_str(),std::ios::out);
	GetOpenFileName(&ofn);
	fileOut << ofn.lpstrFile << "\n";
	GetOpenFileName(&ofn);
	fileOut << ofn.lpstrFile;
	fileOut.close();
*/

}


void readGraphicsInput_helper(TiXmlElement* root);
bool readGraphicsInput();
static void setInitialCamera()
{
		if(initSetting.graphics.autoCam){
			initSetting.graphics.camera.fov = 50.0f;
			initSetting.graphics.camera.x = - initSetting.width / 2;
			initSetting.graphics.camera.y = 0;
			initSetting.graphics.camera.z = sqrt( initSetting.width*initSetting.width + initSetting.length*initSetting.length); //sqrt(initSetting.width * initSetting.length) * 1.2;
			initSetting.graphics.camera.pitch = -1;
			initSetting.graphics.camera.yaw = atan(initSetting.width/initSetting.length);
		}
}

bool readInputCML()
{
    initSetting.debugEnabled = false; // Default for omitted TOML setting or legacy CML.
    initSetting.logPath = initSetting.initCMLName.substr(0,initSetting.initCMLName.find_last_of("/\\")+1) + "output";
    StartupProgress::begin();
    StartupProgress::Stage reading("Reading graphics settings...");
	if(readGraphicsInput())
	{
		return 1;
	}

    reading.next("Reading case configuration and station/fault inputs...");
    const auto dot = initSetting.initCMLName.find_last_of('.');
    if (dot != std::string::npos && !_stricmp(initSetting.initCMLName.c_str()+dot, ".toml")) {
        try {
            readTomlCase(initSetting.initCMLName, initSetting);
            setInitialCamera();
            return false;
        } catch (const std::exception& e) {
            StartupProgress::finish(initSetting.initCMLName, false, initSetting.debugEnabled, initSetting.logPath);
            MessageBoxA(nullptr, e.what(), "TOML case input error", MB_ICONERROR);
            return true;
        }
    }
	TiXmlDocument doc(initSetting.initCMLName);
	bool loadOkay = doc.LoadFile();
	if (loadOkay)
	{
		initSetting.okada_enabled = false; // jewon
		initSetting.okada_faults.clear(); // jewon

		TiXmlElement* root = doc.FirstChildElement();
		if(root == NULL)
		{
			doc.Clear();
            StartupProgress::finish(initSetting.initCMLName, false, initSetting.debugEnabled, initSetting.logPath);
			MessageBox(0, "Invalid CML input file!", "Error!", MB_OK);
			return browseInputCML();
		}
		for(TiXmlElement* elem = root->FirstChildElement(); elem != NULL; elem = elem->NextSiblingElement())
		{
			std::string elemName = elem->Value();
			if(elemName == "fieldDimensions")
			{
				
				float length,width,stillWaterElevation;
				elem->QueryFloatAttribute("length", &length);
				elem->QueryFloatAttribute("width", &width);
				elem->QueryFloatAttribute("stillWaterElevation", &stillWaterElevation);
				initSetting.length = length; //y direction
				initSetting.width  = width; //x direction
				initSetting.stillWaterElevation = stillWaterElevation;
				
			}
			else if(elemName == "name"){
				initSetting.project_name = elem->FirstChild()->ToText()->Value();
			}
			else if(elemName == "model")
			{
				std::string modelType;
				elem->QueryStringAttribute("type", &modelType);
				if (modelType == "BSNQ")
				{
					initSetting.isBoussinesq = true	;
				}
				else if (modelType == "NLSW")
				{
					initSetting.isBoussinesq = false;
				}
				else
				{
					//Catch error or set default
					initSetting.isBoussinesq = true;
				}

				TiXmlElement* paramsElem = elem->FirstChildElement("parameters");

				initSetting.isCartesianGrid = false;
				
				std::string gridType;
				if (elem->QueryStringAttribute("grid", &gridType) == TIXML_SUCCESS) {
					initSetting.isCartesianGrid = IsCartesianGridString(gridType);
				}
				if (paramsElem && paramsElem->QueryStringAttribute("grid", &gridType) == TIXML_SUCCESS) {
					initSetting.isCartesianGrid = IsCartesianGridString(gridType);
				}

				// set shared parameters between models
				float tempFloat;
				elem->FirstChildElement("parameters")->QueryFloatAttribute("epsilon", &tempFloat);
				initSetting.epsilon = tempFloat;

				elem->FirstChildElement("parameters")->QueryFloatAttribute("Theta", &tempFloat);
				initSetting.theta = tempFloat;
		
				
				int tempInt;
				elem->FirstChildElement("parameters")->QueryIntAttribute("correctionStepsNum", &tempInt);
				initSetting.correctionStepsNum = tempInt;

				elem->FirstChildElement("parameters")->QueryFloatAttribute("timestep", &tempFloat);
				initSetting.timestep = tempFloat;

				if (elem->FirstChildElement("parameters")->QueryIntAttribute("timesteps_per_frame", &tempInt) == TIXML_SUCCESS) {
					initSetting.timesteps_per_frame = tempInt;
				}

				if (elem->FirstChildElement("parameters")->QueryFloatAttribute("simulationTime", &tempFloat) == TIXML_SUCCESS) {
					initSetting.simulationTime = tempFloat;
				} else {
					initSetting.simulationTime = 1.0f;
				}

				bool tempBool = false;
				elem->FirstChildElement("parameters")->QueryBoolAttribute("adaptive", &tempBool);
				initSetting.time_scheme = tempBool? predictor_adaptive : predictor;

				if (elem->FirstChildElement("parameters")->QueryFloatAttribute("exponentialMovingAverageAlpha", &tempFloat) == TIXML_SUCCESS) {
					initSetting.exponential_moving_average_alpha = tempFloat;
				}

				std::string frictionType;
				elem->FirstChildElement("friction")->QueryStringAttribute("type", &frictionType);
				initSetting.isManning = (frictionType == "Manning")?1:0;

				elem->FirstChildElement("friction")->QueryFloatAttribute("coef", &tempFloat);
				initSetting.friction = tempFloat;
			}
			else if(elemName == "gridSize")
			{
				int nx,ny;
				elem->QueryIntAttribute("nx", &nx);
				elem->QueryIntAttribute("ny", &ny);
				initSetting.nx = nx;
				initSetting.ny = ny;
			}
			else if(elemName == "bathymetryFilePath")
			{
				std::string tempString = elem->FirstChild()->ToText()->Value();
				const char *pp;
				pp =  tempString.c_str();
				if (PathIsRelative(pp)){
					initSetting.bathymetryFileName = extractPath(initSetting.initCMLName) + "/" + tempString;
				} else {
					initSetting.bathymetryFileName = tempString;
				}
			}
			else if (elemName == "WaveMakerFilePath")
			{
				std::string tempString = elem->FirstChild()->ToText()->Value();
				const char *pp;
				pp = tempString.c_str();
				if (PathIsRelative(pp)) {
					initSetting.WaveMakerFileName = extractPath(initSetting.initCMLName) + "/" + tempString;
				}
				else {
					initSetting.WaveMakerFileName = tempString;
				}
			}
			else if (elemName == "WaveMaker")
			{
				int XAXIS, YAXIS;
				float NStart, NEnd, delta_width;

				elem->QueryIntAttribute("XAXIS", &XAXIS);
				elem->QueryIntAttribute("YAXIS", &YAXIS);
				elem->QueryFloatAttribute("NStart", &NStart);
				elem->QueryFloatAttribute("NEnd", &NEnd);
				elem->QueryFloatAttribute("delta_width", &delta_width);

				initSetting.XAXIS = XAXIS;
				initSetting.YAXIS = YAXIS;
				initSetting.NStart = NStart;
				initSetting.NEnd = NEnd;
				initSetting.delta_width = delta_width;
			}
			else if(elemName == "tideSurgeSLR")
			{
				float tideMin = -1.0f;
				float tideMax = +1.0f;
				float tideSet =  0.0f;
				bool autoTide = true;
				elem->QueryBoolAttribute("auto", &autoTide);				
				
				if (!autoTide){
					elem->QueryFloatAttribute("min", &tideMin);
					elem->QueryFloatAttribute("max", &tideMax);
					elem->QueryFloatAttribute("set", &tideSet);
				}
				initSetting.tideSurgeSLR.autoValue = autoTide;
				initSetting.tideSurgeSLR.maxValue = tideMax;
				initSetting.tideSurgeSLR.minValue = tideMin;
				initSetting.tideSurgeSLR.setValue = tideSet;
			}
			else if(elemName == "hotStartFilePath")
			{
				std::string tempString = elem->FirstChild()->ToText()->Value();
				const char *pp;
				pp =  tempString.c_str();
				if (PathIsRelative(pp)){
					initSetting.initWFileName = extractPath(initSetting.initCMLName) + "/" + tempString;
				} else {
					initSetting.initWFileName = tempString;
				}
			}
			else if(elemName == "gaussian_hump")
			{
				bool enabled = false;
				elem->QueryBoolAttribute("enabled", &enabled);
				initSetting.gaussianHump.enabled = enabled;

				TiXmlElement* loc = elem->FirstChildElement("location");
				if (loc) {
					double lon_deg = 0.0;
					double lat_deg = 0.0;
					loc->QueryDoubleAttribute("lon_deg", &lon_deg);
					loc->QueryDoubleAttribute("lat_deg", &lat_deg);
					initSetting.gaussianHump.lon_deg = lon_deg;
					initSetting.gaussianHump.lat_deg = lat_deg;
				}

				TiXmlElement* sz = elem->FirstChildElement("size");
				if (sz) {
					float height = 0.0f;
					float diameter = 0.0f;
					sz->QueryFloatAttribute("height", &height);
					sz->QueryFloatAttribute("diameter", &diameter);
					initSetting.gaussianHump.height_m = height;
					initSetting.gaussianHump.diameter_m = diameter;
				}
			}
			// okada fault list
			else if(elemName == "okada")
			{
				bool enabled = false;
				elem->QueryBoolAttribute("enabled", &enabled);
				initSetting.okada_enabled = enabled;

				if (!enabled) {
					initSetting.okada_faults.clear();
				}
			}
			else if(elemName == "fault")
			{
				OkadaSetting fault;
				fault.enabled = true;

				TiXmlElement* loc = elem->FirstChildElement("location");
				if (loc) {
					loc->QueryDoubleAttribute("lon_deg", &fault.lon_deg);
					loc->QueryDoubleAttribute("lat_deg", &fault.lat_deg);
				}

				TiXmlElement* param = elem->FirstChildElement("param");
				if (param) {
					param->QueryFloatAttribute("strike_deg", &fault.strike_deg);
					param->QueryFloatAttribute("dip_deg", &fault.dip_deg);
					param->QueryFloatAttribute("rake_deg", &fault.rake_deg);
					param->QueryFloatAttribute("length_m", &fault.length_m);
					param->QueryFloatAttribute("width_m", &fault.width_m);
					param->QueryFloatAttribute("depth_m", &fault.depth_m);
					param->QueryFloatAttribute("slip_m", &fault.slip_m);
				}

				initSetting.okada_faults.push_back(fault);
			}
			else if(elemName == "solitaryWave")
			{
				
				static int counterOfSolitons = 0;

				if (counterOfSolitons <= initSetting.MAX_NUM_SOLITARY){
					float tempFloat[5];
					int status;
					elem->QueryFloatAttribute("H", &tempFloat[0]);
					elem->QueryFloatAttribute("theta", &tempFloat[1]);
					elem->QueryFloatAttribute("xc", &tempFloat[2]);
					elem->QueryFloatAttribute("yc", &tempFloat[3]);
					status = elem->QueryFloatAttribute("length", &tempFloat[4]);
					if (status == TIXML_NO_ATTRIBUTE){
						tempFloat[4] = 1e30f; // a very large float! TODO: set this number to a reasonably large float.
					}

					initSetting.solitons[counterOfSolitons] = Soliton (tempFloat[0], PI/180.0f * tempFloat[1], tempFloat[2], tempFloat[3], tempFloat[4]);
					++counterOfSolitons;
				}
				initSetting.countOfSolitons = counterOfSolitons;
			}
			else if(elemName == "westBoundary")
			{
				std::string temp;
				elem->QueryStringAttribute("type", &temp);
				initSetting.westBoundary.type = temp;


				float tempFloat;
				elem->QueryFloatAttribute("seaLevel", &tempFloat);
				initSetting.westBoundary.waterLevel = tempFloat;
				elem->QueryFloatAttribute("widthNum", &tempFloat);
				initSetting.westBoundary.width = tempFloat;


				if (initSetting.westBoundary.type == "SineWave") 
				{
					elem->FirstChildElement("sineWave")->QueryFloatAttribute("amplitude", &tempFloat);
					initSetting.westBoundary.sineWaveSetting.amplitude = tempFloat;
					elem->FirstChildElement("sineWave")->QueryFloatAttribute("period", &tempFloat);
					initSetting.westBoundary.sineWaveSetting.period = tempFloat;
					elem->FirstChildElement("sineWave")->QueryFloatAttribute("theta", &tempFloat);
					initSetting.westBoundary.sineWaveSetting.theta = PI/180.0 * tempFloat;
				} else if (initSetting.westBoundary.type == "IrregularWaves") {
					std::string tempString = elem->FirstChildElement("filePath")->FirstChild()->ToText()->Value();
					const char *pp;
					pp =  tempString.c_str();
					if (PathIsRelative(pp)){
						initSetting.westIrrWaveFileName = extractPath(initSetting.initCMLName) + "/" + tempString;
					} else {
						initSetting.westIrrWaveFileName = tempString;
					}
				} else if (initSetting.westBoundary.type == "UniformTimeSeries") {
					std::string tempString = elem->FirstChildElement("filePath")->FirstChild()->ToText()->Value();
					const char *pp;
					pp =  tempString.c_str();
					if (PathIsRelative(pp)){
						initSetting.westBoundary.uniformTimeSeries.fileName = extractPath(initSetting.initCMLName) + "/" + tempString;
					} else {
						initSetting.westBoundary.uniformTimeSeries.fileName = tempString;
					}
				}

				initSetting.westBoundary.hasChanged = true;

			}
			else if(elemName == "eastBoundary")
			{
				std::string temp;
				elem->QueryStringAttribute("type", &temp);
				initSetting.eastBoundary.type = temp;

				float tempFloat;
				elem->QueryFloatAttribute("seaLevel", &tempFloat);
				initSetting.eastBoundary.waterLevel = tempFloat;
				elem->QueryFloatAttribute("widthNum", &tempFloat);
				initSetting.eastBoundary.width = tempFloat;

				if (initSetting.eastBoundary.type == "SineWave") 
				{
					elem->FirstChildElement("sineWave")->QueryFloatAttribute("amplitude", &tempFloat);
					initSetting.eastBoundary.sineWaveSetting.amplitude = tempFloat;
					elem->FirstChildElement("sineWave")->QueryFloatAttribute("period", &tempFloat);
					initSetting.eastBoundary.sineWaveSetting.period = tempFloat;
					elem->FirstChildElement("sineWave")->QueryFloatAttribute("theta", &tempFloat);
					initSetting.eastBoundary.sineWaveSetting.theta = PI/180.0 * tempFloat;
				} else if (initSetting.eastBoundary.type == "IrregularWaves") {
					std::string tempString = elem->FirstChildElement("filePath")->FirstChild()->ToText()->Value();
					const char *pp;
					pp =  tempString.c_str();
					if (PathIsRelative(pp)){
						initSetting.eastIrrWaveFileName = extractPath(initSetting.initCMLName) + "/" + tempString;
					} else {
						initSetting.eastIrrWaveFileName = tempString;
					}
				} else if (initSetting.eastBoundary.type == "UniformTimeSeries") {
					std::string tempString = elem->FirstChildElement("filePath")->FirstChild()->ToText()->Value();
					const char *pp;
					pp =  tempString.c_str();
					if (PathIsRelative(pp)){
						initSetting.eastBoundary.uniformTimeSeries.fileName = extractPath(initSetting.initCMLName) + "/" + tempString;
					} else {
						initSetting.eastBoundary.uniformTimeSeries.fileName = tempString;
					}
				}

				initSetting.eastBoundary.hasChanged = true;
			}
			else if(elemName == "northBoundary")
			{
				std::string temp;
				elem->QueryStringAttribute("type", &temp);
				initSetting.northBoundary.type = temp;
				
				float tempFloat;
				elem->QueryFloatAttribute("seaLevel", &tempFloat);
				initSetting.northBoundary.waterLevel = tempFloat;
				elem->QueryFloatAttribute("widthNum", &tempFloat);
				initSetting.northBoundary.width = tempFloat;

				if (initSetting.northBoundary.type == "SineWave") 
				{
					elem->FirstChildElement("sineWave")->QueryFloatAttribute("amplitude", &tempFloat);
					initSetting.northBoundary.sineWaveSetting.amplitude = tempFloat;
					elem->FirstChildElement("sineWave")->QueryFloatAttribute("period", &tempFloat);
					initSetting.northBoundary.sineWaveSetting.period = tempFloat;
					elem->FirstChildElement("sineWave")->QueryFloatAttribute("theta", &tempFloat);
					initSetting.northBoundary.sineWaveSetting.theta = PI/180.0 * tempFloat;
				} else if (initSetting.northBoundary.type == "IrregularWaves") {
					std::string tempString = elem->FirstChildElement("filePath")->FirstChild()->ToText()->Value();
					const char *pp;
					pp =  tempString.c_str();
					if (PathIsRelative(pp)){
						initSetting.northIrrWaveFileName = extractPath(initSetting.initCMLName) + "/" + tempString;
					} else {
						initSetting.northIrrWaveFileName = tempString;
					}
				} else if (initSetting.northBoundary.type == "UniformTimeSeries") {
					std::string tempString = elem->FirstChildElement("filePath")->FirstChild()->ToText()->Value();
					const char *pp;
					pp =  tempString.c_str();
					if (PathIsRelative(pp)){
						initSetting.northBoundary.uniformTimeSeries.fileName = extractPath(initSetting.initCMLName) + "/" + tempString;
					} else {
						initSetting.northBoundary.uniformTimeSeries.fileName = tempString;
					}
				}

				initSetting.northBoundary.hasChanged = true;
			}
			else if(elemName == "southBoundary")
			{
				std::string temp;
				elem->QueryStringAttribute("type", &temp);
				initSetting.southBoundary.type = temp;
				float tempFloat;
				elem->QueryFloatAttribute("seaLevel", &tempFloat);
				initSetting.southBoundary.waterLevel = tempFloat;
				elem->QueryFloatAttribute("widthNum", &tempFloat);
				initSetting.southBoundary.width = tempFloat;

				if (initSetting.southBoundary.type == "SineWave") 
				{
					elem->FirstChildElement("sineWave")->QueryFloatAttribute("amplitude", &tempFloat);
					initSetting.southBoundary.sineWaveSetting.amplitude = tempFloat;
					elem->FirstChildElement("sineWave")->QueryFloatAttribute("period", &tempFloat);
					initSetting.southBoundary.sineWaveSetting.period = tempFloat;
					elem->FirstChildElement("sineWave")->QueryFloatAttribute("theta", &tempFloat);
					initSetting.southBoundary.sineWaveSetting.theta = PI/180.0 * tempFloat;
				} else if (initSetting.southBoundary.type == "IrregularWaves") {
					std::string tempString = elem->FirstChildElement("filePath")->FirstChild()->ToText()->Value();
					const char *pp;
					pp =  tempString.c_str();
					if (PathIsRelative(pp)){
						initSetting.southIrrWaveFileName = extractPath(initSetting.initCMLName) + "/" + tempString;
					} else {
						initSetting.southIrrWaveFileName = tempString;
					}
				} else if (initSetting.southBoundary.type == "UniformTimeSeries") {
					std::string tempString = elem->FirstChildElement("filePath")->FirstChild()->ToText()->Value();
					const char *pp;
					pp =  tempString.c_str();
					if (PathIsRelative(pp)){
						initSetting.southBoundary.uniformTimeSeries.fileName = extractPath(initSetting.initCMLName) + "/" + tempString;
					} else {
						initSetting.southBoundary.uniformTimeSeries.fileName = tempString;
					}
				}

				initSetting.southBoundary.hasChanged = true;
			}
			else if(elemName == "logData")
			{
				bool doLog;
				elem->QueryBoolAttribute("doLog", &doLog);
				initSetting.doLog = doLog;

				int logStep;
				elem->QueryIntAttribute("logStep", &logStep);
				initSetting.logStep = logStep;
				int rangeCounter = 0;
				int gaugeCounter = 0;

				for(TiXmlElement* elem2 = elem->FirstChildElement(); elem2 != NULL; elem2 = elem2->NextSiblingElement()){
					std::string elem2Name = elem2->Value() ;
					
					if(elem2Name == "logPath"){
					//initSetting.logPath = elem->FirstChildElement("logPath")->FirstChild()->ToText()->Value();
						TiXmlNode* tempChild = elem2->FirstChild();
						std::string tempString = tempChild? tempChild->ToText()->Value() : "";
                        if (tempString.empty() || tempString == "." || tempString == "./" || tempString == ".\\")
                            tempString = "output";
						const char *pp;
						pp =  tempString.c_str();
						if (PathIsRelative(pp)){
							initSetting.logPath = extractPath(initSetting.initCMLName) + "/" + tempString;
						} else {
							initSetting.logPath = tempString;
						}
					}
					if (elem2Name == "timeAxis") {
						std::string filename = "";
						elem2->QueryStringAttribute("filename", &filename);
						initSetting.timeAxisFilename = filename;
					}
					else if (elem2Name == "range"){
						int x1,y1,x2,y2;
						std::string filename = "";
						elem2->QueryStringAttribute("filename", &filename);

						elem2->FirstChildElement("bottomLeft")->QueryIntAttribute("x", &x1);
						elem2->FirstChildElement("bottomLeft")->QueryIntAttribute("y", &y1);
						elem2->FirstChildElement("topRight")->QueryIntAttribute("x", &x2);
						elem2->FirstChildElement("topRight")->QueryIntAttribute("y", &y2);
						
						initSetting.logRange[rangeCounter] = Range(filename, Point(x1,y1),Point(x2,y2));
						++rangeCounter;
					}
					else if (elem2Name == "fullDomain"){
						bool doFull = false;
						std::string filename = "full_domain";

						elem2->QueryBoolAttribute("doLog", &doFull);
						elem2->QueryStringAttribute("filename", &filename);

						if (doFull){
							const int nx = initSetting.nx;
							const int ny = initSetting.ny;

							initSetting.logRange[rangeCounter] = Range(filename, Point(2,2), Point(nx + 1, ny + 1));
                            initSetting.logRange[rangeCounter].fullDomain = true;

							++rangeCounter;
						}

					}


					// else if (elem2Name == "gauges"){
					// 	std::string data;
					// 	std::string filename = "";
					// 	elem2->QueryStringAttribute("filename", &filename);
					// 	initSetting.gaugesFilename = filename;
					// 	data = elem2->FirstChild()->ToText()->Value();
					// 	std::stringstream ss(data);
					// 	char comma;
					// 	int x,y;
					// 	while (ss){
					// 		ss >> x >> comma >> y >> comma;
					// 		initSetting.logGauges[gaugeCounter] = Point(x,y);
					// 		++gaugeCounter;
					// 	}
					// }
					else if (elem2Name == "gauges"){ // jewon log
						std::string data;
						std::string filename = "";
						std::string type = "xy";

						elem2->QueryStringAttribute("filename", &filename);
						elem2->QueryStringAttribute("type", &type);

						initSetting.gaugesFilename = filename;
						initSetting.gaugesAreGeo = (type == "latlon");

						// TiXmlNode* textNode = elem2->FirstChild();
						// data = textNode ? textNode->ToText()->Value() : "";

						std::ostringstream oss; // jewon log
						for (TiXmlNode* node = elem2->FirstChild(); node != NULL; node = node->NextSibling()) {
							if (node->Type() == TiXmlNode::TINYXML_TEXT) {
								TiXmlText* txt = node->ToText();
								if (txt && txt->Value()) {
									oss << txt->Value() << " ";
								}
							}
						}
						data = oss.str(); // jewon log

						std::stringstream ss(data);
						char comma;

						if (initSetting.gaugesAreGeo) {
							double lat_deg, lon_deg;
							while (ss >> lat_deg >> comma >> lon_deg) {
								initSetting.logGaugeLonLat[gaugeCounter] = GeoPoint(lon_deg, lat_deg);
								++gaugeCounter;
								if (ss.peek() == ',') ss.get();
								if (gaugeCounter >= InitSetting::MAX_NUM_GAUGE) break;
							}
						}
						else {
							int x, y;
							while (ss >> x >> comma >> y) {
								initSetting.logGauges[gaugeCounter] = Point(x, y);
								++gaugeCounter;
								if (ss.peek() == ',') ss.get();
								if (gaugeCounter >= InitSetting::MAX_NUM_GAUGE) break;
							}
						}
					}
				}
				initSetting.countOfRanges = rangeCounter;
				initSetting.countOfGauges = gaugeCounter;

			}
			else if(elemName == "graphics")
			{
				readGraphicsInput_helper(elem);
			}
		}
		
		setInitialCamera();
		return 0;
	}
	else
	{
		//MessageBox(0, doc.ErrorDesc(), "CML input file not found!", MB_OK);
        StartupProgress::finish(initSetting.initCMLName, false, initSetting.debugEnabled, initSetting.logPath);
		MessageBox(0, doc.ErrorDesc(), "CML input error!", MB_OK);
		return browseInputCML();
	}

}



void readGraphicsInput_helper(TiXmlElement* root){

	for(TiXmlElement* elem = root->FirstChildElement(); elem != NULL; elem = elem->NextSiblingElement())
	{
		std::string elemName = elem->Value();
		if(elemName == "grid")
		{
			float gridScale;
			bool gridOn;
			elem->QueryBoolAttribute("show", &gridOn);
			elem->QueryFloatAttribute("scale", &gridScale);

			initSetting.graphics.gridOn = gridOn;
			initSetting.graphics.gridScale = gridScale;
		}
		if (elemName == "window")
		{
			bool maximized;
			elem->QueryBoolAttribute("maximized", &maximized);

			initSetting.graphics.maximized = maximized;
		}
		else if(elemName == "surfaceShading")
		{
			int type = initSetting.graphics.surfaceShading.type;
			elem->QueryIntAttribute("type", &type);
			initSetting.graphics.surfaceShading.type = NormalizeSurfaceShading(type);
            float transparency = initSetting.graphics.surfaceShading.transparency;
            elem->QueryFloatAttribute("transparency", &transparency);
            initSetting.graphics.surfaceShading.transparency = ClampWaterTransparency(transparency);
			for(TiXmlElement* elem2 = elem->FirstChildElement(); elem2 != NULL; elem2 = elem2->NextSiblingElement()){
				std::string elem2Name = elem2->Value() ;
				if(elem2Name == "colormap"){
					float colormapMin = initSetting.graphics.surfaceShading.colormapMin;
					float colormapMax = initSetting.graphics.surfaceShading.colormapMax;
					bool autoColormap = initSetting.graphics.surfaceShading.autoColormap;

					elem2->QueryBoolAttribute("auto", &autoColormap);
					initSetting.graphics.surfaceShading.autoColormap = autoColormap;

					elem2->QueryFloatAttribute("min", &colormapMin);
					initSetting.graphics.surfaceShading.colormapMin = colormapMin;						

					elem2->QueryFloatAttribute("max", &colormapMax);
					initSetting.graphics.surfaceShading.colormapMax = colormapMax;						
				} else if (elem2Name == "shadingVariable"){
					int value = 0;

					elem2->QueryIntAttribute("value", &value);
					initSetting.graphics.surfaceShading.shadingVariable = value;
				}
				else if (elem2Name == "drylandDepthOfInundation"){
					
					bool autoInudationDepth = true;
					elem2->QueryBoolAttribute("auto", &autoInudationDepth);
					initSetting.graphics.surfaceShading.autoInundationDepth = autoInudationDepth;

					bool showInundatedArea = false;
					elem2->QueryBoolAttribute("show", &showInundatedArea);
					initSetting.graphics.surfaceShading.showInundatedArea = showInundatedArea;

					float value = initSetting.graphics.surfaceShading.drylandDepthOfInundation;
					float maxInundation = initSetting.graphics.surfaceShading.maxInundation;

					elem2->QueryFloatAttribute("value", &value);
					initSetting.graphics.surfaceShading.drylandDepthOfInundation = value;

					elem2->QueryFloatAttribute("max", &maxInundation);
					initSetting.graphics.surfaceShading.maxInundation = maxInundation;
				}
			}
		}
		else if(elemName == "terrainTexture")
		{
			int type = initSetting.graphics.terrainTexture.type;
			elem->QueryIntAttribute("type", &type);
			initSetting.graphics.terrainTexture.type = NormalizeTerrainTexture(type);
			for(TiXmlElement* elem2 = elem->FirstChildElement(); elem2 != NULL; elem2 = elem2->NextSiblingElement()){
				std::string elem2Name = elem2->Value() ;
				if(elem2Name == "colormap"){
					float colormapMin = -1.0f;
					float colormapMax = +1.0f;
					bool autoColormap = true;

					elem2->QueryBoolAttribute("auto", &autoColormap);
					initSetting.graphics.terrainTexture.autoColormap = autoColormap;

					elem2->QueryFloatAttribute("min", &colormapMin);
					initSetting.graphics.terrainTexture.colormapMin = colormapMin;	
					elem2->QueryFloatAttribute("max", &colormapMax);
					initSetting.graphics.terrainTexture.colormapMax = colormapMax;
				}
			}
		}
		else if(elemName == "skybox")
		{
			int type;
			elem->QueryIntAttribute("type", &type);
			initSetting.graphics.skyboxType = type;				
		}
		else if(elemName == "lighting")
		{
			float ambientLight = 1.0f;
			elem->QueryFloatAttribute("ambient", &ambientLight);
			initSetting.graphics.lighting.ambientLight = ambientLight;	

			float sun_altitude = 45.0f;
			elem->QueryFloatAttribute("sunAltitude", &sun_altitude);
			initSetting.graphics.lighting.sun_altitude = sun_altitude;

			float sun_azimuth = 30.0f;
			elem->QueryFloatAttribute("sunAzimuth", &sun_azimuth);
			initSetting.graphics.lighting.sun_azimuth = sun_azimuth;	
		}
		else if(elemName == "vertical")
		{
			float scale;
			elem->QueryFloatAttribute("scale", &scale);
			initSetting.graphics.verticalScale = scale;				
		}
		else if(elemName == "fresnel")
		{
			float fresnelCoef, refractive_index, att_1, att_2;
			elem->QueryFloatAttribute("coef", &fresnelCoef);
			elem->QueryFloatAttribute("refractive_index", &refractive_index);
			elem->QueryFloatAttribute("attenuation_1", &att_1);
			elem->QueryFloatAttribute("attenuation_2", &att_2);
			initSetting.graphics.fresnelCoef = fresnelCoef;
			initSetting.graphics.refractive_index = refractive_index;
			initSetting.graphics.att_1 = att_1;
			initSetting.graphics.att_2 = att_2;
		}
		else if(elemName == "camera")
		{
			bool autoCam;
			elem->QueryBoolAttribute("auto", &autoCam);
			initSetting.graphics.autoCam = autoCam;
			if(!autoCam)
			{ 
				float fov, x, y, z, pitch, yaw;
				elem->QueryFloatAttribute("FOV", &fov);
				elem->QueryFloatAttribute("x", &x);
				elem->QueryFloatAttribute("y", &y);
				elem->QueryFloatAttribute("z", &z);
				elem->QueryFloatAttribute("pitch", &pitch);
				elem->QueryFloatAttribute("yaw", &yaw);

				initSetting.graphics.camera.fov = fov;
				initSetting.graphics.camera.x = x;
				initSetting.graphics.camera.y = y;
				initSetting.graphics.camera.z = z;
				initSetting.graphics.camera.pitch = pitch;
				initSetting.graphics.camera.yaw = yaw;
			}
		}
	}

}
//********
bool readGraphicsInput()
{
	TiXmlDocument doc((initSetting.exePath + "/graphics/graphics.init").c_str());
	bool loadOkay = doc.LoadFile();
	if (loadOkay)
	{
		TiXmlElement* root = doc.FirstChildElement();
		if(root == NULL)
		{	
			doc.Clear();
            StartupProgress::finish(initSetting.initCMLName, false, initSetting.debugEnabled, initSetting.logPath);
			MessageBox(0, "Invalid graphics.init file!", "Error!", MB_OK);
			return 1;
		}
		readGraphicsInput_helper(root);

		// Preserve automatic terrain limits; surface limits use the configured values.
		initSetting.graphics.terrainTexture.autoColormap = true;
		return 0;
	}else{
        StartupProgress::finish(initSetting.initCMLName, false, initSetting.debugEnabled, initSetting.logPath);
		MessageBox(0, doc.ErrorDesc(), "Error!", MB_OK);
        return true;
	}
}


//********

int initializeSetting()
{

	initSetting.exePath = ExePath();
	std::fstream fileIn ((initSetting.exePath + "/setting.init").c_str());
	std::string line;
	std::getline(fileIn, line);
	initSetting.initCMLName = line; 
	
	if(line == ""){
		return browseInputCML();
	}


	return readInputCML();
}

int main()
{

    try {
        const int result = real_main();
        if (StartupProgress::active()) StartupProgress::finish(initSetting.initCMLName, false, initSetting.debugEnabled, initSetting.logPath);
        return result;
    } catch (std::exception &e) {
        StartupProgress::finish(initSetting.initCMLName, false, initSetting.debugEnabled, initSetting.logPath);
        MessageBox(0, e.what(), "Error", MB_ICONEXCLAMATION | MB_OK);
    } catch (...) {
        StartupProgress::finish(initSetting.initCMLName, false, initSetting.debugEnabled, initSetting.logPath);
        MessageBox(0, "Unknown exception", "Error", MB_ICONEXCLAMATION | MB_OK);
    }

    return 1;
}

int CALLBACK WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
    try {
        const int result = initializeSetting();
        if (!result) return main();
        StartupProgress::finish(initSetting.initCMLName, false, initSetting.debugEnabled, initSetting.logPath);
    } catch (const std::exception& e) {
        StartupProgress::finish(initSetting.initCMLName, false, initSetting.debugEnabled, initSetting.logPath);
        MessageBoxA(nullptr, e.what(), "Initialization error", MB_ICONEXCLAMATION | MB_OK);
    } catch (...) {
        StartupProgress::finish(initSetting.initCMLName, false, initSetting.debugEnabled, initSetting.logPath);
        MessageBoxA(nullptr, "Unknown initialization error", "Error", MB_ICONEXCLAMATION | MB_OK);
    }
    return 1;
}

