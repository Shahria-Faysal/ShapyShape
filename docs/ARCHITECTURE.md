# MotionC Compiler Architecture

MotionC turns a `.motion` text file into an animation that can be played in a
window or saved as an MP4/GIF video. It is built like a classic compiler: a
**front end** that understands the source and produces an **intermediate
representation (IR)**, and a **back end** that executes the IR. The back end
here is an animation runtime and renderer, not machine code.

Everything is written in C11 (about 6,500 lines of code and 4,500 lines of
tests) and built with CMake.

## 1. The pipeline

```
                      FRONT END (compiler)                               BACK END
 ┌────────┐   ┌───────┐   ┌────────┐   ┌──────────┐   ┌────────┐   ┌──────────────────────┐
 │ .motion│ → │ Lexer │ → │ Parser │ → │ Semantic │ → │   IR   │ → │ Runtime  (time → state)
 │  file  │   │       │   │  (AST) │   │ analysis │   │generator│  │ Renderer (state → pixels)
 └────────┘   └───────┘   └────────┘   │ + symbol │   └────────┘   └──────┬───────────────┘
   stage 1     stage 2     stage 3-4   │  table   │    stage 7            │
                                       └──────────┘                       ├─→ SDL2 window   (preview)
                                         stage 5-6                        └─→ FFmpeg pipe   (export)
```

| # | Stage | Input → Output | Source file | Errors reported |
|---|---|---|---|---|
| 1 | Source loading | file path → text in memory | `src/common.c` | `cannot read file '...': reason` |
| 2 | Lexical analysis | text → tokens | `src/compiler/lexer.c` | `Lexical Error:` (all of them) |
| 3 | Parsing | tokens → syntax tree | `src/compiler/parser.c` | `Syntax Error:` (first one) |
| 4 | AST | the tree data structure | `src/compiler/ast.c` | (none) |
| 5 | Semantic analysis | AST → verified AST | `src/compiler/semantic.c` | `Semantic Error:` (all of them) |
| 6 | Symbol table | shape names → declarations | `src/compiler/symbol_table.c` | duplicate names |
| 7 | IR generation | AST → IR | `src/compiler/ir.c` | (none: input is already valid) |
| 8 | Runtime evaluation | IR + time t → state of every shape | `src/runtime/` | (none) |
| 9 | Preview | states → pixels → window | `src/renderer/` | SDL errors |
| 10 | Export | states → pixels → FFmpeg → file | `src/exporter/exporter.c` | FFmpeg/file errors |

`motionc compile file.motion` runs stages 1-7 and prints what each produced;
the commands `tokens`, `ast`, `check`, `ir` and `eval` print the output of a
single stage.

The stages are **strictly separate**. The parser never draws, the renderer
never sees source text, and nothing skips a stage. The best proof is in
`src/main.c` (`compile_to_ir`): the source text, the AST and the symbol table
are all **freed before** the IR is handed to the preview or the exporter.

## 2. Modules and dependencies

Each folder is a separate static library in `CMakeLists.txt`. An arrow means
"uses".

```
 motionc (src/main.c: command line)
   ├── motionc_compiler  lexer, parser, ast, symbol_table, semantic, ir
   ├── motionc_exporter  ──→ motionc_renderer ──→ motionc_runtime ──→ ir.h only
   ├── motionc_preview   ──→ motionc_renderer, SDL2      (the ONLY SDL user)
   └── motionc_common    file reading
```

- `ir.h` is the **contract** between front end and back end. The runtime,
  renderer, preview and exporter include `ir.h` but never `ast.h`,
  `lexer.h` or `parser.h`.
- The runtime and the renderer use no SDL and no FFmpeg, so they can be unit
  tested without a display, and the preview and the exporter share them
  unchanged.
- FFmpeg is not linked at all: the exporter starts the `ffmpeg` program.

## 3. Front end

### 3.1 Lexer (`lexer.c`, `lexer.h`)

A handwritten scanner. `lexer_next_token()` looks at the next character and
decides the token type with a `switch` (a small hand-coded state machine).

- Tokens do not copy text: a `Token` holds a pointer **into** the source buffer
  plus a length. The lexer never allocates memory.
- Every token records its line and column for error messages.
- Keywords are scanned as identifiers and then looked up in a keyword table.
  The same table drives the "Did you mean ...?" hints, which use the
  Levenshtein edit distance (`lexer_closest_keyword`).
