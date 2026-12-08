// ui.h — the arena window: live battlefield, roster, and a Scheme editor (plain X11).
#pragma once

#include "arena.h"
#include <string>

namespace tanks {

/// Open the window and run until it is closed. Returns the process exit code.
int run_window(Arena& arena, const MatchOptions& options);

/// Drive the window programmatically (controls, editor), save a screenshot as a PPM file,
/// and report PASS/FAIL. Needs an X11 display.
int run_ui_test(Arena& arena, const std::string& screenshot_path);

}  // namespace tanks
