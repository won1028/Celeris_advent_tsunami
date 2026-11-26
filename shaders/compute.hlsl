/* -*- c++ -*-
 *
 * FILE:
 *   compute.hlsl
 *
 * PURPOSE:
 *   HLSL implementation of the Kurganov-Petrova scheme for solving
 *   the 2D shallow water equations. See:
 *
 *   A. Kurganov and G. Petrova, "A Second-Order Well-Balanced
 *   Positivity Preserving Central-Upwind Scheme for the Saint-Venant
 *   System", Commun. Math. Sci. 5, 133-160, 2007.
 *
 * AUTHOR:
 *   Stephen Thompson <stephen@solarflare.org.uk>
 *   Sasan Tavakkol <tavakkol@usc.edu> or <sasan.tavakkol@yahoo.com>
 *
 * CREATED:
 *   27-Oct-2016
 *-------------------------------------------------------------------------------------------
 * COPYRIGHT:
 *   Copyright (C) 2012, Stephen Thompson.
 *
 *   This file is part of Stephen Thompson's Shallow Water Demo.
 *
 *   The Shallow Water Demo is free software: you can redistribute it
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
 *
 * COPYRIGHT:
 *   Copyright (C) 2016,  Sasan Tavakkol
 *
 *   This file is part of Celeris Software.
 *
 *  Celeris is free software: you can redistribute it
 *   and/or modify it under the terms of the GNU General Public
 *   License as published by the Free Software Foundation, either
 *   version 3 of the License, or (at your option) any later version.
 *
 *  Celeris is distributed in the hope that it will be
 *   useful, but WITHOUT ANY WARRANTY; without even the implied
 *   warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 *   See the GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with Celeris. If not, see
 *   <http://www.gnu.org/licenses/>.
 *
 *
 *
 *
 */

 /* Sooncheol Hwang source code
 * Simulation information
 * Case 1 : Constant Velocity Field : CVF
 * Case 2 : Lloyd and Stansby (1997) : LS97
 * Case 3 : Lynett et al. (2019) : LP19
 * Case 4 : Hally-Rosendahl and Feddersen (2016) : RF16
 * Case 5 : Liu (2019) : Circle
 */

cbuffer SimConstBuffer : register( b0 )
{
    // THETA = parameter for minmod limiter. between 1 and 2 inclusive.
    // 1 = more dissipative, 2 = more oscillatory. 1.3 is a good default.
    // (Note: we actually store 2*THETA.)
	float PI_sim; // SOON
	float TWO_THETA;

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
    float epsilon;      // suggestion: dx^4 or dy^4. but that may be too small for floats?
    int nx; // number of cells in x direction, excluding ghost zones
	int	ny;// number of cells in y direction, excluding ghost zones
	float earth_radius; // jewon
    float friction;              // m s^-1
	int isManning;
	float seaLevel;

	float dissipation_threshold; // For visualization purposes, not simulation.
	float whiteWaterDecayRate; // For visualization purposes, not simulation.

	float Khx; // SOON
	float Khy; // SOON
	float delta_br; // SOON
	float Cx1; // SOON
	float Cy1; // SOON
	float Cx2; // SOON
	float Cy2; // SOON
	float Ci; // SOON
	int isScalarOn;

	float CSC;

	int NumberOfMakingWaves; // SOON
	float4 wavesMaking[1000]; // SOON

	float alpha; // SOON
	float alpha1; // SOON
	float delta_width; // SOON
	int XAXIS; // SOON
	int YAXIS; // SOON
	float NStart; // SOON
	float NEnd; // SOON

	int isBoussinesq; // jewon
	float3 pad_bouss; // jewon
};

cbuffer SolitaryWave : register( b0 )
{
    float sw_g;

    float sw_dx;
    float sw_dy;

	float sw_param_H;
	float sw_x_zero;
	float sw_y_zero;
	float sw_theta;
};

cbuffer IrregularWavesConstBuffer : register( b1 )
{
    float4  irregularWavesWest[1000],
			irregularWavesEast[1000],
			irregularWavesSouth[1000],
			irregularWavesNorth[1000]; //  IMPORTANT NOTE: The hardcoded number needs to be the same as MAX_NUM_OF_IRREGULAR_WAVES defined in engine.hpp.
	int numberOfWavesWest, numberOfWavesEast, numberOfWavesSouth, numberOfWavesNorth;
};

cbuffer  IrregularWavesColumnRowConstBuffer: register( b2 ){
		int columnNumber;
		int rowNumber;
}

cbuffer TimeIntegrationBuffer : register( b1 )
{
    int timeScheme; // in the main code enum:int is used. but hlsl does not compile enums, so I use int explicitly here.
};

cbuffer BoundaryConstBuffer : register( b0 )
{
	float PI;
    float boundary_epsilon;
	int boundary_nx, boundary_ny;  // number of cells, including ghost zones
	float dx, dy;
    int reflect_x, reflect_y;
	int northBoundaryWidth, eastBoundaryWidth, westBoundaryWidth, southBoundaryWidth;
	float northSeaLevel, eastSeaLevel, westSeaLevel, southSeaLevel;
	float eastAmplitude_or_eta, eastPeriod_or_hu, eastTheta_or_hv, eastPhase_or_hc; // SOON
	float westAmplitude_or_eta, westPeriod_or_hu, westTheta_or_hv, westPhase_or_hc; // SOON
	float northAmplitude_or_eta, northPeriod_or_hu, northTheta_or_hv, northPhase_or_hc; // SOON
	float southAmplitude_or_eta, southPeriod_or_hu, southTheta_or_hv, southPhase_or_hc; // SOON
    int solid_wall_flag;
    int inflow_x_min, inflow_x_max;
    float sea_level, inflow_height, inflow_speed;
    float boundary_g;
	float boundary_dt;
    float total_time;
    float sa1, skx1, sky1, so1;
    float sa2, skx2, sky2, so2;
    float sa3, skx3, sky3, so3;
    float sa4, skx4, sky4, so4;
    float sdecay;
};

// .r = B(j, k+1/2)   "BN" or "BY"
// .g = B(j+1/2, k)   "BE" or "BX"
// .b = B(j, k)       "BA"
// Note: this is the same size as the main textures i.e. includes ghost zones.
Texture2D<float3> txBottom : register( t1 );

// .r = coslat
// .g = seclat
// .b = tanlat
// .a = coriolis
Texture2D<float4> txMetric : register( t18 );

// .r = w_bar
// .g = hu_bar
// .b = hv_bar
// .a = hc_bar // SOON
Texture2D<float4> txState : register( t0 );
Texture2D<float4> txDXDYnew : register(t13); // SOON
Texture2D<float4> txLocalTime : register(t16); // SOON
Texture2D<float4> txTempt : register(t17); // SOON

// .r = dU1_dt (for w)
// .g = dU2_dt (for hu)
// .b = dU3_dt (for hv)
// .a = (unused)
Texture2D<float4> oldGradients : register( t4 );
Texture2D<float4> oldOldGradients : register( t5 );

// .r = F_star
// .g = G_star
// .b = (unused)
// .a = (unused)
Texture2D<float4> F_G_star_oldGradients : register( t8 );
Texture2D<float4> F_G_star_oldOldGradients : register( t9 );

Texture2D<float4> predictedGradients : register( t10 );
Texture2D<float4> F_G_star_predictedGradients : register( t11 );

Texture2D<float4> current_state : register( t12 );

// .r = h_bar
// .g = D1x (to find hu_bar)
// .b = D1y (to find hv_bar)
// .a = (unused)
// TODO: Remove myRHS
Texture2D<float4> myRHS : register( t0 );

// .r = N
// .g = E
// .b = S
// .a = W
Texture2D<float4> txH : register( t0 );
Texture2D<float4> txU : register( t1 );
Texture2D<float4> txV : register( t2 );
Texture2D<float4> txC : register( t5 ); // SOON

// normal texture
// r = nX
// g = nY
// b = nZ
// a = unused

Texture2D<float4> txNormal : register( t3 );

// r = wasInudated
Texture2D<float4> txAuxiliary1 : register( t3 );

// r = maxFlowDepth, b = breaking
Texture2D<float4> txAuxiliary2 : register( t4 );

// .r = 1 (w-flux)
// .g = 2 (hu-flux)
// .b = 3 (hv-flux)
// .a = 4 (hc-flux)
Texture2D<float4> txXFlux : register( t2 );
Texture2D<float4> txYFlux : register( t3 );
Texture2D<float4> txXFluxG : register( t14 );
Texture2D<float4> txYFluxG : register( t15 );


// .r = h_bar
// .g = D1x (to find hu_bar)
// .b = D1y (to find hv_bar)
// .a = (unused)

Texture2D<float4> coefMatx : register( t6 );
Texture2D<float4> coefMaty : register( t7 );
Texture2D<float4> D1x : register( t1 );
Texture2D<float4> Xx : register( t2 );

Texture2D<float4> D1y : register( t1 );
Texture2D<float4> Xy : register( t3 );

// .r = w_bar
// .g = hu_bar
// .b = hv_bar
// .a = (unused)
Texture2D<float4> irregularWavesLastReduction : register( t0 );

struct VS_INPUT {
    float2 tex_idx : TEX_IDX;
};

struct VS_OUTPUT {
    float4 pos : SV_POSITION;
    float2 tex_idx : TEX_IDX; // should be cast to integer.
};

struct PASS_0_OUTPUT {
	float4 iniState  : SV_TARGET0;   // {h, hu, hv, hc}
};

struct PASS_1_OUTPUT {
    float4 h  : SV_TARGET0;    // {hN, hE, hS, hW}
    float4 u  : SV_TARGET1;    // {uN, uE, uS, uW}
    float4 v  : SV_TARGET2;    // {vN, vE, vS, vW}
	float4 c  : SV_TARGET3;    // {cN, cE, cS, cW}
    float4 n  : SV_TARGET4;    // {nX, nY, nZ, unused}
	float4 aux: SV_TARGET5;    // (maxFlowDepth, unused, breaking, unused)
	float4 dxdynew : SV_TARGET6;    // (dxnew, dy_new, hbar_x, hbar_y)
	// float4 tempt : SV_TARGET7; //
};

struct PASS_2_OUTPUT {
    float4 xflux : SV_TARGET0;   // {Hx1, Hx2, Hx3, unused}
    float4 yflux : SV_TARGET1;   // {Hy1, Hy2, Hy3, unused}
	float4 xfluxG : SV_TARGET2;   // {Hx1, Hx2, Hx3, unused}
	float4 yfluxG : SV_TARGET3;   // {Hy1, Hy2, Hy3, unused}
	float4 auxiliary : SV_TARGET4; //(MaxDepth, unused, unused, unused). The unused variables will be used for max v, u, and |V| later.
};

struct PASS_2A_OUTPUT {
	float4 dt_local : SV_TARGET0;   // {dt_local_x, dt_local_y, unused, unused}
};

struct PASS_3_OUTPUT {
    float4 newState : SV_TARGET0;   // {h, hu, hv, unused}
    float4 dU_by_dt : SV_TARGET1;   // {dU1/dt, dU2/dt, dU3/dt, unused} U1 is w, U2 and U3 are used to get hu and hv.
	float4 F_G_star : SV_TARGET2;
};

struct ADD_SOLITARY_OUTPUT {
    float4 newState : SV_TARGET0;   // {h, hu, hv, unused}
};

VS_OUTPUT SimVertexShader(VS_INPUT input)
{
    VS_OUTPUT output;
    output.pos.x = input.tex_idx.x * two_over_nx_plus_four - 1;
    output.pos.y = 1 - input.tex_idx.y * two_over_ny_plus_four;
    output.pos.z = 0.5f;
    output.pos.w = 1.0f;
    output.tex_idx = input.tex_idx;
    return output;
}

int3 GetTexIdx(VS_OUTPUT input)
{
    return int3(input.tex_idx.x, input.tex_idx.y, 0);
}

float MinMod(float a, float b, float c)
{
    return (a > 0 && b > 0 && c > 0) ? min(min(a,b),c)
        : (a < 0 && b < 0 && c < 0) ? max(max(a,b),c) : 0;
}

void Reconstruct(float west, float here, float east,
                 out float out_west, out float out_east, out float standard_deviation)
{
    // west, here, east = values of U_bar at j-1, j, j+1 (or k-1, k, k+1)
    // out_west, out_east = reconstructed values of U_west and U_east at (j,k)

	//ST_: YOU MAY WANT TO ADD DISSPATION CORRECTION. LOOK INTO YOUR MATLAB CODE!

	float z1 = TWO_THETA * (here - west);
	float z2 = (east - west);
	float z3 = TWO_THETA * (east - here);
    float dx_grad_over_two = 0.25f * MinMod(z1, z2, z3);

	float mu = 0.5f * (z1 + z2 + z3) / 3.0f;
	standard_deviation = sqrt(((z1 - mu)*(z1 - mu) + (z2 - mu)*(z2 - mu) + (z3 - mu)*(z3 - mu)) / 3.0f);
	out_east = here + dx_grad_over_two;
    out_west = here - dx_grad_over_two;
}

void Reconstruct_Spherical( 			// jewon reconstruct
	float west, float here, float east,
	float d_west, float d_east,
	out float out_west, out float out_east, out float standard_deviation)
{
	const float sL = (here - west) / d_west;
	const float sC = (east - west) / (d_west + d_east);
	const float sR = (east - here) / d_east;

	const float z1 = TWO_THETA * sL;
	const float z2 = 2.0f * sC;
	const float z3 = TWO_THETA * sR;

	const float dx_grad_over_two = 0.25 * MinMod(z1, z2, z3);

	out_west = here - d_west * dx_grad_over_two;
	out_east = here + d_east * dx_grad_over_two;

	const float mu = (z1 + z2 + z3) / 3.0f;
	standard_deviation = sqrt(
		((z1 - mu) * (z1 - mu)
		+ (z2 - mu) * (z2 - mu)
		+ (z3 - mu) * (z3 - mu)) / 3.0f);
}

void ScalarReconstruct(float west, float here, float east,
	out float out_west, out float out_east, out float standard_deviation)
{
	// west, here, east = values of U_bar at j-1, j, j+1 (or k-1, k, k+1)
	// out_west, out_east = reconstructed values of U_west and U_east at (j,k)

	//ST_: YOU MAY WANT TO ADD DISSPATION CORRECTION. LOOK INTO YOUR MATLAB CODE!

	float z1 = 4.0f * (here - west);
	float z2 = (east - west);
	float z3 = 4.0f * (east - here);
	float dx_grad_over_two = 0.25f * MinMod(z1, z2, z3);

	float mu = 0.5f * (z1 + z2 + z3) / 3.0f;
	standard_deviation = sqrt(((z1 - mu)*(z1 - mu) + (z2 - mu)*(z2 - mu) + (z3 - mu)*(z3 - mu)) / 3.0f);

	out_east = here + dx_grad_over_two;
	out_west = here - dx_grad_over_two;
}

void CorrectW(float B_west, float B_east, float w_bar,
              inout float w_west, inout float w_east)
{
    if (w_east < B_east) {
        w_east = B_east;
        w_west = max(B_west, 2 * w_bar - B_east);

    } else if (w_west < B_west) {
        w_east = max(B_east, 2 * w_bar - B_west);
        w_west = B_west;
    }
}

void WetDryFront(float h_west, float h_here, float h_east, out float type)
{
	if (h_here > 0.001) {
		type = 1; // Wet
	}
	else if (h_east > 0.001 || h_west > 0.001) {
		type = 2; // Wet-dry front
	}
	else {
		type = 3; // Dry
	}
}

