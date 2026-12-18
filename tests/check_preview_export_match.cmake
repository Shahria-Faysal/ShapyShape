# tests/check_preview_export_match.cmake
#
# The preview and the exported video must show the same animation.
#
# For each time T in TIMES:
#   1. preview:  motionc preview <INPUT> --save preview_T.bmp --time T
#   2. export:   take frame number round(T * fps) out of the MP4/GIF
#   3. compare the two pictures with FFmpeg's PSNR filter (peak
#      signal-to-noise ratio, in dB: higher = more alike; identical = inf).
#
# MP4 (H.264) and GIF (256 colors) are lossy, so the pictures cannot be
# byte-identical; at least MIN_PSNR dB means "the same picture". As a control,
# the exported frame is also compared with the preview at a DIFFERENT time,
# which must score much lower; this proves the test can tell frames apart.
#
#   cmake -DEXE=<motionc> -DINPUT=<file.motion> -DFORMAT=mp4|gif -DFPS=<export fps>
#         -DTIMES="0;1.5" -DOTHER_TIME=<s> -DMIN_PSNR=30
#         -DFFMPEG=<ffmpeg> -DOUTDIR=<dir> -P check_preview_export_match.cmake

set(video "${OUTDIR}/match.${FORMAT}")
file(REMOVE "${video}")

execute_process(
    COMMAND "${EXE}" export "${INPUT}" --format ${FORMAT} --output "${video}"
            --ffmpeg "${FFMPEG}" --no-progress
    RESULT_VARIABLE code OUTPUT_QUIET ERROR_VARIABLE err)
if(NOT code EQUAL 0)
    message(FATAL_ERROR "export failed:\n${err}")
endif()

function(preview_frame time out)
    execute_process(
        COMMAND "${EXE}" preview "${INPUT}" --save "${out}" --time ${time}
        RESULT_VARIABLE code OUTPUT_QUIET ERROR_VARIABLE err)
    if(NOT code EQUAL 0)
        message(FATAL_ERROR "preview --save failed at t=${time}:\n${err}")
    endif()
endfunction()

function(video_frame index out)
    # select=eq(n\,K) keeps only frame number K (the comma must be escaped
    # for FFmpeg's filter syntax).
    execute_process(
        COMMAND "${FFMPEG}" -v error -y -i "${video}" -vf "select=eq(n\\,${index})"
                -frames:v 1 "${out}"
        RESULT_VARIABLE code ERROR_VARIABLE err)
    if(NOT code EQUAL 0 OR NOT EXISTS "${out}")
        message(FATAL_ERROR "cannot extract frame ${index}:\n${err}")
    endif()
endfunction()

function(psnr a b result)
    execute_process(
        COMMAND "${FFMPEG}" -hide_banner -i "${a}" -i "${b}" -lavfi "[0][1]psnr" -f null -
        RESULT_VARIABLE code ERROR_VARIABLE log OUTPUT_QUIET)
    if(log MATCHES "average:inf")
        set(${result} 999 PARENT_SCOPE)
    elseif(log MATCHES "average:([0-9.]+)")
        set(${result} ${CMAKE_MATCH_1} PARENT_SCOPE)
    else()
        message(FATAL_ERROR "cannot compare ${a} and ${b}:\n${log}")
    endif()
endfunction()

preview_frame(${OTHER_TIME} "${OUTDIR}/match_other.bmp")

foreach(t IN LISTS TIMES)
    # Frame index = round(t * fps), computed with CMake's integer math on
    # milliseconds so that 1.5 s works too.
    string(REGEX REPLACE "^([0-9]+)$" "\\1.0" tf "${t}")
    string(REGEX MATCH "^([0-9]+)\\.([0-9]*)" _ "${tf}")
    set(whole "${CMAKE_MATCH_1}")
    string(SUBSTRING "${CMAKE_MATCH_2}000" 0 3 frac)
    math(EXPR ms "${whole} * 1000 + ${frac}")
    math(EXPR index "(${ms} * ${FPS} + 500) / 1000")

    preview_frame(${t} "${OUTDIR}/match_preview_${t}.bmp")
    video_frame(${index} "${OUTDIR}/match_video_${t}.bmp")

    psnr("${OUTDIR}/match_video_${t}.bmp" "${OUTDIR}/match_preview_${t}.bmp" same)
    psnr("${OUTDIR}/match_video_${t}.bmp" "${OUTDIR}/match_other.bmp" other)
    message(STATUS "t=${t}s (frame ${index}): preview vs ${FORMAT} = ${same} dB, "
                   "vs preview at t=${OTHER_TIME}s = ${other} dB")

    if(same LESS ${MIN_PSNR})
        message(FATAL_ERROR "frame ${index} of the ${FORMAT} does not match the preview at "
                            "t=${t}s (${same} dB < ${MIN_PSNR} dB)")
    endif()
    if(other GREATER_EQUAL same)
        message(FATAL_ERROR "control failed: a different time matches as well (${other} dB)")
    endif()
    if(NOT other LESS 25)
        message(FATAL_ERROR "control failed: the frame at t=${OTHER_TIME}s is too similar "
                            "(${other} dB); the test cannot tell frames apart")
    endif()
endforeach()
