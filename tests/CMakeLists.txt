# tests/CMakeLists.txt
#
# One test executable per compiler stage, plus command-line tests that run
# the real motionc program.

# --- Phase 1: command-line smoke tests --------------------------------------
add_test(NAME cli_version COMMAND motionc --version)
set_tests_properties(cli_version PROPERTIES
    PASS_REGULAR_EXPRESSION "MotionC [0-9]+\\.[0-9]+\\.[0-9]+")

add_test(NAME cli_help COMMAND motionc --help)
set_tests_properties(cli_help PROPERTIES
    PASS_REGULAR_EXPRESSION "Usage:")

# Running with no arguments must fail (exit code != 0).
add_test(NAME cli_no_args COMMAND motionc)
set_tests_properties(cli_no_args PROPERTIES WILL_FAIL TRUE)

# --- Phase 2: lexer ---------------------------------------------------------
add_executable(lexer_tests lexer_tests.c)
target_link_libraries(lexer_tests PRIVATE motionc_compiler motionc_warnings)
add_test(NAME lexer_unit COMMAND lexer_tests)

# Golden test: the token dump of a sample file must match the saved output.
add_test(NAME lexer_golden_basic_shapes
    COMMAND ${CMAKE_COMMAND}
        -DEXE=$<TARGET_FILE:motionc>
        -DSUBCOMMAND=tokens
        -DINPUT=${PROJECT_SOURCE_DIR}/examples/basic_shapes.motion
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected/basic_shapes.tokens
        -P ${CMAKE_CURRENT_SOURCE_DIR}/run_golden.cmake)

# A file with lexical errors must fail and report them.
add_test(NAME lexer_reports_errors
    COMMAND motionc tokens ${CMAKE_CURRENT_SOURCE_DIR}/data/lexer_errors.motion)
set_tests_properties(lexer_reports_errors PROPERTIES
    PASS_REGULAR_EXPRESSION "Lexical Error: Unterminated string literal")

# A missing file must fail cleanly.
add_test(NAME lexer_missing_file
    COMMAND motionc tokens ${CMAKE_CURRENT_SOURCE_DIR}/data/does_not_exist.motion)
set_tests_properties(lexer_missing_file PROPERTIES WILL_FAIL TRUE)

# --- Phase 3: parser and AST ------------------------------------------------
add_executable(parser_tests parser_tests.c)
target_link_libraries(parser_tests PRIVATE motionc_compiler motionc_warnings)
add_test(NAME parser_unit COMMAND parser_tests)

# Golden tests: the printed AST of each example must match the saved tree.
foreach(example moving_rectangle keyframe_animation)
    add_test(NAME ast_golden_${example}
        COMMAND ${CMAKE_COMMAND}
            -DEXE=$<TARGET_FILE:motionc>
            -DSUBCOMMAND=ast
            -DINPUT=${PROJECT_SOURCE_DIR}/examples/${example}.motion
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected/${example}.ast
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_golden.cmake)
endforeach()

# The Phase 2 sample file is also a valid program.
add_test(NAME ast_parses_basic_shapes
    COMMAND motionc ast ${PROJECT_SOURCE_DIR}/examples/basic_shapes.motion)

# Invalid programs must be rejected with a readable message.
add_test(NAME ast_error_missing_semicolon
    COMMAND motionc ast ${CMAKE_CURRENT_SOURCE_DIR}/data/missing_semicolon.motion)
set_tests_properties(ast_error_missing_semicolon PROPERTIES
    PASS_REGULAR_EXPRESSION
    "missing_semicolon.motion:7:15\nSyntax Error: Expected ';' after property declaration")

add_test(NAME ast_error_unclosed_block
    COMMAND motionc ast ${CMAKE_CURRENT_SOURCE_DIR}/data/unclosed_block.motion)
set_tests_properties(ast_error_unclosed_block PROPERTIES
    PASS_REGULAR_EXPRESSION "Syntax Error: Missing '}' to close the shape block")

