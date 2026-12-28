This archive contains the source code for Celeris software.
Celeris is developed by Sasan Tavakkol, on top of a previous 
demo project developed by Stephen Thompson.
The Celeris project was advised by Patrick Lynett, PhD.
This readme file is written orginally by Stephen,
and edited later by Sasan.


Contacts for Sasan Tavakkol:
        tavakkol [at] usc [.] edu or sasantavakkol [at] yahoo [.] com
Contacts for Patrick Lynett:
        plynett [at] usc [.] edu
Contacts for Stephen Thompson:
        stephen [at] solarflare [.] org [.] uk


Building on Windows (x64 Release)
=================================

Install Visual Studio Build Tools with MSBuild, the MSVC v143 x64/x86 C++
build tools and a Windows SDK. An existing Visual Studio installation with
these components also works. The Visual Studio IDE and VS Code are optional.

Install the DirectX SDK (June 2010) and set DXSDK_DIR to its installation
directory. For double-click builds, set DXSDK_DIR as a user environment
variable so File Explorer can see it.

The repository includes the Boost 1.88.0 headers used by Celeris and
Coercri in library/boost, with their Boost Software License. These cover
smart pointers, noncopyable and Boost.Math lgamma, together with their
header dependencies. Boost.Math uses its header-only standalone mode.
A source ZIP or clone includes these files; no separate Boost installation,
BOOST_ROOT setting or Boost binary libraries are required.

In File Explorer, open the build folder and double-click build.cmd.
To keep build messages visible, run the same script in PowerShell from
the repository root:

    .\build\build.cmd

The imgui branch includes the Dear ImGui v1.91.9b core and Win32/DX11
backend sources in library/imgui, together with the upstream license.

The script compiles the sources in srcd/ and library/, writes intermediate
files to build/out/ and places Celeris.exe in the repository root.


Case inputs
===========

Open examples/toml/control.toml in the file dialog for a self-contained
64 x 64 synthetic test. It includes a flat geographic CBF, a Gaussian
source, two stations and an optional sample Okada fault. The values illustrate
the format. Keep the files together. Existing .cml cases still use TinyXML.
Application graphics defaults still come from graphics/graphics.init.

TOML cases use the vendored C++14 cpptoml v0.1.1 reader (MIT license in
library/cpptoml/LICENSE). No separate installation is needed. Use UTF-8.
The case title is the TOML filename without its final extension. An older
top-level name key is accepted and ignored.
Relative inputs start at the TOML file's directory. Relative outputs use
output.directory, which defaults to the TOML file's directory.
Output directories are created as needed. Use separate names for inputs
and outputs. New runs and resets reserve unused output names. If gauges_ts.csv
exists, the next run writes gauges_ts(1).csv. Samples within a run share its file.
Two ghost layers extend the nx by ny physical grid on every side.
Initial state and cell-average bed elevations copy the nearest physical
cell, including the corners. The solver then applies the selected boundary
conditions (e.g. periodic exchange or sponge damping).

Internal State textures store (w, hu, hv, Fr/mask). The reconstructed H
texture still stores (hN, hE, hS, hW) in the alternating State/H slot.
Using cell-center depth h = w - B, State alpha is -2 for h <= 0, -1 for a
wet cell with four wet edge-sharing neighbors, and a nonnegative Froude
number for a wet cell sharing an edge with a dry cell:
    Fr = hypot(hu, hv) / (h_safe * sqrt(g * h_safe)),
    h_safe = max(h, 1e-6 m).
The denominator floor is diagnostic only; it does not change depth or
momentum. The mask is initialized at t=0 and regenerated after boundary
conditions (and scheduled bottom displacement, if any), including
intermediate corrector states. The completed-step peak pass writes both
peak history and the updated State, temporarily using the otherwise
unused Xflux target; its texture/view/RTV ownership is then exchanged
with the logical State slot. No new texture or full-grid copy is needed.
The mask is not yet used to limit fluxes or alter the wet/dry scheme.


