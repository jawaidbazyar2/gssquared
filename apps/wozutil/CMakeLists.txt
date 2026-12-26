add_executable(wozutil main.cpp)

target_link_libraries(wozutil PRIVATE
    gs2_devices_floppy_woz
    #gs2_devices_diskii_fmt
    gs2_util
)

add_executable(wozflux_test flux_test.cpp)
target_link_libraries(wozflux_test PRIVATE gs2_devices_floppy_woz)
add_test(NAME wozflux COMMAND wozflux_test)

add_executable(woznib_test nib_test.cpp)
target_link_libraries(woznib_test PRIVATE gs2_devices_floppy_woz)
add_test(NAME woznib COMMAND woznib_test)