add_test(NAME ast_error_bad_tween
    COMMAND motionc ast ${CMAKE_CURRENT_SOURCE_DIR}/data/bad_tween.motion)
set_tests_properties(ast_error_bad_tween PROPERTIES
    PASS_REGULAR_EXPRESSION "Syntax Error: Expected '->' after the start value")

add_test(NAME ast_error_lexical
    COMMAND motionc ast ${CMAKE_CURRENT_SOURCE_DIR}/data/lexer_errors.motion)
set_tests_properties(ast_error_lexical PROPERTIES
    PASS_REGULAR_EXPRESSION "Lexical Error: Unexpected character: '@'")

# --- Phase 4: symbol table and semantic analysis ----------------------------
add_executable(semantic_tests semantic_tests.c)
target_link_libraries(semantic_tests PRIVATE motionc_compiler motionc_warnings)
add_test(NAME semantic_unit COMMAND semantic_tests)

# Valid programs: `motionc check` prints the symbol table and exits with 0.
foreach(example all_shapes keyframe_animation)
    add_test(NAME check_golden_${example}
        COMMAND ${CMAKE_COMMAND}
            -DEXE=$<TARGET_FILE:motionc>
            -DSUBCOMMAND=check
            -DINPUT=${PROJECT_SOURCE_DIR}/examples/${example}.motion
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected/${example}.symbols
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_golden.cmake)
endforeach()

foreach(example moving_rectangle basic_shapes)
    add_test(NAME check_accepts_${example}
        COMMAND motionc check ${PROJECT_SOURCE_DIR}/examples/${example}.motion)
    set_tests_properties(check_accepts_${example} PROPERTIES
        PASS_REGULAR_EXPRESSION "No semantic errors")
endforeach()

# An invalid program: every semantic error is reported, in source order, and
# motionc exits with an error. The saved file holds the exact error output.
add_test(NAME check_golden_semantic_errors
    COMMAND ${CMAKE_COMMAND}
        -DEXE=$<TARGET_FILE:motionc>
        -DSUBCOMMAND=check
        -DINPUT=data/semantic_errors.motion
        -DWORKDIR=${CMAKE_CURRENT_SOURCE_DIR}
        -DEXPECT_FAILURE=ON
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected/semantic_errors.txt
        -P ${CMAKE_CURRENT_SOURCE_DIR}/run_golden.cmake)

# Syntax errors are still reported as syntax errors, before semantic analysis.
add_test(NAME check_reports_syntax_errors
    COMMAND motionc check ${CMAKE_CURRENT_SOURCE_DIR}/data/missing_semicolon.motion)
set_tests_properties(check_reports_syntax_errors PROPERTIES
    PASS_REGULAR_EXPRESSION "Syntax Error: Expected ';' after property declaration")

# --- Phase 5: intermediate representation ------------------------------------
add_executable(ir_tests ir_tests.c)
target_link_libraries(ir_tests PRIVATE motionc_compiler motionc_warnings)
add_test(NAME ir_unit COMMAND ir_tests)

# Golden tests: the printed IR of each example must match the saved output.
foreach(example moving_rectangle keyframe_animation all_shapes)
    add_test(NAME ir_golden_${example}
        COMMAND ${CMAKE_COMMAND}
            -DEXE=$<TARGET_FILE:motionc>
            -DSUBCOMMAND=ir
            -DINPUT=${PROJECT_SOURCE_DIR}/examples/${example}.motion
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected/${example}.ir
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_golden.cmake)
endforeach()

# Invalid programs never reach the IR: the same semantic errors as `check`
# are reported and motionc exits with an error.
add_test(NAME ir_golden_semantic_errors
    COMMAND ${CMAKE_COMMAND}
        -DEXE=$<TARGET_FILE:motionc>
        -DSUBCOMMAND=ir
        -DINPUT=data/semantic_errors.motion
        -DWORKDIR=${CMAKE_CURRENT_SOURCE_DIR}
        -DEXPECT_FAILURE=ON
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected/semantic_errors.txt
        -P ${CMAKE_CURRENT_SOURCE_DIR}/run_golden.cmake)

