#include "aether/active_inference.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <numeric>
#include <sstream>

namespace aether {

namespace {
constexpr double kEps = 1e-9;

double safe_log(double x) {
    return std::log(std::max(x, kEps));
}
} // namespace

ActiveInferenceEngine::ActiveInferenceEngine(uint64_t seed)
    : rng_(seed) {
    // Matriz de verossimilhanca limpa A[obs][state] = P(o | s)
    // Estados: 0=Seguro, 1=Escasso, 2=Instavel, 3=Catastrofe
    base_A_ = {{
        {0.82, 0.15, 0.05, 0.02}, // obs 0: Estavel
        {0.13, 0.68, 0.22, 0.08}, // obs 1: Alerta
        {0.04, 0.14, 0.58, 0.25}, // obs 2: Perigo
        {0.01, 0.03, 0.15, 0.65}  // obs 3: Colapso
    }};

    // Preferencias logaritmicas C[obs] = ln P_pref(o) (preferencia forte por Estavel, aversao a Colapso)
    std::array<double, kNumObservations> pref_probs = {0.72, 0.20, 0.06, 0.02};
    for (int o = 0; o < kNumObservations; ++o) {
        log_preferences_[o] = safe_log(pref_probs[o]);
    }

    // Tensores de transicao B[action][next_state][curr_state] = P(s' | s, pi)
    // Acao 0: FORAGE (coleta recursos; bom em Seguro/Escasso, arriscado em Catastrofe)
    B_[0] = {{
        {0.75, 0.35, 0.10, 0.02},
        {0.20, 0.45, 0.25, 0.08},
        {0.04, 0.15, 0.45, 0.30},
        {0.01, 0.05, 0.20, 0.60}
    }};
    // Acao 1: MIGRATE (foge de zonas instaveis/escassas para zonas seguras)
    B_[1] = {{
        {0.70, 0.55, 0.48, 0.35},
        {0.22, 0.30, 0.28, 0.25},
        {0.06, 0.11, 0.18, 0.25},
        {0.02, 0.04, 0.06, 0.15}
    }};
    // Acao 2: SHELTER (abrigo reduz drasticamente exposicao a Instavel/Catastrofe)
    B_[2] = {{
        {0.80, 0.40, 0.55, 0.52},
        {0.15, 0.45, 0.25, 0.23},
        {0.04, 0.12, 0.15, 0.17},
        {0.01, 0.03, 0.05, 0.08}
    }};
    // Acao 3: COOPERATE (partilha recursos e reduz incerteza social)
    B_[3] = {{
        {0.78, 0.50, 0.30, 0.15},
        {0.17, 0.35, 0.35, 0.25},
        {0.04, 0.12, 0.25, 0.35},
        {0.01, 0.03, 0.10, 0.25}
    }};
    // Acao 4: EXPLORE (ganho epistemico; transita com alta variancia informacional)
    B_[4] = {{
        {0.62, 0.42, 0.32, 0.18},
        {0.25, 0.35, 0.30, 0.22},
        {0.10, 0.18, 0.26, 0.32},
        {0.03, 0.05, 0.12, 0.28}
    }};
    // Acao 5: REPAIR (restaura integridade de abrigo e estabiliza ambiente local)
    B_[5] = {{
        {0.84, 0.48, 0.42, 0.28},
        {0.12, 0.38, 0.32, 0.28},
        {0.03, 0.11, 0.18, 0.26},
        {0.01, 0.03, 0.08, 0.18}
    }};
}

int ActiveInferenceEngine::sample_observation(const CellState& cell, double total_noise) {
    // Determina estado verdadeiro latente da celula
    int true_state = 0;
    if (cell.active_hazard >= 0.60) {
        true_state = 3; // Catastrofe
    } else if (cell.active_hazard >= 0.28 || cell.tectonic_stress >= 0.78 || cell.cape_instability >= 0.78) {
        true_state = 2; // Instavel
    } else if (cell.resource < 0.35 || cell.moisture_deficit > 0.65) {
        true_state = 1; // Escasso
    }

    // Amostra observacao ruidosa o_t ~ P(o | s_true, noise)
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    double u = uni(rng_);
    double accum = 0.0;
    for (int o = 0; o < kNumObservations; ++o) {
        double p_clean = base_A_[o][true_state];
        double p_noisy = (1.0 - total_noise) * p_clean + total_noise * (1.0 / kNumObservations);
        accum += p_noisy;
        if (u <= accum) return o;
    }
    return kNumObservations - 1;
}

void ActiveInferenceEngine::infer_and_select_action(
    AgentState& agent,
    const CellState& local_cell,
    double geomagnetic_flux,
    double adapter_precision_boost
) {
    // 1. Ruido sensorial efetivo (aumentado por tempestade solar e perigo local)
    const double eff_noise = std::clamp(
        0.04 + 0.45 * geomagnetic_flux + 0.20 * local_cell.active_hazard - 0.05 * adapter_precision_boost,
        0.01, 0.85
    );
    agent.sensory_noise = eff_noise;

    // Matriz de verossimilhanca subjetiva A_subj[obs][state] sob ruido atual
    std::array<std::array<double, kNumHiddenStates>, kNumObservations> A_subj{};
    for (int s = 0; s < kNumHiddenStates; ++s) {
        double col_sum = 0.0;
        for (int o = 0; o < kNumObservations; ++o) {
            A_subj[o][s] = (1.0 - eff_noise) * base_A_[o][s] + eff_noise * (1.0 / kNumObservations);
            col_sum += A_subj[o][s];
        }
        for (int o = 0; o < kNumObservations; ++o) {
            A_subj[o][s] /= col_sum;
        }
    }

    // 2. Amostra observacao o_t e atualiza crenca posterior q(s_t) minimizando F
    const int obs = sample_observation(local_cell, eff_noise);
    agent.last_observation = obs;

    // Prior temporal misturado com crenca anterior
    std::array<double, kNumHiddenStates> prior{};
    for (int s = 0; s < kNumHiddenStates; ++s) {
        prior[s] = 0.70 * agent.posterior_belief[s] + 0.30 * agent.prior_belief[s];
    }

    // Evidencia marginal p(o_t) = sum_s P(o_t | s) p(s)
    double evidence = 0.0;
    std::array<double, kNumHiddenStates> unnorm_post{};
    for (int s = 0; s < kNumHiddenStates; ++s) {
        unnorm_post[s] = A_subj[obs][s] * prior[s];
        evidence += unnorm_post[s];
    }
    evidence = std::max(evidence, kEps);

    for (int s = 0; s < kNumHiddenStates; ++s) {
        agent.posterior_belief[s] = unnorm_post[s] / evidence;
    }

    // Calcula Energia Livre Variacional exata: F = sum_s q(s) [ln q(s) - ln(P(o|s)p(s))]
    double F = 0.0;
    for (int s = 0; s < kNumHiddenStates; ++s) {
        const double q_s = std::max(agent.posterior_belief[s], kEps);
        const double joint = std::max(A_subj[obs][s] * prior[s], kEps);
        F += q_s * (safe_log(q_s) - safe_log(joint));
    }

    FreeEnergyBreakdown feb;
    feb.variational_F = F;
    feb.surprise_bound = -safe_log(evidence);

    // 3. Calcula Energia Livre Esperada G(pi) para cada politica pi in {0..5}
    // G(pi) = D_KL[q(o | pi) || P_pref(o)] + E_{q(s | pi)}[ H[P(o | s)] ]
    std::array<double, kNumHiddenStates> likelihood_entropy{};
    for (int s = 0; s < kNumHiddenStates; ++s) {
        double h = 0.0;
        for (int o = 0; o < kNumObservations; ++o) {
            const double p_os = std::max(A_subj[o][s], kEps);
            h -= p_os * safe_log(p_os);
        }
        likelihood_entropy[s] = h;
    }

    // Modulacao homeostatica das preferencias: se energia metabolica < 0.35, FORAGE ganha bonus pragmatico
    const double hunger_urgency = std::max(0.0, (0.45 - agent.energy) * 2.2);
    const double repair_urgency = std::max(0.0, (0.50 - local_cell.shelter_integrity) * 1.6);

    std::array<double, kNumActions> pragmatic_arr{};
    std::array<double, kNumActions> epistemic_arr{};

    for (int pi = 0; pi < kNumActions; ++pi) {
        // Predicao de estado futuro q(s' | pi) = B[pi] * q(s)
        std::array<double, kNumHiddenStates> q_s_next{};
        for (int s_next = 0; s_next < kNumHiddenStates; ++s_next) {
            double acc = 0.0;
            for (int s_curr = 0; s_curr < kNumHiddenStates; ++s_curr) {
                acc += B_[pi][s_next][s_curr] * agent.posterior_belief[s_curr];
            }
            q_s_next[s_next] = std::max(acc, kEps);
        }

        // Predicao de observacao futura q(o' | pi) = A_subj * q(s' | pi)
        std::array<double, kNumObservations> q_o_next{};
        for (int o = 0; o < kNumObservations; ++o) {
            double acc = 0.0;
            for (int s_next = 0; s_next < kNumHiddenStates; ++s_next) {
                acc += A_subj[o][s_next] * q_s_next[s_next];
            }
            q_o_next[o] = std::max(acc, kEps);
        }

        // Termo 1: Risco Pragmatico D_KL[q(o' | pi) || P_pref(o')]
        double risk = 0.0;
        for (int o = 0; o < kNumObservations; ++o) {
            risk += q_o_next[o] * (safe_log(q_o_next[o]) - log_preferences_[o]);
        }

        // Ajustes contextuais de custo/valor esperado da acao
        if (pi == static_cast<int>(ActionType::FORAGE)) {
            risk -= hunger_urgency * local_cell.resource;
            risk += 1.45 * local_cell.active_hazard; // Penalidade de forragear sob catastrofe
        } else if (pi == static_cast<int>(ActionType::SHELTER)) {
            risk -= 1.35 * local_cell.active_hazard; // Forte reducao de risco sob perigo ativo
        } else if (pi == static_cast<int>(ActionType::REPAIR)) {
            risk -= repair_urgency * (1.0 - local_cell.active_hazard);
        } else if (pi == static_cast<int>(ActionType::EXPLORE)) {
            // Bonus epistemico (ganho de informacao esperado quando ha incerteza moderada)
            risk -= 0.25 * (1.0 - local_cell.active_hazard);
        }

        // Termo 2: Ambiguidade Epistemica E_{q(s' | pi)}[ H[P(o' | s')] ]
        double ambiguity = 0.0;
        for (int s_next = 0; s_next < kNumHiddenStates; ++s_next) {
            ambiguity += q_s_next[s_next] * likelihood_entropy[s_next];
        }

        pragmatic_arr[pi] = risk;
        epistemic_arr[pi] = ambiguity;
        feb.G_per_action[pi] = risk + ambiguity;
    }

    // 4. Precisao gamma e distribuicao Softmax P(pi) = sigma(-gamma * G(pi))
    const double gamma = std::clamp(
        3.2 * (1.0 - 0.55 * eff_noise) + adapter_precision_boost,
        0.6, 6.0
    );
    feb.precision_gamma = gamma;

    double min_G = *std::min_element(feb.G_per_action.begin(), feb.G_per_action.end());
    double sum_exp = 0.0;
    for (int pi = 0; pi < kNumActions; ++pi) {
        feb.policy_probs[pi] = std::exp(-gamma * (feb.G_per_action[pi] - min_G));
        sum_exp += feb.policy_probs[pi];
    }
    for (int pi = 0; pi < kNumActions; ++pi) {
        feb.policy_probs[pi] /= sum_exp;
    }

    // Seleciona politica dominante (argmax P(pi), equivalente a argmin G(pi))
    int best_pi = 0;
    for (int pi = 1; pi < kNumActions; ++pi) {
        if (feb.G_per_action[pi] < feb.G_per_action[best_pi]) {
            best_pi = pi;
        }
    }

    agent.chosen_action = static_cast<ActionType>(best_pi);
    feb.selected_G = feb.G_per_action[best_pi];
    feb.pragmatic_risk = pragmatic_arr[best_pi];
    feb.epistemic_ambiguity = epistemic_arr[best_pi];
    agent.fe_metrics = feb;
}

std::string ActiveInferenceEngine::synthesize_cognitive_utterance(
    const AgentState& agent,
    const std::string& user_prompt,
    bool is_autonomous_alert
) const {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(3);

    const std::string act = action_to_string(agent.chosen_action);
    const double F = agent.fe_metrics.variational_F;
    const double G = agent.fe_metrics.selected_G;
    const double p_cat = agent.posterior_belief[3];
    const double p_inst = agent.posterior_belief[2];

    if (is_autonomous_alert) {
        ss << "[ALERTA FEP | " << agent.active_adapter << "] Surpresa variacional elevada (F=" << F
           << " nats). Crenca posterior em Instabilidade/Catastrofe=" << (p_inst + p_cat) * 100.0
           << "%. Selecionando politica " << act << " (G=" << G
           << ", gamma=" << agent.fe_metrics.precision_gamma << ") na celula ("
           << agent.x << "," << agent.y << ").";
        return ss.str();
    }

    ss << "[" << agent.name << " | Adaptador: " << agent.active_adapter << "] ";
    if (!user_prompt.empty()) {
        ss << "Sobre \"" << user_prompt << "\": ";
    }
    ss << "Minha Energia Livre Variacional atual e F=" << F
       << " nats (ruido sensorial=" << agent.sensory_noise
       << "). Avaliei as 6 politicas e escolhi " << act
       << " porque minimiza G(pi)=" << G
       << " (Risco Pragmatico=" << agent.fe_metrics.pragmatic_risk
       << ", Ambiguidade Epistemica=" << agent.fe_metrics.epistemic_ambiguity << ").";
    return ss.str();
}

} // namespace aether
