# tests/run_golden.cmake
#
# Runs `motionc <SUBCOMMAND> <INPUT>` and compares its output with a saved
# ("golden") file. Used through CTest; run as:
#   cmake -DEXE=<motionc> -DSUBCOMMAND=<tokens|ast|check> -DINPUT=<file.motion>
#         -DEXPECTED=<golden file> [-DWORKDIR=<dir>] [-DEXPECT_FAILURE=ON]
#         -P run_golden.cmake
#
#   WORKDIR         run in this directory (so INPUT can be a short relative
#                   path and error messages do not contain machine paths)
#   EXPECT_FAILURE  motionc must exit with an error; its error output
#                   (stderr) is compared instead of its normal output

if(NOT DEFINED WORKDIR)
    set(WORKDIR ".")
endif()

execute_process(
    COMMAND "${EXE}" "${SUBCOMMAND}" "${INPUT}"
    WORKING_DIRECTORY "${WORKDIR}"
    OUTPUT_VARIABLE out_text
    ERROR_VARIABLE  err_text
    RESULT_VARIABLE exit_code
)

if(EXPECT_FAILURE)
    if(exit_code EQUAL 0)
        message(FATAL_ERROR "motionc was expected to fail but exited with code 0")
    endif()
    set(actual "${err_text}")
else()
    if(NOT exit_code EQUAL 0)
        message(FATAL_ERROR "motionc exited with code ${exit_code}\n${err_text}")
    endif()
    set(actual "${out_text}")
endif()

file(READ "${EXPECTED}" expected)

# Git on Windows may check files out with CRLF line endings; ignore that.
string(REPLACE "\r\n" "\n" actual   "${actual}")
string(REPLACE "\r\n" "\n" expected "${expected}")

if(NOT actual STREQUAL expected)
    message(FATAL_ERROR
        "Output differs from ${EXPECTED}\n"
        "----- actual -----\n${actual}\n"
        "----- expected -----\n${expected}")
endif()
