#pragma once

#include "aether/active_inference.hpp"
#include "aether/phenomena.hpp"
#include "aether/types.hpp"
#include <deque>
#include <string>
#include <vector>

namespace aether {

class World {
public:
    World(int width = 12, int height = 12, int num_agents = 6, uint64_t seed = 42);

    // Executa um passo completo do mundo: fisica -> gatilhos autonomos -> FEP agentes -> acoes -> chat
    void step(double dt = 1.0);

    // Injeta perturbacao fisica manual no grid
    PhenomenonEvent inject_perturbation(PhenomenonType type, int x, int y);

    // Processa mensagem do usuario na aba Chat e retorna a resposta do agente
    ChatMessage process_user_chat(const std::string& target_agent, const std::string& message);

    // Atualiza metadados de adaptador LoRA/DoRA treinado nos agentes
    void apply_cognitive_adapter(const std::string& adapter_name, double precision_boost);

    void reset(uint64_t seed = 42);

    // Getters
    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    uint64_t tick() const noexcept { return tick_; }
    double sim_time() const noexcept { return sim_time_; }
    double geomagnetic_flux() const noexcept { return phenomena_engine_.geomagnetic_flux(); }
    const std::vector<CellState>& grid() const noexcept { return grid_; }
    const std::vector<AgentState>& agents() const noexcept { return agents_; }
    const std::deque<PhenomenonEvent>& events() const noexcept { return event_history_; }
    const std::deque<ChatMessage>& chat_messages() const noexcept { return chat_history_; }

    double mean_variational_free_energy() const;

private:
    int width_;
    int height_;
    uint64_t tick_ = 0;
    double sim_time_ = 0.0;
    uint64_t next_chat_id_ = 1;
    double adapter_precision_boost_ = 0.0;
    std::string active_adapter_name_ = "base-policy-v1";

    std::vector<CellState> grid_;
    std::vector<AgentState> agents_;
    std::deque<PhenomenonEvent> event_history_;
    std::deque<ChatMessage> chat_history_;

    NaturalPhenomenaEngine phenomena_engine_;
    ActiveInferenceEngine inference_engine_;

    void init_entities(int num_agents);
    void execute_agent_action(AgentState& agent);
    void push_event(const PhenomenonEvent& ev);
    void push_chat(const ChatMessage& msg);
};

} // namespace aether
