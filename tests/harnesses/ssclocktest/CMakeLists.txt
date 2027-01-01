add_executable(ssclocktest main.cpp)

target_link_libraries(ssclocktest PRIVATE
    gs2_devices_secondsight
)

# Keep assert() in Release builds, because the test uses it.
target_compile_options(ssclocktest PRIVATE -UNDEBUG)

add_test(NAME ssclocktest COMMAND ssclocktest)
