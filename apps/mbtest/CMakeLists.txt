add_executable(w6522 w6522.cpp)
add_executable(ssi263
    ssi263.cpp
    ../../src/devices/mockingboard/SSI263.cpp
)
target_link_libraries(ssi263 PRIVATE gs2_util)
add_executable(phasor phasor.cpp)
add_executable(ay_envelope ay_envelope.cpp)
# This regression exercises a header-only state machine and intentionally has
# no SDL dependency, so it remains runnable in a headless toolchain shell.
set_property(TARGET ay_envelope PROPERTY LINK_LIBRARIES "")
target_include_directories(ay_envelope PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/vendored/SDL/include
    ${PROJECT_BINARY_DIR}/generated
    ${CMAKE_BINARY_DIR}/cfg
)
add_test(NAME ssi263 COMMAND ssi263)
add_test(NAME phasor COMMAND phasor)
add_test(NAME ay_envelope COMMAND ay_envelope)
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
