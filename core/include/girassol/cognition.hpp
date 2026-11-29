// Projeto Girassol v3.1.0 — cognition.hpp (Lote 3)
// Cognição dos cidadãos (camada observável na aba Mundo):
//   grs_semantic_loop: perceber → avaliar → recuperar → teoria da mente → intenção → fala → armazenar;
//   memória episódica (recência·importância·relevância) com consolidação noturna, sonhos e esquecimento
//   de Ebbinghaus; teoria da mente de 2ª ordem; filtro epistêmico duplo-cego; dialetos emergentes
//   (naming game sobre base PT-BR); Máquina de Tsetlin; gramática GBNF para saídas do llama.cpp.
#pragma once
#include "girassol/common.hpp"
#include "girassol/tlv.hpp"
#include "girassol/world.hpp"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace girassol::cog {

/// Lema L9 (fechamento): serializador simétrico da cognição (cognition_io.cpp). Um único visitante percorre
/// os mesmos campos na gravação e na leitura; é amigo das classes abaixo para alcançar o estado privado.
struct CogIo;

// ───────────── memória episódica ─────────────
enum class EpisodeKind : std::uint8_t { Perigo = 0, Caca, Conversa, Doenca, Morte, Nascimento, Obra, Namoro, Descoberta, Sonho, Count };
[[nodiscard]] const char* episodeKindName(EpisodeKind k) noexcept;

struct Episode {
    std::int64_t tick = 0;
    EpisodeKind kind = EpisodeKind::Conversa;
    double valence = 0.0;       // [-1,1]
    double arousal = 0.0;       // [0,1]
    double importance = 0.0;    // [0,1]
    int x = 0, y = 0;
    std::uint32_t other = 0;    // outro agente envolvido (0 = nenhum)
    double stabilityH = 48.0;   // estabilidade S da curva de esquecimento R = exp(−Δt/S)
    std::int64_t lastRecall = 0;
    std::string text;
};
struct Cue { EpisodeKind kind = EpisodeKind::Perigo; int x = 0, y = 0; std::uint32_t other = 0; };

/// Retenção de Ebbinghaus R(Δt) = exp(−Δt/S).
[[nodiscard]] double retention(const Episode& e, std::int64_t now) noexcept;
/// Escore de recuperação: w_r·R + w_i·importância + w_v·relevância (Park et al. 2023, adaptado).
[[nodiscard]] double retrievalScore(const Episode& e, const Cue& c, std::int64_t now) noexcept;

class EpisodicMemory {
public:
    explicit EpisodicMemory(std::size_t capacity = 128) : cap_(capacity) {}
    void store(Episode e);
    [[nodiscard]] std::vector<const Episode*> retrieve(const Cue& c, std::int64_t now, std::size_t k);
    /// Consolidação noturna: reforça (S ← S·(1.5 + importância)) os k mais salientes, gera ≤ 1 sonho
    /// recombinando dois episódios, extrai fatos semânticos e esquece episódios com R < 0.05 e baixa importância.
    struct Consolidation { int rehearsed = 0, forgotten = 0; std::optional<Episode> dream; std::vector<std::string> facts; };
    Consolidation consolidate(std::int64_t now, Rng& rng);
    [[nodiscard]] const std::vector<Episode>& episodes() const noexcept { return eps_; }
    std::vector<Episode>& episodes() noexcept { return eps_; }
    void setCapacity(std::size_t c) { cap_ = std::max<std::size_t>(8, c); }
private:
    friend struct CogIo;
    std::size_t cap_;
    std::vector<Episode> eps_;
};