* Geographic domain: supply nx, ny, minlon, minlat, dlon, dlat and
  bathymetry_file under [domain]. The first sample is (minlon,minlat);
  dlon and dlat are positive increments in degrees, east and north.
  W = R * radians(dlon) * (nx-1), L = R * radians(dlat) * (ny-1)
  on the model plane (R = 6378137 m). Spherical metrics apply latitude
  separately. The TOML does not need width_m or length_m.
  The CBF starts with [nlon] and [nlat] counts matching nx and ny,
  an optional line of equals signs, then nx * ny elevations (x fastest,
  southernmost row first, no ghost cells). Extra legacy header fields
  are ignored when TOML supplies the geographic grid. Older TOML/CML
  cases with a full CBF header and Cartesian metre-based cases still work.
* model: type is NLSW or BSNQ, grid is Spherical or Cartesian. Configure
  timestep_s, simulation_time_s, epsilon, theta, friction, friction_coefficient,
  adaptive, correction_steps and timesteps_per_frame as needed.
* gaussian_hump: enabled, lon_deg, lat_deg, height_m, diameter_m.
* deform: model = "Okada", enabled and fault_file. An enabled source reads
  rupture_time_s,lon_deg,lat_deg,strike_deg,dip_deg,rake_deg,length_m,width_m,depth_m,slip_m.
  Omit rupture_time_s for instantaneous rupture at time zero. Times must be
  nonnegative seconds from simulation start. backend = "gpu" (TOML default)
  uses the Direct3D pixel shader. backend = "cpu" selects the double-precision
  Okada reference. CML keeps its existing CPU initialization.
  With a cold start the GPU writes one R32 displacement grid per CSV row to
  bin/<case>_okada_<run>/fault_<1-based row>.bin beside the case. Each file
  starts with OKD1 and two little-endian uint32 dimensions, followed by nx*ny
  little-endian float metres (x fastest, southwest first, no ghost cells).
  The t=0 source uses the initial wet mask. Later ruptures are added once on
  the first completed step ending at or after the specified time, only where
  the current water column is wet. The bed and momenta are preserved.
  Set deform.bottom_deform = true (default false) to move the bed as well
  as the water surface. This mode evaluates vertical Okada displacement at
  (nx+1) by (ny+1) physical cell corners, starting half a grid interval
  southwest of the first cell centre. The OKD1 map header records these
  dimensions. Both CPU and GPU backends support it, including t=0 and
  subsequent timed ruptures. Corner elevations are changed over land and sea,
  without repeating static bathymetry preprocessing, and BA/BX/BY and
  terrain gradients are rebuilt. The surface state moves by the actual
  cell-average bed increment, preserving instantaneous water depth and
  momentum (up to floating-point rounding). Initially dry cells remain
  dry at the instant of deformation; flooding can follow through the solver.
  Dry cell elevations are not treated as a water-surface signal in this mode.
  Reset starts from the original input bathymetry. Maps due at the same step
  are summed before application. A hot start supplies its own water state and
  skips the fault schedule; use the corresponding bathymetry when restarting
  a deformed-bed run.
  To compare ports, run the same cold case twice with backend = "cpu" and
  "gpu". Use [output.eta_init] enabled = true and [output.full] enabled = true,
  log_step = 1, and separate output directories or run suffixes. Step 0 is
  the state entering the first solver step and step 1 is its completed output.
  Run python tools/compare_okada.py CPU_BASE GPU_BASE with output_full
  prefixes (including any run suffix) to compare the common saved steps.
* boundary.west/east/south/north: type, sea_level_m, width_cells. SineWave
  uses amplitude_m, period_s, direction_deg. IrregularWaves and
  UniformTimeSeries take a file path in the file key.
