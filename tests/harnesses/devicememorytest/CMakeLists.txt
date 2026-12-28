add_executable(devicememorytest main.cpp)

target_link_libraries(devicememorytest PRIVATE
    gs2_mmu
    gs2_debugger
    gs2_util
)

add_test(NAME devicememorytest COMMAND devicememorytest)
