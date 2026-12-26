add_executable(cpu816test main.cpp)

target_link_libraries(cpu816test PRIVATE
    gs2_mmu
    gs2_cpu
    gs2_cpu_new
    gs2_debugger
    gs2_video_scanner
)

target_compile_definitions(cpu816test PRIVATE
    CPU_TEST_DIR="${CMAKE_SOURCE_DIR}/tests/external/snes-tests"
)
add_test(NAME cpu_65816_full COMMAND cpu816test)
set_tests_properties(cpu_65816_full PROPERTIES LABELS "cpu;accuracy" TIMEOUT 120)
