#include "selftest.h"

#include "arena.h"
#include "editor.h"
#include "geometry.h"
#include "map.h"
#include "protocol.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace tanks {

namespace {

void require(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("TEST FAILED: " + what);
}

bool near(double a, double b) { return std::abs(a - b) < 1e-6; }

void pass(const std::string& what) { std::cout << "PASS " << what << "\n"; }

// A program that does nothing, for slots a test is not about.
const char* const kIdle = "(define (tick) 0)";

/// Put the same quiet program in every slot, then `program` in slot 0.
void load(Arena& arena, const std::string& program, const std::string& others = kIdle) {
    arena.set_program(0, "subject", program);
    for (int slot = 1; slot < kTankCount; ++slot) arena.set_program(slot, "idle" + std::to_string(slot), others);
}

// ---- Pure logic: no processes ------------------------------------------------------------

void test_geometry() {
    require(near(wrap_degrees(190), -170) && near(wrap_degrees(-190), 170) && near(wrap_degrees(360), 0),
            "wrap_degrees");
    require(near(bearing_of(0, 1), 90) && near(bearing_of(-1, 0), 180), "bearing_of: +y is clockwise");
    require(near(clamp_finite(std::nan(""), -1, 1), 0) && near(clamp_finite(9, -1, 1), 1), "clamp_finite");

    // From the west edge looking east along y=400: the west bar starts at x=170.
    require(near(ray_distance(100, 400, 0), 70), "ray stops at the first block");
    require(near(ray_distance(100, 100, 180), 100), "ray stops at the arena wall");
    require(!line_clear(150, 150, 650, 650), "the centre block breaks the diagonal");
    require(line_clear(150, 150, 650, 150), "a clear line along the north side");

    double x = 400, y = 350;                    // overlapping the top of the centre block
    keep_in_open_ground(x, y, kTankRadius);
    require(is_open_ground(x, y, kTankRadius - 1e-6) && y < 345, "a tank is pushed out of a block");
    x = -50, y = 900;
    keep_in_open_ground(x, y, kTankRadius);
    require(near(x, kTankRadius) && near(y, kWorldSize - kTankRadius), "a tank is kept inside the walls");
    pass("geometry: angles, rays, line of sight, collision");
}

void test_protocol() {
    Snapshot sent;
    sent.self = 2;
    sent.cooldown = 0.25;
    sent.time = 12.5;
    sent.keys = kKeyLeft | kKeySpace;
    sent.tanks[1] = {true, 10.5, 20.25, -90, 45, 60, 3, -4};
    sent.shells = {{3, 1, 2, 3, 4}, {0, 5, 6, 7, 8}};
    Snapshot got;
    require(decode(encode(sent), got), "snapshot decodes");
    require(got.self == 2 && near(got.cooldown, 0.25) && near(got.time, 12.5)
                && got.keys == (kKeyLeft | kKeySpace), "snapshot header");
    require(got.tanks[1].alive && near(got.tanks[1].y, 20.25) && near(got.tanks[1].vy, -4)
                && !got.tanks[0].alive, "snapshot tanks");
    require(got.shells.size() == 2 && got.shells[1].owner == 0 && near(got.shells[1].vy, 8), "snapshot shells");
    require(!decode("1 2", got), "a truncated snapshot is rejected");

    Command asked;
    asked.drive = -0.5;
    asked.turn = 6;
    asked.aim = -12;
    asked.fire = true;
    asked.say = "two words";
    asked.log = "printed\ttext\nhere";
    Command answer;
    std::string line = encode(asked);
    line.pop_back();                            // the reader strips the newline
    require(decode(line, answer), "command decodes");
    require(near(answer.drive, -0.5) && near(answer.aim, -12) && answer.fire, "command numbers");
    require(answer.say == "two words" && answer.log == "printed text here", "command text fields");
    require(!decode("ERR something broke", answer), "an ERR line is not a command");
    pass("protocol: snapshot and command round trip");
}

void test_editor() {
    std::string text = "ab\ncdef\n";
    Editor editor;
    editor.attach(&text);
    require(editor.line_count() == 3 && editor.cursor_line() == 0, "editor lines");
    editor.move_to(1, 99);
    require(editor.cursor_line() == 1 && editor.cursor_column() == 4, "click past the end of a line");
    editor.move_lines(-1);
    require(editor.cursor_line() == 0 && editor.cursor_column() == 2, "moving up clamps the column");
    require(editor.insert("X") && text == "abX\ncdef\n", "insert");
    require(editor.backspace() && text == "ab\ncdef\n", "backspace");
    editor.move_to_start();
    require(!editor.backspace() && editor.erase_forward() && text == "b\ncdef\n", "delete forward");
    editor.move_to_end();
    editor.reveal_cursor(1);
    require(editor.first_visible_line() == 2, "reveal scrolls to the cursor");
    pass("editor: cursor movement and editing");
}

// ---- Whole matches with real brain processes ---------------------------------------------

void test_sample_battle(Arena& arena) {
    require(arena.reset(), "the shipped bots load");
    for (int tick = 0; tick < 1200 && !arena.ended; ++tick) arena.step();
    int shots = 0, hits = 0;
    for (const Tank& tank : arena.tanks) {
        shots += tank.shots;
        hits += tank.hits;
        const bool healthy_outcome = tank.alive() || tank.status.rfind("Destroyed", 0) == 0;
        require(healthy_outcome, "shipped bot " + tank.name + " failed: " + tank.status);
    }
    require(shots > 20, "the bots fire");
    require(hits > 0, "shells damage tanks");
    pass("sample battle: " + std::to_string(shots) + " shots, " + std::to_string(hits) + " hits");
}

void test_private_persistent_state(Arena& arena) {
    const std::string counter = "(define n 0) (define (tick) (set! n (+ n 1)) (throttle! (if (= n 1) 1 -1)))";
    load(arena, counter, counter);
    require(arena.reset(), "counting programs load");
    arena.step();
    require(arena.tanks[0].command.drive == 1 && arena.tanks[1].command.drive == 1, "each tank counts its own first tick");
    arena.step();
    require(arena.tanks[0].command.drive == -1 && arena.tanks[1].command.drive == -1, "globals persist between ticks");
    pass("each tank has private, persistent Scheme globals");
}

void test_program_style(Arena& arena) {
    // A brain written as a long-running program with its own loop and local state.
    load(arena, "(define (run) (let loop ((n 0)) (throttle! (if (even? n) 1 -1)) (next-tick!) (loop (+ n 1))))");
    require(arena.reset(), "a (run) program loads");
    require(arena.tanks[0].brain.style() == "run" && arena.tanks[1].brain.style() == "tick", "styles are reported");
    for (int tick = 0; tick < 4; ++tick) {
        arena.step();
        require(arena.tanks[0].command.drive == (tick % 2 == 0 ? 1 : -1), "the program resumes where it left off");
    }

    // A program that finishes: the tank idles; it is not an error.
    load(arena, "(define (run) (throttle! 1) (next-tick!) (throttle! -1) (display \"done\"))");
    require(arena.reset(), "a finite (run) program loads");
    arena.step();
    require(arena.tanks[0].command.drive == 1, "first tick of a finite program");
    arena.step();
    require(arena.tanks[0].command.drive == -1 && arena.tanks[0].log == "done", "last tick of a finite program");
    arena.step();
    require(arena.tanks[0].alive() && arena.tanks[0].command.drive == 0, "after (run) returns the tank idles");

    // A program that fails part way through: the tank is disqualified with ITS error.
    load(arena, "(define (run) (throttle! 1) (next-tick!) (error \"gearbox jammed\" 3))");
    require(arena.reset(), "a failing (run) program loads");
    arena.step();
    require(arena.tanks[0].alive() && arena.tanks[0].command.drive == 1, "it runs until it fails");
    arena.step();
    require(!arena.tanks[0].alive() && arena.tanks[0].status.find("gearbox jammed") != std::string::npos,
            "an error inside (run) is reported: " + arena.tanks[0].status);
    require(arena.tanks[1].alive(), "and costs only that tank");

    // A program that never ends its tick is contained like any other loop.
    load(arena, "(define (run) (let loop () (loop)))");
    require(arena.reset(), "a looping (run) program loads");
    for (int tick = 0; tick < 30 && arena.tanks[0].alive(); ++tick) arena.step();
    require(!arena.tanks[0].alive() && arena.tanks[0].status.rfind("Unresponsive", 0) == 0,
            "a (run) that never calls (next-tick!) is disqualified");

    load(arena, "(define (tick) (next-tick!))");
    require(arena.reset(), "a confused program loads");
    arena.step();
    require(!arena.tanks[0].alive() && arena.tanks[0].status.find("next-tick!") != std::string::npos,
            "(next-tick!) in a (tick) program is reported, not a hang");
    pass("programs written as (run) with (next-tick!)");
}

void test_sensors_and_output(Arena& arena) {
    // From the north-west corner: three enemies, five blocks, no shells yet; the nearest
    // enemies are in plain view but the far corner is behind the centre block.
    load(arena,
         "(define (tick)"
         "  (throttle! (if (and (= (length (enemies)) 3) (= (length (obstacles)) 5) (null? (shells))) 1 -1))"
         "  (turn! (if (clear-shot? 650 650) 6 -6))"
         "  (aim! (if (enemy-visible?) 12 -12))"
         "  (if (and (= (tank-id) 0) (= (enemies-left) 3) (< (abs (- (scan 180) 150)) 0.001)) (fire!))"
         "  (say! \"hello there\")"
         "  (display \"printed\"))");
    require(arena.reset(), "the sensor program loads");
    arena.step();
    const Tank& tank = arena.tanks[0];
    require(tank.alive(), "sensor program ran: " + tank.status);
    require(tank.command.drive == 1, "(enemies), (obstacles), (shells)");
    require(tank.command.turn == -6, "(clear-shot? x y) sees the centre block");
    require(tank.command.aim == 12, "(enemy-visible?)");
    require(tank.command.fire, "(tank-id), (enemies-left), (scan bearing)");
    require(tank.say == "hello there" && tank.log == "printed", "(say! ...) and printed output reach the arena");
    pass("sensors, speech and printed output");
}

void test_obstacles_stop_shells(Arena& arena) {
    load(arena, "(define (tick) (fire!))");
    require(arena.reset(), "the firing program loads");
    // West of the west bar, gun pointing east; a target on the far side of all three blocks.
    arena.tanks[0].x = 100;
    arena.tanks[0].y = 400;
    arena.tanks[0].turret = 0;
    arena.tanks[1].x = 700;
    arena.tanks[1].y = 400;
    for (int tick = 0; tick < 90; ++tick) arena.step();
    require(arena.tanks[0].shots >= 3, "the tank fired");
    require(arena.tanks[0].hits == 0 && arena.tanks[1].health == kStartHealth, "blocks stop shells");

    // The same shot with nothing in the way lands.
    require(arena.reset(), "reload");
    arena.tanks[0].x = 100;
    arena.tanks[0].y = 100;
    arena.tanks[0].turret = 0;
    arena.tanks[1].x = 700;
    arena.tanks[1].y = 100;
    for (int tick = 0; tick < 90; ++tick) arena.step();
    require(arena.tanks[0].hits > 0 && arena.tanks[1].health < kStartHealth, "an open shot hits");
    pass("blocks stop shells; open shots land");
}

void test_slow_and_stuck_brains(Arena& arena) {
    // Late once (well past one tick budget, well inside the grace period): the tank coasts,
    // then carries on.
    load(arena, "(define n 0)"
                "(define (spin k) (if (> k 0) (spin (- k 1)) 0))"
                "(define (tick) (set! n (+ n 1)) (if (= n 2) (spin 1500000)) (throttle! 1))");
    require(arena.reset(), "the slow program loads");
    for (int tick = 0; tick < 12; ++tick) arena.step();
    require(arena.tanks[0].alive(), "one slow tick is forgiven: " + arena.tanks[0].status);
    require(arena.tanks[0].command.drive == 1 && arena.tanks[0].status == "Running", "it recovers and carries on");

    // Never answers: disqualified after the grace period, and nobody else is affected.
    load(arena, "(define (tick) (let loop () (loop)))");
    require(arena.reset(), "the looping program loads");
    const auto start = std::chrono::steady_clock::now();
    for (int tick = 0; tick < 30 && arena.tanks[0].alive(); ++tick) arena.step();
    require(!arena.tanks[0].alive() && arena.tanks[0].status.rfind("Unresponsive", 0) == 0, "a looping brain is disqualified");
    require(std::chrono::steady_clock::now() - start < std::chrono::seconds(3), "and promptly");
    require(arena.tanks[1].alive() && arena.tanks[2].alive(), "the other tanks play on");
    pass("a slow tick is forgiven; an infinite loop is contained");
}

void test_errors_are_contained(Arena& arena) {
    load(arena, "(define (tick) (missing-procedure 1))");
    require(arena.reset(), "a program with a runtime error still loads");
    arena.step();
    require(!arena.tanks[0].alive() && arena.tanks[1].alive(), "a runtime error costs only that tank");
    require(arena.tanks[0].status.find("missing-procedure") != std::string::npos,
            "the roster shows the Scheme error: " + arena.tanks[0].status);

    // Calling a host procedure wrongly is an error that names the procedure and the value.
    load(arena, "(define (tick) (throttle! \"fast\"))");
    require(arena.reset(), "a program with a type error still loads");
    arena.step();
    require(!arena.tanks[0].alive()
                && arena.tanks[0].status.find("throttle!: argument 1: expected a real number, got \"fast\"")
                       != std::string::npos,
            "a wrong argument type is reported: " + arena.tanks[0].status);
    load(arena, "(define (tick) (aim! 1 2))");
    require(arena.reset(), "a program with an arity error still loads");
    arena.step();
    require(!arena.tanks[0].alive()
                && arena.tanks[0].status.find("aim!: expected 1 argument, got 2") != std::string::npos,
            "a wrong argument count is reported: " + arena.tanks[0].status);

    load(arena, "(define (tick)");
    require(!arena.reset(), "a syntax error is reported by reset()");
    require(!arena.tanks[0].alive() && arena.tanks[1].alive(), "a syntax error costs only that tank");

    load(arena, "(define (not-tick) 0)");
    require(!arena.reset() && arena.tanks[0].status.find("(tick) or (run)") != std::string::npos,
            "a program with neither entry point is rejected");
    pass("runtime, syntax and missing-entry-point errors are contained");
}

// ---- Maps --------------------------------------------------------------------------------

/// Write `text` as a map file in the temp directory and return its path.
std::string scratch_map(const std::string& name, const std::string& text) {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / (name + ".scm");
    std::ofstream(path) << text;
    return path.string();
}

/// The message load_map fails with for `text` (fails the test if it loads).
std::string map_error(const std::string& text) {
    try {
        (void)load_map(scratch_map("tanks-selftest-bad-map", text));
    } catch (const std::exception& failure) {
        return failure.what();
    }
    throw std::runtime_error("TEST FAILED: this map should not load:\n" + text);
}

void test_maps_load() {
    // Every shipped map loads and is playable as it stands.
    const std::vector<MapFile> shipped = map_library();
    require(shipped.size() >= 5, "the maps directory has the shipped maps");
    for (const MapFile& file : shipped) {
        const Map map = load_map(file.name);
        require(map.name == file.name && !file.summary.empty(), "map " + file.name + " has a name and a summary");
        for (const auto& [x, y] : map.starts) {
            set_obstacles(map.blocks);
            require(is_open_ground(x, y, kTankRadius), "map " + file.name + " starts its tanks on open ground");
        }
    }
    set_obstacles(default_obstacles());

    const Map crossroads = load_map("crossroads");
    require(crossroads.blocks.size() == 5 && near(crossroads.blocks[0].left, 360), "crossroads is the original layout");
    require(near(crossroads.starts[3].first, 650) && near(crossroads.starts[3].second, 650), "with the corner starts");
    require(load_map("open").blocks.empty(), "a map may have no blocks");
    require(load_map("pillars").blocks.size() == 16, "a map can build its blocks in a loop");

    // A map is Scheme: it can compute, and it can give its own starts.
    const Map made = load_map(scratch_map("tanks-selftest-map",
        "; TEST / two blocks from a loop\n"
        "(let loop ((x 300)) (if (< x 500) (begin (block x 390 (+ x 50) 410) (loop (+ x 100)))))\n"
        "(start 100 400) (start 700 400)\n"));
    require(made.blocks.size() == 2 && near(made.blocks[1].left, 400) && near(made.blocks[1].right, 450), "computed blocks");
    require(near(made.starts[0].first, 100) && near(made.starts[1].first, 700), "the starts it gives");
    require(near(made.starts[2].first, 150) && near(made.starts[2].second, 650), "the rest keep their corners");
    require(made.summary == "TEST / two blocks from a loop", "the first comment line is the summary");

    // Mistakes are reported, naming the map and the problem.
    require(map_error("(block 10 10 5 20)").find("left < right") != std::string::npos, "an inside-out block");
    require(map_error("(block 700 700 900 720)").find("inside the arena") != std::string::npos, "a block off the edge");
    require(map_error("(block 100 100 200 200)").find("start 1 (150, 150) is inside or touching a block")
                != std::string::npos, "a block on a default start");
    require(map_error("(start 400 400) (block 380 380 420 420)").find("inside or touching a block") != std::string::npos,
            "a start inside a block");
    require(map_error("(start 5 5)").find("outside the arena") != std::string::npos, "a start off the edge");
    require(map_error("(start 300 300) (start 310 300)").find("on top of start 1") != std::string::npos, "two starts together");
    require(map_error("(block 1 2 3)").find("block: expected 4 arguments, got 3") != std::string::npos, "a wrong argument count");
    require(map_error("(block 1 2 3").find("map tanks-selftest-bad-map") != std::string::npos, "a syntax error names the map");
    try {
        (void)load_map("no-such-map");
        throw std::logic_error("loaded a missing map");
    } catch (const std::runtime_error&) {}
    pass("maps: shipped maps load; computed maps; mistakes are reported");
}

void test_playing_on_a_map(Arena& arena) {
    // One wall down the middle: the first tank alone on the west side, the rest east of it.
    arena.set_map(load_map(scratch_map("tanks-selftest-wall",
        "(block 395 0 405 800)\n(start 100 400) (start 700 400) (start 700 100) (start 700 700)\n")));
    load(arena,
         "(define (tick)"
         "  (throttle! (if (= (length (obstacles)) 1) 1 -1))"                       // the brain knows the map
         "  (turn! (if (< (abs (- (scan 0) 295)) 0.001) 6 -6))"                     // 395 - 100
         "  (aim! (if (enemy-visible?) 12 -12))"                                    // the wall hides everyone
         "  (fire!))",
         kIdle);
    require(arena.reset(), "programs load on a custom map");
    require(arena.map().name == "tanks-selftest-wall" && obstacles().size() == 1, "reset() puts the map in play");
    require(near(arena.tanks[0].x, 100) && near(arena.tanks[0].y, 400) && near(arena.tanks[1].x, 700),
            "tanks start where the map says");
    arena.step();
    const Tank& tank = arena.tanks[0];
    require(tank.alive(), "the program ran: " + tank.status);
    require(tank.command.drive == 1, "(obstacles) is this map's blocks");
    require(tank.command.turn == 6, "(scan) measures to this map's wall");
    require(tank.command.aim == -12, "(enemy-visible?) is blocked by this map's wall");

    // The arena's physics uses the same wall: shells stop at it, tanks cannot cross it.
    arena.tanks[0].turret = 0;
    for (int tick = 0; tick < 90; ++tick) arena.step();
    require(arena.tanks[0].shots >= 3 && arena.tanks[0].hits == 0 && arena.tanks[1].health == kStartHealth,
            "shells stop at the map's wall");
    require(arena.tanks[0].x < 395 - kTankRadius + 0.001, "and so does the tank");

    // Scattered starts avoid this map's blocks; changing back restores the default.
    arena.set_map(load_map("pillars"));
    require(arena.reset({.random_start = true, .seed = 11}), "scattered start on pillars");
    for (const Tank& placed : arena.tanks)
        require(is_open_ground(placed.x, placed.y, kTankRadius), "a scattered tank avoids the pillars");
    arena.set_map(Map{});
    require(arena.reset() && obstacles().size() == 5 && near(arena.tanks[0].x, 150), "the default map is back");
    pass("a match is played on the chosen map, by arena and brains alike");
}

// A tank a person drives: the shipped player program turns held keys into commands.
void test_player_tank(Arena& arena) {
    std::string player;
    for (const BotFile& bot : Arena::library()) {
        if (bot.name != "player") continue;
        std::ifstream in(bot.path);
        std::ostringstream text;
        text << in.rdbuf();
        player = text.str();
        require(bot.summary.rfind("PLAYER", 0) == 0, "a library entry carries its first line as a summary");
    }
    require(!player.empty(), "the player program ships in the bots directory");
    load(arena, player);
    require(arena.reset(), "the player program loads");
    Tank& tank = arena.tanks[0];

    const double start_x = tank.x, start_y = tank.y, start_heading = tank.heading;
    for (int tick = 0; tick < 5; ++tick) arena.step();
    require(near(tank.x, start_x) && near(tank.y, start_y) && tank.shots == 0, "with no keys held it stays put");

    arena.keys = kKeyUp;
    for (int tick = 0; tick < 5; ++tick) arena.step();
    require(std::hypot(tank.x - start_x, tank.y - start_y) > 10, "up drives forward");
    require(near(tank.heading, start_heading), "and does not turn");

    arena.keys = kKeyRight | kKeySpace;
    for (int tick = 0; tick < 5; ++tick) arena.step();
    require(tank.heading > start_heading + 20, "right turns clockwise");
    require(tank.shots == 1, "space fires (once per reload)");

    arena.keys = kKeyDown | kKeyLeft;
    const double before_x = tank.x, before_y = tank.y, before_heading = tank.heading;
    for (int tick = 0; tick < 3; ++tick) arena.step();
    require(tank.command.drive == -1 && tank.heading < before_heading, "down reverses, left turns back");
    require(!near(tank.x, before_x) || !near(tank.y, before_y), "it moves in reverse");
    arena.keys = 0;

    // Any program may read the keys; an unknown key name is an error with a helpful message.
    load(arena, "(define (tick) (if (key-down? 'enter) (fire!)))");
    require(arena.reset(), "a program naming an unknown key loads");
    arena.step();
    require(!arena.tanks[0].alive() && arena.tanks[0].status.find("up, down, left, right and space") != std::string::npos,
            "an unknown key is reported: " + arena.tanks[0].status);
    pass("a player tank is driven by held keys");
}

// Zombie has five evaluators. The same programs must play the same match on each of them:
// if two disagree, one of them computed something wrong.
void test_every_evaluator_plays_the_same_match(const std::string& executable) {
    std::string reference;
    for (const char* backend : {"bytecode", "interpreter", "toyvm", "coreir", "native"}) {
        setenv("TANKS_BACKEND", backend, 1);        // inherited by the brain processes
        Arena arena(executable);
        require(arena.reset(), std::string("the shipped bots load on ") + backend);
        for (int tick = 0; tick < 240 && !arena.ended; ++tick) arena.step();

        std::string state;
        for (const Tank& tank : arena.tanks) {
            require(tank.alive() || tank.status.rfind("Destroyed", 0) == 0,
                    std::string(backend) + ": " + tank.name + " failed: " + tank.status);
            state += tank.name + " " + std::to_string(tank.x) + " " + std::to_string(tank.y) + " "
                     + std::to_string(tank.health) + " " + std::to_string(tank.shots) + "; ";
        }
        if (reference.empty()) reference = state;
        require(state == reference, std::string(backend) + " played a different match:\n  " + state
                                        + "\n  bytecode: " + reference);
    }
    unsetenv("TANKS_BACKEND");
    pass("all five evaluators play the same match");
}

void test_random_starts(Arena& arena) {
    load(arena, kIdle);
    require(arena.reset({.random_start = true, .seed = 7}), "random start loads");
    std::array<std::pair<double, double>, kTankCount> first;
    for (int slot = 0; slot < kTankCount; ++slot) {
        const Tank& tank = arena.tanks[slot];
        first[slot] = {tank.x, tank.y};
        require(is_open_ground(tank.x, tank.y, kTankRadius), "a scattered tank starts on open ground");
        for (int other = 0; other < slot; ++other)
            require(std::hypot(tank.x - arena.tanks[other].x, tank.y - arena.tanks[other].y) > 100,
                    "scattered tanks do not start on top of each other");
    }
    require(arena.reset({.random_start = true, .seed = 7}), "random start reloads");
    for (int slot = 0; slot < kTankCount; ++slot)
        require(first[slot] == std::pair{arena.tanks[slot].x, arena.tanks[slot].y}, "the same seed gives the same start");
    pass("scattered starts are valid and repeatable");
}

}  // namespace

int run_self_test(const std::string& executable) {
    try {
        test_geometry();
        test_protocol();
        test_editor();
        test_maps_load();

        Arena arena(executable);
        test_sample_battle(arena);
        test_private_persistent_state(arena);
        test_program_style(arena);
        test_sensors_and_output(arena);
        test_obstacles_stop_shells(arena);
        test_slow_and_stuck_brains(arena);
        test_errors_are_contained(arena);
        test_random_starts(arena);
        test_player_tank(arena);
        test_playing_on_a_map(arena);
        test_every_evaluator_plays_the_same_match(executable);
        std::cout << "All self-tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}

}  // namespace tanks
