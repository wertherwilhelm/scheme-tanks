#include "brain.h"

#include "geometry.h"
#include "protocol.h"

#include <zombie/embedding.h>

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace tanks {

// What a program sees of the world, as the lists it gets from (enemies) and (shells).
struct EnemyView {
    int id;
    double x, y, health, distance, bearing;
};

struct ShellView {
    double x, y, vx, vy;
};

}  // namespace tanks

// Each crosses into Scheme as a list of its fields, in this order.
ZOMBIE_RECORD(tanks::EnemyView, id, x, y, health, distance, bearing);
ZOMBIE_RECORD(tanks::ShellView, x, y, vx, vy);
ZOMBIE_RECORD(tanks::Rect, left, top, right, bottom);

namespace tanks {

namespace {

// A program is written in one of two styles:
//
//   Callback   it defines (tick), which is called once per simulation step.
//   Program    it defines (run), a procedure that runs for the whole match and calls
//              (next-tick!) whenever it has finished deciding what to do this step.
//
// The Program style lets a brain be straight-line code with its own loops and local state
// instead of a state machine spread across globals. (run) is a Scheme thread; it and this
// host take strict turns, one tick each. All of that is in scheme/prelude.scm — to this
// file a Program is just a Scheme procedure, (%step!), called once per tick.
enum class Style { Callback, Program };

zombie::backend backend_from_environment() {
    const char* chosen = std::getenv("TANKS_BACKEND");
    const std::string name = chosen ? chosen : "bytecode";
    if (name == "interpreter") return zombie::backend::interpreter;
    if (name == "toyvm")       return zombie::backend::toyvm;
    if (name == "bytecode")    return zombie::backend::bytecode;
    if (name == "coreir")      return zombie::backend::coreir;
    if (name == "native")      return zombie::backend::native;
    throw std::runtime_error("TANKS_BACKEND: unknown backend '" + name + "'");
}

class Brain {
public:
    Brain(const std::string& prelude_path, const std::string& program_path);

    Style style() const { return m_style; }

    /// Advance one tick: show the program `world`, return what it asked for.
    /// Throws (zombie::error, with the Scheme message) if the program failed.
    Command tick(const Snapshot& world);

private:
    void bind_sensors();
    void bind_commands();
    void observe(const Snapshot& world);

    const TankState& self() const { return m_world.tanks[m_world.self]; }
    const TankState* enemy() const { return m_enemy < 0 ? nullptr : &m_world.tanks[m_enemy]; }
    double distance_to(const TankState& other) const { return std::hypot(other.x - self().x, other.y - self().y); }
    double bearing_to(const TankState& other) const { return bearing_of(other.x - self().x, other.y - self().y); }

    // Private to this tank: its own heap and globals. TANKS_BACKEND picks another of
    // Zombie's evaluators (for comparing them; every one must play the same match).
    zombie::engine m_scheme{{.backend = backend_from_environment()}};
    Style m_style = Style::Callback;
    std::function<void()> m_tick;           // Callback: the program's (tick)
    std::function<bool()> m_step;           // Program: run one tick; false once (run) has ended
    bool m_run_ended = false;

