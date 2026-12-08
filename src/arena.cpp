#include "arena.h"

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <fstream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <unistd.h>

namespace tanks {

namespace {

// A brain should answer within the tick budget. One that does not is not thrown out at
// once — a collection pause or a busy machine can make a correct program late — its tank
// just coasts while the answer is overdue. Only an answer overdue by the whole grace period
// (an infinite loop, a deadlock) disqualifies it. Both are wall-clock times, so the rule
// is the same whether the match runs in real time or flat out.
constexpr int kTickBudgetMs = 80;
constexpr int kGraceMs = 500;
constexpr double kSaySeconds = 1.5;     // how long a (say! ...) bubble stays up

const std::array<const char*, kTankCount> kDefaultLineup = {"hunter", "dodger", "sniper", "ambusher"};

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("Cannot read " + path.string());
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

}  // namespace

// ---- Set-up ------------------------------------------------------------------------------

Arena::Arena(std::string executable) : m_executable(std::move(executable)) {
    char pattern[] = "/tmp/scheme-tanks-XXXXXX";
    const char* directory = mkdtemp(pattern);
    if (!directory) throw std::runtime_error("Cannot create a session directory in /tmp");
    m_session_dir = directory;

    for (int slot = 0; slot < kTankCount; ++slot) {
        const std::string name = kDefaultLineup[slot];
        set_program(slot, name, read_file(std::filesystem::path(TANK_BOTS_DIR) / (name + ".scm")));
    }
}

Arena::~Arena() {
    for (Tank& tank : tanks) tank.brain.stop();
    std::error_code ignored;
    std::filesystem::remove_all(m_session_dir, ignored);
}

std::vector<BotFile> Arena::library() {
    std::vector<BotFile> bots;
    std::error_code ignored;
    for (const auto& entry : std::filesystem::directory_iterator(TANK_BOTS_DIR, ignored)) {
        if (entry.path().extension() != ".scm") continue;
        // The summary is the file's first line, without its comment marker.
        std::ifstream in(entry.path());
        std::string summary;
        std::getline(in, summary);
        const std::size_t text = summary.find_first_not_of("; ");
        summary = text == std::string::npos ? "" : summary.substr(text);
        bots.push_back({entry.path().stem().string(), entry.path(), summary});
    }
    std::sort(bots.begin(), bots.end(), [](const BotFile& a, const BotFile& b) { return a.name < b.name; });
    return bots;
}

void Arena::set_program(int slot, const std::string& name, const std::string& source) {
    Tank& tank = tanks.at(slot);
    tank.name = name;
    tank.source = source;
    // One file per slot (not per name): two slots may run the same program.
    tank.program_path = (m_session_dir / ("slot" + std::to_string(slot + 1) + ".scm")).string();
}

bool Arena::reset(const MatchOptions& options) {
    time = 0;
    ended = false;
    winner = -1;
    result.clear();
    shells.clear();
    effects.clear();

    // The map: this process's geometry uses its blocks from here on, and the brains are
    // told them through a file (each brain does its own line-of-sight sums).
    m_map = m_next_map;
    set_obstacles(m_map.blocks);
    const std::string blocks_path = (m_session_dir / "blocks.txt").string();
    {
        std::ofstream blocks(blocks_path);
        blocks.precision(12);
        for (const Rect& block : m_map.blocks)
            blocks << block.left << ' ' << block.top << ' ' << block.right << ' ' << block.bottom << '\n';
    }

    std::mt19937 random(options.seed);
    std::uniform_real_distribution<double> anywhere(60.0, kWorldSize - 60.0);
    std::uniform_real_distribution<double> any_angle(-180.0, 180.0);

    bool all_loaded = true;
    for (int slot = 0; slot < kTankCount; ++slot) {
        Tank& tank = tanks[slot];
        tank.brain.stop();

        if (options.random_start) {
            // Somewhere open, not on top of a tank placed earlier.
            for (int attempt = 0; attempt < 1000; ++attempt) {
                tank.x = anywhere(random);
                tank.y = anywhere(random);
                bool crowded = !is_open_ground(tank.x, tank.y, kTankRadius + 12);
                for (int other = 0; other < slot && !crowded; ++other)
                    crowded = std::hypot(tank.x - tanks[other].x, tank.y - tanks[other].y) < 180;
                if (!crowded) break;
            }
            tank.heading = any_angle(random);
        } else {
            // Where the map says (the four corners unless it gives starts), facing the centre.
            tank.x = m_map.starts[slot].first;
            tank.y = m_map.starts[slot].second;
            tank.heading = bearing_of(kWorldSize / 2 - tank.x, kWorldSize / 2 - tank.y);
        }
        tank.turret = tank.heading;
        tank.vx = tank.vy = tank.cooldown = 0;
        tank.health = kStartHealth;
        tank.command = Command{};
        tank.shots = tank.hits = tank.kills = 0;
        tank.damage_dealt = 0;
        tank.log.clear();
        tank.say.clear();
        tank.say_seconds = 0;
        tank.strikes = 0;
        tank.awaiting_reply = false;

        {
            std::ofstream program(tank.program_path);
            program << tank.source;
        }
        if (tank.brain.start(m_executable, tank.program_path, blocks_path)) {
            tank.status = "Running";
        } else {
            tank.status = tank.brain.error();
            tank.health = 0;
            all_loaded = false;
        }
    }
    return all_loaded;
}

int Arena::alive_count() const {
    int count = 0;
    for (const Tank& tank : tanks) count += tank.alive();
    return count;
}

// ---- One tick ----------------------------------------------------------------------------

void Arena::step() {
    if (ended) return;
    collect_commands();     // every brain sees the world as it is NOW, before anyone moves
    move_tanks();
    separate_tanks();
    fire_guns();
    advance_shells();
    age_effects();
    time += kTickSeconds;
    check_for_end();
}

Snapshot Arena::snapshot_for(int slot) const {
    Snapshot world;
    world.self = slot;
    world.cooldown = tanks[slot].cooldown;
    world.time = time;
    world.keys = keys;
    for (int i = 0; i < kTankCount; ++i) {
        const Tank& tank = tanks[i];
        world.tanks[i] = {tank.alive(), tank.x, tank.y, tank.heading, tank.turret,
                          tank.health, tank.vx, tank.vy};
    }
    world.shells.reserve(shells.size());
    for (const Shell& shell : shells)
        world.shells.push_back({shell.owner, shell.x, shell.y, shell.vx, shell.vy});
    return world;
}

void Arena::collect_commands() {
    std::array<bool, kTankCount> asked{};

    // Ask everyone first, so the brains think in parallel...
    for (int slot = 0; slot < kTankCount; ++slot) {
        Tank& tank = tanks[slot];
        if (!tank.alive()) continue;
        tank.command = Command{};       // a tank that gets no answer this tick coasts to a stop

        if (tank.awaiting_reply) {
            // It missed an earlier deadline. Give that answer one more tick budget to turn
            // up, within what is left of the grace period.
            const auto overdue = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - tank.asked_at).count();
            const int wait = static_cast<int>(std::clamp<long long>(kGraceMs - overdue, 0, kTickBudgetMs));
            std::string late;
            const BrainProcess::Reply reply = tank.brain.receive(late, wait);
            if (reply == BrainProcess::Reply::Closed) {
                disqualify(tank, tank.brain.error());
                continue;
            }
            if (reply == BrainProcess::Reply::Timeout) {
                strike(tank);           // still thinking about a tick that is long gone
                continue;
            }
            tank.awaiting_reply = false;
            if (late.rfind("ERR", 0) == 0) {
                disqualify(tank, late.size() > 4 ? late.substr(4) : late);
                continue;
            }
            // The late answer describes a stale world; drop it and ask afresh.
        }

        if (tank.brain.send(encode(snapshot_for(slot)))) {
            asked[slot] = true;
            tank.awaiting_reply = true;
            tank.asked_at = std::chrono::steady_clock::now();
        } else {
            disqualify(tank, tank.brain.error());
        }
    }

