#pragma once

#include "aether/types.hpp"
#include <random>
#include <string>
#include <vector>

namespace aether {

class ActiveInferenceEngine {
public:
    explicit ActiveInferenceEngine(uint64_t seed = 1337);

    // Atualiza crencas posteriores q(s) via F e escolhe acao pi* via G(pi)
    void infer_and_select_action(
        AgentState& agent,
        const CellState& local_cell,
        double geomagnetic_flux,
        double adapter_precision_boost = 0.0
    );

    // Gera resposta cognitiva explicavel baseada no estado interno e Energia Livre
    std::string synthesize_cognitive_utterance(
        const AgentState& agent,
        const std::string& user_prompt,
        bool is_autonomous_alert
    ) const;

private:
    std::mt19937_64 rng_;

    // Matriz de verossimilhanca base A[obs][state] = P(o | s)
    std::array<std::array<double, kNumHiddenStates>, kNumObservations> base_A_{};
    // Tensores de transicao B[action][next_state][curr_state] = P(s' | s, pi)
    std::array<std::array<std::array<double, kNumHiddenStates>, kNumHiddenStates>, kNumActions> B_{};
    // Preferencias logaritmicas C[obs] = ln P_pref(o)
    std::array<double, kNumObservations> log_preferences_{};

    int sample_observation(const CellState& cell, double total_noise);
};

} // namespace aether
