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

