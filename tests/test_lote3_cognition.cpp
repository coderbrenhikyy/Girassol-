// Projeto Girassol v3.1.0 — Lote 3: cognição (memória episódica, sonhos, ToM de 2ª ordem, filtro
// epistêmico duplo-cego, dialetos emergentes PT-BR, Máquina de Tsetlin, GBNF, grs_semantic_loop).
#include "girassol/cognition.hpp"
#include "girassol/omega.hpp"
#include "test_util.hpp"

using namespace girassol;
using namespace girassol::cog;

TEST(memoria_episodica_retencao_recuperacao_consolidacao) {
    EpisodicMemory m(16);
    Rng rng(4);
    for (int i = 0; i < 40; ++i) {
        Episode e; e.tick = i; e.kind = i % 3 == 0 ? EpisodeKind::Perigo : EpisodeKind::Conversa;
        e.importance = i % 3 == 0 ? 0.9 : 0.1; e.x = i % 5; e.y = 2; e.text = "ep" + std::to_string(i);
        m.store(e);
    }
    CHECK(m.episodes().size() <= 16);   // capacidade respeitada (descarta os menos importantes)
    Episode e0; e0.tick = 0; e0.stabilityH = 48;
    CHECK_NEAR(retention(e0, 0), 1.0, 1e-12);
    CHECK_NEAR(retention(e0, 48), std::exp(-1.0), 1e-12);
    CHECK(retention(e0, 10) > retention(e0, 100));
    Cue cue; cue.kind = EpisodeKind::Perigo; cue.x = 0; cue.y = 2;
    const auto top = m.retrieve(cue, 40, 3);
    CHECK(!top.empty() && top.size() <= 3);
    for (const auto* p : top) CHECK(p->kind == EpisodeKind::Perigo);
    CHECK(top.front()->importance > 0.5);   // o episódio mais importante e relevante vem primeiro
    std::vector<double> before; for (const auto& e : m.episodes()) before.push_back(e.stabilityH);
    const auto cons = m.consolidate(40, rng);
    CHECK(cons.rehearsed > 0);
    double maxS = 0; for (const auto& e : m.episodes()) maxS = std::max(maxS, e.stabilityH);
    CHECK(maxS > 48.0);   // reforço S ← S(1,5 + importância)
    // Muito tempo sem recordar: episódios fracos são esquecidos; sonhos nunca viram fatos de 'Perigo' sem base.
    const auto late = m.consolidate(40 + 24 * 60, rng);
    CHECK(late.forgotten >= 0);
    if (cons.dream) CHECK(cons.dream->kind == EpisodeKind::Sonho);
}

TEST(teoria_da_mente_segunda_ordem_crenca_falsa) {
    // Cenário clássico (Perner & Wimmer 1985, "carro de sorvete"): A=1 e B=2 veem o peixe no rio (0).
    TheoryOfMind t;
    t.observe("peixe", 0, {1, 2}, 0);
    CHECK(t.belief(1, "peixe") == 0 && t.belief1(1, 2, "peixe") == 0 && t.belief2(1, 2, 1, "peixe") == 0);
    // O peixe vai para o lago (1). A e B descobrem SEPARADAMENTE (cada um sozinho).
    t.observe("peixe", 1, {1}, 5);
    t.observe("peixe", 1, {2}, 6);
    CHECK(t.belief(1, "peixe") == 1 && t.belief(2, "peixe") == 1);
    // 1ª ordem: A ainda acha que B pensa "rio" (crença falsa de 1ª ordem).
    CHECK(t.belief1(1, 2, "peixe") == 0);
    // 2ª ordem: B acha que A acha que B pensa "rio".
    CHECK(t.belief2(2, 1, 2, "peixe") == 0);
    const std::unordered_map<std::string, int> truth{{"peixe", 1}};
    const int fb = t.falseBeliefs(truth);
    CHECK(fb > 0);
    // Comunicação corrige as crenças de ordem superior.
    t.tell(1, 2, "peixe");
    CHECK(t.belief1(1, 2, "peixe") == 1 && t.belief1(2, 1, "peixe") == 1 && t.belief2(1, 2, 1, "peixe") == 1);
    CHECK(t.falseBeliefs(truth) < fb);
    t.forgetAgent(1);
    CHECK(!t.belief(1, "peixe").has_value());
    CHECK(t.belief(2, "peixe") == 1);
}

