add_executable(osktest main.cpp input.cpp window.cpp pointer.cpp ${CMAKE_SOURCE_DIR}/src/debug.cpp)
target_link_libraries(osktest PRIVATE gs2_osk gs2_util gs2_systemconfig gs2_message_bus gs2_event_dispatcher)
add_dependencies(osktest assemble_resources)

add_test(NAME osktest COMMAND osktest --self-test)
add_test(NAME osk_window COMMAND osktest --window-test)
set_tests_properties(osk_window PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_RENDER_DRIVER=software")
