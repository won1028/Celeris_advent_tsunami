#include "startup_progress.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#endif

#include <atomic>
#include <algorithm>
#include <chrono>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

namespace StartupProgress {
namespace {
    using Clock = std::chrono::steady_clock;

    struct Entry {
        std::string title;
        Clock::time_point start;
        Clock::time_point end;
        bool ended = false;
        bool interrupted = false;
    };

    struct State {
        std::atomic<bool> running{false};
        std::mutex mutex;
        std::thread windowThread;
        std::uint64_t generation = 0;
        Clock::time_point start;
        std::vector<Entry> entries;
        std::string lastReport;

        ~State() {
            running.store(false);
            if (windowThread.joinable()) windowThread.join();
        }
    };

    State& state() {
        static State instance;
        return instance;
    }

    double seconds(Clock::time_point start, Clock::time_point end) {
        return std::chrono::duration<double>(end - start).count();
    }

    LRESULT CALLBACK LoadingWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        // X cancels startup and exits the entire application, not just this window.
        // Do not call finish() here: this is the loading thread and would join itself.
        if (msg == WM_CLOSE) {
            ExitProcess(0);
            return 0;
        }
        return DefWindowProcA(hwnd, msg, wp, lp);
    }

    void setFont(HWND control, HFONT font) {
        if (control)
            SendMessageA(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }

    void loadingWindow() noexcept {
        HWND hwnd = nullptr;
        HFONT uiFont = nullptr;
        try {
            const HINSTANCE instance = GetModuleHandleA(nullptr);
            const char* cls = "CelerisStartupProgressWindow";
            WNDCLASSEXA wc = {};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = LoadingWndProc;
            wc.hInstance = instance;
            wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
            wc.lpszClassName = cls;
            if (!RegisterClassExA(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
                return;

            RECT work = {};
            SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0);
            const int width = 720, height = 520;
            const int x = work.left + std::max(0, (int(work.right-work.left)-width)/2);
            const int y = work.top + std::max(0, (int(work.bottom-work.top)-height)/2);
            hwnd = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                cls, "Celeris-tsunami | Loading", WS_CAPTION | WS_SYSMENU | WS_BORDER,
                x, y, width, height, nullptr, nullptr, instance, nullptr);
            if (!hwnd) return;

            RECT client = {};
            GetClientRect(hwnd, &client);
            const int clientWidth = int(client.right-client.left);
            const int clientHeight = int(client.bottom-client.top);
            HWND current = CreateWindowExA(0, "STATIC", "Initializing simulation...",
                WS_CHILD | WS_VISIBLE, 16, 12, clientWidth-32, 44,
                hwnd, nullptr, instance, nullptr);
            HWND details = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_LEFT | ES_MULTILINE |
                ES_READONLY | ES_AUTOVSCROLL,
                16, 62, clientWidth-32, std::max(60, clientHeight-84),
                hwnd, nullptr, instance, nullptr);
            // Use the ImGui font family at a compact 12-pixel loading-window size.
            uiFont = CreateFontA(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI");
            const HFONT font = uiFont ? uiFont
                : reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
            setFont(current, font);
            setFont(details, font);
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            UpdateWindow(hwnd);

            while (state().running.load()) {
                std::vector<Entry> entries;
                Clock::time_point start;
                {
                    std::lock_guard<std::mutex> lock(state().mutex);
                    entries = state().entries;
                    start = state().start;
                }
                const auto now = Clock::now();
                std::ostringstream headline, body;
                headline << std::fixed << std::setprecision(2)
                         << "Total elapsed: " << seconds(start, now) << " s\r\n";
                bool first = true;
                for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
                    const auto& entry = *it;
                    if (!entry.ended) {
                        headline << (first ? "Current: " : " + ") << entry.title;
                        first = false;
                    }
                }
                if (first) headline << "Preparing next stage...";
                body << std::fixed << std::setprecision(2);
                // New stages are inserted at the top, regardless of completion order.
                for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
                    const auto& entry = *it;
                    const double elapsed = seconds(entry.start, entry.ended ? entry.end : now);
                    body << (entry.ended ? "Done" : "Running")
                         << " | " << elapsed << " s | " << entry.title << "\r\n";
                }
                body << "\r\nConcurrent stages overlap; times are wall-clock durations.";
                if (current) SetWindowTextA(current, headline.str().c_str());
                if (details) {
                    SetWindowTextA(details, body.str().c_str());
                    SendMessageA(details, EM_SETSEL, 0, 0);
                    SendMessageA(details, EM_SCROLLCARET, 0, 0);
                }

                MSG msg;
                while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    if (msg.message == WM_QUIT) break;
                    TranslateMessage(&msg);
                    DispatchMessageA(&msg);
                }
                // The thread owns only its Win32 window, never the D3D device.
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 150, QS_ALLINPUT);
            }
        } catch (...) {
            // Diagnostics must never abort a simulation if the UI is unavailable.
        }
        if (hwnd) DestroyWindow(hwnd);
        if (uiFont) DeleteObject(uiFont);
    }

    std::string csvField(const std::string& title) {
        std::string result = "\"";
        for (char c : title) {
            if (c == '"') result += '"';
            result += c;
        }
        return result + '"';
    }

    bool ensureReportDirectory(const std::string& directory) {
        if (directory.empty()) return false;
        const DWORD attrs = GetFileAttributesA(directory.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES) return (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
        const auto slash = directory.find_last_of("/\\");
        if (slash != std::string::npos && slash > 0) {
            const auto parent = directory.substr(0,slash);
            if ((parent.size()!=2 || parent[1]!=':') && !ensureReportDirectory(parent))
                return false;
        }
        if (CreateDirectoryA(directory.c_str(),nullptr)) return true;
        const DWORD actual = GetFileAttributesA(directory.c_str());
        return actual != INVALID_FILE_ATTRIBUTES && (actual & FILE_ATTRIBUTE_DIRECTORY);
    }

    std::string writeUniqueReport(const std::string& directory, const std::string& contents) {
        for (unsigned suffix = 0; suffix < 10000; ++suffix) {
            const std::string path = directory + "startup_timing" +
                (suffix == 0 ? std::string() : "(" + std::to_string(suffix) + ")") + ".csv";
            HANDLE output = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (output == INVALID_HANDLE_VALUE) {
                const DWORD error = GetLastError();
                if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS) continue;
                return {};
            }
            DWORD written = 0;
            const BOOL ok = WriteFile(output, contents.data(), static_cast<DWORD>(contents.size()), &written, nullptr);
            CloseHandle(output);
            if (ok && written == contents.size()) return path;
            DeleteFileA(path.c_str());
            return {};
        }
        return {};
    }
}

