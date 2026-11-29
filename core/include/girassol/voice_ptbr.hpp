// Projeto Girassol v3.1.0 — voice_ptbr.hpp
// Voz nativa PT-BR offline: G2P por regras (variedade carioca) + síntese formântica
// fonte-filtro (Fant 1960; Klatt 1980). Primária no Android: TextToSpeech pt-BR com
// pitch/rate do VoiceProfile; este sintetizador é o fallback determinístico 100% offline.
#pragma once
#include "girassol/world.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace girassol::voice {

enum class Ph : std::uint8_t {
    Pause = 0, a, e, E, i, o, O, u, aN, eN, iN, oN, uN,            // vogais orais e nasais
    p, b, t, d, k, g, f, v, s, z, S, Z, m, n, J, l, L, r, R, tS, dZ, w, j
};

struct PhoneSeq { std::vector<Ph> phones; bool question = false; };

/// Converte texto UTF-8 PT-BR em fonemas (regras: dígrafos, nasalização, palatalização ti/di,
/// chiado carioca de /s/ em coda, /r/ forte, vocalização de /l/ em coda, redução de e/o finais).
[[nodiscard]] PhoneSeq g2p(const std::string& utf8);
[[nodiscard]] std::string phonesToString(const PhoneSeq& p);

/// Perfil vocal derivado do cidadão (sexo, idade, id determinístico).
[[nodiscard]] VoiceProfile profileFor(bool female, double ageYears, std::uint32_t id);

/// Perfil expressivo: humor, urgência (alerta) e doença modulam F0, ritmo, soprosidade e jitter.
[[nodiscard]] VoiceProfile expressive(const VoiceProfile& base, double mood, double urgency, double sickness);
/// Distância de timbre normalizada por JND (≥ 1 ⇒ distinguível).
[[nodiscard]] double timbreDistance(const VoiceProfile& a, const VoiceProfile& b);

/// Síntese PCM16 mono. Retorna vazio para cidadãos mudos (o chamador usa LIBRAS).
[[nodiscard]] std::vector<std::int16_t> synthesize(const std::string& utf8, const VoiceProfile& vp, int sampleRate);

/// Estimativa de F0 por autocorrelação normalizada (validação nos testes).
[[nodiscard]] double estimateF0(const std::vector<std::int16_t>& pcm, int sampleRate, double fmin = 60, double fmax = 400);

} // namespace girassol::voice
