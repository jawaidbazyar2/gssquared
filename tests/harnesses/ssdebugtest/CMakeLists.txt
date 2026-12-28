# The debugger check uses the production card and Monitor. CTest supplies the
# distributed original firmware.
add_executable(ssdebugtest main.cpp)
target_link_libraries(ssdebugtest PRIVATE gs2_devices_secondsight gs2_debugger gs2_mmu gs2_util)
target_compile_options(ssdebugtest PRIVATE -UNDEBUG)
add_test(NAME ssdebugtest COMMAND ssdebugtest
    "${PROJECT_SOURCE_DIR}/assets/roms/cards/secondsight/ROM_BEEF.bin")