void CorrectW_rev(float dx, float B_west2, float B_west, float B_here, float B_east, float B_east2, float w_bar, float WL_west, float WL_east, float WR_west, float WR_east, inout float w_west, inout float w_east, inout float h_west, inout float h_east, out float x_star, inout int mod)
{
	float wj;
	float hbar = w_bar - B_here;
	float dxw;
	mod = 0;
	x_star = dx;
	if (w_bar >= B_west && w_bar >= B_east) { // Case 1 : Fully flooded �Ϻ�
		if (w_west >= B_west && w_east >= B_east) { // Case 1A
			h_east = w_east - B_east;
			h_west = w_west - B_west;
			mod = 1;
		}
		else { // Case 1B
			mod = 1;
			if (w_west < B_west) { // Case 1B1
				w_east = 2.0f * w_bar - B_west;
				w_west = B_west;
				h_east = w_east - B_east;
				h_west = w_west - B_west;
			} else if (w_east < B_east) { // Case 1B2
				w_east = B_east;
				w_west = 2.0f * w_bar - B_east;
				h_east = w_east - B_east;
				h_west = w_west - B_west;
			}
		}
	}
	else if (w_bar < B_west && w_bar > B_east) { // Case 2 : Possibly patially flooded
		if (WR_west > B_east && WR_east > B_east2) { // Case 2A : Cell on the right side (i+1) is fully flooded
			w_east = WR_west;
			h_east = w_east - B_east;
			dxw = (w_bar - B_east) / (B_west - B_east) * dx;
			hbar = 0.5f * (w_bar - B_east) * dxw / dx;
			h_west = max(2.0f * hbar - h_east, 0.0f);
			w_west = h_west + B_west;
			x_star = min(2.0f * hbar / h_east, 1.0f) * dx;
			mod = 2;
		}
		else { // Case 2B : Cell on the right side is not fully flooded
/*			wj = B_east + sqrt(2.0f * hbar * abs(B_west - B_east));
*/
			dxw = (w_bar - B_east) / (B_west - B_east) * dx;
			hbar = 0.5f * (w_bar - B_east) * dxw / dx;
			w_east = B_east + sqrt(2.0f * hbar * abs(B_west - B_east));
			h_east = w_east - B_east;
			h_west = 0.0f;
			w_west = h_west + B_west;
			x_star = dxw;
			mod = 3;
		}
	}
	else if (w_bar > B_west && w_bar < B_east) { // Case 3
		if (WL_east > B_west && WL_west > B_west2) { // Case 3A : Cell on the left side (i-1) is fully flooded
			w_west = WL_east;
			h_west = w_west - B_west;
			dxw = (w_bar - B_west) / (B_east - B_west) * dx;
			hbar = 0.5f * (w_bar - B_west) * dxw / dx;
			h_east = max(2.0f * hbar - h_west, 0.0f);
			w_east = h_east + B_east;
			x_star = min(2.0f * hbar / h_west, 1.0f) * dx;
			mod = 2;
		}
		else { // Case 3B : Cell on the left side is not fully flooded
			dxw = (w_bar - B_west) / (B_east - B_west) * dx;
			hbar = 0.5f * (w_bar - B_west) * dxw / dx;
			w_west = B_west + sqrt(2.0f * hbar * abs(B_west - B_east));
			h_west = w_west - B_west;
			h_east = 0.0f;
			w_east = h_east + B_east;
			x_star = dxw;
			mod = 3;
		}
	}
}

void CalcUVC(float4 h, float4 hu, float4 hv, float4 hc, out float4 u, out float4 v, out float4 cc)
{
	// in:  {hN, hE, hS, hW},  {huN, huE, huS, huW},  {hvN, hvE, hvS, hvW}
	// out: {uN, uE, uS, uW},  {vN, vE, vS, vW}
	const float4 h2 = h * h;
	const float4 h4 = h2 * h2;
	const float4 divide_by_h = sqrt(2.0f) * h / sqrt(h4 + max(h4, epsilon));
	//const float4 divide_by_h =  h / max(h2 ,epsilon);
	u = divide_by_h * hu;
	v = divide_by_h * hv;
	cc = divide_by_h * hc;
}

void CalcUVC2(float4 h, float4 hu, float4 hv, float4 hc, out float4 u, out float4 v, out float4 cc)
{
	if (h.r > sqrt(sqrt(epsilon))) {
		u.r = hu.r / h.r;
		v.r = hv.r / h.r;
		cc.r = hc.r / h.r;
	}
	else {
		u.r = 0;
		v.r = 0;
		cc.r = 0;
	}

	if (h.g > sqrt(sqrt(epsilon))) {
		u.g = hu.g / h.g;
		v.g = hv.g / h.g;
		cc.g = hc.g / h.g;
	}
	else {
		u.g = 0;
		v.g = 0;
		cc.g = 0;
	}

	if (h.b > sqrt(sqrt(epsilon))) {
		u.b = hu.b / h.b;
		v.b = hv.b / h.b;
		cc.b = hc.b / h.b;
	}
	else {
		u.b = 0;
		v.b = 0;
		cc.b = 0;
	}

	if (h.a > sqrt(sqrt(epsilon))) {
		u.a = hu.a / h.a;
		v.a = hv.a / h.a;
		cc.a = hc.a / h.a;
	}
	else {
		u.a = 0;
		v.a = 0;
		cc.a = 0;
	}
//	v = 0;
}

float CalcUV_Scalar(float h, float hu, float hv, out float u, out float v)
{
    const float h2 = h * h;
    const float h4 = h2 * h2;
    const float divide_by_h = sqrt(2.0f) * h / sqrt(h4 + max(h4, epsilon));
	//const float divide_by_h =  h / max(h2 , epsilon);
    u = divide_by_h * hu;
    v = divide_by_h * hv;
    return divide_by_h;
}

float CalcUV_Scalar_xy(float hx, float hy, float hu, float hv, out float u, out float v)
{
	const float h2x = hx * hx;
	const float h4x = h2x * h2x;
	const float divide_by_hx = sqrt(2.0f) * hx / sqrt(h4x + max(h4x, epsilon));
	const float h2y = hy * hy;
	const float h4y = h2y * h2y;
	const float divide_by_hy = sqrt(2.0f) * hy / sqrt(h4y + max(h4y, epsilon));
	//const float divide_by_h =  h / max(h2 , epsilon);
	u = divide_by_hx * hu;
	v = divide_by_hy * hv;
	return divide_by_hx;
}

float CalcU_Boundary(float h, float hu)
{
    const float h2 = h * h;
    const float h4 = h2 * h2;

    const float divide_by_h = sqrt(2.0f) * h / sqrt(h4 + max(h4, boundary_epsilon));
	//const float divide_by_h =  h / max(h2 , boundary_epsilon);
    return divide_by_h * hu;
}

float NumericalFlux(float aplus, float aminus, float Fplus, float Fminus, float Udifference) // SOON
{
    if (aplus - aminus != 0) {
        return (aplus * Fminus - aminus * Fplus + aplus * aminus * Udifference) / (aplus - aminus);
    } else {
        return 0;
    }
}

void ScalarAntiDissipation(float uplus, float uminus, float aplus, float aminus, float epsilon, out float phi) {
	float Fr;
	if (aplus != 0 && aminus != 0) {
		if (abs(uplus) >= abs(uminus)) {
			Fr = abs(uplus) / aplus;
		}
		else {
			Fr = abs(uminus) / aminus;
		}
		phi = (Fr + epsilon) / (Fr + 1);
	}
	else if (aplus == 0 || aminus == 0) {
		phi = epsilon;
	}
}

float SoluteInjection(int3 idx, float h, float Cx1, float Cy1, float Cx2, float Cy2, float Ci) // SOON
{
	if (pow(h, 4) > 0 && idx.r >= Cx1 && idx.r <= Cx2 && idx.g >= Cy1 && idx.g <= Cy2)
	{
		return Ci;
	}
	else {
		return 0;
	}
}

// Pass 1 -- Reconstruct h, u, v at the four edges of each cell.
//
// t0: txState
// t1: txBottom
// Output: txH, txU, txV, txNormal
//
// Runs on bulk + first ghost layer either side
PASS_1_OUTPUT Pass1Legacy(VS_OUTPUT input)
{
    // Read in relevant texture values

    const int3 idx = int3(input.tex_idx.x, input.tex_idx.y, 0);

    // in = {w, hu, hv, hc} (cell average)
	const float4 in_here = txState.Load(idx);
	const float4 in_south = txState.Load(idx + int3(0, -1, 0));
	const float4 in_north = txState.Load(idx + int3(0, 1, 0));
	const float4 in_west = txState.Load(idx + int3(-1, 0, 0));
	const float4 in_east = txState.Load(idx + int3(1, 0, 0));
	float in_south2 = txState.Load(idx + int3(0, -2, 0)).r;
	float in_north2 = txState.Load(idx + int3(0, 2, 0)).r;
	float in_west2 = txState.Load(idx + int3(-2, 0, 0)).r;
	float in_east2 = txState.Load(idx + int3(2, 0, 0)).r;

    float4 B;     // {BN, BE, BS, BW}
    B.rg = txBottom.Load(idx).rg;
    B.b = txBottom.Load(idx + int3(0, -1, 0)).r;
    B.a = txBottom.Load(idx + int3(-1, 0, 0)).g;
	float B_west2 = txBottom.Load(idx + int3(-2, 0, 0)).g;
	float B_east2 = txBottom.Load(idx + int3(1, 0, 0)).g;
	float B_south2 = txBottom.Load(idx + int3(0, -2, 0)).r;
	float B_north2 = txBottom.Load(idx + int3(0, 1, 0)).r;
	float B_here = txBottom.Load(idx).b;

	float B_minX = min(B.g, B.a);
	float B_minY = min(B.r, B.b);

	const float4 metric_here = txMetric.Load(idx);
	const float coslat_here = metric_here.r;

	const float dx_global_sph = coslat_here * dx_global;
	const float dy_global_sph = dy_global; 						// jewon reconstruct
	const float inv_dx_global_sph = 1.0f / abs(dx_global_sph);  // jewon reconstruct
	const float inv_dy_global_sph = 1.0f / abs(dy_global_sph);  // jewon reconstruct

    // Reconstruct w, hu and hv at the four cell edges (N, E, S, W)

    float4 w;    // {wN, wE, wS, wW}
    float4 hu;   // {huN, huE, huS, huW}
    float4 hv;   // {hvN, hvE, hvS, hvW}
	float4 hc;   // {hcN, hcE, hcS, hcW} // SOON

	float max_sd2 = 0.0f;
	float temp_sd2 = 0.0f;

    // Reconstruct(in_west.r, in_here.r, in_east.r, w.a, w.g, temp_sd2);
	// max_sd2 = temp_sd2 * one_over_dx;
	// Reconstruct(in_south.r, in_here.r, in_north.r, w.b, w.r, temp_sd2);
    // max_sd2 = atan(max(max_sd2, temp_sd2 * one_over_dy));

	// float4 wL;
	// float4 wR;
	// float4 wD;
	// float4 wU;

	// Reconstruct(in_west2, in_west.r, in_here.r, wL.a, wL.g, temp_sd2);
	// max_sd2 = temp_sd2 * one_over_dx;
	// Reconstruct(in_south2, in_south.r, in_here.r, wD.b, wD.r, temp_sd2);
	// max_sd2 = atan(max(max_sd2, temp_sd2 * one_over_dy));
	// Reconstruct(in_here.r, in_east.r, in_east2, wR.a, wR.g, temp_sd2);
	// max_sd2 = temp_sd2 * one_over_dx;
	// Reconstruct(in_here.r, in_north.r, in_north2, wU.b, wU.r, temp_sd2);
	// max_sd2 = atan(max(max_sd2, temp_sd2 * one_over_dy));

    // Reconstruct(in_west.g, in_here.g, in_east.g, hu.a, hu.g, temp_sd2);
    // Reconstruct(in_south.g, in_here.g, in_north.g, hu.b, hu.r, temp_sd2);

    // Reconstruct(in_west.b, in_here.b, in_east.b, hv.a, hv.g, temp_sd2);
    // Reconstruct(in_south.b, in_here.b, in_north.b, hv.b, hv.r, temp_sd2);

	Reconstruct_Spherical(in_west.r, in_here.r, in_east.r, // jewon reconstruct
						dx_global_sph, dx_global_sph,
						w.a, w.g, temp_sd2);
	max_sd2 = max(max_sd2, temp_sd2);

	Reconstruct_Spherical(in_south.r, in_here.r, in_north.r,
						dy_global_sph, dy_global_sph,
						w.b, w.r, temp_sd2);
	max_sd2 = max(max_sd2, temp_sd2);

	float4 wL;
	float4 wR;
	float4 wD;
	float4 wU;

	Reconstruct_Spherical(in_west2, in_west.r, in_here.r,
						dx_global_sph, dx_global_sph,
						wL.a, wL.g, temp_sd2);
	max_sd2 = max(max_sd2, temp_sd2);

	Reconstruct_Spherical(in_south2, in_south.r, in_here.r,
						dy_global_sph, dy_global_sph,
						wD.b, wD.r, temp_sd2);
	max_sd2 = max(max_sd2, temp_sd2);

	Reconstruct_Spherical(in_here.r, in_east.r, in_east2,
						dx_global_sph, dx_global_sph,
						wR.a, wR.g, temp_sd2);
	max_sd2 = max(max_sd2, temp_sd2);

	Reconstruct_Spherical(in_here.r, in_north.r, in_north2,
						dy_global_sph, dy_global_sph,
						wU.b, wU.r, temp_sd2);
	max_sd2 = max(max_sd2, temp_sd2);

	Reconstruct_Spherical(in_west.g, in_here.g, in_east.g,
						dx_global_sph, dx_global_sph,
						hu.a, hu.g, temp_sd2);

	Reconstruct_Spherical(in_south.g, in_here.g, in_north.g,
						dy_global_sph, dy_global_sph,
						hu.b, hu.r, temp_sd2);

	Reconstruct_Spherical(in_west.b, in_here.b, in_east.b,
						dx_global_sph, dx_global_sph,
						hv.a, hv.g, temp_sd2);

	Reconstruct_Spherical(in_south.b, in_here.b, in_north.b,
						dy_global_sph, dy_global_sph,
						hv.b, hv.r, temp_sd2);

	ScalarReconstruct(in_west.a, in_here.a, in_east.a, hc.a, hc.g, temp_sd2); // SOON
	ScalarReconstruct(in_south.a, in_here.a, in_north.a, hc.b, hc.r, temp_sd2); // SOON

	float4 h;
	float hbar = in_here.r - B_here;
	// float dx_local, dy_local;
	float dx_local_sph, dy_local; // jewon

	float h_here = in_here.r - txBottom.Load(idx).b;
	float h_east = in_east.r - txBottom.Load(idx + int3(1, 0, 0)).b;
	float h_west = in_west.r - txBottom.Load(idx + int3(-1, 0, 0)).b;
	float h_north = in_north.r - txBottom.Load(idx + int3(0, 1, 0)).b;
	float h_south = in_south.r - txBottom.Load(idx + int3(0, -1, 0)).b;

	const float flood_east = in_east.r - max(txBottom.Load(idx).g, txBottom.Load(idx + int3(1, 0, 0)).g);
	const float flood_west = in_west.r - max(txBottom.Load(idx + int3(-1, 0, 0)).g, txBottom.Load(idx + int3(-2, 0, 0)).g);
	const float flood_north = in_north.r - max(txBottom.Load(idx).r, txBottom.Load(idx + int3(0, 1, 0)).r);
	const float flood_south = in_south.r - max(txBottom.Load(idx + int3(0, -1, 0)).r, txBottom.Load(idx + int3(0, -2, 0)).r);

	int WetDryX = 0;
	int WetDryY = 0;
	float minhh = sqrt(sqrt(epsilon));
//	float minhh = epsilon;
//	float minhh = 0;
	if (h_here > 0) {
		WetDryX = 1;
		WetDryY = 1;
	}
	else {
		WetDryX = 0;
		WetDryY = 0;
		if (flood_east > minhh || flood_west > minhh) {
			WetDryX = 1;
		}
		if (flood_north >  minhh || flood_south > minhh) {
			WetDryY = 1;
		}
		if (in_here.r <= B_minX) {
			WetDryX = 0;
		}
		if (in_here.r <= B_minY) {
			WetDryY = 0;
		}
	}

	int mod;
	if (WetDryX == 1) { // Wet or wet-dry front
		// Correct the w values to ensure positivity of h
		CorrectW_rev(dx_global_sph, B_west2, B.a, B_here, B.g, B_east2, in_here.r, wL.a, wL.g, wR.a, wR.g, w.a, w.g, h.a, h.g, dx_local_sph, mod);
	} else {
		// Correct the w values to ensure positivity of h
//		CorrectW(B.a, B.g, in_here.r, w.a, w.g);
//		h.ga = w.ga - B.ga;
		h.ga = 0;
		dx_local_sph = dx_global_sph;
		mod = 0;
	}

	int mod2;
	if (WetDryY == 1) { // Wet or wet-dry front
		// Correct the w values to ensure positivity of h
		CorrectW_rev(dy_global, B_south2, B.b, B_here, B.r, B_north2, in_here.r, wD.b, wD.r, wU.b, wU.r, w.b, w.r, h.b, h.r, dy_local, mod2);
	}
	else {
		// Correct the w values to ensure positivity of h
//		CorrectW(B.b, B.r, in_here.r, w.b, w.r);
//		h.rb = w.rb - B.rb;
		h.rb = 0;
		dy_local = dy_global;
		mod2 = 0;
	}


   // Calculate u and v from h, hu and hv
    PASS_1_OUTPUT output;

	output.h = h;
	float4 u, v;

	CalcUVC2(output.h, hu, hv, hc, output.u, output.v, output.c); // SOON

    // Calculate normal

    float3 normal;
    //normal.x = (w.g - w.a) * one_over_dx;
    //normal.y = (w.r - w.b) * one_over_dy;
    //normal.z = -1;
    // normal.x = (in_west.r - in_east.r) * one_over_dx;
	// normal.y = (in_south.r - in_north.r) * one_over_dy;
	normal.x = (in_west.r - in_east.r) * inv_dx_global_sph;  // jewon reconstruct
	normal.y = (in_south.r - in_north.r) * inv_dy_global_sph;// jewon reconstruct
    normal.z = 2;
	normal = normalize(normal);

	float maxInundatedDepth = max((h.r + h.g + h.b + h.a)/4.0f, txAuxiliary1.Load(idx).r);

    output.n = float4(normal.x, normal.y, normal.z, 0);

	float breaking_white = txAuxiliary1.Load(idx).a;
    // output.aux = float4(maxInundatedDepth, 0, max_sd2, breaking_white);
	output.aux = float4(maxInundatedDepth, 0, atan(max_sd2), breaking_white); // jewon reconstruct
	output.dxdynew = float4(dx_local_sph, dy_local, 0.5f * (h.g + h.a) * dx_local_sph / dx_global_sph, 0.5f * (h.r + h.b) * dy_local / dy_global); // dxnew, dynew, hx, hy
//	output.tempt = float4(max(txBottom.Load(idx).g, txBottom.Load(idx + int3(1, 0, 0)).g) - 0.35f, 0, 0, 0);
	// output.tempt = float4(dy_local, 0, 0, 0);
//	output.tempt = float4(0.5f*(txBottom.Load(idx).b+txBottom.Load(idx+int3(1,0,0)).b), 0, 0, 0);
	return output;
}

