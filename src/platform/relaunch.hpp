#pragma once

#include "args.hpp"

// Schedules Equinox to open when this process exits. False when the loader
// (hbmenu) does not support chain-loading.
bool scheduleReturn(const LaunchArgs& args);

// Same, for a launch line that did not parse: Equinox opens at its home screen, since no
// resume token is passed (Equinox ignores a missing one).
bool scheduleHomeReturn(const std::string& path);

// True when a file opens at `path` (an sdmc: path on the Switch). Picks the return path.
bool returnFileExists(const std::string& path);
