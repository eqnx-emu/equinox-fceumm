#pragma once

// Running the game faster than it plays: more than one core frame per refresh.

inline constexpr int kMaxSpeed = 3;
// The time of a 60 Hz refresh that the core frames may take; the rest is for drawing.
inline constexpr double kFastBudgetMs = 12.0;

// Whether to run another core frame in this refresh, after `done` of the `wanted` ones
// took spentMs. The first always runs; the others only while, at the pace so far, the
// next one ends within the budget. A console that cannot reach the speed goes as fast
// as it can instead of falling behind.
inline bool moreFrames(int done, int wanted, double spentMs, double budgetMs = kFastBudgetMs) {
    if (done >= wanted) return false;
    return done == 0 || spentMs / done * (done + 1) <= budgetMs;
}
