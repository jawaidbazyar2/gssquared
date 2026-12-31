add_executable(isa65test main.cpp)
target_link_libraries(isa65test PRIVATE gs2_isa)
add_test(NAME cpu_65xx_instruction_sets COMMAND isa65test)
set_tests_properties(cpu_65xx_instruction_sets PROPERTIES LABELS "cpu;accuracy")

add_executable(isa65consumers consumers.cpp)
target_link_libraries(isa65consumers PRIVATE gs2_mmu gs2_debugger gs2_util)
add_test(NAME cpu_65xx_disassembly_consumers COMMAND isa65consumers)
set_tests_properties(cpu_65xx_disassembly_consumers PROPERTIES LABELS "cpu;accuracy")

add_executable(isa65decode decode.cpp)
target_link_libraries(isa65decode PRIVATE gs2_isa)
add_test(NAME cpu_65xx_decode COMMAND isa65decode)
set_tests_properties(cpu_65xx_decode PROPERTIES LABELS "cpu;accuracy")
