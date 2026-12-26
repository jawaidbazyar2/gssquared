# Document-derived Oak/IBM VGA regression checks use the production card.
add_executable(ssoaktest main.cpp)
target_link_libraries(ssoaktest PRIVATE gs2_devices_secondsight)
target_compile_options(ssoaktest PRIVATE -UNDEBUG)
add_test(NAME ssoaktest COMMAND ssoaktest)
