#include "aether/phenomena.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace aether {

NaturalPhenomenaEngine::NaturalPhenomenaEngine(uint64_t seed)
    : rng_(seed) {}

std::vector<PhenomenonEvent> NaturalPhenomenaEngine::update_and_trigger(
    std::vector<CellState>& grid,
    int width,
    int height,
    uint64_t tick,
    double sim_time,
    double dt,
    double& out_geomagnetic_flux
) {
    std::vector<PhenomenonEvent> triggered;
    std::uniform_real_distribution<double> uni(0.0, 1.0);

    // 1. Ciclo solar e potencial de erupcao solar (Solar Flare)
    solar_cycle_phase_ += 0.14 * dt;
    const double solar_baseline = 0.15 + 0.35 * (0.5 + 0.5 * std::sin(solar_cycle_phase_));
    geomagnetic_flux_ = std::max(0.05, geomagnetic_flux_ * std::exp(-0.22 * dt) + 0.08 * solar_baseline * dt);

    // Gatilho autonomo de erupcao solar por processo de Poisson nao-homogeneo
    const double solar_hazard_rate = 0.025 * std::exp(2.2 * solar_baseline);
    const double p_solar = 1.0 - std::exp(-solar_hazard_rate * dt);
    if (uni(rng_) < p_solar) {
        int cx = width / 2;
        int cy = height / 2;
        triggered.push_back(force_trigger(
            grid, width, height, PhenomenonType::SOLAR_FLARE, cx, cy, tick, sim_time, false,
            "Reconexao magnetica coronal (taxa Poisson lambda=" + std::to_string(solar_hazard_rate).substr(0, 5) + ")"
        ));
    }

    // 2. Evolucao continua dos campos fisicos por celula e gatilhos por limiar + Poisson
    std::vector<double> stress_delta(grid.size(), 0.0);

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t idx = static_cast<size_t>(y * width + x);
            CellState& c = grid[idx];

            // Decaimento natural de perigo residual e regeneracao lenta
            c.active_hazard = std::max(0.0, c.active_hazard - 0.14 * dt);
            c.resource = std::clamp(c.resource + 0.018 * (1.0 - c.moisture_deficit) * dt, 0.0, 1.0);

            // Acumulo tectonico heterogeneo (falha geologica diagonal)
            const double fault_factor = (std::abs(x - y) <= 2) ? 1.85 : 0.75;
            c.tectonic_stress = std::min(1.2, c.tectonic_stress + 0.022 * fault_factor * dt);

            // Instabilidade convectiva atmosferica (CAPE)
            const double thermal_gradient = std::max(0.0, (c.temperature_c - 22.0) / 18.0);
            c.cape_instability = std::min(1.2, c.cape_instability + (0.025 + 0.035 * thermal_gradient) * dt);

            // Deficit hidrico e oscilacao termica
            c.moisture_deficit = std::clamp(
                c.moisture_deficit + (0.015 * thermal_gradient - 0.006) * dt, 0.0, 1.1
            );
            c.temperature_c = std::clamp(
                c.temperature_c + (0.18 * std::sin(sim_time * 0.25 + x * 0.3) + 0.12 * c.moisture_deficit) * dt,
                -5.0, 48.0
            );

            // --- GATILHO AUTONOMO A: TERREMOTO (limiar deterministico >= 0.88 ou Poisson) ---
            const double quake_hazard = 0.004 * std::exp(4.2 * std::max(0.0, c.tectonic_stress - 0.45));
            const bool quake_crit = (c.tectonic_stress >= 0.88);
            const bool quake_stoch = (uni(rng_) < (1.0 - std::exp(-quake_hazard * dt)));
            if (quake_crit || quake_stoch) {
                std::string reason = quake_crit
                    ? "Ruptura critica por limiar (tensao=" + std::to_string(c.tectonic_stress).substr(0, 4) + " >= 0.88)"
                    : "Disparo estocastico de falha (lambda=" + std::to_string(quake_hazard).substr(0, 5) + ")";
                triggered.push_back(force_trigger(
                    grid, width, height, PhenomenonType::EARTHQUAKE, x, y, tick, sim_time, false, reason
                ));
                // Redistribuicao de tensao para celulas vizinhas (regra tipo Bak-Tang-Wiesenfeld, sem prova de lei de potencia)
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        int nx = x + dx, ny = y + dy;
                        if (nx >= 0 && nx < width && ny >= 0 && ny < height) {
                            stress_delta[static_cast<size_t>(ny * width + nx)] += 0.14;
                        }
                    }
                }
            }

            // --- GATILHO AUTONOMO B: TEMPESTADE SUPER-CELULAR (CAPE >= 0.85 ou Poisson) ---
            const double storm_hazard = 0.005 * std::exp(3.8 * std::max(0.0, c.cape_instability - 0.40));
            const bool storm_crit = (c.cape_instability >= 0.85);
            const bool storm_stoch = (uni(rng_) < (1.0 - std::exp(-storm_hazard * dt)));
            if (storm_crit || storm_stoch) {
                std::string reason = storm_crit
                    ? "Conveccao profunda critica (CAPE_norm=" + std::to_string(c.cape_instability).substr(0, 4) + ")"
                    : "Nucleacao convectiva estocastica";
                triggered.push_back(force_trigger(
                    grid, width, height, PhenomenonType::SUPERCELL_STORM, x, y, tick, sim_time, false, reason
                ));
            }

            // --- GATILHO AUTONOMO C: MEGA-SECA & CASCATA PARA INCENDIO FLORESTAL ---
            if (c.moisture_deficit >= 0.82 && c.active_hazard < 0.25) {
                triggered.push_back(force_trigger(
                    grid, width, height, PhenomenonType::MEGA_DROUGHT, x, y, tick, sim_time, false,
                    "Deficit hidrico extremo (PDSI_norm=" + std::to_string(c.moisture_deficit).substr(0, 4) + ")"
                ));
                // Cascata multi-risco: seca severa + temperatura elevada disparam WILDFIRE
                if (c.temperature_c >= 31.0 && c.resource > 0.20) {
                    triggered.push_back(force_trigger(
                        grid, width, height, PhenomenonType::WILDFIRE, x, y, tick, sim_time, true,
                        "CASCATA: Mega-Seca + Onda de Calor (" + std::to_string(static_cast<int>(c.temperature_c)) + "C)"
                    ));
                }
            }
        }
    }

    for (size_t i = 0; i < grid.size(); ++i) {
        grid[i].tectonic_stress = std::min(1.2, grid[i].tectonic_stress + stress_delta[i]);
    }

    out_geomagnetic_flux = geomagnetic_flux_;
    return triggered;
}

