cmake_minimum_required(VERSION 3.24)
project(SchemeTanks LANGUAGES CXX C)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Zombie Scheme is an external dependency; this project never modifies it.
#   ZOMBIE_PREFIX      where Zombie is installed (cmake --install <build> --prefix <here>).
#   ZOMBIE_SOURCE_DIR  its checkout; used only when no installed package is found, to
#                      build Zombie from source inside this build tree.
set(ZOMBIE_SOURCE_DIR "/mnt/c/work/linux-zombie" CACHE PATH "Zombie Scheme checkout")
set(ZOMBIE_PREFIX "${ZOMBIE_SOURCE_DIR}/build-release/install" CACHE PATH
    "Installed Zombie package; empty builds Zombie from ZOMBIE_SOURCE_DIR")

find_package(X11 REQUIRED)
find_package(Threads REQUIRED)

add_executable(scheme-tanks
  src/main.cpp          # command line
  src/arena.cpp         # the match: physics and rules
  src/brain.cpp         # child process hosting one tank's Scheme engine
  src/brain_process.cpp # the arena's handle on a brain: fork, pipes, deadlines
  src/protocol.cpp      # the lines exchanged between arena and brain
  src/map.cpp           # battlefield layouts (maps/*.scm)
  src/tournament.cpp    # headless single matches and tournaments
  src/ui.cpp            # the X11 window
  src/selftest.cpp      # built-in tests
)
target_compile_definitions(scheme-tanks PRIVATE
  TANK_BOTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/bots"
  TANK_MAPS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/maps"
  TANK_PRELUDE="${CMAKE_CURRENT_SOURCE_DIR}/scheme/prelude.scm")
target_compile_options(scheme-tanks PRIVATE -Wall -Wextra -Wpedantic)

# <zombie/embedding.h> is the whole embedding API, and zombie::embedding is the one target:
# it brings the header and every archive, from the same place, so they cannot disagree.
if(ZOMBIE_PREFIX)
  find_package(Zombie 0.1 QUIET PATHS "${ZOMBIE_PREFIX}" NO_DEFAULT_PATH)
endif()
if(Zombie_FOUND)
  message(STATUS "Zombie ${Zombie_VERSION} from ${Zombie_DIR}")
else()
  message(STATUS "No installed Zombie package; building ${ZOMBIE_SOURCE_DIR}")
  set(ZOMBIE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  add_subdirectory("${ZOMBIE_SOURCE_DIR}" zombie EXCLUDE_FROM_ALL)
endif()
target_link_libraries(scheme-tanks PRIVATE zombie::embedding)
target_link_libraries(scheme-tanks PRIVATE X11::X11 Threads::Threads ${CMAKE_DL_LIBS})

enable_testing()
add_test(NAME self-test COMMAND scheme-tanks --self-test)
set_tests_properties(self-test PROPERTIES TIMEOUT 90)
add_test(NAME tournament-smoke COMMAND scheme-tanks --tournament 2 --seed 3)
set_tests_properties(tournament-smoke PROPERTIES TIMEOUT 120)
