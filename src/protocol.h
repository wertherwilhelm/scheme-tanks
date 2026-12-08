// protocol.h — what the arena and a brain process say to each other, one text line each way.
//
//   arena -> brain   a Snapshot: the world at the start of the tick, as numbers
//   brain -> arena   "OK" + a Command, or "ERR <message>" if the Scheme program failed
//
// On start-up the brain sends one line: "READY <style>", or "ERR <message>" if the program
// did not load.
#pragma once

#include "geometry.h"
#include <array>
#include <string>
#include <vector>

namespace tanks {

struct TankState {
    bool alive = false;
    double x = 0, y = 0;
    double heading = 0, turret = 0;     // degrees
    double health = 0;
    double vx = 0, vy = 0;              // units/second over the last tick
};

struct ShellState {
    int owner = 0;                      // slot of the tank that fired it
    double x = 0, y = 0, vx = 0, vy = 0;
};

/// The keys a person can drive a tank with. A snapshot carries which are held down.
enum Key : unsigned {
    kKeyUp = 1u << 0,
    kKeyDown = 1u << 1,
    kKeyLeft = 1u << 2,
    kKeyRight = 1u << 3,
    kKeySpace = 1u << 4,
};

/// The world as one tank sees it at the start of a tick. Every tank gets the same world.
struct Snapshot {
    int self = 0;                       // this tank's slot, 0..3
    double cooldown = 0;                // seconds until this tank's gun can fire
    double time = 0;                    // elapsed match seconds
    unsigned keys = 0;                  // Key bits held down on the keyboard right now
    std::array<TankState, kTankCount> tanks{};
    std::vector<ShellState> shells;
};

/// What a brain asks its tank to do this tick. The arena clamps everything again.
struct Command {
    double drive = 0;                   // -1..1
    double turn = 0;                    // hull degrees this tick
    double aim = 0;                     // turret degrees this tick
    bool fire = false;
    std::string say;                    // shown above the tank, if not empty
    std::string log;                    // anything the program printed
};

std::string encode(const Snapshot& snapshot);                  // ends with '\n'
bool decode(const std::string& line, Snapshot& snapshot);

std::string encode(const Command& command);                    // "OK ...", ends with '\n'
bool decode(const std::string& line, Command& command);        // false unless an "OK" line

/// Make arbitrary text safe to put in one field of one line, and keep it short.
std::string single_line(std::string text, std::size_t max_length = 220);

}  // namespace tanks
