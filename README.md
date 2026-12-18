# MotionC

MotionC is a small domain-specific language (DSL) and compiler for 2D motion
graphics. You describe a canvas, shapes and their animations in a `.motion`
text file. MotionC compiles it through a real compiler pipeline (lexer →
parser → AST → semantic analysis with a symbol table → intermediate
representation), then plays it in a window or exports it as an MP4 or GIF.

```
canvas 800 600 { background: "#101820"; fps: 60; duration: 4s; }

rectangle box {
    position(100, 300);
    size(120, 80);
    fill("#FF5733");
    animate { x: 100 -> 700; rotate: 0 -> 360; duration: 3s; ease: easeInOut; }
}
```

This is a Compiler Design course project, written in **C11** and built with
**CMake**, using **SDL2** for the preview window and **FFmpeg** for video
encoding.

- Language reference and grammar: [docs/GRAMMAR.md](docs/GRAMMAR.md)
- Compiler architecture: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)

## Features

- Five shapes: rectangle, circle, ellipse, line, regular polygon.
- Fill, stroke, stroke width, rotation, scale, opacity, anti-aliased edges.
- Tweens (`x: 100 -> 700;`) and keyframes (`keyframe 2s { ... }`), four easing
  curves, looping, final-state hold.
- Clear error messages with line and column, for lexical, syntax and
  semantic errors, including "Did you mean ...?" hints.
- Real-time preview (pause, restart, loop) and MP4/GIF export that produce the
  same picture at the same time.

## Requirements

- GCC (MinGW-w64 on Windows, via MSYS2)
- CMake 3.16 or newer
- SDL2 2.0.12 or newer, development files
- FFmpeg with `libx264`, only needed when you run `motionc export` (MotionC
  runs the `ffmpeg` program; it does not link to FFmpeg)

## Windows setup (MSYS2 MinGW64)

1. Install MSYS2 from <https://www.msys2.org> (default folder `C:\msys64`).
2. Open **"MSYS2 MinGW x64"** from the Start menu (not "MSYS2 MSYS" or
   "UCRT64"). The prompt shows `MINGW64`.
3. Update the system (if it asks you to close the window, reopen it and run
   it again):

   ```bash
   pacman -Syu
   ```

4. Install the compiler, build tools, SDL2 and FFmpeg:

   ```bash
   pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake \
                      mingw-w64-x86_64-make mingw-w64-x86_64-SDL2 \
                      mingw-w64-x86_64-ffmpeg
   ```

5. Check the installation:

   ```bash
   gcc --version
   cmake --version
   sdl2-config --version                          # 2.0.12 or newer
   ffmpeg -hide_banner -encoders | grep libx264   # must print a libx264 line
   ```

6. Build and test (use your own path; `C:\Users\you\MotionC` is
   `/c/Users/you/MotionC`):

   ```bash
   cd /c/Users/you/MotionC
   cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_C_COMPILER=gcc
   cmake --build build
   ctest --test-dir build --output-on-failure
   ```

   If CMake cannot find SDL2, add `-DCMAKE_PREFIX_PATH=/mingw64` to the first
   command.

7. Run:

   ```bash
   ./build/motionc.exe compile examples/showcase.motion
   ./build/motionc.exe preview examples/showcase.motion
   ```

`motionc.exe` needs `SDL2.dll`. Inside the MinGW x64 shell it is found
automatically. To run it from PowerShell, cmd or by double-click, copy
`C:\msys64\mingw64\bin\SDL2.dll` next to `motionc.exe` or add
`C:\msys64\mingw64\bin` to your Windows PATH.

### FFmpeg on Windows, other ways

- **winget** (for exporting from PowerShell or cmd):
  `winget install -e --id Gyan.FFmpeg`, then open a new terminal and check
  `ffmpeg -version`.
- **No PATH change:** pass the program directly:
  `--ffmpeg "C:/msys64/mingw64/bin/ffmpeg.exe"`.

