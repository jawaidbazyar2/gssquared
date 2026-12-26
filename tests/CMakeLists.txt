# Native targets only. Keep the original binary names for scripts and IDE launches.
# iiemmu2test uses the oracle and golden data in the retired iiemmutest directory.
# speaker needs a standalone computer interface before it can build again.
add_subdirectory(harnesses/adbtest)
add_subdirectory(harnesses/cpu816test)
add_subdirectory(harnesses/cputest)
add_subdirectory(harnesses/cycletest)
add_subdirectory(harnesses/doc)
add_subdirectory(harnesses/gs2packtest)
add_subdirectory(harnesses/iiemmu2test)
add_subdirectory(harnesses/iigsmmutest)
add_subdirectory(harnesses/mbtest)
add_subdirectory(harnesses/mmutest)
add_subdirectory(harnesses/montest)
add_subdirectory(harnesses/mousebugtest)
add_subdirectory(harnesses/osktest)
add_subdirectory(harnesses/rtctest)
add_subdirectory(harnesses/ssgputexttest)
add_subdirectory(harnesses/ssppu)
add_subdirectory(harnesses/systemconfigtest)
add_subdirectory(harnesses/uartbaudtest)
add_subdirectory(harnesses/vsgtest)
add_subdirectory(performance/cpuperftest)

# The exact half-clock test fixtures build the CPU with GS2_SS_TESTING, which
# adds test-only stepping and replay state. Keep that class layout out of
# the production library.
set(SS_DIR ${PROJECT_SOURCE_DIR}/src/devices/secondsight)
add_library(gs2_devices_secondsight_test
    ${SS_DIR}/ss_card.cpp
    ${SS_DIR}/z180/Z180.cpp
    ${SS_DIR}/z180/Z180ASCI.cpp
    ${SS_DIR}/z180/Z180CSIO.cpp)
target_compile_definitions(gs2_devices_secondsight_test PUBLIC GS2_SS_TESTING)
target_link_libraries(gs2_devices_secondsight_test PUBLIC gs2_devices_secondsight)
# Second Sight reset and clock contracts.
add_subdirectory(harnesses/sscardtest)
add_subdirectory(harnesses/ssclocktest)
add_subdirectory(harnesses/ssoaktest)
# CRT presentation from the original card firmware's mode timings.
add_subdirectory(harnesses/ssgeometrytest)
# The VGA LCD monitor's mode choice and Auto.
add_subdirectory(harnesses/sslcdtest)