// ───────────── teoria da mente de 2ª ordem ─────────────
/// Crenças aninhadas: nível 0 = B_i(f); nível 1 = B_i(B_j(f)); nível 2 = B_i(B_j(B_k(f))).
class TheoryOfMind {
public:
    /// Evento observado em conjunto: todos em `observers` passam a saber f=v, e (co-presença) sabem
    /// que os outros observadores sabem, até a 2ª ordem.
    void observe(const std::string& fact, int value, const std::vector<std::uint32_t>& observers, std::int64_t tick);
    /// i comunica f a j (j confia ⇒ adota; ambos passam a saber que o outro sabe).
    void tell(std::uint32_t i, std::uint32_t j, const std::string& fact);
    [[nodiscard]] std::optional<int> belief(std::uint32_t i, const std::string& f) const;
    [[nodiscard]] std::optional<int> belief1(std::uint32_t i, std::uint32_t j, const std::string& f) const;
    [[nodiscard]] std::optional<int> belief2(std::uint32_t i, std::uint32_t j, std::uint32_t k, const std::string& f) const;
    /// Número de crenças falsas (de qualquer ordem) dado o valor verdadeiro atual de cada fato.
    [[nodiscard]] int falseBeliefs(const std::unordered_map<std::string, int>& truth) const;
    [[nodiscard]] std::size_t size() const noexcept { return b_.size(); }
    void forgetAgent(std::uint32_t id);
    void clear() { b_.clear(); }
private:
    friend struct CogIo;
    struct Key { std::uint32_t i, j, k; std::string f; bool operator<(const Key& o) const; };
    std::map<Key, int> b_;   // j = 0 / k = 0 significam "nível não usado"
};

// ───────────── filtro epistêmico duplo-cego ─────────────
/// Afirmação "remédio r ajuda contra patógeno p". Desfechos chegam CEGOS (braço oculto ao avaliador e ao
/// cuidador); só ao fechar o lote (n por braço ≥ nMin) os braços são revelados. Decisão por limites de
/// Hoeffding da diferença de proporções: aceita se LB > 0, rejeita se UB < 0, senão indeciso.
struct TrialArm { int n = 0, success = 0; };
enum class Verdict : std::uint8_t { Indeciso = 0, Aceita, Rejeitada };
struct BlindTrial {
    int remedy = 0, pathogen = 0;
    TrialArm treated, control;
    std::vector<std::pair<std::uint64_t, bool>> sealed;   // (código cego, sucesso) — braço desconhecido
    std::unordered_map<std::uint64_t, bool> key;           // código → tratado? (envelope lacrado)
    Verdict verdict = Verdict::Indeciso;
    double diffLower = -1, diffUpper = 1;
    double naiveBelief = 0.5;                              // crença ingênua com viés de confirmação (comparação)
};
class EpistemicFilter {
public:
    explicit EpistemicFilter(double delta = 0.05, int nMin = 12) : delta_(delta), nMin_(nMin) {}
    /// Registra desfecho. `codeSeed` gera o código cego determinístico.
    void record(int remedy, int pathogen, bool treated, bool success, std::uint64_t codeSeed);
    /// Revela lotes completos e atualiza veredito. Retorna nº de veredictos alterados.
    int unblind();
    [[nodiscard]] const std::vector<BlindTrial>& trials() const noexcept { return trials_; }
    [[nodiscard]] static std::pair<double, double> diffBounds(const TrialArm& t, const TrialArm& c, double delta) noexcept;
private:
    friend struct CogIo;
    BlindTrial& trial(int remedy, int pathogen);
    double delta_; int nMin_;
    std::vector<BlindTrial> trials_;
};

// ───────────── dialetos emergentes ─────────────
inline constexpr int kConcepts = 24;
[[nodiscard]] const char* conceptBase(int c) noexcept;     // forma PT-BR de referência
/// Aplica uma mudança sonora típica do português brasileiro (regra r mod nRegras). Retorna a forma original
/// se a regra não se aplica.
[[nodiscard]] std::string soundShift(const std::string& w, int rule);
[[nodiscard]] int soundShiftRules() noexcept;
[[nodiscard]] int levenshtein(const std::string& a, const std::string& b);

