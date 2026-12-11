#include "cpu_cores.h"

#ifdef _WIN32
#include <windows.h>
#endif

#include <cstring>

namespace xrpo {

bool CpuCoreSampler::sample(uint64_t nowMs, float* loads, int& count, uint64_t periodMs) {
    count = 0;
    if (m_unavailable) return false;
    if (!m_hasPrevious || nowMs - m_lastMs >= periodMs) {
        CpuCoreTimes now[kMaxCpuCores];
        int n = 0;
        if (!read(now, n) || n <= 0) {
            m_unavailable = true;  // pas de nouvel essai : le relevé ne marchera pas mieux ensuite
            return false;
        }
        if (m_hasPrevious && n == m_count) {
            CpuCoreLoads(m_previous, now, n, m_loads);
            m_hasLoads = true;
        }
        std::memcpy(m_previous, now, sizeof(CpuCoreTimes) * static_cast<size_t>(n));
        m_count = n;
        m_hasPrevious = true;
        m_lastMs = nowMs;
    }
    if (!m_hasLoads) return false;
    std::memcpy(loads, m_loads, sizeof(float) * static_cast<size_t>(m_count));
    count = m_count;
    return true;
}

#ifdef _WIN32
bool ReadSystemMemory(float& usedMB, float& totalMB) {
    MEMORYSTATUSEX status = {};
    status.dwLength = sizeof(status);
    if (!GlobalMemoryStatusEx(&status) || status.ullTotalPhys == 0) return false;
    totalMB = static_cast<float>(static_cast<double>(status.ullTotalPhys) / (1024.0 * 1024.0));
    usedMB = static_cast<float>(static_cast<double>(status.ullTotalPhys - status.ullAvailPhys) / (1024.0 * 1024.0));
    return true;
}

namespace {
// winternl.h : SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION, classe 8 de NtQuerySystemInformation.
struct ProcessorTimes {
    LARGE_INTEGER idleTime;
    LARGE_INTEGER kernelTime;  // inactif compris
    LARGE_INTEGER userTime;
    LARGE_INTEGER reserved1[2];
    ULONG reserved2;
};
static_assert(sizeof(ProcessorTimes) == 48, "disposition de winternl.h");
using QueryFn = LONG(WINAPI*)(int, void*, ULONG, ULONG*);
}  // namespace

bool CpuCoreSampler::read(CpuCoreTimes* times, int& count) {
    static const QueryFn query = [] {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        return ntdll ? reinterpret_cast<QueryFn>(reinterpret_cast<void*>(GetProcAddress(ntdll, "NtQuerySystemInformation"))) : nullptr;
    }();
    if (!query) return false;
    ProcessorTimes info[kMaxCpuCores];
    ULONG bytes = 0;
    // Cœurs du groupe de processeurs du programme (tous, jusqu'à 64 cœurs logiques).
    if (query(8, info, static_cast<ULONG>(sizeof(info)), &bytes) < 0 || bytes < sizeof(ProcessorTimes)) return false;
    count = static_cast<int>(bytes / sizeof(ProcessorTimes));
    if (count > kMaxCpuCores) count = kMaxCpuCores;
    for (int i = 0; i < count; ++i) {
        times[i].idle = static_cast<uint64_t>(info[i].idleTime.QuadPart);
        times[i].total = static_cast<uint64_t>(info[i].kernelTime.QuadPart) + static_cast<uint64_t>(info[i].userTime.QuadPart);
    }
    return true;
}
#else
bool ReadSystemMemory(float&, float&) { return false; }

bool CpuCoreSampler::read(CpuCoreTimes*, int& count) {
    count = 0;
    return false;
}
#endif

}  // namespace xrpo
