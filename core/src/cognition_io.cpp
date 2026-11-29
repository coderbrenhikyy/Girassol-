// Girassol 3.1.0 — Lote 3 (fechamento da pendência C): checkpoint TLV completo da cognição.
//
// Lema L9 (forma final). Seja S o estado cognitivo (memória episódica, fatos semânticos, fila de sonhos,
// teoria da mente, filtro epistêmico, dialetos e a Máquina de Tsetlin com todos os autômatos ta_).
// Um único visitante `visit(Ar&, Self&)` percorre a mesma sequência de campos na gravação (WArc) e na
// leitura (RArc). Cada primitiva satisfaz read(write(v)) = v (inteiros little-endian, double/float por
// bit_cast, strings com comprimento), e os mapas não ordenados são gravados em ordem crescente de chave,
// de modo que a codificação é uma função do conteúdo (não da história de inserções). Logo
// decode(encode(S)) = S campo a campo e encode(decode(encode(S))) = encode(S) byte a byte.
//
// Integridade: cada registro 0x200–0x205 recebe CRC-32 próprio pelo contêiner tlv::encodeFile, e o arquivo
// recebe CRC-32 global (Teorema T19). A leitura é atômica: decodifica num sistema temporário e só substitui o
// estado se os seis registros forem válidos, com tamanhos limitados pelo número de bytes restantes.
#include "girassol/cognition.hpp"

#include <algorithm>
#include <type_traits>

namespace girassol::cog {

namespace {

constexpr std::size_t kMaxStr = 1u << 16;
constexpr std::size_t kMaxItems = 1u << 22;

/// Arquivo de gravação: lê referências e escreve no tlv::Writer.
struct WArc {
    tlv::Writer& w;
    static constexpr bool reading = false;
    template <class T> void io(T& v) {
        using U = std::remove_cv_t<T>;
        if constexpr (std::is_same_v<U, bool>) w.u8(v ? 1 : 0);
        else if constexpr (std::is_enum_v<U>) w.u8(static_cast<std::uint8_t>(v));
        else if constexpr (std::is_same_v<U, std::uint8_t>) w.u8(v);
        else if constexpr (std::is_same_v<U, std::uint16_t>) w.u16(v);
        else if constexpr (std::is_same_v<U, std::uint32_t>) w.u32(v);
        else if constexpr (std::is_same_v<U, int>) w.u32(static_cast<std::uint32_t>(v));
        else if constexpr (std::is_same_v<U, std::uint64_t>) w.u64(v);
        else if constexpr (std::is_same_v<U, std::int64_t>) w.i64(v);
        else if constexpr (std::is_same_v<U, double>) w.f64(v);
        else if constexpr (std::is_same_v<U, float>) w.f32(v);
        else if constexpr (std::is_same_v<U, std::string>) w.str(v);
        else static_assert(sizeof(U) == 0, "tipo sem serialização");
    }
    void size(std::size_t& n, std::size_t /*minBytes*/) { w.u32(static_cast<std::uint32_t>(n)); }
    void enumMax(std::uint8_t) {}
    [[nodiscard]] bool good() const { return true; }
    void fail() {}
};

/// Arquivo de leitura: escreve nas referências a partir do tlv::Reader, com limites defensivos.
struct RArc {
    tlv::Reader& r;
    bool bad = false;
    static constexpr bool reading = true;
    template <class T> void io(T& v) {
        using U = std::remove_cv_t<T>;
        if constexpr (std::is_same_v<U, bool>) { const auto b = r.u8(); if (b > 1) bad = true; v = b != 0; }
        else if constexpr (std::is_enum_v<U>) v = static_cast<U>(r.u8());
        else if constexpr (std::is_same_v<U, std::uint8_t>) v = r.u8();
        else if constexpr (std::is_same_v<U, std::uint16_t>) v = r.u16();
        else if constexpr (std::is_same_v<U, std::uint32_t>) v = r.u32();
        else if constexpr (std::is_same_v<U, int>) v = static_cast<int>(static_cast<std::int32_t>(r.u32()));
        else if constexpr (std::is_same_v<U, std::uint64_t>) v = r.u64();
        else if constexpr (std::is_same_v<U, std::int64_t>) v = r.i64();
        else if constexpr (std::is_same_v<U, double>) v = r.f64();
        else if constexpr (std::is_same_v<U, float>) v = r.f32();
        else if constexpr (std::is_same_v<U, std::string>) v = r.str(kMaxStr);
        else static_assert(sizeof(U) == 0, "tipo sem serialização");
    }
    void size(std::size_t& n, std::size_t minBytes) {
        const std::uint32_t k = r.u32();
        if (!r.ok() || k > kMaxItems || (minBytes > 0 && k > r.remaining() / minBytes)) { bad = true; n = 0; return; }
        n = k;
    }
    [[nodiscard]] bool good() const { return !bad && r.ok(); }
    void fail() { bad = true; }
};

/// Vetor genérico: tamanho + elementos pelo mesmo visitante.
template <class Ar, class T, class F> void seq(Ar& ar, std::vector<T>& v, std::size_t minBytes, F&& elem) {
    std::size_t n = v.size();
    ar.size(n, minBytes);
    if (!ar.good()) return;
    if constexpr (Ar::reading) v.assign(n, T{});
    for (auto& x : v) { elem(ar, x); if (!ar.good()) return; }
}

/// Mapa não ordenado ↔ sequência ordenada por chave (codificação canônica).
template <class Ar, class M> void umap(Ar& ar, M& m, std::size_t minBytes) {
    using K = typename M::key_type; using V = typename M::mapped_type;
    std::vector<std::pair<K, V>> v;
    if constexpr (!Ar::reading) { v.assign(m.begin(), m.end()); std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; }); }
    seq(ar, v, minBytes, [](Ar& a, std::pair<K, V>& p) { a.io(p.first); a.io(p.second); });
    if constexpr (Ar::reading) {
        if (!ar.good()) return;
        m.clear();
        for (auto& [k, val] : v) if (!m.emplace(k, val).second) { ar.fail(); return; }   // chave duplicada ⇒ corrupção
    }
}