    // The current tick, as the program sees it and as it answers.
    Snapshot m_world;
    int m_enemy = -1;                       // nearest living opponent's slot, or -1
    Command m_command;
};

Brain::Brain(const std::string& prelude_path, const std::string& program_path) {
    m_scheme.capture_output();
    bind_sensors();
    bind_commands();

    try {
        m_scheme.load(prelude_path);
    } catch (const zombie::error& failure) {
        throw std::runtime_error(std::string("prelude: ") + failure.what());
    }
    m_scheme.load(program_path);

    if (auto tick = m_scheme.find_function<void()>("tick")) {
        m_style = Style::Callback;
        m_tick = *tick;
    } else if (m_scheme.defined("run")) {
        m_style = Style::Program;
        m_scheme.run("(%start-program!)");                  // (run), as a Scheme thread
        m_step = m_scheme.function<bool()>("%step!");
    } else {
        throw std::runtime_error("The program must define (tick) or (run)");
    }
    (void)m_scheme.take_output();           // anything printed while loading is not a tick's log
}

// ---- What the program can see ------------------------------------------------------------

void Brain::bind_sensors() {
    auto& s = m_scheme;

    // Itself.
    s.bind("self-x", [this] { return self().x; });
    s.bind("self-y", [this] { return self().y; });
    s.bind("heading", [this] { return self().heading; });
    s.bind("turret-heading", [this] { return self().turret; });
    s.bind("health", [this] { return self().health; });
    s.bind("cooldown", [this] { return m_world.cooldown; });
    s.bind("tank-id", [this] { return m_world.self; });
    s.bind("time", [this] { return m_world.time; });
    s.bind("wall-distance", [this] {
        return std::min({self().x, self().y, kWorldSize - self().x, kWorldSize - self().y});
    });

    // The nearest living opponent. With nobody left these all read 0 / #f.
    s.bind("enemy-x", [this] { return enemy() ? enemy()->x : 0.0; });
    s.bind("enemy-y", [this] { return enemy() ? enemy()->y : 0.0; });
    s.bind("enemy-vx", [this] { return enemy() ? enemy()->vx : 0.0; });
    s.bind("enemy-vy", [this] { return enemy() ? enemy()->vy : 0.0; });
    s.bind("enemy-heading", [this] { return enemy() ? enemy()->heading : 0.0; });
    s.bind("enemy-health", [this] { return enemy() ? enemy()->health : 0.0; });
    s.bind("enemy-distance", [this] { return enemy() ? distance_to(*enemy()) : 0.0; });
    s.bind("enemy-bearing", [this] { return enemy() ? bearing_to(*enemy()) : 0.0; });
    s.bind("enemy-visible?", [this] {
        return enemy() && line_clear(self().x, self().y, enemy()->x, enemy()->y);
    });
    s.bind("enemies-left", [this] {
        int count = 0;
        for (int i = 0; i < kTankCount; ++i) count += (i != m_world.self && m_world.tanks[i].alive);
        return count;
    });

    // Everything at once, as lists of rows.
    s.bind("enemies", [this] {              // ((id x y health distance bearing) ...)
        std::vector<EnemyView> seen;
        for (int i = 0; i < kTankCount; ++i) {
            const TankState& tank = m_world.tanks[i];
            if (i == m_world.self || !tank.alive) continue;
            seen.push_back({i, tank.x, tank.y, tank.health, distance_to(tank), bearing_to(tank)});
        }
        return seen;
    });
    s.bind("shells", [this] {               // enemy shells in flight: ((x y vx vy) ...)
        std::vector<ShellView> incoming;
        for (const ShellState& shell : m_world.shells)
            if (shell.owner != m_world.self) incoming.push_back({shell.x, shell.y, shell.vx, shell.vy});
        return incoming;
    });
    s.bind("obstacles", [] {                // the blocks: ((left top right bottom) ...)
        return obstacles();
    });

    // The keyboard, for a tank a person drives: (key-down? 'left). Every program can see
    // it, so a program can also be half automatic (you steer, it aims).
    s.bind("key-down?", [this](const zombie::symbol& key) {
        if (key.name == "up") return (m_world.keys & kKeyUp) != 0;
        if (key.name == "down") return (m_world.keys & kKeyDown) != 0;
        if (key.name == "left") return (m_world.keys & kKeyLeft) != 0;
        if (key.name == "right") return (m_world.keys & kKeyRight) != 0;
        if (key.name == "space") return (m_world.keys & kKeySpace) != 0;
        throw std::invalid_argument("the keys are up, down, left, right and space, not " + key.name);
    });

    // Geometry.
    s.bind("angle-delta", [](double target, double current) { return wrap_degrees(target - current); });
    s.bind("bearing-to", [this](double x, double y) { return bearing_of(x - self().x, y - self().y); });
    s.bind("distance-to", [this](double x, double y) { return std::hypot(x - self().x, y - self().y); });
    s.bind("scan", [this](double bearing) { return ray_distance(self().x, self().y, bearing); });
    s.bind("clear-shot?", [this](double x, double y) { return line_clear(self().x, self().y, x, y); });
}

// ---- What the program can do -------------------------------------------------------------

void Brain::bind_commands() {
    auto& s = m_scheme;
    s.bind("throttle!", [this](double amount) { m_command.drive = clamp_finite(amount, -1, 1); });
    s.bind("turn!", [this](double degrees) {
        m_command.turn = clamp_finite(degrees, -kMaxTurnPerTick, kMaxTurnPerTick);
    });
    s.bind("aim!", [this](double degrees) {
        m_command.aim = clamp_finite(degrees, -kMaxAimPerTick, kMaxAimPerTick);
    });
    s.bind("fire!", [this] { m_command.fire = true; });
    s.bind("say!", [this](std::string text) { m_command.say = std::move(text); });
    // (next-tick!) is Scheme: see scheme/prelude.scm.
}

// ---- One tick ----------------------------------------------------------------------------

void Brain::observe(const Snapshot& world) {
    m_world = world;
    m_command = Command{};

    m_enemy = -1;
    double nearest = 0;
    for (int i = 0; i < kTankCount; ++i) {
        if (i == m_world.self || !m_world.tanks[i].alive) continue;
        const double distance = distance_to(m_world.tanks[i]);
        if (m_enemy < 0 || distance < nearest) {
            m_enemy = i;
            nearest = distance;
        }
    }
}

Command Brain::tick(const Snapshot& world) {
    observe(world);

    if (m_style == Style::Callback) {
        m_tick();
    } else if (!m_run_ended && !m_step()) {
        // (run) has ended. If it failed, joining its thread raises the error it raised.
        m_run_ended = true;
        m_scheme.run("(thread-join! %program-thread)");
        m_command.say = "(run) returned";       // it simply finished: the tank idles from now on
    }

    m_command.log = m_scheme.take_output();
    return m_command;
}

}  // namespace

int run_brain(const std::string& program_path, const std::string& prelude_path,
              const std::string& blocks_path) {
    try {
        // The map's blocks, one "left top right bottom" per line, as the arena wrote them.
        if (!blocks_path.empty()) {
            std::ifstream in(blocks_path);
            if (!in) throw std::runtime_error("cannot read the map's blocks: " + blocks_path);
            std::vector<Rect> blocks;
            Rect block{};
            while (in >> block.left >> block.top >> block.right >> block.bottom) blocks.push_back(block);
            set_obstacles(std::move(blocks));
        }
        Brain brain(prelude_path, program_path);
        std::cout << "READY " << (brain.style() == Style::Callback ? "tick" : "run") << "\n" << std::flush;

        std::string line;
        while (std::getline(std::cin, line)) {
            Snapshot world;
            if (!decode(line, world)) {
                std::cout << "ERR malformed snapshot\n" << std::flush;
                return 2;
            }
            try {
                std::cout << encode(brain.tick(world)) << std::flush;
            } catch (const std::exception& failure) {
                std::cout << "ERR " << single_line(failure.what()) << "\n" << std::flush;
                return 3;
            }
        }
        return 0;       // the arena closed the pipe; the engine stops the program's thread
    } catch (const std::exception& failure) {
        std::cout << "ERR " << single_line(failure.what()) << "\n" << std::flush;
        return 1;
    }
}

}  // namespace tanks