// WebGPU NLSW wet/dry port (Pass0/Pass1, plynett/plynett.github.io).
// HLSL-only trial: use upstream default characteristic depth and minimum depth.
// These are independent of the legacy fourth-power velocity epsilon.
static const float WEBGPU_BASE_DEPTH = 20.0f;
static const float WEBGPU_MIN_DEPTH = 0.005f;
static const float WEBGPU_DELTA = min(WEBGPU_MIN_DEPTH, WEBGPU_BASE_DEPTH / 5000.0f);
static const float WEBGPU_EPSILON = WEBGPU_DELTA * WEBGPU_DELTA;

// Common interface bed for both adjacent cells. At a dry front, prevent
// a dry high cell from supplying artificial face water over a lower bed.
// In the fully wet region, preserve the original staggered face bed.
float WebInterfaceBed(float faceBed,float bedA,float bedB,float wA,float wB)
{
    if (wA-bedA<=WEBGPU_DELTA) faceBed=max(faceBed,bedA);
    if (wB-bedB<=WEBGPU_DELTA) faceBed=max(faceBed,bedB);
    return faceBed;
}

float4 WebInterfaceBeds(float3 bottom,float4 adjacentBeds,float4 adjacentW,
                        float centreW,float southFace,float westFace)
{
    const float4 face=float4(bottom.r,bottom.g,southFace,westFace);
    return float4(
        WebInterfaceBed(face.r,bottom.b,adjacentBeds.r,centreW,adjacentW.r),
        WebInterfaceBed(face.g,bottom.b,adjacentBeds.g,centreW,adjacentW.g),
        WebInterfaceBed(face.b,bottom.b,adjacentBeds.b,centreW,adjacentW.b),
        WebInterfaceBed(face.a,bottom.b,adjacentBeds.a,centreW,adjacentW.a));
}

float2 WebReconstruct(float a, float b, float c, float theta2, float distance)
{
    // Physical-distance limiter: same uniform-grid reconstruction as WGSL.
    const float d = max(abs(distance), 1.0e-6f);
    const float slope = 0.25f * MinMod(theta2*(b-a)/d, (c-a)/d, theta2*(c-b)/d);
    return float2(b-d*slope,b+d*slope);
}

float4 WebFaces(float4 south,float4 north,float4 west,float4 east,float4 here,
                int component,float theta2,float dx,float dy)
{
    const float2 x=WebReconstruct(west[component],here[component],east[component],theta2,dx);
    const float2 y=WebReconstruct(south[component],here[component],north[component],theta2,dy);
    return float4(y.y,x.y,y.x,x.x);
}

PASS_1_OUTPUT Pass1(VS_OUTPUT input)
{
    // The BSNQ experimental solver retains its original reconstruction.
    if (isBoussinesq != 0) return Pass1Legacy(input);

    const int3 idx=GetTexIdx(input);
    const int3 N=int3(0,1,0), E=int3(1,0,0);
    const float4 here=txState.Load(idx);
    const float4 south=txState.Load(idx-N), north=txState.Load(idx+N);
    const float4 west=txState.Load(idx-E), east=txState.Load(idx+E);
    const float3 bottom=txBottom.Load(idx);
    const float4 beds=float4(txBottom.Load(idx+N).b,txBottom.Load(idx+E).b,
                            txBottom.Load(idx-N).b,txBottom.Load(idx-E).b);
    const float4 hnear=float4(north.r,east.r,south.r,west.r)-beds;
    const float minNear=min(min(hnear.r,hnear.g),min(hnear.b,hnear.a));
    const float wetdry=min(here.r-bottom.b,minNear);
    const float dx=max(abs(txMetric.Load(idx).r*dx_global),1.0e-6f);
    const float dy=max(abs(dy_global),1.0e-6f);
    PASS_1_OUTPUT output=(PASS_1_OUTPUT)0;
    // aux.g was unused: carry min(txHnear) from upstream Pass0 to Pass2
    // without introducing a texture or changing the C++ bindings.
    output.aux=float4(txAuxiliary1.Load(idx).r,minNear,0,txAuxiliary1.Load(idx).a);
    output.n=float4(normalize(float3((west.r-east.r)/dx,(south.r-north.r)/dy,2.0f)),0);
    output.dxdynew=float4(dx,dy,0,0); // compatibility output, no subcell geometry
    if (here.r-bottom.b<=WEBGPU_DELTA && minNear<=WEBGPU_DELTA &&
        max(max(hnear.r,hnear.g),max(hnear.b,hnear.a))<=WEBGPU_DELTA)
        return output;

    const float ramp=saturate(wetdry/(0.02f*WEBGPU_BASE_DEPTH));
    const float theta2=lerp(2.0f,TWO_THETA,ramp);
    const float4 adjacentW=float4(north.r,east.r,south.r,west.r);
    const float4 bedFace=WebInterfaceBeds(bottom,beds,adjacentW,here.r,
                                          txBottom.Load(idx-N).r,txBottom.Load(idx-E).g);
    float4 w=WebFaces(south,north,west,east,here,0,theta2,dx,dy);
    // A dry cell has no reconstructed water wedge from its bed elevation.
    if (here.r-bottom.b<=WEBGPU_DELTA) w=here.rrrr;
    const float4 hu=WebFaces(south,north,west,east,here,1,theta2,dx,dy);
    const float4 hv=WebFaces(south,north,west,east,here,2,theta2,dx,dy);
    const float4 hc=WebFaces(south,north,west,east,here,3,theta2,dx,dy);
    const float4 h=max(w-bedFace,0.0f);
    float4 dB=0;
    if (wetdry<=WEBGPU_EPSILON) dB=0.5f*abs(bottom.b-beds);
    const float4 h2=h*h;
    const float4 invH=2.0f*h/(h2+max(h2,max(WEBGPU_EPSILON,dB)));
    float4 u=invH*hu, v=invH*hv;
    const float4 Fr=sqrt((u*u+v*v)*invH/g);
    const float FrMax=max(max(Fr.r,Fr.g),max(Fr.b,Fr.a));
    const float slope=max(abs(beds.g-beds.a)/(2.0f*dx),abs(beds.r-beds.b)/(2.0f*dy));
    const float allowed=3.0f/max(1.0f,slope);
    if (FrMax>allowed) { u*=allowed/FrMax; v*=allowed/FrMax; }
    output.h=h; output.u=u; output.v=v; output.c=invH*hc;
    output.aux.r=max(dot(h,float4(0.25f,0.25f,0.25f,0.25f)),output.aux.r);
    // Keep the visualization slope indicator in physical units.
    output.aux.b=atan(max(abs(east.r-west.r)/(2.0f*dx),abs(north.r-south.r)/(2.0f*dy)));
    output.dxdynew.zw=float2(0.5f*(h.g+h.a),0.5f*(h.r+h.b));
    return output;
}

// Pass 2 -- Calculate fluxes
//
// t0: txH
// t1: txU
// t2: txV
// t3: normal_tex
//
// Output: txXFlux and txYFlux
//
// Runs on bulk + first ghost layer to west and south only
PASS_2_OUTPUT Pass2Legacy( VS_OUTPUT input )
{
    const int3 idx = GetTexIdx(input);

    const float2 h_here = txH.Load(idx).rg;                 // {hN, hE}   evaluated here
    const float hW_east = txH.Load(idx + int3(1,0,0)).a;    // hW evaluated at (j+1, k)
    const float hS_north = txH.Load(idx + int3(0,1,0)).b;   // hS evaluated at (j, k+1)

	const float2 u_here = txU.Load(idx).rg;
	const float uW_east = txU.Load(idx + int3(1,0,0)).a;
    const float uS_north = txU.Load(idx + int3(0,1,0)).b;

    const float2 v_here = txV.Load(idx).rg;
    const float vW_east = txV.Load(idx + int3(1,0,0)).a;
    const float vS_north = txV.Load(idx + int3(0,1,0)).b;

	const float2 c_here = txC.Load(idx).rg; // SOON
	const float cW_east = txC.Load(idx + int3(1, 0, 0)).a; // SOON
	const float cS_north = txC.Load(idx + int3(0, 1, 0)).b; // SOON

	// const float4 metric_here = txMetric.Load(idx); // jewon

	// const float seclat_here = metric_here.b; // jewon
	// const float seclat_east = metric_east.b; // jewon
	// const float seclat_xface = 0.5f * (seclat_here + seclat_east); // jewon

    // compute wave speeds
    const float2 cNE = sqrt((g * h_here.rg));    // {cN, cE} evaluated here ?? ST_: I removed a max (0,h) here. Correction step makes sure that h is positive. If it is not, then there is a mistake in the modeling.
    const float cW = sqrt((g * hW_east));        // cW evaluated at (j+1, k)
    const float cS = sqrt((g * hS_north));       // cS evaluated at (j, k+1)

    // compute propagation speeds

	const float aplus = max(max(u_here.g + cNE.g, uW_east + cW), 0);
	const float aminus = min(min(u_here.g - cNE.g, uW_east - cW), 0);
	const float bplus = max(max(v_here.r + cNE.r, vS_north + cS), 0);
	const float bminus = min(min(v_here.r - cNE.r, vS_north - cS), 0);

	float phix, phiy;

	const float Ceps = pow(10, -8);
	float AntiOn = 1;
	if (AntiOn == 1) {
		ScalarAntiDissipation(uW_east, u_here.g, cNE.g, cW, Ceps, phix);
		ScalarAntiDissipation(vS_north, v_here.r, cNE.r, cS, Ceps, phiy);
	}
	else {
		phix = 1.0f; phiy = 1.0f;
	}

	// compute fluxes
    PASS_2_OUTPUT output = (PASS_2_OUTPUT) 0;

	output.xflux.r = NumericalFlux(aplus,
		aminus,
		hW_east * uW_east,
		h_here.g * u_here.g,
		0);

	output.xflux.g = NumericalFlux(aplus,
		aminus,
		hW_east * (uW_east * uW_east),
		h_here.g * (u_here.g * u_here.g),
		0);

	output.xflux.b = NumericalFlux(aplus,
		aminus,
		hW_east * uW_east * vW_east,
		h_here.g * u_here.g * v_here.g,
		0);

	output.xflux.a = NumericalFlux(aplus,
		aminus,
		hW_east * uW_east * cW_east,
		h_here.g * u_here.g * c_here.g,
		0);

	output.yflux.r = NumericalFlux(bplus,
		bminus,
		hS_north * vS_north,
		h_here.r * v_here.r,
		0);

	output.yflux.g = NumericalFlux(bplus,
		bminus,
		hS_north * uS_north * vS_north,
		h_here.r * u_here.r * v_here.r,
		0);

	output.yflux.b = NumericalFlux(bplus,
		bminus,
		hS_north * (vS_north * vS_north),
		h_here.r * (v_here.r * v_here.r),
		0);

	output.yflux.a = NumericalFlux(bplus,
		bminus,
		hS_north * vS_north * cS_north,
		h_here.r * v_here.r * c_here.r,
		0); // SOON

	output.xfluxG.r = NumericalFlux(aplus,
		aminus,
		0,
		0,
		hW_east - h_here.g);

	output.xfluxG.g = NumericalFlux(aplus,
		aminus,
		(hW_east * (half_g * hW_east)),
		(h_here.g * (half_g * h_here.g)),
		(hW_east * uW_east - h_here.g * u_here.g));

	output.xfluxG.b = NumericalFlux(aplus,
		aminus,
		0,
		0,
		hW_east * vW_east - h_here.g * v_here.g);

	output.xfluxG.a = NumericalFlux(aplus,
		aminus,
		0,
		0,
		phix * (hW_east * cW_east - h_here.g * c_here.g));

	output.yfluxG.r = NumericalFlux(bplus,
		bminus,
		0,
		0,
		hS_north - h_here.r);

	output.yfluxG.g = NumericalFlux(bplus,
		bminus,
		0,
		0,
		hS_north * uS_north - h_here.r * u_here.r);

	output.yfluxG.b = NumericalFlux(bplus,
		bminus,
		hS_north * (half_g * hS_north),
		h_here.r * (half_g * h_here.r),
		hS_north * vS_north - h_here.r * v_here.r);

	output.yfluxG.a = NumericalFlux(bplus,
		bminus,
		0,
		0,
		phiy * (hS_north * cS_north - h_here.r * c_here.r)); // SOON

	float breaking_white = txAuxiliary2.Load(idx).a;

	breaking_white *= pow(abs(whiteWaterDecayRate),dt);

	// max_sd2 (i.e. b) varies in every time step, unlike r0
	output.auxiliary = float4(txAuxiliary2.Load(idx).r, 0, txAuxiliary2.Load(idx).b, breaking_white);
    return output;
}

// WebGPU wet/dry central-upwind flux + original conservative pressure flux.
PASS_2_OUTPUT Pass2(VS_OUTPUT input)
{
    if (isBoussinesq != 0) return Pass2Legacy(input);
    const int3 idx=GetTexIdx(input), east=idx+int3(1,0,0), north=idx+int3(0,1,0);
    const float2 h=txH.Load(idx).rg, u=txU.Load(idx).rg, v=txV.Load(idx).rg, c=txC.Load(idx).rg;
    const float he=txH.Load(east).a, hn=txH.Load(north).b;
    const float ue=txU.Load(east).a, un=txU.Load(north).b;
    const float ve=txV.Load(east).a, vn=txV.Load(north).b;
    const float ce=txC.Load(east).a, cn=txC.Load(north).b;
    const float2 wave=sqrt(g*h);
    const float we=sqrt(g*he), wn=sqrt(g*hn);
    const float ap=max(0.0f,max(u.g+wave.g,ue+we)), am=min(0.0f,min(u.g-wave.g,ue-we));
    const float bp=max(0.0f,max(v.r+wave.r,vn+wn)), bm=min(0.0f,min(v.r-wave.r,vn-wn));
    const bool nearDry=txAuxiliary2.Load(idx).g<=WEBGPU_DELTA;
    const float phi=nearDry?1.0f:0.5f;
    const float4 leftX=h.g*float4(1,u.g,v.g,c.g), rightX=he*float4(1,ue,ve,ce);
    const float4 leftY=h.r*float4(1,u.r,v.r,c.r), rightY=hn*float4(1,un,vn,cn);
    float4 jumpX=rightX-leftX,jumpY=rightY-leftY;
    if (nearDry) {jumpX.r=0; jumpY.r=0;}
    jumpX.a*=phi; jumpY.a*=phi;
    PASS_2_OUTPUT output=(PASS_2_OUTPUT)0;
    [unroll] for(int k=0;k<4;++k) {
        output.xflux[k]=NumericalFlux(ap,am,ue*rightX[k],u.g*leftX[k],jumpX[k]);
        output.yflux[k]=NumericalFlux(bp,bm,vn*rightY[k],v.r*leftY[k],jumpY[k]);
    }
    // Retain the conservative hydrostatic pressure flux. The advective
    // flux above already contains the complete central-upwind state jump,
    // so the pressure-only flux must NOT add a second dissipative jump.
    output.xfluxG.g=NumericalFlux(ap,am,half_g*he*he,half_g*h.g*h.g,0.0f);
    output.yfluxG.b=NumericalFlux(bp,bm,half_g*hn*hn,half_g*h.r*h.r,0.0f);
    const float4 aux=txAuxiliary2.Load(idx);
    output.auxiliary=float4(aux.r,0,aux.b,aux.a*pow(abs(whiteWaterDecayRate),dt));
    return output;
}

