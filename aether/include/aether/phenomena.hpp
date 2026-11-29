#pragma once

#include "aether/types.hpp"
#include <random>
#include <vector>

namespace aether {

class NaturalPhenomenaEngine {
public:
    explicit NaturalPhenomenaEngine(uint64_t seed = 42);

    // Evolui campos fisicos e dispara fenomenos autonomamente no World
    std::vector<PhenomenonEvent> update_and_trigger(
        std::vector<CellState>& grid,
        int width,
        int height,
        uint64_t tick,
        double sim_time,
        double dt,
        double& out_geomagnetic_flux
    );

    // Injecao manual controlada (ex.: via UI) para testar cascatas
    PhenomenonEvent force_trigger(
        std::vector<CellState>& grid,
        int width,
        int height,
        PhenomenonType type,
        int epic_x,
        int epic_y,
        uint64_t tick,
        double sim_time,
        bool is_cascade,
        const std::string& reason
    );

    double geomagnetic_flux() const noexcept { return geomagnetic_flux_; }

private:
    std::mt19937_64 rng_;
    uint64_t next_event_id_ = 1;
    double geomagnetic_flux_ = 0.12;
    double solar_cycle_phase_ = 0.0;

    void apply_physical_impact(
        std::vector<CellState>& grid,
        int width,
        int height,
        const PhenomenonEvent& ev
    );
};

} // namespace aether
