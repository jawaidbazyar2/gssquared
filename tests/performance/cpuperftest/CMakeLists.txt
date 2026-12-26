add_executable(cpuperftest
    main.cpp
    cpu_65816_variants.cpp
)

target_link_libraries(cpuperftest PRIVATE
    gs2_mmu
    gs2_cpu
    gs2_cpu_new
    gs2_debugger
    gs2_video_scanner
)

target_compile_definitions(cpuperftest PRIVATE
    CPUPERFTEST_DEFAULT_ROM="${CMAKE_CURRENT_SOURCE_DIR}/payload/cputest-perf.sfc"
)