// Pass 2A -- Calculate local time steps
//
// t0: w
// t1: B
// t2: xflux
// t3: yflux
//
// Output: local time steps (dtx, dty)
//
// Runs on bulk + first ghost layer to west and south only
PASS_2A_OUTPUT Pass2A(VS_OUTPUT input)
{
    // Keep the existing render target and draw call for this HLSL-only trial.
    if (isBoussinesq == 0) {
        PASS_2A_OUTPUT uniformStep=(PASS_2A_OUTPUT)0;
        uniformStep.dt_local=float4(dt,dt,0,0);
        return uniformStep;
    }

	const int3 idx = GetTexIdx(input);

	const float4 xflux_here = txXFlux.Load(idx); // SOON
	const float4 xflux_east = txXFlux.Load(idx + int3(+1, 0, 0)); // SOON
	const float4 xflux_west = txXFlux.Load(idx + int3(-1, 0, 0)); // SOON
	const float4 yflux_here = txYFlux.Load(idx); // SOON
	const float4 yflux_north = txYFlux.Load(idx + int3(0, +1, 0)); // SOON
	const float4 yflux_south = txYFlux.Load(idx + int3(0, -1, 0)); // SOON

	const float4 xflux_northR = txXFlux.Load(idx + int3(0, +1, 0)); // SOON
	const float4 xflux_northL = txXFlux.Load(idx + int3(-1, +1, 0)); // SOON
	const float4 yflux_eastU = txYFlux.Load(idx + int3(+1, 0, 0)); // SOON
	const float4 yflux_eastD = txYFlux.Load(idx + int3(+1, -1, 0)); // SOON

	const float dx_local_sph = txDXDYnew.Load(idx).r;
	const float dy_local = txDXDYnew.Load(idx).g;
	// const float dx_localR = txDXDYnew.Load(idx + int3(+1, 0, 0)).r;
	// const float dy_localR = txDXDYnew.Load(idx + int3(+1, 0, 0)).g;
	// const float dx_localU = txDXDYnew.Load(idx + int3(0, +1, 0)).r;
	// const float dy_localU = txDXDYnew.Load(idx + int3(0, +1, 0)).g;

	const float hx = txDXDYnew.Load(idx).b;
	const float hy = txDXDYnew.Load(idx).a;
	const float hRx = txDXDYnew.Load(idx + int3(+1, 0, 0)).b; // SOON
	const float hRy = txDXDYnew.Load(idx + int3(+1, 0, 0)).a; // SOON
	const float hUx = txDXDYnew.Load(idx + int3(0, +1, 0)).b; // SOON
	const float hUy = txDXDYnew.Load(idx + int3(0, +1, 0)).a; // SOON

	const float coslat_here  = txMetric.Load(idx).r;
	// const float coslat_east  = txMetric.Load(idx + int3(+1, 0, 0)).r;
	// const float coslat_north = txMetric.Load(idx + int3(0, +1, 0)).r;

	const float dx_global_sph = coslat_here * dx_global;
	// const float dx_global_sph_east  = coslat_east * dx_global;
	// const float dx_global_sph_north = coslat_north * dx_global;

	// float tdrainX, tdrainY;
	// if (hx * dx_global >= hy * dy_global) {
	// 	tdrainY = (hy * dy_global) / (max(xflux_here.r, 0) + max(-xflux_west.r, 0) + max(yflux_here.r, 0) + max(-yflux_south.r, 0));
	// 	tdrainX = tdrainY + max(hx * dx_global - hy * dy_global, 0) / (max(xflux_here.r, 0) + max(- xflux_west.r, 0));
	// }
	// else {
	// 	tdrainX = hx * dx_global / (max(xflux_here.r, 0) + max(-xflux_west.r, 0) + max(yflux_here.r, 0) + max(-yflux_south.r, 0));
	// 	tdrainY = tdrainX + max(hy * dy_global - hx * dx_global, 0) / (max(yflux_here.r, 0) + max(- yflux_south.r, 0));
	// }

	float tdrainX, tdrainY;
	if (hx  * dx_global_sph >= hy  * dy_global) {
		tdrainY = hy  * dy_global / (max(xflux_here.r, 0) + max(-xflux_west.r, 0) + max(yflux_here.r, 0) + max(-yflux_south.r, 0));
		tdrainX = tdrainY + max(hx  * dx_global_sph - hy  * dy_global, 0) / (max(xflux_here.r, 0) + max(-xflux_west.r, 0));
	}
	else {
		tdrainX = hx  * dx_global_sph / (max(xflux_here.r, 0) + max(-xflux_west.r, 0) + max(yflux_here.r, 0) + max(-yflux_south.r, 0));
		tdrainY = tdrainX + max(hy  * dy_global - hx  * dx_global_sph, 0) / (max(yflux_here.r, 0) + max(-yflux_south.r, 0));
	}

	// float tdrainRX, tdrainRY;
	// if (hRx * dx_global >= hRy * dy_global) {
	// 	tdrainRY = (hRy * dy_global) / (max(xflux_east.r, 0) + max(-xflux_here.r, 0) + max(yflux_eastU.r, 0) + max(-yflux_eastD.r, 0));
	// 	tdrainRX = tdrainRY + max(hRx * dx_global - hRy * dy_global, 0) / (max(xflux_east.r, 0) + max(-xflux_here.r, 0));
	// }
	// else {
	// 	tdrainRX = (hRx * dx_global) / (max(xflux_east.r, 0) + max(-xflux_here.r, 0) + max(yflux_eastU.r, 0) + max(-yflux_eastD.r, 0));
	// 	tdrainRY = tdrainRX + max(hRy * dy_global - hRx * dx_global, 0) / (max(yflux_eastU.r, 0) + max(-yflux_eastD.r, 0));
	// }

	float tdrainRX, tdrainRY;
	if (hRx * dx_global_sph >= hRy * dy_global) {
		tdrainRY = hRy * dy_global / (max(xflux_east.r, 0) + max(-xflux_here.r, 0) + max(yflux_eastU.r, 0) + max(-yflux_eastD.r, 0));
		tdrainRX = tdrainRY + max(hRx * dx_global_sph - hRy * dy_global, 0) / (max(xflux_east.r, 0) + max(-xflux_here.r, 0));
	}
	else {
		tdrainRX = hRx * dx_global_sph / (max(xflux_east.r, 0) + max(-xflux_here.r, 0) + max(yflux_eastU.r, 0) + max(-yflux_eastD.r, 0));
		tdrainRY = tdrainRX + max(hRy * dy_global - hRx * dx_global_sph, 0) / (max(yflux_eastU.r, 0) + max(-yflux_eastD.r, 0));
	}

	// float tdrainUX, tdrainUY;
	// if (hUx * dx_global >= hUy * dy_global) {
	// 	tdrainUY = hUy * dy_global / (max(xflux_northR.r, 0) + max(-xflux_northL.r, 0) + max(yflux_north.r, 0) + max(-yflux_here.r, 0));
	// 	tdrainUX = tdrainUY + max(hUx * dx_global - hUy * dy_global, 0) / (max(xflux_northR.r, 0) + max(-xflux_northL.r, 0));
	// }
	// else {
	// 	tdrainUX = hUx * dx_global / (max(xflux_northR.r, 0) + max(-xflux_northL.r, 0) + max(yflux_north.r, 0) + max(-yflux_here.r, 0));
	// 	tdrainUY = tdrainUX + max(hUy * dy_global - hUx * dx_global, 0) / (max(yflux_north.r, 0) + max(-yflux_here.r, 0));
	// }

	float tdrainUX, tdrainUY;
	if (hUx * dx_global_sph >= hUy * dy_global) {
		tdrainUY = hUy * dy_global / (max(xflux_northR.r, 0) + max(-xflux_northL.r, 0) + max(yflux_north.r, 0) + max(-yflux_here.r, 0));
		tdrainUX = tdrainUY + max(hUx * dx_global_sph - hUy * dy_global, 0) / (max(xflux_northR.r, 0) + max(-xflux_northL.r, 0));
	}
	else {
		tdrainUX = hUx * dx_global_sph / (max(xflux_northR.r, 0) + max(-xflux_northL.r, 0) + max(yflux_north.r, 0) + max(-yflux_here.r, 0));
		tdrainUY = tdrainUX + max(hUy * dy_global - hUx * dx_global_sph, 0) / (max(yflux_north.r, 0) + max(-yflux_here.r, 0));
	}

	float dtx = dt;
	float dty = dt;
	// if (dx_local < dx_global) {
	if (dx_local_sph < dx_global_sph) {
		if (xflux_here.r > 0) {
			dtx = min(dt, tdrainX);
		}
		else if (xflux_here.r < 0) {
			dtx = min(dt, tdrainRX);
		}
	}

	if (dy_local < dy_global) {
		if (yflux_here.r > 0) {
			dty = min(dt, tdrainY);
		}
		else if (yflux_here.r < 0) {
			dty = min(dt, tdrainUY);
		}
	}

	// compute fluxes
	PASS_2A_OUTPUT output = (PASS_2A_OUTPUT)0;
	output.dt_local = float4(dtx, dty, 0, 0);
//	output.dt_local = float4(dt, dt, 0, 0);

	return output;

}

float FrictionCalc(float hu, float hv, float h)
{
	float f = friction;
	const float divide_by_h = sqrt(2.0f) * h / sqrt(pow(h,4) + max(pow(h,4), epsilon));
	if(isManning == 1)
	{
		f = g * friction*friction * pow(abs(divide_by_h),0.3333f);
	}
	return    f * sqrt(hu*hu + hv*hv) * divide_by_h * divide_by_h;
}

// Returns the coefficient for Y in our AdamsBashforth third order
// time integration with variable time-step.
// .r = coefficient for Y ^ (n - 0)
// .g = coefficient for Y ^ (n - 1)
// .b = coefficient for Y ^ (n - 2)
float3 AdamsBashforthCoef(float dt_n, float dt_n_minus_1, float dt_n_minus_2) {
	float3 coef;
	coef.r = (dt_n / dt_n_minus_1) * ((2 * dt_n + 6 * dt_n_minus_1 + 3 * dt_n_minus_2) / (dt_n_minus_1 + dt_n_minus_2)) + 6;
	coef.g = -(dt_n / dt_n_minus_1) * ((2 * dt_n + 3 * dt_n_minus_1 + 3 * dt_n_minus_2) / (dt_n_minus_2));
	coef.b = (dt_n / dt_n_minus_2) * ((2 * dt_n + 3 * dt_n_minus_1) / (dt_n_minus_1 + dt_n_minus_2));
	return coef;
}

// Returns the second order backward derivative at dt_n.
float SecondOrderBackward(float y_n, float y_n_minus_1, float y_n_minus_2, float dt_n, float dt_n_minus_1, float dt_n_minus_2) {
	float3 coef;
	coef.r = (2*dt_n_minus_1 + dt_n_minus_2)/(dt_n_minus_1 * (dt_n_minus_1 + dt_n_minus_2));
	coef.g = -(dt_n_minus_1 + dt_n_minus_2)/(dt_n_minus_1 * dt_n_minus_2);
	coef.b = (dt_n_minus_1)/(dt_n_minus_2 * (dt_n_minus_1 + dt_n_minus_2));
	return (coef.r * y_n) + (coef.g * y_n_minus_1) + (coef.b * y_n_minus_2);
}

// Returns the second order central derivative at dt_n_minus_1.
float SecondOrderCentral(float y_n, float y_n_minus_1, float y_n_minus_2, float dt_n, float dt_n_minus_1, float dt_n_minus_2) {
	float3 coef;
	coef.r = (dt_n_minus_2) / (dt_n_minus_1 * (dt_n_minus_1 + dt_n_minus_2));
	coef.g = (dt_n_minus_1 - dt_n_minus_2) / (dt_n_minus_1 * dt_n_minus_2);
	coef.b = -(dt_n_minus_1) / (dt_n_minus_2 * (dt_n_minus_1 + dt_n_minus_2));
	return (coef.r * y_n) + (coef.g * y_n_minus_1) + (coef.b * y_n_minus_2);
}

// Returns the second order forward derivatives at dt_n_minus_2.
float SecondOrderForward(float y_n, float y_n_minus_1, float y_n_minus_2, float dt_n, float dt_n_minus_1, float dt_n_minus_2) {
	float3 coef;
	coef.r = -(dt_n_minus_2) / (dt_n_minus_1 * (dt_n_minus_1 + dt_n_minus_2));
	coef.g = (dt_n_minus_1 + dt_n_minus_2) / (dt_n_minus_1 * dt_n_minus_2);
	coef.b = -(dt_n_minus_1 + 2*dt_n_minus_2) / (dt_n_minus_2 * (dt_n_minus_1 + dt_n_minus_2));
	return (coef.r * y_n) + (coef.g * y_n_minus_1) + (coef.b * y_n_minus_2);
}

// Returns the second order derivatives of hte given variable.
// .r = dy/dt at t_n (backward)
// g. = dy/dt at t_n_minus_1 (central)
// b. = dy/dt at t_n_minus_2 (forward)
float3 SecondOrderDerivatives(float y_n, float y_n_minus_1, float y_n_minus_2, float dt_n, float dt_n_minus_1, float dt_n_minus_2) {
	float3 derivatives;
	derivatives.r = SecondOrderBackward(y_n, y_n_minus_1, y_n_minus_2, dt_n, dt_n_minus_1, dt_n_minus_2);
	derivatives.g = SecondOrderCentral(y_n, y_n_minus_1, y_n_minus_2, dt_n, dt_n_minus_1, dt_n_minus_2);
	derivatives.b = SecondOrderForward(y_n, y_n_minus_1, y_n_minus_2, dt_n, dt_n_minus_1, dt_n_minus_2);
	return derivatives;
}

/*
// === Diagnostics (directional split) ===
// input: xflux(t0), yflux(t1), xfluxG(t2), yfluxG(t3)
// output RGBA: [hu_x, hu_y, hv_x, hv_y]
// Jewon

Texture2D<float4> XFlux  : register( t0 );
Texture2D<float4> YFlux  : register( t1 );
Texture2D<float4> XFluxG : register( t2 );
Texture2D<float4> YFluxG : register( t3 );

struct VSOut { float2 tex : TEXCOORD0; };

float ddx_center(float vR, float vL) { return 0.5f * one_over_dx * (vR - vL); }
float ddy_center(float vU, float vD) { return 0.5f * one_over_dy * (vU - vD); }

float4 SimDiagnostics_XY( VSOut IN ) : SV_Target0
{
    int2 ij = int2(IN.tex);

    // neighbor flux
    float4 fxL = XFlux.Load(int3(ij + int2(-1,0), 0));
    float4 fxC = XFlux.Load(int3(ij			 , 0));
    float4 fxR = XFlux.Load(int3(ij + int2(+1,0), 0));

    float4 fyD = YFlux.Load(int3(ij + int2(0,-1), 0));
    float4 fyC = YFlux.Load(int3(ij			 , 0));
    float4 fyU = YFlux.Load(int3(ij + int2(0,+1), 0));

    // Pressure flux
    float4 fxGL = XFluxG.Load(int3(ij + int2(-1,0), 0) );
    float4 fxGR = XFluxG.Load(int3(ij + int2(+1,0), 0) );
    float4 fyGD = YFluxG.Load(int3(ij + int2(0,-1), 0) );
    float4 fyGU = YFluxG.Load(int3(ij + int2(0,+1), 0) );

    // direction contribution
    float hu_x = - ddx_center( (fxR.g + fxGR.g), (fxL.g + fxGL.g) ); // -dx(F_hu^x_total)
    float hu_y = - ddy_center( fyU.g, fyD.g );                       // -dy(F_hu^y_total) (adv)
    float hv_x = - ddx_center( fxR.b, fxL.b );                       // -dx(F_hv^x_total) (adv)
    float hv_y = - ddy_center( (fyU.b + fyGU.b), (fyD.b + fyGD.b) ); // -dy(F_hv^y_total)

    return float4(hu_x, hu_y, hv_x, hv_y);
}
*/

// Pass 3 -- Do timestep and calculate new w_bar, hu_bar, hv_bar.
//
// t0: txState
// t1: txBottom
// t2: txXFlux
// t3: txYFlux
// Output: New txState
//
// Runs on interior points only
// Interior correction from WebGPU BoundaryPass, adapted to the existing
// Pass3 output: neighbours are from the input state, not the updated field.
// A separate post-update pass is required for exact upstream ordering.
float4 WebWetDryCorrect(float4 state,float bed,float4 neighboursW,float4 neighboursB,
                        bool interior)
{
    const float4 neighbourH=neighboursW-neighboursB;
    const float4 cut=max(WEBGPU_DELTA,abs(bed-neighboursB));
    const float4 wet=float4(neighbourH.r>cut.r?1:0,neighbourH.g>cut.g?1:0,
                            neighbourH.b>cut.b?1:0,neighbourH.a>cut.a?1:0);
    const float count=dot(wet,float4(1,1,1,1));
    if (interior && state.r-bed>WEBGPU_DELTA) {
        if (count==0) state=float4(bed<=seaLevel?max(state.r,bed):bed,0,0,0);
        else if (count==1) state=float4(dot(wet,neighboursW),0,0,0);
    }
    if (state.r-bed<=WEBGPU_DELTA)
        state=float4(bed<=seaLevel?max(state.r,bed):bed,0,0,0);
    return state;
}