template <class Ar> void rngIo(Ar& ar, Rng& g) {
    auto s = g.state();
    for (auto& x : s) ar.io(x);
    if constexpr (Ar::reading) { if ((s[0] | s[1] | s[2] | s[3]) == 0) ar.fail(); g.setState(s); }
}

template <class Ar> void bytesIo(Ar& ar, std::vector<std::uint8_t>& v) {
    seq(ar, v, 1, [](Ar& a, std::uint8_t& b) { a.io(b); });
}

void fnv(std::uint64_t& h, const std::vector<std::uint8_t>& b) {
    for (auto c : b) { h ^= c; h *= 0x100000001B3ULL; }
}

} // namespace

/// Visitante simétrico da cognição: as funções abaixo são a única descrição do formato.
struct CogIo {
    static constexpr std::uint16_t kTagCore = 0x200, kTagEpisodic = 0x201, kTagSemantic = 0x202,
                                   kTagTom = 0x203, kTagEpiDial = 0x204, kTagTsetlin = 0x205;

    template <class Ar> static void episode(Ar& ar, Episode& e) {
        ar.io(e.tick); ar.io(e.kind); ar.io(e.valence); ar.io(e.arousal); ar.io(e.importance);
        ar.io(e.x); ar.io(e.y); ar.io(e.other); ar.io(e.stabilityH); ar.io(e.lastRecall); ar.io(e.text);
        if constexpr (Ar::reading) if (static_cast<std::uint8_t>(e.kind) >= static_cast<std::uint8_t>(EpisodeKind::Count)) ar.fail();
    }
    template <class Ar> static void thought(Ar& ar, Thought& t) {
        ar.io(t.tick); ar.io(t.citizen); ar.io(t.intention); ar.io(t.text); ar.io(t.fromLlm); ar.io(t.grammarOk);
        ar.io(t.memoriesUsed); ar.io(t.dialectGroup);
        if constexpr (Ar::reading) if (static_cast<std::uint8_t>(t.intention) >= static_cast<std::uint8_t>(Intention::Count)) ar.fail();
    }
    template <class Ar> static void stats(Ar& ar, CognitionStats& s) {
        ar.io(s.episodesStored); ar.io(s.dreams); ar.io(s.forgotten); ar.io(s.thoughts); ar.io(s.llmThoughts); ar.io(s.grammarRejects);
        ar.io(s.falseBeliefs); ar.io(s.dialectDistance); ar.io(s.tsetlinAccuracy); ar.io(s.trialsAccepted); ar.io(s.trialsRejected);
    }
    template <class Ar> static void sizeT(Ar& ar, std::size_t& v) {
        auto u = static_cast<std::uint64_t>(v); ar.io(u);
        if constexpr (Ar::reading) { if (u > kMaxItems * 64ULL) ar.fail(); v = static_cast<std::size_t>(u); }
    }