PhenomenonEvent NaturalPhenomenaEngine::force_trigger(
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
) {
    PhenomenonEvent ev;
    ev.id = next_event_id_++;
    ev.tick = tick;
    ev.sim_time = sim_time;
    ev.type = type;
    ev.epicenter_x = std::clamp(epic_x, 0, width - 1);
    ev.epicenter_y = std::clamp(epic_y, 0, height - 1);
    ev.is_cascade = is_cascade;
    ev.trigger_reason = reason;

    const CellState& epic_cell = grid[static_cast<size_t>(ev.epicenter_y * width + ev.epicenter_x)];
    std::ostringstream desc;
    desc << std::fixed << std::setprecision(2);

    switch (type) {
        case PhenomenonType::EARTHQUAKE: {
            ev.radius = 2.8;
            ev.magnitude = 5.2 + 3.4 * std::clamp(epic_cell.tectonic_stress, 0.2, 1.1);
            ev.energy_joules = std::pow(10.0, 1.5 * ev.magnitude + 4.8);
            desc << "Terremoto Mw " << ev.magnitude << " em (" << ev.epicenter_x << "," << ev.epicenter_y
                 << ") liberando " << std::scientific << ev.energy_joules << " J.";
            break;
        }
        case PhenomenonType::SUPERCELL_STORM: {
            ev.radius = 3.2;
            ev.magnitude = 1800.0 + 2700.0 * std::clamp(epic_cell.cape_instability, 0.2, 1.1); // J/kg CAPE
            // CAPE e energia ESPECIFICA (J/kg): sem massa de ar nao existe energia total em J.
            // Reportamos o updraft maximo da teoria de parcela: w = sqrt(2 CAPE).
            ev.energy_joules = 0.0;
            const double w_max = std::sqrt(2.0 * ev.magnitude);
            desc << "Tempestade Super-Celular (CAPE=" << ev.magnitude << " J/kg, updraft max. w="
                 << w_max << " m/s) em (" << ev.epicenter_x << "," << ev.epicenter_y << ").";
            break;
        }
        case PhenomenonType::MEGA_DROUGHT: {
            ev.radius = 3.6;
            ev.magnitude = -4.2 - 2.5 * std::clamp(epic_cell.moisture_deficit, 0.2, 1.0); // PDSI
            ev.energy_joules = 0.0; // seca nao libera energia: nao ha grandeza fisica de energia definida
            desc << "Mega-Seca Severa (PDSI=" << ev.magnitude << ") centrada em ("
                 << ev.epicenter_x << "," << ev.epicenter_y << ").";
            break;
        }
        case PhenomenonType::WILDFIRE: {
            ev.radius = 2.4;
            ev.magnitude = 42.0 + 35.0 * epic_cell.resource; // MW/m intensidade frontal
            // Intensidade de Byram I [W/m] = magnitude * 1e6; energia por metro de frente em 1 h = I * 3600 s [J/m]
            ev.energy_joules = ev.magnitude * 1.0e6 * 3600.0;
            desc << "Incendio Florestal de Alta Intensidade (" << ev.magnitude << " MW/m) em ("
                 << ev.epicenter_x << "," << ev.epicenter_y << ").";
            break;
        }
        case PhenomenonType::SOLAR_FLARE: {
            ev.radius = static_cast<double>(std::max(width, height));
            ev.magnitude = 6.5; // Classe X6.5
            ev.energy_joules = 6.5e25;
            geomagnetic_flux_ = std::min(1.0, geomagnetic_flux_ + 0.65);
            desc << "Erupcao Solar Classe X" << ev.magnitude
                 << ": tempestade geomagnetica global (fluxo=" << geomagnetic_flux_ << ").";
            break;
        }
    }

    ev.description = desc.str();
    apply_physical_impact(grid, width, height, ev);
    return ev;
}

