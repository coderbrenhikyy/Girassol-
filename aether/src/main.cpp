#include "aether/json_serializer.hpp"
#include "aether/world.hpp"
#include <iostream>
#include <sstream>
#include <string>

int main(int argc, char** argv) {
    bool ipc_mode = false;
    int batch_ticks = 15;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--ipc") {
            ipc_mode = true;
        } else if (arg == "--ticks" && i + 1 < argc) {
            batch_ticks = std::stoi(argv[++i]);
        }
    }

    aether::World world(12, 12, 6, 42);
    // Executa 1 passo inicial para popular metricas F e G dos agentes
    world.step(1.0);

    if (!ipc_mode) {
        for (int t = 1; t < batch_ticks; ++t) {
            world.step(1.0);
        }
        std::cout << aether::serialize_world_snapshot(world) << "\n";
        return 0;
    }

    // Modo IPC interativo via stdin/stdout (usado pelo servidor Python)
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        std::istringstream iss(line);
        std::string cmd;
        iss >> cmd;

        if (cmd == "STATE") {
            std::cout << aether::serialize_world_snapshot(world) << std::endl;
        } else if (cmd == "STEP") {
            int n = 1;
            double dt = 1.0;
            if (iss >> n) {}
            if (iss >> dt) {}
            for (int i = 0; i < n; ++i) {
                world.step(dt);
            }
            std::cout << aether::serialize_world_snapshot(world) << std::endl;
        } else if (cmd == "PERTURB") {
            std::string ptype;
            int x = 6, y = 6;
            iss >> ptype >> x >> y;
            aether::PhenomenonType t = aether::PhenomenonType::EARTHQUAKE;
            if (ptype == "SUPERCELL_STORM") t = aether::PhenomenonType::SUPERCELL_STORM;
            else if (ptype == "MEGA_DROUGHT") t = aether::PhenomenonType::MEGA_DROUGHT;
            else if (ptype == "WILDFIRE") t = aether::PhenomenonType::WILDFIRE;
            else if (ptype == "SOLAR_FLARE") t = aether::PhenomenonType::SOLAR_FLARE;
            world.inject_perturbation(t, x, y);
            world.step(0.5);
            std::cout << aether::serialize_world_snapshot(world) << std::endl;
        } else if (cmd == "CHAT") {
            std::string target;
            iss >> target;
            std::string rest;
            std::getline(iss, rest);
            if (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
            world.process_user_chat(target, rest);
            std::cout << aether::serialize_world_snapshot(world) << std::endl;
        } else if (cmd == "ADAPTER") {
            std::string adapter_name;
            double boost = 0.4;
            iss >> adapter_name >> boost;
            world.apply_cognitive_adapter(adapter_name, boost);
            std::cout << aether::serialize_world_snapshot(world) << std::endl;
        } else if (cmd == "RESET") {
            world.reset(42);
            world.step(1.0);
            std::cout << aether::serialize_world_snapshot(world) << std::endl;
        } else if (cmd == "QUIT") {
            break;
        } else {
            std::cout << "{\"error\":\"unknown_command\"}" << std::endl;
        }
    }

    return 0;
}