PASS_3_OUTPUT Pass3Predictor( VS_OUTPUT input )
{
    const int3 idx = GetTexIdx(input);

	const float time_now = F_G_star_oldGradients.Load(idx).a + dt;

	const float3 B_here = txBottom.Load(idx); //north, east, here
	const float BX_west = txBottom.Load(idx + int3(-1,0,0)).g;
    const float BY_south = txBottom.Load(idx + int3(0,-1,0)).r;

	const float B_min = min(min(min(B_here.r, B_here.g), BX_west), BY_south);

	const float4 in_state_here = txState.Load(idx);   // w, hu and hv, hc (cell avgs, evaluated here) // SOON
	const float4 in_state_right = txState.Load(idx + int3(+1, 0, 0));   // w, hu and hv, hc at right cell (cell avgs, evaluated here) // SOON
	const float4 in_state_left = txState.Load(idx + int3(-1, 0, 0));   // w, hu and hv, hc at left cell (cell avgs, evaluated here) // SOON
	const float4 in_state_up = txState.Load(idx + int3(0, +1, 0));   // w, hu and hv, hc at up cell (cell avgs, evaluated here) // SOON
	const float4 in_state_down = txState.Load(idx + int3(0, -1, 0));   // w, hu and hv, hc at down cell (cell avgs, evaluated here) // SOON
	const float4 in_state_up_left = txState.Load(idx + int3(-1, +1, 0));
	const float4 in_state_up_right = txState.Load(idx + int3(+1, +1, 0));
	const float4 in_state_down_left = txState.Load(idx + int3(-1, -1, 0));
	const float4 in_state_down_right = txState.Load(idx + int3(+1, -1, 0));

	const float in_state_right2 = txState.Load(idx + int3(+2, 0, 0)).a; // SOON
	const float in_state_left2 = txState.Load(idx + int3(-2, 0, 0)).a; // SOON
	const float in_state_up2 = txState.Load(idx + int3(0, +2, 0)).a; // SOON
	const float in_state_down2 = txState.Load(idx + int3(0, -2, 0)).a; // SOON

	const bool use_bouss = (isBoussinesq != 0); // jewon boussinesq

	float3 myCoefMatx;
	float3 myCoefMaty;
	if (use_bouss) {
		myCoefMatx = coefMatx.Load(idx).rgb;
		myCoefMaty = coefMaty.Load(idx).rgb;
	}
	else {
		myCoefMatx = float3(0, 1, 0);
		myCoefMaty = float3(0, 1, 0);
	}

	const float h = max(0, in_state_here.r - B_here.b);
    // Pass1 packs the mean reconstructed face depths in .zw. For NLSW
    // dx/dy are the full cell widths, not the former subcell widths.
    const float hx = txDXDYnew.Load(idx).b;
    const float hy = txDXDYnew.Load(idx).a;

	const float4 metric_here = txMetric.Load(idx);
	const float coslat = metric_here.r;
	const float seclat = metric_here.g;
	const float tanlat = metric_here.b;
	const float coriolis = metric_here.a;

	const float dtx_here  = use_bouss ? txLocalTime.Load(idx).r : dt;
	const float dtx_west  = use_bouss ? txLocalTime.Load(idx + int3(-1, 0, 0)).r : dt;
	const float dty_here  = use_bouss ? txLocalTime.Load(idx).g : dt;
	const float dty_south = use_bouss ? txLocalTime.Load(idx + int3(0, -1, 0)).g : dt;

	float4 xflux_here  = txXFlux.Load(idx); // SOON
	float4 xflux_west  = txXFlux.Load(idx + int3(-1, 0, 0)); // SOON
	float4 yflux_here  = txYFlux.Load(idx); // SOON
	float4 yflux_south = txYFlux.Load(idx + int3(0, -1, 0)); // SOON

	float4 xfluxG_here  = txXFluxG.Load(idx); // SOON
	float4 xfluxG_west  = txXFluxG.Load(idx + int3(-1, 0, 0)); // SOON
	float4 yfluxG_here  = txYFluxG.Load(idx); // SOON
	float4 yfluxG_south = txYFluxG.Load(idx + int3(0, -1, 0)); // SOON

	// friction calculations
	float u, v;
	CalcUV_Scalar(h, in_state_here.g, in_state_here.b, u, v);
//	CalcUV_Scalar_xy(hx, hy, in_state_here.g, in_state_here.b, u, v);
	//const float3 modified_in_state_here= float3(in_state_here.r,h*u,h*v); //sets hu=h*u and hv=h*v

	const float one_over_dx_sph = seclat * one_over_dx;
	// const float one_over_d2x = one_over_dx * one_over_dx;
	const float one_over_d2x_sph = one_over_dx_sph * one_over_dx_sph;
	// const float one_over_d3x = one_over_d2x * one_over_dx;
	const float one_over_d3x_sph = one_over_d2x_sph * one_over_dx_sph;

	const float one_over_d2y = one_over_dy * one_over_dy;
	const float one_over_d3y = one_over_d2y * one_over_dy;

	if (use_bouss)
	{
		const float sectan_over_R = seclat * tanlat / earth_radius;
		const float sec_1p2tan2_over_R2 = seclat * (1.0f + 2.0f * tanlat * tanlat) / (earth_radius * earth_radius);

		//d stencil
		//must pass d as a resource. redundant calculation
		const float d_here = max(0, seaLevel - B_here.b);
		const float d2_here = d_here * d_here;
		const float d3_here = d2_here * d_here;

		const float d_left  = max(0, seaLevel - txBottom.Load(idx + int3(-1,0,0)).b);
		const float d_right = max(0, seaLevel - txBottom.Load(idx + int3(+1,0,0)).b);
		const float d_down  = max(0, seaLevel - txBottom.Load(idx + int3(0,-1,0)).b);
		const float d_up    = max(0, seaLevel - txBottom.Load(idx + int3(0,+1,0)).b);

		const float d_up_left    = max(0, seaLevel - txBottom.Load(idx + int3(-1,+1,0)).b);
		const float d_up_right   = max(0, seaLevel - txBottom.Load(idx + int3(+1,+1,0)).b);
		const float d_down_left  = max(0, seaLevel - txBottom.Load(idx + int3(-1,-1,0)).b);
		const float d_down_right = max(0, seaLevel - txBottom.Load(idx + int3(+1,-1,0)).b);

		const float d_left_left   = max(0, seaLevel - txBottom.Load(idx + int3(-2,0,0)).b);
		const float d_right_right = max(0, seaLevel - txBottom.Load(idx + int3(+2,0,0)).b);
		const float d_down_down   = max(0, seaLevel - txBottom.Load(idx + int3(0,-2,0)).b);
		const float d_up_up       = max(0, seaLevel - txBottom.Load(idx + int3(0,+2,0)).b);

	// eta stencil.
		const float eta_here = in_state_here.r - seaLevel;

	// I can use in_state
		const float eta_left  = txState.Load(idx + int3(-1,0,0)).r - seaLevel;
		const float eta_right = txState.Load(idx + int3(+1,0,0)).r - seaLevel;
		const float eta_down  = txState.Load(idx + int3(0,-1,0)).r - seaLevel;
		const float eta_up    = txState.Load(idx + int3(0,+1,0)).r - seaLevel;

		const float eta_left_left   = txState.Load(idx + int3(-2,0,0)).r - seaLevel;
		const float eta_right_right = txState.Load(idx + int3(+2,0,0)).r - seaLevel;
		const float eta_down_down   = txState.Load(idx + int3(0,-2,0)).r - seaLevel;
		const float eta_up_up       = txState.Load(idx + int3(0,+2,0)).r - seaLevel;

		const float eta_up_left    = txState.Load(idx + int3(-1,+1,0)).r - seaLevel;
		const float eta_up_right   = txState.Load(idx + int3(+1,+1,0)).r - seaLevel;
		const float eta_down_left  = txState.Load(idx + int3(-1,-1,0)).r - seaLevel;
		const float eta_down_right = txState.Load(idx + int3(+1,-1,0)).r - seaLevel;

		const float dd_by_dx = (-d_right_right + 8*d_right - 8*d_left + d_left_left) * one_over_dx_sph/12.0f;
		// const float dd_by_dx = (-d_right_right + 8*d_right - 8*d_left + d_left_left) * one_over_dx/12.0f;

		const float dd_by_dy = (-d_up_up       + 8*d_up    - 8*d_down + d_down_down) * one_over_dy/12.0f;

		const float eta_by_dx_dy = (0.25f * one_over_dx_sph * one_over_dy) * (eta_up_right - eta_down_right - eta_up_left + eta_down_left)
								+ sectan_over_R * (eta_right - eta_left) * (0.5f * one_over_dx_sph);
		// const float eta_by_dx_dy = (0.25f*one_over_dx*one_over_dy * (eta_up_right - eta_down_right - eta_up_left + eta_down_left));

		const float eta_by_dx_dx = one_over_d2x_sph * (eta_right - 2*eta_here + eta_left);
		// const float eta_by_dx_dx = one_over_d2x * (eta_right - 2*eta_here + eta_left);

		const float eta_by_dy_dy = one_over_d2y * (eta_up - 2*eta_here + eta_down);


		const float Psi1x = Bcoef_g * (d3_here) * (
							(eta_right_right - 2*eta_right + 2*eta_left - eta_left_left)*(0.5f*one_over_d3x_sph)
							+ (eta_up_right - eta_up_left - 2*eta_right + 2*eta_left + eta_down_right - eta_down_left) * (0.5f*one_over_dx_sph*one_over_d2y) // xxy
							+ 2.0f * sectan_over_R * (eta_up_right - eta_down_right - eta_up_left + eta_down_left) * (0.25f * one_over_dx_sph * one_over_dy) // xy
							+ sec_1p2tan2_over_R2 * (eta_right - eta_left) * (0.5f * one_over_dx_sph) // x
							);
		// const float Psi1x = Bcoef_g * (d3_here) * ((eta_right_right - 2*eta_right + 2*eta_left - eta_left_left)*(0.5f*one_over_d3x)
		// 					+ (eta_up_right - eta_up_left - 2*eta_right + 2*eta_left + eta_down_right - eta_down_left) * (0.5f*one_over_dx*one_over_d2y));
		const float Psi2x = Bcoef_g * (d2_here) * (
							dd_by_dx * (2*eta_by_dx_dx + eta_by_dy_dy)
							+ dd_by_dy * eta_by_dx_dy);

		const float Psi1y = Bcoef_g * (d3_here) * (
							(eta_up_up - 2*eta_up + 2*eta_down - eta_down_down) * (0.5f * one_over_d3y)
							+ (eta_up_right + eta_up_left - 2*eta_up + 2*eta_down - eta_down_right - eta_down_left) * (0.5f*one_over_dy*one_over_d2x_sph) // xxy
							+ 2.0f * seclat * seclat * tanlat / earth_radius * eta_by_dx_dx // xx
							);
		// const float Psi1y = Bcoef_g * (d3_here) * ((eta_up_up - 2*eta_up + 2*eta_down - eta_down_down)*(0.5f*one_over_d3y)
		// 					+ (eta_up_right + eta_up_left - 2*eta_up + 2*eta_down - eta_down_right - eta_down_left) * (0.5f*one_over_dy*one_over_d2x_sph));
		const float Psi2y = Bcoef_g * (d2_here) * (
							dd_by_dy * (eta_by_dx_dx + 2*eta_by_dy_dy)
							+ dd_by_dx * eta_by_dx_dy);
		// const float Psi2y = Bcoef_g * (d2_here) * (dd_by_dy * (eta_by_dx_dx + 2*eta_by_dy_dy) + dd_by_dx * eta_by_dx_dy);
	}

	const float Dxx = 0;
	const float Dxy = 0;
	const float Dyy = 0;

	const float hc_by_dx_dx = Dxx * one_over_d2x_sph * (in_state_right.a - 2.0f * in_state_here.a + in_state_left.a); // SOON
	// const float hc_by_dx_dx = Dxx * one_over_d2x * (in_state_right.a - 2.0f * in_state_here.a + in_state_left.a); // SOON
	const float hc_by_dy_dy = Dyy * one_over_d2y * (in_state_up.a - 2.0f * in_state_here.a + in_state_down.a); // SOON
	const float hc_by_dx_dy = 0.25f * Dxy * one_over_dx_sph * one_over_dy * (in_state_up_right.a - in_state_up_left.a - in_state_down_right.a + in_state_down_left.a); // SOON
	// const float hc_by_dx_dy = 0.25f * Dxy * one_over_dx * one_over_dy * (in_state_up_right.a - in_state_up_left.a - in_state_down_right.a + in_state_down_left.a); // SOON

	// jewon spherical coordinates source term
	float continuity_metric = 0.0f;
	float metric_x = 0.0f;
	float metric_y = 0.0f;

	if (h > 0.0f) {
		continuity_metric = in_state_here.b * tanlat / earth_radius;
		metric_x = 2.0f * h * u * v * tanlat / earth_radius;
		metric_y = -h * (u * u - v * v) * tanlat / earth_radius;
	}

	float friction_ = FrictionCalc(in_state_here.g, in_state_here.b, h);

	// const float tempt = txTempt.Load(idx).r;

	float key = 1.0f;
	if (time_now == dt) {
		key = 0.0f;
	}

	float temptX = (xfluxG_west.g - xfluxG_here.g) - key * g * hx * (B_here.g - BX_west);
    float temptY = (yfluxG_south.b - yfluxG_here.b) - key * g * hy * (B_here.r - BY_south);

	/*
	float temptX = (xfluxG_west.g - xfluxG_here.g) - key * 9.81f * hx * (B_here.g - BX_west);
    float temptY = (yfluxG_south.b - yfluxG_here.b) - key * 9.81f * hy * (B_here.r - BY_south);
	*/
	float killerX = 1.0f;
	float killerY = 1.0f;
    float hmm = pow(10, -5);
	if (abs(temptX) <= hmm)
    {
        killerX = 1.0f;
    }
    if (abs(temptY) <= hmm)
    {
        killerY = 1.0f;
    }

	// jewon spherical coordinates
	float4 source_term = float4(
			continuity_metric,
			metric_x // metric source
				- killerX * key * g * one_over_dx_sph * hx * (B_here.g - BX_west) // bottom grad
				- in_state_here.g * friction_ // friction
				//+ coriolis * in_state_here.b // coriolis
				,
			metric_y // metric source
				- killerY * key * g_over_dy * hy * (B_here.r - BY_south) // bottom grad
				- in_state_here.b * friction_ // friction
				//- coriolis * in_state_here.g // coriolis
				,
			hc_by_dx_dx + hc_by_dy_dy + 2.0f * hc_by_dx_dy); // SOON


	// float4 source_term = float4(0,
	// 		- killerX * key * g_over_dx * hx * (B_here.g - BX_west) - in_state_here.g * friction_,
	// 		- killerY * key * g_over_dy * hy * (B_here.r - BY_south) - in_state_here.b * friction_,
	// 		hc_by_dx_dx + hc_by_dy_dy + 2.0f * hc_by_dx_dy); // SOON


	// jewon spherical coordinates
	float4 d_by_dt =
		  (xflux_west * dtx_west - xflux_here * dtx_here) * one_over_dx_sph / dt
		+ (xfluxG_west - xfluxG_here) * one_over_dx_sph * killerX
		+ (yflux_south * dty_south - yflux_here * dty_here) * one_over_dy / dt
		+ (yfluxG_south - yfluxG_here) * one_over_dy * killerY
		+ source_term; // local time weight in advection

    const float4 neighbourW=float4(in_state_up.r,in_state_right.r,in_state_down.r,in_state_left.r);
    const float4 neighbourB=float4(txBottom.Load(idx+int3(0,1,0)).b,
                                   txBottom.Load(idx+int3(1,0,0)).b,
                                   txBottom.Load(idx-int3(0,1,0)).b,
                                   txBottom.Load(idx-int3(1,0,0)).b);
    if (!use_bouss) {
        const float4 hn=neighbourW-neighbourB;
        const float maxNear=max(max(hn.r,hn.g),max(hn.b,hn.a));
        if (h<=WEBGPU_DELTA && maxNear<=WEBGPU_DELTA) {
            PASS_3_OUTPUT dry=(PASS_3_OUTPUT)0;
            // State.r stores absolute surface w, not water depth. Never write
            // zero below dry positive topography.
            dry.newState=float4(B_here.b<=seaLevel?max(in_state_here.r,B_here.b):B_here.b,0,0,0);
            dry.F_G_star.a=time_now;
            return dry;
        }
        // Conservative pressure flux + separate bed-slope source, using
        // exactly the interface beds and reconstructed depths of Pass1.
        // Clipping the source bed at the centre surface makes a dry face
        // contribute its zero-depth endpoint rather than a dry bed rise.
        const float4 bedFace=WebInterfaceBeds(B_here,neighbourB,neighbourW,
                                               in_state_here.r,BY_south,BX_west);
        const float4 sourceBed=min(bedFace,in_state_here.r);
        const float4 webSource=float4(continuity_metric,
            metric_x-g*hx*(sourceBed.g-sourceBed.a)*one_over_dx_sph-in_state_here.g*friction_,
            metric_y-g*hy*(sourceBed.r-sourceBed.b)*one_over_dy-in_state_here.b*friction_,
            hc_by_dx_dx+hc_by_dy_dy+2.0f*hc_by_dx_dy);
        // No first-step key or local draining time in the new NLSW path.
        // Keep the original metric terms and time integration unchanged.
        d_by_dt=(xflux_west-xflux_here+xfluxG_west-xfluxG_here)*one_over_dx_sph+
                (yflux_south-yflux_here+yfluxG_south-yfluxG_here)*one_over_dy+webSource;
    }

	// const float4 d_by_dt =
	// 	  (xflux_west * dtx_west - xflux_here * dtx_here) * one_over_dx / dt
	// 	+ (xfluxG_west - xfluxG_here) * one_over_dx * killerX
	// 	+ (yflux_south * dty_south - yflux_here * dty_here) * one_over_dy / dt
	// 	+ (yfluxG_south - yfluxG_here) * one_over_dy * killerY
	// 	+ source_term; // local time weight in advection

/*	const float4 d_by_dt =
		  (xflux_west - xflux_here) * one_over_dx
		+ (xfluxG_west - xfluxG_here) * one_over_dx * killerX
		+ (yflux_south - yflux_here) * one_over_dy
		+ (yfluxG_south - yfluxG_here) * one_over_dy * killerY
		+ source_term;
*/
/*
	float F_star = (1.0f / 6.0f * d_here *
	(dd_by_dx * ((one_over_dy / 2.0f) * (in_state_up.b - in_state_down.b)) +
	(dd_by_dy * ((one_over_dx / 2.0f) * (in_state_right.b - in_state_left.b)))) +
	0 * (Bcoef_g / g + 1.0f / 3.0f) * d2_here * (one_over_dx*one_over_dy / 4.0f) * (in_state_up_right.b - in_state_down_right.b - in_state_up_left.b + in_state_down_left.b));

	float G_star = (1.0f / 6.0f * d_here *
	(dd_by_dx * ((one_over_dy / 2.0f) * (in_state_up.g - in_state_down.g)) +
	(dd_by_dy * ((one_over_dx / 2.0f) * (in_state_right.g - in_state_left.g)))) +
	0 * (Bcoef_g / g + 1.0f / 3.0f) * d2_here * (one_over_dx*one_over_dy / 4.0f) * (in_state_up_right.g - in_state_down_right.g - in_state_up_left.g + in_state_down_left.g));
*/

	// float F_star = (1.0f / 6.0f * d_here *
	// (dd_by_dx * ((one_over_dy / 2.0f) * (in_state_up.b - in_state_down.b)) +
	// (dd_by_dy * ((one_over_dx_sph / 2.0f) * (in_state_right.b - in_state_left.b)))) +
	// 0 * (Bcoef_g / g + 1.0f / 3.0f) * d2_here * (one_over_dx_sph*one_over_dy / 4.0f) * (in_state_up_right.b - in_state_down_right.b - in_state_up_left.b + in_state_down_left.b));

	// float G_star = (1.0f / 6.0f * d_here *
	// (dd_by_dx * ((one_over_dy / 2.0f) * (in_state_up.g - in_state_down.g)) +
	// (dd_by_dy * ((one_over_dx_sph / 2.0f) * (in_state_right.g - in_state_left.g)))) +
	// 0 * (Bcoef_g / g + 1.0f / 3.0f) * d2_here * (one_over_dx_sph*one_over_dy / 4.0f) * (in_state_up_right.g - in_state_down_right.g - in_state_up_left.g + in_state_down_left.g));

	float F_star = 0.0f;
	float G_star = 0.0f;

	// if (!use_bouss){ // jewon boussinesq
	// 	F_star = 0.0f;
	// 	G_star = 0.0f;
	// }

	// time stepping (third order)
	float wOut = 0, huOut = 0, hvOut = 0, hcOut = 0; // SOON
	float addHu = 0.0f; // jewon
	float addHv = 0.0f; // jewon

	if (timeScheme == 0)  //if timeScheme is Euler do:
	{
		wOut = in_state_here.r + dt * d_by_dt.r;
		huOut = myCoefMatx.r * in_state_left.g + myCoefMatx.g * in_state_here.g + myCoefMatx.b * in_state_right.g +
			dt * d_by_dt.g; // FG_Star is neglected
		hvOut = myCoefMaty.r * in_state_down.b + myCoefMaty.g * in_state_here.b + myCoefMaty.b * in_state_up.b +
			dt * d_by_dt.b; // FG_Star is neglected
		hcOut = in_state_here.a + dt * d_by_dt.a; // SOON
	}
	else if (timeScheme == 1 || timeScheme == 2 || timeScheme == 3) // if time scheme is preditor or corrector
	{
		const float4 oldies = oldGradients.Load(idx).rgba;
		const float4 oldOldies = oldOldGradients.Load(idx).rgba;
		const float3 F_G_star_oldies = F_G_star_oldGradients.Load(idx).rgb;
		const float3 F_G_star_oldOldies = F_G_star_oldOldGradients.Load(idx).rgb;

		if (timeScheme == 1) //if time scheme is predictor
		{
			wOut = in_state_here.r + dt / 12.0f * (23.0f * d_by_dt.r - 16.0f * oldies.r + 5.0f * oldOldies.r);
			// huOut = myCoefMatx.r * in_state_left.g + myCoefMatx.g * in_state_here.g + myCoefMatx.b * in_state_right.g +
			// 	dt / 12.0f * (23.0f * d_by_dt.g - 16.0f * oldies.g + 5.0f * oldOldies.g) +
			// 	(2.0f * F_star - 3.0f * F_G_star_oldies.r + F_G_star_oldOldies.r);
			// hvOut = myCoefMaty.r * in_state_down.b + myCoefMaty.g * in_state_here.b + myCoefMaty.b * in_state_up.b +
			// 	dt / 12.0f * (23.0f * d_by_dt.b - 16.0f * oldies.b + 5.0f * oldOldies.b) +
			// 	(2.0f * G_star - 3.0f * F_G_star_oldies.g + F_G_star_oldOldies.g);

			if (use_bouss) { // jewon boussinesq
				addHu = (2.0f * F_star - 3.0f * F_G_star_oldies.r + F_G_star_oldOldies.r);
				addHv = (2.0f * G_star - 3.0f * F_G_star_oldies.g + F_G_star_oldOldies.g);
			}
			huOut = myCoefMatx.r * in_state_left.g + myCoefMatx.g * in_state_here.g + myCoefMatx.b * in_state_right.g +
				dt / 12.0f * (23.0f * d_by_dt.g - 16.0f * oldies.g + 5.0f * oldOldies.g) +
				addHu; // jewon
			hvOut = myCoefMaty.r * in_state_down.b + myCoefMaty.g * in_state_here.b + myCoefMaty.b * in_state_up.b +
				dt / 12.0f * (23.0f * d_by_dt.b - 16.0f * oldies.b + 5.0f * oldOldies.b) +
				addHv; // jewon

			hcOut = in_state_here.a + dt / 12.0f * (23.0f * d_by_dt.a - 16.0f * oldies.a + 5.0f * oldOldies.a);
		}
		else if (timeScheme == 3) //if time scheme is adaptive predictor
		{
			float3 coef = AdamsBashforthCoef(dt, dt_old, dt_old_old);

			float3 derivativesFStar = float3(0,0,0);
			float3 derivativesGStar = float3(0,0,0);
			if (use_bouss) { // jewon boussinesq
				derivativesFStar = SecondOrderDerivatives(F_star, F_G_star_oldies.r, F_G_star_oldOldies.r, dt, dt_old, dt_old_old);
				derivativesGStar = SecondOrderDerivatives(G_star, F_G_star_oldies.g, F_G_star_oldOldies.g, dt, dt_old, dt_old_old);
			}
			// float3 derivativesFStar = SecondOrderDerivatives(F_star, F_G_star_oldies.r, F_G_star_oldOldies.r, dt, dt_old, dt_old_old);
			// float3 derivativesGStar = SecondOrderDerivatives(G_star, F_G_star_oldies.g, F_G_star_oldOldies.g, dt, dt_old, dt_old_old);

			wOut = in_state_here.r + dt / 6.0f * (coef.r * d_by_dt.r + coef.g * oldies.r + coef.b * oldOldies.r);
			huOut = myCoefMatx.r * in_state_left.g + myCoefMatx.g * in_state_here.g + myCoefMatx.b * in_state_right.g +
				dt / 6.0f * (coef.r * d_by_dt.g + coef.g * oldies.g + coef.b * oldOldies.g) +
				dt / 6.0f * (coef.r * derivativesFStar.r + coef.g * derivativesFStar.g + coef.b * derivativesFStar.b);
			hvOut = myCoefMaty.r * in_state_down.b + myCoefMaty.g * in_state_here.b + myCoefMaty.b * in_state_up.b +
				dt / 6.0f * (coef.r * d_by_dt.b + coef.g * oldies.b + coef.b * oldOldies.b) +
				dt / 6.0f * (coef.r * derivativesGStar.r + coef.g * derivativesGStar.g + coef.b * derivativesGStar.b);
			hcOut = in_state_here.a + dt / 6.0f * (coef.r * d_by_dt.a + coef.g * oldies.a + coef.b * oldOldies.a);
		}
		else if (timeScheme == 2) // if time scheme is corrector
		{
			const float4 current_state_here = current_state.Load(idx).rgba;   // w, hu and hv (cell avgs, evaluated here)
			const float4 current_state_right = current_state.Load(idx + int3(+1, 0, 0)).rgba;   // w, hu and hv at right cell (cell avgs, evaluated here)
			const float4 current_state_left = current_state.Load(idx + int3(-1, 0, 0)).rgba;   // w, hu and hv at left cell (cell avgs, evaluated here)
			const float4 current_state_up = current_state.Load(idx + int3(0, +1, 0)).rgba;   // w, hu and hv at up cell (cell avgs, evaluated here)
			const float4 current_state_down = current_state.Load(idx + int3(0, -1, 0)).rgba;   // w, hu and hv at down cell (cell avgs, evaluated here)

			const float4 predicted = predictedGradients.Load(idx).rgba;
			const float3 F_G_star_predicted = F_G_star_predictedGradients.Load(idx).rgb;

			wOut = current_state_here.r + dt / 24.0f * (9.0f * d_by_dt.r + 19.0f * predicted.r  - 5.0f *oldies.r  + 1.0f * oldOldies.r);

			// huOut = myCoefMatx.r * current_state_left.g + myCoefMatx.g * current_state_here.g + myCoefMatx.b * current_state_right.g +
			// 	dt/24.0f * (9.0f*d_by_dt.g + 19.0f*predicted.g - 5.0f*oldies.g + 1.0f*oldOldies.g) +
			// 	F_star - F_G_star_predicted.r;
			// hvOut = myCoefMaty.r * current_state_down.b + myCoefMaty.g * current_state_here.b + myCoefMaty.b * current_state_up.b +
			// 	dt/24.0f * (9.0f*d_by_dt.b + 19.0f*predicted.b - 5.0f*oldies.b + 1.0f*oldOldies.b) +
			// 	G_star - F_G_star_predicted.g;
			if (use_bouss) { // jewon boussinesq
				addHu = F_star - F_G_star_predicted.r;
				addHv = G_star - F_G_star_predicted.g;
			}
			huOut = myCoefMatx.r * current_state_left.g + myCoefMatx.g * current_state_here.g + myCoefMatx.b * current_state_right.g +
				dt/24.0f * (9.0f*d_by_dt.g + 19.0f*predicted.g - 5.0f*oldies.g + 1.0f*oldOldies.g) +
				addHu; // jewon
			hvOut = myCoefMaty.r * current_state_down.b + myCoefMaty.g * current_state_here.b + myCoefMaty.b * current_state_up.b +
				dt/24.0f * (9.0f*d_by_dt.b + 19.0f*predicted.b - 5.0f*oldies.b + 1.0f*oldOldies.b) +
				addHv; // jewon

			hcOut = current_state_here.a + dt / 24.0f * (9.0f * d_by_dt.a + 19.0f * predicted.a - 5.0f * oldies.a + 1.0f * oldOldies.a);
		}
	}

	// Shallow water momentum reset jewon
	// {
	// 	const float h_moment_clamp = 0.5f;
	// 	float h_out = wOut - B_here.b;

	// 	if (h_out < h_moment_clamp){
	// 		huOut = 0.0f;
	// 		hvOut = 0.0f;
	// 	}
	// }

	PASS_3_OUTPUT output = (PASS_3_OUTPUT)0;
	float4 result1;
	result1 = float4(wOut, huOut, hvOut, 0.0f); //tempt); // SOON
    if (!use_bouss) {
        const bool interior=idx.x>=2 && idx.x<nx+2 && idx.y>=4 && idx.y<ny+1;
        result1=WebWetDryCorrect(result1,B_here.b,neighbourW,neighbourB,interior);
    }
	output.newState = result1;
	float4 result2 = float4(d_by_dt.r, d_by_dt.g, d_by_dt.b, d_by_dt.a); // SOON
	output.dU_by_dt = result2;
	float4 result3 = float4(F_star, G_star, 0, time_now);
	//float4 result3 = float4(in_state_up_right.g,in_state_down_right.g,in_state_up_left.g,-1+eta_down_left);
	output.F_G_star = result3;

    return output;
}


 // Accumulate signed surface displacement only from the completed state.
