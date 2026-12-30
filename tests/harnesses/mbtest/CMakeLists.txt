add_executable(w6522 w6522.cpp)
#add_executable(t6522b t6522b.cpp)
add_executable(n6522 n6522.cpp)

target_link_libraries(n6522 PRIVATE
    gs2_cpu    
    gs2_cpu_new
    gs2_trace
    gs2_util
)

target_link_libraries(w6522 PRIVATE
    gs2_cpu    
    gs2_cpu_new
    gs2_trace
    gs2_util
)

foreach(test IN ITEMS ssi263 phasor)
    add_executable(${test} ${test}.cpp)
    target_link_libraries(${test} PRIVATE gs2_devices_mockingboard gs2_util)
    add_test(NAME ${test} COMMAND ${test})
endforeach()