* output.gauges: locations_file has the columns "Gauge Name", "lon", "lat".
  CSV columns are matched by header, and may be reordered. Quoted names
  can contain commas or doubled quotes. A record occupies one line.
  enabled = true and log_step select recording. gauges_ts.csv has header
  time,timestep,<station names in input order>. Time is simulation seconds,
  and each station column is signed eta in metres. A row is written at step
  zero and at every log_step completed steps. GUI sorting does not change
  the order. Stations may be displayed even when output is disabled.
* output.full: enabled = true, log_step, huhv = true (default) select
  output_full.csv with header x,y,eta,h,hu,hv. huhv = false selects
  x,y,eta,h,u,v instead. x,y are zero-based physical indices, southwest
  = 0,0; eta and h are metres, hu/hv are m^2/s, u/v are m/s using the
  solver's depth-regularized velocity conversion. Each saved timestep
  appends nx*ny rows, x fastest, from step zero and then every log_step.
  output_full.index.csv maps each block to time,timestep,first_data_row,
  row_count,nx,ny. first_data_row is zero-based, excluding the CSV header.
  Old output_file keys for full-domain and gauge output are accepted but
  ignored; the new filenames are fixed.
* [output.eta_init] enabled = true (default) writes eta_init.cbf and eta_init.bin
  at zero seconds for every initial condition, not just Okada. All zero-time
  faults have already been applied. The CBF stores signed displacement
  relative to still water (dry terrain is zero). The binary uses CELINI01,
  uint32 nx, ny, float32 time=0, then interleaved float32 eta and water depth.
* [output.eta_max] enabled = true (default) writes cumulative signed maximum
  eta and independent maximum cell-center depth as separate eta_max_t_*.bin
  and h_max_t_*.bin grids, with eta_max.index.csv identifying the latest
  complete checkpoint (file and h_max_file columns). The previous
  eta_max_h_at_max grid (depth at the maximum eta instant) is no longer
  tracked or written. Each grid stores CELGRD01, uint32 nx, ny, float64
  snapshot time, then row-major float32 values in metres. The GPU accumulation
  includes t=0 and every completed step, including boundary effects and timed
  ruptures, regardless of log_step.
  Simulation slots 8 and 9 hold ping-pong RG32F peak history: R = signed
  eta_max, G = independent maximum cell-center depth (h_max). Peak tracking
  remains active even when eta_max file output is disabled; maximum eta shading
  uses R, and inundation shading/export uses G. Manual terrain/tide edits
  restart G from the edited state while retaining R. Timed ruptures retain
  both histories. Peak readback uses a matching RG32F staging texture created
  on demand.
  The files are independent of output.ranges and output.full; set enabled =
  false to disable file output. The old [max_eta] is no longer used.
  eta = w - still_water_elevation_m; cells above still water that are dry
  have zero eta, not the elevation of the land.
  Internal simulation texture slots are named by SimTextureSlot (engine.hpp):
  0-1 state/H ping-pong, 2-3 reconstructed U/V, 4-7 advective and
  gravitational X/Y fluxes, 8-9 peak ping-pong, 10 current predictor state,
  11-14 derivative history, 15-18 F/G star history, 19 reserved (unallocated),
  20 local spacing/depth data and 21 local time-step data. Terrain, bottom
  and metric remain separate resources. The slot numbers are not HLSL SRV
  registers. Peak slots use RG32F; all other allocated simulation slots
  retain RGBA32F and their existing channel semantics.
* [debug]: enabled = true saves startup_timing.csv alongside the case input,
  with stage start/end times, durations and total startup time. Existing
  reports are not overwritten. Defaults to false (loading window only);
  legacy CML cases also use the loading window without a timing CSV.
  Closing the loading window with X exits the application immediately.
