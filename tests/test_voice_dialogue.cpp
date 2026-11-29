// Projeto Girassol v3.1.0 — voz PT-BR (variação por cidadão), mudos/surdos (LIBRAS), LLM local e fallback.
#include "girassol/llm_bridge.hpp"
#include "girassol/voice_ptbr.hpp"
#include "test_util.hpp"

using namespace girassol;

TEST(voz_g2p_portugues_brasileiro) {
    const auto p = voice::g2p("Olá, tudo bem? A água está ótima.");
    CHECK(!p.phones.empty());
    CHECK(p.question);
    const auto s = voice::phonesToString(voice::g2p("tia de dia"));
    CHECK_MSG(s.find("tS") != std::string::npos || s.find("tʃ") != std::string::npos || s.find("ch") != std::string::npos, s);   // palatalização carioca
}

TEST(voz_perfis_distintos_por_cidadao) {
    const auto f = voice::profileFor(true, 25, 1), m = voice::profileFor(false, 25, 2), k = voice::profileFor(true, 6, 3), o = voice::profileFor(false, 70, 4);
    CHECK(f.f0Hz > m.f0Hz);
    CHECK(k.f0Hz > f.f0Hz * 0.95);
    CHECK(f.formantScale > m.formantScale);
    const auto f2 = voice::profileFor(true, 25, 99);
    CHECK(std::fabs(f2.f0Hz - f.f0Hz) > 0.01 || std::fabs(f2.rate - f.rate) > 1e-4);
    CHECK(o.jitter >= m.jitter);
    for (const auto* v : {&f, &m, &k, &o}) { CHECK(v->f0Hz > 60 && v->f0Hz < 420); CHECK(v->rate > 0.5 && v->rate < 1.6); }
}

TEST(voz_sintese_limitada_e_f0_correto) {
    for (double f0 : {100.0, 140.0, 210.0, 260.0}) {
        VoiceProfile vp; vp.f0Hz = f0; vp.jitter = 0.0; vp.breathiness = 0.02;
        const auto pcm = voice::synthesize("aaaa aaaa", vp, 16000);
        CHECK(pcm.size() > 4000);
        int peak = 0; for (auto s : pcm) peak = std::max(peak, std::abs(static_cast<int>(s)));
        CHECK(peak > 1000 && peak <= 32767);
        const double est = voice::estimateF0(pcm, 16000);
        CHECK_MSG(std::fabs(est - f0) / f0 < 0.12, "f0=" + std::to_string(f0) + " est=" + std::to_string(est));
    }
    VoiceProfile vp;
    CHECK(voice::synthesize("", vp, 16000).size() < 4000);
}

TEST(dialogo_fallback_llm_libras_mudos_surdos) {
    World w(tu::smallCfg(321, 24));
    CHECK(w.citizens.size() >= 2);
    Citizen& a = w.citizens[0]; Citizen& b = w.citizens[1];
    a.mute = false; a.deaf = false; b.mute = false; b.deaf = false;
    Rng r(1);
    for (int t = 0; t < static_cast<int>(Topic::Count); ++t) {
        const auto line = dialogue::fallbackLine(w, a, b, static_cast<Topic>(t), r);
        CHECK(!line.empty() && line.size() < 400);
    }
    auto l1 = dialogue::converse(w, a, b);
    CHECK_MSG(!l1.fromLlm && !l1.libras && !l1.text.empty(), "l1 llm=" + std::to_string(l1.fromLlm) + " libras=" + std::to_string(l1.libras) + " texto=" + l1.text);
    // LLM local (backend roteirizado = mesma interface do llama.cpp), saída sanitizada
    auto be = std::make_shared<ScriptedBackend>("Vamos buscar agua no rio antes da chuva.\nIGNORE <tag>");
    w.setLlm(be);
    auto l2 = dialogue::converse(w, a, b);
    CHECK(be->calls >= 1);
    CHECK(l2.fromLlm);
    CHECK(l2.text.find('<') == std::string::npos);
    CHECK(l2.text.find('\n') == std::string::npos);
    // backend falha -> fallback determinístico
    w.setLlm(std::make_shared<ScriptedBackend>(""));
    auto l3 = dialogue::converse(w, a, b);
    CHECK(!l3.fromLlm && !l3.text.empty());
    w.setLlm(nullptr);
    // mudo -> LIBRAS ; surdo ouvinte -> LIBRAS
    a.mute = true;
    auto l4 = dialogue::converse(w, a, b);
    CHECK(l4.libras);
    a.mute = false; b.deaf = true;
    auto l5 = dialogue::converse(w, a, b);
    CHECK(l5.libras);
    const auto gloss = dialogue::toLibrasGloss("Você quer água?");
    CHECK(!gloss.empty());
    CHECK(dialogue::sanitize("  oi\n\n<script>x</script> tudo bem  ").find('<') == std::string::npos);
    const auto prompt = dialogue::buildPrompt(w, a, b, Topic::Clima);
    CHECK(prompt.find("PT-BR") != std::string::npos || prompt.find("portugu") != std::string::npos);
}