class DialectSystem {
public:
    explicit DialectSystem(int groups = 4);
    /// Rodada do naming game (Baronchelli et al. 2006) entre falante e ouvinte de grupos gs/gl.
    void interact(int gs, int gl, int conceptId, Rng& rng, double innovation);
    [[nodiscard]] std::string dominant(int group, int conceptId) const;
    /// Distância dialetal média normalizada (Levenshtein/len) entre dois grupos.
    [[nodiscard]] double distance(int a, int b) const;
    /// Substitui na frase as palavras-base pelas formas dominantes do grupo.
    [[nodiscard]] std::string dialectize(const std::string& text, int group) const;
    [[nodiscard]] int groups() const noexcept { return static_cast<int>(inv_.size()); }
    [[nodiscard]] int inventorySize(int g, int c) const;
private:
    friend struct CogIo;
    // inventário[g][c] = formas com pesos
    std::vector<std::vector<std::vector<std::pair<std::string, double>>>> inv_;
};

// ───────────── Máquina de Tsetlin ─────────────
class TsetlinMachine {
public:
    TsetlinMachine(int features, int clauses, int threshold, double s, std::uint64_t seed);
    [[nodiscard]] int score(const std::vector<std::uint8_t>& x) const;
    [[nodiscard]] bool predict(const std::vector<std::uint8_t>& x) const { return score(x) >= 0; }
    void update(const std::vector<std::uint8_t>& x, bool y);
    /// Cláusulas positivas mais fortes como texto ("x0 E NÃO x3").
    [[nodiscard]] std::vector<std::string> explain(const std::vector<std::string>& names, int maxClauses) const;
    [[nodiscard]] int features() const noexcept { return f_; }
    [[nodiscard]] int clauses() const noexcept { return c_; }
private:
    friend struct CogIo;
    [[nodiscard]] bool clauseOut(int j, const std::vector<std::uint8_t>& x, bool training) const;
    [[nodiscard]] bool include(int j, int lit) const { return ta_[static_cast<std::size_t>(j * 2 * f_ + lit)] > kStates; }
    int& state(int j, int lit) { return ta_[static_cast<std::size_t>(j * 2 * f_ + lit)]; }
    static constexpr int kStates = 100;
    int f_, c_, t_; double s_; Rng rng_;
    std::vector<int> ta_;   // c × 2f autômatos (literal k: k<f → x_k; k≥f → ¬x_{k−f})
};

// ───────────── GBNF (subconjunto) ─────────────
/// Analisador e verificador de um subconjunto de GBNF do llama.cpp: regras `nome ::= expr`, alternância `|`,
/// sequência, literais "..." com escapes, classes [a-z] e [^...], grupos ( ), sufixos * + ?, comentários #.
class Gbnf {
public:
    Gbnf();
    ~Gbnf();
    Gbnf(Gbnf&&) noexcept;
    Gbnf& operator=(Gbnf&&) noexcept;
    Gbnf(const Gbnf&) = delete;
    Gbnf& operator=(const Gbnf&) = delete;
    static std::optional<Gbnf> parse(const std::string& src, std::string* err);
    [[nodiscard]] bool matches(const std::string& s, const std::string& root = "root") const;
    [[nodiscard]] const std::string& source() const noexcept { return src_; }
    struct Node;
private:
    std::string src_;
    std::vector<std::unique_ptr<Node>> pool_;
    std::unordered_map<std::string, const Node*> rules_;
    friend struct GbnfParser;
};
/// Gramática das falas cognitivas: {"fala":"...","intencao":"avisar|..."}.
[[nodiscard]] const std::string& utteranceGrammar();

// ───────────── laço semântico ─────────────
enum class Intention : std::uint8_t { Nenhuma = 0, Avisar, PedirAjuda, Compartilhar, Consolar, PlanejarCaca, EvitarLugar, Cortejar, Count };
[[nodiscard]] const char* intentionName(Intention i) noexcept;

struct Thought {
    std::int64_t tick = 0;
    std::uint32_t citizen = 0;
    Intention intention = Intention::Nenhuma;
    std::string text;           // fala dialetizada
    bool fromLlm = false;
    bool grammarOk = true;
    int memoriesUsed = 0;
    int dialectGroup = 0;
};

struct CognitionStats {
    std::int64_t episodesStored = 0, dreams = 0, forgotten = 0, thoughts = 0, llmThoughts = 0, grammarRejects = 0;
    int falseBeliefs = 0; double dialectDistance = 0; double tsetlinAccuracy = 0.5; int trialsAccepted = 0, trialsRejected = 0;
};

