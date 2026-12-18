# tests/check_export_failure.cmake
#
# Runs an export that must FAIL and checks that
#   - motionc exits with an error,
#   - its message matches EXPECT (a regular expression),
#   - neither the output file nor "<output>.part" is left behind.
#
#   cmake -DEXE=<motionc> -DINPUT=<file.motion> -DOUTPUT=<out.mp4>
#         -DFFMPEG=<ffmpeg to use> -DEXPECT=<regex> -P check_export_failure.cmake

file(REMOVE "${OUTPUT}" "${OUTPUT}.part")

execute_process(
    COMMAND "${EXE}" export "${INPUT}" -o "${OUTPUT}" --ffmpeg "${FFMPEG}" --no-progress
    RESULT_VARIABLE exit_code
    OUTPUT_VARIABLE out_text
    ERROR_VARIABLE  err_text
)
if(exit_code EQUAL 0)
    message(FATAL_ERROR "export should have failed but succeeded\n${out_text}")
endif()
if(NOT err_text MATCHES "${EXPECT}")
    message(FATAL_ERROR "expected an error matching '${EXPECT}', got:\n${err_text}")
endif()
if(EXISTS "${OUTPUT}")
    message(FATAL_ERROR "a failed export left '${OUTPUT}' behind")
endif()
if(EXISTS "${OUTPUT}.part")
    message(FATAL_ERROR "a failed export left '${OUTPUT}.part' behind")
endif()
message(STATUS "OK: failed as expected:\n${err_text}")
