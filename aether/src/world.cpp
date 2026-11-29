#include "aether/world.hpp"
#include <algorithm>
#include <cmath>

namespace aether {

World::World(int width, int height, int num_agents, uint64_t seed)
    : width_(width),
      height_(height),
      phenomena_engine_(seed),
      inference_engine_(seed + 991) {
    reset(seed);
    (void)num_agents;
}

void World::reset(uint64_t seed) {
    tick_ = 0;
    sim_time_ = 0.0;
    next_chat_id_ = 1;
    phenomena_engine_ = NaturalPhenomenaEngine(seed);
    inference_engine_ = ActiveInferenceEngine(seed + 991);
    grid_.clear();
    agents_.clear();
    event_history_.clear();
    chat_history_.clear();

    grid_.resize(static_cast<size_t>(width_ * height_));
    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            CellState& c = grid_[static_cast<size_t>(y * width_ + x)];
            c.x = x;
            c.y = y;
            c.resource = 0.72 + 0.15 * std::sin(0.5 * x + 0.3 * y);
            c.shelter_integrity = 0.85;
            c.tectonic_stress = (std::abs(x - y) <= 1) ? 0.55 : 0.18;
            c.cape_instability = 0.22 + 0.12 * std::cos(0.4 * x);
            c.moisture_deficit = 0.25;
            c.temperature_c = 25.0 + 3.0 * std::sin(0.3 * y);
            c.active_hazard = 0.0;
        }
    }

    init_entities(6);

    ChatMessage boot_msg;
    boot_msg.id = next_chat_id_++;
    boot_msg.tick = 0;
    boot_msg.sender = "SISTEMA";
    boot_msg.recipient = "ALL";
    boot_msg.channel = "SYSTEM";
    boot_msg.content = "Mundo Aether inicializado. Gatilhos autonomos por limiar/Poisson e Inferencia Ativa (F/G) operacionais.";
    push_chat(boot_msg);
}

void World::init_entities(int num_agents) {
    const std::vector<std::pair<std::string, std::string>> profiles = {
        {"Aether-01", "Explorador Epistemico"},
        {"Gaia-02",   "Guardia de Abrigo"},
        {"Helios-03", "Sensor Geomagnético"},
        {"Lyra-04",   "Coordenadora Social"},
        {"Orion-05",  "Forrageador Adaptativo"},
        {"Vesta-06",  "Engenheira de Reparo"}
    };

    for (int i = 0; i < num_agents; ++i) {
        AgentState a;
        a.id = i + 1;
        a.name = profiles[static_cast<size_t>(i) % profiles.size()].first;
        a.role = profiles[static_cast<size_t>(i) % profiles.size()].second;
        a.x = (i * 2 + 1) % width_;
        a.y = (i * 3 + 1) % height_;
        a.energy = 0.85;
        a.integrity = 0.95;
        a.active_adapter = active_adapter_name_;
        agents_.push_back(a);
    }
}

void World::step(double dt) {
    tick_++;
    sim_time_ += dt;

    // 1. Atualiza campos fisicos e dispara gatilhos autonomos de fenomenos naturais
    double g_flux = 0.0;
    auto new_events = phenomena_engine_.update_and_trigger(
        grid_, width_, height_, tick_, sim_time_, dt, g_flux
    );

    for (const auto& ev : new_events) {
        push_event(ev);
        ChatMessage sys_alert;
        sys_alert.id = next_chat_id_++;
        sys_alert.tick = tick_;
        sys_alert.sender = "MUNDO_FISICO";
        sys_alert.recipient = "ALL";
        sys_alert.channel = "SYSTEM";
        sys_alert.content = "[" + phenomenon_to_string(ev.type) + "] " + ev.description + " | Gatilho: " + ev.trigger_reason;
        push_chat(sys_alert);
    }

    // 2. Cada agente calcula Energia Livre Variacional (F) e Esperada (G) e executa sua acao
    for (auto& agent : agents_) {
        const size_t idx = static_cast<size_t>(agent.y * width_ + agent.x);
        CellState& cell = grid_[idx];

        // Impacto fisico direto na integridade do agente se houver perigo ativo na celula
        if (cell.active_hazard > 0.35) {
            const double shield = (agent.chosen_action == ActionType::SHELTER) ? 0.25 : 1.0;
            agent.integrity = std::max(0.10, agent.integrity - 0.06 * cell.active_hazard * shield * dt);
        }

        inference_engine_.infer_and_select_action(
            agent, cell, g_flux, adapter_precision_boost_
        );
        execute_agent_action(agent);

        // Emite alerta cognitivo na aba Chat quando a Energia Livre Variacional ultrapassa limiar de surpresa
        if (agent.fe_metrics.variational_F > 1.35) {
            ChatMessage radio;
            radio.id = next_chat_id_++;
            radio.tick = tick_;
            radio.sender = agent.name;
            radio.recipient = "ALL";
            radio.channel = "RADIO_FEP";
            radio.free_energy_at_emit = agent.fe_metrics.variational_F;
            radio.chosen_action = action_to_string(agent.chosen_action);
            radio.content = inference_engine_.synthesize_cognitive_utterance(agent, "", true);
            push_chat(radio);
        }
    }
}

