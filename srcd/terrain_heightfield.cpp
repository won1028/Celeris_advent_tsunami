/*
 * FILE:
 *   terrain_heightfield.cpp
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


#include "settings.hpp"
#include "terrain_heightfield.hpp"
#include "startup_progress.hpp"

#include <fstream>
#include <sstream>
#include <stdexcept>

#include <cmath>
#include <string>
#include <algorithm>

#include <vector>

namespace {

    int RoundDown(float x)
    {
        return int(std::floor(x));
    }

    int RoundUp(float x)
    {
        return int(std::ceil(x));
    }

    float Lerp(float x, float down, float up)
    {
        return down + x * (up - down);
    }

    static inline bool BAisWet(float z)
    {
        return z < 0.0f;
    }

    static inline int BAidx(int i, int j, int pitch)
    {
        return j * pitch + i;
    }

    static inline int Cidx(int i, int j, int pitch_corner)
    {
        return j * pitch_corner + i;
    }

    // height calculation.

    // for efficiency we split this API into three separate calls:
    // InitHeight() called once at the beginning
    // InitRow(float y) called once per y-value
    // GetHeight(float x, float &B, float &dB_dx, float &dB_dy) called once per point being sampled.

    float L, W;

    const double EARTH_RADIUS_M = 6378137.0;

}



float getBathymetry(float x, float y);

boost::scoped_array<TerrainEntry> g_terrain_heightfield;
boost::scoped_array<BottomEntry> g_bottom;
boost::scoped_array<MetricEntry> g_metric;
boost::scoped_array<float> bathymetry;
boost::scoped_array<float> g_bathy_cell;

static bool g_bathy_cell_valid = false;

static int g_src_bathy_nx = 0;
static int g_src_bathy_ny = 0;

static bool g_geo_valid = false;
static double g_minlon_deg = 0.0;
static double g_minlat_deg = 0.0;
static double g_dlon_deg = 0.0;
static double g_dlat_deg = 0.0;
static int g_nlon = 0;
static int g_nlat = 0;

static void refillGhostBathyCell(int nx, int ny)
{
    const int pitch = nx + 5;
    for (int j = 0; j < ny + 5; ++j) {
        g_bathy_cell[j * pitch + 0] = g_bathy_cell[j * pitch + 2];
        g_bathy_cell[j * pitch + 1] = g_bathy_cell[j * pitch + 2];
        g_bathy_cell[j * pitch + (nx + 3)] = g_bathy_cell[j * pitch + (nx + 2)];
        g_bathy_cell[j * pitch + (nx + 4)] = g_bathy_cell[j * pitch + (nx + 2)];
    }

    for (int i = 0; i < nx + 5; ++i) {
        g_bathy_cell[0 * pitch + i] = g_bathy_cell[2 * pitch + i];
        g_bathy_cell[1 * pitch + i] = g_bathy_cell[2 * pitch + i];
        g_bathy_cell[(ny + 3) * pitch + i] = g_bathy_cell[(ny + 2) * pitch + i];
        g_bathy_cell[(ny + 4) * pitch + i] = g_bathy_cell[(ny + 2) * pitch + i];
    }
}

static int enforceMinWetCornerDepth(int nx, int ny, float min_wet_depth)
{
    const int pitch = nx + 5;
    int changed = 0;

    for (int j = 2; j <= ny + 2; ++j) {
        for (int i = 2; i <= nx + 2; ++i) {
            const int idx = Cidx(i, j, pitch);
            float& z = g_bathy_cell[idx];

            if (z < 0.0f && z > -min_wet_depth) {
                z = -min_wet_depth;
                ++changed;
            }
        }
    }

    if (changed > 0) {
        refillGhostBathyCell(nx, ny);
    }

    return changed;
}

void decodeLine (std::string* tag, std::string* value, std::string line) {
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

// A TOML-defined grid uses the CBF only for sample counts and elevations.
static void checkCbfCounts(std::istream& in, int nx, int ny)
{
    int nlon = 0, nlat = 0;
    std::string line;
    while (in >> std::ws && in.peek() == '[') {
        std::getline(in,line);
        std::istringstream header(line);
        std::string tag;
        header >> tag;
        if (tag != "[nlon]" && tag != "[nlat]") continue; // older CBF metadata
        int& count = tag == "[nlon]" ? nlon : nlat;
        char extra;
        if (count != 0 || !(header >> count) || count <= 0 || (header >> extra))
            throw std::runtime_error("Invalid CBF count " + tag + " in " + initSetting.bathymetryFileName);
    }
    if (nlon != nx || nlat != ny)
        throw std::runtime_error("CBF [nlon],[nlat] = " + std::to_string(nlon) + " x " +
            std::to_string(nlat) + " must match TOML nx,ny = " + std::to_string(nx) +
            " x " + std::to_string(ny) + " in " + initSetting.bathymetryFileName);
    if (in.peek() == '=') std::getline(in,line);
}

//CAUTION: bathymetry does not have ghost zones
void readBathymetry (){
    g_geo_valid = false; // jewon
    g_minlon_deg = g_minlat_deg = 0.0;
    g_dlon_deg   = g_dlat_deg   = 0.0;
    g_nlon = g_nlat = 0;

    int bathymetry_nx = 0;
    int bathymetry_ny = 0;

	std::ifstream in ((initSetting.bathymetryFileName).c_str());
	//MISSING catch
	
	if (initSetting.hasDomainGeo) {
        bathymetry_nx = g_nlon = initSetting.nx;
        bathymetry_ny = g_nlat = initSetting.ny;
        g_minlon_deg = initSetting.minLonDeg;
        g_minlat_deg = initSetting.minLatDeg;
        g_dlon_deg = initSetting.dLonDeg;
        g_dlat_deg = initSetting.dLatDeg;
        g_geo_valid = true;
        if (in.is_open()) checkCbfCounts(in, bathymetry_nx, bathymetry_ny);
        else if (initSetting.bathymetryFileName != "NA" && !initSetting.bathymetryFileName.empty())
            throw std::runtime_error("Cannot open CBF: " + initSetting.bathymetryFileName);
    } else if (in){
        std::string line;
		std::string tag = "";
		std::string value = "";

		while (std::getline(in,line))
		{
			if (!line.empty() && line[0] == '=')
			{
				break;
			}
			else if (line != ""){
				tag.clear();
				value.clear();
				decodeLine(&tag, &value, line);
				
				if (tag != "Invalid" && value != "Invalid" && value != "") {

					if (tag == "[length]") {
						//go
					}
					else if (tag == "[width]") {
						//go
					}
					else if (tag == "[nx]") {
						bathymetry_nx = atoi(value.c_str());
					}
					else if (tag == "[ny]") {
						bathymetry_ny = atoi(value.c_str());
					}
                    else if (tag == "[minlon]"){
                        g_minlon_deg = atof(value.c_str()); g_geo_valid = true;
                    }
                    else if (tag == "[dlon]"){
                        g_dlon_deg = atof(value.c_str()); g_geo_valid = true;
                    }
                    else if (tag == "[nlon]"){
                        g_nlon = atoi(value.c_str()); g_geo_valid = true;
                    }
                    else if (tag == "[minlat]"){
                        g_minlat_deg = atof(value.c_str()); g_geo_valid = true;
                    }
                    else if (tag == "[dlat]"){
                        g_dlat_deg = atof(value.c_str()); g_geo_valid = true;
                    }
                    else if (tag == "[nlat]"){
                        g_nlat = atoi(value.c_str()); g_geo_valid = true;
                    }
				}
			}
		}

        if (g_geo_valid) {
            if (g_nlon > 0) bathymetry_nx = g_nlon;
            if (g_nlat > 0) bathymetry_ny = g_nlat;
        }
        if (bathymetry_nx <= 0) bathymetry_nx = GetIntSetting("mesh_size_x");
        if (bathymetry_ny <= 0) bathymetry_ny = GetIntSetting("mesh_size_y");
	}
	else {
        g_geo_valid = false;
        g_nlon = g_nlat = 0;
        g_dlon_deg = g_dlat_deg = 0.0;
        g_minlon_deg = g_minlat_deg = 0.0;

 		bathymetry_nx = GetIntSetting("mesh_size_x");
		bathymetry_ny = GetIntSetting("mesh_size_y");
	}
	bathymetry.reset(new float[bathymetry_nx * bathymetry_ny]);

    g_src_bathy_nx = bathymetry_nx;
    g_src_bathy_ny = bathymetry_ny;

    initSetting.max_positive_bathy = 0.0f;
    initSetting.min_negative_bathy = 0.0f;

	initSetting.min_bathy = 1e10; // initialized to a very large float!!!
	const bool checkSamples = initSetting.hasDomainGeo && in.is_open();
	for (int j = 0; j < bathymetry_ny; ++j) {
		for (int i = 0; i < bathymetry_nx; ++i) {
			float z = 0;
			if (checkSamples) {
                if (!(in >> z) || !std::isfinite(z))
                    throw std::runtime_error("Missing or invalid CBF elevation at row " +
                        std::to_string(j+1) + ", column " + std::to_string(i+1));
            } else if (in) {in >> z;}
			bathymetry[j*bathymetry_nx + i] = z;
			initSetting.max_positive_bathy = std::max(initSetting.max_positive_bathy, z);
			initSetting.min_negative_bathy = std::min(initSetting.min_negative_bathy, z);
			initSetting.min_bathy = std::min(initSetting.min_bathy,z);
		}
	}

    if (checkSamples && (in >> std::ws).peek() != std::char_traits<char>::eof())
        throw std::runtime_error("Extra data after nx * ny CBF elevations: " + initSetting.bathymetryFileName);

	// float max_celerity = sqrt((initSetting.stillWaterElevation - initSetting.min_bathy)*GetSetting("gravity"));
	// const float nx = GetIntSetting("mesh_size_x");
	// const float ny = GetIntSetting("mesh_size_y");
    // const float W = GetSetting("valley_width");
    // const float L = GetSetting("valley_length");
	// const float dx = W / (nx-1);
	// const float dy = L / (ny-1);
	// SetSetting("target cfl", initSetting.timestep / (std::min(dx,dy)/max_celerity));
	// SetSetting("uniform time step", initSetting.timestep);
    float max_celerity = sqrt((initSetting.stillWaterElevation - initSetting.min_bathy) * GetSetting("gravity"));
    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");

    double dx = 0.0;
    double dy = 0.0;

    if (initSetting.hasDomainGeo) {
        W = initSetting.width;
        L = initSetting.length;
        dx = double(W) / (nx - 1);
        dy = double(L) / (ny - 1);
    } else if (g_geo_valid && g_dlon_deg != 0.0 && g_dlat_deg != 0.0) {
        const double DEG2RAD = std::acos(-1.0) / 180.0;

        const double src_dx = EARTH_RADIUS_M * std::fabs(g_dlon_deg * DEG2RAD);
        const double src_dy = EARTH_RADIUS_M * std::fabs(g_dlat_deg * DEG2RAD);

        // 실제 geographic source domain의 전체 폭/길이
        W = float(src_dx * double(g_src_bathy_nx - 1));
        L = float(src_dy * double(g_src_bathy_ny - 1));

        // simulation mesh에서의 실제 격자 간격
        dx = double(W) / double(nx - 1);
        dy = double(L) / double(ny - 1);
    } else {
        W = GetSetting("valley_width");
        L = GetSetting("valley_length");
        dx = double(W) / double(nx - 1);
        dy = double(L) / double(ny - 1);
    }

    SetSetting("valley_width", W);
    SetSetting("valley_length", L);

    SetSetting("target cfl", initSetting.timestep / (std::min(float(dx), float(dy)) / max_celerity));
    SetSetting("uniform time step", initSetting.timestep);
}

static void updateBathymetry(){
    g_bathy_cell_valid = false;

    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");
    const int pitch = nx + 5;

    g_bathy_cell.reset(new float[pitch * (ny + 5)]);

    for (int j = 0; j < ny + 5; ++j) {
        const float y = (float(j) - 2.5f) / float(ny - 1) * L;   // j - 1/2

        for (int i = 0; i < nx + 5; ++i) {
            const float x = (float(i) - 2.5f) / float(nx - 1) * W - (W / 2.0f); // i - 1/2
            g_bathy_cell[j * pitch + i] = getBathymetry(x, y);
        }
    }

    refillGhostBathyCell(nx, ny);
    g_bathy_cell_valid = true;
}


// must be called after L, W, bathymetry_nx, and bathymetry_ny are set.
float getBathymetry(float x, float y){
    const int bathymetry_nx = g_src_bathy_nx;
    const int bathymetry_ny = g_src_bathy_ny;

    if (!bathymetry || bathymetry_nx <= 0 || bathymetry_ny <= 0) {
        return 0.0f;
    }

    x = (x + W / 2.0f) / W * (bathymetry_nx - 1);
    y = y / L * (bathymetry_ny - 1);

    if (x < 0.0f) x = 0.0f;
    if (x > float(bathymetry_nx - 1)) x = float(bathymetry_nx - 1);
    if (y < 0.0f) y = 0.0f;
    if (y > float(bathymetry_ny - 1)) y = float(bathymetry_ny - 1);

    const int xdown = RoundDown(x);
    const int xup   = RoundUp(x);
    const int ydown = RoundDown(y);
    const int yup   = RoundUp(y);

    const float xfrac = x - float(xdown);
    const float yfrac = y - float(ydown);

    const int pitch = bathymetry_nx;

    const float result_y_down = Lerp(
        xfrac,
        bathymetry[ydown * pitch + xdown],
        bathymetry[ydown * pitch + xup]);

    const float result_y_up = Lerp(
        xfrac,
        bathymetry[yup * pitch + xdown],
        bathymetry[yup * pitch + xup]);

    return Lerp(yfrac, result_y_down, result_y_up);
}

static void buildRawBottomFromCorner(int nx, int ny){
    const int pitch = nx + 4;
    const int cols_half = nx + 5;

    // initialize bottom entries
    for (int j = 0; j < ny + 4; ++j) {
        for (int i = 0; i < nx + 4; ++i) {
            g_bottom[j * pitch + i].BA = 0.0f;
            g_bottom[j * pitch + i].BX = 0.0f;
            g_bottom[j * pitch + i].BY = 0.0f;
        }
    }

    // raw BA/BX/BY accumulation from corner bathymetry
    for (int j = 0; j < ny + 5; ++j) {
        for (int i = 0; i < nx + 5; ++i) {

            float z = 0.0f;
            if (g_bathy_cell_valid) {
                z = g_bathy_cell[j * cols_half + i];
            } else {
                const float y = (float(j) - 2.5f) / float(ny - 1) * L;
                const float x = (float(i) - 2.5f) / float(nx - 1) * W - (W / 2.0f);
                z = getBathymetry(x, y);
            }

            if (i < nx + 4) {
                if (j < ny + 4) {
                    g_bottom[j * pitch + i].BA += 0.25f * z;
                }
                if (j > 0) {
                    g_bottom[(j - 1) * pitch + i].BA += 0.25f * z;
                    g_bottom[(j - 1) * pitch + i].BY += 0.5f * z;
                }
            }

            if (i > 0) {
                if (j < ny + 4) {
                    g_bottom[j * pitch + (i - 1)].BA += 0.25f * z;
                    g_bottom[j * pitch + (i - 1)].BX += 0.5f * z;
                }

                if (j > 0) {
                    g_bottom[(j - 1) * pitch + (i - 1)].BA += 0.25f * z;
                    g_bottom[(j - 1) * pitch + (i - 1)].BX += 0.5f * z;
                    g_bottom[(j - 1) * pitch + (i - 1)].BY += 0.5f * z;
                }
            }
        }
    }
}

static void buildBAMaskFromCorner(int nx, int ny, std::vector<unsigned char>& mask){
    const int pitch_cell = nx + 4;
    buildRawBottomFromCorner(nx, ny);

    mask.assign(pitch_cell * (ny + 4), 0);

    for (int j = 0; j < ny + 4; ++j) {
        for (int i = 0; i < nx + 4; ++i) {
            mask[BAidx(i, j, pitch_cell)] = BAisWet(g_bottom[BAidx(i, j, pitch_cell)].BA) ? 1 : 0;
        }
    }
}

static int removeUnsupportedWetPointAtCorner(int nx, int ny)
{
    const int pitch_corner = nx + 5;

    std::vector<float> z_old(pitch_corner * (ny + 5));
    for (int j = 0; j < ny + 5; ++j) {
        for (int i = 0; i < nx + 5; ++i) {
            z_old[Cidx(i, j, pitch_corner)] = g_bathy_cell[Cidx(i, j, pitch_corner)];
        }
    }

    int changed = 0;

    for (int j = 2; j <= ny + 2; ++j) {
        for (int i = 2; i <= nx + 2; ++i) {
            const int c = Cidx(i, j, pitch_corner);
            const float zc = z_old[c];

            if (!BAisWet(zc))
                continue;

            const float zL = z_old[Cidx(i - 1, j,     pitch_corner)];
            const float zR = z_old[Cidx(i + 1, j,     pitch_corner)];
            const float zD = z_old[Cidx(i,     j - 1, pitch_corner)];
            const float zU = z_old[Cidx(i,     j + 1, pitch_corner)];

            const bool wetL = BAisWet(zL);
            const bool wetR = BAisWet(zR);
            const bool wetD = BAisWet(zD);
            const bool wetU = BAisWet(zU);

            const bool hasXSupport = wetL || wetR;
            const bool hasYSupport = wetD || wetU;

            if (!(hasXSupport && hasYSupport)) {
                float dryCopy = 1.0f;
                if (!wetL) dryCopy = std::max(dryCopy, zL);
                if (!wetR) dryCopy = std::max(dryCopy, zR);
                if (!wetD) dryCopy = std::max(dryCopy, zD);
                if (!wetU) dryCopy = std::max(dryCopy, zU);

                g_bathy_cell[c] = dryCopy;
                ++changed;
            }
        }
    }

    if (changed > 0) {
        refillGhostBathyCell(nx, ny);
    }

    return changed;
}

static int enforceUnifiedMixedEdgeDryLimiter(int nx, int ny)
{
    const int pitch = nx + 5;

    const float dryFloor  = 3.0f;
    const float ratioLow  = 1.0f / 9.0f;   // |dry| >= (1/9)|wet|
    const float ratioHigh = 9.0f / 1.0f;   // |dry| <= (9/1)|wet|

    // empirical slope limiter parameters
    const float offshr = 1.0f;
    const float steep  = 2.0f;

    const int max_iter = 6;
    int total_changed = 0;

    for (int iter = 0; iter < max_iter; ++iter) {
        std::vector<float> z_old(pitch * (ny + 5));
        std::vector<float> z_new(pitch * (ny + 5));
        std::vector<float> reqDryMin(pitch * (ny + 5), 0.0f);
        std::vector<float> reqDryMax(pitch * (ny + 5), 1.0e30f);

        for (int j = 0; j < ny + 5; ++j) {
            for (int i = 0; i < nx + 5; ++i) {
                const int idx = Cidx(i, j, pitch);
                z_old[idx] = g_bathy_cell[idx];
                z_new[idx] = g_bathy_cell[idx];
            }
        }

        auto accumulate_edge = [&](int idxA, int idxB)
        {
            const float zA = z_old[idxA];
            const float zB = z_old[idxB];

            const bool wetA = BAisWet(zA);
            const bool wetB = BAisWet(zB);

            if (wetA == wetB)
                return;

            const int idxW = wetA ? idxA : idxB;
            const int idxD = wetA ? idxB : idxA;

            const float w = std::max(std::fabs(z_old[idxW]), dryFloor);
            const float d = std::max(z_old[idxD], dryFloor);

            // lower/upper ratio band
            const float dMinRatio = std::max(dryFloor, ratioLow * w);
            const float dMaxRatio = std::max(dryFloor, ratioHigh * w);

            // slope-like upper cap only
            float dMaxSlope = steep * std::sqrt(offshr * w) - w;
            dMaxSlope = std::max(dryFloor, dMaxSlope);

            // final allowable band for dry
            const float dMin = dMinRatio;
            const float dMax = std::max(dryFloor, std::min(dMaxRatio, dMaxSlope));

            reqDryMin[idxD] = std::max(reqDryMin[idxD], dMin);
            reqDryMax[idxD] = std::min(reqDryMax[idxD], dMax);
        };

        // vertical edges
        for (int j = 2; j <= ny + 1; ++j) {
            for (int i = 2; i <= nx + 2; ++i) {
                accumulate_edge(Cidx(i, j, pitch), Cidx(i, j + 1, pitch));
            }
        }

        // horizontal edges
        for (int j = 2; j <= ny + 2; ++j) {
            for (int i = 2; i <= nx + 1; ++i) {
                accumulate_edge(Cidx(i, j, pitch), Cidx(i + 1, j, pitch));
            }
        }

        int changed_this_iter = 0;

        for (int j = 2; j <= ny + 2; ++j) {
            for (int i = 2; i <= nx + 2; ++i) {
                const int idx = Cidx(i, j, pitch);
                const float zc = z_old[idx];

                // dry only limiter
                if (BAisWet(zc))
                    continue;

                const float dMin = reqDryMin[idx];
                const float dMax = reqDryMax[idx];

                if (dMax >= 1.0e29f && dMin <= 0.0f)
                    continue;

                float zNew = zc;

                // upper bound first
                if (dMax < 1.0e29f && zNew > dMax) {
                    zNew = dMax;
                }

                // lower bound next
                if (dMin > 0.0f && zNew < dMin) {
                    zNew = dMin;
                }

                // if lower/upper requests collide, prefer upper side
                if (dMin > dMax) {
                    zNew = dMax;
                }

                zNew = std::max(dryFloor, zNew);

                if (std::fabs(zNew - zc) > 1.0e-6f) {
                    z_new[idx] = zNew;
                    ++changed_this_iter;
                }
            }
        }

        if (changed_this_iter == 0)
            break;

        for (int j = 0; j < ny + 5; ++j) {
            for (int i = 0; i < nx + 5; ++i) {
                g_bathy_cell[Cidx(i, j, pitch)] = z_new[Cidx(i, j, pitch)];
            }
        }

        refillGhostBathyCell(nx, ny);
        total_changed += changed_this_iter;
    }

    return total_changed;
}

static void preprocessCornerBathymetry(int nx, int ny)
{
    const int max_iter = 100;

    for (int iter = 0; iter < max_iter; ++iter) {
        int changed = 0;
        std::vector<unsigned char> ba_mask;

        // set minimum depth
        changed += enforceMinWetCornerDepth(nx, ny, 10.0f);

        // BA build
        buildRawBottomFromCorner(nx, ny);

        // point dry-wet-dry removal
        int changed_pt = removeUnsupportedWetPointAtCorner(nx, ny);
        changed += changed_pt;

        // point cleanup again after island expansion
        int changed_pt2 = removeUnsupportedWetPointAtCorner(nx, ny);
        changed += changed_pt2;

        // Unified Limiter
        changed += enforceUnifiedMixedEdgeDryLimiter(nx, ny);

        // after point/corner change, rebuild BA/BX/BY for next iter
        buildRawBottomFromCorner(nx, ny);

        if (changed == 0)
            break;
    }

    // [D] Finalize
    refillGhostBathyCell(nx, ny);
    buildRawBottomFromCorner(nx, ny);
}

static void extendGhostBottomAverages(int nx, int ny)
{
    const int pitch = nx + 4;
    for (int j = 0; j < ny + 4; ++j) {
        for (int i = 0; i < nx + 4; ++i) {
            if (i >= 2 && i <= nx+1 && j >= 2 && j <= ny+1) continue;
            const int x = std::max(2, std::min(nx+1, i));
            const int y = std::max(2, std::min(ny+1, j));
            g_bottom[j*pitch+i].BA = g_bottom[y*pitch+x].BA;
        }
    }
}

static void buildTerrainFromBottom(int nx, int ny, float dx, float dy)
{
    const int pitch = nx + 4;
    // 7) terrain heightfield from BA
    for (int j = 0; j < ny + 4; ++j) {
        for (int i = 0; i < nx + 4; ++i) {
            const int iL = (i > 0) ? (i - 1) : i;
            const int iR = (i < nx + 3) ? (i + 1) : i;
            const int jD = (j > 0) ? (j - 1) : j;
            const int jU = (j < ny + 3) ? (j + 1) : j;

            g_terrain_heightfield[j * pitch + i].B = g_bottom[j * pitch + i].BA;

            const float BA_L = g_bottom[j * pitch + iL].BA;
            const float BA_R = g_bottom[j * pitch + iR].BA;
            const float BA_D = g_bottom[jD * pitch + i].BA;
            const float BA_U = g_bottom[jU * pitch + i].BA;

            g_terrain_heightfield[j * pitch + i].dBdx = (BA_R - BA_L) / (2.0f * dx);
            g_terrain_heightfield[j * pitch + i].dBdy = (BA_U - BA_D) / (2.0f * dy);
        }
    }
}

void ApplyTerrainDeformation(const std::vector<float>& cornerDisplacement)
{
    const int nx = GetIntSetting("mesh_size_x"), ny = GetIntSetting("mesh_size_y");
    const int pitch = nx + 5;
    if (!g_bathy_cell_valid || cornerDisplacement.size() != size_t(nx+1)*(ny+1))
        throw std::runtime_error("Invalid Okada corner displacement grid");

    // The bottom reconstruction uses a common elevation at each corner.
    // Do not rerun the static wet/dry bathymetry preprocessing: it would
    // change the prescribed tectonic displacement and water volume.
    for (int j=0; j<=ny; ++j) for (int i=0; i<=nx; ++i) {
        float& bed = g_bathy_cell[size_t(j+2)*pitch+i+2];
        bed += cornerDisplacement[size_t(j)*(nx+1)+i];
        if (!std::isfinite(bed))
            throw std::runtime_error("Nonfinite deformed bathymetry");
    }
    refillGhostBathyCell(nx, ny);
    buildRawBottomFromCorner(nx, ny);
    extendGhostBottomAverages(nx, ny);
    buildTerrainFromBottom(nx, ny, GetSetting("valley_width")/(nx-1),
                           GetSetting("valley_length")/(ny-1));

    // Keep the camera bounds and depth-dependent timestep estimate current.
    initSetting.max_positive_bathy = 0.0f;
    initSetting.min_negative_bathy = 0.0f;
    initSetting.min_bathy = g_bottom[2*(nx+4)+2].BA;
    for (int j=2; j<=ny+1; ++j) for (int i=2; i<=nx+1; ++i) {
        const float bed = g_bottom[size_t(j)*(nx+4)+i].BA;
        initSetting.max_positive_bathy = std::max(initSetting.max_positive_bathy, bed);
        initSetting.min_negative_bathy = std::min(initSetting.min_negative_bathy, bed);
        initSetting.min_bathy = std::min(initSetting.min_bathy, bed);
    }
    // The deepest face/corner may be deeper than the cell-average bed.
    for (int j=0;j<=ny;++j) for (int i=0;i<=nx;++i)
        initSetting.min_bathy = std::min(initSetting.min_bathy,g_bathy_cell[size_t(j+2)*pitch+i+2]);
}

void ReadTerrainSource()
{
    if (initSetting.rereadBathy) readBathymetry();
}

void UpdateTerrainHeightfield(bool sourceReady){
    if (!initSetting.rereadBathy) return;
    StartupProgress::Stage progress("Allocating CPU bathymetry arrays...");
    using namespace std;

    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");

    const int pitch = nx + 4;

    g_terrain_heightfield.reset(new TerrainEntry[pitch * (ny + 4)]);
    g_bottom.reset(new BottomEntry[pitch * (ny + 4)]);
    g_metric.reset(new MetricEntry[pitch * (ny + 4)]);

    // BX(i,j) = 0.5 * (B(i+1/2, j-1/2) + B(i+1/2, j+1/2))
    // BY(i,j) = 0.5 * (B(i-1/2, j+1/2) + B(i+1/2, j+1/2))
    // BA(i,j) = 0.25 * (B(i-1/2, j-1/2) + B(i-1/2, j+1/2) + B(i+1/2, j-1/2) + B(i+1/2, j+1/2))

    if (!sourceReady) {
        progress.next("Reading Bathymetry...");
        ReadTerrainSource();
    }

    L = GetSetting("valley_length");
    W = GetSetting("valley_width");

    const float dx = W / (nx - 1);
    const float dy = L / (ny - 1);

    progress.next("Interpolating bathymetry...");
    updateBathymetry();

    progress.next("Reconstructing bathymetry (wet/dry preprocessing)...");
    preprocessCornerBathymetry(nx, ny);

    extendGhostBottomAverages(nx, ny);

    progress.next("Building spherical metric and Coriolis fields...");
    // 6) fill metric entries
    for (int j = 0; j < ny + 4; ++j) {
        for (int i = 0; i < nx + 4; ++i) {
            MetricEntry& m = g_metric[j * pitch + i];

            // Cartesian grid switch:
            // - dx_global_sph = coslat * dx_global -> dx_global
            // - one_over_dx_sph = seclat * one_over_dx -> one_over_dx
            // - spherical source terms using tanlat -> 0
            // - Coriolis source terms -> 0
            if (initSetting.isCartesianGrid) {
                m.coslat   = 1.0f;
                m.seclat   = 1.0f;
                m.tanlat   = 0.0f;
                m.coriolis = 0.0f;
                continue;
            }

            if (g_geo_valid) {
                double lon_deg = 0.0;
                double lat_deg = 0.0;

                if (TerrainGetCellLonLat(i, j, lon_deg, lat_deg)) {
                    const double PI = std::acos(-1.0);
                    const double OMEGA = 7.2921150e-5;   // rad/s
                    const double lat_rad = lat_deg * (PI / 180.0);

                    double coslat = std::cos(lat_rad);

                    const double cos_eps = 1.0e-6;
                    if (std::fabs(coslat) < cos_eps) {
                        coslat = (coslat >= 0.0) ? cos_eps : -cos_eps;
                    }

                    m.coslat   = (float)coslat;
                    m.seclat   = (float)(1.0 / coslat);
                    m.tanlat   = (float)std::tan(lat_rad);
                    m.coriolis = (float)(2.0 * OMEGA * std::sin(lat_rad));
                } else {
                    m.coslat   = 1.0f;
                    m.seclat   = 1.0f;
                    m.tanlat   = 0.0f;
                    m.coriolis = 0.0f;
                }
            } else {
                m.coslat   = 1.0f;
                m.seclat   = 1.0f;
                m.tanlat   = 0.0f;
                m.coriolis = 0.0f;
            }
        }
    }

    progress.next("Building terrain heightfield and bed gradients...");
    buildTerrainFromBottom(nx, ny, dx, dy);

    initSetting.rereadBathy = false;
}



float GetTerrainHeight(float x, float y){
    const int width = GetIntSetting("mesh_size_x");
    const int height = GetIntSetting("mesh_size_y");    
    
    const float L = GetSetting("valley_length");
    const float W = GetSetting("valley_width");

    // convert x,y to [0,width-1], [0,height-1] scale
    x = (x + W/2.0f) / W * (width-1);
    y = y / L * (height-1);

    if (x < 0) x = 0;
    if (x > width-1) x = float(width-1);
    if (y < 0) y = 0;
    if (y > height-1) y = float(height-1);

    // now add 2 to account for ghost cells
    x += 2;
    y += 2;
    
    const int xdown = RoundDown(x);
    const int xup = RoundUp(x);
    const int ydown = RoundDown(y);
    const int yup = RoundUp(y);

    const float xfrac = x - xdown;
    const float yfrac = y - ydown;

    const int pitch = width + 4;
    
    const float result_y_down = Lerp(xfrac,
                                     g_terrain_heightfield[ydown * pitch + xdown].B,
                                     g_terrain_heightfield[ydown * pitch + xup].B);
    const float result_y_up = Lerp(xfrac,
                                   g_terrain_heightfield[yup * pitch + xdown].B,
                                   g_terrain_heightfield[yup * pitch + xup].B);

    return Lerp(yfrac, result_y_down, result_y_up);
}

bool TerrainGeo()
{
    return g_geo_valid;
}

bool TerrainGetCellLonLat(int ii, int jj, double& lon_deg, double& lat_deg){
    if (!TerrainGeo())
        return false;

    const int nx = GetIntSetting("mesh_size_x");
    const int ny = GetIntSetting("mesh_size_y");

    if (jj < 0 || jj > ny + 3)
        return false;
    if (ii < 0 || ii > nx + 3)
        return false;

    if (g_src_bathy_nx <= 1 || g_src_bathy_ny <= 1)
        return false;

    const double Wd = (double)GetSetting("valley_width");
    const double Ld = (double)GetSetting("valley_length");

    // current simulation cell center in equal-dx/dy physical space
    const double x = ((double)ii - 2.0) / (double)(nx - 1) * Wd - (Wd / 2.0);
    const double y = ((double)jj - 2.0) / (double)(ny - 1) * Ld;

    return TerrainWorldLonLat(x, y, lon_deg, lat_deg);
}

bool TerrainWorldLonLat(double x, double y, double& lon_deg, double& lat_deg)
{
    const double Wd = GetSetting("valley_width");
    const double Ld = GetSetting("valley_length");
    if (!TerrainGeo() || Wd <= 0 || Ld <= 0 || g_src_bathy_nx < 2 || g_src_bathy_ny < 2)
        return false;

    // map back to source bathymetry fractional index
    double src_i = (x + Wd / 2.0) / Wd * (double)(g_src_bathy_nx - 1);
    double src_j = y / Ld * (double)(g_src_bathy_ny - 1);

    if (src_i < 0.0) src_i = 0.0;
    if (src_i > (double)(g_src_bathy_nx - 1)) src_i = (double)(g_src_bathy_nx - 1);
    if (src_j < 0.0) src_j = 0.0;
    if (src_j > (double)(g_src_bathy_ny - 1)) src_j = (double)(g_src_bathy_ny - 1);

    lon_deg = g_minlon_deg + src_i * g_dlon_deg;
    lat_deg = g_minlat_deg + src_j * g_dlat_deg;

    return true;
}
