#include "speed.hpp"

#include "doctest/doctest.h"

TEST_CASE("one frame per refresh at normal speed, whatever it costs") {
    CHECK(moreFrames(0, 1, 0));
    CHECK_FALSE(moreFrames(1, 1, 1));
    CHECK_FALSE(moreFrames(0, 0, 0));
}

TEST_CASE("faster runs the frames that fit in the refresh") {
    CHECK(moreFrames(1, 3, 3));
    CHECK(moreFrames(2, 3, 7.9));
    CHECK_FALSE(moreFrames(3, 3, 9));
}

TEST_CASE("a slow console goes as fast as it can") {
    CHECK(moreFrames(0, 3, 0));
    CHECK_FALSE(moreFrames(1, 3, 7));
    CHECK(moreFrames(1, 3, 6));
    CHECK_FALSE(moreFrames(2, 3, 9));
}