add_test(NAME ir_rejects_syntax_errors
    COMMAND motionc ir ${CMAKE_CURRENT_SOURCE_DIR}/data/missing_semicolon.motion)
set_tests_properties(ir_rejects_syntax_errors PROPERTIES
    PASS_REGULAR_EXPRESSION "Syntax Error: Expected ';' after property declaration")

# --- Phase 6: static renderer and preview -----------------------------------
# Renderer unit tests: no window needed. They check the color of chosen
# pixels for all five shapes and for every supported property.
add_executable(renderer_tests renderer_tests.c)
target_link_libraries(renderer_tests PRIVATE motionc_renderer motionc_compiler motionc_warnings)
add_test(NAME renderer_unit COMMAND renderer_tests)

# `preview --save` writes a correctly sized BMP (needs no display).
add_test(NAME preview_saves_bmp
    COMMAND ${CMAKE_COMMAND}
        -DEXE=$<TARGET_FILE:motionc>
        -DINPUT=${PROJECT_SOURCE_DIR}/examples/static_scene.motion
        -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/static_scene.bmp
        -DWIDTH=800 -DHEIGHT=600
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_bmp.cmake)

# Bad input never reaches the renderer.
add_test(NAME preview_rejects_semantic_errors
    COMMAND motionc preview ${CMAKE_CURRENT_SOURCE_DIR}/data/semantic_errors.motion --auto-close)
set_tests_properties(preview_rejects_semantic_errors PROPERTIES
    PASS_REGULAR_EXPRESSION "Semantic Error"
    ENVIRONMENT "SDL_VIDEODRIVER=dummy")

add_test(NAME preview_unknown_option
    COMMAND motionc preview ${PROJECT_SOURCE_DIR}/examples/static_scene.motion --bogus)
set_tests_properties(preview_unknown_option PROPERTIES
    PASS_REGULAR_EXPRESSION "unknown option '--bogus'")

# --- Phase 7: animation runtime ---------------------------------------------
# Pure number tests: tweens, multiple properties, final-state retention,
# looping, easing and frame-rate independence. No SDL, no window.
add_executable(animation_tests animation_tests.c)
target_link_libraries(animation_tests PRIVATE motionc_runtime motionc_compiler motionc_warnings)
add_test(NAME animation_unit COMMAND animation_tests)

# `motionc eval` prints the runtime's output for a real example:
# x: 200 -> 900 over 3 s, so 1.5 s is halfway (550), 3 s and later stay at 900.
add_test(NAME eval_tween_midpoint
    COMMAND motionc eval ${PROJECT_SOURCE_DIR}/examples/moving_rectangle.motion 1.5)
set_tests_properties(eval_tween_midpoint PROPERTIES
    PASS_REGULAR_EXPRESSION "t = 1.5s\n  box +x=550 y=300 rotate=0 scale=1 opacity=1")

add_test(NAME eval_final_state_retained
    COMMAND motionc eval ${PROJECT_SOURCE_DIR}/examples/moving_rectangle.motion 3 4.5)
set_tests_properties(eval_final_state_retained PROPERTIES
    PASS_REGULAR_EXPRESSION "t = 4.5s\n  box +x=900 ")

add_test(NAME eval_rejects_bad_time
    COMMAND motionc eval ${PROJECT_SOURCE_DIR}/examples/moving_rectangle.motion abc)
set_tests_properties(eval_rejects_bad_time PROPERTIES
    PASS_REGULAR_EXPRESSION "'abc' is not a valid time in seconds")

add_test(NAME eval_rejects_negative_time
    COMMAND motionc eval ${PROJECT_SOURCE_DIR}/examples/moving_rectangle.motion -1)
set_tests_properties(eval_rejects_negative_time PROPERTIES
    PASS_REGULAR_EXPRESSION "'-1' is not a valid time in seconds")

add_test(NAME eval_needs_a_time
    COMMAND motionc eval ${PROJECT_SOURCE_DIR}/examples/moving_rectangle.motion)