- On a bad character it returns a `TOKEN_ERROR` and keeps going, so
  `motionc tokens` and `motionc compile` can list every lexical error.

### 3.2 Parser (`parser.c`) and AST (`ast.c`, `ast.h`)

A handwritten **recursive-descent** parser: one C function per grammar rule
(`parse_program_rule`, `parse_canvas`, `parse_canvas_setting`, `parse_shape`,
`parse_property`, `parse_animation`, `parse_tween`, `parse_keyframe`, ...; see
[GRAMMAR.md](GRAMMAR.md)). It keeps one token of lookahead (`current`).

It builds an **abstract syntax tree**:

```
Program
├── Canvas        width, height, background, fps, duration
└── Shape[]       kind, name, location
    ├── Property[]   kind, Value[] arguments
    └── Animation[]  duration, ease, loop
        ├── Tween[]     property, from, to
        └── Keyframe[]  time, Property[]
```

Lists are growable arrays (`ast_*_add_*` functions double the capacity when
full). Names in the AST are `StringRef`s pointing into the source text, so
the source must stay alive while the AST exists. The parser stops at the
first syntax error and frees everything it built (`parse_program` returns
`NULL` and leaks nothing).

### 3.3 Semantic analysis (`semantic.c`) and symbol table (`symbol_table.c`)

The analyzer walks the AST and checks the rules listed in GRAMMAR.md:
value ranges, which property is allowed on which shape, required
properties, animation timing, and one owner per animated property. The rules
for properties come from one table (`PROPERTY_SPECS`), not from scattered
`if` statements.

It **does not stop** at the first error: errors are collected in an array,
sorted by position and printed together.

The **symbol table** stores every shape name. It is a growable array (keeps
declaration order) plus a hash table of indexes (FNV-1a hash, open
addressing with linear probing) for fast lookup. A second declaration with
the same name is the "already declared at line N" error.

### 3.4 Intermediate representation (`ir.c`, `ir.h`)

The IR is a small, flat, self-contained description of the scene:

- every value is resolved: colors are bytes, times are seconds, opacity is
  0..1, and defaults are filled in;
- every name is copied, so the IR does not depend on the source or the AST;
- tweens and keyframes become **one** form, the *track*: a sorted list of
  `(time, value)` keys per animated property, with an easing and a loop flag.

```
x: 100 -> 700; duration: 3s;     →  track x:      (0s, 100) (3s, 700)
keyframe 0s { rotate(0); }       →  track rotate: (0s, 0) (2s, 90)
keyframe 2s { rotate(90); }
```

Because of this, the runtime needs only one evaluation algorithm.
`motionc ir` prints the IR.

## 4. Back end

### 4.1 Runtime (`src/runtime/`)

- `interpolation.c`: linear interpolation and the four easing curves.
- `animation.c`: `track_evaluate(track, t)` finds the two keys around `t`,
  eases the progress between them and interpolates. Before the first key it
  holds the first value, after the last key it holds the final value, and with
  `loop` it wraps `t` with `fmod`.
- `scene.c`: `scene_evaluate(scene, t)` computes the `ShapeState` (x, y,
  rotation, scale, opacity) of every shape.
- `playback.c`: the composition clock for the preview (play, pause,
  restart, end, loop), with no real clock inside, so it is testable.

**Key design decision: time-based, not frame-based.** Every runtime function
is a pure function of `(IR, t in seconds)`. Nothing counts frames or
remembers the previous frame. So the animation looks the same at any frame
rate, and the preview and the exporter can ask for any time in any order.

### 4.2 Renderer (`src/renderer/renderer.c`, `geometry.c`)

A small **software rasterizer** that draws into a `Framebuffer` (an RGBA
pixel array in memory). For each pixel near a shape it computes the **signed
distance** from the pixel to the shape's outline, turns it into fill and
stroke coverage between 0 and 1 (which gives smooth, anti-aliased edges),
applies opacity, and blends. `geometry.c` holds the pure math (rotation,
distance to a segment or an ellipse, polygon vertices).

SDL's own drawing functions were not used because they cannot draw filled
circles or ellipses, rotated rectangles, thick lines or anti-aliased edges.
More importantly, a pure-C renderer gives **identical pixels** for the
preview and the export, and can be tested without a window.

### 4.3 Preview (`src/renderer/preview.c`)

The only module that uses SDL2. Every frame:

```
SDL events → dt = real time since last frame → playback_advance(dt)
→ scene_evaluate(t) → renderer_draw_scene → upload to SDL texture → present
```

