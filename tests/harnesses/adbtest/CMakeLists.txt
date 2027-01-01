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

add_executable(m740decode m740decode.cpp)
target_link_libraries(m740decode PRIVATE gs2_isa)
add_test(NAME m740_decode COMMAND m740decode)
set_tests_properties(m740_decode PROPERTIES LABELS "cpu;accuracy")

find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME m740_adb_listings COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/utils/adb-listings.py" --exe $<TARGET_FILE:adb-disasm>)
    set_tests_properties(m740_adb_listings PROPERTIES LABELS "cpu;accuracy")
endif()

add_executable(m740test m740test.cpp ${CMAKE_SOURCE_DIR}/src/cpus/m740/M5074x.cpp)
target_include_directories(m740test PRIVATE ${CMAKE_SOURCE_DIR}/src/cpus/m740)
add_test(NAME m740_core COMMAND m740test)
add_test(NAME m740_rom01 COMMAND m740test
    ${CMAKE_SOURCE_DIR}/assets/roms/cards/keyglu/rom01-adb-341s0345.bin)
add_test(NAME m740_rom03 COMMAND m740test
    ${CMAKE_SOURCE_DIR}/assets/roms/cards/keyglu/rom03-adb-341s0632-2.bin)

add_executable(adb_firmware firmware.cpp ${CMAKE_SOURCE_DIR}/src/devices/adb/ADB_Bus.cpp ${CMAKE_SOURCE_DIR}/src/cpus/m740/M5074x.cpp)
target_include_directories(adb_firmware PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME adb_firmware_rom01 COMMAND adb_firmware
    ${CMAKE_SOURCE_DIR}/assets/roms/cards/keyglu/rom01-adb-341s0345.bin)
add_test(NAME adb_firmware_rom03 COMMAND adb_firmware
    ${CMAKE_SOURCE_DIR}/assets/roms/cards/keyglu/rom03-adb-341s0632-2.bin)

add_executable(adb_bus bus.cpp ${CMAKE_SOURCE_DIR}/src/devices/adb/ADB_Bus.cpp ${CMAKE_SOURCE_DIR}/src/cpus/m740/M5074x.cpp)
target_include_directories(adb_bus PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME adb_bus_rom01 COMMAND adb_bus
    ${CMAKE_SOURCE_DIR}/assets/roms/cards/keyglu/rom01-adb-341s0345.bin)
add_test(NAME adb_bus_rom03 COMMAND adb_bus
    ${CMAKE_SOURCE_DIR}/assets/roms/cards/keyglu/rom03-adb-341s0632-2.bin)