## Linux / WSL setup

```bash
sudo apt install build-essential cmake libsdl2-dev ffmpeg
cmake -S . -B build && cmake --build build && ctest --test-dir build --output-on-failure
```

## Usage

On Linux leave out `.exe`.

### Main commands

```bash
./build/motionc.exe compile example.motion                       # check: run all compiler stages
./build/motionc.exe preview example.motion                       # play in a window
./build/motionc.exe export example.motion --format mp4           # -> example.mp4 next to the source
./build/motionc.exe export example.motion --format gif           # -> example.gif next to the source
./build/motionc.exe export example.motion --format mp4 --output result.mp4
```

`compile` shows every stage:

```
Compiling examples/multi_motion.motion
  1. Source loaded       1800 bytes, 80 lines
  2. Lexical analysis    334 tokens
  3. Parsing             OK
  4. AST                 canvas + 5 shape(s), 5 animate block(s), 7 tween(s), 5 keyframe(s)
  5. Semantic analysis   no errors
  6. Symbol table        5 symbol(s): bar (rectangle), ball (circle), gem (polygon), ...
  7. IR generation       5 shape(s), 10 animation track(s)
Output: 800x600, 60 fps, 4s = 240 frames
Compilation succeeded.
```

**Preview controls:** Space = pause/resume, R = restart, Esc / Q / close
button = quit. Options: `--loop` (repeat forever),
`--save frame.bmp --time 1.5` (save one frame, no window).

**Export options:** `--format mp4|gif`, `--output <file>` (or `-o`; the
extension `.mp4`/`.gif` picks the format), `--ffmpeg <path>`,
`--no-progress`. Ctrl+C cancels and deletes the partial file.

### One compiler stage at a time

```bash
./build/motionc.exe tokens examples/basic_shapes.motion        # 2. lexer: token stream
./build/motionc.exe ast    examples/moving_rectangle.motion    # 3-4. parser: syntax tree
./build/motionc.exe check  examples/all_shapes.motion          # 5-6. semantic analysis + symbol table
./build/motionc.exe ir     examples/keyframe_animation.motion  # 7. intermediate representation
./build/motionc.exe eval   examples/moving_rectangle.motion 0 1.5 3   # 8. runtime: values at times
```

## Examples

| File | Shows |
|---|---|
| `examples/showcase.motion` | everything: all shapes, tweens, keyframes, every easing, loops (1280×720, 6 s) |
| `examples/bouncing_ball.motion` | looping keyframes with easing; good as a GIF |
| `examples/loading_spinner.motion` | several looping animations, staggered keyframes |
| `examples/multi_motion.motion` | five shapes moving at the same time |
| `examples/keyframe_easing.motion` | keyframes with easeIn / easeInOut, a looping block |
| `examples/keyframe_animation.motion` | basic keyframes |
| `examples/moving_rectangle.motion` | one tween (the smallest animation) |
| `examples/all_shapes.motion` | every shape and style property, no animation |
| `examples/basic_shapes.motion`, `static_scene.motion` | still pictures |
| `examples/errors/lexical_error.motion` | lexical errors (stage 2) |
| `examples/errors/syntax_error.motion` | a syntax error with a spelling hint (stage 3) |
| `examples/errors/semantic_errors.motion` | five semantic errors reported together (stage 5) |

### Demo script (about 3 minutes)

```bash
./build/motionc.exe tokens  examples/moving_rectangle.motion      # the lexer
./build/motionc.exe ast     examples/moving_rectangle.motion      # the AST
./build/motionc.exe compile examples/errors/syntax_error.motion   # a syntax error + hint
./build/motionc.exe compile examples/errors/semantic_errors.motion # all semantic errors at once
./build/motionc.exe compile examples/showcase.motion              # every stage succeeds
./build/motionc.exe ir      examples/moving_rectangle.motion      # the IR
./build/motionc.exe preview examples/showcase.motion              # Space, R, Esc
./build/motionc.exe export  examples/showcase.motion --format mp4 --output showcase.mp4
./build/motionc.exe export  examples/bouncing_ball.motion --format gif --output ball.gif
```

