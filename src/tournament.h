// tournament.h — play many headless matches and report how each slot did.
#pragma once

#include "arena.h"

namespace tanks {

/// Run `matches` matches with scattered starting positions (seeded, so repeatable) and
/// print a results table to stdout. Returns 0, or 1 if any program failed to load.
int run_tournament(Arena& arena, int matches, unsigned seed);

/// Run one match to its end without real-time delays and print the outcome.
int run_headless(Arena& arena, int max_ticks, const MatchOptions& options);

}  // namespace tanks
