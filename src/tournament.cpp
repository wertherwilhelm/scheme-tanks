#include "tournament.h"

#include <array>
#include <iomanip>
#include <iostream>

namespace tanks {

namespace {

struct Record {
    int wins = 0, kills = 0, shots = 0, hits = 0, faults = 0;
    double damage = 0, health_left = 0;
};

void print_tank_line(const Tank& tank) {
    std::cout << "  " << std::left << std::setw(10) << tank.name << std::right << std::setw(4)
              << static_cast<int>(tank.health) << " HP  " << std::setw(3) << tank.hits << "/"
              << std::left << std::setw(3) << tank.shots << " hits  " << tank.status << "\n";
}

}  // namespace

int run_headless(Arena& arena, int max_ticks, const MatchOptions& options) {
    const bool loaded = arena.reset(options);
    for (int tick = 0; tick < max_ticks && !arena.ended; ++tick) arena.step();

    std::cout << "Simulated " << std::fixed << std::setprecision(1) << arena.time << " seconds. "
              << (arena.ended ? arena.result : "Still fighting") << "\n";
    for (const Tank& tank : arena.tanks) print_tank_line(tank);
    return loaded ? 0 : 1;
}

int run_tournament(Arena& arena, int matches, unsigned seed) {
    std::array<Record, kTankCount> records{};
    int draws = 0;
    bool all_loaded = true;

    for (int match = 0; match < matches; ++match) {
        all_loaded &= arena.reset({.random_start = true, .seed = seed + static_cast<unsigned>(match)});
        while (!arena.ended) arena.step();

        if (arena.winner >= 0) ++records[arena.winner].wins;
        else ++draws;
        for (int slot = 0; slot < kTankCount; ++slot) {
            const Tank& tank = arena.tanks[slot];
            Record& record = records[slot];
            record.kills += tank.kills;
            record.shots += tank.shots;
            record.hits += tank.hits;
            record.damage += tank.damage_dealt;
            record.health_left += tank.health;
            // Anything other than winning or being shot is a brain failure.
            if (!tank.alive() && tank.status.rfind("Destroyed", 0) != 0) ++record.faults;
        }
        std::cout << "match " << std::setw(3) << match + 1 << ": " << arena.result << " ("
                  << std::fixed << std::setprecision(0) << arena.time << " s)\n";
    }

    std::cout << "\n" << matches << " matches, seed " << seed << ", " << draws << " draws\n"
              << "slot  bot         wins  kills  accuracy  damage/match  health/match  faults\n";
    for (int slot = 0; slot < kTankCount; ++slot) {
        const Record& record = records[slot];
        const double accuracy = record.shots ? 100.0 * record.hits / record.shots : 0.0;
        std::cout << std::setw(4) << slot + 1 << "  " << std::left << std::setw(10)
                  << arena.tanks[slot].name << std::right << std::setw(6) << record.wins
                  << std::setw(7) << record.kills << std::setw(8) << std::setprecision(0) << accuracy
                  << "%" << std::setw(14) << std::setprecision(1) << record.damage / matches
                  << std::setw(14) << record.health_left / matches << std::setw(8) << record.faults
                  << "\n";
    }
    return all_loaded ? 0 : 1;
}

}  // namespace tanks
