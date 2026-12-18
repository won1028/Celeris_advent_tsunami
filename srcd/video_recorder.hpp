#pragma once
#include <d3d11.h>
#include <cstdint>
#include <memory>
#include <string>

// Screen recording never re-renders the model. The render thread copies the
// map viewport to a shared GPU ring; a separate device/worker encodes it.
class ScreenVideoRecorder {
public:
    ScreenVideoRecorder(const std::string& directory, unsigned fps, std::uint32_t bitrateBps, unsigned resolution,
                        bool speedup, double modelDuration, double videoLength);
    bool captureDue(double modelTime) const noexcept;
    ~ScreenVideoRecorder();
    ScreenVideoRecorder(const ScreenVideoRecorder&) = delete;
    ScreenVideoRecorder& operator=(const ScreenVideoRecorder&) = delete;

    // Call only from the existing render thread after GUI composition and
    // before Present. Failures disable recording, not the simulation.
    void capture(ID3D11Device* device, ID3D11DeviceContext* context,
                 ID3D11RenderTargetView* target, UINT width, UINT height, double modelTime) noexcept;
    std::string status() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