## Project layout

| Path | Purpose |
|---|---|
| `src/main.c` | Command-line entry point: one function per command |
| `src/common.c` | Source file loading |
| `src/compiler/` | `lexer.c`, `parser.c`, `ast.c`, `symbol_table.c`, `semantic.c`, `ir.c` |
| `src/runtime/` | `interpolation.c` (easing), `animation.c` (tracks), `scene.c` (all shapes at time t), `playback.c` (preview clock); no SDL |
| `src/renderer/` | `geometry.c`, `renderer.c` (software renderer, no SDL) and `preview.c` (SDL2 window) |
| `src/exporter/` | `exporter.c`: renders every frame and streams it to `ffmpeg` |
| `include/` | Public headers of every module |
| `examples/` | Example programs; `examples/errors/` holds broken ones |
| `tests/` | Unit tests, CMake test scripts, test data, golden outputs |
| `docs/` | `GRAMMAR.md` (language), `ARCHITECTURE.md` (compiler design) |

## Testing

```bash
ctest --test-dir build --output-on-failure
```

96 tests: unit tests for each module, golden-output tests for every stage,
invalid programs, real MP4/GIF exports checked with `ffprobe`, and a
preview-versus-export comparison. Tests that need FFmpeg are skipped (with a
note from CMake) if it is not installed.

Build options:

- `-DMOTIONC_WARNINGS_AS_ERRORS=ON`: treat compiler warnings as errors.
- `-DMOTIONC_SANITIZE=ON`: AddressSanitizer + UndefinedBehaviorSanitizer,
  which find memory leaks and invalid memory access (Linux/WSL; MinGW-w64
  does not include them). Use a separate build folder:

  ```bash
  cmake -S . -B build-asan -DMOTIONC_SANITIZE=ON && cmake --build build-asan
  ctest --test-dir build-asan --output-on-failure
  ```

- Valgrind (Linux/WSL): `valgrind --leak-check=full ./build/motionc compile examples/showcase.motion`

## Troubleshooting

| Problem | Fix |
|---|---|
| `gcc: command not found` | Use the **"MSYS2 MinGW x64"** shell. |
| CMake cannot find SDL2 | Add `-DCMAKE_PREFIX_PATH=/mingw64` when configuring. |
| `SDL2.dll was not found` | Run from the MinGW64 shell, or copy `SDL2.dll` next to `motionc.exe`. |
| `cannot run FFmpeg` | `pacman -S mingw-w64-x86_64-ffmpeg`, or pass `--ffmpeg <path>`. |
| `Unknown encoder 'libx264'` | Your FFmpeg build has no H.264; install the MSYS2 or gyan.dev build. |
| Build fails after moving the folder | `rm -rf build`, then configure again. |
| `Syntax Error` / `Semantic Error` | See the line and column in the message, and [docs/GRAMMAR.md](docs/GRAMMAR.md). |

## Status

All phases are complete:

| Phase | Result | Command |
|---|---|---|
| 1 Project setup | CMake, modules, tests | |
| 2 Lexer | handwritten scanner | `tokens` |
| 3 Parser and AST | recursive descent | `ast` |
| 4 Semantic analysis and symbol table | all errors reported | `check` |
| 5 Intermediate representation | tracks for tweens and keyframes | `ir` |
| 6 Static renderer | software rasterizer | `preview --save` |
| 7 Animation runtime | time-based evaluation | `eval` |
| 8 Keyframes and easing | per-segment easing, loops | |
| 9 Real-time preview | SDL2 window | `preview` |
| 10 Video and GIF export | FFmpeg as external encoder | `export` |
| Final integration | `compile`, error hints, docs, memory checks | `compile` |
