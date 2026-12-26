if(APPLE)
    #add_executable(adbtest main.cpp menu.mm)
    add_executable(adbtest main.cpp menu.mm ${CMAKE_SOURCE_DIR}/src/debug.cpp)


    target_link_libraries(adbtest PRIVATE
        gs2_util
        gs2_systemconfig
        SDL3::SDL3-shared
        gs2_headers
        "-framework Cocoa"
    )
endif()

add_executable(adb_layouts layouts.cpp)
add_test(NAME adb_layouts COMMAND adb_layouts)
