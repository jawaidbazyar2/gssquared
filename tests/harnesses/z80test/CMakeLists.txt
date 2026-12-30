add_executable(z80test main.cpp)

target_link_libraries(z80test PRIVATE
    gs2_cpu_z180
)

add_test(NAME z80test COMMAND z80test)
