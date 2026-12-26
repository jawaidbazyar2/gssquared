add_executable(cputest main.cpp)

target_link_libraries(cputest PRIVATE
    gs2_mmu
    gs2_cpu
    gs2_cpu_new
    gs2_debugger
    gs2_video_scanner
)

target_compile_definitions(cputest PRIVATE
    CPU_TEST_DIR="${CMAKE_SOURCE_DIR}/tests/external/klaus"
)
add_test(NAME cpu_6502_functional COMMAND cputest 6502 test6502)
add_test(NAME cpu_65c02_extended COMMAND cputest 65c02 test65c02)
add_test(NAME cpu_6502_decimal COMMAND cputest 6502 testdecimal)
set_tests_properties(cpu_6502_functional cpu_65c02_extended cpu_6502_decimal
    PROPERTIES LABELS "cpu;accuracy" TIMEOUT 120)