    // ...then collect the answers.
    for (int slot = 0; slot < kTankCount; ++slot) {
        if (!asked[slot]) continue;
        Tank& tank = tanks[slot];
        std::string line;
        switch (tank.brain.receive(line, kTickBudgetMs)) {
            case BrainProcess::Reply::Timeout:
                strike(tank);
                continue;
            case BrainProcess::Reply::Closed:
                disqualify(tank, tank.brain.error());
                continue;
            case BrainProcess::Reply::Line:
                break;
        }
        tank.awaiting_reply = false;

        Command command;
        if (!decode(line, command)) {
            // "ERR <message>": the Scheme program failed this tick.
            disqualify(tank, line.rfind("ERR ", 0) == 0 ? line.substr(4) : line);
            continue;
        }
        // Never trust the other side of a pipe: clamp again here.
        command.drive = clamp_finite(command.drive, -1, 1);
        command.turn = clamp_finite(command.turn, -kMaxTurnPerTick, kMaxTurnPerTick);
        command.aim = clamp_finite(command.aim, -kMaxAimPerTick, kMaxAimPerTick);
        tank.command = command;
        tank.strikes = 0;
        if (tank.status.rfind("Slow", 0) == 0) tank.status = "Running";
        if (!command.log.empty()) tank.log = command.log;
        if (!command.say.empty()) {
            tank.say = command.say;
            tank.say_seconds = kSaySeconds;
        }
    }
}