void NaturalPhenomenaEngine::apply_physical_impact(
    std::vector<CellState>& grid,
    int width,
    int height,
    const PhenomenonEvent& ev
) {
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const double dist = std::hypot(static_cast<double>(x - ev.epicenter_x),
                                           static_cast<double>(y - ev.epicenter_y));
            if (dist > ev.radius) continue;

            const double atten = std::max(0.15, 1.0 - (dist / (ev.radius + 0.01)));
            CellState& c = grid[static_cast<size_t>(y * width + x)];

            switch (ev.type) {
                case PhenomenonType::EARTHQUAKE:
                    c.tectonic_stress = std::max(0.05, c.tectonic_stress * (1.0 - 0.85 * atten));
                    c.shelter_integrity = std::max(0.05, c.shelter_integrity - 0.55 * atten);
                    c.active_hazard = std::min(1.0, c.active_hazard + 0.85 * atten);
                    break;

                case PhenomenonType::SUPERCELL_STORM:
                    c.cape_instability = std::max(0.05, c.cape_instability * (1.0 - 0.80 * atten));
                    c.moisture_deficit = std::max(0.0, c.moisture_deficit - 0.45 * atten);
                    c.shelter_integrity = std::max(0.10, c.shelter_integrity - 0.30 * atten);
                    c.active_hazard = std::min(1.0, c.active_hazard + 0.70 * atten);
                    c.temperature_c = std::max(10.0, c.temperature_c - 4.5 * atten);
                    break;

                case PhenomenonType::MEGA_DROUGHT:
                    c.resource = std::max(0.05, c.resource - 0.35 * atten);
                    c.temperature_c = std::min(46.0, c.temperature_c + 3.5 * atten);
                    c.active_hazard = std::min(1.0, c.active_hazard + 0.45 * atten);
                    break;

                case PhenomenonType::WILDFIRE:
                    c.resource = std::max(0.02, c.resource - 0.65 * atten);
                    c.shelter_integrity = std::max(0.05, c.shelter_integrity - 0.45 * atten);
                    c.moisture_deficit = std::max(0.10, c.moisture_deficit - 0.30 * atten);
                    c.active_hazard = std::min(1.0, c.active_hazard + 0.90 * atten);
                    break;

                case PhenomenonType::SOLAR_FLARE:
                    c.active_hazard = std::min(1.0, c.active_hazard + 0.25 * atten);
                    break;
            }
        }
    }
}

} // namespace aether
