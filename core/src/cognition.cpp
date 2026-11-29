// Projeto Girassol v3.1.0 — cognition.cpp (Lote 3)
#include "girassol/detmath.hpp"
#include "girassol/cognition.hpp"

#include "girassol/lifesystems.hpp"
#include "girassol/llm_bridge.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <sstream>
#include <tuple>

namespace girassol::cog {

namespace {
std::string jsonEsc(const std::string& s) {
    std::string o; o.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if (static_cast<unsigned char>(c) < 0x20) o += ' ';
        else o += c;
    }
    return o;
}
const Citizen* findCit(const World& w, std::uint32_t id) {
    for (const auto& z : w.citizens) if (z.id == id) return &z;
    return nullptr;
}
Citizen* findCit(World& w, std::uint32_t id) {
    for (auto& z : w.citizens) if (z.id == id) return &z;
    return nullptr;
}
} // namespace

const char* episodeKindName(EpisodeKind k) noexcept {
    static const char* n[] = {"perigo", "caça", "conversa", "doença", "morte", "nascimento", "obra", "namoro", "descoberta", "sonho"};
    const auto i = static_cast<int>(k);
    return (i >= 0 && i < static_cast<int>(EpisodeKind::Count)) ? n[i] : "?";
}
const char* intentionName(Intention i) noexcept {
    static const char* n[] = {"nenhuma", "avisar", "pedir_ajuda", "compartilhar", "consolar", "planejar_caca", "evitar_lugar", "cortejar"};
    const auto k = static_cast<int>(i);
    return (k >= 0 && k < static_cast<int>(Intention::Count)) ? n[k] : "nenhuma";
}

// ───────────── memória episódica ─────────────
double retention(const Episode& e, std::int64_t now) noexcept {
    const double dt = static_cast<double>(std::max<std::int64_t>(0, now - std::max(e.tick, e.lastRecall)));
    return girassol::dm::exp(-dt / std::max(1.0, e.stabilityH));
}
double retrievalScore(const Episode& e, const Cue& c, std::int64_t now) noexcept {
    double rel = 0.0;
    if (e.kind == c.kind) rel += 0.5;
    const double d = girassol::dm::hypot(static_cast<double>(e.x - c.x), static_cast<double>(e.y - c.y));
    rel += 0.3 * girassol::dm::exp(-d / 4.0);
    if (c.other != 0 && e.other == c.other) rel += 0.2;
    return 0.35 * retention(e, now) + 0.35 * e.importance + 0.30 * rel;
}

void EpisodicMemory::store(Episode e) {
    e.importance = std::clamp(e.importance, 0.0, 1.0);
    e.valence = std::clamp(e.valence, -1.0, 1.0);
    e.arousal = std::clamp(e.arousal, 0.0, 1.0);
    if (e.lastRecall < e.tick) e.lastRecall = e.tick;
    // Episódios emocionalmente intensos são mais estáveis (efeito de excitação na consolidação).
    e.stabilityH = std::max(e.stabilityH, 24.0 * (1.0 + 3.0 * e.arousal * e.importance));
    eps_.push_back(std::move(e));
    if (eps_.size() > cap_) {
        const std::int64_t now = eps_.back().tick;
        auto worst = std::min_element(eps_.begin(), eps_.end() - 1, [&](const Episode& a, const Episode& b) {
            return a.importance * retention(a, now) < b.importance * retention(b, now);
        });
        eps_.erase(worst);
    }
}

