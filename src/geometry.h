// geometry.h — the rules of the world that both the arena and the brains need:
// constants, angle helpers, and the static obstacle layout with ray/segment queries.
//
// Conventions: angles are degrees, 0 points right (+x), positive is clockwise on screen
// (+y is down). The arena is a square of kWorldSize units with (0, 0) at the upper left.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>
#include <limits>

namespace tanks {

// ---- Rules -------------------------------------------------------------------------------

constexpr double kPi = 3.141592653589793;
constexpr int kTankCount = 4;

constexpr double kTicksPerSecond = 30.0;
constexpr double kTickSeconds = 1.0 / kTicksPerSecond;
constexpr double kMatchSeconds = 120.0;

constexpr double kWorldSize = 800.0;
constexpr double kTankRadius = 18.0;
constexpr double kTankSpeed = 105.0;        // units/second at full throttle
constexpr double kMaxTurnPerTick = 6.0;     // hull, degrees
constexpr double kMaxAimPerTick = 12.0;     // turret, degrees
constexpr double kStartHealth = 100.0;

constexpr double kShellSpeed = 390.0;       // units/second
constexpr double kShellDamage = 20.0;
constexpr double kShellLifeSeconds = 2.8;
constexpr double kReloadSeconds = 0.65;
constexpr double kMuzzleOffset = 25.0;      // shells appear this far in front of the tank

// ---- Angles ------------------------------------------------------------------------------

inline double to_radians(double degrees) { return degrees * kPi / 180.0; }
inline double to_degrees(double radians) { return radians * 180.0 / kPi; }

/// Normalise an angle to [-180, 180).
inline double wrap_degrees(double degrees) {
    double wrapped = std::fmod(degrees + 180.0, 360.0);
    if (wrapped < 0) wrapped += 360.0;
    return wrapped - 180.0;
}

/// Bearing, in degrees, of the vector (dx, dy).
inline double bearing_of(double dx, double dy) { return to_degrees(std::atan2(dy, dx)); }

/// Clamp to [lo, hi]; a NaN or infinity (a bot returning garbage) becomes 0.
inline double clamp_finite(double value, double lo, double hi) {
    return std::isfinite(value) ? std::clamp(value, lo, hi) : 0.0;
}

// ---- Obstacles ---------------------------------------------------------------------------

struct Rect {
    double left, top, right, bottom;

