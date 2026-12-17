#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace StartupProgress {
    // Only active between input loading and the first presented frame.
    void begin() noexcept;
    bool active() noexcept;
    // The window and timers always run; saveCsv controls writing the report.
    void finish(const std::string& casePath, bool completed, bool saveCsv,
                const std::string& outputDirectory = "") noexcept;
    std::string reportPath();

    // Scopes may run concurrently (terrain reconstruction and Okada maps).
    // Once loading finishes they are inexpensive no-ops.
    class Stage {
    public:
        explicit Stage(const char* title) noexcept;
        ~Stage();
        Stage(const Stage&) = delete;
        Stage& operator=(const Stage&) = delete;
        void next(const char* title) noexcept;
        void finish() noexcept;
    private:
        std::uint64_t generation_ = 0;
        std::size_t index_ = 0;
    };
}