    // 0x200 núcleo
    template <class Ar> static void core(Ar& ar, CognitionSystem& c) {
        rngIo(ar, c.rng_);
        stats(ar, c.st_);
        sizeT(ar, c.memCap_);
        if constexpr (Ar::reading) if (c.memCap_ < 8) ar.fail();
        // Os cursores convSeen_/logSeen_/huntSeen_ são estado DERIVADO: ao fim de todo passo valem exatamente o
        // tamanho das listas "do dia" do mundo (invariante de perceive). Não entram no formato; rebaseCursors(w)
        // os reconstrói após a restauração. Assim encode(restaurado) = encode(original) byte a byte.
        ar.io(c.lastDay_);
        umap(ar, c.infPrev_, 9);
        umap(ar, c.treatedFlag_, 9);
        seq(ar, c.thoughts_, 30, [](Ar& a, Thought& t) { thought(a, t); });
    }
    // 0x201 memória episódica
    template <class Ar> static void episodic(Ar& ar, CognitionSystem& c) {
        std::vector<std::uint32_t> ids;
        if constexpr (!Ar::reading) { for (const auto& [id, m] : c.mem_) ids.push_back(id); std::sort(ids.begin(), ids.end()); }  // det-ok: ordenado em seguida
        std::size_t n = ids.size();
        ar.size(n, 12);
        if (!ar.good()) return;
        if constexpr (Ar::reading) c.mem_.clear();
        for (std::size_t i = 0; i < n; ++i) {
            std::uint32_t id = Ar::reading ? 0u : ids[i];
            ar.io(id);
            EpisodicMemory* m = nullptr;
            EpisodicMemory tmp(8);
            if constexpr (Ar::reading) m = &tmp; else m = &c.mem_.at(id);
            sizeT(ar, m->cap_);
            if constexpr (Ar::reading) if (m->cap_ < 1) ar.fail();
            seq(ar, m->eps_, 49, [](Ar& a, Episode& e) { episode(a, e); });
            if (!ar.good()) return;
            if constexpr (Ar::reading) {
                if (m->eps_.size() > m->cap_) { ar.fail(); return; }
                if (!c.mem_.emplace(id, std::move(tmp)).second) { ar.fail(); return; }
            }
        }
    }
    // 0x202 fatos semânticos + fila/estado de sonhos
    template <class Ar> static void semantic(Ar& ar, CognitionSystem& c) {
        auto pairs = [](Ar& a, std::pair<std::uint32_t, std::string>& p) { a.io(p.first); a.io(p.second); };
        seq(ar, c.factsToday, 8, pairs);
        seq(ar, c.dreamsToday, 8, pairs);
    }
    // 0x203 teoria da mente (std::map já ordenado)
    template <class Ar> static void tom(Ar& ar, TheoryOfMind& t) {
        std::vector<std::pair<TheoryOfMind::Key, int>> v;
        if constexpr (!Ar::reading) v.assign(t.b_.begin(), t.b_.end());
        seq(ar, v, 20, [](Ar& a, std::pair<TheoryOfMind::Key, int>& p) {
            a.io(p.first.i); a.io(p.first.j); a.io(p.first.k); a.io(p.first.f); a.io(p.second);
        });
        if constexpr (Ar::reading) {
            if (!ar.good()) return;
            t.b_.clear();
            for (auto& [k, val] : v) if (!t.b_.emplace(std::move(k), val).second) { ar.fail(); return; }
        }
    }
    // 0x204 filtro epistêmico + dialetos
    template <class Ar> static void epiDial(Ar& ar, EpistemicFilter& f, DialectSystem& d) {
        ar.io(f.delta_); ar.io(f.nMin_);
        if constexpr (Ar::reading) if (!(f.delta_ > 0.0 && f.delta_ < 1.0) || f.nMin_ < 1) ar.fail();
        seq(ar, f.trials_, 53, [](Ar& a, BlindTrial& t) {
            a.io(t.remedy); a.io(t.pathogen);
            a.io(t.treated.n); a.io(t.treated.success); a.io(t.control.n); a.io(t.control.success);
            seq(a, t.sealed, 9, [](Ar& b, std::pair<std::uint64_t, bool>& s) { b.io(s.first); b.io(s.second); });
            umap(a, t.key, 9);
            a.io(t.verdict); a.io(t.diffLower); a.io(t.diffUpper); a.io(t.naiveBelief);
            if constexpr (Ar::reading) if (static_cast<std::uint8_t>(t.verdict) > static_cast<std::uint8_t>(Verdict::Rejeitada)) a.fail();
        });
        std::size_t g = d.inv_.size();
        ar.size(g, 4);
        if (!ar.good()) return;
        if constexpr (Ar::reading) { if (g < 1 || g > 64) { ar.fail(); return; } d.inv_.assign(g, {}); }
        for (auto& grp : d.inv_) {
            std::size_t nc = grp.size();
            ar.size(nc, 4);
            if (!ar.good()) return;
            if constexpr (Ar::reading) { if (nc != static_cast<std::size_t>(kConcepts)) { ar.fail(); return; } grp.assign(nc, {}); }
            for (auto& forms : grp) {
                seq(ar, forms, 12, [](Ar& a, std::pair<std::string, double>& p) { a.io(p.first); a.io(p.second); });
                if (!ar.good()) return;
            }
        }
    }
    // 0x205 Máquina de Tsetlin + janela de treino
    template <class Ar> static void tsetlin(Ar& ar, CognitionSystem& c) {
        TsetlinMachine& m = c.tm_;
        ar.io(m.f_); ar.io(m.c_); ar.io(m.t_); ar.io(m.s_);
        if constexpr (Ar::reading) {
            if (m.f_ < 1 || m.f_ > 4096 || m.c_ < 2 || (m.c_ & 1) || m.c_ > 65536 || m.t_ < 1 || !(m.s_ >= 1.0)) { ar.fail(); return; }
        }
        rngIo(ar, m.rng_);
        seq(ar, m.ta_, 4, [](Ar& a, int& s) {
            a.io(s);
            if constexpr (Ar::reading) if (s < 1 || s > 2 * TsetlinMachine::kStates) a.fail();
        });
        if constexpr (Ar::reading) if (ar.good() && m.ta_.size() != static_cast<std::size_t>(m.c_) * 2u * static_cast<std::size_t>(m.f_)) { ar.fail(); return; }
        seq(ar, c.tmX_, 4, [](Ar& a, std::vector<std::uint8_t>& x) { bytesIo(a, x); });
        std::vector<std::uint8_t> y;
        if constexpr (!Ar::reading) for (bool b : c.tmY_) y.push_back(b ? 1 : 0);
        bytesIo(ar, y);
        if constexpr (Ar::reading) {
            if (!ar.good()) return;
            if (y.size() != c.tmX_.size()) { ar.fail(); return; }
            c.tmY_.assign(y.size(), false);
            for (std::size_t i = 0; i < y.size(); ++i) { if (y[i] > 1) { ar.fail(); return; } c.tmY_[i] = y[i] != 0; }
            for (const auto& x : c.tmX_) if (x.size() != static_cast<std::size_t>(m.f_)) { ar.fail(); return; }
        }
        ar.io(c.tmCorrect_); ar.io(c.tmTotal_);
        if constexpr (Ar::reading) if (c.tmCorrect_ < 0 || c.tmTotal_ < c.tmCorrect_) ar.fail();
        bytesIo(ar, c.lastFeatures_);
        ar.io(c.lastP_);
    }

