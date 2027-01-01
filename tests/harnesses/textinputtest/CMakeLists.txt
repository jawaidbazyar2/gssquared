add_executable(textinputtest main.cpp)
target_link_libraries(textinputtest PRIVATE gs2_ui gs2_util)
add_test(NAME textinputtest COMMAND textinputtest)
