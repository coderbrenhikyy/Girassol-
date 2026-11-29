// Projeto Girassol v3.1.0 — llm_bridge.cpp
// Backend llama.cpp (opcional, -DGIRASSOL_WITH_LLAMA=ON) + diálogo PT-BR determinístico.
#include "girassol/detmath.hpp"
#include "girassol/llm_bridge.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <mutex>
#include <sstream>
#include <vector>

#ifdef GIRASSOL_WITH_LLAMA
#include "llama.h"
#endif

namespace girassol {

const char* topicName(Topic t) noexcept {
    static const char* k[] = {"saudação", "fome", "sede", "clima", "evento", "caça", "construção", "doença", "namoro", "descoberta", "animais", "curiosidade", "conflito", "apoio"};
    const auto i = static_cast<int>(t);
    return (i >= 0 && i < static_cast<int>(Topic::Count)) ? k[i] : "?";
}

GgufInfo probeGguf(const std::string& path) {
    GgufInfo g;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { g.error = "arquivo GGUF inacessivel: " + path; return g; }
    unsigned char h[24] = {};
    const std::size_t got = std::fread(h, 1, sizeof h, f);
    std::fseek(f, 0, SEEK_END);
    const long end = std::ftell(f);
    std::fclose(f);
    g.fileBytes = end > 0 ? static_cast<std::uint64_t>(end) : 0;
    if (got < sizeof h) { g.error = "GGUF truncado (cabecalho < 24 bytes)"; return g; }
    if (h[0] != 'G' || h[1] != 'G' || h[2] != 'U' || h[3] != 'F') { g.error = "magic GGUF ausente"; return g; }
    auto le = [&](int off, int n) { std::uint64_t v = 0; for (int k = n - 1; k >= 0; --k) v = (v << 8) | h[off + k]; return v; };
    g.version = static_cast<std::uint32_t>(le(4, 4));
    g.tensors = le(8, 8);
    g.kvs = le(16, 8);
    if (g.version < 2 || g.version > 3) { g.error = "versao GGUF nao suportada: " + std::to_string(g.version); return g; }
    // limites de sanidade: cada tensor ocupa ≥ 24 bytes de descritor; cada KV ≥ 12 bytes
    if (g.tensors == 0 || g.tensors > g.fileBytes / 24 || g.kvs > g.fileBytes / 12) { g.error = "contagens GGUF inconsistentes com o tamanho"; return g; }
    g.ok = true;
    return g;
}

bool llamaCompiled() noexcept {
#ifdef GIRASSOL_WITH_LLAMA
    return true;
#else
    return false;
#endif
}

#ifdef GIRASSOL_WITH_LLAMA
namespace {
// llama.cpp fixado em b12830 (API llama_batch_ext / llama_process / llama_set_adapters_lora).
void quietLog(ggml_log_level level, const char* text, void*) {
    if (level >= GGML_LOG_LEVEL_ERROR && text) std::fputs(text, stderr);
}

class LlamaCppBackend final : public ILlmBackend {
public:
    LlamaCppBackend(const std::string& path, int nCtx, int nThreads, std::string* err) {
        static std::once_flag once;
        std::call_once(once, [] { llama_log_set(quietLog, nullptr); llama_backend_init(); });
        llama_model_params mp = llama_model_default_params();
        mp.load_mode = LLAMA_LOAD_MODE_MMAP;  // mmap: páginas do GGUF sob demanda (bom para 2–4 GB)
        mp.n_gpu_layers = 0;                 // CPU (NEON/i8mm); GPU fica para a renderização
        model_ = llama_model_load_from_file(path.c_str(), mp);
        if (!model_) { if (err) *err = "falha ao carregar GGUF: " + path; return; }
        vocab_ = llama_model_get_vocab(model_);
        llama_context_params cp = llama_context_default_params();
        cp.n_ctx = static_cast<uint32_t>(std::max(256, nCtx));
        cp.n_batch = kBatch;
        cp.n_ubatch = kBatch;
        cp.n_threads = nThreads; cp.n_threads_batch = nThreads;
        ctx_ = llama_init_from_model(model_, cp);
        if (!ctx_) { if (err) *err = "falha ao criar contexto llama"; return; }
        batch_ = llama_batch_ext_init(ctx_);
        if (!batch_) { if (err) *err = "falha ao criar lote llama"; return; }
        nCtx_ = static_cast<int>(llama_n_ctx(ctx_));
    }
    ~LlamaCppBackend() override {
        if (batch_) llama_batch_ext_free(batch_);
        if (lora_) llama_adapter_lora_free(lora_);
        if (ctx_) llama_free(ctx_);
        if (model_) llama_model_free(model_);
    }
    bool ready() const override { return model_ && ctx_ && batch_; }
    std::string name() const override { return "llama.cpp"; }
    std::optional<std::string> generate(const std::string& prompt, int maxTokens, std::uint64_t seed) override {
        return run(prompt, nullptr, maxTokens, seed);
    }
    std::optional<std::string> generateConstrained(const std::string& prompt, const std::string& gbnf, int maxTokens, std::uint64_t seed) override {
        return run(prompt, &gbnf, maxTokens, seed);
    }
    bool applyLora(const std::string& path, float scale) override {
        std::lock_guard<std::mutex> lk(mu_);
        if (!ready()) return false;
        llama_adapter_lora* ad = llama_adapter_lora_init(model_, path.c_str());
        if (!ad) return false;
        llama_adapter_lora* list[1] = {ad};
        float scales[1] = {scale};
        if (llama_set_adapters_lora(ctx_, list, 1, scales) != 0) { llama_adapter_lora_free(ad); return false; }
        if (lora_) llama_adapter_lora_free(lora_);
        lora_ = ad;
        return true;
    }
private:
    static constexpr int kBatch = 256;
    bool feed(const llama_token* toks, int n, llama_pos pos0, bool wantLogits) {
        for (int off = 0; off < n; off += kBatch) {
            const int m = std::min(kBatch, n - off);
            llama_batch_ext_clear(batch_);
            for (int i = 0; i < m; ++i) {
                const int32_t idx = llama_batch_ext_add_token(batch_, 0, toks[off + i]);
                if (idx < 0) return false;
                const llama_pos pos = pos0 + off + i;
                if (!llama_batch_ext_set_pos(batch_, idx, &pos)) return false;
            }
            if (wantLogits && off + m == n && !llama_batch_ext_set_output_logits(batch_, m - 1, true)) return false;
            if (llama_process(ctx_, LLAMA_PROCESS_TYPE_DECODE, batch_) != 0) return false;
        }
        return true;
    }
    std::optional<std::string> run(const std::string& prompt, const std::string* gbnf, int maxTokens, std::uint64_t seed) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!ready() || maxTokens <= 0) return std::nullopt;
        llama_memory_clear(llama_get_memory(ctx_), true);
        const int need = -llama_tokenize(vocab_, prompt.c_str(), static_cast<int32_t>(prompt.size()), nullptr, 0, true, true);
        if (need <= 0 || need + maxTokens >= nCtx_) return std::nullopt;
        std::vector<llama_token> toks(static_cast<std::size_t>(need));
        if (llama_tokenize(vocab_, prompt.c_str(), static_cast<int32_t>(prompt.size()), toks.data(), need, true, true) < 0) return std::nullopt;
        llama_sampler* smpl = llama_sampler_chain_init(llama_sampler_chain_default_params());
        if (gbnf) {
            llama_sampler* g = llama_sampler_init_grammar(vocab_, gbnf->c_str(), "root");
            if (!g) { llama_sampler_free(smpl); return std::nullopt; }   // gramática rejeitada → fallback
            llama_sampler_chain_add(smpl, g);
        }
        llama_sampler_chain_add(smpl, llama_sampler_init_top_k(40));
        llama_sampler_chain_add(smpl, llama_sampler_init_top_p(0.9f, 1));
        llama_sampler_chain_add(smpl, llama_sampler_init_temp(0.7f));
        llama_sampler_chain_add(smpl, llama_sampler_init_dist(static_cast<uint32_t>(seed)));
        std::string out;
        bool ok = feed(toks.data(), need, 0, true);
        llama_pos pos = need;
        for (int i = 0; ok && i < maxTokens; ++i) {
            llama_token tok = llama_sampler_sample(smpl, ctx_, -1);
            if (llama_vocab_is_eog(vocab_, tok)) break;
            char buf[256];
            const int nb = llama_token_to_piece(vocab_, tok, buf, sizeof buf, 0, true);
            if (nb < 0) break;
            out.append(buf, static_cast<std::size_t>(nb));
            if (!gbnf && out.find('\n') != std::string::npos) break;
            ok = feed(&tok, 1, pos++, true);
        }
        llama_sampler_free(smpl);
        if (out.empty()) return std::nullopt;
        return out;
    }
    llama_model* model_ = nullptr;
    llama_context* ctx_ = nullptr;
    llama_batch_ext* batch_ = nullptr;
    llama_adapter_lora* lora_ = nullptr;
    const llama_vocab* vocab_ = nullptr;
    int nCtx_ = 0;
    std::mutex mu_;
};
} // namespace
#endif

