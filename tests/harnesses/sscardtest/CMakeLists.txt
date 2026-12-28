add_executable(sscardtest main.cpp)

target_link_libraries(sscardtest PRIVATE
    gs2_devices_secondsight
)

# Keep assert() in Release builds, because the test uses it.
target_compile_options(sscardtest PRIVATE -UNDEBUG)

add_test(NAME sscardtest COMMAND sscardtest)
