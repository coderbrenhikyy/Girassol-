// Projeto Girassol v3.1.0 — voice_ptbr.cpp
#include "girassol/detmath.hpp"
#include "girassol/voice_ptbr.hpp"

#include <cctype>

namespace girassol::voice {
using namespace phys;

namespace {

/// Normaliza UTF-8 para uma sequência de "letras" ASCII com marcas: maiúscula = nasal/aberta.
/// ã/â->'A' (nasal a), é->'E'(aberta), ê->'e', ó->'O'(aberta), ô->'o', õ->'Q'(o nasal), í->'i', ú->'u', ç->'C', á/à->'a'.
std::string normalize(const std::string& in, std::vector<int>* stressMarks) {
    std::string out;
    for (std::size_t k = 0; k < in.size(); ++k) {
        const auto ch = static_cast<unsigned char>(in[k]);
        if (ch == 0xC3 && k + 1 < in.size()) {
            const auto c2 = static_cast<unsigned char>(in[++k]);
            char m = '?';
            switch (c2) {
                case 0xA1: case 0xA0: case 0x81: case 0x80: m = 'a'; break;
                case 0xA3: case 0xA2: case 0x83: case 0x82: m = 'A'; break;
                case 0xA9: case 0x89: m = 'E'; break;
                case 0xAA: case 0x8A: m = 'e'; break;
                case 0xAD: case 0x8D: m = 'i'; break;
                case 0xB3: case 0x93: m = 'O'; break;
                case 0xB4: case 0x94: m = 'o'; break;
                case 0xB5: case 0x95: m = 'Q'; break;
                case 0xBA: case 0x9A: case 0xBC: m = 'u'; break;
                case 0xA7: case 0x87: m = 'C'; break;
                default: m = ' '; break;
            }
            if (stressMarks) stressMarks->push_back(static_cast<int>(out.size()));
            out.push_back(m);
        } else if (ch < 0x80) {
            out.push_back(static_cast<char>(std::tolower(ch)));
        } else {
            out.push_back(' ');
        }
    }
    return out;
}

bool vowelCh(char c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'A' || c == 'E' || c == 'O' || c == 'Q' || c == 'y'; }
bool letter(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }

struct Formants { double f1, f2, f3; };
Formants vowelFormants(Ph p) {
    switch (p) {   // PT-BR (Escudero et al. 2009; médias adultas masculinas)
        case Ph::a: case Ph::aN: return {750, 1300, 2500};
        case Ph::e: case Ph::eN: return {420, 2000, 2600};
        case Ph::E: return {580, 1850, 2500};
        case Ph::i: case Ph::iN: case Ph::j: return {300, 2300, 3000};
        case Ph::o: case Ph::oN: return {420, 850, 2500};
        case Ph::O: return {600, 950, 2450};
        case Ph::u: case Ph::uN: case Ph::w: return {320, 750, 2400};
        case Ph::m: return {250, 1100, 2300};
        case Ph::n: return {250, 1500, 2500};
        case Ph::J: return {250, 2000, 2800};
        case Ph::l: return {350, 1100, 2600};
        case Ph::L: return {300, 2100, 2800};
        case Ph::r: return {450, 1400, 2200};
        default: return {500, 1500, 2500};
    }
}
bool isVowel(Ph p) { return p >= Ph::a && p <= Ph::uN; }
bool isNasalV(Ph p) { return p >= Ph::aN && p <= Ph::uN; }
bool voiced(Ph p) {
    switch (p) { case Ph::p: case Ph::t: case Ph::k: case Ph::f: case Ph::s: case Ph::S: case Ph::R: case Ph::tS: case Ph::Pause: return false; default: return true; }
}
double durationMs(Ph p) {
    if (isVowel(p)) return isNasalV(p) ? 115 : 95;
    switch (p) {
        case Ph::Pause: return 90;
        case Ph::p: case Ph::t: case Ph::k: case Ph::b: case Ph::d: case Ph::g: return 70;
        case Ph::tS: case Ph::dZ: return 105;
        case Ph::r: return 30;
        case Ph::w: case Ph::j: return 45;
        case Ph::m: case Ph::n: case Ph::J: case Ph::l: case Ph::L: return 60;
        default: return 90;
    }
}
double fricativeCenter(Ph p) {
    switch (p) {
        case Ph::s: case Ph::z: return 4800; case Ph::S: case Ph::Z: case Ph::tS: case Ph::dZ: return 2900;
        case Ph::f: case Ph::v: return 1800; case Ph::R: return 1200;
        case Ph::p: case Ph::b: return 900; case Ph::t: case Ph::d: return 3600; case Ph::k: case Ph::g: return 2100;
        default: return 0;
    }
}

struct Resonator {
    double a = 0, b = 0, c = 0, y1 = 0, y2 = 0;
    void set(double f, double bw, double sr) {
        const double T = 1.0 / sr;
        f = std::min(f, 0.45 * sr);
        c = -girassol::dm::exp(-2.0 * kPi * bw * T);
        b = 2.0 * girassol::dm::exp(-kPi * bw * T) * girassol::dm::cos(2.0 * kPi * f * T);
        a = 1.0 - b - c;
    }
    double run(double x) { const double y = a * x + b * y1 + c * y2; y2 = y1; y1 = y; return y; }
};

} // namespace

PhoneSeq g2p(const std::string& utf8) {
    PhoneSeq out;
    const std::string s = normalize(utf8, nullptr);
    out.question = s.find('?') != std::string::npos;
    const std::size_t N = s.size();
    auto at = [&](std::size_t k) -> char { return k < N ? s[k] : ' '; };
    auto wordEnd = [&](std::size_t k) { return !letter(at(k)); };
    for (std::size_t k = 0; k < N; ++k) {
        const char c = s[k];
        const bool wordStart = (k == 0) || !letter(at(k - 1));
        if (!letter(c)) {
            if (c == ' ') { if (!out.phones.empty() && out.phones.back() != Ph::Pause) out.phones.push_back(Ph::Pause); }
            else if (c == ',' || c == '.' || c == '!' || c == '?' || c == ';' || c == ':') { out.phones.push_back(Ph::Pause); out.phones.push_back(Ph::Pause); }
            continue;
        }
        const char nx = at(k + 1);
        // vogais (com nasalização por m/n em coda e redução de e/o átonos finais)
        if (vowelCh(c)) {
            const bool nasalCoda = (nx == 'm' || nx == 'n') && (!vowelCh(at(k + 2)) && at(k + 2) != 'h');
            const bool finalPos = wordEnd(k + 1) || (nx == 's' && wordEnd(k + 2));
            Ph p = Ph::a;
            switch (c) {
                case 'a': p = nasalCoda ? Ph::aN : Ph::a; break;
                case 'A': p = Ph::aN; break;
                case 'e': p = nasalCoda ? Ph::eN : (finalPos && !wordStart ? Ph::i : Ph::e); break;
                case 'E': p = Ph::E; break;
                case 'i': case 'y': p = nasalCoda ? Ph::iN : Ph::i; break;
                case 'o': p = nasalCoda ? Ph::oN : (finalPos && !wordStart ? Ph::u : Ph::o); break;
                case 'O': p = Ph::O; break;
                case 'Q': p = Ph::oN; break;
                case 'u': p = nasalCoda ? Ph::uN : Ph::u; break;
                default: break;
            }
            // ditongos nasais "ão", "õe"
            if (c == 'A' && nx == 'o') { out.phones.push_back(Ph::aN); out.phones.push_back(Ph::w); ++k; continue; }
            if (c == 'Q' && nx == 'e') { out.phones.push_back(Ph::oN); out.phones.push_back(Ph::j); ++k; continue; }
            out.phones.push_back(p);
            if (nasalCoda) ++k;   // consome m/n de coda
            continue;
        }
        // consoantes e dígrafos
        const bool nextFrontVowel = (nx == 'e' || nx == 'i' || nx == 'E');
        switch (c) {
            case 'c':
                if (nx == 'h') { out.phones.push_back(Ph::S); ++k; }
                else out.phones.push_back(nextFrontVowel ? Ph::s : Ph::k);
                break;
            case 'C': out.phones.push_back(Ph::s); break;
            case 'l':
                if (nx == 'h') { out.phones.push_back(Ph::L); ++k; }
                else if (!vowelCh(nx)) out.phones.push_back(Ph::w);          // "Brasil" -> brazi[w]
                else out.phones.push_back(Ph::l);
                break;
            case 'n':
                if (nx == 'h') { out.phones.push_back(Ph::J); ++k; } else out.phones.push_back(Ph::n);
                break;
            case 'm': out.phones.push_back(Ph::m); break;
            case 'r': {
                const char pv = k > 0 ? s[k - 1] : ' ';
                if (nx == 'r') { out.phones.push_back(Ph::R); ++k; }
                else if (wordStart || pv == 'n' || pv == 'l' || pv == 's' || !vowelCh(nx)) out.phones.push_back(Ph::R);   // forte/coda (carioca)
                else out.phones.push_back(Ph::r);                                                                      // tepe intervocálico
                break;
            }
            case 's': {
                const char pv = k > 0 ? s[k - 1] : ' ';
                if (nx == 's') { out.phones.push_back(Ph::s); ++k; }
                else if (vowelCh(pv) && vowelCh(nx) && !wordStart) out.phones.push_back(Ph::z);
                else if (!vowelCh(nx)) out.phones.push_back(Ph::S);         // chiado carioca em coda
                else out.phones.push_back(Ph::s);
                break;
            }
            case 'q':
                out.phones.push_back(Ph::k);
                if (nx == 'u') { ++k; if (!(at(k + 1) == 'e' || at(k + 1) == 'i')) out.phones.push_back(Ph::w); }
                break;
            case 'g':
                if (nx == 'u' && (at(k + 2) == 'e' || at(k + 2) == 'i')) { out.phones.push_back(Ph::g); ++k; }
                else out.phones.push_back(nextFrontVowel ? Ph::Z : Ph::g);
                break;
            case 'j': out.phones.push_back(Ph::Z); break;
            case 'x': out.phones.push_back(Ph::S); break;
            case 'z': out.phones.push_back(wordEnd(k + 1) ? Ph::S : Ph::z); break;
            case 'h': break;                                                  // mudo
            case 't': {
                const bool pal = nx == 'i' || (nx == 'e' && (wordEnd(k + 2) || (at(k + 2) == 's' && wordEnd(k + 3))));
                out.phones.push_back(pal ? Ph::tS : Ph::t);
                break;
            }
            case 'd': {
                const bool pal = nx == 'i' || (nx == 'e' && (wordEnd(k + 2) || (at(k + 2) == 's' && wordEnd(k + 3))));
                out.phones.push_back(pal ? Ph::dZ : Ph::d);
                break;
            }
            case 'p': out.phones.push_back(Ph::p); break;
            case 'b': out.phones.push_back(Ph::b); break;
            case 'k': out.phones.push_back(Ph::k); break;
            case 'f': out.phones.push_back(Ph::f); break;
            case 'v': out.phones.push_back(Ph::v); break;
            case 'w': out.phones.push_back(Ph::w); break;
            default: break;
        }
    }
    while (!out.phones.empty() && out.phones.back() == Ph::Pause) out.phones.pop_back();
    return out;
}

std::string phonesToString(const PhoneSeq& p) {
    static const char* k[] = {"_", "a", "e", "E", "i", "o", "O", "u", "a~", "e~", "i~", "o~", "u~", "p", "b", "t", "d", "k", "g", "f", "v", "s", "z", "S", "Z",
                              "m", "n", "J", "l", "L", "r", "R", "tS", "dZ", "w", "j"};
    std::string o;
    for (auto ph : p.phones) { if (!o.empty()) o += ' '; o += k[static_cast<int>(ph)]; }
    return o;
}

VoiceProfile profileFor(bool female, double age, std::uint32_t id) {
    // Identidade vocal: sequência de baixa discrepância R2 (Roberts 2018) sobre o id espalha (F0, trato vocal)
    // uniformemente no plano, garantindo vozes distinguíveis entre cidadãos de mesmo sexo/idade (Lote 2).
    Rng r(0x5EED0000ULL + id);
    const double g1 = 0.7548776662466927, g2 = 0.5698402909980532;      // 1/φ₂, 1/φ₂² (φ₂ = número plástico)
    const double u1 = std::fmod(0.5 + g1 * id, 1.0), u2 = std::fmod(0.5 + g2 * id, 1.0);
    VoiceProfile v;
    if (age < 12) { v.f0Hz = 225 + 60 * u1; v.formantScale = 1.22 + 0.10 * u2; }
    else if (female) { v.f0Hz = 165 * girassol::dm::pow(2.0, 7.0 * u1 / 12.0); v.formantScale = 1.08 + 0.12 * u2; }
    else { v.f0Hz = 85 * girassol::dm::pow(2.0, 10.0 * u1 / 12.0); v.formantScale = 0.92 + 0.12 * u2; }
    if (age > 60) { v.f0Hz *= female ? 0.92 : 1.05; v.jitter = 0.02; }
    v.rate = 0.85 + 0.3 * r.uniform();
    v.breathiness = 0.05 + 0.15 * r.uniform();
    return v;
}

VoiceProfile expressive(const VoiceProfile& base, double mood, double urgency, double sickness) {
    // Prosódia emocional (Scherer 2003): alegria/urgência elevam F0 e ritmo; doença deixa a voz soprosa e irregular.
    VoiceProfile v = base;
    const double m = clampSafe(mood, 0.0, 1.0), u = clampSafe(urgency, 0.0, 1.0), s = clampSafe(sickness, 0.0, 1.0);
    v.f0Hz = clampSafe(base.f0Hz * (1.0 + 0.10 * (m - 0.5) + 0.12 * u - 0.05 * s), 60.0, 400.0);
    v.rate = clampSafe(base.rate * (1.0 + 0.08 * (m - 0.5) + 0.15 * u - 0.15 * s), 0.6, 1.6);
    v.breathiness = clampSafe(base.breathiness + 0.12 * s, 0.0, 0.5);
    v.jitter = clampSafe(base.jitter * (1.0 + 2.0 * s), 0.0, 0.08);
    return v;
}

double timbreDistance(const VoiceProfile& a, const VoiceProfile& b) {
    // Distância normalizada por limiares diferenciais (JND): 1 semitom de F0, 2% no fator de formantes,
    // 8% no ritmo, 0.05 de soprosidade. d ≥ 1 ⇒ vozes perceptivelmente distintas em ao menos uma dimensão.
    const double st = 12.0 * girassol::dm::log2(std::max(1.0, a.f0Hz) / std::max(1.0, b.f0Hz));
    const double fm = (a.formantScale - b.formantScale) / 0.02;
    const double rt = (a.rate - b.rate) / 0.08;
    const double br = (a.breathiness - b.breathiness) / 0.05;
    return std::sqrt(st * st + fm * fm + rt * rt + br * br);
}

std::vector<std::int16_t> synthesize(const std::string& utf8, const VoiceProfile& vp, int sr) {
    std::vector<std::int16_t> pcm;
    if (sr < 8000 || sr > 48000) return pcm;
    const PhoneSeq seq = g2p(utf8);
    if (seq.phones.empty()) return pcm;
    double totalMs = 0;
    for (auto p : seq.phones) totalMs += durationMs(p) / std::max(0.5, vp.rate);
    const auto total = static_cast<std::size_t>(totalMs * sr / 1000.0) + 1;
    std::vector<double> buf; buf.reserve(total);
    Resonator r1, r2, r3, rn;
    Rng noise(0xA0D10ULL ^ static_cast<std::uint64_t>(vp.f0Hz * 1000));
    double phase = 0.0, f1 = 500, f2 = 1500, f3 = 2500, amp = 0.0, prevGlottal = 0.0;
    double tMs = 0.0;
    const double fs = vp.formantScale;
    for (std::size_t pi = 0; pi < seq.phones.size(); ++pi) {
        const Ph p = seq.phones[pi];
        const double dur = durationMs(p) / std::max(0.5, vp.rate);
        const auto ns = static_cast<std::size_t>(dur * sr / 1000.0);
        const Formants F = vowelFormants(p);
        const double fc = fricativeCenter(p);
        const bool stop = p == Ph::p || p == Ph::b || p == Ph::t || p == Ph::d || p == Ph::k || p == Ph::g;
        rn.set(fc > 0 ? fc : 1000, fc > 0 ? 0.35 * fc : 500, sr);
        for (std::size_t k = 0; k < ns; ++k) {
            const double frac = static_cast<double>(k) / std::max<std::size_t>(1, ns);
            // contorno entoacional: declinação declarativa; subida final em perguntas
            const double prog = (tMs + dur * frac) / std::max(1.0, totalMs);
            double f0 = vp.f0Hz * (1.10 - 0.22 * prog);
            if (seq.question && prog > 0.8) f0 *= 1.0 + 1.5 * (prog - 0.8);
            // alvo de formantes com coarticulação (suavização exponencial ~ 8 ms)
            const double kS = 1.0 - girassol::dm::exp(-1.0 / (0.008 * sr));
            f1 += (F.f1 * fs - f1) * kS; f2 += (F.f2 * fs - f2) * kS; f3 += (F.f3 * fs - f3) * kS;
            r1.set(f1, 80, sr); r2.set(f2, 110, sr); r3.set(f3, 160, sr);
            // fonte glotal (pulso de Rosenberg) com jitter
            phase += f0 * (1.0 + vp.jitter * noise.normal()) / sr;
            if (phase >= 1.0) phase -= 1.0;
            const double gl = phase < 0.6 ? girassol::dm::sin(kPi * phase / 0.6) * girassol::dm::sin(kPi * phase / 0.6) : 0.0;
            const double dGl = gl - prevGlottal; prevGlottal = gl;          // radiação labial (derivada)
            const double nz = noise.uniform(-1.0, 1.0);
            double target = 0.0, x = 0.0;
            if (p == Ph::Pause) { target = 0.0; }
            else if (isVowel(p) || p == Ph::w || p == Ph::j || p == Ph::l || p == Ph::L || p == Ph::r || p == Ph::m || p == Ph::n || p == Ph::J) {
                target = (p == Ph::m || p == Ph::n || p == Ph::J) ? 0.45 : (isVowel(p) ? 1.0 : 0.7);
                x = r3.run(r2.run(r1.run(dGl * 8.0 + vp.breathiness * 0.3 * nz)));
                if (isNasalV(p)) x = 0.8 * x + 0.2 * r1.run(dGl * 4.0);
            } else if (stop) {
                const bool burst = frac > 0.7;
                target = burst ? 0.6 : (voiced(p) ? 0.15 : 0.0);
                x = burst ? rn.run(nz) * 2.5 : r1.run(dGl * 4.0);
            } else {   // fricativas e africadas
                const bool aff = p == Ph::tS || p == Ph::dZ;
                if (aff && frac < 0.35) { target = voiced(p) ? 0.15 : 0.0; x = r1.run(dGl * 4.0); }
                else {
                    target = 0.5;
                    x = rn.run(nz) * 2.0;
                    if (voiced(p)) x = 0.6 * x + 0.4 * r1.run(dGl * 6.0);
                }
            }
            amp += (target - amp) * (1.0 - girassol::dm::exp(-1.0 / (0.004 * sr)));
            buf.push_back(x * amp);
        }
        tMs += dur;
    }
    double peak = 1e-12;
    for (double v : buf) peak = std::max(peak, std::fabs(v));
    const double g = 0.89 / peak;
    pcm.resize(buf.size());
    const std::size_t fade = static_cast<std::size_t>(0.005 * sr);
    for (std::size_t k = 0; k < buf.size(); ++k) {
        double env = 1.0;
        if (k < fade) env = static_cast<double>(k) / static_cast<double>(fade);
        if (buf.size() - k < fade) env = static_cast<double>(buf.size() - k) / static_cast<double>(fade);
        pcm[k] = static_cast<std::int16_t>(std::lround(clampSafe(buf[k] * g * env, -1.0, 1.0) * 32767.0));
    }
    return pcm;
}

double estimateF0(const std::vector<std::int16_t>& pcm, int sr, double fmin, double fmax) {
    if (pcm.size() < static_cast<std::size_t>(sr / 10)) return 0.0;
    const std::size_t len = std::min<std::size_t>(pcm.size() / 2, static_cast<std::size_t>(sr / 5));
    const std::size_t start = (pcm.size() - len) / 2;
    const int lagMin = static_cast<int>(sr / fmax), lagMax = static_cast<int>(sr / fmin);
    double best = -1.0; int bestLag = 0;
    for (int lag = lagMin; lag <= lagMax; ++lag) {
        double num = 0, e1 = 0, e2 = 0;
        for (std::size_t k = 0; k + static_cast<std::size_t>(lag) < len; ++k) {
            const double a = pcm[start + k], b = pcm[start + k + static_cast<std::size_t>(lag)];
            num += a * b; e1 += a * a; e2 += b * b;
        }
        const double r = num / std::sqrt(std::max(1e-9, e1 * e2));
        if (r > best) { best = r; bestLag = lag; }
    }
    return bestLag > 0 ? static_cast<double>(sr) / bestLag : 0.0;
}

} // namespace girassol::voice