float4 PeakFullscreen(uint id : SV_VertexID) : SV_Position
{
    return float4(id == 1 ? 3.0 : -1.0, id == 2 ? -3.0 : 1.0, 0.0, 1.0);
}
float4 PeakUpdate(float4 pos : SV_Position) : SV_Target
{
    const int3 idx = int3(int2(pos.xy), 0);
    const float w = txState.Load(idx).r;
    const float bed = txBottom.Load(idx).b;
    const float h = max(0.0f, w - bed);
    const float eta = (bed < seaLevel || h > 0.0f) ? w - seaLevel : 0.0f;
    const float4 previous = txTempt.Load(idx);
    return eta > previous.r ? float4(eta, h, 0, 0) : previous;
}

float4 CopyFromXxAndXy( VS_OUTPUT input ) : SV_Target
{
    const int3 idx = GetTexIdx(input);
    float4 result;
    const float huOut= Xx.Load(idx).g;
	const float hvOut= Xy.Load(idx).b;
	result = float4(txState.Load(idx).r, huOut, hvOut, txState.Load(idx).a); // SOON

    return result;
}

// CyclicReduceDx -- cyclic reduction in x direction for rhs

// t4 or t5: coefMat: ABC matrix.
// t1: D1x: RHS in x direction
// Output: RHS for the reduced matrix in x direction
// Runs on interior points only


//coefMat: .r=A, .g=B, .b=C, .a=not used
//D1x: .r=D
float4 CyclicReduceDx( VS_OUTPUT input ) : SV_Target
{
    float4 result;
	const int3 idx2 = GetTexIdx(input);

	const int3 idx1 = int3((idx2.x-2)*2+2+1,idx2.y,0); //Note: -2 to skip ghost zone, +2 to add it back

	const float dIn = D1x.Load(idx1).g;
	const float dInLeft = D1x.Load(idx1+int3(-1,0,0)).g;
	const float dInRight = D1x.Load(idx1+int3(1,0,0)).g;
	const float aIn = coefMatx.Load(idx1).r;
	const float cIn = coefMatx.Load(idx1).b;
	const float bInLeft = coefMatx.Load(idx1+int3(-1,0,0)).g;
	const float bInRight = coefMatx.Load(idx1+int3(+1,0,0)).g;
	const float k1 = aIn/bInLeft;
	const float k2 = cIn/bInRight;

    const float dOut = dIn-dInLeft*k1-dInRight*k2;   // RHS coming from a cyclic reduction step.
	result =float4(0,dOut,0,0);
    return result;

}

float4 CyclicReduceDy( VS_OUTPUT input ) : SV_Target
{
    float4 result;
	const int3 idx2 = GetTexIdx(input); //idx2 is the index for output matrix

	const int3 idx1 = int3(idx2.x,(idx2.y-2)*2+2+1,0); //idx1 is the index for input matrix. Note: -2 to skip ghost zone, +2 to add it back

	const float dIn = D1y.Load(idx1).b;
	const float dInLeft = D1y.Load(idx1+int3(0,-1,0)).b;
	const float dInRight = D1y.Load(idx1+int3(0,+1,0)).b;
	const float aIn = coefMaty.Load(idx1).r;
	const float cIn = coefMaty.Load(idx1).b;
	const float bInLeft = coefMaty.Load(idx1+int3(0,-1,0)).g;
	const float bInRight = coefMaty.Load(idx1+int3(0,+1,0)).g;
	const float k1 = aIn/bInLeft;
	const float k2 = cIn/bInRight;

    const float dOut = dIn-dInLeft*k1-dInRight*k2;   // RHS coming from a cyclic reduction step.
	result =float4(0,0,dOut,0);
    return result;

}

