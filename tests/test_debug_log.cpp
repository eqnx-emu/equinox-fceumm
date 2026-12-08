#include "debug_log.hpp"

#include "doctest/doctest.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
fs::path dir() {
    static fs::path d = [] {
        auto p = fs::temp_directory_path() / "eqx_test_debug";
        fs::remove_all(p);
        fs::create_directories(p);
        return p;
    }();
    return d;
}
std::string u8(const fs::path& p) {
    auto s = p.u8string();
    return std::string(s.begin(), s.end());
}
std::string marker() {
    const auto p = dir() / "enabled";
    std::ofstream(p).put('\n');
    return u8(p);
}
std::vector<std::string> lines(const std::string& path) {
    std::vector<std::string> out;
    std::ifstream in(path);
    for (std::string l; std::getline(in, l);) out.push_back(l);
    return out;
}
std::tm at(int sec) {
    std::tm tm{};
    tm.tm_year = 2026 - 1900;
    tm.tm_mday = 1;
    tm.tm_sec = sec;
    return tm;
}
bool has(const std::string& line, const std::string& part) { return line.find(part) != std::string::npos; }
}  // namespace

TEST_CASE("the file is named after the local time and the core") {
    std::tm tm{};
    tm.tm_year = 2026 - 1900;
    tm.tm_mon = 11;
    tm.tm_mday = 5;
    tm.tm_hour = 9;
    tm.tm_min = 3;
    tm.tm_sec = 7;
    CHECK(debugLogPath(kDebugDir, tm, "fceumm") == "sdmc:/equinox/debug/runner-20261205-090307-fceumm.jsonl");
}

TEST_CASE("a runner line: unknown values null, no audio counts when faster") {
    DebugSecond s;
    s.ms = 1000;
    s.maxMs = 33.4;
    s.refreshes = 60;
    s.frames = 120;
    s.speed = 2;
    s.underruns = 1;
    s.overruns = 2;
    CHECK(runnerLine(1700000000123, "fceumm", s) ==
          "{\"t\":1700000000123,\"k\":\"r\",\"core\":\"fceumm\",\"game_fps\":120.0,\"frame_ms\":16.67,"
          "\"frame_ms_max\":33.40,\"speed\":2,\"cpu\":null,\"bat_pct\":null}");
    s.cpu = 41.26;
    s.bat = 87;
    CHECK(has(runnerLine(0, "fceumm", s), "\"cpu\":41.3,\"bat_pct\":87}"));
    s.speed = 1;
    CHECK(has(runnerLine(0, "fceumm", s), "\"speed\":1,\"audio_underruns\":1,\"audio_overruns\":2,"));
}

TEST_CASE("without the marker nothing is written") {
    const auto path = debugLogPath(u8(dir()), at(1), "fceumm");
    DebugLog log;
    CHECK_FALSE(log.open(u8(dir() / "missing").c_str(), u8(dir()), at(1), "fceumm", "1.0.0", "Game"));
    CHECK_FALSE(log.on());
    log.event("menu_open");
    log.frame(2000, 1, 1, 0, 0);
    log.close();
    CHECK_FALSE(fs::exists(path));
}

TEST_CASE("one line per second with the average and worst refresh") {
    const auto path = debugLogPath(u8(dir()), at(2), "fceumm");
    {
        DebugLog log;
        REQUIRE(log.open(marker().c_str(), u8(dir()), at(2), "fceumm", "1.6.0", "Chrono \"Trigger\""));
        CHECK(log.on());
        for (int i = 0; i < 60; ++i) log.frame(16.0, 1, 1, 3, 0);
        log.frame(40.0, 0, 1, 3, 1);  // 960 ms + 40: the second ends here
        log.frame(16.0, 1, 1, 5, 1);
        log.event("menu_open");
    }
    const auto l = lines(path);
    REQUIRE(l.size() == 5);
    CHECK(has(l[0], "\"k\":\"info\",\"core\":\"fceumm\",\"version\":\"1.6.0\",\"game\":\"Chrono \\\"Trigger\\\"\","
                    "\"debug_version\":1}"));
    CHECK(has(l[1], "\"k\":\"e\",\"ev\":\"runner_start\"}"));
    CHECK(has(l[2], "\"game_fps\":60.0,\"frame_ms\":16.39,\"frame_ms_max\":40.00,\"speed\":1,"
                    "\"audio_underruns\":3,\"audio_overruns\":1,"));
    CHECK(has(l[3], "\"ev\":\"menu_open\""));
    CHECK(has(l[4], "\"ev\":\"runner_end\""));
}

TEST_CASE("underruns are counted per second, and a speed change is an event") {
    const auto path = debugLogPath(u8(dir()), at(3), "fceumm");
    {
        DebugLog log;
        REQUIRE(log.open(marker().c_str(), u8(dir()), at(3), "fceumm", "1.6.0", "Game"));
        log.frame(1000, 60, 1, 4, 0);
        log.frame(500, 30, 1, 6, 0);
        log.frame(500, 90, 3, 7, 0);
    }
    const auto l = lines(path);
    REQUIRE(l.size() == 6);
    CHECK(has(l[2], "\"audio_underruns\":4,"));
    CHECK(has(l[3], "\"ev\":\"speed\",\"msg\":\"3x\"}"));
    CHECK(has(l[4], "\"game_fps\":120.0,"));
    CHECK(has(l[4], "\"speed\":3,\"cpu\":"));
}

TEST_CASE("a counter that starts again counts from 0") {
    const auto path = debugLogPath(u8(dir()), at(4), "fceumm");
    {
        DebugLog log;
        REQUIRE(log.open(marker().c_str(), u8(dir()), at(4), "fceumm", "1.6.0", "Game"));
        log.frame(1000, 60, 1, 5, 9);
        log.frame(1000, 60, 1, 2, 1);
    }
    const auto l = lines(path);
    REQUIRE(l.size() == 5);
    CHECK(has(l[3], "\"audio_underruns\":2,\"audio_overruns\":1,"));
}
