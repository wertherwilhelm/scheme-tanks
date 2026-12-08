#include "map.h"

#include <zombie/embedding.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>

namespace tanks {

namespace {

constexpr std::size_t kMaxBlocks = 200;
constexpr double kStartClearance = kTankRadius + 4;     // room a tank needs where it starts

/// A file's first line without its comment marker: the one-line description shown in lists.
std::string first_comment_line(const std::filesystem::path& path) {
    std::ifstream in(path);
    std::string line;
    std::getline(in, line);
    const std::size_t text = line.find_first_not_of("; ");
    return text == std::string::npos ? "" : line.substr(text);
}

bool inside_block(const std::vector<Rect>& blocks, double x, double y, double clearance) {
    for (const Rect& block : blocks) {
        if (x > block.left - clearance && x < block.right + clearance && y > block.top - clearance
            && y < block.bottom + clearance)
            return true;
    }
    return false;
}

}  // namespace

std::vector<MapFile> map_library() {
    std::vector<MapFile> maps;
    std::error_code ignored;
    for (const auto& entry : std::filesystem::directory_iterator(TANK_MAPS_DIR, ignored)) {
        if (entry.path().extension() != ".scm") continue;
        maps.push_back({entry.path().stem().string(), entry.path(), first_comment_line(entry.path())});
    }
    std::sort(maps.begin(), maps.end(), [](const MapFile& a, const MapFile& b) { return a.name < b.name; });
    return maps;
}

Map load_map(const std::string& name_or_path) {
    // A bare name means a file in the maps directory.
    std::filesystem::path path = name_or_path;
    if (!std::filesystem::exists(path))
        path = std::filesystem::path(TANK_MAPS_DIR) / (name_or_path + ".scm");

    Map map;
    map.name = path.stem().string();
    map.summary = first_comment_line(path);
    map.blocks.clear();
    std::vector<std::pair<double, double>> starts;

    // The map file is a Scheme program; these are the procedures it can call. A mistake in
    // one (a throw here) stops the program and is reported with the procedure's name.
    zombie::engine scheme;
    scheme.set("arena-size", kWorldSize);
    scheme.bind("block", [&](double left, double top, double right, double bottom) {
        if (!(left < right && top < bottom))
            throw std::invalid_argument("a block needs left < right and top < bottom");
        if (left < 0 || top < 0 || right > kWorldSize || bottom > kWorldSize)
            throw std::invalid_argument("a block must lie inside the arena (0 to 800)");
        if (map.blocks.size() >= kMaxBlocks) throw std::invalid_argument("too many blocks (the limit is 200)");
        map.blocks.push_back({left, top, right, bottom});
    });
    scheme.bind("start", [&](double x, double y) {
        if (starts.size() >= kTankCount) throw std::invalid_argument("a map has at most four starts");
        starts.push_back({x, y});
    });

    try {
        scheme.load(path);
    } catch (const std::exception& failure) {
        throw std::runtime_error("map " + map.name + ": " + failure.what());
    }

    // Starts the map did not give stay at their default corners. Every start must be on
    // open ground, with room for a tank, and clear of the other starts.
    for (std::size_t slot = 0; slot < starts.size(); ++slot) map.starts[slot] = starts[slot];
    for (int slot = 0; slot < kTankCount; ++slot) {
        const auto [x, y] = map.starts[slot];
        const std::string where = "map " + map.name + ": start " + std::to_string(slot + 1) + " ("
                                  + std::to_string(static_cast<int>(x)) + ", "
                                  + std::to_string(static_cast<int>(y)) + ")";
        if (x < kStartClearance || y < kStartClearance || x > kWorldSize - kStartClearance
            || y > kWorldSize - kStartClearance)
            throw std::runtime_error(where + " is outside the arena");
        if (inside_block(map.blocks, x, y, kStartClearance))
            throw std::runtime_error(where + " is inside or touching a block"
                                     + (static_cast<std::size_t>(slot) < starts.size()
                                            ? "" : "; give the map a (start x y) for it"));
        for (int other = 0; other < slot; ++other) {
            if (std::hypot(x - map.starts[other].first, y - map.starts[other].second) < 3 * kTankRadius)
                throw std::runtime_error(where + " is on top of start " + std::to_string(other + 1));
        }
    }
    return map;
}

}  // namespace tanks
