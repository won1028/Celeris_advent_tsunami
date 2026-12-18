#pragma once
#include <cmath>
#include <cstdint>
#include <stdexcept>

// The fixed-duration mode records at the right end of each equal interval
// in model time. The first interval's frame has video PTS zero.
namespace VideoTiming {
inline std::uint64_t frameCount(unsigned fps,double seconds)
{
    const double count=double(fps)*seconds;
    // Bound the result before llround and require at least one video frame.
    if (fps==0 || !std::isfinite(count) || count<0.5 || count>2147483647.0)
        throw std::runtime_error("output.video.vid_length_s must specify 1 to 2147483647 frames");
    return static_cast<std::uint64_t>(std::llround(count));
}

inline std::uint64_t dueFrames(double modelTime,double modelDuration,std::uint64_t count)
{
    if (!(modelTime>0) || !std::isfinite(modelTime) || count==0) return 0;
    if (modelTime>=modelDuration) return count;
    // Multiply before dividing, and allow a tiny numerical tolerance at an
    // interval boundary. No repeated additions of the capture interval.
    const double position=modelTime*double(count)/modelDuration;
    const auto due=static_cast<std::uint64_t>(std::floor(position+1e-9));
    return due<count ? due : count;
}

inline std::int64_t timestamp(std::uint64_t frame,unsigned fps)
{
    // Media Foundation PTS/duration units are 100 ns, calculated separately
    // for each frame; rounding does not accumulate at 24/30/60 fps.
    constexpr std::uint64_t ticksPerSecond=10000000;
    return static_cast<std::int64_t>((frame/fps)*ticksPerSecond+
                                    (frame%fps)*ticksPerSecond/fps);
}
}
