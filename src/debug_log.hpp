#pragma once

// Debug mode, in the format Equinox and Solstice read (equinox-debug FORMAT.md, v1). While
// sdmc:/equinox/debug/enabled exists, a game writes runner-<YYYYMMDD-HHMMSS>-<core>.jsonl
// beside it: an `info` line, an `r` line per second and `e` lines for events. A worker thread
// writes them, so the SD card never stalls a frame. Without the marker nothing opens: no file,
// no thread, and frame() returns at once.

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

#ifdef __SWITCH__
#include <switch.h>
#endif

inline constexpr const char* kDebugMarker = "sdmc:/equinox/debug/enabled";
inline constexpr const char* kDebugDir = "sdmc:/equinox/debug";

inline std::string debugLogPath(const std::string& dir, const std::tm& local, const char* core) {
    char name[32];
    std::snprintf(name, sizeof name, "/runner-%04d%02d%02d-%02d%02d%02d-", local.tm_year + 1900, local.tm_mon + 1,
                  local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
    return dir + name + core + ".jsonl";
}

inline void appendJson(std::string& out, std::string_view s) {
    out += '"';
    for (const char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char esc[8];
            std::snprintf(esc, sizeof esc, "\\u%04x", static_cast<unsigned>(c));
            out += esc;
        } else {
            out += c;
        }
    }
    out += '"';
}

// One second of play. `ms` is the time the refreshes took, the frames are the core's.
struct DebugSecond {
    double ms = 0, maxMs = 0;
    int refreshes = 0, frames = 0, speed = 1;
    size_t underruns = 0, overruns = 0;
    double cpu = -1;  // % of one CPU core; below 0 not known
    int bat = -1;     // below 0 not known
};

inline std::string runnerLine(long long t, const char* core, const DebugSecond& s) {
    char line[320];
    char audio[64] = "", cpu[16] = "null", bat[16] = "null";
    // Faster than 1x the sound is off, so the audio counts say nothing: left out.
    if (s.speed == 1)
        std::snprintf(audio, sizeof audio, ",\"audio_underruns\":%zu,\"audio_overruns\":%zu", s.underruns, s.overruns);
    if (s.cpu >= 0) std::snprintf(cpu, sizeof cpu, "%.1f", s.cpu);
    if (s.bat >= 0) std::snprintf(bat, sizeof bat, "%d", s.bat);
    std::snprintf(line, sizeof line,
                  "{\"t\":%lld,\"k\":\"r\",\"core\":\"%s\",\"game_fps\":%.1f,\"frame_ms\":%.2f,\"frame_ms_max\":%.2f,"
                  "\"speed\":%d%s,\"cpu\":%s,\"bat_pct\":%s}",
                  t, core, s.ms > 0 ? s.frames * 1000.0 / s.ms : 0.0, s.refreshes ? s.ms / s.refreshes : 0.0, s.maxMs,
                  s.speed, audio, cpu, bat);
    return line;
}

inline long long unixMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

class DebugLog {
public:
    DebugLog() = default;
    DebugLog(const DebugLog&) = delete;
    DebugLog& operator=(const DebugLog&) = delete;
    ~DebugLog() { close(); }

    // Records only when `marker` exists and the file opens in `dir`. `game` is a title, never a path.
    bool open(const char* marker, const std::string& dir, const std::tm& local, const char* core,
              const char* version, std::string_view game) {
        std::FILE* m = std::fopen(marker, "rb");
        if (!m) return false;
        std::fclose(m);
        file_ = std::fopen(debugLogPath(dir, local, core).c_str(), "ab");
        if (!file_) return false;
        core_ = core;
        pending_.reserve(8192);
        out_.reserve(8192);
        try {
            writer_ = std::thread([this] { loop(); });
        } catch (const std::system_error&) {
            std::fclose(file_);
            file_ = nullptr;
            return false;
        }
#ifdef __SWITCH__
        psm_ = R_SUCCEEDED(psmInitialize());
#endif
        threadTicks(run_, tick_);
        std::string line = "{\"t\":" + std::to_string(unixMs()) + ",\"k\":\"info\",\"core\":";
        appendJson(line, core);
        line += ",\"version\":";
        appendJson(line, version);
        line += ",\"game\":";
        appendJson(line, game);
        line += ",\"debug_version\":1}";
        push(line);
        event("runner_start");
        return true;
    }
    bool on() const { return file_ != nullptr; }