void World::execute_agent_action(AgentState& agent) {
    CellState& cell = grid_[static_cast<size_t>(agent.y * width_ + agent.x)];
    agent.energy = std::max(0.05, agent.energy - 0.015);

    switch (agent.chosen_action) {
        case ActionType::FORAGE: {
            const double harvested = std::min(cell.resource, 0.14);
            cell.resource -= harvested;
            agent.energy = std::min(1.0, agent.energy + harvested * 1.35);
            break;
        }
        case ActionType::MIGRATE: {
            // Move-se para a celula vizinha com menor perigo ativo e maior recurso
            int best_x = agent.x;
            int best_y = agent.y;
            double best_score = -1e9;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    int nx = std::clamp(agent.x + dx, 0, width_ - 1);
                    int ny = std::clamp(agent.y + dy, 0, height_ - 1);
                    const CellState& cand = grid_[static_cast<size_t>(ny * width_ + nx)];
                    double score = cand.resource + 0.5 * cand.shelter_integrity - 2.2 * cand.active_hazard;
                    if (score > best_score) {
                        best_score = score;
                        best_x = nx;
                        best_y = ny;
                    }
                }
            }
            agent.x = best_x;
            agent.y = best_y;
            break;
        }
        case ActionType::SHELTER: {
            agent.integrity = std::min(1.0, agent.integrity + 0.03);
            break;
        }
        case ActionType::COOPERATE: {
            for (auto& other : agents_) {
                if (other.id == agent.id) continue;
                if (std::abs(other.x - agent.x) <= 2 && std::abs(other.y - agent.y) <= 2) {
                    other.energy = std::min(1.0, other.energy + 0.04);
                    // Compartilhamento epistemico reduz variancia da crenca do vizinho
                    for (int s = 0; s < kNumHiddenStates; ++s) {
                        other.posterior_belief[s] = 0.85 * other.posterior_belief[s] + 0.15 * agent.posterior_belief[s];
                    }
                }
            }
            break;
        }
        case ActionType::EXPLORE: {
            int nx = std::clamp(agent.x + ((tick_ % 3 == 0) ? 1 : -1), 0, width_ - 1);
            int ny = std::clamp(agent.y + ((tick_ % 2 == 0) ? 1 : -1), 0, height_ - 1);
            agent.x = nx;
            agent.y = ny;
            break;
        }
        case ActionType::REPAIR: {
            cell.shelter_integrity = std::min(1.0, cell.shelter_integrity + 0.12);
            agent.integrity = std::min(1.0, agent.integrity + 0.04);
            break;
        }
    }
}

PhenomenonEvent World::inject_perturbation(PhenomenonType type, int x, int y) {
    PhenomenonEvent ev = phenomena_engine_.force_trigger(
        grid_, width_, height_, type, x, y, tick_, sim_time_, false,
        "Perturbacao manual injetada pelo operador"
    );
    push_event(ev);

    ChatMessage sys_alert;
    sys_alert.id = next_chat_id_++;
    sys_alert.tick = tick_;
    sys_alert.sender = "OPERADOR";
    sys_alert.recipient = "ALL";
    sys_alert.channel = "SYSTEM";
    sys_alert.content = "Injecao manual: " + ev.description;
    push_chat(sys_alert);

    return ev;
}

ChatMessage World::process_user_chat(const std::string& target_agent, const std::string& message) {
    ChatMessage user_msg;
    user_msg.id = next_chat_id_++;
    user_msg.tick = tick_;
    user_msg.sender = "Operador";
    user_msg.recipient = target_agent.empty() ? "Aether-01" : target_agent;
    user_msg.channel = "USER_DIRECT";
    user_msg.content = message;
    push_chat(user_msg);

    // Localiza agente alvo
    AgentState* selected = &agents_[0];
    for (auto& a : agents_) {
        if (a.name == user_msg.recipient) {
            selected = &a;
            break;
        }
    }

    ChatMessage reply;
    reply.id = next_chat_id_++;
    reply.tick = tick_;
    reply.sender = selected->name;
    reply.recipient = "Operador";
    reply.channel = "USER_DIRECT";
    reply.free_energy_at_emit = selected->fe_metrics.variational_F;
    reply.chosen_action = action_to_string(selected->chosen_action);
    reply.content = inference_engine_.synthesize_cognitive_utterance(*selected, message, false);
    push_chat(reply);

    return reply;
}

void World::apply_cognitive_adapter(const std::string& adapter_name, double precision_boost) {
    active_adapter_name_ = adapter_name;
    adapter_precision_boost_ = std::clamp(precision_boost, 0.0, 2.0);
    for (auto& a : agents_) {
        a.active_adapter = adapter_name;
    }

    ChatMessage msg;
    msg.id = next_chat_id_++;
    msg.tick = tick_;
    msg.sender = "SISTEMA_PEFT";
    msg.recipient = "ALL";
    msg.channel = "SYSTEM";
    msg.content = "Adaptador cognitivo '" + adapter_name + "' implantado nos agentes (bonus de precisao gamma=+"
                  + std::to_string(adapter_precision_boost_).substr(0, 4) + ").";
    push_chat(msg);
}

double World::mean_variational_free_energy() const {
    if (agents_.empty()) return 0.0;
    double sum = 0.0;
    for (const auto& a : agents_) {
        sum += a.fe_metrics.variational_F;
    }
    return sum / static_cast<double>(agents_.size());
}

void World::push_event(const PhenomenonEvent& ev) {
    event_history_.push_front(ev);
    if (event_history_.size() > 120) {
        event_history_.pop_back();
    }
}

void World::push_chat(const ChatMessage& msg) {
    chat_history_.push_front(msg);
    if (chat_history_.size() > 160) {
        chat_history_.pop_back();
    }
}

} // namespace aether
