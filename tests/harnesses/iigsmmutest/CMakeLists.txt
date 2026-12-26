add_executable(iigsmmutest main.cpp shadow_predicate.cpp shadow_predicate_fn.cpp aux_predicate.cpp aux_predicate_fn.cpp)

target_link_libraries(iigsmmutest PRIVATE
    gs2_paths
    gs2_mmu
    gs2_message_bus
    gs2_util
)