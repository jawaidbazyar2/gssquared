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

# Second Sight: the card, its debugger views, its clock and its video chips.
add_subdirectory(harnesses/sscardtest)
add_subdirectory(harnesses/ssdebugtest)
add_subdirectory(harnesses/ssclocktest)
add_subdirectory(harnesses/ssoaktest)
# Monitors with the modes of the original card firmware.
add_subdirectory(harnesses/ssgeometrytest)
add_subdirectory(harnesses/sslcdtest)
