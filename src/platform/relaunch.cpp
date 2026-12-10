#include "platform/relaunch.hpp"

#include <cstdio>

#include <switch.h>

bool scheduleReturn(const LaunchArgs& args) {
    if (!envHasNextLoad()) return false;
    const std::string cmd = buildReturnCommand(args);
    return R_SUCCEEDED(envSetNextLoad(sanitizeArg(args.returnPath).c_str(), cmd.c_str()));
}

bool scheduleHomeReturn(const std::string& path) {
    if (!envHasNextLoad()) return false;
    const std::string p = sanitizeArg(path);
    const std::string cmd = "\"" + p + "\"";
    return R_SUCCEEDED(envSetNextLoad(p.c_str(), cmd.c_str()));
}

bool returnFileExists(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
}
