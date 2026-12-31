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

if(GS2_ENABLE_IIX)
    target_link_libraries(cpu816test PRIVATE iix_gs2)
    target_compile_definitions(cpu816test PRIVATE GS2_ENABLE_IIX=1)
    add_test(NAME cpu_65816x_full COMMAND cpu816test 65816x)

    add_executable(cpu816xtest iix.cpp)
    target_link_libraries(cpu816xtest PRIVATE iix_gs2 gs2_mmu gs2_debugger gs2_video_scanner)
    add_test(NAME cpu_65816x_mmu_moves COMMAND cpu816xtest)
    set_tests_properties(cpu_65816x_full cpu_65816x_mmu_moves PROPERTIES LABELS "cpu;accuracy" TIMEOUT 120)
endif()
