// Relevés locaux, sans XRPerfSensors : charge de chaque cœur logique du processeur (panneau, présentation
// graphique, en option) et mémoire vive du PC.
// Lue par le programme qui dessine le panneau (le jeu en OpenXR, XRPerfVR en OpenVR) : aucun besoin de
// XRPerfSensors. Le calcul (écart entre deux relevés) est portable et testé ; le relevé lui-même
// (NtQuerySystemInformation) n'existe que sous Windows.
#pragma once

#include <cstdint>
#include <limits>

namespace xrpo {

constexpr int kMaxCpuCores = 64;  // un groupe de processeurs Windows

// Temps cumulés d'un cœur, en unités de 100 ns : inactif, et total (noyau, inactif compris, + utilisateur).
struct CpuCoreTimes {
    uint64_t idle = 0;
    uint64_t total = 0;
};

// Charge (0 à 100 %) de chaque cœur entre deux relevés ; NaN si le cœur n'a pas avancé.
inline void CpuCoreLoads(const CpuCoreTimes* before, const CpuCoreTimes* after, int count, float* loads) {
    for (int i = 0; i < count; ++i) {
        const uint64_t total = after[i].total >= before[i].total ? after[i].total - before[i].total : 0;
        const uint64_t idle = after[i].idle >= before[i].idle ? after[i].idle - before[i].idle : 0;
        if (total == 0) {
            loads[i] = std::numeric_limits<float>::quiet_NaN();
            continue;
        }
        const double busy = idle >= total ? 0.0 : static_cast<double>(total - idle) / static_cast<double>(total);
        loads[i] = static_cast<float>(busy * 100.0);
    }
}

// Mémoire vive du PC (Mo) : utilisée et totale. false si illisible (hors Windows).
bool ReadSystemMemory(float& usedMB, float& totalMB);

// Relevé périodique : `sample` relit les compteurs au plus toutes les `periodMs` et garde les dernières charges.
class CpuCoreSampler {
  public:
    // true si des charges sont disponibles (count > 0) ; recopiées dans `loads` (kMaxCpuCores valeurs au plus).
    bool sample(uint64_t nowMs, float* loads, int& count, uint64_t periodMs = 500);

  private:
    bool read(CpuCoreTimes* times, int& count);

    bool m_unavailable = false;
    bool m_hasPrevious = false;
    uint64_t m_lastMs = 0;
    int m_count = 0;
    CpuCoreTimes m_previous[kMaxCpuCores];
    float m_loads[kMaxCpuCores] = {};
    bool m_hasLoads = false;
};

}  // namespace xrpo
