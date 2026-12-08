// map.h — a battlefield layout: where the blocks are and where the tanks start.
//
// A map is a small Scheme program (maps/*.scm) that calls
//
//     (block left top right bottom)     a solid block, in arena units (0..800)
//     (start x y)                       a starting position; up to four, in slot order
//
// so a layout can be written out block by block or generated with a loop. Its first
// comment line is its description.
#pragma once

#include "geometry.h"

#include <array>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace tanks {

struct Map {
    std::string name = "crossroads";                // file name without ".scm"
    std::string summary;                            // its first comment line
    std::vector<Rect> blocks = default_obstacles();
    // Where each slot starts (unless starts are scattered). Default: the four corners.
    std::array<std::pair<double, double>, kTankCount> starts = {{{150, 150}, {650, 150}, {150, 650}, {650, 650}}};
};

struct MapFile {
    std::string name;
    std::filesystem::path path;
    std::string summary;
};

/// The maps shipped in the maps directory, sorted by name.
std::vector<MapFile> map_library();

/// Load a map by library name ("pillars") or by file path. Throws std::runtime_error with
/// a message naming the file if it cannot be read, is not valid Scheme, or describes a
/// layout that cannot be played (a block outside the arena, a start inside a block, ...).
Map load_map(const std::string& name_or_path);

}  // namespace tanks
