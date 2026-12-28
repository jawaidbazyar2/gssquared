add_executable(mbaudiotest audio/main.cpp)
target_link_libraries(mbaudiotest PRIVATE gs2_util)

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

add_executable(mbchiptest chips/main.cpp)
target_compile_definitions(mbchiptest PRIVATE SSI263_API=)
target_link_libraries(mbchiptest PRIVATE gs2_devices_mockingboard gs2_util)

add_executable(phasortest phasor/main.cpp)
target_compile_definitions(phasortest PRIVATE SSI263_API=)
target_link_libraries(phasortest PRIVATE gs2_devices_mockingboard gs2_util)
