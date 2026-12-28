# Native targets only. Keep the original binary names for scripts and IDE launches.
# iiemmu2test uses the oracle and golden data in the retired iiemmutest directory.
# speaker needs a standalone computer interface before it can build again.
add_subdirectory(harnesses/adbtest)
add_subdirectory(harnesses/cardmonitortest)
add_subdirectory(harnesses/cpu816test)
add_subdirectory(harnesses/cputest)
add_subdirectory(harnesses/cycletest)
add_subdirectory(harnesses/devicememorytest)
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
add_subdirectory(harnesses/slotbustest)
add_subdirectory(harnesses/ssgputexttest)
add_subdirectory(harnesses/ssppu)
add_subdirectory(harnesses/systemconfigtest)
add_subdirectory(harnesses/uartbaudtest)
add_subdirectory(harnesses/vsgtest)
add_subdirectory(harnesses/z80test)
add_subdirectory(performance/cpuperftest)

# Second Sight reset and clock contracts.
add_subdirectory(harnesses/sscardtest)
add_subdirectory(harnesses/ssdebugtest)
add_subdirectory(harnesses/ssclocktest)
add_subdirectory(harnesses/ssoaktest)
# CRT presentation from the original card firmware's mode timings.
add_subdirectory(harnesses/ssgeometrytest)
# The VGA LCD monitor's mode choice and Auto.
add_subdirectory(harnesses/sslcdtest)
