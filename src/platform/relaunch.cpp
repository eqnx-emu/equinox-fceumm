#include "platform/relaunch.hpp"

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
