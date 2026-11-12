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
Relative paths, including outputs, start at the TOML file's directory.
Create parent directories before running and use separate names for inputs
and outputs. Existing time series are appended; use a fresh output location
for an independent run.

* domain: bathymetry_file, nx, ny, width_m and length_m are required.
  nx and ny are physical mesh dimensions, excluding ghost cells. Width
  and length are the dimensions in the model plane in metres. The CBF
  retains its existing format. Geographic stations require a CBF geo header.
* model: type is NLSW or BSNQ, grid is Spherical or Cartesian. Configure
  timestep_s, simulation_time_s, epsilon, theta, friction, friction_coefficient,
  adaptive, correction_steps and timesteps_per_frame as needed.
* gaussian_hump: enabled, lon_deg, lat_deg, height_m, diameter_m.
* deform: model = "Okada", enabled and fault_file. An enabled source reads
  lon_deg,lat_deg,strike_deg,dip_deg,rake_deg,length_m,width_m,depth_m,slip_m.
* boundary.west/east/south/north: type, sea_level_m, width_cells. SineWave
  uses amplitude_m, period_s, direction_deg. IrregularWaves and
  UniformTimeSeries take a file path in the file key.
* gauges: locations_file has the columns "Gauge Name", "lon", "lat".
  CSV columns are matched by header, and may be reordered. Quoted names
  can contain commas or doubled quotes. A record occupies one line.
  Stations appear on the map even with enabled = false. Each CSV row has
  its own numeric ID, so duplicate display names remain distinct.
  enabled, log_step and output_file control time-series recording.
  TOML gauge output retains the numeric columns and appends the station
  name as the last tab-separated field. The first column is the zero-based
  station ID in original CSV order. Column sorting in the GUI changes
  only the table view.
* full_domain: enabled, log_step and output_file independently control
  whole-texture snapshots (including ghost cells, as in CML fullDomain).
  Both sampled outputs have their own <output_file>.time.txt and
  <output_file>.time-elapsed.txt axes. log_step counts solver steps.
* max_eta: enabled controls the rolling binary checkpoint and final text
  export. output_prefix selects both <prefix>.bin and <prefix>.txt.
* graphics and camera: see the example for colormap and grid settings.
  For a manual camera set camera.auto = false and specify x, y, z, pitch,
  yaw (angles in radians) and fov_deg. Use CML for legacy features without
  a TOML key, including hot starts, solitary-wave lists and custom log ranges.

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
Gauges shows the stations on the map at sea level. Hover a dot to identify
its row, or click a column heading to sort. Visual Options edits the unlit terrain and water display. Output requests bathymetry and inundation exports. Press P to pause/resume.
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