class CognitionSystem {
public:
    explicit CognitionSystem(std::uint64_t seed);
    /// Um passo horário: lê os registros do mundo da última hora e roda o laço semântico.
    void step(World& w, int everyTicks);
    /// grs_semantic_loop para um cidadão (público para testes).
    Thought grs_semantic_loop(World& w, Citizen& z);
    [[nodiscard]] std::string json(const World& w, std::uint32_t citizenId) const;
    [[nodiscard]] const CognitionStats& stats() const noexcept { return st_; }
    [[nodiscard]] const std::vector<Thought>& recentThoughts() const noexcept { return thoughts_; }
    [[nodiscard]] const std::unordered_map<std::uint32_t, EpisodicMemory>& memories() const noexcept { return mem_; }
    std::unordered_map<std::uint32_t, EpisodicMemory>& memories() noexcept { return mem_; }
    [[nodiscard]] const EpistemicFilter& epistemic() const noexcept { return filter_; }
    [[nodiscard]] const DialectSystem& dialects() const noexcept { return dial_; }
    [[nodiscard]] const TheoryOfMind& tom() const noexcept { return tom_; }
    [[nodiscard]] const TsetlinMachine& tsetlin() const noexcept { return tm_; }
    /// Fatos semânticos e sonhos consolidados no último dia (persistidos em SQLite WAL).
    std::vector<std::pair<std::uint32_t, std::string>> factsToday, dreamsToday;
    void setMemoryCapacity(std::size_t c);
    [[nodiscard]] int groupOf(const World& w, const Citizen& z) const;

    // ───── checkpoint TLV (Lema L9 completo) ─────
    // 0x200 núcleo (RNG, estatísticas, cursores, pensamentos, estados de infecção)
    // 0x201 memória episódica de todos os cidadãos   0x202 fatos semânticos + fila de sonhos
    // 0x203 teoria da mente (crenças de ordem 0–2)   0x204 filtro epistêmico + dialetos
    // 0x205 Máquina de Tsetlin (autômatos ta_, RNG e janela de treino)
    static constexpr std::uint16_t kTagFirst = 0x200, kTagLast = 0x205;
    static constexpr std::uint16_t kIoVersion = 1;
    [[nodiscard]] std::vector<tlv::Record> records() const;
    /// Atômico: decodifica tudo num sistema temporário; só substitui o estado se os 6 registros forem válidos.
    bool applyRecords(const std::vector<tlv::Record>& recs, std::string* err = nullptr);
    /// Bloco autocontido (contêiner GIRA com CRC-32 por registro e global) dentro de outro payload.
    void write(tlv::Writer& w) const;
    bool read(tlv::Reader& r, std::string* err = nullptr);
    /// FNV-1a 64 dos registros (comparação bit a bit de estados cognitivos).
    [[nodiscard]] std::uint64_t stateHash() const;
    /// Após restaurar: alinha os cursores às listas "do dia" do mundo (que vivem no SQLite, não no TLV).
    void rebaseCursors(const World& w);
private:
    friend struct CogIo;
    void perceive(World& w);
    void consolidateNight(World& w);
    Rng rng_;
    std::unordered_map<std::uint32_t, EpisodicMemory> mem_;
    TheoryOfMind tom_;
    EpistemicFilter filter_;
    DialectSystem dial_;
    TsetlinMachine tm_;
    std::optional<Gbnf> grammar_;
    std::vector<Thought> thoughts_;
    CognitionStats st_;
    std::size_t memCap_ = 128;
    std::size_t convSeen_ = 0, logSeen_ = 0, huntSeen_ = 0;
    std::int64_t lastDay_ = -1;
    std::unordered_map<std::uint64_t, std::uint8_t> infPrev_;   // (cidadão, patógeno) → estado anterior
    std::unordered_map<std::uint64_t, bool> treatedFlag_;
    std::vector<std::vector<std::uint8_t>> tmX_; std::vector<bool> tmY_;
    int tmCorrect_ = 0, tmTotal_ = 0;
    std::vector<std::uint8_t> lastFeatures_;
    double lastP_ = 0.0;
};

} // namespace girassol::cog