void Arena::strike(Tank& tank) {
    ++tank.strikes;
    const auto overdue = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - tank.asked_at).count();
    if (overdue >= kGraceMs) {
        disqualify(tank, "Unresponsive: no answer for " + std::to_string(overdue) + " ms (limit "
                             + std::to_string(kGraceMs) + " ms)");
    } else {
        tank.status = "Slow: answer overdue, " + std::to_string(tank.strikes)
                      + (tank.strikes == 1 ? " tick missed" : " ticks missed");
    }
}

void Arena::disqualify(Tank& tank, const std::string& reason) {
    tank.status = reason.empty() ? "Brain failed" : reason;
    tank.health = 0;
    tank.brain.stop();
    add_effect(tank.x, tank.y, 0.7);
}

void Arena::move_tanks() {
    for (Tank& tank : tanks) {
        if (!tank.alive()) continue;
        tank.heading = wrap_degrees(tank.heading + tank.command.turn);
        tank.turret = wrap_degrees(tank.turret + tank.command.aim);

        const double distance = tank.command.drive * kTankSpeed * kTickSeconds;
        double new_x = tank.x + std::cos(to_radians(tank.heading)) * distance;
        double new_y = tank.y + std::sin(to_radians(tank.heading)) * distance;
        keep_in_open_ground(new_x, new_y, kTankRadius);

        // Velocity is what actually happened, so a tank pinned against a wall reads as still.
        tank.vx = (new_x - tank.x) / kTickSeconds;
        tank.vy = (new_y - tank.y) / kTickSeconds;
        tank.x = new_x;
        tank.y = new_y;

        tank.cooldown = std::max(0.0, tank.cooldown - kTickSeconds);
        tank.say_seconds = std::max(0.0, tank.say_seconds - kTickSeconds);
    }
}

void Arena::separate_tanks() {
    // Overlapping tanks push each other apart equally; no damage.
    const double minimum = 2 * kTankRadius;
    for (int i = 0; i < kTankCount; ++i) {
        for (int j = i + 1; j < kTankCount; ++j) {
            Tank& a = tanks[i];
            Tank& b = tanks[j];
            if (!a.alive() || !b.alive()) continue;
            double dx = b.x - a.x, dy = b.y - a.y;
            double distance = std::hypot(dx, dy);
            if (distance >= minimum) continue;
            if (distance < 0.001) {     // exactly on top of each other: pick a direction
                dx = 1;
                dy = 0;
                distance = 1;
            }
            const double push = (minimum - distance) / 2;
            a.x -= dx / distance * push;
            a.y -= dy / distance * push;
            b.x += dx / distance * push;
            b.y += dy / distance * push;
            keep_in_open_ground(a.x, a.y, kTankRadius);
            keep_in_open_ground(b.x, b.y, kTankRadius);
        }
    }
}

