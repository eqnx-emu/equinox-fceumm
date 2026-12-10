#include "args.hpp"

#include <cstdlib>
#include <cstring>

std::string sanitizeArg(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '"' || u < 0x20 || u == 0x7f) continue;
        out.push_back(c);
    }
    return out;
}

// A value runs until the next "--" flag.
static bool isFlag(const char* t) { return t[0] == '-' && t[1] == '-'; }

std::optional<LaunchArgs> parseArgs(int argc, const char* const* argv) {
    LaunchArgs a;
    // Launchers that don't keep quotes (hbmenu's netloader) split "Super Mario World.zip"
    // into several argv entries; the value loop below joins them back.
    int i = 1;
    while (i < argc) {
        const char* key = argv[i++];
        std::string value;
        bool any = false;
        while (i < argc && !isFlag(argv[i])) {
            if (any) value.push_back(' ');
            value += argv[i++];
            any = true;
        }
        if (!any) continue;  // flag without a value
        if (!std::strcmp(key, "--protocol")) a.protocol = std::atoi(value.c_str());
        else if (!std::strcmp(key, "--rom")) a.rom = value;
        else if (!std::strcmp(key, "--title")) a.title = value;
        else if (!std::strcmp(key, "--saves")) a.saves = value;
        else if (!std::strcmp(key, "--states")) a.states = value;
        else if (!std::strcmp(key, "--return")) a.returnPath = value;
        else if (!std::strcmp(key, "--resume")) a.resumeToken = value;
        else if (!std::strcmp(key, "--cover")) a.cover = value;
        else if (!std::strcmp(key, "--video")) a.video = value;
    }
    if (a.protocol != kProtocolVersion || a.rom.empty() || a.returnPath.empty()) return std::nullopt;
    return a;
}

std::optional<std::string> fallbackReturnPath(int argc, const char* const* argv,
                                              const std::function<bool(const std::string&)>& exists) {
    if (argc <= 1) return std::nullopt;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--return") != 0) continue;
        std::string value;
        bool any = false;
        for (int j = i + 1; j < argc && !isFlag(argv[j]); ++j) {
            if (any) value.push_back(' ');
            value += argv[j];
            any = true;
        }
        if (any) return value;
        break;
    }
    for (const char* candidate : kReturnCandidates)
        if (exists(candidate)) return std::string(candidate);
    return std::nullopt;
}

std::string buildReturnCommand(const LaunchArgs& args) {
    return "\"" + sanitizeArg(args.returnPath) + "\" --resume \"" + sanitizeArg(args.resumeToken) + "\"";
}