* graphics and camera: see the example for colormap and grid settings.
  Use Cbar On / Cbar Off next to Fixed view to show or hide the draggable,
  resizable, titleless colorbar overlay (hidden at startup). The surface
  legend uses two decimal places and follows the active surface palette,
  shading variable and display limits. No terrain legend is shown.
  The legend remains on the simulation viewport when controls are detached.
  The Capture tab provides two JPEG exports (95% quality):
  - Domain Capture renders the complete physical mesh from directly above,
    with its physical aspect ratio and a 3840-pixel longest map axis. It
    uses the current graphics settings, omits the skybox, preserves the
    live camera, and adds a centered white-footer legend only if Cbar is on.
  - Screen Capture saves the current simulation viewport (excluding the
    control panel), including the skybox and visible colorbar as displayed.
  JPEGs are written to the output directory's captures subfolder (or the
  case directory if no output directory was configured), with simulation
  time in their names and unique suffixes to avoid overwriting files.
  Capture errors appear in the Capture tab without stopping the solver.
  Surface palettes: RdBu_r (default, 1), Uniform water (0), Parula (2),
  Jet (3), roma_r (4), Custom (5), balance (6), vik (7). Terrain palettes:
  topo (default, 6), bukavu (7), oleron (8), Custom (9).
  For a manual camera set camera.auto = false and specify x, y, z, pitch,
  yaw (angles in radians) and fov_deg.
  
Additional CML-to-TOML settings
-------------------------------

* hotStartFilePath -> [hotstart] enabled and hotstart_file. A disabled
  hot start does not open the file.
* WaveMakerFilePath and WaveMaker -> wavemaker.file, x_axis, y_axis,
  start, end, delta_width in the [wavemaker] table.
* tideSurgeSLR -> [tide_surge_slr] auto, min_m, max_m, set_m.
* model.parameters.exponentialMovingAverageAlpha ->
  model.exponential_moving_average_alpha.
* Repeat [[solitary_waves]] for each solitaryWave. Specify height_m,
  direction_deg, x_m, y_m and optional length_m (CML default 1e30).
* Instead of a fault CSV, repeat [[deform.faults]] using the same
  keys as the CSV header. Keep deform.enabled = true to activate Okada.
* output.gauges.coordinates = "grid" reads CSV columns "Gauge Name", "i", "j".
  i is the x/column and j the y/row; both include two leading ghost cells.
  A legacy grid gauge tuple (j,i) thus becomes CSV columns i,j in reverse
  order. Alternatively omit locations_file and repeat [[output.gauges.stations]]
  with name and either i,j or lon,lat. Geographic TOML stations must
  lie within the CBF extent. Omitting name gives G1, G2, etc.
* logData doLog -> output.enabled (default true), the master switch for
  gauges, ranges, full-domain dumps and their time axes. It does not override
  output.eta_init.enabled or output.eta_max.enabled.
* logPath -> output.directory. timeAxis filename -> output.time_axis_prefix
  (omit .txt). The optional shared model/elapsed time axes are written at
  output.ranges.log_step, defaulting to output.gauges.log_step. Keep the same
  step for output.full, output.gauges and output.ranges to reproduce one CML cadence.
* For each geographic range, add [[output.ranges.regions]] with output_file
  (e.g. "sokcho.cbf"), lon_min, lon_max, lat_min and lat_max in degrees.
  The selected cells are physical grid centres inside the inclusive bounds.
  Bounds partly outside the domain are clipped; an empty intersection is
  rejected. Longitude bounds must be ordered (no dateline-crossing interval).
  Each saved step writes <stem>_<step>.cbf containing eta, and <stem>.index.csv
  records time, step, actual file, zero-based start indices, dimensions and
  geographic endpoints. Set output.ranges.enabled = true to activate.
  Disabled geographic ranges may use placeholder bounds. Legacy x_min,
  x_max, y_min, y_max are also accepted as inclusive physical texture indices
  (2 through nx+1 or ny+1). Legacy domain.hot_start_file, [full_domain] and
  [[output.ranges]] with output.range_log_step remain supported.
* Legacy top-level [gauges], [eta_init] and [eta_max] remain supported.
  Do not specify both the legacy and grouped table for the same output.