void Arena::fire_guns() {
    for (int slot = 0; slot < kTankCount; ++slot) {
        Tank& tank = tanks[slot];
        if (!tank.alive() || !tank.command.fire || tank.cooldown > 0) continue;
        const double dx = std::cos(to_radians(tank.turret)), dy = std::sin(to_radians(tank.turret));
        const double muzzle_x = tank.x + dx * kMuzzleOffset, muzzle_y = tank.y + dy * kMuzzleOffset;
        tank.cooldown = kReloadSeconds;
        ++tank.shots;
        if (line_clear(tank.x, tank.y, muzzle_x, muzzle_y)) {
            shells.push_back({muzzle_x, muzzle_y, dx * kShellSpeed, dy * kShellSpeed,
                              kShellLifeSeconds, slot});
        } else {
            add_effect(muzzle_x, muzzle_y, 0.15);   // the barrel is against a block
        }
    }
}

void Arena::advance_shells() {
    for (Shell& shell : shells) {
        const double old_x = shell.x, old_y = shell.y;
        shell.x += shell.vx * kTickSeconds;
        shell.y += shell.vy * kTickSeconds;
        shell.life -= kTickSeconds;
        const double dx = shell.x - old_x, dy = shell.y - old_y;
        const double length_squared = dx * dx + dy * dy;

        // The first tank this tick's flight path passes through. Testing the swept segment,
        // not just the end point, means a fast shell cannot jump over a tank.
        int victim = -1;
        double victim_at = 2.0;         // fraction of the path at closest approach
        for (int slot = 0; slot < kTankCount; ++slot) {
            const Tank& tank = tanks[slot];
            if (slot == shell.owner || !tank.alive()) continue;
            const double along = std::clamp(((tank.x - old_x) * dx + (tank.y - old_y) * dy) / length_squared, 0.0, 1.0);
            const double miss = std::hypot(tank.x - old_x - along * dx, tank.y - old_y - along * dy);
            if (miss < kTankRadius && along < victim_at) {
                victim = slot;
                victim_at = along;
            }
        }

        // A block in the way stops the shell — unless it reaches a tank first.
        const double block_at = first_obstacle_hit(old_x, old_y, shell.x, shell.y);
        if (block_at <= 1.0 && block_at < victim_at) {
            add_effect(old_x + dx * block_at, old_y + dy * block_at, 0.15);
            shell.life = 0;
            continue;
        }
        if (victim < 0) continue;

        Tank& target = tanks[victim];
        Tank& shooter = tanks[shell.owner];
        const double damage = std::min(kShellDamage, target.health);
        target.health -= damage;
        shooter.damage_dealt += damage;
        ++shooter.hits;
        shell.life = 0;
        if (target.alive()) {
            add_effect(target.x, target.y, 0.25);
        } else {
            ++shooter.kills;
            target.status = "Destroyed by " + shooter.name;
            target.brain.stop();
            add_effect(target.x, target.y, 0.7);
        }
    }
    std::erase_if(shells, [](const Shell& shell) {
        return shell.life <= 0 || shell.x < 0 || shell.y < 0 || shell.x > kWorldSize || shell.y > kWorldSize;
    });
}

void Arena::add_effect(double x, double y, double lifetime) {
    effects.push_back({x, y, lifetime, lifetime});
}

void Arena::age_effects() {
    for (Effect& effect : effects) effect.life -= kTickSeconds;
    std::erase_if(effects, [](const Effect& effect) { return effect.life <= 0; });
}

void Arena::check_for_end() {
    if (alive_count() > 1 && time < kMatchSeconds - 1e-9) return;   // (time is a sum of 1/30s)
    ended = true;

    // Last tank standing wins; at the time limit, the healthiest; equal health is a draw.
    double best = -1;
    bool tie = false;
    for (int slot = 0; slot < kTankCount; ++slot) {
        const Tank& tank = tanks[slot];
        if (!tank.alive()) continue;
        if (tank.health > best) {
            best = tank.health;
            winner = slot;
            tie = false;
        } else if (tank.health == best) {
            tie = true;
        }
    }
    if (winner < 0) {
        result = "No survivors";
    } else if (tie) {
        winner = -1;
        result = "Draw at time limit";
    } else {
        result = tanks[winner].name + " wins";
    }
    for (Tank& tank : tanks) {
        if (tank.alive()) tank.status = "Survived";
        tank.brain.stop();
    }
}

}  // namespace tanks
