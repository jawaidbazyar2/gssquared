add_executable(slotbustest main.cpp)

target_link_libraries(slotbustest PRIVATE
    gs2_paths
    gs2_mmu
    gs2_cpu
    gs2_cpu_new
    gs2_message_bus
    gs2_util
)

add_test(NAME slotbustest COMMAND slotbustest)