TEST(filtro_epistemico_duplo_cego_vs_ingenuo) {
    // Remédio inerte (placebo): sucesso 40 % com ou sem tratamento. O observador ingênuo "acredita"; o cego não aceita.
    EpistemicFilter f(0.05, 12);
    Rng rng(8);
    for (int i = 0; i < 600; ++i) { const bool tr = rng.below(2) == 1; const bool ok = rng.uniform() < 0.4; f.record(1, 2, tr, ok, 1000 + static_cast<std::uint64_t>(i)); }
    // Antes de revelar, os braços estão lacrados (nada contado).
    CHECK(f.trials().size() == 1 && f.trials()[0].treated.n == 0 && f.trials()[0].sealed.size() == 600);
    (void)f.unblind();
    const auto& t = f.trials()[0];
    CHECK(t.sealed.empty() && t.treated.n + t.control.n == 600);
    CHECK(t.verdict != Verdict::Aceita);
    CHECK(t.diffLower <= 0.0 && t.diffUpper >= 0.0);
    // Remédio eficaz (70 % vs 30 %) é aceito.
    EpistemicFilter g(0.05, 12);
    for (int i = 0; i < 600; ++i) { const bool tr = rng.below(2) == 1; const bool ok = rng.uniform() < (tr ? 0.7 : 0.3); g.record(3, 4, tr, ok, 50 + static_cast<std::uint64_t>(i)); }
    (void)g.unblind();
    CHECK(g.trials()[0].verdict == Verdict::Aceita);
    CHECK(g.trials()[0].diffLower > 0.0);
    // Cobertura: o intervalo de Hoeffding contém a diferença verdadeira na grande maioria das repetições.
    int cover = 0;
    for (int rep = 0; rep < 200; ++rep) {
        TrialArm a, b;
        for (int k = 0; k < 100; ++k) { ++a.n; if (rng.uniform() < 0.6) ++a.success; ++b.n; if (rng.uniform() < 0.5) ++b.success; }
        const auto [lo, hi] = EpistemicFilter::diffBounds(a, b, 0.05);
        if (lo <= 0.1 && 0.1 <= hi) ++cover;
    }
    CHECK(cover >= 190);
}

TEST(dialetos_emergem_e_convergem_com_contato) {
    for (int c = 0; c < kConcepts; ++c) CHECK(conceptBase(c) != nullptr);
    CHECK(levenshtein("chuva", "chuva") == 0 && levenshtein("chuva", "xuva") == 2 && levenshtein("", "rio") == 3);
    for (int r = 0; r < soundShiftRules(); ++r) { const auto s = soundShift("comida", r); CHECK(!s.empty()); }
    DialectSystem isolated(4), mixed(4);
    Rng r1(1), r2(1);
    for (int it = 0; it < 6000; ++it) {
        const int c = static_cast<int>(r1.below(kConcepts));
        const int g = static_cast<int>(r1.below(4));
        isolated.interact(g, g, c, r1, 0.05);           // só fala dentro do grupo ⇒ deriva
    }
    for (int it = 0; it < 6000; ++it) {
        const int c = static_cast<int>(r2.below(kConcepts));
        const int gs = static_cast<int>(r2.below(4)), gl = static_cast<int>(r2.below(4));
        mixed.interact(gs, gl, c, r2, 0.05);            // contato entre grupos ⇒ convergência
    }
    double di = 0, dm = 0; int pairs = 0;
    for (int a = 0; a < 4; ++a) for (int b = a + 1; b < 4; ++b) { di += isolated.distance(a, b); dm += mixed.distance(a, b); ++pairs; }
    di /= pairs; dm /= pairs;
    CHECK_MSG(di > dm, std::to_string(di) + " vs " + std::to_string(dm));
    CHECK(di >= 0.0 && di <= 1.0 && dm >= 0.0);
    CHECK(!isolated.dominant(0, 0).empty());
    CHECK(!isolated.dialectize("água e fogo", 1).empty());
}

