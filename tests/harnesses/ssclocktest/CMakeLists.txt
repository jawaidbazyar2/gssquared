# Build the Second Sight clock/bus contract check from main.cpp and the production
# card library.
# CTest invokes it; assertions determine success.
add_executable(ssclocktest main.cpp)

target_link_libraries(ssclocktest PRIVATE
    gs2_devices_secondsight
)

# Assertions are the test result, including in Release builds.
target_compile_options(ssclocktest PRIVATE -UNDEBUG)

add_test(NAME ssclocktest COMMAND ssclocktest)