    bool contains(double x, double y) const {
        return x >= left && x <= right && y >= top && y <= bottom;
    }
};

/// The layout every program starts with: a centre block and four bars.
inline std::vector<Rect> default_obstacles() {
    return {
        {360, 360, 440, 440},    // centre
        {170, 380, 270, 420},    // west bar
        {530, 380, 630, 420},    // east bar
        {380, 170, 420, 270},    // north bar
        {380, 530, 420, 630},    // south bar
    };
}

namespace detail {
inline std::vector<Rect>& current_obstacles() {
    static std::vector<Rect> blocks = default_obstacles();
    return blocks;
}
}  // namespace detail

/// The solid blocks of the map being played. Tanks cannot enter them and shells stop at
/// them. Every geometry function below reads this; a process sets it once per match (the
/// arena from the chosen map, each brain from what the arena tells it).
inline const std::vector<Rect>& obstacles() { return detail::current_obstacles(); }
inline void set_obstacles(std::vector<Rect> blocks) { detail::current_obstacles() = std::move(blocks); }

/// Where along the segment (x0,y0)->(x1,y1) it first enters `rect`, as a fraction in
/// [0, 1]; a value above 1 means it never does. (Slab test.)
inline double segment_entry(const Rect& rect, double x0, double y0, double x1, double y1) {
    const double miss = 2.0;
    double enter = 0.0, leave = 1.0;
    const double origin[2] = {x0, y0};
    const double delta[2] = {x1 - x0, y1 - y0};
    const double low[2] = {rect.left, rect.top};
    const double high[2] = {rect.right, rect.bottom};
    for (int axis = 0; axis < 2; ++axis) {
        if (std::abs(delta[axis]) < 1e-12) {
            if (origin[axis] < low[axis] || origin[axis] > high[axis]) return miss;
            continue;
        }
        double t0 = (low[axis] - origin[axis]) / delta[axis];
        double t1 = (high[axis] - origin[axis]) / delta[axis];
        if (t0 > t1) std::swap(t0, t1);
        enter = std::max(enter, t0);
        leave = std::min(leave, t1);
        if (enter > leave) return miss;
    }
    return enter;
}

/// Fraction along the segment at which it first hits any obstacle (above 1: clear).
inline double first_obstacle_hit(double x0, double y0, double x1, double y1) {
    double first = 2.0;
    for (const Rect& block : obstacles())
        first = std::min(first, segment_entry(block, x0, y0, x1, y1));
    return first;
}

/// True if nothing solid lies between the two points.
inline bool line_clear(double x0, double y0, double x1, double y1) {
    return first_obstacle_hit(x0, y0, x1, y1) > 1.0;
}

/// Distance from (x, y) along `bearing` to the first obstacle or arena wall.
inline double ray_distance(double x, double y, double bearing) {
    const double dx = std::cos(to_radians(bearing)), dy = std::sin(to_radians(bearing));
    double nearest = std::numeric_limits<double>::infinity();
    // Arena walls.
    if (dx > 1e-12) nearest = std::min(nearest, (kWorldSize - x) / dx);
    if (dx < -1e-12) nearest = std::min(nearest, -x / dx);
    if (dy > 1e-12) nearest = std::min(nearest, (kWorldSize - y) / dy);
    if (dy < -1e-12) nearest = std::min(nearest, -y / dy);
    // Obstacles: cast a segment long enough to cross the whole arena.
    const double reach = 2.0 * kWorldSize;
    const double hit = first_obstacle_hit(x, y, x + dx * reach, y + dy * reach);
    if (hit <= 1.0) nearest = std::min(nearest, hit * reach);
    return std::max(0.0, nearest);
}

/// Move a circle of `radius` centred at (x, y) out of the walls and out of every obstacle.
inline void keep_in_open_ground(double& x, double& y, double radius) {
    x = std::clamp(x, radius, kWorldSize - radius);
    y = std::clamp(y, radius, kWorldSize - radius);
    for (const Rect& block : obstacles()) {
        const double nearest_x = std::clamp(x, block.left, block.right);
        const double nearest_y = std::clamp(y, block.top, block.bottom);
        double dx = x - nearest_x, dy = y - nearest_y;
        double distance = std::hypot(dx, dy);
        if (distance >= radius) continue;
        if (distance > 1e-9) {
            // Centre is outside the block: push straight away from the nearest point.
            x = nearest_x + dx / distance * radius;
            y = nearest_y + dy / distance * radius;
        } else {
            // Centre is inside the block: leave through the closest face.
            const double to_left = x - block.left, to_right = block.right - x;
            const double to_top = y - block.top, to_bottom = block.bottom - y;
            const double least = std::min({to_left, to_right, to_top, to_bottom});
            if (least == to_left) x = block.left - radius;
            else if (least == to_right) x = block.right + radius;
            else if (least == to_top) y = block.top - radius;
            else y = block.bottom + radius;
        }
    }
    x = std::clamp(x, radius, kWorldSize - radius);
    y = std::clamp(y, radius, kWorldSize - radius);
}

/// True if a circle of `radius` at (x, y) touches no wall or obstacle.
inline bool is_open_ground(double x, double y, double radius) {
    double moved_x = x, moved_y = y;
    keep_in_open_ground(moved_x, moved_y, radius);
    return std::abs(moved_x - x) < 1e-9 && std::abs(moved_y - y) < 1e-9;
}

}  // namespace tanks