bool active() noexcept {
    return state().running.load();
}

void begin() noexcept {
    auto& s = state();
    if (s.running.load()) return;
    try {
        if (s.windowThread.joinable()) s.windowThread.join();
        {
            std::lock_guard<std::mutex> lock(s.mutex);
            ++s.generation;
            s.entries.clear();
            s.lastReport.clear();
            s.start = Clock::now();
        }
        s.running.store(true);
        try {
            s.windowThread = std::thread(loadingWindow);
        } catch (...) {
            // Still collect the timing report if a loading window cannot be started.
        }
    } catch (...) {
        s.running.store(false);
    }
}

Stage::Stage(const char* title) noexcept {
    next(title);
}

Stage::~Stage() {
    finish();
}

void Stage::next(const char* title) noexcept {
    finish();
    auto& s = state();
    if (!s.running.load()) return;
    try {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (!s.running.load()) return;
        Entry entry;
        entry.title = title;
        entry.start = Clock::now();
        s.entries.push_back(entry);
        index_ = s.entries.size() - 1;
        generation_ = s.generation;
    } catch (...) {
        generation_ = 0;
    }
}

void Stage::finish() noexcept {
    if (generation_ == 0) return;
    auto& s = state();
    try {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.generation == generation_ && index_ < s.entries.size()) {
            auto& entry = s.entries[index_];
            if (!entry.ended) {
                entry.end = Clock::now();
                entry.ended = true;
            }
        }
    } catch (...) {}
    generation_ = 0;
}

void finish(const std::string& casePath, bool completed, bool saveCsv,
            const std::string& outputDirectory) noexcept {
    auto& s = state();
    if (!s.running.exchange(false)) return;
    const auto end = Clock::now();
    try {
        if (!saveCsv) {
            if (s.windowThread.joinable()) s.windowThread.join();
            return;
        }
        std::ostringstream csv;
        csv << "stage,start_s,end_s,duration_s,status\r\n" << std::fixed << std::setprecision(6);
        {
            std::lock_guard<std::mutex> lock(s.mutex);
            for (auto& entry : s.entries) {
                if (!entry.ended) {
                    entry.end = end;
                    entry.ended = true;
                    entry.interrupted = !completed;
                }
                csv << csvField(entry.title) << ',' << seconds(s.start, entry.start) << ','
                    << seconds(s.start, entry.end) << ',' << seconds(entry.start, entry.end)
                    << ',' << (entry.interrupted ? "interrupted" : "completed") << "\r\n";
            }
            const double total = seconds(s.start, end);
            csv << "TOTAL,0," << total << ',' << total << ',' << (completed ? "completed" : "failed") << "\r\n";
        }
        if (s.windowThread.joinable()) s.windowThread.join();
        std::string directory = outputDirectory.empty() || outputDirectory == "NA"
            ? casePath.substr(0, casePath.find_last_of("/\\") + 1) + "output"
            : outputDirectory;
        while (directory.size() > 1 && (directory.back() == '/' || directory.back() == '\\') &&
               !(directory.size()==3 && directory[1]==':'))
            directory.pop_back();
        std::string path;
        if (ensureReportDirectory(directory)) path = writeUniqueReport(directory + "/", csv.str());
        if (path.empty()) {
            char temp[MAX_PATH] = {};
            const DWORD length = GetTempPathA(MAX_PATH, temp);
            if (length > 0 && length < MAX_PATH)
                path = writeUniqueReport(temp, csv.str());
        }
        if (path.empty()) OutputDebugStringA(csv.str().c_str());
        else {
            std::lock_guard<std::mutex> lock(s.mutex);
            s.lastReport = path;
        }
    } catch (...) {
        if (s.windowThread.joinable()) s.windowThread.join();
    }
}

std::string reportPath() {
    auto& s = state();
    std::lock_guard<std::mutex> lock(s.mutex);
    return s.lastReport;
}
}