* In [graphics], drylandDepthOfInundation maps to inundation_auto,
  show_inundation, inundation_depth_m, inundation_max_m.
  Legacy optics keys are ambient, sun_altitude_deg, sun_azimuth_deg,
  fresnel_coefficient, refractive_index, attenuation_1 and attenuation_2.
  The unlit renderer accepts these settings for compatibility.

Example additions to a control.toml (illustrative values):

    [[solitary_waves]]
    height_m = 0.1
    direction_deg = 90
    x_m = 0
    y_m = 1000

    [output]
    directory = "."
    # time_axis_prefix = "time_axis"  # Optional shared time-axis files

    # output_full.csv
    [output.full]
    enabled = false
    huhv = true
    log_step = 1000

    # eta_init.cbf
    [output.eta_init]
    enabled = false

    # eta_max binary checkpoints
    [output.eta_max]
    enabled = false

    # gauges_ts.csv
    [output.gauges]
    enabled = false
    locations_file = "gauge_locations.csv"
    coordinates = "lonlat"
    log_step = 10

    [output.ranges]
    enabled = false
    log_step = 100

    [[output.ranges.regions]]
    output_file = "sokcho.cbf"
    lon_min = 128.5
    lon_max = 129.0
    lat_min = 38.0
    lat_max = 38.5

    [[output.ranges.regions]]
    output_file = "gangneung.cbf"
    lon_min = 128.8
    lon_max = 129.3
    lat_min = 37.5
    lat_max = 38.0


Running a prebuilt executable
=============================

A PC running a prebuilt Celeris.exe does not need MSBuild, the compiler,
Boost headers or either SDK. Copy shaders/ and graphics/ alongside
Celeris.exe, preserving their contents. Double-click Celeris.exe and open
your simulation case. From PowerShell, you can also run .\Celeris.exe.

On a new PC, install the Microsoft Visual C++ v14 x64 Redistributable if
the Visual C++ runtime is missing. If Windows reports D3DX11_43.dll is
missing, install the legacy DirectX End-User Runtimes (June 2010).


Roadmap
=======

The source consists of three projects:

1) Coercri -- This is a simple wrapper library around operating system
functions (graphics, sounds and so on).

2) Dear ImGui -- The Win32 and DirectX 11 backends render the tsunami
control panel. Popup control opens it in a separate desktop window.
Attach control or the popup close button returns it to the simulation window.
Gauges shows yellow triangles with black outlines on the map at sea level.
Hover a station to identify its row, or click a column heading to sort.
Click Add Gauge, then left-click the map once per new station (Gauge_new_1,
Gauge_new_2, ...). Cancel gauge placement to stop. Recording starts immediately
and continues at output.gauges.log_step; existing TOML CSV rows are padded with empty
cells before the new station's first sample. Legacy CML writes interactive
stations to gauges_ts.csv separately from its original text output.
Visual Options edits the unlit terrain and water display. Output requests
bathymetry and inundation exports. Press P to pause/resume.
The historical Guichan sources are excluded from this build.

3) Celeris-- This is the main project. Briefly, the main files are as follows:

 * engine.cpp -- Main "engine" for the simulation, contains all the
   code that drives the GPU. The bulk of the code is found here.

 * compute.hlsl -- Contains shaders for doing the numerical simulation of
   the extended Boussinesq equations on the GPU.

 * graphics.fx -- Contains shaders for creating the graphical
   appearance of the land and water surfaces.

 * gui_manager.cpp -- Creates the GUI at the right-hand side of the
   screen.

 * settings.cpp -- Stores and manages simulation settings.

 * terrain_heightfield.cpp -- Contains formulas for determining the
   shape of the terrain.


Copyright / Legal Information
=============================

The Celeris software source code consists of four open source
components each of which has their own copyright and licence conditions.
The four components are:

1) Celeris itself
2) Coercri
3) Guichan
4) TinyXML

Each source code file identifies clearly (at the top of the file)
which licence applies to that file.


