# Scheme Tanks

A C++ / X11 tank arena where each of four tanks is driven by its own Scheme program,
embedding Zombie Scheme through its `<zombie/embedding.h>` API. Every tank's program runs in a
separate process with a private engine, so a crash, error or infinite loop in one brain
cannot affect the arena or the other tanks.

![The arena window](preview.png)

`/mnt/c/work/linux-zombie` is an external dependency; nothing here modifies it.

## Run

```bash
./build/scheme-tanks                          # the window (needs DISPLAY: WSLg or a Linux desktop)
./build/scheme-tanks --headless               # one match, no window, as fast as it will go
./build/scheme-tanks --tournament 20          # 20 matches from scattered starts, results table
./build/scheme-tanks --bot 1 my.scm --bot 3 bots/rover.scm   # choose programs for slots 1..4
./build/scheme-tanks --map pillars            # play on another map (also with --headless, --tournament)
./build/scheme-tanks --maps                   # list the maps
./build/scheme-tanks --random --seed 5        # scatter the starting positions
./build/scheme-tanks --self-test
./build/scheme-tanks --help
```

In the window: click a roster card to select a tank and edit its program. **Restart**
(Ctrl+Enter) reloads all four programs and starts a new match. **Run/Pause**, **Step** and
**1x/2x/4x** control the simulation. **Save brain** (Ctrl+S) writes the selected program to
`./saved-bots/<name>.scm`.

**Map** moves to the next map and starts a new match on it.

### New tank

**New tank** replaces the selected slot's tank. Type a name, choose what to start from,
and press Enter; the program appears in the editor for you to change, and joins the match
at the next Restart. The starting points are the `.scm` files in [bots/](bots/) — the
shipped tanks, two blank skeletons (`blank` for a `(tick)` program, `blank-program` for a
`(run)` program), and `player`. Each is listed with its first comment line, so a file you
add to that directory becomes a starting point too.

### Driving a tank yourself

Create a tank from `player`, Restart, and drive: **arrow keys** move and turn, **space**
fires. Click the battlefield to send the keyboard to the tanks (its border lights up);
click the editor, or press Esc, to type again.

The player tank is an ordinary Scheme program that reads the keyboard with
`(key-down? 'up)`, so you can change how it drives. One line makes its turret aim for you
while you steer. Any program can read the keys, so a tank can be as automatic as you like.

## Maps

A map says where the blocks are and, optionally, where the tanks start. The shipped ones
are in [maps/](maps/):

| Map | |
| --- | --- |
| `crossroads` | A centre block and four bars. The default. |
| `open` | No cover at all. |
| `pillars` | A grid of sixteen small pillars. |
| `corridors` | Long walls with gaps; three lanes. |
| `fortress` | A walled keep in the middle with four gates. |

A map is a small Scheme program, so a layout can be written out block by block or
generated with a loop. It has two procedures and one constant:

```scheme
; PILLARS / a grid of small pillars: short sight lines everywhere.
(define (row y)
  (let loop ((x 220))
    (if (<= x 580)
        (begin
          (block (- x 18) (- y 18) (+ x 18) (+ y 18))    ; (block left top right bottom)
          (loop (+ x 120))))))

(row 220) (row 340) (row 460) (row 580)

(start 100 100)                                          ; optional: (start x y), up to four
```

- `(block left top right bottom)` adds a solid block, in arena units (0 to 800).
- `(start x y)` sets the next slot's starting position. Slots without one keep their
  corner: (150,150), (650,150), (150,650), (650,650).
- `arena-size` is 800.

The first comment line is the description shown by `--maps` and in the window. To add a
map, put a `.scm` file in `maps/`; or play any file with `--map path/to/file.scm`. A map
that cannot be played is refused with a message saying why (a block outside the arena, a
start inside a block, a Scheme error).

Programs see the map through their sensors: `(obstacles)`, `(scan bearing)`,
`(enemy-visible?)` and `(clear-shot? x y)` all answer for the map being played, so a tank
written against those works on every map.

Map files run inside the arena itself, not in a separate process as tank programs do:
load maps you trust. A map with an endless loop will hang the game.

## Build