std::vector<const Episode*> EpisodicMemory::retrieve(const Cue& c, std::int64_t now, std::size_t k) {
    std::vector<std::pair<double, std::size_t>> sc;
    sc.reserve(eps_.size());
    for (std::size_t i = 0; i < eps_.size(); ++i) sc.emplace_back(retrievalScore(eps_[i], c, now), i);
    std::sort(sc.begin(), sc.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    std::vector<const Episode*> out;
    for (std::size_t i = 0; i < std::min(k, sc.size()); ++i) {
        Episode& e = eps_[sc[i].second];
        e.lastRecall = now;                            // recordar reforça (efeito de teste)
        e.stabilityH *= 1.15;
        out.push_back(&e);
    }
    return out;
}

EpisodicMemory::Consolidation EpisodicMemory::consolidate(std::int64_t now, Rng& rng) {
    Consolidation r;
    if (eps_.empty()) return r;
    std::vector<std::pair<double, std::size_t>> sal;
    for (std::size_t i = 0; i < eps_.size(); ++i)
        if (eps_[i].kind != EpisodeKind::Sonho) sal.emplace_back(eps_[i].importance * retention(eps_[i], now), i);
    std::sort(sal.begin(), sal.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    for (std::size_t i = 0; i < std::min<std::size_t>(3, sal.size()); ++i) {
        Episode& e = eps_[sal[i].second];
        e.stabilityH *= 1.5 + e.importance;            // replay hipocampal → maior estabilidade
        e.lastRecall = now;
        ++r.rehearsed;
    }
    if (sal.size() >= 2) {
        const std::size_t top = std::min<std::size_t>(5, sal.size());
        const std::size_t a = rng.below(static_cast<std::uint32_t>(top));
        std::size_t b = rng.below(static_cast<std::uint32_t>(top));
        if (b == a) b = (a + 1) % top;
        const Episode& ea = eps_[sal[a].second];
        const Episode& eb = eps_[sal[b].second];
        Episode d;
        d.tick = now; d.kind = EpisodeKind::Sonho; d.valence = 0.5 * (ea.valence + eb.valence);
        d.arousal = 0.5 * std::max(ea.arousal, eb.arousal); d.importance = 0.3; d.x = ea.x; d.y = eb.y; d.other = eb.other;
        d.text = std::string("Sonhou com ") + episodeKindName(ea.kind) + " e " + episodeKindName(eb.kind) + ": " +
                 ea.text.substr(0, 48) + " / " + eb.text.substr(0, 48);
        r.dream = d;
    }
    // Fatos semânticos: regularidades de ≥ 2 episódios retidos na mesma região 8×8.
    std::map<std::tuple<int, int, int>, int> cnt;
    for (const auto& e : eps_)
        if (retention(e, now) > 0.2 && (e.kind == EpisodeKind::Perigo || e.kind == EpisodeKind::Caca || e.kind == EpisodeKind::Doenca))
            ++cnt[{static_cast<int>(e.kind), e.x / 8, e.y / 8}];
    for (const auto& [k, n] : cnt)
        if (n >= 2) {
            const auto [kind, rx, ry] = k;
            std::ostringstream o;
            o << "a região (" << rx << "," << ry << ") é ";
            o << (kind == static_cast<int>(EpisodeKind::Perigo) ? "perigosa" : kind == static_cast<int>(EpisodeKind::Caca) ? "boa para caçar" : "de doença");
            o << " (" << n << " lembranças)";
            r.facts.push_back(o.str());
        }
    const auto before = eps_.size();
    std::erase_if(eps_, [&](const Episode& e) { return retention(e, now) < 0.05 && e.importance < 0.6; });
    r.forgotten = static_cast<int>(before - eps_.size());
    if (r.dream) store(*r.dream);
    return r;
}

// ───────────── teoria da mente ─────────────
bool TheoryOfMind::Key::operator<(const Key& o) const { return std::tie(i, j, k, f) < std::tie(o.i, o.j, o.k, o.f); }

void TheoryOfMind::observe(const std::string& f, int v, const std::vector<std::uint32_t>& obs, std::int64_t) {
    for (auto i : obs) {
        b_[{i, 0, 0, f}] = v;
        for (auto j : obs) {
            if (j == i) continue;
            b_[{i, j, 0, f}] = v;
            for (auto k : obs) if (k != j) b_[{i, j, k, f}] = v;
        }
    }
}
void TheoryOfMind::tell(std::uint32_t i, std::uint32_t j, const std::string& f) {
    const auto v = belief(i, f);
    if (!v || i == j) return;
    b_[{j, 0, 0, f}] = *v;
    b_[{j, i, 0, f}] = *v; b_[{i, j, 0, f}] = *v;
    b_[{i, j, i, f}] = *v; b_[{j, i, j, f}] = *v;
}
std::optional<int> TheoryOfMind::belief(std::uint32_t i, const std::string& f) const {
    const auto it = b_.find({i, 0, 0, f}); if (it == b_.end()) return std::nullopt; return it->second;
}
std::optional<int> TheoryOfMind::belief1(std::uint32_t i, std::uint32_t j, const std::string& f) const {
    const auto it = b_.find({i, j, 0, f}); if (it == b_.end()) return std::nullopt; return it->second;
}
std::optional<int> TheoryOfMind::belief2(std::uint32_t i, std::uint32_t j, std::uint32_t k, const std::string& f) const {
    const auto it = b_.find({i, j, k, f}); if (it == b_.end()) return std::nullopt; return it->second;
}
int TheoryOfMind::falseBeliefs(const std::unordered_map<std::string, int>& truth) const {
    int n = 0;
    for (const auto& [k, v] : b_) { const auto t = truth.find(k.f); if (t != truth.end() && t->second != v) ++n; }
    return n;
}
void TheoryOfMind::forgetAgent(std::uint32_t id) {
    std::erase_if(b_, [&](const auto& kv) { return kv.first.i == id || kv.first.j == id || kv.first.k == id; });
}

// ───────────── filtro epistêmico ─────────────
std::pair<double, double> EpistemicFilter::diffBounds(const TrialArm& t, const TrialArm& c, double delta) noexcept {
    if (t.n <= 0 || c.n <= 0) return {-1.0, 1.0};
    const double pt = static_cast<double>(t.success) / t.n, pc = static_cast<double>(c.success) / c.n;
    // Hoeffding em cada braço com δ/4 por cauda (união sobre 4 eventos) ⇒ cobertura conjunta ≥ 1 − δ.
    const double et = std::sqrt(girassol::dm::log(4.0 / delta) / (2.0 * t.n)), ec = std::sqrt(girassol::dm::log(4.0 / delta) / (2.0 * c.n));
    return {std::max(-1.0, (pt - et) - (pc + ec)), std::min(1.0, (pt + et) - (pc - ec))};
}
BlindTrial& EpistemicFilter::trial(int remedy, int pathogen) {
    for (auto& t : trials_) if (t.remedy == remedy && t.pathogen == pathogen) return t;
    trials_.push_back(BlindTrial{});
    trials_.back().remedy = remedy; trials_.back().pathogen = pathogen;
    return trials_.back();
}
void EpistemicFilter::record(int remedy, int pathogen, bool treated, bool success, std::uint64_t codeSeed) {
    BlindTrial& t = trial(remedy, pathogen);
    std::uint64_t z = codeSeed ^ (static_cast<std::uint64_t>(t.sealed.size() + static_cast<std::size_t>(t.treated.n + t.control.n)) * 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL; z ^= z >> 27;
    while (t.key.count(z)) ++z;
    t.sealed.emplace_back(z, success);
    t.key[z] = treated;
    // Observador ingênuo (sem cegamento): só presta atenção a tratados e superestima sucessos (viés de confirmação).
    if (treated) t.naiveBelief = std::clamp(t.naiveBelief + (success ? 0.06 : -0.02), 0.0, 1.0);
}
int EpistemicFilter::unblind() {
    int changed = 0;
    for (auto& t : trials_) {
        int nt = 0, nc = 0;
        for (const auto& [code, s] : t.sealed) (t.key[code] ? nt : nc)++;
        if (nt + t.treated.n < nMin_ || nc + t.control.n < nMin_ || t.sealed.size() < static_cast<std::size_t>(nMin_)) continue;
        for (const auto& [code, s] : t.sealed) {
            TrialArm& arm = t.key[code] ? t.treated : t.control;
            ++arm.n; if (s) ++arm.success;
        }
        t.sealed.clear(); t.key.clear();
        const auto [lb, ub] = diffBounds(t.treated, t.control, delta_);
        t.diffLower = lb; t.diffUpper = ub;
        const Verdict v = lb > 0.0 ? Verdict::Aceita : (ub < 0.05 ? Verdict::Rejeitada : Verdict::Indeciso);
        if (v != t.verdict) { t.verdict = v; ++changed; }
    }
    return changed;
}

// ───────────── dialetos ─────────────
namespace {
const char* const kConceptBase[kConcepts] = {"água", "fogo", "comida", "perigo", "casa", "caçar", "ajudar", "chuva", "rio", "mata", "amigo", "doente",
                                             "remédio", "onça", "peixe", "frio", "calor", "noite", "dia", "criança", "amor", "olhar", "sol", "mestre"};
bool isVowelByte(char c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u'; }
bool isConsonant(char c) { return c >= 'a' && c <= 'z' && !isVowelByte(c); }
std::string replaceFirst(std::string s, const std::string& a, const std::string& b) {
    const auto p = s.find(a); if (p == std::string::npos) return s; s.replace(p, a.size(), b); return s;
}
} // namespace

const char* conceptBase(int c) noexcept { return (c >= 0 && c < kConcepts) ? kConceptBase[c] : "?"; }
int soundShiftRules() noexcept { return 11; }

std::string soundShift(const std::string& w, int rule) {
    if (w.empty()) return w;
    switch (((rule % 11) + 11) % 11) {
        case 0: return replaceFirst(w, "lh", "i");                                   // olhar → oiar (iotização)
        case 1: return (w.size() > 2 && w.back() == 'r') ? w.substr(0, w.size() - 1) : w;   // caçar → caça (apagamento do R final)
        case 2: return (w.size() > 2 && w.back() == 'e') ? w.substr(0, w.size() - 1) + "i" : w;   // doente → doenti
        case 3: return (w.size() > 2 && w.back() == 'o') ? w.substr(0, w.size() - 1) + "u" : w;   // fogo → fogu
        case 4: {                                                                    // mestre → mextre (chiado carioca)
            std::string s = w;
            for (std::size_t i = 0; i + 1 < s.size(); ++i) if (s[i] == 's' && isConsonant(s[i + 1])) { s[i] = 'x'; return s; }
            return s;
        }
        case 5: { std::string s = replaceFirst(w, "ti", "tchi"); return s != w ? s : replaceFirst(w, "di", "dji"); }   // noite → noitchi
        case 6: return replaceFirst(w, "nd", "n");                                   // andando → andano
        case 7: return replaceFirst(w, "ou", "ô");                                   // outro → ôtro
        case 8: return replaceFirst(w, "ei", "ê");                                   // peixe → pêxe
        case 9: {                                                                    // sol → sou (vocalização do L em coda)
            std::string s = w;
            if (s.back() == 'l') { s.back() = 'u'; return s; }
            for (std::size_t i = 0; i + 1 < s.size(); ++i) if (s[i] == 'l' && isConsonant(s[i + 1])) { s[i] = 'u'; return s; }
            return s;
        }
        default: { std::string s = replaceFirst(w, "rr", "h"); return s; }          // R forte velar/glotal
    }
}

int levenshtein(const std::string& a, const std::string& b) {
    std::vector<int> prev(b.size() + 1), cur(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) prev[j] = static_cast<int>(j);
    for (std::size_t i = 1; i <= a.size(); ++i) {
        cur[0] = static_cast<int>(i);
        for (std::size_t j = 1; j <= b.size(); ++j)
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
        std::swap(prev, cur);
    }
    return prev[b.size()];
}

DialectSystem::DialectSystem(int groups) {
    inv_.resize(static_cast<std::size_t>(std::max(1, groups)));
    for (auto& g : inv_) { g.resize(kConcepts); for (int c = 0; c < kConcepts; ++c) g[static_cast<std::size_t>(c)].push_back({kConceptBase[c], 1.0}); }
}
std::string DialectSystem::dominant(int g, int c) const {
    if (g < 0 || g >= groups() || c < 0 || c >= kConcepts) return conceptBase(c);
    const auto& v = inv_[static_cast<std::size_t>(g)][static_cast<std::size_t>(c)];
    if (v.empty()) return conceptBase(c);
    const auto it = std::max_element(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    return it->first;
}
int DialectSystem::inventorySize(int g, int c) const {
    if (g < 0 || g >= groups() || c < 0 || c >= kConcepts) return 0;
    return static_cast<int>(inv_[static_cast<std::size_t>(g)][static_cast<std::size_t>(c)].size());
}
void DialectSystem::interact(int gs, int gl, int c, Rng& rng, double innovation) {
    if (gs < 0 || gl < 0 || gs >= groups() || gl >= groups() || c < 0 || c >= kConcepts) return;
    auto& sv = inv_[static_cast<std::size_t>(gs)][static_cast<std::size_t>(c)];
    auto& lv = inv_[static_cast<std::size_t>(gl)][static_cast<std::size_t>(c)];
    if (sv.empty()) sv.push_back({kConceptBase[c], 1.0});
    // Escolha proporcional a peso² (favorece a forma dominante, mas permite deriva neutra).
    double tot = 0; for (const auto& [f, wt] : sv) tot += wt * wt;
    double r = rng.uniform() * tot; std::size_t pick = 0;
    for (std::size_t i = 0; i < sv.size(); ++i) { r -= sv[i].second * sv[i].second; if (r <= 0) { pick = i; break; } pick = i; }
    std::string word = sv[pick].first;
    if (rng.chance(innovation)) {
        const int rule = static_cast<int>(rng.below(static_cast<std::uint32_t>(soundShiftRules())));
        const std::string nw = soundShift(word, rule);
        if (nw != word) {
            bool found = false; for (auto& [f, wt] : sv) if (f == nw) { found = true; wt += 0.5; }
            if (!found) sv.push_back({nw, sv[pick].second * 0.8});
            word = nw;
        }
    }
    auto reinforce = [&](std::vector<std::pair<std::string, double>>& v) {
        for (auto& [f, wt] : v) wt = (f == word) ? wt + 1.0 : wt * 0.9;
        std::erase_if(v, [](const auto& p) { return p.second < 0.05; });
        double m = 0; for (const auto& p : v) m = std::max(m, p.second);
        if (m > 50.0) for (auto& p : v) p.second *= 50.0 / m;   // normalização (evita crescimento ilimitado)
    };
    const bool listenerKnows = std::any_of(lv.begin(), lv.end(), [&](const auto& p) { return p.first == word; });
    if (listenerKnows) { reinforce(sv); if (&sv != &lv) reinforce(lv); }
    else lv.push_back({word, 0.5});
}
double DialectSystem::distance(int a, int b) const {
    if (a < 0 || b < 0 || a >= groups() || b >= groups()) return 0.0;
    double s = 0;
    for (int c = 0; c < kConcepts; ++c) {
        const std::string x = dominant(a, c), y = dominant(b, c);
        s += static_cast<double>(levenshtein(x, y)) / static_cast<double>(std::max<std::size_t>(1, std::max(x.size(), y.size())));
    }
    return s / kConcepts;
}
std::string DialectSystem::dialectize(const std::string& text, int g) const {
    std::string out; std::string tok;
    auto flush = [&]() {
        if (tok.empty()) return;
        bool done = false;
        for (int c = 0; c < kConcepts && !done; ++c) if (tok == kConceptBase[c]) { out += dominant(g, c); done = true; }
        if (!done) out += tok;
        tok.clear();
    };
    for (char ch : text) {
        const auto u = static_cast<unsigned char>(ch);
        if (std::isalpha(u) || u >= 0x80) tok += ch; else { flush(); out += ch; }
    }
    flush();
    return out;
}

// ───────────── Tsetlin ─────────────
TsetlinMachine::TsetlinMachine(int features, int clauses, int threshold, double s, std::uint64_t seed)
    : f_(std::max(1, features)), c_(std::max(2, clauses + (clauses & 1))), t_(std::max(1, threshold)), s_(std::max(1.0, s)), rng_(seed) {
    ta_.resize(static_cast<std::size_t>(c_ * 2 * f_));
    for (auto& v : ta_) v = rng_.chance(0.5) ? kStates : kStates + 1;
}
bool TsetlinMachine::clauseOut(int j, const std::vector<std::uint8_t>& x, bool training) const {
    bool any = false;
    for (int k = 0; k < f_; ++k) {
        const bool xv = k < static_cast<int>(x.size()) && x[static_cast<std::size_t>(k)];
        if (include(j, k)) { any = true; if (!xv) return false; }
        if (include(j, k + f_)) { any = true; if (xv) return false; }
    }
    return any || training;   // cláusula vazia: 1 no treino, 0 na inferência (Granmo 2018)
}
int TsetlinMachine::score(const std::vector<std::uint8_t>& x) const {
    int v = 0;
    for (int j = 0; j < c_; ++j) if (clauseOut(j, x, false)) v += (j % 2 == 0) ? 1 : -1;
    return v;
}
void TsetlinMachine::update(const std::vector<std::uint8_t>& x, bool y) {
    int v = 0;
    std::vector<bool> out(static_cast<std::size_t>(c_));
    for (int j = 0; j < c_; ++j) { out[static_cast<std::size_t>(j)] = clauseOut(j, x, true); if (out[static_cast<std::size_t>(j)]) v += (j % 2 == 0) ? 1 : -1; }
    v = std::clamp(v, -t_, t_);
    const double pFeedback = y ? (t_ - v) / (2.0 * t_) : (t_ + v) / (2.0 * t_);
    for (int j = 0; j < c_; ++j) {
        if (!rng_.chance(pFeedback)) continue;
        const bool positive = (j % 2 == 0);
        const bool typeI = (y == positive);
        const bool cj = out[static_cast<std::size_t>(j)];
        for (int lit = 0; lit < 2 * f_; ++lit) {
            const bool xv = (lit < f_) ? (x[static_cast<std::size_t>(lit)] != 0) : (x[static_cast<std::size_t>(lit - f_)] == 0);
            int& st = state(j, lit);
            if (typeI) {
                if (cj && xv) { if (rng_.chance((s_ - 1.0) / s_) && st < 2 * kStates) ++st; }
                else { if (rng_.chance(1.0 / s_) && st > 1) --st; }
            } else if (cj && !xv && !include(j, lit)) {
                ++st;   // Tipo II: inclui literal 0 para combater falso positivo
            }
        }
    }
}
std::vector<std::string> TsetlinMachine::explain(const std::vector<std::string>& names, int maxClauses) const {
    std::vector<std::string> out;
    for (int j = 0; j < c_ && static_cast<int>(out.size()) < maxClauses; j += 2) {
        std::string s;
        for (int lit = 0; lit < 2 * f_; ++lit) {
            if (!include(j, lit)) continue;
            const int k = lit % f_;
            const std::string nm = k < static_cast<int>(names.size()) ? names[static_cast<std::size_t>(k)] : ("x" + std::to_string(k));
            if (!s.empty()) s += " E ";
            s += (lit >= f_ ? "NÃO " : "") + nm;
        }
        if (!s.empty()) out.push_back(s);
    }
    return out;
}

// ───────────── GBNF ─────────────
struct Gbnf::Node {
    enum class K { Lit, Class, Ref, Seq, Alt, Rep } k = K::Lit;
    std::string lit;
    std::vector<std::pair<unsigned char, unsigned char>> ranges; bool negated = false;
    std::string ref;
    std::vector<const Node*> kids;
    int minRep = 0, maxRep = -1;
};

Gbnf::Gbnf() = default;
Gbnf::~Gbnf() = default;
Gbnf::Gbnf(Gbnf&&) noexcept = default;
Gbnf& Gbnf::operator=(Gbnf&&) noexcept = default;

struct GbnfParser {
    const std::string& s; std::size_t i = 0; Gbnf& g; std::string err;
    GbnfParser(const std::string& src, Gbnf& gg) : s(src), g(gg) {}
    Gbnf::Node* make() { g.pool_.push_back(std::make_unique<Gbnf::Node>()); return g.pool_.back().get(); }
    void ws() {
        while (i < s.size()) {
            if (s[i] == '#') { while (i < s.size() && s[i] != '\n') ++i; }
            else if (std::isspace(static_cast<unsigned char>(s[i]))) ++i;
            else break;
        }
    }
    static bool nameChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'; }
    std::string name() { const std::size_t b = i; while (i < s.size() && nameChar(s[i])) ++i; return s.substr(b, i - b); }
    bool atRuleStart() {
        const std::size_t save = i; ws();
        const std::size_t b = i; while (i < s.size() && nameChar(s[i])) ++i;
        bool r = i > b; ws();
        r = r && s.compare(i, 3, "::=") == 0;
        i = save; return r;
    }
    int esc() {
        if (i >= s.size()) return -1;
        const char c = s[i++];
        switch (c) {
            case 'n': return '\n'; case 't': return '\t'; case 'r': return '\r'; case '\\': return '\\'; case '"': return '"';
            case ']': return ']'; case '[': return '['; case '-': return '-';
            case 'x': {
                if (i + 2 > s.size()) return -1;
                const int v = std::stoi(s.substr(i, 2), nullptr, 16); i += 2; return v;
            }
            default: return static_cast<unsigned char>(c);
        }
    }
    const Gbnf::Node* primary() {
        ws();
        if (i >= s.size()) { err = "fim inesperado"; return nullptr; }
        if (s[i] == '"') {
            ++i; auto* n = make(); n->k = Gbnf::Node::K::Lit;
            while (i < s.size() && s[i] != '"') {
                if (s[i] == '\\') { ++i; const int c = esc(); if (c < 0) { err = "escape invalido"; return nullptr; } n->lit += static_cast<char>(c); }
                else n->lit += s[i++];
            }
            if (i >= s.size()) { err = "literal sem fechamento"; return nullptr; }
            ++i; return n;
        }
        if (s[i] == '[') {
            ++i; auto* n = make(); n->k = Gbnf::Node::K::Class;
            if (i < s.size() && s[i] == '^') { n->negated = true; ++i; }
            while (i < s.size() && s[i] != ']') {
                int a = (s[i] == '\\') ? (++i, esc()) : static_cast<unsigned char>(s[i++]);
                int b = a;
                if (i + 1 < s.size() && s[i] == '-' && s[i + 1] != ']') { ++i; b = (s[i] == '\\') ? (++i, esc()) : static_cast<unsigned char>(s[i++]); }
                if (a < 0 || b < 0 || b < a) { err = "classe invalida"; return nullptr; }
                n->ranges.emplace_back(static_cast<unsigned char>(a), static_cast<unsigned char>(b));
            }
            if (i >= s.size()) { err = "classe sem fechamento"; return nullptr; }
            ++i; return n;
        }
        if (s[i] == '(') {
            ++i; const Gbnf::Node* e = alt(); ws();
            if (!e || i >= s.size() || s[i] != ')') { if (err.empty()) err = "parentese sem fechamento"; return nullptr; }
            ++i; return e;
        }
        if (nameChar(s[i])) { auto* n = make(); n->k = Gbnf::Node::K::Ref; n->ref = name(); return n; }
        err = std::string("caractere inesperado '") + s[i] + "'"; return nullptr;
    }
    const Gbnf::Node* postfix() {
        const Gbnf::Node* p = primary();
        if (!p) return nullptr;
        while (i < s.size() && (s[i] == '*' || s[i] == '+' || s[i] == '?')) {
            auto* r = make(); r->k = Gbnf::Node::K::Rep; r->kids = {p};
            r->minRep = s[i] == '+' ? 1 : 0; r->maxRep = s[i] == '?' ? 1 : -1;
            ++i; p = r;
        }
        return p;
    }
    const Gbnf::Node* seq() {
        auto* n = make(); n->k = Gbnf::Node::K::Seq;
        while (true) {
            ws();
            if (i >= s.size() || s[i] == '|' || s[i] == ')' || atRuleStart()) break;
            const Gbnf::Node* p = postfix();
            if (!p) return nullptr;
            n->kids.push_back(p);
        }
        return n;
    }
    const Gbnf::Node* alt() {
        auto* n = make(); n->k = Gbnf::Node::K::Alt;
        const Gbnf::Node* a = seq(); if (!a) return nullptr; n->kids.push_back(a);
        while (true) {
            ws();
            if (i < s.size() && s[i] == '|') { ++i; const Gbnf::Node* b = seq(); if (!b) return nullptr; n->kids.push_back(b); }
            else break;
        }
        return n;
    }
    bool rules() {
        while (true) {
            ws();
            if (i >= s.size()) return true;
            const std::string nm = name();
            if (nm.empty()) { err = "nome de regra esperado"; return false; }
            ws();
            if (s.compare(i, 3, "::=") != 0) { err = "'::=' esperado apos " + nm; return false; }
            i += 3;
            const Gbnf::Node* e = alt();
            if (!e) return false;
            g.rules_[nm] = e;
        }
    }
};

std::optional<Gbnf> Gbnf::parse(const std::string& src, std::string* err) {
    Gbnf g; g.src_ = src;
    GbnfParser p(g.src_, g);
    if (!p.rules()) { if (err) *err = p.err; return std::nullopt; }
    // Toda referência precisa existir.
    for (const auto& n : g.pool_)
        if (n->k == Node::K::Ref && !g.rules_.count(n->ref)) { if (err) *err = "regra indefinida: " + n->ref; return std::nullopt; }
    if (!g.rules_.count("root")) { if (err) *err = "regra root ausente"; return std::nullopt; }
    return g;
}

namespace {
using NodeT = Gbnf::Node;
void matchNode(const NodeT* n, const std::string& s, std::size_t pos, const std::unordered_map<std::string, const NodeT*>& rules,
               int depth, std::set<std::size_t>& out) {
    if (depth > 400) return;   // proteção contra recursão à esquerda / pilha
    switch (n->k) {
        case NodeT::K::Lit:
            if (s.compare(pos, n->lit.size(), n->lit) == 0) out.insert(pos + n->lit.size());
            return;
        case NodeT::K::Class: {
            if (pos >= s.size()) return;
            const auto c = static_cast<unsigned char>(s[pos]);
            bool in = false; for (const auto& [a, b] : n->ranges) if (c >= a && c <= b) { in = true; break; }
            if (in != n->negated) out.insert(pos + 1);
            return;
        }
        case NodeT::K::Ref: matchNode(rules.at(n->ref), s, pos, rules, depth + 1, out); return;
        case NodeT::K::Alt: for (const auto* k : n->kids) matchNode(k, s, pos, rules, depth + 1, out); return;
        case NodeT::K::Seq: {
            std::set<std::size_t> cur = {pos};
            for (const auto* k : n->kids) {
                std::set<std::size_t> nx;
                for (auto p : cur) matchNode(k, s, p, rules, depth + 1, nx);
                cur.swap(nx);
                if (cur.empty()) return;
            }
            out.insert(cur.begin(), cur.end());
            return;
        }
        case NodeT::K::Rep: {
            std::set<std::size_t> seen, cur = {pos};
            if (n->minRep == 0) out.insert(pos);
            int count = 0;
            while (!cur.empty() && (n->maxRep < 0 || count < n->maxRep)) {
                std::set<std::size_t> nx;
                for (auto p : cur) matchNode(n->kids[0], s, p, rules, depth + 1, nx);
                ++count;
                std::set<std::size_t> fresh;
                for (auto p : nx) if (seen.insert(p).second) fresh.insert(p);
                if (count >= n->minRep) out.insert(nx.begin(), nx.end());
                cur.swap(fresh);
            }
            return;
        }
    }
}
} // namespace

bool Gbnf::matches(const std::string& s, const std::string& root) const {
    const auto it = rules_.find(root);
    if (it == rules_.end()) return false;
    std::set<std::size_t> out;
    matchNode(it->second, s, 0, rules_, 0, out);
    return out.count(s.size()) > 0;
}

const std::string& utteranceGrammar() {
    static const std::string g =
        "# Fala cognitiva do Girassol (Lote 3)\n"
        "root ::= \"{\\\"fala\\\":\\\"\" fala \"\\\",\\\"intencao\\\":\\\"\" intencao \"\\\"}\"\n"
        "fala ::= ch ch*\n"
        "ch ::= [^\"\\\\\\x00-\\x1f]\n"
        "intencao ::= \"avisar\" | \"pedir_ajuda\" | \"compartilhar\" | \"consolar\" | \"planejar_caca\" | \"evitar_lugar\" | \"cortejar\" | \"nenhuma\"\n";
    return g;
}

// ───────────── sistema cognitivo ─────────────
namespace {
int conceptForTopic(const std::string& t) {
    static const std::pair<const char*, int> m[] = {{"fome", 2}, {"sede", 0}, {"clima", 7}, {"evento", 3}, {"caça", 5}, {"construção", 4},
                                                   {"doença", 11}, {"namoro", 20}, {"descoberta", 23}, {"animais", 13}, {"curiosidade", 21},
                                                   {"conflito", 3}, {"apoio", 6}, {"saudação", 10}};
    for (const auto& [k, v] : m) if (t == k) return v;
    return 10;
}
constexpr const char* kTmNames[] = {"chuva forte", "vento forte", "pressão caindo", "muitas nuvens", "ar úmido", "calor", "frio", "noite"};
constexpr int kTmFeatures = 8;
} // namespace

CognitionSystem::CognitionSystem(std::uint64_t seed) : rng_(seed ^ 0xC0617710ULL), dial_(4), tm_(kTmFeatures, 20, 15, 3.9, seed ^ 0x75E71171ULL) {
    std::string err;
    grammar_ = Gbnf::parse(utteranceGrammar(), &err);
}

void CognitionSystem::setMemoryCapacity(std::size_t c) { memCap_ = std::max<std::size_t>(8, c); for (auto& [id, m] : mem_) m.setCapacity(memCap_); }  // det-ok: operação por elemento, independente da ordem

int CognitionSystem::groupOf(const World& w, const Citizen& z) const {
    int x = z.x, y = z.y;
    if (z.homeId >= 0) for (const auto& s : w.structures) if (static_cast<std::int32_t>(s.id) == z.homeId) { x = s.x; y = s.y; break; }
    const int n = std::max(2, w.side());
    return std::clamp(x * 2 / n, 0, 1) + 2 * std::clamp(y * 2 / n, 0, 1);
}

void CognitionSystem::perceive(World& w) {
    if (w.day() != lastDay_) { lastDay_ = w.day(); }
    if (w.conversationsToday.size() < convSeen_) convSeen_ = 0;
    if (w.logToday.size() < logSeen_) logSeen_ = 0;
    if (w.huntStagesToday.size() < huntSeen_) huntSeen_ = 0;
    auto mem = [&](std::uint32_t id) -> EpisodicMemory& {
        auto it = mem_.find(id);
        if (it == mem_.end()) it = mem_.emplace(id, EpisodicMemory(memCap_)).first;
        return it->second;
    };
    for (; convSeen_ < w.conversationsToday.size(); ++convSeen_) {
        const auto& c = w.conversationsToday[convSeen_];
        const Citizen* s = findCit(w, c.speaker); const Citizen* l = findCit(w, c.listener);
        if (!s || !l) continue;
        const bool danger = c.topic == "evento" || c.topic == "conflito";
        for (const Citizen* a : {s, l}) {
            Episode e; e.tick = c.tick; e.kind = EpisodeKind::Conversa; e.valence = danger ? -0.2 : 0.3; e.arousal = danger ? 0.6 : 0.2;
            e.importance = danger ? 0.5 : 0.2; e.x = a->x; e.y = a->y; e.other = (a == s) ? l->id : s->id; e.text = c.text.substr(0, 120);
            mem(a->id).store(e); ++st_.episodesStored;
        }
        dial_.interact(groupOf(w, *s), groupOf(w, *l), conceptForTopic(c.topic), rng_, 0.02);
        // Comunicação propaga crenças (teoria da mente): o falante conta o perigo mais recente que conhece.
        const auto& eps = mem(s->id).episodes();
        for (auto it = eps.rbegin(); it != eps.rend(); ++it)
            if (it->kind == EpisodeKind::Perigo) { tom_.tell(s->id, l->id, "evento:" + std::to_string(it->other)); break; }
    }
    for (; logSeen_ < w.logToday.size(); ++logSeen_) {
        const auto& L = w.logToday[logSeen_];
        const Citizen* actor = findCit(w, L.actor);
        EpisodeKind k; double val = 0, imp = 0;
        switch (L.kind) {
            case LogKind::Morte: k = EpisodeKind::Morte; val = -0.9; imp = 0.9; break;
            case LogKind::Nascimento: k = EpisodeKind::Nascimento; val = 0.8; imp = 0.8; break;
            case LogKind::Descoberta: k = EpisodeKind::Descoberta; val = 0.6; imp = 0.6; break;
            case LogKind::Construcao: k = EpisodeKind::Obra; val = 0.4; imp = 0.35; break;
            case LogKind::Namoro: k = EpisodeKind::Namoro; val = 0.7; imp = 0.6; break;
            case LogKind::Doenca: k = EpisodeKind::Doenca; val = -0.5; imp = 0.5; break;
            default: continue;
        }
        if (!actor) continue;
        for (const auto& z : w.citizens) {
            if (!z.alive) continue;
            const bool self = z.id == actor->id;
            const int d = std::max(std::abs(z.x - actor->x), std::abs(z.y - actor->y));
            if (!self && d > 4) continue;
            Episode e; e.tick = L.tick; e.kind = k; e.valence = val; e.arousal = std::abs(val); e.importance = self ? imp : imp * 0.7;
            e.x = actor->x; e.y = actor->y; e.other = self ? 0 : actor->id; e.text = L.text.substr(0, 120);
            mem(z.id).store(e); ++st_.episodesStored;
        }
    }
    for (; huntSeen_ < w.huntStagesToday.size(); ++huntSeen_) {
        const auto& h = w.huntStagesToday[huntSeen_];
        if (h.phase != HuntPhase::Abate && h.phase != HuntPhase::Transporte) continue;
        Episode e; e.tick = h.tick; e.kind = EpisodeKind::Caca; e.valence = 0.5; e.arousal = 0.7; e.importance = h.phase == HuntPhase::Abate ? 0.6 : 0.3;
        e.x = h.x; e.y = h.y; e.text = h.detail.substr(0, 120);
        mem(h.hunter).store(e); ++st_.episodesStored;
    }
    // Alertas de perigo da hora → episódios + crença compartilhada entre co-observadores.
    std::unordered_map<std::int64_t, std::vector<std::uint32_t>> byEvent;
    for (const auto& z : w.citizens) if (z.alive && z.alertEventId >= 0) byEvent[z.alertEventId].push_back(z.id);
    std::vector<std::int64_t> evKeys;
    for (const auto& kv : byEvent) evKeys.push_back(kv.first);  // det-ok: ordenado logo abaixo
    std::sort(evKeys.begin(), evKeys.end());
    for (const auto eid : evKeys) {
        auto& ids = byEvent[eid];
        const std::string fact = "evento:" + std::to_string(eid);
        const WeatherEvent* ev = nullptr; for (const auto& e : w.events) if (static_cast<std::int64_t>(e.id) == eid) { ev = &e; break; }
        std::vector<std::uint32_t> fresh;
        for (auto id : ids) if (tom_.belief(id, fact) != std::optional<int>(1)) fresh.push_back(id);
        if (fresh.empty()) continue;
        // Co-presença: só se tornam "mutuamente cientes" os que estão a ≤ 3 células uns dos outros (agrupamento guloso).
        std::vector<bool> used(fresh.size(), false);
        for (std::size_t a = 0; a < fresh.size(); ++a) {
            if (used[a]) continue;
            const Citizen* za = findCit(w, fresh[a]);
            std::vector<std::uint32_t> grp = {fresh[a]}; used[a] = true;
            for (std::size_t b = a + 1; b < fresh.size(); ++b) {
                const Citizen* zb = findCit(w, fresh[b]);
                if (!used[b] && za && zb && std::max(std::abs(za->x - zb->x), std::abs(za->y - zb->y)) <= 3) { grp.push_back(fresh[b]); used[b] = true; }
            }
            if (grp.size() > 24) grp.resize(24);   // limita custo O(n³) da 2ª ordem
            tom_.observe(fact, 1, grp, w.tick());
        }
        for (auto id : fresh) {
            const Citizen* z = findCit(w, id);
            if (!z) continue;
            Episode e; e.tick = w.tick(); e.kind = EpisodeKind::Perigo; e.valence = -0.7; e.arousal = 0.9; e.importance = 0.75;
            e.x = ev ? static_cast<int>(ev->x) : z->x; e.y = ev ? static_cast<int>(ev->y) : z->y; e.other = static_cast<std::uint32_t>(eid);
            e.text = std::string("alerta: ") + (ev ? weatherEventName(ev->type) : "evento") + " (" + channelName(z->alertChannel) + ")";
            mem(id).store(e); ++st_.episodesStored;
        }
    }
    // Filtro epistêmico: desfechos de infecção (tratado vs não tratado) entram como registros cegos.
    for (const auto& z : w.citizens) {
        for (int p = 0; p < kPathogens; ++p) {
            const std::uint64_t key = (static_cast<std::uint64_t>(z.id) << 4) | static_cast<std::uint64_t>(p);
            const auto st = static_cast<std::uint8_t>(z.inf[static_cast<std::size_t>(p)].st);
            const auto it = infPrev_.find(key);
            const std::uint8_t prev = it == infPrev_.end() ? 0 : it->second;
            if (st == static_cast<std::uint8_t>(InfState::I) && z.inf[static_cast<std::size_t>(p)].drug > 0.0f) treatedFlag_[key] = true;
            const bool wasI = prev == static_cast<std::uint8_t>(InfState::I);
            if (wasI && (!z.alive || st != static_cast<std::uint8_t>(InfState::I))) {
                const bool success = z.alive && st == static_cast<std::uint8_t>(InfState::R);
                filter_.record(pathogenTable()[static_cast<std::size_t>(p)].remedy, p, treatedFlag_[key], success, key ^ static_cast<std::uint64_t>(w.tick()));
                treatedFlag_.erase(key);
            }
            if (!z.alive) infPrev_.erase(key); else infPrev_[key] = st;
        }
    }
}

Thought CognitionSystem::grs_semantic_loop(World& w, Citizen& z) {
    Thought t; t.tick = w.tick(); t.citizen = z.id; t.dialectGroup = groupOf(w, z);
    auto& mem = mem_.try_emplace(z.id, EpisodicMemory(memCap_)).first->second;
    // (2) avaliação da situação → pista de recuperação
    Cue cue; cue.x = z.x; cue.y = z.y;
    std::string fact;
    if (z.alertEventId >= 0) { cue.kind = EpisodeKind::Perigo; fact = "evento:" + std::to_string(z.alertEventId); }
    else if (z.sickness > 0.3) cue.kind = EpisodeKind::Doenca;
    else if (z.hunt.phase != HuntPhase::Nenhuma) cue.kind = EpisodeKind::Caca;
    else if (z.grief > 0.3) cue.kind = EpisodeKind::Morte;
    else cue.kind = EpisodeKind::Conversa;
    // (3) recuperação
    const auto recalled = mem.retrieve(cue, w.tick(), 3);
    t.memoriesUsed = static_cast<int>(recalled.size());
    // (4) teoria da mente: alguém próximo que (eu creio que) não sabe do perigo?
    Citizen* unaware = nullptr; Citizen* grieving = nullptr; Citizen* crush = nullptr;
    for (auto& o : w.citizens) {
        if (!o.alive || o.id == z.id) continue;
        const int d = std::max(std::abs(o.x - z.x), std::abs(o.y - z.y));
        if (d > 3) continue;
        if (!fact.empty() && !tom_.belief1(z.id, o.id, fact)) unaware = unaware ? unaware : &o;
        if (o.grief > 0.4 && !grieving) grieving = &o;
    }
    for (const auto& a : z.affinities) if (a.status == RomanceStatus::Interesse) { crush = findCit(w, a.other); if (crush && !crush->alive) crush = nullptr; break; }
    // (5) intenção
    double dangerMemory = 0;
    for (const auto* e : recalled) if (e->kind == EpisodeKind::Perigo) dangerMemory = std::max(dangerMemory, retrievalScore(*e, cue, w.tick()));
    if (!fact.empty() && unaware) t.intention = Intention::Avisar;
    else if (z.sickness > 0.5 || z.wound > 0.5) t.intention = Intention::PedirAjuda;
    else if (grieving) t.intention = Intention::Consolar;
    else if (z.hunt.phase != HuntPhase::Nenhuma || z.gutKcal < 300) t.intention = Intention::PlanejarCaca;
    else if (dangerMemory > 0.6) t.intention = Intention::EvitarLugar;
    else if (crush) t.intention = Intention::Cortejar;
    else if (z.knowledge != 0) t.intention = Intention::Compartilhar;
    // (6) fala: LLM com gramática GBNF quando disponível; senão modelo determinístico. Sempre revalidada.
    std::string base;
    switch (t.intention) {
        case Intention::Avisar: base = "perigo perto do rio, venha para casa"; break;
        case Intention::PedirAjuda: base = "estou doente, preciso de remédio, me ajudar"; break;
        case Intention::Consolar: base = "estou contigo, amigo, a noite passa"; break;
        case Intention::PlanejarCaca: base = "vamos caçar na mata antes da chuva"; break;
        case Intention::EvitarLugar: base = "não volto àquele lugar, lembro do perigo"; break;
        case Intention::Cortejar: base = "quer olhar o sol comigo no fim do dia"; break;
        case Intention::Compartilhar: base = "aprendi a fazer fogo e remédio, posso ensinar"; break;
        default: base = "dia calmo, água e comida bastam"; break;
    }
    if (!recalled.empty() && t.intention != Intention::Nenhuma) base += "; lembro: " + std::string(episodeKindName(recalled[0]->kind));
    std::string spoken = base;
    if (w.llm_ && w.llm_->ready() && grammar_ && rng_.chance(0.25)) {
        std::ostringstream pr;
        pr << "<|im_start|>system\nVocê é " << z.name << ", habitante de uma aldeia. Responda só com JSON {\"fala\":...,\"intencao\":...}.<|im_end|>\n"
           << "<|im_start|>user\nIntenção: " << intentionName(t.intention) << ". Ideia: " << base << "<|im_end|>\n<|im_start|>assistant\n";
        const auto out = w.llm_->generateConstrained(pr.str(), utteranceGrammar(), 64, static_cast<std::uint64_t>(w.tick()) * 131u + z.id);
        if (out && out->size() <= 400 && grammar_->matches(*out)) {
            const auto p = out->find("\"fala\":\"");
            const auto q = out->find("\",\"intencao\"");
            if (p != std::string::npos && q != std::string::npos && q > p + 8) { spoken = out->substr(p + 8, q - p - 8); t.fromLlm = true; ++st_.llmThoughts; }
        } else { t.grammarOk = false; ++st_.grammarRejects; }
    }
    // valida a fala final pela própria gramática (garantia de forma para a UI e para o SQLite)
    if (grammar_) {
        const std::string wrapped = std::string("{\"fala\":\"") + spoken + "\",\"intencao\":\"" + intentionName(t.intention) + "\"}";
        if (!grammar_->matches(wrapped)) { spoken = base; t.fromLlm = false; }
    }
    t.text = dial_.dialectize(spoken, t.dialectGroup);
    if (t.intention == Intention::Avisar && unaware) tom_.tell(z.id, unaware->id, fact);
    ++st_.thoughts;
    return t;
}

void CognitionSystem::consolidateNight(World& w) {
    for (auto& z : w.citizens) {
        if (!z.alive) continue;
        auto it = mem_.find(z.id);
        if (it == mem_.end()) continue;
        auto r = it->second.consolidate(w.tick(), rng_);
        st_.forgotten += r.forgotten;
        if (r.dream) { ++st_.dreams; dreamsToday.emplace_back(z.id, r.dream->text); }
        for (auto& f : r.facts) factsToday.emplace_back(z.id, std::move(f));
    }
    // Remove memórias de cidadãos mortos (o histórico já está no SQLite).
    std::vector<std::uint32_t> dead;
    for (const auto& [id, m] : mem_) { const Citizen* z = findCit(w, id); if (!z || !z->alive) dead.push_back(id); }  // det-ok: a remoção abaixo é por id; dead é ordenado
    std::sort(dead.begin(), dead.end());
    for (auto id : dead) { mem_.erase(id); tom_.forgetAgent(id); }
    if (dreamsToday.size() > 512) dreamsToday.erase(dreamsToday.begin(), dreamsToday.end() - 512);
    if (factsToday.size() > 512) factsToday.erase(factsToday.begin(), factsToday.end() - 512);
}

void CognitionSystem::step(World& w, int everyTicks) {
    perceive(w);
    // Tsetlin: prevê "evento perigoso ativo daqui a 6 h" a partir do tempo médio na aldeia.
    {
        double rain = 0, wind = 0, cloud = 0, rh = 0, T = 0, dp = 0; int n = 0;
        for (const auto& z : w.citizens) {
            if (!z.alive) continue;
            const Cell& c = w.cell(z.x, z.y);
            rain += c.precipMmH; wind += girassol::dm::hypot(c.u, c.v); cloud += c.cloudFrac; rh += climate_math::relativeHumidity(c.q, c.T, c.p); T += c.T; dp += c.p; ++n;
        }
        if (n > 0) {
            rain /= n; wind /= n; cloud /= n; rh /= n; T /= n; dp /= n;
            std::vector<std::uint8_t> x = {static_cast<std::uint8_t>(rain > 5.0), static_cast<std::uint8_t>(wind > 10.0),
                                           static_cast<std::uint8_t>(lastP_ > 0 && dp < lastP_ - 30.0), static_cast<std::uint8_t>(cloud > 0.7),
                                           static_cast<std::uint8_t>(rh > 0.85), static_cast<std::uint8_t>(T > 305.0), static_cast<std::uint8_t>(T < 285.0),
                                           static_cast<std::uint8_t>(w.hourOfDay() < 6 || w.hourOfDay() > 18)};
            lastP_ = dp;
            bool danger = false;
            for (const auto& e : w.events) if (e.active && isDangerous(e.type)) { danger = true; break; }
            tmX_.push_back(x); tmY_.push_back(false);
            if (tmX_.size() > 6) {
                const auto& x6 = tmX_.front();
                const bool pred = tm_.predict(x6);
                tmCorrect_ += (pred == danger); ++tmTotal_;
                tm_.update(x6, danger);
                tmX_.erase(tmX_.begin()); tmY_.erase(tmY_.begin());
            }
            lastFeatures_ = x;
            if (tmTotal_ > 0) st_.tsetlinAccuracy = static_cast<double>(tmCorrect_) / tmTotal_;
        }
    }
    // Laço semântico a cada `everyTicks` horas (orçamento da biosfera), um subconjunto rotativo de cidadãos.
    if (everyTicks < 1) everyTicks = 1;
    if (w.tick() % everyTicks == 0) {
        int budget = 8;
        const std::size_t n = w.citizens.size();
        for (std::size_t k = 0; k < n && budget > 0; ++k) {
            Citizen& z = w.citizens[(static_cast<std::size_t>(w.tick()) + k) % n];
            if (!z.alive) continue;
            Thought th = grs_semantic_loop(w, z);
            thoughts_.push_back(std::move(th));
            --budget;
        }
        if (thoughts_.size() > 64) thoughts_.erase(thoughts_.begin(), thoughts_.end() - 64);
    }
    if (w.hourOfDay() == 3.0) consolidateNight(w);
    if (w.hourOfDay() == 0.0) {
        const int changed = filter_.unblind();
        (void)changed;
        st_.trialsAccepted = 0; st_.trialsRejected = 0;
        for (const auto& t : filter_.trials()) { st_.trialsAccepted += t.verdict == Verdict::Aceita; st_.trialsRejected += t.verdict == Verdict::Rejeitada; }
    }
    // Métricas de ToM: crenças falsas sobre eventos (verdade: ativo = 1, inexistente/encerrado = 0).
    if (w.tick() % 6 == 0) {
        std::unordered_map<std::string, int> truth;
        for (const auto& e : w.events) truth["evento:" + std::to_string(e.id)] = e.active ? 1 : 0;
        st_.falseBeliefs = tom_.falseBeliefs(truth);
        double d = 0; int m = 0;
        for (int a = 0; a < dial_.groups(); ++a) for (int b = a + 1; b < dial_.groups(); ++b) { d += dial_.distance(a, b); ++m; }
        st_.dialectDistance = m ? d / m : 0.0;
        if (tom_.size() > 200000) tom_.clear();   // teto de memória (tier 2 GB)
    }
}

std::string CognitionSystem::json(const World& w, std::uint32_t id) const {
    std::ostringstream o; o.setf(std::ios::fixed); o.precision(3);
    o << "{\"episodes\":" << st_.episodesStored << ",\"dreams\":" << st_.dreams << ",\"forgotten\":" << st_.forgotten << ",\"thoughts\":" << st_.thoughts
      << ",\"llmThoughts\":" << st_.llmThoughts << ",\"grammarRejects\":" << st_.grammarRejects << ",\"falseBeliefs\":" << st_.falseBeliefs
      << ",\"tomBeliefs\":" << tom_.size() << ",\"dialectDistance\":" << st_.dialectDistance << ",\"tsetlinAccuracy\":" << st_.tsetlinAccuracy;
    o << ",\"tsetlinRules\":[";
    const auto rules = tm_.explain(std::vector<std::string>(std::begin(kTmNames), std::end(kTmNames)), 4);
    for (std::size_t i = 0; i < rules.size(); ++i) o << (i ? "," : "") << '"' << jsonEsc(rules[i]) << '"';
    o << "],\"dialects\":[";
    for (int g = 0; g < dial_.groups(); ++g) {
        o << (g ? "," : "") << "{\"group\":" << g << ",\"agua\":\"" << jsonEsc(dial_.dominant(g, 0)) << "\",\"noite\":\"" << jsonEsc(dial_.dominant(g, 17))
          << "\",\"mestre\":\"" << jsonEsc(dial_.dominant(g, 23)) << "\",\"olhar\":\"" << jsonEsc(dial_.dominant(g, 21)) << "\"}";
    }
    o << "],\"trials\":[";
    bool first = true;
    for (const auto& t : filter_.trials()) {
        o << (first ? "" : ",") << "{\"pathogen\":\"" << pathogenTable()[static_cast<std::size_t>(std::clamp(t.pathogen, 0, kPathogens - 1))].nome
          << "\",\"remedy\":" << t.remedy << ",\"nT\":" << t.treated.n << ",\"nC\":" << t.control.n << ",\"sealed\":" << t.sealed.size()
          << ",\"lb\":" << t.diffLower << ",\"ub\":" << t.diffUpper << ",\"verdict\":\""
          << (t.verdict == Verdict::Aceita ? "aceita" : t.verdict == Verdict::Rejeitada ? "rejeitada" : "indeciso") << "\",\"naive\":" << t.naiveBelief << "}";
        first = false;
    }
    o << "],\"recentThoughts\":[";
    const std::size_t start = thoughts_.size() > 12 ? thoughts_.size() - 12 : 0;
    first = true;
    for (std::size_t i = thoughts_.size(); i-- > start;) {
        const auto& t = thoughts_[i];
        if (id != 0 && t.citizen != id) continue;
        const Citizen* z = findCit(w, t.citizen);
        o << (first ? "" : ",") << "{\"tick\":" << t.tick << ",\"citizen\":" << t.citizen << ",\"name\":\"" << jsonEsc(z ? z->name : "?")
          << "\",\"intention\":\"" << intentionName(t.intention) << "\",\"text\":\"" << jsonEsc(t.text) << "\",\"llm\":" << (t.fromLlm ? "true" : "false")
          << ",\"group\":" << t.dialectGroup << ",\"memories\":" << t.memoriesUsed << "}";
        first = false;
    }
    o << "]";
    if (id != 0) {
        o << ",\"memory\":[";
        const auto it = mem_.find(id);
        if (it != mem_.end()) {
            const auto& eps = it->second.episodes();
            const std::size_t b = eps.size() > 10 ? eps.size() - 10 : 0;
            for (std::size_t i = eps.size(); i-- > b;) {
                const auto& e = eps[i];
                o << (i + 1 == eps.size() ? "" : ",") << "{\"tick\":" << e.tick << ",\"kind\":\"" << episodeKindName(e.kind) << "\",\"importance\":" << e.importance
                  << ",\"retention\":" << retention(e, w.tick()) << ",\"text\":\"" << jsonEsc(e.text) << "\"}";
            }
        }
        o << "]";
    }
    o << "}";
    return o.str();
}

} // namespace girassol::cog