    void event(const char* ev, std::string_view msg = {}) {
        if (!file_) return;
        std::string line = "{\"t\":" + std::to_string(unixMs()) + ",\"k\":\"e\",\"ev\":\"" + ev + '"';
        if (!msg.empty()) {
            line += ",\"msg\":";
            appendJson(line, msg);
        }
        line += '}';
        push(line);
    }

    // Once per refresh, on the thread that runs the core: the ms since the last refresh, the
    // core frames run in it, the speed, and the audio counters since the start.
    void frame(double ms, int frames, int speed, size_t underruns, size_t overruns) {
        if (!file_) return;
        if (speed != s_.speed) event("speed", std::to_string(speed) + "x");
        s_.speed = speed;
        s_.ms += ms;
        if (ms > s_.maxMs) s_.maxMs = ms;
        ++s_.refreshes;
        s_.frames += frames;
        if (s_.ms < 1000) return;
        s_.underruns = grewBy(underruns_, underruns);
        s_.overruns = grewBy(overruns_, overruns);
        underruns_ = underruns;
        overruns_ = overruns;
        uint64_t run = 0, tick = 0;
        if (threadTicks(run, tick) && tick > tick_) s_.cpu = 100.0 * (run - run_) / (tick - tick_);
        run_ = run;
        tick_ = tick;
#ifdef __SWITCH__
        u32 pct = 0;
        if (psm_ && R_SUCCEEDED(psmGetBatteryChargePercentage(&pct))) s_.bat = static_cast<int>(pct);
#endif
        push(runnerLine(unixMs(), core_, s_));
        s_ = DebugSecond{};
        s_.speed = speed;
    }

    // Writes runner_end and what is left, then stops.
    void close() {
        if (!file_) return;
        event("runner_end");
        {
            std::lock_guard lock(m_);
            stop_ = true;
        }
        cv_.notify_one();
        writer_.join();
        std::fclose(file_);
        file_ = nullptr;
#ifdef __SWITCH__
        if (psm_) psmExit();
        psm_ = false;
#endif
    }

private:
    // A counter that went back (a new audio device) started again from 0.
    static size_t grewBy(size_t before, size_t now) { return now >= before ? now - before : now; }

    // The calling thread's CPU time and the clock, in system ticks. False off the Switch.
    static bool threadTicks(uint64_t& run, uint64_t& tick) {
#ifdef __SWITCH__
        tick = armGetSystemTick();
        return R_SUCCEEDED(svcGetInfo(&run, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, UINT64_MAX));
#else
        (void)run;
        (void)tick;
        return false;
#endif
    }

    void push(const std::string& line) {
        {
            std::lock_guard lock(m_);
            pending_ += line;
            pending_ += '\n';
        }
        cv_.notify_one();
    }

    void loop() {
        std::unique_lock lock(m_);
        for (;;) {
            cv_.wait(lock, [this] { return stop_ || !pending_.empty(); });
            if (pending_.empty()) return;
            out_.swap(pending_);
            lock.unlock();
            std::fwrite(out_.data(), 1, out_.size(), file_);
            std::fflush(file_);
            out_.clear();
            lock.lock();
        }
    }

    std::FILE* file_ = nullptr;
    const char* core_ = "";
    DebugSecond s_;
    size_t underruns_ = 0, overruns_ = 0;
    uint64_t run_ = 0, tick_ = 0;
    bool psm_ = false;
    std::mutex m_;
    std::condition_variable cv_;
    std::string pending_, out_;
    bool stop_ = false;
    std::thread writer_;
};
