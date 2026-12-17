// Full-screen triangle. Pixel (0,0) is physical cell (0,0) in a fault map.
float4 Fullscreen(uint id : SV_VertexID) : SV_Position
{
    return float4(id == 1 ? 3.0 : -1.0, id == 2 ? -3.0 : 1.0, 0.0, 1.0);
}

cbuffer Fault : register(b0)
{
    float4 grid;       // longitude offset, latitude offset, dlon, dlat (degrees)
    float4 projection; // metres per degree east/north, sin(strike), cos(strike)
    float4 geometry;   // sin(dip), cos(dip), half length, width
    float4 source;     // top depth, strike-slip, dip-slip, reserved
};

float denom(float x)
{
    return abs(x) >= 1e-12 ? x : (x < 0.0 ? -1e-12 : 1e-12);
}

float angleRatio(float a, float b)
{
    return abs(a) < 1e-12 && abs(b) < 1e-12 ? 0.0 : atan(a / denom(b));
}

float2 primitive(float xi, float eta, float q)
{
    float sn = geometry.x, cs = geometry.y;
    float d = eta * sn - q * cs;
    float r = sqrt(xi*xi + eta*eta + q*q);
    float xx = sqrt(xi*xi + q*q);
    // Rationalized sums avoid subtracting nearly equal FP32 numbers.
    float re = eta < 0 ? (xi*xi + q*q) / denom(r-eta) : r+eta;
    float rx = xi < 0 ? (eta*eta + q*q) / denom(r-xi) : r+xi;
    float lateral = eta*cs + q*sn;
    float rd = d < 0 ? (xi*xi + lateral*lateral) / denom(r-d) : r+d;
    float a4 = 0.5 / denom(cs) * (log(max(rd,1e-12)) - sn*log(max(re,1e-12)));
    float a5cs = angleRatio(eta*(xx+q*cs) + xx*(r+xx)*sn, xi*(r+xx)*cs) * (cs/denom(cs));
    float f = d*q/denom(r*re) + q*sn/denom(re) + a4*sn;
    float g = d*q/denom(r*rx) + sn*angleRatio(xi*eta,q*r) - a5cs*sn;
    return -float2(f,g) / 6.283185307179586;
}

float Displacement(float4 pos : SV_Position) : SV_Target
{
    float2 degreesFromFault = grid.xy + floor(pos.xy)*grid.zw;
    if (degreesFromFault.x > 180) degreesFromFault.x -= 360;
    if (degreesFromFault.x < -180) degreesFromFault.x += 360;
    float2 xy = degreesFromFault * projection.xy;
    float x = dot(xy,projection.zw);
    float y = xy.x*projection.w - xy.y*projection.z + 0.5*geometry.w*geometry.y;
    float p = y*geometry.y + source.x*geometry.x;
    float q = y*geometry.x - source.x*geometry.y;
    float2 slip = primitive(x+geometry.z,p,q) - primitive(x+geometry.z,p-geometry.w,q)
                - primitive(x-geometry.z,p,q) + primitive(x-geometry.z,p-geometry.w,q);
    return -dot(slip,source.yz);
}

Texture2D<float4> stateTexture : register(t0);
Texture2D<float3> bottomTexture : register(t1);
Texture2D<float> deltaTexture : register(t2);
float4 ApplyRupture(float4 pos : SV_Position) : SV_Target
{
    int2 ij = int2(pos.xy);
    uint nx, ny;
    deltaTexture.GetDimensions(nx,ny);
    int2 p = clamp(ij-2,int2(0,0),int2(nx,ny)-1);
    float4 state = stateTexture.Load(int3(ij,0));
    float bed = bottomTexture.Load(int3(ij,0)).z;
    if (state.x > bed)
        state.x = max(bed,state.x + deltaTexture.Load(int3(p,0)));
    return state;
}

// For bottom deformation, t2 contains the new physical cell-average bed,
// while t1 still contains the old bed. Translate the state by the same
// represented bed increment, preserving depth (including dry cells).
float4 ApplyBottomRupture(float4 pos : SV_Position) : SV_Target
{
    int2 ij = int2(pos.xy);
    uint nx, ny;
    deltaTexture.GetDimensions(nx,ny);
    int2 p = clamp(ij-2,int2(0,0),int2(nx,ny)-1);
    float4 state = stateTexture.Load(int3(ij,0));
    float oldBed = bottomTexture.Load(int3(ij,0)).z;
    float newBed = deltaTexture.Load(int3(p,0));
    float shift = newBed - oldBed;
    float moved = state.x + shift;
    state.x = state.x > oldBed ? max(newBed,moved) :
              state.x < oldBed ? min(newBed,moved) : newBed;
    return state;
}
