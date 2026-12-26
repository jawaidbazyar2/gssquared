add_executable(systemconfigtest main.cpp)
add_dependencies(systemconfigtest assemble_resources)

target_link_libraries(systemconfigtest PRIVATE
    gs2_systemconfig
)

add_test(NAME systemconfigtest COMMAND systemconfigtest --self-test)

add_executable(dialogpathstest dialog_paths.cpp)
target_link_libraries(dialogpathstest PRIVATE gs2_paths ${GS2_SDL3})
add_test(NAME dialogpathstest COMMAND dialogpathstest)

add_executable(mountselectiontest mount_selection.cpp)
target_link_libraries(mountselectiontest PRIVATE gs2_util gs2_paths)
add_test(NAME mountselectiontest COMMAND mountselectiontest)

add_executable(vocinputtest voc_input.cpp)
target_link_libraries(vocinputtest PRIVATE gs2_ui gs2_util gs2_paths)
add_test(NAME vocinputtest COMMAND vocinputtest)
