// Projeto Girassol v3.1.0 — utilitários comuns dos testes.
#pragma once
#include "girassol/world.hpp"
#include "test_framework.hpp"

namespace tu {
inline girassol::WorldConfig smallCfg(std::uint64_t seed = 42, int side = 24) {
    girassol::WorldConfig c; c.seed = seed; c.gridSide = side; c.foundingCitizens = 12; c.maxCitizens = 48; c.historyCapacity = 2048;
    return c;
}
/// Invariantes físicas/biológicas globais (Teoremas 1–4 do DOCS_TEOREMAS_E_CIENCIA.md).
inline int checkInvariants(const girassol::World& w) {
    using namespace girassol;
    int bad = 0;
    for (const auto& c : w.cells_) {
        const bool ok = std::isfinite(c.T) && c.T > 180.0 && c.T < 345.0 && c.q >= 0.0 && c.q < 0.05 && c.qc >= 0.0 &&
                        c.soilMoisture >= 0.0 && c.soilMoisture <= 0.6 && c.surfaceWaterMm >= 0.0 && std::isfinite(c.surfaceWaterMm) &&
                        c.biomass >= 0.0 && c.biomass <= 40.0 && c.litter >= 0.0 && c.herbs >= 0.0 && c.fruit >= 0.0 &&
                        c.fire >= 0.0 && c.fire <= 1.0 && std::isfinite(c.u) && std::isfinite(c.v) && std::hypot(c.u, c.v) < 120.0 &&
                        c.rainPh > 2.0 && c.rainPh < 7.5 && c.p > 5.0e4 && c.p < 1.1e5;
        if (!ok) ++bad;
        for (double f : c.fauna) if (!(f >= 0.0 && std::isfinite(f) && f < 1.0e7)) ++bad;
    }
    for (const auto& z : w.citizens) {
        if (!z.alive) continue;
        const bool ok = z.gutKcal >= 0 && z.gutKcal <= 2500.0 + 1e-9 && z.reserveKcal >= 0 && z.reserveKcal <= 90000.0 + 1e-9 &&
                        z.waterDeficitL >= 0 && z.health >= 0 && z.health <= 1.0 && z.curiosity >= 0 && z.curiosity <= 1.0 &&
                        w.inBounds(z.x, z.y);
        if (!ok) ++bad;
    }
    return bad;
}
} // namespace tu
