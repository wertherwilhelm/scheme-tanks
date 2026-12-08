// selftest.h — built-in tests: geometry, protocol, editor, and whole matches with real
// brain processes (isolation, timeouts, both program styles).
#pragma once

#include <string>

namespace tanks {

/// Run every test, printing one PASS line each. Returns 0, or 1 at the first failure.
int run_self_test(const std::string& executable);

}  // namespace tanks