std::shared_ptr<ILlmBackend> createLlamaBackend(const std::string& path, int nCtx, int nThreads, std::string* err) {
    const GgufInfo g = probeGguf(path);
    if (!g.ok) { if (err) *err = g.error; return nullptr; }
#ifdef GIRASSOL_WITH_LLAMA
    auto b = std::make_shared<LlamaCppBackend>(path, nCtx, nThreads, err);
    if (!b->ready()) return nullptr;
    return b;
#else
    (void)nCtx; (void)nThreads;
    if (err) *err = "compilado sem GIRASSOL_WITH_LLAMA: usando fallback deterministico";
    return nullptr;
#endif
}

namespace dialogue {
namespace {
const char* weatherPhrase(const Cell& c) {
    switch (c.weather) {
        case CellWeather::ChuvaTorrencial: return "esse temporal não para";
        case CellWeather::ChuvaForte: return "a chuva está forte hoje";
        case CellWeather::Chuva: return "está chovendo";
        case CellWeather::Garoa: return "caiu uma garoa fina";
        case CellWeather::Neve: return "está caindo neve, coisa rara";
        case CellWeather::Neblina: return "a neblina esconde a mata";
        case CellWeather::Geada: return "a geada queimou as folhas";
        case CellWeather::Granizo: return "caiu pedra de gelo do céu";
        case CellWeather::Nublado: return "o céu está fechado";
        default: return c.T > 305 ? "o sol está de rachar" : "o dia está bonito";
    }
}
int dominantInfection(const Citizen& z) {
    for (int p = 0; p < kPathogens; ++p) if (z.inf[static_cast<std::size_t>(p)].st == InfState::I) return p;
    return -1;
}
double affinityOf(const Citizen& a, std::uint32_t other) {
    for (const auto& f : a.affinities) if (f.other == other) return f.value;
    return 0.0;
}
void bumpAffinity(Citizen& a, std::uint32_t other, double d) {
    for (auto& f : a.affinities) if (f.other == other) { f.value = clampSafe(f.value + d, -1.0, 1.0); return; }
    if (a.affinities.size() < 24) a.affinities.push_back({other, clampSafe(d, -1.0, 1.0)});
    else {   // substitui a afinidade mais fraca (memória social limitada, Dunbar)
        auto it = std::min_element(a.affinities.begin(), a.affinities.end(), [](const Affinity& x, const Affinity& y) { return std::fabs(x.value) < std::fabs(y.value); });
        *it = {other, clampSafe(d, -1.0, 1.0)};
    }
}
int firstNewTech(std::uint32_t known, std::uint32_t other) {
    const std::uint32_t diff = known & ~other;
    for (int b = 0; b < kTechCount; ++b) if (diff & (1u << b)) return b;
    return -1;
}
} // namespace

Topic chooseTopic(const World& w, const Citizen& s, const Citizen& l) {
    const double hunger = 1.0 - s.gutKcal / 2500.0;
    if (s.waterDeficitL > 2.5) return Topic::Sede;
    if (hunger > 0.75) return Topic::Fome;
    if (dominantInfection(s) >= 0 || dominantInfection(l) >= 0) return Topic::Doenca;
    for (const auto& e : w.events) if (girassol::dm::hypot(e.x - s.x, e.y - s.y) <= e.radiusCells + 2) return Topic::Evento;
    for (const auto& f : s.affinities) if (f.other == l.id) {
        if (f.conflict > 0.4) return Topic::Conflito;
        if (l.mood < 0.35 && f.value > 0.3) return Topic::Apoio;
    }
    if (s.partnerId < 0 && l.partnerId < 0 && s.ageYears >= 16 && l.ageYears >= 16 && affinityOf(s, l.id) > 0.45) return Topic::Namoro;
    if (firstNewTech(s.knowledge, l.knowledge) >= 0) return Topic::Descoberta;
    if (s.lastAction == Action::Cacar || s.lastAction == Action::Pescar) return Topic::Caca;
    if (s.lastAction == Action::Construir) return Topic::Construcao;
    if (s.curiosity > 0.7) return Topic::Curiosidade;
    const auto& c = w.cell(s.x, s.y);
    if (c.precipMmH > 0.5 || c.T > 305 || c.T < 285) return Topic::Clima;
    return (w.tick() + s.id) % 3 == 0 ? Topic::Animais : Topic::Saudacao;
}

std::string fallbackLine(const World& w, const Citizen& s, const Citizen& l, Topic t, Rng& rng) {
    const auto& c = w.cell(s.x, s.y);
    const std::string& L = l.name;
    auto pick = [&](std::initializer_list<const char*> opts) {
        const auto k = rng.below(static_cast<std::uint32_t>(opts.size()));
        return std::string(*(opts.begin() + k));
    };
    std::ostringstream o;
    switch (t) {
        case Topic::Saudacao: o << pick({"Bom dia, ", "Oi, ", "E aí, ", "Salve, "}) << L << pick({", tudo certo?", ", como passou a noite?", ", que bom te ver.", ", vamos pra mata hoje?"}); break;
        case Topic::Fome: o << L << pick({", minha barriga está roncando, ", ", estou com muita fome, ", ", faz tempo que não como, "})
                           << pick({"vamos procurar fruta?", "bora caçar alguma coisa?", "sabe onde tem peixe?"}); break;
        case Topic::Sede: o << pick({"Preciso de água, ", "Estou morrendo de sede, ", "Minha boca está seca, "}) << L << pick({", onde fica o rio?", ", tem água na sua cuia?", "."}); break;
        case Topic::Clima: o << L << ", " << weatherPhrase(c) << pick({". Melhor ficar perto da oca.", ". Vai ser bom pras plantas.", ". Sinto no corpo."}); break;
        case Topic::Evento: {
            const WeatherEvent* near = nullptr;
            for (const auto& e : w.events) if (girassol::dm::hypot(e.x - s.x, e.y - s.y) <= e.radiusCells + 2) { near = &e; break; }
            o << pick({"Cuidado, ", "Escuta, ", "Corre, "}) << L << "! " << (near ? weatherEventName(near->type) : "tempo ruim")
              << pick({" chegando perto daqui.", " está perto, vamos nos abrigar.", ", nunca vi nada assim."});
            break;
        }
        case Topic::Caca: o << pick({"Hoje a caça foi boa, ", "Vi rastro de anta, ", "Peguei um peixe grande, "}) << L << pick({".", ", divido com você.", ", amanhã voltamos."}); break;
        case Topic::Construcao: o << L << pick({", a oca está quase pronta.", ", preciso de mais palha e cipó.", ", me ajuda a levantar a parede de taipa?"}); break;
        case Topic::Doenca: {
            const int p = dominantInfection(s) >= 0 ? dominantInfection(s) : dominantInfection(l);
            o << pick({"Estou fraco, ", "Você parece doente, ", "Tem febre na aldeia, "}) << L << ". "
              << (p >= 0 ? pathogenTable()[static_cast<std::size_t>(p)].nome : "Doença") << pick({" é coisa séria.", ", precisamos de chá de ervas.", ", fica longe da água parada."});
            break;
        }
        case Topic::Namoro: o << L << pick({", gosto muito de conversar com você.", ", quer caminhar comigo até o rio?", ", seu sorriso alegra meu dia.", ", fica comigo hoje a noite olhando as estrelas?"}); break;
        case Topic::Descoberta: {
            const int b = firstNewTech(s.knowledge, l.knowledge);
            o << pick({"Olha só, ", "Aprendi uma coisa, ", "Vou te ensinar, "}) << L << ": " << (b >= 0 ? techName(b) : "algo novo") << pick({".", ", é fácil.", ", muda tudo."});
            break;
        }
        case Topic::Animais: {
            int best = 0; for (int i = 1; i < kTaxa; ++i) if (c.fauna[static_cast<std::size_t>(i)] > c.fauna[static_cast<std::size_t>(best)]) best = i;
            o << L << pick({", vi muitos ", ", a mata está cheia de ", ", reparou nos "}) << taxonTable()[static_cast<std::size_t>(best)].nome << " por aqui.";
            break;
        }
        case Topic::Curiosidade: o << L << pick({", o que será que existe além daquela serra?", ", por que as estrelas piscam?", ", quero descobrir de onde vem o trovão.", ", vamos explorar a nascente?"}); break;
        case Topic::Conflito: o << L << pick({", precisamos conversar sobre o que aconteceu.", ", não gostei de como você agiu, mas quero resolver.", ", a comida está pouca e a gente brigando não ajuda.", ", me desculpa, falei sem pensar."}); break;
        case Topic::Apoio: o << L << pick({", estou do seu lado, conta comigo.", ", vai passar, eu te ajudo.", ", trouxe comida pra você, descansa um pouco.", ", você não está sozinho nessa."}); break;
        case Topic::Count: o << "..."; break;
    }
    return o.str();
}

std::string buildPrompt(const World& w, const Citizen& s, const Citizen& l, Topic t) {
    const auto& c = w.cell(s.x, s.y);
    std::ostringstream o;
    o << "<|im_start|>system\nVocê é " << s.name << ", " << static_cast<int>(s.ageYears) << " anos, morador de uma aldeia na Mata Atlântica sem tecnologia moderna. "
      << "Responda com UMA frase curta e natural em português brasileiro, sem aspas.<|im_end|>\n<|im_start|>user\n"
      << "Situação: " << cellWeatherName(c.weather) << ", " << static_cast<int>(c.T - phys::kT0) << " graus. Fome "
      << static_cast<int>(100 * (1.0 - s.gutKcal / 2500.0)) << "%, sede " << static_cast<int>(100 * std::min(1.0, s.waterDeficitL / 3.0))
      << "%, curiosidade " << static_cast<int>(100 * s.curiosity) << "%. Fale com " << l.name << " sobre " << topicName(t) << ".<|im_end|>\n<|im_start|>assistant\n";
    return o.str();
}

std::string sanitize(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (char ch : raw) {
        if (ch == '\n' || ch == '\r') break;
        if (ch == '"' || ch == '<' || ch == '>' || ch == '|') continue;
        out.push_back(ch);
    }
    while (!out.empty() && (out.front() == ' ')) out.erase(out.begin());
    if (out.size() > 220) {
        std::size_t cut = 220;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;   // não cortar UTF-8 no meio
        out.resize(cut);
    }
    bool hasAlpha = false;
    for (char ch : out) if (std::isalpha(static_cast<unsigned char>(ch)) || (static_cast<unsigned char>(ch) >= 0xC3)) { hasAlpha = true; break; }
    return hasAlpha ? out : std::string();
}

std::string toLibrasGloss(const std::string& pt) {
    static const char* stop[] = {"o", "a", "os", "as", "de", "da", "do", "das", "dos", "um", "uma", "que", "para", "pra", "com", "em", "no", "na", "nos", "nas", "e", "ao", "se"};
    std::string word, out = "[LIBRAS]";
    auto flush = [&] {
        if (word.empty()) return;
        std::string low; for (char ch : word) low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        bool skip = false; for (const char* s : stop) if (low == s) { skip = true; break; }
        if (!skip) { std::string up; for (char ch : word) up.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch)))); out += " " + up; }
        word.clear();
    };
    for (char ch : pt) {
        if (std::isalnum(static_cast<unsigned char>(ch)) || static_cast<unsigned char>(ch) >= 0x80 || ch == '-') word.push_back(ch);
        else { flush(); if (ch == '?') out += " ?"; }
    }
    flush();
    return out;
}

