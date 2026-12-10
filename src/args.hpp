#pragma once

#include <optional>
#include <string>
#include <string_view>

constexpr int kProtocolVersion = 1;

struct LaunchArgs {
    int protocol = 0;
    std::string rom, title, saves, states, returnPath, resumeToken, cover, video;
};

// Reads: <self> --protocol 1 --rom <p> --title <t> --saves <dir> --states <dir>
//             --return <equinox.nro> --resume <token> [--cover <png>] [--video <json>]
// Returns std::nullopt when --rom or --return is missing, or protocol != kProtocolVersion.
std::optional<LaunchArgs> parseArgs(int argc, const char* const* argv);

// Line handed to envSetNextLoad: "\"<returnPath>\" --resume \"<token>\"".
std::string buildReturnCommand(const LaunchArgs& args);

// Drops double quotes and control characters: libnx's argv parser has no escapes.
std::string sanitizeArg(std::string_view s);

// Where to go back to when the launch line did not parse: the --return value when there
// is one, else kDefaultReturn (Equinox's own default). std::nullopt when the runner was
// started with no arguments, which is how hbmenu opens it, so its exit is left alone.
constexpr const char* kDefaultReturn = "sdmc:/switch/Equinox.nro";
std::optional<std::string> fallbackReturnPath(int argc, const char* const* argv);
