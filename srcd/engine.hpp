/*
 * FILE:
 *   engine.hpp
 *
 * PURPOSE:
 *   "Engine" class for Celeris. Manages all the
 *   Direct3D objects and contains top-level rendering routines.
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

#ifndef ENGINE_HPP
#define ENGINE_HPP

#include "settings.hpp"
#include <utility>

#include "coercri/dx11/core/com_ptr_wrapper.hpp"

#include <d3d11.h>
#ifdef max
#undef max
#endif
#ifdef min
#undef min
#endif



class ShallowWaterEngine {
public:

    ShallowWaterEngine(ID3D11Device *device_, ID3D11DeviceContext *context_);

    void newTerrainSettings();  // call if any terrain settings change.
    void remesh(ResetType rt);   // call if mesh size changes.

	void dumpBathymetryToFile(); // writes bathymetry to file.
	void dumpInundationToFile(ID3D11DeviceContext *context, ID3D11Texture2D *tex); // writes inundation to file.
    void dumpMaxWaveToFile(); // jewon

	// call following camera move or window resize
	bool projectSeaLevel(double x, double y, float& px, float& py) const;
    void moveCamera(float cam_x, float cam_y, float cam_z, float yaw, float pitch, int vp_width, int vp_height, bool fixedView = false);
    void getFixedViewCamera(float& x, float& y, float& z, float& yaw, float& pitch, int vw, int vh) const;
    float cameraGroundClearance() const;

    // update the water
    void timestep();

	// Deals with stuff that happens after a timestep, but needs to while software is on pause.
	void afterTimestep();

    // set timestep to the given dt (multiplied by time_acceleration),
    // or to safety_factor * CFL-timestep,
    // whichever is smaller.
    void resetTimestep(float dt, float elapsed_time);

    float getTotalTime() const { return total_time; }

    // render a frame to the given render target
    void render(ID3D11RenderTargetView *rtv);
    // Render the complete physical grid north-up, without changing the camera.
    void renderDomain(ID3D11RenderTargetView* rtv, int mapWidth, int mapHeight, int xOffset);
    // Shared destination for manual JPEG capture and video recording.
    static std::string captureOutputDirectory();
    // Save a viewport-sized crop of an already rendered target as a JPEG.
    std::string saveCaptureJpeg(ID3D11RenderTargetView* rtv, UINT width, UINT height, bool domain) const;

    // Borrow the exact shader-resource views used by the map renderer.
    const ID3D11ShaderResourceView* surfaceColormapView() const { return m_psColormapTextureView.get(); }
    const ID3D11ShaderResourceView* terrainColormapView() const { return m_psGrassTextureView.get(); }


    // mouse picking
    bool mousePick(int mouse_x, int mouse_y,
                   float &world_x, float &world_y, float &world_z, float &depth, float &u, float &v, float &bed);
    bool addGaugeAtPixel(int mouse_x, int mouse_y);

    // get water height (h + B) at the given point
    float getWaterHeight(float world_x, float world_y);

	void createBoundaryShaders();
	void createBoundaryShadersInit();


private:
    void createShadersAndInputLayout();

    void createMeshBuffers();
    void createSimBuffers();
	void addSolitaryWave();

	void westUniformTimeSeries(float & temp_eta, float & temp_hu, float & temp_hv, float total_time);
	void eastUniformTimeSeries(float & temp_eta, float & temp_hu, float & temp_hv, float total_time);
	void southUniformTimeSeries(float & temp_eta, float & temp_hu, float & temp_hv, float total_time);
	void northUniformTimeSeries(float & temp_eta, float & temp_hu, float & temp_hv, float total_time);

	void westIrregularBoundary();
	void eastIrregularBoundary();
	void southIrregularBoundary();
	void northIrregularBoundary();

    void createTerrainTexture();
    void fillTerrainTexture();
    void fillTerrainTextureLite();
    void prepareFaultMaps();
    void applyDueRuptures(double time, int stateIndex);
    void uploadRuptureTerrain();
    void updatePeak(int stateIndex, bool resetDepth = false);
    void refreshStateWetDryMask(int stateIndex);
    void swapStateWithFluxScratch(int stateIndex);
    ID3D11Texture2D* peakStagingFor(ID3D11Texture2D* source);
    Coercri::ComPtrWrapper<ID3D11VertexShader> peakVertex;
    Coercri::ComPtrWrapper<ID3D11PixelShader> peakPixel, peakResetDepthPixel, stateWetDryMaskPixel;
    std::vector<std::pair<double,std::string>> ruptureMaps;
    size_t nextRupture = 0;
    int ruptureEulerSteps = 0;
    Coercri::ComPtrWrapper<ID3D11VertexShader> faultVertex;
    Coercri::ComPtrWrapper<ID3D11PixelShader> faultApply;
    void createSimTextures(ResetType reset_type);
    void dumpInitialEtaToFile(const float* ic, int nx, int ny); // jewon log
	void createTridiagonalCoefTextures();
    void createConstantBuffers();
	std::string ShallowWaterEngine::generateSpectrumWaves(IrregularWaveSpectrumSetting inSpectrum, std::string boundarySide);
	void fillIrregularWavesDataConstantBuffer(std::string boundarySide);
	void fillUniformTimeSeriesMainMemoryBuffer();
    void fillConstantBuffers();
    void fillGraphicsConstantBuffer(ID3D11Buffer* buffer, bool domainCapture);
    void renderScene(ID3D11RenderTargetView* rtv, ID3D11Buffer* graphicsBuffer,
                     int mapWidth, int mapHeight, int xOffset, bool drawBackground);
    void createDepthStencil(int w, int h);
    void createWaterRenderStates();
    void loadGraphics();
	void loadColormap(int shading);
	void loadTerrainShading(int shading);
	void loadTerrainGrid(int shading);

    void loadSkybox(int skybox_type);

    void recordGaugeSnapshot(ID3D11Texture2D* state, float time, int step);
	void shiftTerrainSlider(float shift_up);

	int  st_getCountOfMatrices(int n);

	void setMinMaxSetting();

private:
    ID3D11Device *device;
    ID3D11DeviceContext *context;

    // vertex & pixel shaders
    Coercri::ComPtrWrapper<ID3D11VertexShader> m_psTerrainVertexShader, m_psWaterVertexShader;
    Coercri::ComPtrWrapper<ID3D11PixelShader> m_psTerrainPixelShader, m_psWaterPixelShader;
    Coercri::ComPtrWrapper<ID3D11VertexShader> m_psSimVertexShader;
    Coercri::ComPtrWrapper<ID3D11PixelShader> m_psSimPixelShader[3], m_psGetStatsPixelShader;
    Coercri::ComPtrWrapper<ID3D11PixelShader> st_psCopyFromXxandXyPixelShader, st_psCyclicReduceDx_PixelShader, st_psCyclicSubstituteXx_PixelShader;
	Coercri::ComPtrWrapper<ID3D11PixelShader> st_psCyclicReduceDy_PixelShader, st_psCyclicSubstituteXy_PixelShader;
	Coercri::ComPtrWrapper<ID3D11PixelShader> m_psLaxWendroffPixelShader;
    Coercri::ComPtrWrapper<ID3D11PixelShader> m_psBoundaryPixelShader[4];
	Coercri::ComPtrWrapper<ID3D11PixelShader> m_psAddSolitaryWaveShader;
	Coercri::ComPtrWrapper<ID3D11PixelShader> m_psColumnSumReduceShader, m_psRowSumReduceShader;

    // input layouts
    Coercri::ComPtrWrapper<ID3D11InputLayout> m_psInputLayout, m_psSimInputLayout;

    // vertex and index buffers (for the triangle meshes).
    // can be used for both terrain & water.
    Coercri::ComPtrWrapper<ID3D11Buffer> m_psMeshVertexBuffer;
    Coercri::ComPtrWrapper<ID3D11Buffer> m_psMeshIndexBuffer;

    // vertex buffers for the simulation render-to-texture.
    // (one for each pass.)
    // TODO: Might be better to have one large vertex buffer, with offsets,
    // rather than lots of little ones like this.
    Coercri::ComPtrWrapper<ID3D11Buffer> m_psSimVertexBuffer11, m_psSimVertexBuffer10, m_psSimVertexBuffer00;
    Coercri::ComPtrWrapper<ID3D11Buffer> m_psGetStatsVertexBuffer;
    Coercri::ComPtrWrapper<ID3D11Buffer> m_psBoundaryVertexBuffer[4];
	enum{
		ST_MAX_CR_MATRIX_NUM_X=15, // this is equal to log(MAX_X_GRID)/log(2)
		ST_MAX_CR_MATRIX_NUM_Y=15 // this is equal to log(MAX_Y_GRID)/log(2)
	};
	Coercri::ComPtrWrapper<ID3D11Buffer> st_psCyclicReductionX_VertexBuffer[ST_MAX_CR_MATRIX_NUM_X];
	Coercri::ComPtrWrapper<ID3D11Buffer> st_psCyclicReductionY_VertexBuffer[ST_MAX_CR_MATRIX_NUM_Y];

    // constant buffers
    Coercri::ComPtrWrapper<ID3D11Buffer> m_psConstantBuffer, m_psSimConstantBuffer,
										 m_psBoundaryConstantBuffer, m_psTimeIntegrationConstantBuffer,
										 m_psIrregularWavesDataConstantBuffer, m_psIrregularWavesColumnRowConstBuffer,
										 m_psSolitaryWaveConstantBuffer;

    // textures:
    //  -- terrain (contains B, dB/dx, dB/dy)
    //  -- bottom (contains BY, BX, BA; used for simulation)
    //  -- metric (contains coslat, seclat, tanlat, coriolis); separate from SimTextureSlot
    Coercri::ComPtrWrapper<ID3D11Texture2D> m_psTerrainTexture;
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> m_psTerrainTextureView;
    Coercri::ComPtrWrapper<ID3D11Texture2D> m_psBottomTexture;
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> m_psBottomTextureView;
    Coercri::ComPtrWrapper<ID3D11Texture2D> m_psMetricTexture; // jewon
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> m_psMetricTextureView; // jewon
    Coercri::ComPtrWrapper<ID3D11Texture2D>        m_psApmTexture; // jewon txt
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> m_psApmTextureView; // jewon txt
    Coercri::ComPtrWrapper<ID3D11RenderTargetView>   m_psApmRenderTargetView; // jewon txt


    // Simulation texture slots (CPU resource arrays only; not HLSL registers).
    // State A/B ping-pong between (w, hu, hv, mask) and reconstructed
    // face depth H (hN, hE, hS, hW). State.a is an integer-valued FP32 mask:
    // -1 fully wet, 0 wet-side wet/dry front, 1 dry.
    // Peak slots and effective depths are RG32F; all others RGBA32F.
    enum SimTextureSlot : int {
        TEX_STATE_A = 0,
        TEX_STATE_B = 1,
        TEX_U       = 2,
        TEX_V       = 3,

        TEX_XFLUX   = 4,
        TEX_YFLUX   = 5,
        TEX_XFLUX_G = 6,
        TEX_YFLUX_G = 7,

        // RG32F peak history: (eta_max, h_max), ping-pong.
        TEX_PEAK_A  = 8,
        TEX_PEAK_B  = 9,

        // Predictor input state and rotating derivative history.
        TEX_CURRENT_STATE   = 10, // Corrector only.
        TEX_GRAD_OLD        = 11,
        TEX_GRAD_OLD_OLD    = 12,
        TEX_GRAD_SCRATCH    = 13,
        TEX_GRAD_PREDICTED  = 14, // Corrector only.

        // F/G star history (F*, G*, unused, time). BSNQ only.
        TEX_FG_OLD          = 15,
        TEX_FG_OLD_OLD      = 16,
        TEX_FG_SCRATCH      = 17,
        TEX_FG_PREDICTED    = 18, // BSNQ + corrector only.

        TEX_RESERVED        = 19, // Not allocated.

        TEX_EFFECTIVE_DEPTH = 20, // RG32F: (hx, hy)
        NUM_OF_TEXTURES     = 21  // Slot count; 14-16 NLSW / 17-20 BSNQ allocated.
    };

    // Preserve the existing two-slot state cycle without hard-coded indices.
    static constexpr int otherStateSlot(int activeSlot) {
        return TEX_STATE_A + TEX_STATE_B - activeSlot;
    }

#define MAX_NUM_OF_IRREGULAR_WAVES 1000

    int peak_index = TEX_PEAK_A;
    int peak_scratch_index = TEX_PEAK_B;

	Coercri::ComPtrWrapper<ID3D11Texture2D> m_psSimTexture[NUM_OF_TEXTURES], m_psGetStatsTexture;
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> m_psSimTextureView[NUM_OF_TEXTURES];
    Coercri::ComPtrWrapper<ID3D11RenderTargetView> m_psSimRenderTargetView[NUM_OF_TEXTURES], m_psGetStatsRenderTargetView;

	int sim_idx;
	bool bootstrap_needed;
	bool firstTimeStep;
	bool secondTimeStep;
	TimeIntegrationScheme timeScheme;

	int timestep_count;
	int correction_steps_count;

	float realworld_timestep;
	float myDelay;
	int old_index, old_old_index, scratch_index, predicted_index;

	int F_G_star_old_index, F_G_star_old_old_index, F_G_star_scratch_index, F_G_star_predicted_index;


    // tridiagonal textures:
	// ST_:For each level of reduction in Cyclic Reducation, one m_psTriDigTexture is used. 15 levels is too many! But let's stay on the safe side for now.

    Coercri::ComPtrWrapper<ID3D11Texture2D> st_psTriDigTexture_ABCx[ST_MAX_CR_MATRIX_NUM_X];
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> st_psTriDigTextureView_ABCx[ST_MAX_CR_MATRIX_NUM_X];
    Coercri::ComPtrWrapper<ID3D11RenderTargetView> st_psTriDigRenderTargetView_ABCx[ST_MAX_CR_MATRIX_NUM_X];

	Coercri::ComPtrWrapper<ID3D11Texture2D> st_psTriDigTexture_D1x[ST_MAX_CR_MATRIX_NUM_X]; //D1 is the right hand side of the tridiagonal equation. D1x is in x direction (corresponding to hu)
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> st_psTriDigTextureView_D1x[ST_MAX_CR_MATRIX_NUM_X];
    Coercri::ComPtrWrapper<ID3D11RenderTargetView> st_psTriDigRenderTargetView_D1x[ST_MAX_CR_MATRIX_NUM_X];

	Coercri::ComPtrWrapper<ID3D11Texture2D> st_psTriDigTexture_D1xCopy[ST_MAX_CR_MATRIX_NUM_X]; //D1 is the right hand side of the tridiagonal equation. D1x is in x direction (corresponding to hu)
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> st_psTriDigTextureView_D1xCopy[ST_MAX_CR_MATRIX_NUM_X];
    Coercri::ComPtrWrapper<ID3D11RenderTargetView> st_psTriDigRenderTargetView_D1xCopy[ST_MAX_CR_MATRIX_NUM_X];

	Coercri::ComPtrWrapper<ID3D11Texture2D> st_psTriDigTexture_ABCy[ST_MAX_CR_MATRIX_NUM_Y];
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> st_psTriDigTextureView_ABCy[ST_MAX_CR_MATRIX_NUM_Y];
    Coercri::ComPtrWrapper<ID3D11RenderTargetView> st_psTriDigRenderTargetView_ABCy[ST_MAX_CR_MATRIX_NUM_Y];

	Coercri::ComPtrWrapper<ID3D11Texture2D> st_psTriDigTexture_D1y[ST_MAX_CR_MATRIX_NUM_Y]; //D1 is the right hand side of the tridiagonal equation. D1x is in x direction (corresponding to hu)
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> st_psTriDigTextureView_D1y[ST_MAX_CR_MATRIX_NUM_Y];
    Coercri::ComPtrWrapper<ID3D11RenderTargetView> st_psTriDigRenderTargetView_D1y[ST_MAX_CR_MATRIX_NUM_Y];

	Coercri::ComPtrWrapper<ID3D11Texture2D> st_psTriDigTexture_D1yCopy[ST_MAX_CR_MATRIX_NUM_Y]; //D1 is the right hand side of the tridiagonal equation. D1x is in x direction (corresponding to hu)
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> st_psTriDigTextureView_D1yCopy[ST_MAX_CR_MATRIX_NUM_Y];
    Coercri::ComPtrWrapper<ID3D11RenderTargetView> st_psTriDigRenderTargetView_D1yCopy[ST_MAX_CR_MATRIX_NUM_Y];

	Coercri::ComPtrWrapper<ID3D11Texture2D> st_psRHSTexture;
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> st_psRHSTextureView;
    Coercri::ComPtrWrapper<ID3D11RenderTargetView> st_psRHSRenderTargetView;

    Coercri::ComPtrWrapper<ID3D11Texture2D> m_cursorStaging;
    // staging textures
    Coercri::ComPtrWrapper<ID3D11Texture2D> m_psFullSizeStagingTexture;
    Coercri::ComPtrWrapper<ID3D11Texture2D> m_psPeakStagingTexture; // RG32F, allocated on demand
	Coercri::ComPtrWrapper<ID3D11Texture2D> m_psGetStatsStagingTexture4, m_psGetStatsStagingTexture1;
	Coercri::ComPtrWrapper<ID3D11Texture2D> st_psStagingTextureX[ST_MAX_CR_MATRIX_NUM_X];
	Coercri::ComPtrWrapper<ID3D11Texture2D> st_psStagingTextureY[ST_MAX_CR_MATRIX_NUM_Y];

    // graphical textures
    Coercri::ComPtrWrapper<ID3D11Texture2D> m_psGrassTexture, m_psColormapTexture, m_psGridTexture ;
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> m_psGrassTextureView, m_psColormapTextureView, m_psGridTextureView;
    Coercri::ComPtrWrapper<ID3D11SamplerState> m_psLinearSamplerState;
    Coercri::ComPtrWrapper<ID3D11BlendState> m_psWaterBlendState;
    Coercri::ComPtrWrapper<ID3D11DepthStencilState> m_psBackgroundDepthState;

    // skybox
    Coercri::ComPtrWrapper<ID3D11ShaderResourceView> m_psSkyboxView;
    Coercri::ComPtrWrapper<ID3D11VertexShader> m_psSkyboxVertexShader;
    Coercri::ComPtrWrapper<ID3D11PixelShader> m_psSkyboxPixelShader;
    Coercri::ComPtrWrapper<ID3D11InputLayout> m_psSkyboxInputLayout;
    Coercri::ComPtrWrapper<ID3D11Buffer> m_psSkyboxVertexBuffer;

    // depth buffer stuff
    Coercri::ComPtrWrapper<ID3D11Texture2D> m_psDepthStencil;
    Coercri::ComPtrWrapper<ID3D11DepthStencilView> m_psDepthStencilView;

    // current timestep
    float current_timestep;
	float old_timestep;
	float old_old_timestep;
    void writeMaxWaveCheckpoint();
    bool haveMaxWave = false, maxWaveDirty = false;
    std::string maxWavePath, maxDepthPath;
    ULONGLONG lastMaxWaveSave = 0;
    Coercri::ComPtrWrapper<ID3D11Texture2D> m_gaugeStaging;
    float total_time;
    double matrixOutputTime = 0; // Accurate elapsed time for snapshot labels (solver clock unchanged).
	int myTimestep_count;

    // viewport/camera state
    int vp_width, vp_height;
    float pitch, yaw, camera_x, camera_y, camera_z;
    float xpersp, ypersp;  // perspective coefficients.

public:
	float near_plane_dist, far_plane_dist;
};

#endif

