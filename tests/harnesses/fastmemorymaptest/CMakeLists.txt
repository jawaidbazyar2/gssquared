add_executable(fastmemorymaptest main.cpp)
target_link_libraries(fastmemorymaptest PRIVATE
    gs2_mmu gs2_cpu gs2_cpu_new gs2_message_bus gs2_util gs2_video_scanner
)
add_test(NAME fastmemorymaptest COMMAND fastmemorymaptest)
set_tests_properties(fastmemorymaptest PROPERTIES LABELS "cpu;mmu;accuracy")
