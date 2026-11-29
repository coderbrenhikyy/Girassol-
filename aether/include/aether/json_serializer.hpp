#pragma once

#include "aether/world.hpp"
#include <iomanip>
#include <sstream>
#include <string>

namespace aether {

inline std::string json_escape(const std::string& s) {
    std::ostringstream o;
    for (unsigned char c : s) {
        switch (c) {
            case '"':  o << "\\\""; break;
            case '\\': o << "\\\\"; break;
            case '\b': o << "\\b"; break;
            case '\f': o << "\\f"; break;
            case '\n': o << "\\n"; break;
            case '\r': o << "\\r"; break;
            case '\t': o << "\\t"; break;
            default:
                if (c < 0x20) {
                    o << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c);
                } else {
                    o << static_cast<char>(c);
                }
        }
    }
    return o.str();
}

inline std::string serialize_event_json(const PhenomenonEvent& ev) {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(4);
    ss << "{"
       << "\"id\":" << ev.id << ","
       << "\"tick\":" << ev.tick << ","
       << "\"sim_time\":" << ev.sim_time << ","
       << "\"type\":\"" << phenomenon_to_string(ev.type) << "\","
       << "\"epicenter_x\":" << ev.epicenter_x << ","
       << "\"epicenter_y\":" << ev.epicenter_y << ","
       << "\"radius\":" << ev.radius << ","
       << "\"magnitude\":" << ev.magnitude << ","
       << "\"energy_joules\":" << std::scientific << ev.energy_joules << std::fixed << ","
       << "\"is_cascade\":" << (ev.is_cascade ? "true" : "false") << ","
       << "\"trigger_reason\":\"" << json_escape(ev.trigger_reason) << "\","
       << "\"description\":\"" << json_escape(ev.description) << "\""
       << "}";
    return ss.str();
}

inline std::string serialize_chat_json(const ChatMessage& msg) {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(4);
    ss << "{"
       << "\"id\":" << msg.id << ","
       << "\"tick\":" << msg.tick << ","
       << "\"sender\":\"" << json_escape(msg.sender) << "\","
       << "\"recipient\":\"" << json_escape(msg.recipient) << "\","
       << "\"channel\":\"" << json_escape(msg.channel) << "\","
       << "\"content\":\"" << json_escape(msg.content) << "\","
       << "\"free_energy_at_emit\":" << msg.free_energy_at_emit << ","
       << "\"chosen_action\":\"" << json_escape(msg.chosen_action) << "\""
       << "}";
    return ss.str();
}

inline std::string serialize_world_snapshot(const World& world) {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(4);
    ss << "{"
       << "\"tick\":" << world.tick() << ","
       << "\"sim_time\":" << world.sim_time() << ","
       << "\"width\":" << world.width() << ","
       << "\"height\":" << world.height() << ","
       << "\"geomagnetic_flux\":" << world.geomagnetic_flux() << ","
       << "\"mean_free_energy\":" << world.mean_variational_free_energy() << ",";

    // Grid
    ss << "\"grid\":[";
    const auto& grid = world.grid();
    for (size_t i = 0; i < grid.size(); ++i) {
        const auto& c = grid[i];
        if (i > 0) ss << ",";
        ss << "{"
           << "\"x\":" << c.x << ",\"y\":" << c.y
           << ",\"resource\":" << c.resource
           << ",\"shelter\":" << c.shelter_integrity
           << ",\"tectonic\":" << c.tectonic_stress
           << ",\"cape\":" << c.cape_instability
           << ",\"drought\":" << c.moisture_deficit
           << ",\"temp\":" << c.temperature_c
           << ",\"hazard\":" << c.active_hazard
           << "}";
    }
    ss << "],";

    // Agents
    ss << "\"agents\":[";
    const auto& agents = world.agents();
    for (size_t i = 0; i < agents.size(); ++i) {
        const auto& a = agents[i];
        if (i > 0) ss << ",";
        ss << "{"
           << "\"id\":" << a.id
           << ",\"name\":\"" << json_escape(a.name) << "\""
           << ",\"role\":\"" << json_escape(a.role) << "\""
           << ",\"x\":" << a.x << ",\"y\":" << a.y
           << ",\"energy\":" << a.energy
           << ",\"integrity\":" << a.integrity
           << ",\"sensory_noise\":" << a.sensory_noise
           << ",\"last_observation\":" << a.last_observation
           << ",\"chosen_action\":\"" << action_to_string(a.chosen_action) << "\""
           << ",\"active_adapter\":\"" << json_escape(a.active_adapter) << "\""
           << ",\"posterior\":[" << a.posterior_belief[0] << "," << a.posterior_belief[1]
           << "," << a.posterior_belief[2] << "," << a.posterior_belief[3] << "]"
           << ",\"fe\":{"
           << "\"F\":" << a.fe_metrics.variational_F
           << ",\"surprise\":" << a.fe_metrics.surprise_bound
           << ",\"G\":" << a.fe_metrics.selected_G
           << ",\"pragmatic_risk\":" << a.fe_metrics.pragmatic_risk
           << ",\"epistemic_ambiguity\":" << a.fe_metrics.epistemic_ambiguity
           << ",\"gamma\":" << a.fe_metrics.precision_gamma
           << ",\"G_actions\":["
           << a.fe_metrics.G_per_action[0] << "," << a.fe_metrics.G_per_action[1] << ","
           << a.fe_metrics.G_per_action[2] << "," << a.fe_metrics.G_per_action[3] << ","
           << a.fe_metrics.G_per_action[4] << "," << a.fe_metrics.G_per_action[5] << "]"
           << ",\"probs\":["
           << a.fe_metrics.policy_probs[0] << "," << a.fe_metrics.policy_probs[1] << ","
           << a.fe_metrics.policy_probs[2] << "," << a.fe_metrics.policy_probs[3] << ","
           << a.fe_metrics.policy_probs[4] << "," << a.fe_metrics.policy_probs[5] << "]"
           << "}}";
    }
    ss << "],";

    // Events
    ss << "\"events\":[";
    const auto& evs = world.events();
    for (size_t i = 0; i < evs.size(); ++i) {
        if (i > 0) ss << ",";
        ss << serialize_event_json(evs[i]);
    }
    ss << "],";

    // Chat
    ss << "\"chat\":[";
    const auto& chats = world.chat_messages();
    for (size_t i = 0; i < chats.size(); ++i) {
        if (i > 0) ss << ",";
        ss << serialize_chat_json(chats[i]);
    }
    ss << "]}";
    return ss.str();
}

} // namespace aether
