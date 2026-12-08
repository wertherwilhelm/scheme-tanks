cmake_minimum_required(VERSION 3.24)
project(SchemeTanks LANGUAGES CXX C)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Zombie Scheme is an external dependency; this project never modifies it.
#   ZOMBIE_SOURCE_DIR    its checkout (headers always come from here)
#   ZOMBIE_PREBUILT_DIR  a build directory holding its static libraries; set it to an
#                        empty string to build Zombie from source inside this build tree.
set(ZOMBIE_SOURCE_DIR "/mnt/c/work/linux-zombie" CACHE PATH "Zombie Scheme checkout")
set(ZOMBIE_PREBUILT_DIR "${ZOMBIE_SOURCE_DIR}/build-release" CACHE PATH
    "Existing Zombie libraries; empty builds them locally")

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

if(ZOMBIE_PREBUILT_DIR)
  # zombie.h is the whole embedding API and includes nothing else of Zombie's, so one
  # include directory is enough. The libraries must have been built from the same checkout:
  # rebuild ZOMBIE_PREBUILT_DIR after updating Zombie.
  target_include_directories(scheme-tanks SYSTEM PRIVATE "${ZOMBIE_SOURCE_DIR}/ZombieLib")
  foreach(component ZombieLib ZombieNative ZombieCompilerIR ZombieBytecode
                    ZombieEvaluators ZombieRuntime ZombieSexp GarbageCollector)
    target_link_libraries(scheme-tanks PRIVATE "${ZOMBIE_PREBUILT_DIR}/lib${component}.a")
  endforeach()
  target_link_libraries(scheme-tanks PRIVATE
    "${ZOMBIE_PREBUILT_DIR}/third_party/asmjit/libasmjit.a"
    "${ZOMBIE_PREBUILT_DIR}/libtommath.a")
else()
  set(ZOMBIE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  add_subdirectory("${ZOMBIE_SOURCE_DIR}" zombie EXCLUDE_FROM_ALL)
  target_link_libraries(scheme-tanks PRIVATE ZombieLib)
endif()
target_link_libraries(scheme-tanks PRIVATE X11::X11 Threads::Threads ${CMAKE_DL_LIBS})

enable_testing()
add_test(NAME self-test COMMAND scheme-tanks --self-test)
set_tests_properties(self-test PROPERTIES TIMEOUT 90)
add_test(NAME tournament-smoke COMMAND scheme-tanks --tournament 2 --seed 3)
set_tests_properties(tournament-smoke PROPERTIES TIMEOUT 120)
