#include "protocol.h"

#include <sstream>

namespace tanks {

namespace {
// Fields that can contain spaces (say, log) are separated by tabs.
constexpr char kFieldSeparator = '\t';
}  // namespace

std::string single_line(std::string text, std::size_t max_length) {
    for (char& c : text)
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    if (text.size() > max_length) text.resize(max_length);
    return text;
}

std::string encode(const Snapshot& snapshot) {
    std::ostringstream out;
    out.precision(12);
    out << snapshot.self << ' ' << snapshot.cooldown << ' ' << snapshot.time << ' ' << snapshot.keys;
    for (const TankState& tank : snapshot.tanks) {
        out << ' ' << tank.alive << ' ' << tank.x << ' ' << tank.y << ' ' << tank.heading << ' '
            << tank.turret << ' ' << tank.health << ' ' << tank.vx << ' ' << tank.vy;
    }
    out << ' ' << snapshot.shells.size();
    for (const ShellState& shell : snapshot.shells) {
        out << ' ' << shell.owner << ' ' << shell.x << ' ' << shell.y << ' ' << shell.vx << ' '
            << shell.vy;
    }
    out << '\n';
    return out.str();
}

bool decode(const std::string& line, Snapshot& snapshot) {
    std::istringstream in(line);
    if (!(in >> snapshot.self >> snapshot.cooldown >> snapshot.time >> snapshot.keys)) return false;
    if (snapshot.self < 0 || snapshot.self >= kTankCount) return false;
    for (TankState& tank : snapshot.tanks) {
        if (!(in >> tank.alive >> tank.x >> tank.y >> tank.heading >> tank.turret >> tank.health
                 >> tank.vx >> tank.vy))
            return false;
    }
    std::size_t shell_count = 0;
    if (!(in >> shell_count) || shell_count > 4096) return false;
    snapshot.shells.resize(shell_count);
    for (ShellState& shell : snapshot.shells) {
        if (!(in >> shell.owner >> shell.x >> shell.y >> shell.vx >> shell.vy)) return false;
    }
    return true;
}

std::string encode(const Command& command) {
    std::ostringstream out;
    out << "OK " << command.drive << ' ' << command.turn << ' ' << command.aim << ' '
        << command.fire << kFieldSeparator << single_line(command.say, 48) << kFieldSeparator
        << single_line(command.log) << '\n';
    return out.str();
}

bool decode(const std::string& line, Command& command) {
    const std::size_t numbers_end = line.find(kFieldSeparator);
    std::istringstream numbers(line.substr(0, numbers_end));
    std::string tag;
    if (!(numbers >> tag >> command.drive >> command.turn >> command.aim >> command.fire)
        || tag != "OK")
        return false;
    command.say.clear();
    command.log.clear();
    if (numbers_end == std::string::npos) return true;
    const std::size_t say_end = line.find(kFieldSeparator, numbers_end + 1);
    command.say = line.substr(numbers_end + 1, say_end == std::string::npos
                                                   ? std::string::npos
                                                   : say_end - numbers_end - 1);
    if (say_end != std::string::npos) command.log = line.substr(say_end + 1);
    return true;
}

}  // namespace tanks
