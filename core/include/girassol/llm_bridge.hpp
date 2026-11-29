// Projeto Girassol v3.1.0 — llm_bridge.hpp
// Contrato de inferência local (llama.cpp / GGUF) + motor de diálogo PT-BR com fallback
// determinístico offline. Sem rede, sem chaves: o modelo é um arquivo .gguf local.
#pragma once
#include "girassol/world.hpp"

#include <mutex>
#include <optional>
#include <string>

namespace girassol {

class ILlmBackend {
public:
    virtual ~ILlmBackend() = default;
    [[nodiscard]] virtual bool ready() const = 0;
    [[nodiscard]] virtual std::string name() const = 0;
    /// Gera texto; retorna nullopt em falha/timeout (o chamador usa o fallback determinístico).
    virtual std::optional<std::string> generate(const std::string& prompt, int maxTokens, std::uint64_t seed) = 0;
    /// Lote 3: geração restrita por gramática GBNF (llama_sampler_init_grammar). O padrão ignora a gramática;
    /// o chamador SEMPRE revalida a saída com cog::Gbnf e cai no fallback determinístico se inválida.
    virtual std::optional<std::string> generateConstrained(const std::string& prompt, const std::string& gbnf, int maxTokens, std::uint64_t seed) {
        (void)gbnf; return generate(prompt, maxTokens, seed);
    }
    /// Lote 3 (MB-v1.0): aplica um adaptador LoRA GGUF JÁ APROVADO por mb::LoraGate. Padrão: não suportado.
    virtual bool applyLora(const std::string& path, float scale) { (void)path; (void)scale; return false; }
};

/// Cabeçalho GGUF (v2/v3) validado ANTES de entregar o arquivo ao llama.cpp: magic, versão e contagens
/// coerentes com o tamanho. Arquivos corrompidos/truncados caem no fallback simbólico sem travar.
struct GgufInfo { bool ok = false; std::uint32_t version = 0; std::uint64_t tensors = 0, kvs = 0, fileBytes = 0; std::string error; };
[[nodiscard]] GgufInfo probeGguf(const std::string& path);
/// true quando o binário foi compilado com llama.cpp real (-DGIRASSOL_WITH_LLAMA=ON).
[[nodiscard]] bool llamaCompiled() noexcept;

/// Cria backend llama.cpp. Retorna nullptr se compilado sem GIRASSOL_WITH_LLAMA ou se o GGUF falhar.
std::shared_ptr<ILlmBackend> createLlamaBackend(const std::string& ggufPath, int nCtx, int nThreads, std::string* error);

/// Backend de teste: respostas roteirizadas (usado nos testes de integração do diálogo).
class ScriptedBackend final : public ILlmBackend {
public:
    explicit ScriptedBackend(std::string reply) : reply_(std::move(reply)) {}
    bool ready() const override { return true; }
    std::string name() const override { return "scripted"; }
    std::optional<std::string> generate(const std::string&, int, std::uint64_t) override {
        ++calls; if (reply_.empty()) return std::nullopt; return reply_;
    }
    int calls = 0;
private:
    std::string reply_;
};

enum class Topic : std::uint8_t { Saudacao = 0, Fome, Sede, Clima, Evento, Caca, Construcao, Doenca, Namoro, Descoberta, Animais, Curiosidade, Conflito, Apoio, Count };
[[nodiscard]] const char* topicName(Topic t) noexcept;

namespace dialogue {
[[nodiscard]] Topic chooseTopic(const World& w, const Citizen& s, const Citizen& l);
[[nodiscard]] std::string fallbackLine(const World& w, const Citizen& s, const Citizen& l, Topic t, Rng& rng);
[[nodiscard]] std::string buildPrompt(const World& w, const Citizen& s, const Citizen& l, Topic t);
/// Limpa saída do LLM: 1 frase, <= 220 bytes UTF-8 válidos, sem quebras de linha/aspas de papel.
[[nodiscard]] std::string sanitize(const std::string& raw);
/// Glosa em LIBRAS (ordem tópico-comentário simplificada, sem artigos/preposições, MAIÚSCULAS).
[[nodiscard]] std::string toLibrasGloss(const std::string& ptbr);
/// Conversa completa: escolhe canal (voz/LIBRAS/gestos), gera fala, atualiza afinidade e conhecimento.
ConversationLine converse(World& w, Citizen& s, Citizen& l);
/// Conversa com tópico imposto (namoro, conflito, apoio, alerta).
ConversationLine converseAbout(World& w, Citizen& s, Citizen& l, Topic t);
} // namespace dialogue

} // namespace girassol