Needs a C++20 compiler, CMake 3.24+, X11 development files, and a Zombie Scheme checkout.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

By default this uses the Zombie package installed at
`/mnt/c/work/linux-zombie/build-release/install` (`find_package(Zombie)`, then the one
target `zombie::embedding`). The header and the libraries come from that same prefix, so
they cannot disagree. To refresh it after updating Zombie:

```bash
cd /mnt/c/work/linux-zombie
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DZOMBIE_BUILD_TESTS=OFF
cmake --build build-release -j4
cmake --install build-release --prefix build-release/install
```

Use another installation with `-DZOMBIE_PREFIX=/some/prefix`. With no installed package
(`-DZOMBIE_PREFIX=`), Zombie is built from its checkout inside this project's build tree:

```bash
cmake -S . -B build-source -DCMAKE_BUILD_TYPE=Release -DZOMBIE_PREFIX=
cmake --build build-source -j4
```

## The rules

- The arena is 800 × 800 units; `(0, 0)` is the top-left corner. Angles are degrees, 0
  points right, and positive is clockwise.
- The simulation runs at 30 ticks per second. A match lasts until one tank is left, or
  120 seconds, when the healthiest tank wins (equal health is a draw).
- Per tick a tank can drive at up to 105 units/s, turn its hull up to 6° and its turret up
  to 12°. Requests beyond those limits are clamped.
- Shells travel at 390 units/s and do 20 damage; a tank has 100 health and reloads in
  0.65 s.
- The map's blocks stop tanks and shells and block line of sight.
- Every tank sees the same snapshot of the world, taken before anyone moves that tick.
- A brain has 80 ms to answer a tick. If it is late its tank coasts until the answer
  arrives; a brain that has not answered for 500 ms is disqualified. A Scheme error
  disqualifies that tank immediately, and its roster card shows the message.

## Programming a tank

A program is one Scheme file in one of two styles. Its globals are private to its tank
and last until the next Restart. The programs in [bots/](bots/) are worked examples.

**Callback style** — define `(tick)`. It is called once per tick; set this tick's commands
and return.

```scheme
(define (tick)
  (steer-toward! (enemy-bearing))
  (throttle! 0.7)
  (aim-toward! (enemy-bearing))
  (if (enemy-visible?) (fire!)))
```

**Program style** — define `(run)`. It is called once and lasts the whole match; call
`(next-tick!)` each time you have set the commands for this tick. Behaviour that unfolds
over time becomes ordinary loops instead of a state machine in globals. See
[bots/ambusher.scm](bots/ambusher.scm).

```scheme
(define (drive-for ticks)             ; commands last one tick, so repeat them
  (if (> ticks 0)
      (begin (throttle! 1) (next-tick!) (drive-for (- ticks 1)))))

(define (turn-for ticks)
  (if (> ticks 0)
      (begin (turn! 6) (next-tick!) (turn-for (- ticks 1)))))

(define (run)
  (let loop ()
    (drive-for 30)                     ; forward for a second
    (turn-for 15)                      ; then turn 90 degrees
    (loop)))
```

If `(run)` returns, the tank sits idle for the rest of the match. A `(run)` program is a
Scheme thread, so it may start more with `make-thread` (SRFI-18) if it wants to.

### Commands

Each lasts one tick; anything you do not set is zero / hold fire.

| Procedure | Effect |
| --- | --- |
| `(throttle! x)` | Drive: -1 (full reverse) to 1 (full ahead) |
| `(turn! degrees)` | Turn the hull, at most ±6 per tick |
| `(aim! degrees)` | Turn the turret, at most ±12 per tick |
| `(fire!)` | Fire if reloaded |
| `(say! "text")` | Show a speech bubble above the tank |
| `(next-tick!)` | Program style only: end this tick and wait for the next |

Anything printed with `display` appears in the status bar when the tank is selected.

A mistake in calling any of these is reported on the tank's roster card, naming the
procedure and the value: `throttle!: argument 1: expected a real number, got "fast"`.

### Sensors