    template <class Ar> static void byTag(Ar& ar, std::uint16_t tag, CognitionSystem& c) {
        switch (tag) {
            case kTagCore: core(ar, c); break;
            case kTagEpisodic: episodic(ar, c); break;
            case kTagSemantic: semantic(ar, c); break;
            case kTagTom: tom(ar, c.tom_); break;
            case kTagEpiDial: epiDial(ar, c.filter_, c.dial_); break;
            case kTagTsetlin: tsetlin(ar, c); break;
            default: ar.fail(); break;
        }
    }
};

std::vector<tlv::Record> CognitionSystem::records() const {
    // O visitante de gravação só lê os campos; const_cast é seguro porque WArc nunca escreve na fonte.
    auto& self = const_cast<CognitionSystem&>(*this);
    std::vector<tlv::Record> out;
    for (std::uint16_t tag = kTagFirst; tag <= kTagLast; ++tag) {
        tlv::Writer w; w.u16(kIoVersion);
        WArc ar{w};
        CogIo::byTag(ar, tag, self);
        out.push_back({tag, w.take()});
    }
    return out;
}

bool CognitionSystem::applyRecords(const std::vector<tlv::Record>& recs, std::string* err) {
    auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
    CognitionSystem tmp(0);
    std::uint32_t seen = 0;
    for (const auto& r : recs) {
        if (r.tag < kTagFirst || r.tag > kTagLast) continue;
        const std::uint32_t bit = 1u << (r.tag - kTagFirst);
        if (seen & bit) return fail("registro cognitivo duplicado");
        tlv::Reader in(r.payload.data(), r.payload.size());
        if (in.u16() != kIoVersion) return fail("versão de cognição incompatível");
        RArc ar{in};
        CogIo::byTag(ar, r.tag, tmp);
        if (!ar.good() || !in.atEnd()) return fail("registro cognitivo inválido: tag " + std::to_string(r.tag));
        seen |= bit;
    }
    if (seen != (1u << (kTagLast - kTagFirst + 1)) - 1u) return fail("checkpoint cognitivo incompleto");
    tmp.grammar_.reset();
    auto g = std::move(grammar_);
    *this = std::move(tmp);
    grammar_ = std::move(g);
    return true;
}

