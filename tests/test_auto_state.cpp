#include "auto_state.hpp"

#include <filesystem>

#include "doctest/doctest.h"
#include "file_io.hpp"

using Bytes = std::vector<uint8_t>;

TEST_CASE("the automatic state comes back with the save it was made with") {
    const Bytes state{1, 2, 3, 4};
    const auto file = packAutoState(state, 7);
    CHECK(unpackAutoState(file, 7) == state);
}

TEST_CASE("the automatic state is left out when the save changed since") {
    const auto file = packAutoState(Bytes{1, 2, 3, 4}, 7);
    CHECK_FALSE(unpackAutoState(file, 8));
}

TEST_CASE("a damaged automatic state is left out") {
    const auto good = packAutoState(Bytes{1, 2, 3, 4}, 7);
    for (size_t i = 0; i < good.size(); ++i) {
        auto bad = good;
        bad[i] ^= 1;
        CHECK_FALSE(unpackAutoState(bad, 7));
    }
    for (size_t n = 0; n < good.size(); ++n) CHECK_FALSE(unpackAutoState(Bytes(good.begin(), good.begin() + n), 7));
}

TEST_CASE("a save file is known by its contents") {
    const auto dir = std::filesystem::temp_directory_path() / "eqx_auto_state";
    std::filesystem::remove_all(dir);
    const std::string path = (dir / "Game.srm").string();
    const uint64_t none = saveFileId(path);
    REQUIRE(writeFileAtomic(path, Bytes{1, 2}));
    const uint64_t first = saveFileId(path);
    CHECK(first != none);
    REQUIRE(writeFileAtomic(path, Bytes{1, 3}));
    CHECK(saveFileId(path) != first);
    REQUIRE(writeFileAtomic(path, Bytes{1, 2}));
    CHECK(saveFileId(path) == first);
    std::filesystem::remove_all(dir);
}

TEST_CASE("a save file cut short is known by the copy the game reads") {
    const auto dir = std::filesystem::temp_directory_path() / "eqx_auto_state_cut";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "Game.srm").string();
    REQUIRE(writeFileAtomic(path + ".bak", Bytes{1, 2, 3, 4}));
    const uint64_t whole = saveFileId(path + ".bak");
    REQUIRE(writeFileAtomic(path, Bytes{1, 2}));
    CHECK(saveFileId(path, 4) == whole);
    CHECK(saveFileId(path) != whole);
    std::filesystem::remove_all(dir);
}
