# ---------------------------------------------------------------------------
# MotionC - top-level CMake build script
# ---------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.16)

project(MotionC VERSION 1.0.0 LANGUAGES C)

# --- Language standard ------------------------------------------------------
# Require C11. CMAKE_C_EXTENSIONS OFF makes CMake pass -std=c11 instead of
# -std=gnu11, so we cannot accidentally depend on GNU-only language features.
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# --- Compiler check ---------------------------------------------------------
# MotionC targets GCC (MinGW-w64 on Windows). Clang is accepted as well.
if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    message(WARNING "MotionC is developed with GCC/MinGW-w64. "
                    "Detected compiler: ${CMAKE_C_COMPILER_ID}")
endif()

# --- Warnings ---------------------------------------------------------------
option(MOTIONC_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(MOTIONC_SANITIZE
       "Build with AddressSanitizer + UBSan (Linux/WSL; MinGW-w64 GCC does not ship them)"
       OFF)

set(MOTIONC_WARNING_FLAGS "")
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    list(APPEND MOTIONC_WARNING_FLAGS
        -Wall
        -Wextra
        -Wpedantic
        -Wshadow
        -Wstrict-prototypes
        -Wformat=2
    )
    if(MOTIONC_WARNINGS_AS_ERRORS)
        list(APPEND MOTIONC_WARNING_FLAGS -Werror)
    endif()
endif()

# One shared "target" that carries the warning flags. Every target below
# links to it, so the flags are written in exactly one place.
add_library(motionc_warnings INTERFACE)
if(MOTIONC_WARNING_FLAGS)
    target_compile_options(motionc_warnings INTERFACE ${MOTIONC_WARNING_FLAGS})
endif()
if(MOTIONC_SANITIZE)
    target_compile_options(motionc_warnings INTERFACE
        -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(motionc_warnings INTERFACE -fsanitize=address,undefined)
endif()

# --- Libraries --------------------------------------------------------------
# Each MotionC module becomes its own static library: common, compiler,
# runtime, renderer, exporter (no SDL) and preview (the only one with SDL).

# Helpers used by several modules (reading files, shared constants).
add_library(motionc_common STATIC
    src/common.c
)
target_include_directories(motionc_common PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(motionc_common PRIVATE motionc_warnings)

# Compiler: lexer, AST, parser, symbol table, semantic analysis and the IR.
add_library(motionc_compiler STATIC
    src/compiler/lexer.c
    src/compiler/ast.c
    src/compiler/parser.c
    src/compiler/symbol_table.c
    src/compiler/semantic.c
    src/compiler/ir.c
)
target_include_directories(motionc_compiler PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(motionc_compiler PRIVATE motionc_warnings)

# Runtime: animation evaluation (time -> shape state). It reads only the IR
# header and uses no SDL, so preview and export can share it.
add_library(motionc_runtime STATIC
    src/runtime/interpolation.c
    src/runtime/animation.c
    src/runtime/scene.c
    src/runtime/playback.c
)
target_include_directories(motionc_runtime PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(motionc_runtime PRIVATE motionc_warnings)
if(NOT WIN32)
    target_link_libraries(motionc_runtime PUBLIC m)   # fmod, isfinite, ...
endif()

# Renderer: pure math + software rasterizer. It knows the IR (ir.h) but not
# the compiler's source/AST types, and it does not use SDL.
add_library(motionc_renderer STATIC
    src/renderer/geometry.c
    src/renderer/renderer.c
)
target_include_directories(motionc_renderer PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(motionc_renderer PUBLIC motionc_runtime PRIVATE motionc_warnings)
if(NOT WIN32)
    target_link_libraries(motionc_renderer PUBLIC m)   # sin, cos, hypot, ...
endif()

# Exporter: renders every frame with the same runtime + renderer and streams
# the pixels to the external `ffmpeg` program (MP4/GIF). No SDL, no FFmpeg
# libraries to link: FFmpeg is only needed at run time, when exporting.
add_library(motionc_exporter STATIC
    src/exporter/exporter.c
)
target_include_directories(motionc_exporter PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(motionc_exporter PUBLIC motionc_renderer PRIVATE motionc_warnings)
if(NOT WIN32)
    target_link_libraries(motionc_exporter PUBLIC m)   # ceil
endif()

# Preview: the only module that uses SDL2 (window + saving BMP files).
# On Windows install SDL2 as described in README.md; on Linux: libsdl2-dev.
find_package(SDL2 CONFIG REQUIRED)
if(NOT TARGET SDL2::SDL2)
    message(FATAL_ERROR
        "Found SDL2 but it does not provide the imported target SDL2::SDL2. "
        "SDL2 2.0.12 or newer is required (MSYS2: pacman -S mingw-w64-x86_64-SDL2).")
endif()
add_library(motionc_preview STATIC
    src/renderer/preview.c
)
target_link_libraries(motionc_preview
    PUBLIC  motionc_renderer SDL2::SDL2
    PRIVATE motionc_warnings
)

# --- Executable -------------------------------------------------------------
add_executable(motionc
    src/main.c
)
target_link_libraries(motionc PRIVATE
    motionc_compiler
    motionc_runtime
    motionc_renderer
    motionc_preview
    motionc_exporter
    motionc_common
    motionc_warnings
)

# --- Tests ------------------------------------------------------------------
enable_testing()
add_subdirectory(tests)