| Procedure | Value |
| --- | --- |
| `(self-x)` `(self-y)` `(heading)` `(turret-heading)` `(health)` | This tank |
| `(cooldown)` | Seconds until the gun is reloaded |
| `(tank-id)` `(time)` `(enemies-left)` | Slot 0–3, match seconds, living opponents |
| `(wall-distance)` | Distance to the nearest arena wall |
| `(enemy-x)` `(enemy-y)` `(enemy-vx)` `(enemy-vy)` `(enemy-heading)` `(enemy-health)` `(enemy-distance)` `(enemy-bearing)` | The nearest living opponent (0 when none are left) |
| `(enemy-visible?)` | Is there a clear line to that opponent? |
| `(scan bearing)` | Distance to the first block or wall along an absolute bearing |
| `(clear-shot? x y)` | Is the line from this tank to a point free of blocks? |
| `(bearing-to x y)` `(distance-to x y)` | From this tank to a point |
| `(angle-delta target current)` | Signed shortest turn from `current` to `target` |
| `(enemies)` | Every living opponent, as `(id x y health distance bearing)` |
| `(shells)` | Every enemy shell in flight, as `(x y vx vy)` |
| `(obstacles)` | The blocks, as `(left top right bottom)` |
| `(key-down? 'up)` | Is that key held? The keys are `up`, `down`, `left`, `right`, `space`. Always `#f` unless the window's battlefield has the keyboard |

### Helpers

Defined in Scheme in [scheme/prelude.scm](scheme/prelude.scm), which is loaded before
every program: `(turn-toward! bearing)`, `(aim-toward! bearing)`,
`(aimed-at? bearing tolerance)`, `(lead-bearing)` (where to aim so a shell meets a moving
enemy), `(steer-toward! bearing)` (turn toward a bearing but veer around blocks),
`(wait-ticks! n)` and `(clamp x lo hi)`.

## How the code is laid out

| File | What it holds |
| --- | --- |
| `src/main.cpp` | Command line; picks a mode |
| `src/geometry.h` | Game constants, angles, blocks, rays and collision |
| `src/arena.{h,cpp}` | The match: tanks, shells, and one tick of the rules |
| `src/protocol.{h,cpp}` | The two lines exchanged per tick between arena and brain |
| `src/map.{h,cpp}` | Battlefield layouts: loading and checking `maps/*.scm` |
| `src/brain_process.{h,cpp}` | The arena's handle on a brain: fork, pipes, deadlines |
| `src/brain.{h,cpp}` | The child process: one Scheme engine and the procedures it offers |
| `src/tournament.{h,cpp}` | Headless matches and the tournament table |
| `src/editor.h` | The text editor's logic (no X11) |
| `src/ui.{h,cpp}` | The X11 window |
| `src/selftest.{h,cpp}` | Tests for all of the above |
| `scheme/prelude.scm` | Scheme helpers shared by every brain |
| `bots/*.scm` | The shipped programs |
| `maps/*.scm` | The shipped maps |

The same executable is both the arena and, started with `--brain <file>`, one tank's
brain. Each tick the arena writes one line describing the world to every brain and reads
one line of commands back.

### How the brain uses Zombie

`src/brain.cpp` is the whole embedding, and it includes one Zombie header, `<zombie/embedding.h>`:

- **One engine per tank**: `zombie::engine`, with its own heap and globals.
- **Sensors and commands are C++ lambdas** given to `engine.bind`. Their parameter and
  return types say how values convert; Zombie checks the argument count and types on
  every call, which is where the error messages above come from.
- **Lists of rows are C++ structs.** `(enemies)` returns a `std::vector<EnemyView>`;
  `ZOMBIE_RECORD(EnemyView, id, x, y, health, distance, bearing)` makes each one a list.
- **The program's entry point is a C++ function**: `engine.find_function<void()>("tick")`.
- **Failure is an exception.** Loading a program or running a tick throws `zombie::error`
  carrying the Scheme message; the brain reports it to the arena and exits.
- **A `(run)` program is a Scheme thread.** The turn-taking between it and the host is
  written in Scheme, in `scheme/prelude.scm`, with a mutex and a condition variable; the
  host just calls `(%step!)` once per tick.

`TANKS_BACKEND=interpreter|toyvm|bytecode|coreir|native` runs the brains on another of
Zombie's evaluators. The self-test plays the same match on all five and requires
identical results.
