// main.cpp — command line. The same executable is the arena (GUI or headless) and, when
// started with --brain, one tank's Scheme process.
#include "arena.h"
#include "brain.h"
#include "map.h"
#include "selftest.h"
#include "tournament.h"
#include "ui.h"

#include <csignal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

const char* kUsage =
    "scheme-tanks [options]\n"
    "  (no mode option)        open the arena window\n"
    "  --headless [TICKS]      play one match without a window (default 3600 ticks = 120 s)\n"
    "  --tournament MATCHES    play MATCHES headless matches from scattered starts; print a table\n"
    "  --self-test             run the built-in tests\n"
    "  --ui-test FILE.ppm      exercise the window and save a screenshot (needs a display)\n"
    "\n"
    "  --bot SLOT FILE.scm     run FILE.scm in slot 1..4 (repeatable)\n"
    "  --map NAME|FILE.scm     play on a map from maps/ (crossroads, open, pillars, ...) or a file\n"
    "  --maps                  list the maps\n"
    "  --random                scatter the starting positions instead of using the corners\n"
    "  --seed N                seed for --random and --tournament (default 1)\n"
    "  --help\n";

struct Options {
    enum class Mode { Window, Headless, Tournament, SelfTest, UiTest } mode = Mode::Window;
    int ticks = 3600;
    int matches = 10;
    unsigned seed = 1;
    bool random_start = false;
    std::string screenshot_path;
    std::vector<std::pair<int, std::string>> bots;      // (slot index, file)
    std::string map;                                    // library name or file; empty = default
};

int to_int(const std::string& text, const std::string& what) {
    try {
        std::size_t used = 0;
        const int value = std::stoi(text, &used);
        if (used == text.size()) return value;
    } catch (const std::exception&) {}
    throw std::runtime_error(what + " must be a number, not '" + text + "'");
}

Options parse(const std::vector<std::string>& args) {
    Options options;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        const auto value = [&](const std::string& what) -> const std::string& {
            if (i + 1 >= args.size()) throw std::runtime_error(arg + " needs " + what);
            return args[++i];
        };
        const auto has_number = [&] { return i + 1 < args.size() && !args[i + 1].empty() && args[i + 1][0] != '-'; };

        if (arg == "--headless") {
            options.mode = Options::Mode::Headless;
            if (has_number()) options.ticks = to_int(value("a tick count"), "--headless");
        } else if (arg == "--tournament") {
            options.mode = Options::Mode::Tournament;
            if (has_number()) options.matches = to_int(value("a match count"), "--tournament");
        } else if (arg == "--self-test") {
            options.mode = Options::Mode::SelfTest;
        } else if (arg == "--ui-test") {
            options.mode = Options::Mode::UiTest;
            options.screenshot_path = value("a .ppm file name");
        } else if (arg == "--bot") {
            const int slot = to_int(value("a slot"), "--bot slot");
            if (slot < 1 || slot > tanks::kTankCount) throw std::runtime_error("Bot slot must be 1..4");
            options.bots.push_back({slot - 1, value("a .scm file")});
        } else if (arg == "--map") {
            options.map = value("a map name or file");
        } else if (arg == "--random") {
            options.random_start = true;
        } else if (arg == "--seed") {
            options.seed = static_cast<unsigned>(to_int(value("a number"), "--seed"));
        } else {
            throw std::runtime_error("Unknown option: " + arg + "\n\n" + kUsage);
        }
    }
    if (options.ticks < 1 || options.matches < 1) throw std::runtime_error("Counts must be positive");
    return options;
}

std::string read_file(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("Cannot read " + path);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

}  // namespace

int main(int argc, char** argv) {
    // A brain that dies mid-write must not take the arena down with SIGPIPE.
    std::signal(SIGPIPE, SIG_IGN);
    try {
        const std::vector<std::string> args(argv + 1, argv + argc);
        if (args.size() >= 2 && args[0] == "--brain")
            return tanks::run_brain(args[1], TANK_PRELUDE, args.size() > 2 ? args[2] : "");
        if (!args.empty() && args[0] == "--help") {
            std::cout << kUsage;
            return 0;
        }

        if (!args.empty() && args[0] == "--maps") {
            for (const tanks::MapFile& map : tanks::map_library()) {
                const tanks::Map loaded = tanks::load_map(map.path.string());
                std::cout << map.name << std::string(map.name.size() < 12 ? 12 - map.name.size() : 1, ' ')
                          << loaded.blocks.size() << " blocks   " << map.summary << "\n";
            }
            return 0;
        }
        const Options options = parse(args);
        const std::string executable = std::filesystem::canonical("/proc/self/exe").string();
        if (options.mode == Options::Mode::SelfTest) return tanks::run_self_test(executable);

        tanks::Arena arena(executable);
        if (!options.map.empty()) arena.set_map(tanks::load_map(options.map));
        for (const auto& [slot, file] : options.bots)
            arena.set_program(slot, std::filesystem::path(file).stem().string(), read_file(file));
        const tanks::MatchOptions match{.random_start = options.random_start, .seed = options.seed};

        switch (options.mode) {
            case Options::Mode::Headless:   return tanks::run_headless(arena, options.ticks, match);
            case Options::Mode::Tournament: return tanks::run_tournament(arena, options.matches, options.seed);
            case Options::Mode::UiTest:     return tanks::run_ui_test(arena, options.screenshot_path);
            default:                        return tanks::run_window(arena, match);
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
