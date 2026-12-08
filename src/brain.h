// brain.h — the child process that runs ONE tank's Scheme program.
//
// A brain owns a private Zombie Scheme engine (its own heap and globals). It reads a
// Snapshot per tick on stdin and answers with a Command on stdout (see protocol.h).
#pragma once

#include <string>

namespace tanks {

/// Entry point of `scheme-tanks --brain <program.scm> [blocks-file]`. Never returns normally to main():
/// the process exits with 0 when the arena closes the pipe, non-zero on failure.
/// `blocks_path` names a file listing the map's blocks (empty: the default layout).
int run_brain(const std::string& program_path, const std::string& prelude_path,
              const std::string& blocks_path);

}  // namespace tanks
