add_executable(clipboardtest main.cpp)
target_include_directories(clipboardtest PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME clipboardtest COMMAND clipboardtest)
