#include "paths.hpp"

#include "doctest/doctest.h"

TEST_CASE("srm path uses zip name") {
    CHECK(srmPath("/switch/equinox/saves/nes", "/roms/nes/Super Metroid (USA).zip") ==
          "/switch/equinox/saves/nes/Super Metroid (USA).srm");
}

TEST_CASE("srm path tolerates trailing slash") {
    CHECK(srmPath("/s/", "/r/a.nes") == "/s/a.srm");
}

TEST_CASE("stem keeps dots inside name") {
    CHECK(romStem("/roms/Mr. Do!.nes") == "Mr. Do!");
    CHECK(romStem("C:\\roms\\Mr. Do!.nes") == "Mr. Do!");
    CHECK(romStem("noext") == "noext");
}

TEST_CASE("state path") {
    CHECK(statePath("/st", "/r/Game.zip") == "/st/Game.state");
    CHECK(statePath("/st", "/r/Game.zip", 1) == "/st/Game.state");
    CHECK(statePath("/st", "/r/Game.zip", 4) == "/st/Game.state4");
    CHECK(stateThumbPath("/st", "/r/Game.zip", 4) == "/st/Game.state4.png");
    CHECK(autoStatePath("/st", "/r/Game.zip") == "/st/Game.state.auto");
}

TEST_CASE("the state thumbnail sits beside the state") {
    CHECK(stateThumbPath("/st", "/r/Game.zip") == "/st/Game.state.png");
}

TEST_CASE("video prefs path uses zip name") {
    CHECK(videoPrefsPath("sdmc:/s", "sdmc:/r/Chrono Trigger (USA).zip") ==
          "sdmc:/s/Chrono Trigger (USA).video.json");
}
