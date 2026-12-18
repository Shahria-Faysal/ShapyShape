# tests/check_export.cmake
#
# Runs a real export and checks the video file with ffprobe:
#   - motionc exits with 0 and the output file exists,
#   - no "<output>.part" temporary file is left behind,
#   - codec, width, height and the number of frames are as expected.
#
#   cmake -DEXE=<motionc> -DINPUT=<file.motion> -DOUTPUT=<out.mp4|out.gif>
#         -DFFMPEG=<ffmpeg> -DFFPROBE=<ffprobe>
#         -DCODEC=h264 -DWIDTH=800 -DHEIGHT=600 -DFRAMES=300
#         -P check_export.cmake

file(REMOVE "${OUTPUT}" "${OUTPUT}.part")

execute_process(
    COMMAND "${EXE}" export "${INPUT}" -o "${OUTPUT}" --ffmpeg "${FFMPEG}" --no-progress
    RESULT_VARIABLE exit_code
    OUTPUT_VARIABLE out_text
    ERROR_VARIABLE  err_text
)
if(NOT exit_code EQUAL 0)
    message(FATAL_ERROR "export failed (${exit_code})\n${out_text}\n${err_text}")
endif()
if(NOT EXISTS "${OUTPUT}")
    message(FATAL_ERROR "export reported success but '${OUTPUT}' does not exist")
endif()
if(EXISTS "${OUTPUT}.part")
    message(FATAL_ERROR "the temporary file '${OUTPUT}.part' was not cleaned up")
endif()
if(NOT out_text MATCHES "Exported ${FRAMES} frames")
    message(FATAL_ERROR "expected 'Exported ${FRAMES} frames', got:\n${out_text}")
endif()

# -count_frames decodes the whole file and counts the frames really stored.
execute_process(
    COMMAND "${FFPROBE}" -v error -select_streams v:0 -count_frames
            -show_entries stream=codec_name,width,height,nb_read_frames
            -of default=noprint_wrappers=1 "${OUTPUT}"
    RESULT_VARIABLE probe_code
    OUTPUT_VARIABLE info
    ERROR_VARIABLE  probe_err
)
if(NOT probe_code EQUAL 0)
    message(FATAL_ERROR "ffprobe cannot read '${OUTPUT}':\n${probe_err}")
endif()

function(expect key value)
    if(NOT info MATCHES "${key}=${value}\n")
        message(FATAL_ERROR "expected ${key}=${value}, ffprobe says:\n${info}")
    endif()
endfunction()

expect(codec_name     "${CODEC}")
expect(width          "${WIDTH}")
expect(height         "${HEIGHT}")
expect(nb_read_frames "${FRAMES}")
message(STATUS "OK: ${OUTPUT}\n${info}")
