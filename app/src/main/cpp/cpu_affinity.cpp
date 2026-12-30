#include "cpu_affinity.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sched.h>
#include <sstream>
#include <unistd.h>

namespace ps2 {

CpuTopology detect_cpu_topology() {
    CpuTopology topo;
    long n = sysconf(_SC_NPROCESSORS_CONF);
    topo.total_cores = (n > 0 && n <= 64) ? static_cast<int>(n) : 1;

    std::vector<int> freqs(static_cast<std::size_t>(topo.total_cores), 0);
    int max_f = 0;

    for (int cpu = 0; cpu < topo.total_cores; ++cpu) {
        char path[128];
        std::snprintf(
            path, sizeof(path),
            "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", cpu
        );
        std::ifstream ifs(path);
        int freq = 0;
        if (ifs >> freq) {
            freqs[static_cast<std::size_t>(cpu)] = freq;
            if (freq > max_f) max_f = freq;
        }
    }

    topo.max_freq_khz = max_f;
    if (max_f > 0) {
        // Any core running at >= 85% of max SoC clock is treated as a big/prime performance core
        // (e.g. Cortex-A75/A76/A78/A715/A720/X-series vs Cortex-A55/A510/A520).
        int threshold = static_cast<int>(static_cast<long long>(max_f) * 85 / 100);
        for (int cpu = 0; cpu < topo.total_cores; ++cpu) {
            if (freqs[static_cast<std::size_t>(cpu)] >= threshold) {
                topo.big_core_ids.push_back(cpu);
            }
        }
    }

    if (topo.big_core_ids.empty()) {
        for (int cpu = 0; cpu < topo.total_cores; ++cpu) {
            topo.big_core_ids.push_back(cpu);
        }
    }
    return topo;
}

bool pin_current_thread_to_big_cores(const CpuTopology& topo, bool enable) {
    cpu_set_t set;
    CPU_ZERO(&set);

    if (enable && !topo.big_core_ids.empty()) {
        for (int id : topo.big_core_ids) {
            if (id >= 0 && id < CPU_SETSIZE) {
                CPU_SET(id, &set);
            }
        }
    } else {
        for (int id = 0; id < topo.total_cores && id < CPU_SETSIZE; ++id) {
            CPU_SET(id, &set);
        }
    }
    return sched_setaffinity(0, sizeof(set), &set) == 0;
}

std::string format_topology_summary(const CpuTopology& topo, bool pinned) {
    std::ostringstream oss;
    oss << topo.total_cores << " núcleos (Big: ";
    for (std::size_t i = 0; i < topo.big_core_ids.size(); ++i) {
        if (i > 0) oss << ",";
        oss << "CPU" << topo.big_core_ids[i];
    }
    oss << ")";
    if (topo.max_freq_khz > 0) {
        oss << " @ " << (topo.max_freq_khz / 1000) << " MHz";
    }
    oss << (pinned ? " [PINNED]" : " [AUTO]");
    return oss.str();
}

} // namespace ps2
