#pragma once

#include <string>
#include <vector>

namespace ps2 {

struct CpuTopology {
    int total_cores = 1;
    int max_freq_khz = 0;
    std::vector<int> big_core_ids;
};

// Inspects /sys/devices/system/cpu/cpu*/cpufreq/cpuinfo_max_freq to find
// performance (big/prime) cores on heterogeneous ARM64 Android SoCs
// (Helio G81+, Dimensity 7000+, Exynos 1300+, Snapdragon 6+).
CpuTopology detect_cpu_topology();

// Pins the calling thread to detected big/performance cores (or resets to all cores).
bool pin_current_thread_to_big_cores(const CpuTopology& topo, bool enable);

std::string format_topology_summary(const CpuTopology& topo, bool pinned);

} // namespace ps2
