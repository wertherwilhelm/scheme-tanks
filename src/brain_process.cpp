#include "brain_process.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

namespace tanks {

namespace {
constexpr int kStartupTimeoutMs = 3000;        // engine start + prelude + program load
constexpr std::size_t kMaxUnreadBytes = 8192;  // a brain that floods the pipe is cut off
}  // namespace

bool BrainProcess::start(const std::string& executable, const std::string& program_path,
                         const std::string& blocks_path) {
    stop();
    m_error.clear();
    m_style.clear();

    int to_brain[2], from_brain[2];
    if (pipe(to_brain) != 0) {
        m_error = "pipe failed";
        return false;
    }
    if (pipe(from_brain) != 0) {
        close(to_brain[0]);
        close(to_brain[1]);
        m_error = "pipe failed";
        return false;
    }

    m_pid = fork();
    if (m_pid == 0) {
        // Child: stdin/stdout become the pipes; everything else inherited (the other
        // brains' pipes, the X11 connection) is closed before exec.
        dup2(to_brain[0], STDIN_FILENO);
        dup2(from_brain[1], STDOUT_FILENO);
        for (int fd = 3; fd < 1024; ++fd) close(fd);
        execl(executable.c_str(), executable.c_str(), "--brain", program_path.c_str(),
              blocks_path.c_str(), nullptr);
        _exit(127);
    }

    close(to_brain[0]);
    close(from_brain[1]);
    m_to_brain = to_brain[1];
    m_from_brain = from_brain[0];
    if (m_pid < 0) {
        m_error = "fork failed";
        stop();
        return false;
    }

    std::string line;
    const Reply reply = receive(line, kStartupTimeoutMs);
    if (reply == Reply::Line && line.rfind("READY", 0) == 0) {
        m_style = line.size() > 6 ? line.substr(6) : "tick";
        return true;
    }
    // "ERR <message>" from the brain is the Scheme load error; otherwise receive() set it.
    if (reply == Reply::Line) m_error = line.rfind("ERR ", 0) == 0 ? line.substr(4) : line;
    const std::string error = m_error;
    stop();
    m_error = error;
    return false;
}

void BrainProcess::stop() {
    if (m_pid > 0) {
        kill(m_pid, SIGKILL);
        while (waitpid(m_pid, nullptr, 0) < 0 && errno == EINTR) {}
        m_pid = -1;
    }
    if (m_to_brain >= 0) close(m_to_brain);
    if (m_from_brain >= 0) close(m_from_brain);
    m_to_brain = m_from_brain = -1;
    m_unread.clear();
}

bool BrainProcess::send(const std::string& line) {
    const char* data = line.data();
    std::size_t remaining = line.size();
    while (remaining > 0) {
        const ssize_t written = write(m_to_brain, data, remaining);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) {
            m_error = "Brain process disconnected";
            return false;
        }
        data += written;
        remaining -= static_cast<std::size_t>(written);
    }
    return true;
}

BrainProcess::Reply BrainProcess::receive(std::string& line, int timeout_milliseconds) {
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_milliseconds);

    while (true) {
        const std::size_t newline = m_unread.find('\n');
        if (newline != std::string::npos) {
            line = m_unread.substr(0, newline);
            m_unread.erase(0, newline + 1);
            return Reply::Line;
        }

        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
        pollfd waiting{m_from_brain, POLLIN, 0};
        // A timeout of zero still collects whatever has already arrived.
        const int ready = poll(&waiting, 1, static_cast<int>(std::max<long long>(0, left.count())));
        if (ready < 0 && errno == EINTR) continue;
        if (ready <= 0) {
            m_error = "Time budget exceeded (" + std::to_string(timeout_milliseconds) + " ms)";
            return Reply::Timeout;
        }

        char bytes[1024];
        const ssize_t count = read(m_from_brain, bytes, sizeof bytes);
        if (count <= 0) {
            m_error = "Brain process exited or crashed";
            return Reply::Closed;
        }
        m_unread.append(bytes, static_cast<std::size_t>(count));
        if (m_unread.size() > kMaxUnreadBytes) {
            m_error = "Brain produced too much output";
            return Reply::Closed;
        }
    }
}

}  // namespace tanks
