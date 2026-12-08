// arena.h — the match: four tanks, their shells, and the rules that move them.
//
// The arena owns all physics. Each tick it shows every living tank the same snapshot of
// the world, collects what each brain asks for, and then applies movement, shooting and
// damage. Brains never touch this state directly.
#pragma once

#include "brain_process.h"
#include "geometry.h"
#include "map.h"
#include "protocol.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace tanks {

struct Tank {
    // Who it is.
    std::string name;
    std::string source;             // the Scheme program text (edited in the UI)
    std::string program_path;       // where that text is written for the brain to load

    // Where it is.
    double x = 0, y = 0;
    double heading = 0, turret = 0;
    double vx = 0, vy = 0;
    double health = 0;
    double cooldown = 0;

    // What it was last told to do.
    Command command;

    // How it is doing.
    int shots = 0, hits = 0, kills = 0;
    double damage_dealt = 0;

    // Its brain.
    BrainProcess brain;
    std::string status = "Ready";   // shown in the roster; the error text after a fault
    std::string log;                // the last thing the program printed
    std::string say;                // speech bubble text
    double say_seconds = 0;         // how much longer to show it
    int strikes = 0;                // ticks missed while waiting for one overdue answer
    bool awaiting_reply = false;    // the brain still owes an answer to an earlier tick
    std::chrono::steady_clock::time_point asked_at{};   // when that question was sent

    bool alive() const { return health > 0; }
};

struct Shell {
    double x, y, vx, vy;
    double life;                    // seconds left
    int owner;
};

struct Effect {                     // an expanding ring: a hit, a kill, a shell on a wall
    double x, y;
    double life;                    // seconds left
    double lifetime;                // seconds it started with
};

struct MatchOptions {
    bool random_start = false;      // scatter the tanks instead of using the four corners
    unsigned seed = 0;              // for random_start
};

struct BotFile {
    std::string name;               // file name without ".scm"
    std::filesystem::path path;
    std::string summary;            // its first comment line: "HUNTER / close the gap ..."
};

class Arena {
public:
    /// `executable` is this program's own path; brains are started as `executable --brain`.
    explicit Arena(std::string executable);
    ~Arena();

    /// The .scm files shipped in the bots directory, sorted by name.
    static std::vector<BotFile> library();

    /// Choose the battlefield (takes effect at the next reset()).
    void set_map(Map map) { m_next_map = std::move(map); }
    /// The map being played now, and the one the next reset() will use.
    const Map& map() const { return m_map; }
    const Map& next_map() const { return m_next_map; }

    /// Put a program in a slot (takes effect at the next reset()).
    void set_program(int slot, const std::string& name, const std::string& source);

    /// Start a new match: restart every brain from its current source and place the tanks.
    /// Returns false if any program failed to load (that tank starts destroyed; its status
    /// holds the error). The match is playable either way.
    bool reset(const MatchOptions& options = {});

    /// Advance the simulation by one tick (1/30 s). Does nothing once the match has ended.
    void step();

    int alive_count() const;

    std::array<Tank, kTankCount> tanks;
    unsigned keys = 0;              // Key bits held down now; every brain sees them next tick
    std::vector<Shell> shells;
    std::vector<Effect> effects;
    double time = 0;                // elapsed match seconds
    bool ended = false;
    int winner = -1;                // slot of the winner; -1 while running, or for a draw
    std::string result;             // "<name> wins", "Draw at time limit", "No survivors"

private:
    Snapshot snapshot_for(int slot) const;
    void collect_commands();
    void strike(Tank& tank);
    void disqualify(Tank& tank, const std::string& reason);

    void move_tanks();
    void separate_tanks();
    void fire_guns();
    void advance_shells();
    void age_effects();
    void check_for_end();

    void add_effect(double x, double y, double lifetime);

    std::string m_executable;
    std::filesystem::path m_session_dir;    // holds the program files the brains load
    Map m_map;                              // in play (its blocks are geometry's obstacles())
    Map m_next_map;                         // chosen for the next match
};

}  // namespace tanks
