# tests/check_bmp.cmake
#
# Runs `motionc preview <INPUT> --save <OUTPUT>` and checks the BMP file it
# writes: it must exist, start with the "BM" signature, and have exactly the
# size of an uncompressed 24-bit WIDTH x HEIGHT bitmap.
#   cmake -DEXE=<motionc> -DINPUT=<file.motion> -DOUTPUT=<out.bmp>
#         -DWIDTH=<px> -DHEIGHT=<px> -P check_bmp.cmake

file(REMOVE "${OUTPUT}")

execute_process(
    COMMAND "${EXE}" preview "${INPUT}" --save "${OUTPUT}"
    RESULT_VARIABLE exit_code
    ERROR_VARIABLE  err_text
)
if(NOT exit_code EQUAL 0)
    message(FATAL_ERROR "motionc exited with code ${exit_code}\n${err_text}")
endif()
if(NOT EXISTS "${OUTPUT}")
    message(FATAL_ERROR "motionc did not create ${OUTPUT}")
endif()

file(READ "${OUTPUT}" signature LIMIT 2 HEX)
if(NOT signature STREQUAL "424d")
    message(FATAL_ERROR "${OUTPUT} does not start with the BMP signature 'BM'")
endif()

# 54 bytes of headers + rows of 3-byte pixels, each row padded to 4 bytes.
math(EXPR row_bytes "((${WIDTH} * 3 + 3) / 4) * 4")
math(EXPR expected_size "54 + ${row_bytes} * ${HEIGHT}")
file(SIZE "${OUTPUT}" actual_size)
if(NOT actual_size EQUAL expected_size)
    message(FATAL_ERROR "${OUTPUT} has ${actual_size} bytes, expected ${expected_size}")
endif()
