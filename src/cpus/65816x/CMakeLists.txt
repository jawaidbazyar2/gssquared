# Keep C++20 local to the IIx core. The host includes the C++17 factory only.
add_library(iix_gs2 STATIC cpu.cpp mmu.cpp)
target_compile_features(iix_gs2 PRIVATE cxx_std_20)
target_link_libraries(iix_gs2 PRIVATE gs2_cpu ${GS2_SDL3_TTF})

set(IIX_FETCH_BYTES "1" CACHE STRING "IIx host opcode read size (1, 4 or 8)")
set_property(CACHE IIX_FETCH_BYTES PROPERTY STRINGS 1 4 8)
if(NOT IIX_FETCH_BYTES MATCHES "^(1|4|8)$")
    message(FATAL_ERROR "IIX_FETCH_BYTES must be 1, 4 or 8")
endif()
option(IIX_WIDE_DATA "Combine contiguous IIx RAM reads for words and pointers" ON)
target_compile_definitions(iix_gs2 PRIVATE
    IIX_FETCH_BYTES=${IIX_FETCH_BYTES}
    IIX_WIDE_DATA=$<BOOL:${IIX_WIDE_DATA}>
)