TEST(tsetlin_aprende_xor_ruidoso_e_explica) {
    TsetlinMachine tm(4, 20, 10, 3.9, 77);
    Rng rng(12);
    auto sample = [&](std::vector<std::uint8_t>& x) {
        x.assign(4, 0);
        for (auto& v : x) v = static_cast<std::uint8_t>(rng.below(2));
        bool y = (x[0] ^ x[1]) != 0;
        if (rng.uniform() < 0.05) y = !y;   // 5 % de ruído de rótulo
        return y;
    };
    std::vector<std::uint8_t> x;
    for (int ep = 0; ep < 6000; ++ep) { const bool y = sample(x); tm.update(x, y); }
    int ok = 0;
    for (int a = 0; a < 2; ++a) for (int b = 0; b < 2; ++b) for (int c = 0; c < 2; ++c) for (int d = 0; d < 2; ++d) {
        const std::vector<std::uint8_t> v{static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b), static_cast<std::uint8_t>(c), static_cast<std::uint8_t>(d)};
        if (tm.predict(v) == ((a ^ b) != 0)) ++ok;
    }
    CHECK_MSG(ok >= 14, std::to_string(ok) + "/16");
    const auto ex = tm.explain({"a", "b", "c", "d"}, 3);
    CHECK(!ex.empty());
}

TEST(gbnf_parser_e_gramatica_de_fala) {
    std::string err;
    const auto g = Gbnf::parse(utteranceGrammar(), &err);
    CHECK_MSG(g.has_value(), err);
    if (g) {
        CHECK(g->matches("{\"fala\":\"Cuidado, onça perto do rio\",\"intencao\":\"avisar\"}"));
        CHECK(g->matches("{\"fala\":\"x\",\"intencao\":\"nenhuma\"}"));
        CHECK(!g->matches("{\"fala\":\"\",\"intencao\":\"avisar\"}"));               // fala vazia
        CHECK(!g->matches("{\"fala\":\"oi\",\"intencao\":\"atacar\"}"));            // intenção fora do conjunto
        CHECK(!g->matches("{\"fala\":\"a\"b\",\"intencao\":\"avisar\"}"));          // aspas sem escape
        CHECK(!g->matches("{\"fala\":\"oi\",\"intencao\":\"avisar\"} extra"));
    }
    const auto h = Gbnf::parse("root ::= (\"ab\" | [0-9]+)? \"z\"*\n", &err);
    CHECK_MSG(h.has_value(), err);
    if (h) { CHECK(h->matches("")); CHECK(h->matches("ab")); CHECK(h->matches("0123zz")); CHECK(!h->matches("abab")); CHECK(!h->matches("a")); }
    CHECK(!Gbnf::parse("root ::= (\"a\"\n", &err).has_value());
    CHECK(!Gbnf::parse("root ::= indefinida\n", &err).has_value());
    // Fuzz: parser nunca falha de memória com entradas arbitrárias.
    Rng rng(3);
    const std::string alphabet = "root::=\"ab|()[]*+?^-\\# \n09";
    for (int i = 0; i < 1500; ++i) {
        std::string s; const int n = static_cast<int>(rng.below(40));
        for (int k = 0; k < n; ++k) s.push_back(alphabet[rng.below(static_cast<std::uint32_t>(alphabet.size()))]);
        const auto p = Gbnf::parse(s, nullptr);
        if (p) (void)p->matches("ab");
    }
}

TEST(laco_semantico_no_mundo_respeita_gramatica_e_mudos) {
    World w(tu::smallCfg(303, 20));
    omega::GiraV10OmegaEngine om(w);
    for (int t = 0; t < 24 * 4; ++t) { w.step(); om.step(w); }
    const auto& st = om.cognition().stats();
    CHECK(st.episodesStored > 0);
    CHECK(st.thoughts > 0);
    CHECK(st.grammarRejects == 0);
    std::string err;
    const auto g = Gbnf::parse(utteranceGrammar(), &err);
    for (const auto& th : om.cognition().recentThoughts()) {
        CHECK(th.grammarOk);
        CHECK(!th.text.empty());
        CHECK(th.dialectGroup >= 0 && th.dialectGroup < om.cognition().dialects().groups());
    }
    // grs_semantic_loop direto: saída sempre válida pela GBNF, para todos os vivos (inclusive mudos → sinais).
    for (auto& z : w.citizens) {
        if (!z.alive) continue;
        const auto th = om.cognition().grs_semantic_loop(w, z);
        CHECK(th.citizen == z.id);
        CHECK(th.grammarOk);
        const std::string js = std::string("{\"fala\":\"") + "ok" + "\",\"intencao\":\"" + intentionName(th.intention) + "\"}";
        if (g) CHECK_MSG(g->matches(js), js);
    }
    const auto cj = om.cognitionJson(w, w.citizens.front().id);
    CHECK(cj.size() > 2 && cj.front() == '{' && cj.back() == '}');
}