It uses vsync when available, scales the picture to the window (keeping its
proportions), and shows the playback state in the window title.
`--save file.bmp --time t` renders one frame without a window.

### 4.4 Exporter (`src/exporter/exporter.c`)

```
frames = ceil(duration × fps)                    5 s × 60 fps = 300 frames
for i in 0 .. frames-1:
    t = i / fps                                  exact time, never a clock
    scene_evaluate(t); renderer_draw_scene()     same calls as the preview
    fwrite(pixels) → pipe → ffmpeg               raw RGBA, no image files
```

The pipe is opened with `popen()` (`_popen()` on Windows). FFmpeg writes
`<output>.part`, which is renamed only after FFmpeg exits successfully. On
any error or on Ctrl+C the `.part` file is deleted. MP4 uses H.264 in
`yuv420p`, padding an odd-sized canvas by one pixel. GIF uses a palette
computed from all frames and at most 50 fps (the GIF format's practical limit).

## 5. Memory management

There is no garbage collector, so every allocation has one clear owner:

| Object | Owner | Freed by | Points into |
|---|---|---|---|
| source text | `main.c` | `free()` | (nothing) |
| tokens | (no allocation) | | source text |
| AST | caller of `parse_program` | `ast_program_destroy()` | source text |
| symbol table | `SemanticResult` | `semantic_result_free()` | AST |
| IR | caller of `ir_generate` | `ir_destroy()` | (nothing; self-contained) |
| Scene, Framebuffer | preview / exporter | `scene_destroy()`, `framebuffer_destroy()` | IR |

Rules that follow from the table: free in reverse order (symbol table → AST
→ source), and the IR may outlive all of them. Every function cleans up on
every error path (`goto cleanup` style in the preview and exporter).

This was verified with **Valgrind** (every command on every example and on
broken inputs: 0 errors, 0 bytes lost) and with **AddressSanitizer +
UndefinedBehaviorSanitizer** (`-DMOTIONC_SANITIZE=ON`, whole test suite).
The only reports come from inside SDL's video driver when the event tests
start SDL many times in one process; a normal `motionc preview` run reports
nothing.

## 6. Error handling strategy

| Stage | Strategy | Why |
|---|---|---|
| Lexer | report every bad token, keep scanning | errors are independent |
| Parser | stop at the first error | later tokens cannot be trusted after a grammar error |
| Semantic | collect all errors, sort, print all | the tree is complete, so every check is meaningful |
| Back end | never sees invalid programs | the IR is only built from a valid AST |
| Export | check the output folder and FFmpeg before rendering; report FFmpeg's exit code; delete partial files | no half-written videos |

All diagnostics use the format `file:line:column` followed by
`<Kind> Error: message`, and every failure exits with a non-zero status.

## 7. Testing

`ctest` runs 96 tests (all pass on Linux; the FFmpeg ones are skipped if
FFmpeg is not installed):

- **Unit tests** per module (`tests/*_tests.c`): lexer, parser, semantic,
  IR, renderer (pixel colors), animation and keyframes (exact values at many
  times), playback clock, full frames, preview events, exporter.
- **Golden tests**: the output of `tokens`, `ast`, `check`, `ir` for the
  examples must match saved files in `tests/expected/`.
- **Invalid programs**: lexical, syntax and semantic errors with exact
  messages; missing files; Windows BOM/CRLF files.
- **Export**: real MP4/GIF files checked with `ffprobe` (codec, size, frame
  count: 5 s × 60 fps = 300 frames), FFmpeg missing, FFmpeg failing, Ctrl+C,
  cleanup of temporary files.
- **Preview = export**: frames of the exported MP4 and GIF are compared with
  `preview --save --time t` using PSNR (about 39 dB for MP4, 57-65 dB for GIF;
  a frame from a different time scores about 16 dB). The exporter unit test
  also proves the raw frame stream is **byte-identical** to the renderer's
  output at `t = i / fps`.

## 8. Known limitations

- MotionC has no variables, expressions, colors other than `#RRGGBB`, text,
  images or audio. That is on purpose: the language stays small enough to
  explain in full.
- Gradients, curves (Bézier paths) and per-segment easing are not supported.
- Export needs the external `ffmpeg` program; MP4 needs an FFmpeg build with
  `libx264` (the MSYS2 and gyan.dev builds have it).
- Rendering runs on the CPU. A 1280×720, 6-second, 60 fps video exports in
  about 10 seconds.
