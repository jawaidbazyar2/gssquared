add_executable(sslcdtest main.cpp)
target_link_libraries(sslcdtest PRIVATE gs2_devices_secondsight)
target_compile_options(sslcdtest PRIVATE -UNDEBUG)
add_test(NAME sslcdtest COMMAND sslcdtest
    "${PROJECT_SOURCE_DIR}/assets/roms/cards/secondsight/ROM_BEEF.bin")