ConversationLine converse(World& w, Citizen& s, Citizen& l) { return converseAbout(w, s, l, chooseTopic(w, s, l)); }

ConversationLine converseAbout(World& w, Citizen& s, Citizen& l, Topic t) {
    ConversationLine line;
    line.tick = w.tick(); line.speaker = s.id; line.listener = l.id;
    line.topic = topicName(t);
    // Canal: voz (padrão) | LIBRAS (falante mudo ou ouvinte surdo) | gestos (se LIBRAS não é compartilhada)
    const bool needsSign = s.mute || l.deaf;
    const bool bothSign = (s.knowledge & TechLibras) && (l.knowledge & TechLibras);
    double efficiency = 1.0;
    if (needsSign) efficiency = bothSign ? 0.95 : 0.35;
    std::string text;
    if (w.llm_ && w.llm_->ready()) {
        if (auto r = w.llm_->generate(buildPrompt(w, s, l, t), 48, w.rng.next())) { text = sanitize(*r); line.fromLlm = !text.empty(); }
    }
    if (text.empty()) text = fallbackLine(w, s, l, t, w.rng);
    line.libras = needsSign;
    line.text = needsSign ? toLibrasGloss(text) + (bothSign ? "" : " (gestos)") : text;
    // Efeitos sociais: afinidade (reciprocidade), curiosidade, aprendizado cultural.
    const double d = 0.04 * efficiency * (0.5 + 0.5 * (s.sociability + l.sociability) / 2.0) * (t == Topic::Namoro ? 1.8 : 1.0);
    bumpAffinity(s, l.id, d); bumpAffinity(l, s.id, d * 0.9);
    s.conversations++; l.conversations++;
    l.curiosity = clampSafe(l.curiosity + 0.03 * efficiency, 0.0, 1.0);
    const int b = firstNewTech(s.knowledge, l.knowledge);
    if (b >= 0 && w.rng.chance(0.25 * efficiency * (0.5 + l.intelligence))) {
        l.knowledge |= (1u << b);
        w.log(LogKind::Descoberta, l.id, l.name + " aprendeu " + techName(b) + " com " + s.name);
    }
    // Comunidades com surdos/mudos desenvolvem LIBRAS espontaneamente (cf. Senghas et al. 2004).
    if (needsSign && !bothSign && w.rng.chance(0.02 * (s.intelligence + l.intelligence))) {
        s.knowledge |= TechLibras; l.knowledge |= TechLibras;
        w.log(LogKind::Descoberta, s.id, s.name + " e " + l.name + " criaram sinais de LIBRAS");
    }
    return line;
}

} // namespace dialogue
} // namespace girassol
