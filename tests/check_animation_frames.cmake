# tests/check_animation_frames.cmake
#
# Saves frames of an animated program at different times with
#   motionc preview <INPUT> --save <file> --time <t>
# and checks that
#   - frames at different times are different pictures (the scene animates),
#   - asking for the same time twice gives byte-identical pictures,
#   - the frame at the very start and at a time past the end are different
#     (the end state is not the start state).
#   cmake -DEXE=<motionc> -DINPUT=<file.motion> -DOUTDIR=<dir> -P check_animation_frames.cmake

function(save_frame time name)
    execute_process(
        COMMAND "${EXE}" preview "${INPUT}" --save "${OUTDIR}/${name}.bmp" --time ${time}
        RESULT_VARIABLE exit_code
        ERROR_VARIABLE  err_text
        OUTPUT_QUIET
    )
    if(NOT exit_code EQUAL 0)
        message(FATAL_ERROR "saving the frame at t=${time} failed (${exit_code})\n${err_text}")
    endif()
    file(SHA256 "${OUTDIR}/${name}.bmp" hash)
    set(${name}_hash "${hash}" PARENT_SCOPE)
endfunction()

save_frame(0   frame_t0)
save_frame(1   frame_t1)
save_frame(1   frame_t1_again)
save_frame(2.5 frame_t2_5)
save_frame(99  frame_after_end)

if(frame_t0_hash STREQUAL frame_t1_hash)
    message(FATAL_ERROR "frames at t=0 and t=1 are identical: nothing moves")
endif()
if(frame_t1_hash STREQUAL frame_t2_5_hash)
    message(FATAL_ERROR "frames at t=1 and t=2.5 are identical: nothing moves")
endif()
if(NOT frame_t1_hash STREQUAL frame_t1_again_hash)
    message(FATAL_ERROR "the frame at t=1 is not reproducible")
endif()
if(frame_t0_hash STREQUAL frame_after_end_hash)
    message(FATAL_ERROR "the frame after the end equals the first frame")
endif()
