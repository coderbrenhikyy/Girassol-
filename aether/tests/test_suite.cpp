// Os asserts destes testes precisam estar ativos tambem em Release: CMAKE_BUILD_TYPE=Release
// define NDEBUG, que removeria todas as verificacoes (e deixaria os testes "passando" sem testar nada).
#undef NDEBUG
#include "aether/json_serializer.hpp"
#include "aether/world.hpp"
#include <cassert>
#include <cmath>
#include <iostream>

int main() {
    std::cout << "[TEST 1] Verificando disparo autonomo de fenomenos naturais dentro do World...\n";
    {
        aether::World world(10, 10, 4, 123);
        bool triggered_autonomously = false;
        for (int i = 0; i < 45; ++i) {
            world.step(1.0);
            if (!world.events().empty()) {
                triggered_autonomously = true;
                break;
            }
        }
        assert(triggered_autonomously && "Falha: World nao disparou fenomenos naturais autonomamente!");
        std::cout << "  -> OK! Primeiro fenomeno autonomo disparado no tick "
                  << world.events().front().tick << ": "
                  << aether::phenomenon_to_string(world.events().front().type) << "\n";
    }

    std::cout << "[TEST 2] Verificando calculo de Energia Livre (F e G) e escolha de acao por agente...\n";
    {
        aether::World world(10, 10, 4, 77);
        world.step(1.0);
        const auto& ag0 = world.agents()[0];
        assert(std::isfinite(ag0.fe_metrics.variational_F));
        assert(std::isfinite(ag0.fe_metrics.selected_G));

        double prob_sum = 0.0;
        for (double p : ag0.fe_metrics.policy_probs) {
            assert(p >= 0.0 && p <= 1.0);
            prob_sum += p;
        }
        assert(std::abs(prob_sum - 1.0) < 1e-5 && "Distribuicao softmax de politicas deve somar 1!");

        // Injeta terremoto diretamente na coordenada do agente 0 e verifica resposta adaptativa
        world.inject_perturbation(aether::PhenomenonType::EARTHQUAKE, ag0.x, ag0.y);
        world.step(1.0);
        const auto& ag0_after = world.agents()[0];
        assert(ag0_after.fe_metrics.variational_F > 0.0);
        std::cout << "  -> OK! F=" << ag0_after.fe_metrics.variational_F
                  << " | G(pi*)=" << ag0_after.fe_metrics.selected_G
                  << " | Acao escolhida=" << aether::action_to_string(ag0_after.chosen_action) << "\n";
    }

    std::cout << "[TEST 3] Verificando aba Chat, adaptador DoRA/LoRA e serializacao JSON...\n";
    {
        aether::World world(8, 8, 3, 99);
        world.apply_cognitive_adapter("dora-r8-ep5", 0.65);
        auto reply = world.process_user_chat("Aether-01", "Qual o status do risco tectonico?");
        assert(!reply.content.empty());
        assert(reply.content.find("dora-r8-ep5") != std::string::npos);

        std::string json = aether::serialize_world_snapshot(world);
        assert(json.find("\"agents\"") != std::string::npos);
        assert(json.find("\"events\"") != std::string::npos);
        assert(json.find("\"chat\"") != std::string::npos);
        std::cout << "  -> OK! Resposta cognitiva e snapshot JSON validados (" << json.size() << " bytes).\n";
    }

    std::cout << "TODOS OS TESTES C++20 PASSARAM COM SUCESSO!\n";
    return 0;
}
