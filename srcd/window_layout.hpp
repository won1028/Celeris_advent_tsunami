#pragma once
#include <algorithm>
#include <cmath>

// Fit the actual map (not the control panel or title bar) in the available
// client area, using the same physical width/length as the Fixed view camera.
namespace WindowLayout {
struct MapSize { int width, height; };

inline MapSize fitDomain(double domainWidth,double domainLength,int availableWidth,int availableHeight)
{
    if (!std::isfinite(domainWidth) || !std::isfinite(domainLength) ||
        domainWidth<=0 || domainLength<=0 || availableWidth<=0 || availableHeight<=0)
        return {0,0};
    // Normalize by the longest physical dimension before scaling so that the
    // result is bounded by the desktop work area even for very large domains.
    const double longest=std::max(domainWidth,domainLength);
    const double w=domainWidth/longest, h=domainLength/longest;
    const double scale=std::min(availableWidth/w,availableHeight/h);
    return {std::min(availableWidth,std::max(1,int(std::lround(w*scale)))),
            std::min(availableHeight,std::max(1,int(std::lround(h*scale))))};
}
}
