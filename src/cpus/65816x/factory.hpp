#pragma once

#include <cpus/cpu_traits.hpp>
#include <memory>

// The ordinary GS2 integration needs only this C++17 header. Include
// cpu816.hpp for native control registers or a custom physical memory map.
namespace iix::gs2 {
[[nodiscard]] std::unique_ptr<BaseCPU> create65816X(NClock *clock);
}