// CyclicSubstitute -- cyclic substitute to find the unknown (hu) in x direction

// t4 or t5: coefMat: ABC matrix.
// t1: D1x: RHS in x direction
// t2: Xx: X (hu) in x direction
// Output: X in the next level of substitute
// Runs on interior points only
//coefMat: .r=A, .g=B, .b=C, .a=not used
//D1x: .r=D
//Xx: .r=x

float4 CyclicSubstituteXx( VS_OUTPUT input ) : SV_Target
{
    float4 result;
	const int3 idx1 = GetTexIdx(input);
	uint x = idx1.x;

	if (x%2==1){
		const int3 idx2 = int3(x/2+1,idx1.y,0);
		result= float4(0,Xx.Load(idx2).g,0,0);;
		// result= D1x.Load(idx1).r; // Activate this line to ignore Cyclic reduction (Developer only)
	}
	else{
		const int3 idx2_1 = int3(x/2,idx1.y,0);
		const int3 idx2_2 = int3(x/2+1,idx1.y,0);
		const float dIn = D1x.Load(idx1).g;
		const float aIn = coefMatx.Load(idx1).r;
		const float bIn = coefMatx.Load(idx1).g;
		const float cIn = coefMatx.Load(idx1).b;
		const float x1 = Xx.Load(idx2_1).g;
		const float x2 = Xx.Load(idx2_2).g;

		const float xOut = (dIn-aIn*x1-cIn*x2)/bIn;   // RHS coming from a cyclic reduction step.

		result = float4(0,xOut,0,0);
	}
	return result;
}


float4 CyclicSubstituteXy( VS_OUTPUT input ) : SV_Target
{
    float4 result;
	const int3 idx1 = GetTexIdx(input);
	uint y=idx1.y;

	if (y%2==1){
		const int3 idx2 = int3(idx1.x,y/2+1,0);
		result= float4(0,0,Xy.Load(idx2).b,0);;
		//result= D1y.Load(idx1).r; // Activate this line to ignore Cyclic reduction (Developer only)
	}
	else{
		const int3 idx2_1 = int3(idx1.x,y/2,0);
		const int3 idx2_2 = int3(idx1.x,y/2+1,0);
		const float dIn = D1y.Load(idx1).b;
		const float aIn = coefMaty.Load(idx1).r;
		const float bIn = coefMaty.Load(idx1).g;
		const float cIn = coefMaty.Load(idx1).b;
		const float x1 = Xy.Load(idx2_1).b;
		const float x2 = Xy.Load(idx2_2).b;

		const float xOut = (dIn-aIn*x1-cIn*x2)/bIn;   // RHS coming from a cyclic reduction step.

		result = float4(0,0,xOut,0);
	}
	return result;
}

float3 solitaryWave (const float waterDepth, const float param_H, const float theta,
					const float x_zero, const float y_zero,
					float x, float y){

		const float param_K = sqrt(0.75f * abs(param_H)/pow(waterDepth,3));
		const float param_C = sqrt (sw_g * (param_H+waterDepth));

		const float temp_eta = param_H * 1.0f/pow(cosh(param_K * ((x - x_zero) * cos(theta) + (y - y_zero) * sin(theta))),2);
		return float3(temp_eta, (param_C * cos(theta) * temp_eta), (param_C * sin(theta) * temp_eta));
}

ADD_SOLITARY_OUTPUT AddSolitaryWave(VS_OUTPUT input)
{

    const int3 idx = int3(input.tex_idx.x, input.tex_idx.y, 0);

    // in = {w, hu, hv, _} (cell average)
    const float4 in_here = txState.Load(idx);
    float B_here = txBottom.Load(idx).b;

	float3 solit_wave = solitaryWave (max(in_here.r - B_here,0), sw_param_H, sw_theta, sw_x_zero, sw_y_zero, idx.x*sw_dx, idx.y*sw_dy);

    ADD_SOLITARY_OUTPUT output;
	output.newState = float4(in_here.r + solit_wave.r, in_here.g + solit_wave.g, in_here.b + solit_wave.b, in_here.a); // SOON
	//output.newState = float4(in_here.r + 5.0f, in_here.g + 5 , in_here.b + 5, 0);
	//output.newState = float4(5.0f, 5 ,  5, 0);
    return output;
}


float CalcSeaLevel( float2 tex_idx)
{
    return sea_level;
}

// Boundary condition shaders
float4 WestBoundarySolid(VS_OUTPUT input) : SV_TARGET
{
	// mirror on real input
	const  float4 in_state_real = txState.Load(int3(4 - input.tex_idx.x, input.tex_idx.y, 0)).rgba;
	return float4(in_state_real.r , -in_state_real.g, in_state_real.b, in_state_real.a); // SOON
//	return float4(in_state_real.r, -in_state_real.g, in_state_real.b, txBottom.Load(int3(input.tex_idx.x,input.tex_idx.y,0)).b); // SOON
	//return float4(0, 0, 0, 0);
}
float4 SouthBoundarySolid(VS_OUTPUT input) : SV_TARGET
{
	// mirror on real input
	const  float4 in_state_real = txState.Load(int3(input.tex_idx.x, 4 - input.tex_idx.y, 0)).rgba;
	return float4(in_state_real.r, in_state_real.g, -in_state_real.b, in_state_real.a); // SOON
//return float4(in_state_real.r, -in_state_real.g, in_state_real.b, txBottom.Load(int3(input.tex_idx.x, input.tex_idx.y, 0)).b); // SOON
}
float4 EastBoundarySolid(VS_OUTPUT input) : SV_TARGET
{
	// mirror on real input
	const  float4 in_state_real = txState.Load(int3(reflect_x - input.tex_idx.x,input.tex_idx.y,0)).rgba;
	return float4(in_state_real.r, -in_state_real.g, in_state_real.b, in_state_real.a); // SOON
//	return float4(in_state_real.r, -in_state_real.g, in_state_real.b, txBottom.Load(int3(input.tex_idx.x, input.tex_idx.y, 0)).b); // SOON
}

float4 NorthBoundarySolid(VS_OUTPUT input) : SV_TARGET
{
	// mirror on real input
	const  float4 in_state_real = txState.Load(int3(input.tex_idx.x,reflect_y - input.tex_idx.y,0)).rgba;
	return float4(in_state_real.r, in_state_real.g, -in_state_real.b, in_state_real.a); // SOON
//	return float4(in_state_real.r, -in_state_real.g, in_state_real.b, txBottom.Load(int3(input.tex_idx.x, input.tex_idx.y, 0)).b); // SOON
}

// float SpongeFunction(float L, float x) {

// 	return 0.5 + 0.5 * cos(PI * max(L - x, 0) / L);
// }

// #define MIN_DEPTH 0.0001

// float4 WestBoundarySponge(VS_OUTPUT input) : SV_TARGET
// {
// 	const int3 idx = GetTexIdx(input);

// 	const float d_here = max(MIN_DEPTH, westSeaLevel - txBottom.Load(idx).b);
// 	float gamma = SpongeFunction(float(westBoundaryWidth) * dx, float(idx.x) * dx)
// 				/ SpongeFunction(float(westBoundaryWidth) * dx, float(idx.x) * dx + sqrt(boundary_g * d_here) * boundary_dt);
// 	const  float4 new_state = txState.Load(idx);

// 	float w_out = gamma * (new_state.r - westSeaLevel) + westSeaLevel; // JEWON
// 	float B_here = txBottom.Load(idx).b;
// 	float h_out = w_out - B_here;

// 	const float dry_eps = 0.001f;
// 	if (h_out < dry_eps){
// 		return float4(B_here, 0, 0, 0);
// 	}

// 	return float4 (w_out,
// 				   gamma * new_state.g,
// 				   gamma * new_state.b,
// 				   gamma * new_state.a); // SOON
// 	//return float4 (gamma * (new_state.r - westSeaLevel) + westSeaLevel, gamma * new_state.g, gamma * new_state.b, gamma * new_state.a);
// }

// float4 EastBoundarySponge(VS_OUTPUT input) : SV_TARGET
// {
// 	const int3 idx = GetTexIdx(input);

// 	const float d_here = max(MIN_DEPTH, eastSeaLevel - txBottom.Load(idx).b);
// 	float gamma = SpongeFunction(float(eastBoundaryWidth) * dx, float(boundary_nx - idx.x) * dx)
// 				/ SpongeFunction(float(eastBoundaryWidth) * dx, float(boundary_nx - idx.x) * dx + sqrt(boundary_g * d_here) * boundary_dt);
// 	const  float4 new_state = txState.Load(idx);

// 	float w_out = gamma * (new_state.r - eastSeaLevel) + eastSeaLevel; // JEWON
// 	float B_here = txBottom.Load(idx).b;
// 	float h_out = w_out - B_here;

// 	const float dry_eps = 0.001f;
// 	if (h_out < dry_eps){
// 		return float4(B_here, 0, 0, 0);
// 	}

// 	return float4 (w_out,
// 				   gamma * new_state.g,
// 				   gamma * new_state.b,
// 				   gamma * new_state.a); // SOON
// }

// float4 SouthBoundarySponge(VS_OUTPUT input) : SV_TARGET
// {
// 	const int3 idx = GetTexIdx(input);

// 	const float d_here = max(MIN_DEPTH, southSeaLevel - txBottom.Load(idx).b);
// 	float gamma = SpongeFunction(float(southBoundaryWidth) * dy, float(idx.y) * dy)
// 		/ SpongeFunction(float(southBoundaryWidth) * dy, float(idx.y) * dy + sqrt(boundary_g * d_here) * boundary_dt);
// 	const  float4 new_state = txState.Load(idx);

// 	float w_out = gamma * (new_state.r - southSeaLevel) + southSeaLevel; // JEWON
// 	float B_here = txBottom.Load(idx).b;
// 	float h_out = w_out - B_here;

// 	const float dry_eps = 0.001f;
// 	if (h_out < dry_eps){
// 		return float4(B_here, 0, 0, 0);
// 	}

// 	return float4 (w_out,
// 				   gamma * new_state.g,
// 				   gamma * new_state.b,
// 				   gamma * new_state.a); // SOON
// }

// float4 NorthBoundarySponge(VS_OUTPUT input) : SV_TARGET
// {
// 	const int3 idx = GetTexIdx(input);

// 	const float d_here = max(MIN_DEPTH, northSeaLevel - txBottom.Load(idx).b);
// 	float gamma = SpongeFunction(float(northBoundaryWidth) * dy, float(boundary_ny - idx.y) * dy)
// 				/ SpongeFunction(float(northBoundaryWidth) * dy, float(boundary_ny - idx.y) * dy + sqrt(boundary_g * d_here) * boundary_dt);
// 	const  float4 new_state = txState.Load(idx);

// 	float w_out = gamma * (new_state.r - northSeaLevel) + northSeaLevel; // JEWON
// 	float B_here = txBottom.Load(idx).b;
// 	float h_out = w_out - B_here;

// 	const float dry_eps = 0.001f;
// 	if (h_out < dry_eps){
// 		return float4(B_here, 0, 0, 0);
// 	}

// 	return float4 (w_out,
// 				   gamma * new_state.g,
// 				   gamma * new_state.b,
// 				   gamma * new_state.a); // SOON
// }

//========================================
// WEI & KIRBY SPONGE Layer (by JEWON)
//========================================

#define MIN_DEPTH 0.001
static const float SPONGE_C1 = 0.02f; // momentum
static const float SPONGE_C2 = 0.001f; // viscous
static const float SPONGE_C3 = 0.02f; // eta

float SpongeFunction(float L, float x) // L is Boundarywidth, x is length from edge
{
    const float N = 2.0f;
    return (exp(pow(max(L - x, 0.0f)/ L, N)) - 1.0f) / (exp(1.0f) - 1.0f);
}

// direction: (-1,0)=WEST, (+1,0)=EAST, (0,-1)=SOUTH, (0,+1)=NORTH
float DoSpongeFunction(int3 idx, int2 direction, int BoundaryWidth)
{
	const float coord = (direction.x != 0) ? float(idx.x) : float(idx.y); // idx(x, y, z)
	const float dim = (direction.x != 0) ? float(boundary_nx) : float(boundary_ny);
	const float cell_length = (direction.x != 0) ? dx : dy;

	float cellnum_from_edge = (direction.x < 0 || direction.y < 0) ? coord : (dim - 1.0f - coord);

	float x = (cellnum_from_edge - 0.5f) * cell_length;
	float L = float(BoundaryWidth) * cell_length;

    return SpongeFunction(L, x);
}

struct LocalSamples
{
    float4 here, west, east, south, north;
    float BA_here, BA_west, BA_east, BA_south, BA_north;
    float h_here, h_west, h_east, h_south, h_north;
    float wet_here, wet_west, wet_east, wet_south, wet_north;
};

LocalSamples load_local(int3 idx, int2 dir)
{
    LocalSamples state;

    int3 westIdx = idx + int3(-1,0,0), eastIdx = idx + int3(1,0,0);
    int3 southIdx = idx + int3(0,-1,0), northIdx = idx + int3(0,1,0);
    if (dir.x < 0) westIdx.x = max(westIdx.x,2);
    if (dir.x > 0) eastIdx.x = min(eastIdx.x,boundary_nx-3);
    if (dir.y < 0) southIdx.y = max(southIdx.y,2);
    if (dir.y > 0) northIdx.y = min(northIdx.y,boundary_ny-3);

    // state = {w, hu, hv, hc} = {r, g, b, a} (cell average)
    state.here  = txState.Load(idx);
    state.west  = txState.Load(westIdx);
    state.east  = txState.Load(eastIdx);
    state.south = txState.Load(southIdx);
    state.north = txState.Load(northIdx);

    // B = {BY, BX, BA} = {r, g, b}
    state.BA_here  = txBottom.Load(idx).b;
    state.BA_west  = txBottom.Load(westIdx).b;
    state.BA_east  = txBottom.Load(eastIdx).b;
    state.BA_south = txBottom.Load(southIdx).b;
    state.BA_north = txBottom.Load(northIdx).b;

    // h = w - BA
    state.h_here  = state.here.r - state.BA_here;
    state.h_west  = state.west.r - state.BA_west;
    state.h_east  = state.east.r - state.BA_east;
    state.h_south = state.south.r - state.BA_south;
    state.h_north = state.north.r - state.BA_north;

    // wet mask
    state.wet_here  = step(MIN_DEPTH, state.h_here); // dry = 0, wet = 1
    state.wet_west  = step(MIN_DEPTH, state.h_west);
    state.wet_east  = step(MIN_DEPTH, state.h_east);
    state.wet_south = step(MIN_DEPTH, state.h_south);
    state.wet_north = step(MIN_DEPTH, state.h_north);

    return state;
}

float2 laplacian_huhv(const LocalSamples state)
{
    float inv_dx2 = 1.0f / (dx * dx);
    float inv_dy2 = 1.0f / (dy * dy);

    float hu_xx = (state.west.g  - 2.0f * state.here.g + state.east.g)  * inv_dx2;
    float hu_yy = (state.south.g  - 2.0f * state.here.g + state.north.g) * inv_dy2;

    float hv_xx = (state.west.b  - 2.0f * state.here.b + state.east.b)  * inv_dx2;
    float hv_yy = (state.south.b  - 2.0f * state.here.b + state.north.b) * inv_dy2;

    return float2(hu_xx + hu_yy, hv_xx + hv_yy);
}

// Sponge coefficient
float4 SpongeCoef(int3 idx, int2 dir, int BoundaryWidth, float seaLevel)
{
    // Both sponge ghost layers use the updated physical edge, including at corners.
    idx.xy = clamp(idx.xy, int2(2,2), int2(boundary_nx-3,boundary_ny-3));
    float4 new_state = txState.Load(idx);
    if (BoundaryWidth > 0) {
        LocalSamples state = load_local(idx,dir);

        float f = DoSpongeFunction(idx, dir, BoundaryWidth);

        float ds = (dir.x != 0) ? dx : dy;
        float L = float(BoundaryWidth) * ds;
        float c = sqrt(boundary_g * max(state.h_here, MIN_DEPTH));
        float tau = max(L / c, 1e-6f);

        float C1 = saturate((boundary_dt / tau) * SPONGE_C1);
        float C2 = saturate((boundary_dt / tau) * SPONGE_C2);
        float C3 = saturate((boundary_dt / tau) * SPONGE_C3);

        // C1: Momentum
        new_state.g -= C1 * f * state.here.g * state.wet_here;
        new_state.b -= C1 * f * state.here.b * state.wet_here;

        // C2: viscosity
        float2 lap = laplacian_huhv(state);
        new_state.g += C2 * f * lap.x * state.wet_here;
        new_state.b += C2 * f * lap.y * state.wet_here;

        // C3: eta
        new_state.r += C3 * f * (seaLevel - state.here.r) * state.wet_here;
    }
    return new_state;
}

