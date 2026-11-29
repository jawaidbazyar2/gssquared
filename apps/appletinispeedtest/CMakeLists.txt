add_executable(appletinispeedtest main.cpp)

target_link_libraries(appletinispeedtest PRIVATE gs2_util)

add_test(NAME appletinispeedtest COMMAND appletinispeedtest)
