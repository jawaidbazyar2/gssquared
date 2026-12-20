# Keep the shipped ROM and the stock BazFast build unchanged.
if(NOT UNIX OR EMSCRIPTEN)
    message(FATAL_ERROR "The P8 host prototype currently requires native POSIX file I/O")
endif()
find_program(MERLIN32 Merlin32 HINTS "$ENV{HOME}/src/Merlin32_v1.1/MacOs" "$ENV{HOME}/src/Merlin32_v1.1/Linux")
if(MERLIN32)
    add_custom_command(OUTPUT wrapper.inc
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/wrapper.a65 wrapper.a65
        COMMAND ${MERLIN32} -V . wrapper.a65
        COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/wrapper.a65 ${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake VERBATIM)
    add_custom_target(p8_wrapper DEPENDS wrapper.inc)
    add_dependencies(gs2_devices_hostfst p8_wrapper)
else()
    # Release builders can use the assembled copy without installing Merlin32.
    configure_file(wrapper_bytes.inc wrapper.inc COPYONLY)
endif()
target_include_directories(gs2_devices_hostfst PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_sources(gs2_devices_hostfst PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/p8host.cpp)