float4 WestBoundarySponge(VS_OUTPUT input) : SV_TARGET
{
    return SpongeCoef(GetTexIdx(input), int2(-1, 0), westBoundaryWidth, westSeaLevel);
}

float4 EastBoundarySponge(VS_OUTPUT input) : SV_TARGET
{
    return SpongeCoef(GetTexIdx(input), int2(+1, 0), eastBoundaryWidth, eastSeaLevel);
}

float4 SouthBoundarySponge(VS_OUTPUT input) : SV_TARGET
{
    return SpongeCoef(GetTexIdx(input), int2(0, -1), southBoundaryWidth, southSeaLevel);
}

float4 NorthBoundarySponge(VS_OUTPUT input) : SV_TARGET
{
    return SpongeCoef(GetTexIdx(input), int2(0, +1), northBoundaryWidth, northSeaLevel);
}


float4 WestBoundaryPeriodic(VS_OUTPUT input) : SV_TARGET // SOON
{
	// periodic
	const  float4 in_state_real = txState.Load(int3(input.tex_idx.x + boundary_nx - 5, input.tex_idx.y, 0)).rgba; // lynett
	return float4(in_state_real.r, in_state_real.g, in_state_real.b, txBottom.Load(int3(input.tex_idx.x, input.tex_idx.y, 0)).b);
}

float4 EastBoundaryPeriodic(VS_OUTPUT input) : SV_TARGET // SOON
{
	// periodic
	const  float4 in_state_real = txState.Load(int3(input.tex_idx.x - boundary_nx + 5, input.tex_idx.y, 0)).rgba; // lynett
	return float4(in_state_real.r, in_state_real.g, in_state_real.b, in_state_real.a);
}

float4 NorthBoundaryPeriodic(VS_OUTPUT input) : SV_TARGET // SOON
{
	// periodic
		const  float3 in_state_real = txState.Load(int3(input.tex_idx.x, input.tex_idx.y - boundary_ny + 5, 0)).rgb; // lynett
		return float4(in_state_real.r, in_state_real.g, in_state_real.b, 0);
}

float4 SouthBoundaryPeriodic(VS_OUTPUT input) : SV_TARGET // SOON
{
	// periodic
		const  float3 in_state_real = txState.Load(int3(input.tex_idx.x, input.tex_idx.y + boundary_ny - 5, 0)).rgb;
		return float4(in_state_real.r, in_state_real.g, in_state_real.b, 0);
		//return float4(in_state_real.r, in_state_real.g, in_state_real.b + 6.5f * pow(10, -5), 0); // Feddersen
}

//  This function is no longer used. I keep it just for reference.
float calc_wavelength(float T, float d){ // The recursive dispersion relation is troublesome on the GPU, therefore we use an approx formula instead of this function.
	const float eps = 0.01f;
	float delta_l = 2.0f * eps;
	const float half_g = 9.81f/2.0f;

	float L1 = T * sqrt(2.0f * half_g * d);
	if(d > eps){ // checks if d != 0
		while(delta_l > eps){
		//for (int j = 0; j<50 ; j++){
			float L2 = half_g * T * T / PI * tanh(2.0f*PI*d/L1);
			delta_l = abs(L2 - L1);
			L1 = L2;
		}
	}
	return L1;
}

float calc_wavenumber_approx(float omega, float d){

	const float k = omega*omega / (boundary_g * sqrt(tanh(omega*omega * d / boundary_g ))); // Eckart's Approx.
	return k;
}

float3 sineWave (float x, float y, float t, float d, float amplitude, float period, float theta, float phase) {

	const float omega = 2*PI/period;

	const float k = calc_wavenumber_approx(omega, d);

	const float c = omega/k;
	const float kx = cos (theta) * x * k;
	const float ky = sin (theta) * y * k;

	const float eta = amplitude * sin(omega * t - kx - ky + phase);
	const float hu = c * cos(theta) * eta;
	const float hv = c * sin(theta) * eta;

	return float3(eta,hu,hv);
}


float4 EastBoundarySineWave( VS_OUTPUT input ) : SV_TARGET
{
	const int3 idx = GetTexIdx(input);
	const float B_here = txBottom.Load(idx).b; // r = north, g = east, b = here
	const float d_here = max(0, eastSeaLevel - B_here);
	const float x = (idx.x - boundary_nx)* dx; // CHECKME. boundary_nx or nx?
	const float y = idx.y * dy;
	float3 result;
	if (d_here > MIN_DEPTH) // if not zero
	{
		result = sineWave(x,y,total_time,d_here,eastAmplitude_or_eta, eastPeriod_or_hu, eastTheta_or_hv, 0);
	} else {
		result = float3(0.0f, 0.0f, 0.0f);
	}

	return float4(result.r + eastSeaLevel, result.g, result.b, 0);

}

float4 WestBoundarySineWave( VS_OUTPUT input ) : SV_TARGET
{
	const int3 idx = GetTexIdx(input);
	const float B_here = txBottom.Load(idx).b; // r = north, g = east, b = here
	const float d_here = max(0, westSeaLevel - B_here);
	const float x = idx.x * dx;
	const float y = idx.y * dy;
	float3 result;
	if (d_here > MIN_DEPTH) // if not zero
	{
		result = sineWave(x,y,total_time,d_here,westAmplitude_or_eta,westPeriod_or_hu,westTheta_or_hv, 0);
	} else {
		result = float3(0.0f, 0.0f, 0.0f);
	}

	return float4(result.r + westSeaLevel, result.g, result.b, 0);
}

float4 NorthBoundarySineWave( VS_OUTPUT input ) : SV_TARGET
{
	const int3 idx = GetTexIdx(input);
	const float B_here = txBottom.Load(idx).b; // r = north, g = east, b = here
	const float d_here = max(0, northSeaLevel - B_here);
	const float x = idx.x * dx;
	const float y = (idx.y - boundary_ny) * dy; // CHECKME. boundary_ny or ny?
	float3 result;
	if (d_here > MIN_DEPTH) // if not zero
	{
		result = sineWave(x, y, total_time, d_here, northAmplitude_or_eta, northPeriod_or_hu, northTheta_or_hv, 0);
	} else {
		result = float3(0.0f, 0.0f, 0.0f);
	}
	return float4(result.r + northSeaLevel, result.g, result.b, 0);
}

float4 SouthBoundarySineWave( VS_OUTPUT input ) : SV_TARGET
{
	const int3 idx = GetTexIdx(input);
	const float B_here = txBottom.Load(idx).b; // r = north, g = east, b = here
	const float d_here = max(0, southSeaLevel - B_here);
	const float x = idx.x * dx;
	const float y = idx.y * dy;
	float3 result;
	if (d_here > MIN_DEPTH) // if not zero
	{
		result = sineWave(x, y, total_time, d_here, southAmplitude_or_eta, southPeriod_or_hu, southTheta_or_hv, 0);
	} else {
		result = float3(0.0f, 0.0f, 0.0f);
	}
	return float4(result.r + southSeaLevel, result.g, result.b, 0);
}


float4 WestBoundaryUniformTimeSeries( VS_OUTPUT input ) : SV_TARGET
{
	return float4(westAmplitude_or_eta + westSeaLevel, westPeriod_or_hu, westTheta_or_hv, 0); // SOON
//	return float4(1.0, 2.5, 0, 1.0); // Case 1

//	const  float4 in_state_real = txState.Load(int3(2, input.tex_idx.y, 0)); // lynett
//	return float4(0, in_state_real.g, 0, 0);
}

float4 EastBoundaryUniformTimeSeries( VS_OUTPUT input ) : SV_TARGET
{
	return float4(eastAmplitude_or_eta + eastSeaLevel, eastPeriod_or_hu, eastTheta_or_hv, 0);
//	return float4(0.1, 0, 0, 0.0); // Case1

//	const  float4 in_state_real = txState.Load(int3(boundary_nx - 3, input.tex_idx.y, 0)); // lynett
//	const float B_bc = txBottom.Load(int3(input.tex_idx.x, input.tex_idx.y, 0)).b; // r = north, g = east, b = here
//	float result;
//	return float4(B_bc, in_state_real.g, 0, 0);

}

float4 NorthBoundaryUniformTimeSeries( VS_OUTPUT input ) : SV_TARGET
{
	return float4(northAmplitude_or_eta + northSeaLevel, northPeriod_or_hu, northTheta_or_hv, 0);

//	const  float4 in_state_real = txState.Load(int3(input.tex_idx.x, boundary_ny - 3, 0)); // lynett
//	const float B_bc = txBottom.Load(int3(input.tex_idx.x, input.tex_idx.y, 0)).b; // r = north, g = east, b = here
//	return float4(B_bc, 0, in_state_real.b, 0);
}

float4 SouthBoundaryUniformTimeSeries( VS_OUTPUT input ) : SV_TARGET
{
	return float4(southAmplitude_or_eta + southSeaLevel, southPeriod_or_hu, southTheta_or_hv, 0);

//	const float4 in_state_real = txState.Load(int3(input.tex_idx.x, 2, 0));
//	return float4(0, 0, in_state_real.b, 0);
}

float4 ColumnSumReduce( VS_OUTPUT input ) : SV_TARGET
{
	const int3 idx_out = GetTexIdx(input);
	const int3 idx_in_left  = int3((idx_out.x - 2) * 2 + 2    ,idx_out.y,0); //Note: -2 to skip ghost zone, +2 to add it back
	const int3 idx_in_right = int3((idx_out.x - 2) * 2 + 2 + 1,idx_out.y,0); //Note: -2 to skip ghost zone, +2 to add it back

	return irregularWavesLastReduction.Load(idx_in_left) + irregularWavesLastReduction.Load(idx_in_right);
}

float4 RowSumReduce( VS_OUTPUT input ) : SV_TARGET
{
	const int3 idx_out = GetTexIdx(input);
	const int3 idx_in_down = int3(idx_out.x, (idx_out.y - 2) * 2 + 2    ,0); //Note: -2 to skip ghost zone, +2 to add it back
	const int3 idx_in_up   = int3(idx_out.x, (idx_out.y - 2) * 2 + 2 + 1,0); //Note: -2 to skip ghost zone, +2 to add it back

	return irregularWavesLastReduction.Load(idx_in_down) + irregularWavesLastReduction.Load(idx_in_up);
}

float4 WestBoundaryIrregularWaves( VS_OUTPUT input ) : SV_TARGET
{

	const float x = columnNumber * dx;

	const int rowNum = GetTexIdx(input).y;
	const float y = rowNum * dy;

	const float B_here = txBottom.Load(int3(columnNumber, rowNum, 0)).b; // r = north, g = east, b = here
	const float d_here = max(0, westSeaLevel - B_here);

	const int waveNum = GetTexIdx(input).x - 2; //  - 2 to skip ghost cells.

	float3 result;
	if (d_here > MIN_DEPTH && waveNum < numberOfWavesWest) // if d not zero
	{
		float4 waveData = irregularWavesWest[waveNum];
		result = sineWave(x, y, total_time, d_here, waveData.r, waveData.g, waveData.b, waveData.a);
	} else {
		result = float3(0.0f, 0.0f, 0.0f);
	}

	return float4(result.r + westSeaLevel, result.g, result.b, 0);
}


float4 EastBoundaryIrregularWaves( VS_OUTPUT input ) : SV_TARGET
{
	const float x = (columnNumber - boundary_nx) * dx;

	const int3 idx = int3(input.tex_idx.x, input.tex_idx.y, 0);

	const int rowNum = GetTexIdx(input).y;
	const float y = rowNum * dy;


	const float B_here = txBottom.Load(int3(columnNumber, rowNum, 0)).b; // r = north, g = east, b = here
	const float d_here = max(0, eastSeaLevel - B_here);

	const int waveNum = GetTexIdx(input).x - 2; //  - 2 to skip ghost cells.

	float3 result;
	if (d_here > MIN_DEPTH && waveNum < numberOfWavesEast) // if d not zero
	{
		float4 waveData = irregularWavesEast[waveNum];
		result = sineWave(x, y, total_time, d_here, waveData.r, waveData.g, waveData.b, waveData.a);
	} else {
		result = float3(0.0f, 0.0f, 0.0f);
	}
	return float4(result.r + eastSeaLevel, result.g, result.b, 0);
}

float4 SouthBoundaryIrregularWaves( VS_OUTPUT input ) : SV_TARGET
{
	const int colNum = GetTexIdx(input).x;
	const float x = colNum * dx;

	const float y = rowNumber * dy;

	const float B_here = txBottom.Load(int3(colNum, rowNumber, 0)).b; // r = north, g = east, b = here
	const float d_here = max(0, southSeaLevel - B_here);

	const int waveNum = GetTexIdx(input).y - 2; //  - 2 to skip gost cells.

	float3 result;
	if (d_here > MIN_DEPTH && waveNum < numberOfWavesSouth) // if d not zero
	{
		float4 waveData = irregularWavesSouth[waveNum];
		result = sineWave(x, y, total_time, d_here, waveData.r, waveData.g, waveData.b, waveData.a);
	} else {
		result = float3(0.0f, 0.0f, 0.0f);
	}
	return float4(result.r + southSeaLevel, result.g, result.b, 0);
}

float4 NorthBoundaryIrregularWaves( VS_OUTPUT input ) : SV_TARGET
{
	const int colNum = GetTexIdx(input).x;
	const float x = colNum * dx;

	const float y = (rowNumber - boundary_ny)* dy;

	const float B_here = txBottom.Load(int3(colNum, rowNumber, 0)).b; // r = north, g = east, b = here
	const float d_here = max(0, northSeaLevel - B_here);

	const int waveNum = GetTexIdx(input).y - 2; //  - 2 to skip gost cells.

	float3 result;
	if (d_here > MIN_DEPTH && waveNum < numberOfWavesNorth) // if d not zero
	{
		float4 waveData = irregularWavesNorth[waveNum];
		result = sineWave(x, y, total_time, d_here, waveData.r, waveData.g, waveData.b, waveData.a);
	} else {
		result = float3(0.0f, 0.0f, 0.0f);
	}
	return float4(result.r + northSeaLevel, result.g, result.b, 0);
}

// GetStats shader
// This runs on a block of 4*4 pixels and returns aggregate stats
// back to the CPU
// The CPU then does the final aggregation over all the blocks.

// input: txState (t0), txBottom (t1)
// output: two RGBA float targets, containing the aggregate information.

struct GET_STATS_OUTPUT {
    float4 target0 : SV_TARGET0;    // sum(h),  sum(Bh + 0.5*h^2),  sum(h*u),  sum(h*v)
    float4 target1 : SV_TARGET1;    // sum(h*(u^2 + v^2)),  max(u^2+v^2),  max(h),  max((|u|+c)/dx, (|v|+c)/dy)
    float target2 : SV_TARGET2;    // max((u^2+v^2)/h)
};

GET_STATS_OUTPUT GetStats( VS_OUTPUT input )
{
    const int3 idx = int3(input.tex_idx.x, input.tex_idx.y, 0) * 4;

    float sum_h = 0;
    float sum_Bhh2 = 0;
    float sum_hu = 0;
    float sum_hv = 0;
    float sum_hu2v2 = 0;
    float max_u2v2 = 0;
    float max_h = 0;
    float max_cfl = 0;
    float max_f2 = 0;

    for (int j = 2; j < 6; ++j) {   // add 2 to avoid ghost zones
        for (int i = 2; i < 6; ++i) {
            const int3 idx2 = idx + int3(i, j, 0);

            const float4 state = txState.Load(idx2);
            const float w = state.r;
            const float hu = state.g;
            const float hv = state.b;

            const float3 B_here = txBottom.Load(idx2);
            const float B = B_here.b;

            const float h = max(0, w - B);
            const float c = sqrt(g * h);

            float u, v;
            float divide_by_h = CalcUV_Scalar(h, hu, hv, u, v);

            sum_h += h;
            sum_Bhh2 += h*(B + 0.5f * h);
            sum_hu += hu;
            sum_hv += hv;
            sum_hu2v2 += (hu * u + hv * v);

            float u2v2 = u*u + v*v;
            max_u2v2 = max(max_u2v2, u2v2);
            max_h = max(max_h, h);

			const float seclat = txMetric.Load(idx2).g;
			const float one_over_dx_sph = abs(seclat) * one_over_dx;

			max_cfl = max(max_cfl, (abs(u) + c) * one_over_dx_sph);
			max_cfl = max(max_cfl, (abs(v) + c) * one_over_dy);
            max_f2 = max(max_f2, u2v2 * divide_by_h);
        }
    }

    GET_STATS_OUTPUT output;
    output.target0 = float4(sum_h, sum_Bhh2, sum_hu, sum_hv);
    output.target1 = float4(sum_hu2v2, max_u2v2, max_h, max_cfl);
    output.target2 = max_f2;

    return output;
}