void CognitionSystem::write(tlv::Writer& w) const {
    const auto bytes = tlv::encodeFile(records());
    w.u32(static_cast<std::uint32_t>(bytes.size()));
    for (auto b : bytes) w.u8(b);
}

bool CognitionSystem::read(tlv::Reader& r, std::string* err) {
    const auto n = r.u32();
    if (!r.ok() || n > r.remaining()) { if (err) *err = "bloco cognitivo truncado"; return false; }
    std::vector<std::uint8_t> bytes(n);
    for (auto& b : bytes) b = r.u8();
    if (!r.ok()) { if (err) *err = "bloco cognitivo truncado"; return false; }
    const auto recs = tlv::decodeFile(bytes, err);
    if (!recs) return false;
    return applyRecords(*recs, err);
}

std::uint64_t CognitionSystem::stateHash() const {
    std::uint64_t h = 0xCBF29CE484222325ULL;
    for (const auto& r : records()) {
        h ^= r.tag; h *= 0x100000001B3ULL;
        fnv(h, r.payload);
    }
    return h;
}

void CognitionSystem::rebaseCursors(const World& w) {
    // Os registros "do dia" do mundo não fazem parte do checkpoint (vão para o SQLite WAL); após restaurar,
    // tudo o que já existe nessas listas foi percebido antes do salvamento (o salvamento ocorre entre passos).
    convSeen_ = w.conversationsToday.size();
    logSeen_ = w.logToday.size();
    huntSeen_ = w.huntStagesToday.size();
}

} // namespace girassol::cog