set_tests_properties(eval_needs_a_time PROPERTIES WILL_FAIL TRUE)

add_test(NAME eval_rejects_semantic_errors
    COMMAND motionc eval ${CMAKE_CURRENT_SOURCE_DIR}/data/semantic_errors.motion 1)
set_tests_properties(eval_rejects_semantic_errors PROPERTIES
    PASS_REGULAR_EXPRESSION "Semantic Error")

# --- Phase 8: keyframes and easing -------------------------------------------
# Hand-computed values at many timestamps for linear, easeIn, easeOut and
# easeInOut keyframes, loops, partial properties and frame-rate independence.
add_executable(keyframe_tests keyframe_tests.c)
target_link_libraries(keyframe_tests PRIVATE motionc_runtime motionc_compiler motionc_warnings)
add_test(NAME keyframe_unit COMMAND keyframe_tests)

add_test(NAME check_accepts_keyframe_easing
    COMMAND motionc check ${PROJECT_SOURCE_DIR}/examples/keyframe_easing.motion)
set_tests_properties(check_accepts_keyframe_easing PROPERTIES
    PASS_REGULAR_EXPRESSION "No semantic errors")

# slider: easeInOut keyframes, halfway to the 2 s keyframe -> x 300, rotate 45.
# pulse: on its 1 s keyframe -> scale 2, opacity 0.4.
add_test(NAME eval_keyframe_easing_t1
    COMMAND motionc eval ${PROJECT_SOURCE_DIR}/examples/keyframe_easing.motion 1)
set_tests_properties(eval_keyframe_easing_t1 PROPERTIES
    PASS_REGULAR_EXPRESSION
    "t = 1s\n  slider +x=300 y=100 rotate=45 scale=1 opacity=1\n  pulse +x=400 y=300 rotate=0 scale=2 opacity=0.4")

# pulse loops every 2 s: t = 2.5 s is the same as t = 0.5 s (easeIn: 1.25, 0.85).
add_test(NAME eval_keyframe_loop_wraps
    COMMAND motionc eval ${PROJECT_SOURCE_DIR}/examples/keyframe_easing.motion 2.5)
set_tests_properties(eval_keyframe_loop_wraps PROPERTIES
    PASS_REGULAR_EXPRESSION "pulse +x=400 y=300 rotate=0 scale=1.25 opacity=0.85")

# Invalid keyframe blocks are rejected before anything runs.
add_test(NAME keyframe_duration_rejected
    COMMAND motionc check ${CMAKE_CURRENT_SOURCE_DIR}/data/keyframe_errors.motion)
set_tests_properties(keyframe_duration_rejected PROPERTIES
    PASS_REGULAR_EXPRESSION "'duration' has no effect in a block with keyframes")
add_test(NAME keyframe_empty_rejected
    COMMAND motionc check ${CMAKE_CURRENT_SOURCE_DIR}/data/keyframe_errors.motion)
set_tests_properties(keyframe_empty_rejected PROPERTIES
    PASS_REGULAR_EXPRESSION "Keyframe at 3s sets no properties")

# --- Phase 9: real-time preview ---------------------------------------------
# Composition timer: exact numbers, no clock and no SDL.
add_executable(playback_tests playback_tests.c)
target_link_libraries(playback_tests PRIVATE motionc_runtime motionc_warnings)
add_test(NAME playback_unit COMMAND playback_tests)

# One whole frame: source -> IR -> timer -> runtime -> renderer -> pixels, with
# several shapes moving and rotating at once. No SDL, no window.
add_executable(frame_tests frame_tests.c)
target_link_libraries(frame_tests PRIVATE motionc_renderer motionc_runtime motionc_compiler
                                           motionc_warnings)
add_test(NAME frame_unit COMMAND frame_tests)

