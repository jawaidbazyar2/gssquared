add_executable(softcardtest main.cpp)

target_link_libraries(softcardtest PRIVATE
    gs2_devices_softcard
    gs2_cpu
    gs2_cpu_new
    gs2_mmu
    gs2_paths
    gs2_message_bus
    gs2_util
)

add_test(NAME softcardtest COMMAND softcardtest)
