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

add_executable(isa65speculation speculation.cpp)
target_link_libraries(isa65speculation PRIVATE gs2_isa)
add_test(NAME cpu_65xx_speculation COMMAND isa65speculation)
set_tests_properties(cpu_65xx_speculation PROPERTIES LABELS "cpu;accuracy")

add_executable(isa65interrupt interrupt_rom.cpp)
target_link_libraries(isa65interrupt PRIVATE gs2_mmu gs2_debugger gs2_message_bus gs2_util gs2_cpu_new gs2_video_scanner)
add_test(NAME cpu_65816_interrupt_listing COMMAND isa65interrupt)
set_tests_properties(cpu_65816_interrupt_listing PROPERTIES
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" LABELS "cpu;accuracy")

add_executable(isa65format format.cpp)
target_link_libraries(isa65format PRIVATE gs2_trace)
add_test(NAME cpu_65xx_trace_format COMMAND isa65format)
set_tests_properties(cpu_65xx_trace_format PROPERTIES LABELS "cpu;accuracy")

add_executable(isa65ring trace_buffer.cpp)
target_link_libraries(isa65ring PRIVATE gs2_trace)
add_test(NAME cpu_trace_buffer COMMAND isa65ring "${CMAKE_CURRENT_BINARY_DIR}/wrapped-trace.bin")
set_tests_properties(cpu_trace_buffer PROPERTIES LABELS "cpu;accuracy")
