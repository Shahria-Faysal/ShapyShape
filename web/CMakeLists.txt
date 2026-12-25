# web/CMakeLists.txt
#
# Builds the browser version with Emscripten:
#   emcmake cmake -S . -B build-web -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-web
# The page is written to build-web/web/ (open index.html).
#
# The same C sources as the desktop program are compiled to WebAssembly:
# the compiler, the runtime, the renderer, plus the GIF encoder and the small
# bridge in motionc_web.c that the page calls.

add_executable(motionc_web motionc_web.c)
target_include_directories(motionc_web PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(motionc_web PRIVATE
    motionc_compiler motionc_renderer motionc_gif motionc_warnings)

set(MOTIONC_WEB_OUT ${CMAKE_BINARY_DIR}/web)
set_target_properties(motionc_web PROPERTIES
    OUTPUT_NAME "motionc"
    SUFFIX ".js"
    RUNTIME_OUTPUT_DIRECTORY ${MOTIONC_WEB_OUT})

# SINGLE_FILE puts the WebAssembly inside motionc.js, so the page also works
# when index.html is opened straight from the disk (no web server needed).
set(MC_EXPORTS
    "_mc_compile,_mc_text,_mc_width,_mc_height,_mc_fps,_mc_duration,_mc_background,\
_mc_render,_mc_gif_begin,_mc_gif_add,_mc_gif_finish,_mc_gif_size,_mc_gif_fps,\
_mc_gif_free,_malloc,_free")
target_link_options(motionc_web PRIVATE
    -sSINGLE_FILE=1
    -sMODULARIZE=1
    -sEXPORT_NAME=createMotionC
    -sALLOW_MEMORY_GROWTH=1
    -sENVIRONMENT=web,node
    "-sEXPORTED_FUNCTIONS=[${MC_EXPORTS}]"
    "-sEXPORTED_RUNTIME_METHODS=[UTF8ToString,stringToUTF8,lengthBytesUTF8,HEAPU8]")

# Copy the page next to motionc.js and turn the example programs into
# examples.js (a browser page opened from disk cannot read other files).
# This is its own target with real dependencies, so editing index.html,
# style.css, app.js or an example is enough to update the page on rebuild.
set(MC_PAGE_FILES index.html style.css app.js)
file(GLOB MC_EXAMPLE_FILES CONFIGURE_DEPENDS
     ${PROJECT_SOURCE_DIR}/examples/*.motion ${PROJECT_SOURCE_DIR}/examples/errors/*.motion)

set(MC_PAGE_OUTPUTS "")
foreach(page_file IN LISTS MC_PAGE_FILES)
    add_custom_command(
        OUTPUT  ${MOTIONC_WEB_OUT}/${page_file}
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/${page_file}
                                         ${MOTIONC_WEB_OUT}/${page_file}
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${page_file}
        VERBATIM)
    list(APPEND MC_PAGE_OUTPUTS ${MOTIONC_WEB_OUT}/${page_file})
endforeach()

add_custom_command(
    OUTPUT  ${MOTIONC_WEB_OUT}/examples.js
    COMMAND ${CMAKE_COMMAND}
            -DEXAMPLES_DIR=${PROJECT_SOURCE_DIR}/examples
            -DOUTPUT=${MOTIONC_WEB_OUT}/examples.js
            -P ${CMAKE_CURRENT_SOURCE_DIR}/embed_examples.cmake
    DEPENDS ${MC_EXAMPLE_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/embed_examples.cmake
    VERBATIM)
list(APPEND MC_PAGE_OUTPUTS ${MOTIONC_WEB_OUT}/examples.js)

add_custom_target(motionc_web_page ALL DEPENDS ${MC_PAGE_OUTPUTS})

# `cmake --build build-web --target web_dist` copies the finished page into
# web/dist/, the prebuilt copy kept in the repository. People who only want
# to USE the web version open web/dist/index.html and need no Emscripten;
# GitHub Pages publishes the same folder.
add_custom_target(web_dist
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_SOURCE_DIR}/dist
    COMMAND ${CMAKE_COMMAND} -E copy ${MOTIONC_WEB_OUT}/motionc.js ${MC_PAGE_OUTPUTS}
                                     ${CMAKE_CURRENT_SOURCE_DIR}/dist
    DEPENDS motionc_web motionc_web_page
    COMMENT "Updating web/dist/"
    VERBATIM)
