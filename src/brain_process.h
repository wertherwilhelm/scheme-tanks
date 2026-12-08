// brain_process.h — the arena's handle on one brain: a child process and two pipes.
//
// Running each Scheme program in its own process is what makes a misbehaving brain
// harmless: an infinite loop, a crash, or runaway allocation costs that tank the match and
// nothing else. The arena talks to it with deadlines and kills it when it must.
#pragma once

#include <string>
#include <sys/types.h>

namespace tanks {

class BrainProcess {
public:
    enum class Reply {
        Line,       // a complete line arrived
        Timeout,    // nothing (complete) arrived in time; the process may still answer later
        Closed,     // the process exited, crashed, or flooded the pipe
    };

    BrainProcess() = default;
    ~BrainProcess() { stop(); }
    BrainProcess(const BrainProcess&) = delete;
    BrainProcess& operator=(const BrainProcess&) = delete;

    /// Launch `executable --brain program_path` and wait for its READY line.
    /// On failure returns false and error() says why (including a Scheme load error).
    bool start(const std::string& executable, const std::string& program_path,
               const std::string& blocks_path);

    /// Kill and reap the process, if any. Safe to call repeatedly.
    void stop();

    bool running() const { return m_pid > 0; }

    /// "tick" or "run": which style of program the brain reported (see brain.cpp).
    const std::string& style() const { return m_style; }
    const std::string& error() const { return m_error; }

    bool send(const std::string& line);
    Reply receive(std::string& line, int timeout_milliseconds);

private:
    pid_t m_pid = -1;
    int m_to_brain = -1;
    int m_from_brain = -1;
    std::string m_unread;       // bytes received but not yet returned as a line
    std::string m_style;
    std::string m_error;
};

}  // namespace tanks