# `preview --save --time` renders the animation at a chosen moment: frames at
# different times differ (it really animates) and the same time repeats exactly.
add_test(NAME preview_frames_animate
    COMMAND ${CMAKE_COMMAND}
        -DEXE=$<TARGET_FILE:motionc>
        -DINPUT=${PROJECT_SOURCE_DIR}/examples/multi_motion.motion
        -DOUTDIR=${CMAKE_CURRENT_BINARY_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_animation_frames.cmake)

# The real-time window: plays a 1-second animation in an SDL window (dummy
# video driver, so no display is needed), closes itself at the end, and
# reports how many frames it drew.
add_test(NAME preview_plays_animation_and_closes
    COMMAND motionc preview ${CMAKE_CURRENT_SOURCE_DIR}/data/one_second.motion --auto-close)
set_tests_properties(preview_plays_animation_and_closes PROPERTIES
    PASS_REGULAR_EXPRESSION "Preview ran [0-9.]+s: [0-9]+ frames"
    ENVIRONMENT "SDL_VIDEODRIVER=dummy"
    TIMEOUT 30)

add_test(NAME preview_loop_mode_closes_after_first_lap
    COMMAND motionc preview ${CMAKE_CURRENT_SOURCE_DIR}/data/one_second.motion --loop --auto-close)
set_tests_properties(preview_loop_mode_closes_after_first_lap PROPERTIES
    PASS_REGULAR_EXPRESSION "Preview ran [0-9.]+s: [0-9]+ frames"
    ENVIRONMENT "SDL_VIDEODRIVER=dummy"
    TIMEOUT 30)

add_test(NAME preview_time_needs_save
    COMMAND motionc preview ${CMAKE_CURRENT_SOURCE_DIR}/data/one_second.motion --time 1)
set_tests_properties(preview_time_needs_save PROPERTIES
    PASS_REGULAR_EXPRESSION "--time only works together with --save")

add_test(NAME preview_rejects_bad_time
    COMMAND motionc preview ${CMAKE_CURRENT_SOURCE_DIR}/data/one_second.motion --save x.bmp --time abc)
set_tests_properties(preview_rejects_bad_time PROPERTIES
    PASS_REGULAR_EXPRESSION "'abc' is not a valid time in seconds")

# SDL events: fake close/Esc/Q/Space/R events are pushed into the running
# preview from timers; pause and restart are verified through wall-clock time.
add_executable(preview_event_tests preview_event_tests.c)
target_link_libraries(preview_event_tests PRIVATE motionc_preview motionc_compiler motionc_warnings)
add_test(NAME preview_events COMMAND preview_event_tests)
set_tests_properties(preview_events PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=dummy"
    TIMEOUT 60)

# --- Phase 10: MP4 / GIF export ----------------------------------------------
# Frame count, timestamps, command line, and the raw frame stream compared
# byte for byte with the preview's runtime + renderer. Needs no FFmpeg.
add_executable(exporter_tests exporter_tests.c)
target_link_libraries(exporter_tests PRIVATE motionc_exporter motionc_compiler motionc_warnings)
add_test(NAME exporter_unit COMMAND exporter_tests)

# Command-line mistakes are caught before anything is rendered.
add_test(NAME export_rejects_unknown_extension
    COMMAND motionc export ${CMAKE_CURRENT_SOURCE_DIR}/data/one_second.motion -o out.avi)
set_tests_properties(export_rejects_unknown_extension PROPERTIES
    PASS_REGULAR_EXPRESSION "must end in .mp4 or .gif")

add_test(NAME export_rejects_format_mismatch
    COMMAND motionc export ${CMAKE_CURRENT_SOURCE_DIR}/data/one_second.motion
            --format gif -o out.mp4)
set_tests_properties(export_rejects_format_mismatch PROPERTIES
    PASS_REGULAR_EXPRESSION "--format gif does not match")

add_test(NAME export_rejects_unknown_format
    COMMAND motionc export ${CMAKE_CURRENT_SOURCE_DIR}/data/one_second.motion --format avi)
set_tests_properties(export_rejects_unknown_format PROPERTIES
    PASS_REGULAR_EXPRESSION "unknown format 'avi'")

add_test(NAME export_rejects_semantic_errors
    COMMAND motionc export ${CMAKE_CURRENT_SOURCE_DIR}/data/semantic_errors.motion
            -o ${CMAKE_CURRENT_BINARY_DIR}/never.mp4)
set_tests_properties(export_rejects_semantic_errors PROPERTIES
    PASS_REGULAR_EXPRESSION "Semantic Error")

# FFmpeg missing: a clear message and no files left behind.
add_test(NAME export_reports_missing_ffmpeg
    COMMAND ${CMAKE_COMMAND}
        -DEXE=$<TARGET_FILE:motionc>
        -DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/data/one_second.motion
        -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/missing_ffmpeg.mp4
        -DFFMPEG=${CMAKE_CURRENT_BINARY_DIR}/no_such_dir/ffmpeg
        "-DEXPECT=cannot run FFmpeg"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_export_failure.cmake)

# Output folder that does not exist: caught before FFmpeg starts.
add_test(NAME export_reports_bad_output_folder
    COMMAND ${CMAKE_COMMAND}
        -DEXE=$<TARGET_FILE:motionc>
        -DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/data/one_second.motion
        -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/no_such_dir/out.mp4
        -DFFMPEG=ffmpeg
        "-DEXPECT=cannot write"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_export_failure.cmake)

# FFmpeg starts but fails while encoding: the error is reported and the
# partial file is deleted. (The stand-in is a shell script: Linux/macOS only.)
if(NOT WIN32)
    add_test(NAME export_reports_ffmpeg_failure
        COMMAND ${CMAKE_COMMAND}
            -DEXE=$<TARGET_FILE:motionc>
            -DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/data/one_second.motion
            -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/ffmpeg_failure.mp4
            -DFFMPEG=${CMAKE_CURRENT_SOURCE_DIR}/data/fake_ffmpeg_fails.sh
            "-DEXPECT=FFmpeg failed \\(exit code 1\\)"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/check_export_failure.cmake)
endif()

# Real MP4 and GIF files, checked with ffprobe. These run only when FFmpeg
# (with ffprobe) is installed; otherwise CMake prints a note and skips them.
find_program(MOTIONC_FFMPEG  NAMES ffmpeg)
find_program(MOTIONC_FFPROBE NAMES ffprobe)
if(MOTIONC_FFMPEG AND MOTIONC_FFPROBE)
    # name | input | output | codec | width | height | frames
    set(export_cases
        "mp4_5s_60fps|five_seconds_60fps.motion|five_seconds_60fps.mp4|h264|320|240|300"
        "gif_5s_60fps|five_seconds_60fps.motion|five_seconds_60fps.gif|gif|320|240|250"
        "mp4_one_second|one_second.motion|one_second.mp4|h264|320|240|30"
        "gif_one_second|one_second.motion|one_second.gif|gif|320|240|30"
        "mp4_odd_size_padded|odd_size.motion|odd_size.mp4|h264|322|242|10"
        "gif_odd_size_kept|odd_size.motion|odd_size.gif|gif|321|241|10")
    foreach(case IN LISTS export_cases)
        string(REPLACE "|" ";" f "${case}")
        list(GET f 0 name)
        list(GET f 1 input)
        list(GET f 2 output)
        list(GET f 3 codec)
        list(GET f 4 width)
        list(GET f 5 height)
        list(GET f 6 frames)
        add_test(NAME export_${name}
            COMMAND ${CMAKE_COMMAND}
                -DEXE=$<TARGET_FILE:motionc>
                -DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/data/${input}
                -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/${output}
                -DFFMPEG=${MOTIONC_FFMPEG}
                -DFFPROBE=${MOTIONC_FFPROBE}
                -DCODEC=${codec} -DWIDTH=${width} -DHEIGHT=${height} -DFRAMES=${frames}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/check_export.cmake)
        set_tests_properties(export_${name} PROPERTIES TIMEOUT 120)
    endforeach()

    # Preview and export show the same animation: frames of the exported
    # MP4 and GIF are compared with `preview --save --time` at the same time.
    # multi_motion runs at 60 fps: the MP4 keeps 60 fps, the GIF uses 50 fps.
    foreach(fmt_fps mp4:60 gif:50)
        string(REPLACE ":" ";" pair "${fmt_fps}")
        list(GET pair 0 fmt)
        list(GET pair 1 fps)
        add_test(NAME preview_export_match_${fmt}
            COMMAND ${CMAKE_COMMAND}
                -DEXE=$<TARGET_FILE:motionc>
                -DINPUT=${PROJECT_SOURCE_DIR}/examples/multi_motion.motion
                -DFORMAT=${fmt} -DFPS=${fps}
                "-DTIMES=0;1.5;2.5"
                -DOTHER_TIME=1
                -DMIN_PSNR=30
                -DFFMPEG=${MOTIONC_FFMPEG}
                -DOUTDIR=${CMAKE_CURRENT_BINARY_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/check_preview_export_match.cmake)
        set_tests_properties(preview_export_match_${fmt} PROPERTIES TIMEOUT 180)
    endforeach()
else()
    message(STATUS "FFmpeg/ffprobe not found: the MP4/GIF export tests are skipped")
endif()

# --- Final integration --------------------------------------------------------
# `motionc compile` runs all stages. Every example program must compile.
file(GLOB MOTIONC_EXAMPLES ${PROJECT_SOURCE_DIR}/examples/*.motion)
foreach(example_path IN LISTS MOTIONC_EXAMPLES)
    get_filename_component(example ${example_path} NAME_WE)
    add_test(NAME compile_example_${example} COMMAND motionc compile ${example_path})
    set_tests_properties(compile_example_${example} PROPERTIES
        PASS_REGULAR_EXPRESSION "Compilation succeeded")
endforeach()

# The report names every stage in order.
add_test(NAME compile_reports_all_stages
    COMMAND motionc compile ${PROJECT_SOURCE_DIR}/examples/multi_motion.motion)
set_tests_properties(compile_reports_all_stages PROPERTIES
    PASS_REGULAR_EXPRESSION
    "1\\. Source loaded.*2\\. Lexical analysis +334 tokens.*3\\. Parsing.*4\\. AST +canvas \\+ 5 shape.*5\\. Semantic analysis +no errors.*6\\. Symbol table +5 symbol\\(s\\): bar \\(rectangle\\).*7\\. IR generation +5 shape\\(s\\), 10 animation track\\(s\\).*800x600, 60 fps, 4s = 240 frames")

# The broken examples in examples/errors/ fail at the right stage with the
# documented message.
add_test(NAME compile_error_example_lexical
    COMMAND motionc compile ${PROJECT_SOURCE_DIR}/examples/errors/lexical_error.motion)
set_tests_properties(compile_error_example_lexical PROPERTIES
    PASS_REGULAR_EXPRESSION
    "14:14\nLexical Error: Unexpected character: '@'.*Unterminated string literal.*failed at stage 2 \\(lexical analysis\\)")

add_test(NAME compile_error_example_syntax
    COMMAND motionc compile ${PROJECT_SOURCE_DIR}/examples/errors/syntax_error.motion)
set_tests_properties(compile_error_example_syntax PROPERTIES
    PASS_REGULAR_EXPRESSION
    "15:5\nSyntax Error: .*'postion'\\. Did you mean 'position'\\?.*failed at stage 3 \\(parsing\\)")

add_test(NAME compile_error_example_semantic
    COMMAND motionc compile ${PROJECT_SOURCE_DIR}/examples/errors/semantic_errors.motion)
set_tests_properties(compile_error_example_semantic PROPERTIES
    PASS_REGULAR_EXPRESSION "5 semantic error\\(s\\).*failed at stage 5 \\(semantic analysis\\)")

# Error exits must be real failures (exit code != 0), not only messages.
foreach(kind lexical_error syntax_error semantic_errors)
    add_test(NAME compile_error_exit_code_${kind}
        COMMAND motionc compile ${PROJECT_SOURCE_DIR}/examples/errors/${kind}.motion)
    set_tests_properties(compile_error_exit_code_${kind} PROPERTIES WILL_FAIL TRUE)
endforeach()

# Source loading: a missing file and a folder give the reason.
add_test(NAME compile_missing_file
    COMMAND motionc compile ${CMAKE_CURRENT_SOURCE_DIR}/data/does_not_exist.motion)
set_tests_properties(compile_missing_file PROPERTIES
    PASS_REGULAR_EXPRESSION "cannot read file .*does_not_exist\\.motion': .*failed at stage 1")

# Files saved on Windows: UTF-8 byte order mark and CRLF line endings.
add_test(NAME compile_windows_line_endings_and_bom
    COMMAND motionc compile ${CMAKE_CURRENT_SOURCE_DIR}/data/windows_bom_crlf.motion)
set_tests_properties(compile_windows_line_endings_and_bom PROPERTIES
    PASS_REGULAR_EXPRESSION "Compilation succeeded")

# Error-message quality: spelling hints, block comments, size limits.
add_test(NAME error_hint_misspelled_shape
    COMMAND motionc check ${CMAKE_CURRENT_SOURCE_DIR}/data/misspelled_shape.motion)
set_tests_properties(error_hint_misspelled_shape PROPERTIES
    PASS_REGULAR_EXPRESSION "found identifier 'rectngle'\\. Did you mean 'rectangle'\\?")

add_test(NAME error_block_comment
    COMMAND motionc check ${CMAKE_CURRENT_SOURCE_DIR}/data/block_comment.motion)
set_tests_properties(error_block_comment PROPERTIES
    PASS_REGULAR_EXPRESSION "Block comments '/\\* \\*/' are not supported; use '//' comments")

add_test(NAME error_canvas_too_large
    COMMAND motionc check ${CMAKE_CURRENT_SOURCE_DIR}/data/huge_canvas.motion)
set_tests_properties(error_canvas_too_large PROPERTIES
    PASS_REGULAR_EXPRESSION "Canvas width must be at most 8192 pixels \\(found 100000\\)")

# The five command forms required for the final demo.
add_test(NAME cli_compile COMMAND motionc compile ${CMAKE_CURRENT_SOURCE_DIR}/data/one_second.motion)
set_tests_properties(cli_compile PROPERTIES PASS_REGULAR_EXPRESSION "Compilation succeeded")
add_test(NAME cli_preview
    COMMAND motionc preview ${CMAKE_CURRENT_SOURCE_DIR}/data/one_second.motion --auto-close)
set_tests_properties(cli_preview PROPERTIES
    PASS_REGULAR_EXPRESSION "Preview ran" ENVIRONMENT "SDL_VIDEODRIVER=dummy" TIMEOUT 30)
if(MOTIONC_FFMPEG)
    # --format without --output writes next to the source: data/one_second.mp4,
    # so a copy in the build folder is used.
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/data/one_second.motion
                   ${CMAKE_CURRENT_BINARY_DIR}/cli/example.motion COPYONLY)
    add_test(NAME cli_export_format_mp4
        COMMAND motionc export ${CMAKE_CURRENT_BINARY_DIR}/cli/example.motion --format mp4
                --no-progress)
    set_tests_properties(cli_export_format_mp4 PROPERTIES
        PASS_REGULAR_EXPRESSION "Exported 30 frames to .*cli/example\\.mp4")
    add_test(NAME cli_export_format_gif
        COMMAND motionc export ${CMAKE_CURRENT_BINARY_DIR}/cli/example.motion --format gif
                --no-progress)
    set_tests_properties(cli_export_format_gif PROPERTIES
        PASS_REGULAR_EXPRESSION "Exported 30 frames to .*cli/example\\.gif")
    add_test(NAME cli_export_format_and_output
        COMMAND motionc export ${CMAKE_CURRENT_BINARY_DIR}/cli/example.motion --format mp4
                --output ${CMAKE_CURRENT_BINARY_DIR}/cli/result.mp4 --no-progress)
    set_tests_properties(cli_export_format_and_output PROPERTIES
        PASS_REGULAR_EXPRESSION "Exported 30 frames to .*cli/result\\.mp4")
endif()
