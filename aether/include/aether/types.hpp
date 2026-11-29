#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace aether {

constexpr int kNumHiddenStates = 4;  // 0: Seguro, 1: Escasso, 2: Instavel, 3: Catastrofe
constexpr int kNumObservations = 4;  // 0: Estavel, 1: Alerta, 2: Perigo, 3: Colapso
constexpr int kNumActions      = 6;  // 0: FORAGE, 1: MIGRATE, 2: SHELTER, 3: COOPERATE, 4: EXPLORE, 5: REPAIR

enum class PhenomenonType : uint8_t {
    EARTHQUAKE = 0,
    SUPERCELL_STORM = 1,
    MEGA_DROUGHT = 2,
    WILDFIRE = 3,
    SOLAR_FLARE = 4
};

inline std::string phenomenon_to_string(PhenomenonType t) {
    switch (t) {
        case PhenomenonType::EARTHQUAKE:      return "EARTHQUAKE";
        case PhenomenonType::SUPERCELL_STORM: return "SUPERCELL_STORM";
        case PhenomenonType::MEGA_DROUGHT:    return "MEGA_DROUGHT";
        case PhenomenonType::WILDFIRE:        return "WILDFIRE";
        case PhenomenonType::SOLAR_FLARE:     return "SOLAR_FLARE";
    }
    return "UNKNOWN";
}

enum class ActionType : uint8_t {
    FORAGE = 0,
    MIGRATE = 1,
    SHELTER = 2,
    COOPERATE = 3,
    EXPLORE = 4,
    REPAIR = 5
};

inline std::string action_to_string(ActionType a) {
    switch (a) {
        case ActionType::FORAGE:    return "FORAGE";
        case ActionType::MIGRATE:   return "MIGRATE";
        case ActionType::SHELTER:   return "SHELTER";
        case ActionType::COOPERATE: return "COOPERATE";
        case ActionType::EXPLORE:   return "EXPLORE";
        case ActionType::REPAIR:    return "REPAIR";
    }
    return "FORAGE";
}

struct CellState {
    int x = 0;
    int y = 0;
    double resource = 0.75;          // [0, 1]
    double shelter_integrity = 0.85; // [0, 1]
    double tectonic_stress = 0.15;   // [0, 1] -> crit >= 0.88
    double cape_instability = 0.10;  // [0, 1] -> crit >= 0.85 (CAPE normalizado)
    double moisture_deficit = 0.12;  // [0, 1] -> crit >= 0.82
    double temperature_c = 24.0;     // Celsius
    double active_hazard = 0.0;      // [0, 1] intensidade residual ativa
};

struct PhenomenonEvent {
    uint64_t id = 0;
    uint64_t tick = 0;
    double sim_time = 0.0;
    PhenomenonType type = PhenomenonType::EARTHQUAKE;
    int epicenter_x = 0;
    int epicenter_y = 0;
    double radius = 2.5;
    double magnitude = 5.0;          // Mw, CAPE (kJ/kg), PDSI ou classe X-flare
    double energy_joules = 0.0;
    bool is_cascade = false;
    std::string trigger_reason;
    std::string description;
};

struct FreeEnergyBreakdown {
    double variational_F = 0.0;      // F[q, o_t] = D_KL[q(s)||p(s)] - E_q[ln p(o|s)]
    double surprise_bound = 0.0;     // -ln p(o_t)
    double selected_G = 0.0;         // G(pi*)
    double pragmatic_risk = 0.0;     // D_KL[q(o|pi*) || P_pref(o)]
    double epistemic_ambiguity = 0.0;// E_q[H(P(o|s))]
    double precision_gamma = 2.5;    // Temperatura inversa gamma
    std::array<double, kNumActions> G_per_action{};
    std::array<double, kNumActions> policy_probs{};
};

struct AgentState {
    int id = 0;
    std::string name;
    std::string role;
    int x = 0;
    int y = 0;
    double energy = 0.85;            // [0, 1]
    double integrity = 0.95;         // [0, 1]
    double sensory_noise = 0.05;     // [0, 1]
    int last_observation = 0;
    ActionType chosen_action = ActionType::FORAGE;
    std::array<double, kNumHiddenStates> prior_belief{0.60, 0.25, 0.10, 0.05};
    std::array<double, kNumHiddenStates> posterior_belief{0.60, 0.25, 0.10, 0.05};
    FreeEnergyBreakdown fe_metrics{};
    std::string active_adapter = "base-policy-v1";
};

struct ChatMessage {
    uint64_t id = 0;
    uint64_t tick = 0;
    std::string sender;
    std::string recipient;
    std::string channel;             // "RADIO_FEP", "USER_DIRECT", "SYSTEM"
    std::string content;
    double free_energy_at_emit = 0.0;
    std::string chosen_action;
};

} // namespace aether
