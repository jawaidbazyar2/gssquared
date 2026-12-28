add_executable(cardmonitortest main.cpp)
target_link_libraries(cardmonitortest PRIVATE gs2_card_monitor)
target_compile_options(cardmonitortest PRIVATE -UNDEBUG)
add_test(NAME cardmonitortest COMMAND cardmonitortest)
