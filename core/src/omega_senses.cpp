// Projeto Girassol v3.1.0 — omega_senses.cpp (Lote 3)
// V7 laboratório microscópico (óptica de Abbe, contagem de Poisson, Stokes–Einstein, corrida-e-giro)
// V8 câmera observadora (mola crítica exata), Vigília Silenciosa (saliência com histerese),
//    estruturas liminares, áudio procedural C++20 e cinemática inversa FABRIK.
#include "girassol/detmath.hpp"
#include "girassol/lifesystems.hpp"
#include "girassol/omega.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace girassol::omega {

namespace {
std::string esc(const std::string& s) {
    std::string o; o.reserve(s.size() + 8);
    for (const char ch : s) {
        if (ch == '"' || ch == '\\') { o += '\\'; o += ch; }
        else if (static_cast<unsigned char>(ch) < 0x20) o += ' ';
        else o += ch;
    }
    return o;
}
double r3(double v) { return std::isfinite(v) ? std::round(v * 1000.0) / 1000.0 : 0.0; }
const Citizen* findC(const World& w, std::uint32_t id) {
    for (const auto& z : w.citizens) if (z.id == id) return &z;
    return nullptr;
}
} // namespace

// ═════════════ V7 Microscópio ═════════════
const std::vector<MicrobeSpec>& microbeTable() {
    static const std::vector<MicrobeSpec> k = {
        {"Vírion de influenza", "virion", 0.10, 0.10, 0, 0, '.', 0, "Envelope com espículas HA/NA; só visível ao microscópio eletrônico"},
        {"Vírion da dengue", "virion", 0.05, 0.05, 0, 0, '.', 1, "Flavivírus icosaédrico de ~50 nm"},
        {"Vibrio cholerae", "vibriao", 2.0, 0.5, 60, 1.0, '-', 2, "Bastonete curvo Gram-negativo, flagelo polar, movimento em dardo"},
        {"Plasmodium (trofozoíto em anel)", "anel", 2.0, 2.0, 0, 0, '.', 3, "Anel com cromatina dentro da hemácia (Giemsa)"},
        {"Ovo de Ascaris lumbricoides", "ovo", 60, 45, 0, 0, '.', 4, "Casca mamilonada espessa; sobrevive anos no solo"},
        {"Leptospira interrogans", "espiroqueta", 10, 0.15, 15, 0.5, '-', 5, "Espiroqueta com ganchos nas pontas; campo escuro"},
        {"Cercária de Schistosoma mansoni", "cercaria", 500, 50, 1000, 0.3, '.', 6, "Larva de cauda bifurcada que penetra a pele"},
        {"Trypanosoma cruzi (tripomastigota)", "tripanossomo", 20, 3, 10, 0.2, '.', 7, "Forma em C com cinetoplasto grande e membrana ondulante"},
        {"Vírion da raiva (Lyssavirus)", "virion_bala", 0.18, 0.075, 0, 0, '.', 8, "Formato de projétil, 180 × 75 nm"},
        {"Hemácia", "hemacia", 7.5, 7.5, 0, 0, '.', -1, "Disco bicôncavo anucleado"},
        {"Leucócito (neutrófilo)", "leucocito", 12, 12, 0.3, 0.05, '.', -1, "Núcleo segmentado; migra por quimiotaxia"},
        {"Bacillus (solo)", "bastonete", 3, 1, 20, 1.0, '+', -1, "Bastonete Gram-positivo formador de endósporo"},
        {"Hifa fúngica", "hifa", 80, 4, 0, 0, '.', -1, "Filamento septado do micélio"},
        {"Ameba de vida livre", "ameba", 30, 30, 0.5, 0.02, '.', -1, "Pseudópodes; fagocita bactérias"},
        {"Diatomácea", "diatomacea", 30, 10, 2, 0.05, '.', -1, "Frústula de sílica; desliza por secreção de mucilagem"},
        {"Staphylococcus aureus", "coco", 1.0, 1.0, 0, 0, '+', -1, "Cocos Gram-positivos em cachos (ferida)"},
        {"Clostridium (esporulado)", "bastonete_esporo", 4, 0.6, 0, 0, '+', -1, "Bastonete com esporo terminal (contaminação por solo)"},
        {"Bacterioplâncton (coco aquático)", "coco", 0.8, 0.8, 30, 1.5, '-', -1, "Bactérias livres da coluna d'água"},
        {"Plaqueta", "plaqueta", 2.5, 2.5, 0, 0, '.', -1, "Fragmento citoplasmático de megacariócito"},
    };
    return k;
}

namespace micro_math {
double stokesEinstein(double T, double eta, double rUm) noexcept {
    const double r = std::max(1e-9, rUm) * 1e-6;
    return phys::kKB * T / (6.0 * phys::kPi * eta * r) * 1e12;   // µm²/s
}
double resolutionUm(double lambda, double na) noexcept { return 0.61 * lambda / std::max(1e-6, na); }
double fieldDiameterUm(double mag) noexcept { return 20000.0 / std::max(1.0, mag / 10.0); }
int poisson(Rng& rng, double lambda) {
    if (!(lambda > 0)) return 0;
    if (lambda > 60) {
        const double z = rng.normal();
        return std::max(0, static_cast<int>(std::lround(lambda + std::sqrt(lambda) * z)));
    }
    const double L = girassol::dm::exp(-lambda);
    int k = 0; double p = 1.0;
    for (;;) { const double u = rng.uniform(); p *= u; if (p <= L) break; ++k; }
    return k;
}
} // namespace micro_math

std::string GiraV10OmegaEngine::sample(const World& w, SampleType t, int x, int y, std::uint32_t citizenId, double mag, int maxOrg) {
    using namespace micro_math;
    MicroscopeSample s;
    s.type = t; s.x = std::clamp(x, 0, w.side() - 1); s.y = std::clamp(y, 0, w.side() - 1); s.citizen = citizenId;
    s.magnification = clampSafe(mag, 40.0, 50000.0);
    s.electron = s.magnification >= 10000.0;
    s.fieldUm = fieldDiameterUm(s.magnification);
    const double obj = s.magnification / 10.0;
    const double na = obj <= 4 ? 0.10 : obj <= 10 ? 0.25 : obj <= 40 ? 0.65 : 1.25;
    s.resolution = s.electron ? 0.002 : resolutionUm(0.55, na);
    const Cell& c = w.cell(s.x, s.y);
    const Citizen* z = findC(w, citizenId);
    const double R = s.fieldUm / 2.0, area = phys::kPi * R * R;
    const double depth = s.magnification >= 400 ? 10.0 : 100.0;
    const double volUl = area * depth * 1e-9;
    const auto& M = microbeTable();
    std::vector<double> lam(M.size(), 0.0);
    switch (t) {
        case SampleType::Agua: {
            s.medium = "Água (lâmina úmida, concentrada ×100 por centrifugação)";
            s.viscosity = 0.89e-3; s.tempK = c.T;
            const double wp = c.waterPathogen;
            lam[2] = 1e4 * wp * volUl;
            lam[5] = 2e3 * c.fauna[static_cast<std::size_t>(Taxon::Roedor)] * (wp + 0.1) * volUl;
            lam[6] = 1.0 * c.fauna[static_cast<std::size_t>(Taxon::Molusco)] * (0.2 + wp) * volUl;
            lam[14] = 200.0 * volUl; lam[17] = 5e4 * (0.2 + wp) * volUl; lam[13] = 5.0 * volUl;
            break;
        }
        case SampleType::Solo: {
            s.medium = "Solo (suspensão + flutuação em sulfato de zinco)";
            s.viscosity = 1.0e-3; s.tempK = c.T;
            lam[4] = 50.0 * c.soilEggs * volUl;
            lam[11] = 5e4 * (0.3 + c.soilMoisture) * volUl; lam[12] = 20.0 * volUl; lam[13] = 10.0 * volUl;
            lam[16] = 2e3 * (0.1 + c.soilEggs) * volUl;
            break;
        }
        case SampleType::Sangue: {
            s.medium = "Sangue (esfregaço delgado, Giemsa)";
            s.viscosity = 1.2e-3; s.tempK = 310.15;
            if (!z) break;
            const double rbc = 0.45 * area / 44.0;
            lam[9] = rbc; lam[10] = rbc / 700.0; lam[18] = rbc / 15.0;
            const auto& in = z->inf;
            auto active = [&](int p) { const auto& f = in[static_cast<std::size_t>(p)]; return (f.st == InfState::E || f.st == InfState::I) ? static_cast<double>(f.load) : 0.0; };
            lam[3] = rbc * 0.08 * active(3);
            lam[7] = rbc * 0.01 * active(7);
            lam[5] = rbc * 0.02 * active(5);
            const double fieldScale = s.electron ? 1.0 : 0.0;
            lam[0] = 60.0 * active(0) * fieldScale; lam[1] = 60.0 * active(1) * fieldScale;
            break;
        }
        case SampleType::Tecido: {
            s.medium = "Tecido (raspado de ferida / biópsia, Gram)";
            s.viscosity = 3.0e-3; s.tempK = 310.15;
            if (!z) break;
            const double wl = z->woundLoad * (1.0 - 0.5 * z->dressing);
            lam[15] = wl * area / 20.0; lam[16] = 0.05 * wl * area / 20.0 * (0.2 + c.soilEggs);
            lam[10] = (wl + z->wound) * area / 400.0; lam[9] = 0.1 * z->wound * area / 44.0;
            const auto& f = z->inf[8];
            if ((f.st == InfState::E || f.st == InfState::I) && s.electron) lam[8] = 80.0 * f.load;
            break;
        }
    }
    s.belowResolution.assign(M.size(), 0);
    const int cap = std::clamp(maxOrg, 10, 2000);
    // patógenos primeiro (prioridade de visualização), depois fundo
    std::vector<int> order;
    for (std::size_t k = 0; k < M.size(); ++k) if (M[k].pathogen >= 0) order.push_back(static_cast<int>(k));
    for (std::size_t k = 0; k < M.size(); ++k) if (M[k].pathogen < 0) order.push_back(static_cast<int>(k));
    int malariaInfected = poisson(rng_, lam[3]);
    for (int k : order) {
        const auto uk = static_cast<std::size_t>(k);
        if (k == 3) continue;   // trofozoítos são desenhados como hemácias parasitadas
        int nk = poisson(rng_, lam[uk]);
        const auto& sp = M[uk];
        const bool resolvable = std::max(sp.lengthUm, sp.widthUm) >= s.resolution;
        if (!resolvable) { s.belowResolution[uk] = nk; continue; }
        for (int i = 0; i < nk && static_cast<int>(s.org.size()) < cap; ++i) {
            Organism o; o.kind = static_cast<std::uint8_t>(k);
            const double rr = R * std::sqrt(rng_.uniform());
            const double th = rng_.uniform(0.0, 2.0 * phys::kPi);
            o.x = rr * girassol::dm::cos(th); o.y = rr * girassol::dm::sin(th);
            o.angle = rng_.uniform(0.0, 2.0 * phys::kPi);
            o.speed = s.electron ? 0.0 : sp.speedUmS;
            o.tumbleRate = sp.tumbleHz;
            const double req = 0.5 * girassol::dm::cbrt(sp.lengthUm * sp.widthUm * sp.widthUm);
            o.diffusion = s.electron ? 0.0 : stokesEinstein(s.tempK, s.viscosity, req);
            if (k == 9 && malariaInfected > 0) { o.infected = true; --malariaInfected; }
            s.org.push_back(o);
        }
    }
    micro_ = std::move(s);
    return microscopeStep(0.0);
}

std::string GiraV10OmegaEngine::microscopeStep(double dtS) {
    auto& s = micro_;
    const double R = s.fieldUm / 2.0;
    double left = clampSafe(dtS, 0.0, 2.0);
    while (left > 1e-12) {
        const double h = std::min(0.05, left); left -= h;
        for (auto& o : s.org) {
            if (o.tumbleRate > 0 && rng_.uniform() < 1.0 - girassol::dm::exp(-o.tumbleRate * h)) o.angle = rng_.uniform(0.0, 2.0 * phys::kPi);
            const double sd = std::sqrt(2.0 * o.diffusion * h);
            const double nx = rng_.normal(), ny = rng_.normal();
            o.x += o.speed * girassol::dm::cos(o.angle) * h + sd * nx;
            o.y += o.speed * girassol::dm::sin(o.angle) * h + sd * ny;
            const double r = girassol::dm::hypot(o.x, o.y);
            if (r > R && r > 0) {   // reflexão especular na borda do campo
                const double f = std::max(0.0, 2.0 * R / r - 1.0);
                o.x *= f; o.y *= f; o.angle += phys::kPi;
            }
        }
        s.timeS += h;
    }
    const auto& M = microbeTable();
    std::vector<int> count(M.size(), 0);
    int infected = 0;
    for (const auto& o : s.org) { ++count[o.kind]; infected += o.infected ? 1 : 0; }
    static const char* tn[] = {"Água", "Solo", "Sangue", "Tecido"};
    std::ostringstream j;
    j << "{\"type\":\"" << tn[static_cast<int>(s.type)] << "\",\"medium\":\"" << esc(s.medium) << "\",\"x\":" << s.x << ",\"y\":" << s.y
      << ",\"citizen\":" << s.citizen << ",\"magnification\":" << r3(s.magnification) << ",\"fieldUm\":" << r3(s.fieldUm)
      << ",\"resolutionUm\":" << r3(s.resolution) << ",\"electron\":" << (s.electron ? "true" : "false") << ",\"timeS\":" << r3(s.timeS)
      << ",\"infectedRbc\":" << infected << ",\"kinds\":[";
    bool first = true;
    for (std::size_t k = 0; k < M.size(); ++k) {
        if (!count[k] && !(k < s.belowResolution.size() && s.belowResolution[k])) continue;
        j << (first ? "" : ",") << "{\"id\":" << k << ",\"label\":\"" << esc(M[k].label) << "\",\"shape\":\"" << M[k].shape
          << "\",\"lengthUm\":" << M[k].lengthUm << ",\"widthUm\":" << M[k].widthUm << ",\"gram\":\"" << M[k].gram
          << "\",\"pathogen\":" << M[k].pathogen << ",\"count\":" << count[k]
          << ",\"belowResolution\":" << (k < s.belowResolution.size() ? s.belowResolution[k] : 0) << ",\"note\":\"" << esc(M[k].note) << "\"}";
        first = false;
    }
    j << "],\"org\":[";
    for (std::size_t i = 0; i < s.org.size(); ++i) {
        const auto& o = s.org[i];
        j << (i ? "," : "") << '[' << static_cast<int>(o.kind) << ',' << r3(o.x) << ',' << r3(o.y) << ',' << r3(o.angle) << ',' << (o.infected ? 1 : 0) << ']';
    }
    j << "]}";
    return j.str();
}

// ═════════════ V8 Câmera, vigília e liminaridade ═════════════
namespace sense_math {
void criticalSpring(SpringAxis& a, double target, double w, double dt) noexcept {
    const double x0 = a.x - target, v0 = a.v;
    const double e = girassol::dm::exp(-w * dt);
    const double c = v0 + w * x0;
    a.x = target + (x0 + c * dt) * e;
    a.v = (v0 - w * c * dt) * e;
}
} // namespace sense_math

void GiraV10OmegaEngine::setSilentVigil(bool on) {
    if (on) { cam_.mode = CameraMode::Vigilia; cam_.dwellS = 1e9; }
    else if (cam_.mode == CameraMode::Vigilia) cam_.mode = CameraMode::Livre;
}
void GiraV10OmegaEngine::setCamera(int mode, double x, double y, std::uint32_t follow) {
    if (mode == 2) { setSilentVigil(true); return; }
    cam_.mode = mode == 1 ? CameraMode::Seguir : CameraMode::Livre;
    cam_.targetX = x; cam_.targetY = y; cam_.follow = follow;
}

std::vector<Salient> GiraV10OmegaEngine::salience(const World& w) const {
    std::vector<Salient> out;
    for (const auto& e : w.events) if (e.active) {
        const double base = isDangerous(e.type) ? 1.5 : 0.8;
        out.push_back({std::string(weatherEventName(e.type)) + (e.scale.empty() ? "" : " " + e.scale), e.x, e.y, base * (1.0 + girassol::dm::log1p(std::max(0.0, e.intensity)) / 3.0)});
    }
    double bestFire = 0; int fx = 0, fy = 0;
    for (int y = 0; y < w.side(); ++y) for (int x = 0; x < w.side(); ++x)
        if (w.cell(x, y).fire > bestFire) { bestFire = w.cell(x, y).fire; fx = x; fy = y; }
    if (bestFire > 0.2) out.push_back({"Frente de fogo", fx + 0.5, fy + 0.5, 1.5 * bestFire + 0.5});
    const std::int64_t now = w.tick();
    for (const auto& l : w.logToday) {
        if (now - l.tick > 6) continue;
        const Citizen* z = findC(w, l.actor);
        if (!z) continue;
        if (l.kind == LogKind::Nascimento) out.push_back({"Nascimento: " + z->name, z->x + 0.5, z->y + 0.5, 1.2});
        else if (l.kind == LogKind::Morte) out.push_back({"Luto por " + z->name, z->x + 0.5, z->y + 0.5, 1.0});
    }
    for (const auto& h : w.huntStagesToday) if (now - h.tick <= 1 && h.phase == HuntPhase::Abate) out.push_back({"Caça em curso", h.x + 0.5, h.y + 0.5, 0.9});
    for (const auto& cl : w.conversationsToday) if (now - cl.tick <= 1) {
        const Citizen* z = findC(w, cl.speaker);
        if (z) { out.push_back({std::string(cl.libras ? "Conversa em LIBRAS: " : "Conversa: ") + z->name, z->x + 0.5, z->y + 0.5, cl.libras ? 0.55 : 0.4}); }
    }
    for (const auto& s : w.structures) if (!s.destroyed && s.stage < BuildStage::Ocupada) out.push_back({"Obra em andamento", s.x + 0.5, s.y + 0.5, 0.3});
    std::stable_sort(out.begin(), out.end(), [](const Salient& a, const Salient& b) { return a.score > b.score; });
    if (out.size() > 24) out.resize(24);
    return out;
}

std::vector<Liminal> GiraV10OmegaEngine::liminal(const World& w) const {
    std::vector<Liminal> out;
    for (const auto& s : w.structures) if (s.destroyed || s.stage == BuildStage::Ruina)
        out.push_back({"ruína", std::string("Restos de ") + (s.type == StructureType::Oca ? "oca" : "casa") + " — memória material do assentamento", s.x, s.y, 1.0});
    struct G { double g; int x, y; };
    std::vector<G> eco;
    const int n = w.side();
    for (int y = 1; y + 1 < n; ++y) for (int x = 1; x + 1 < n; ++x) {
        const Cell& c = w.cell(x, y);
        if (isWater(c.terrain) || c.biomass < 2.0 || c.biomass > 25.0) continue;
        double m = 0; for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) if (dx || dy) m += w.cell(x + dx, y + dy).biomass;
        const double g = std::fabs(c.biomass - m / 8.0);
        if (g > 6.0) eco.push_back({g, x, y});
    }
    std::stable_sort(eco.begin(), eco.end(), [](const G& a, const G& b) { return a.g > b.g; });
    for (std::size_t i = 0; i < std::min<std::size_t>(6, eco.size()); ++i)
        out.push_back({"ecótono", "Borda mata–campo: gradiente abrupto de biomassa", eco[i].x, eco[i].y, eco[i].g / 20.0});
    int fords = 0;
    for (int y = 0; y < n && fords < 4; ++y) for (int x = 0; x < n && fords < 4; ++x) {
        if (w.cell(x, y).terrain != Terrain::River) continue;
        const auto& sc = strata_.cells();
        const auto i = static_cast<std::size_t>(w.idx(x, y));
        if (i < sc.size() && sc[i].dischargeM3s < 5.0) {
            bool nearPeople = false;
            for (const auto& z : w.citizens) if (z.alive && std::abs(z.x - x) + std::abs(z.y - y) <= 4) { nearPeople = true; break; }
            if (nearPeople) { out.push_back({"vau", "Travessia rasa do rio usada pelos cidadãos", x, y, 0.6}); ++fords; }
        }
    }
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        const Cell& c = w.cell(x, y);
        if (c.carrionKg > 20.0) out.push_back({"ossário", "Restos de caça visitados por necrófagos", x, y, std::min(1.0, c.carrionKg / 200.0)});
        if (out.size() > 24) return out;
    }
    return out;
}

std::string GiraV10OmegaEngine::observerJson(const World& w, double dtS, int viewDistance) {
    using sense_math::criticalSpring;
    cam_.viewDistance = std::clamp(viewDistance, 4, 160);
    const double dt = clampSafe(dtS, 0.0, 1.0);
    const auto sal = salience(w);
    if (cam_.mode == CameraMode::Vigilia) {
        cam_.dwellS += dt;
        double cur = 0;
        for (const auto& s : sal) if (s.label == cam_.focus) { cur = s.score; break; }
        cam_.focusSalience = cur;
        if (!sal.empty() && (cam_.focus.empty() || cur <= 0.0 || (cam_.dwellS >= 20.0 && sal.front().score > 1.3 * cur))) {
            cam_.focus = sal.front().label; cam_.focusSalience = sal.front().score; cam_.dwellS = 0;
            cam_.targetX = sal.front().x; cam_.targetY = sal.front().y;
        } else if (cur > 0) {
            for (const auto& s : sal) if (s.label == cam_.focus) { cam_.targetX = s.x; cam_.targetY = s.y; break; }
        }
        cam_.targetH = 8.0 + 4.0 * (1.0 - std::min(1.0, cam_.focusSalience / 2.0));
    } else if (cam_.mode == CameraMode::Seguir) {
        if (const Citizen* z = findC(w, cam_.follow); z && z->alive) { cam_.targetX = z->x + 0.5; cam_.targetY = z->y + 0.5; cam_.focus = z->name; }
        cam_.targetH = 6.0;
    } else {
        cam_.focus = "Livre"; cam_.targetH = 18.0;
    }
    const double n = w.side();
    cam_.targetX = clampSafe(cam_.targetX, 0.0, n); cam_.targetY = clampSafe(cam_.targetY, 0.0, n);
    criticalSpring(cam_.x, cam_.targetX, 1.2, dt);
    criticalSpring(cam_.y, cam_.targetY, 1.2, dt);
    criticalSpring(cam_.h, cam_.targetH, 0.8, dt);
    const double half = cam_.viewDistance / 2.0;
    std::ostringstream j;
    static const char* mn[] = {"Livre", "Seguir", "Vigília Silenciosa"};
    j << "{\"mode\":\"" << mn[static_cast<int>(cam_.mode)] << "\",\"readOnly\":" << (cam_.mode == CameraMode::Vigilia ? "true" : "false")
      << ",\"x\":" << r3(cam_.x.x) << ",\"y\":" << r3(cam_.y.x) << ",\"h\":" << r3(cam_.h.x)
      << ",\"targetX\":" << r3(cam_.targetX) << ",\"targetY\":" << r3(cam_.targetY) << ",\"focus\":\"" << esc(cam_.focus)
      << "\",\"dwellS\":" << r3(std::min(cam_.dwellS, 1e6)) << ",\"viewDistance\":" << cam_.viewDistance
      << ",\"visible\":[" << r3(std::max(0.0, cam_.x.x - half)) << ',' << r3(std::max(0.0, cam_.y.x - half)) << ','
      << r3(std::min(n, cam_.x.x + half)) << ',' << r3(std::min(n, cam_.y.x + half)) << "],\"salience\":[";
    for (std::size_t i = 0; i < std::min<std::size_t>(5, sal.size()); ++i)
        j << (i ? "," : "") << "{\"label\":\"" << esc(sal[i].label) << "\",\"x\":" << r3(sal[i].x) << ",\"y\":" << r3(sal[i].y) << ",\"score\":" << r3(sal[i].score) << '}';
    j << "],\"liminal\":[";
    const auto lim = liminal(w);
    for (std::size_t i = 0; i < lim.size(); ++i)
        j << (i ? "," : "") << "{\"kind\":\"" << esc(lim[i].kind) << "\",\"note\":\"" << esc(lim[i].note) << "\",\"x\":" << lim[i].x << ",\"y\":" << lim[i].y << ",\"intensity\":" << r3(lim[i].intensity) << '}';
    j << "]}";
    return j.str();
}

// ═════════════ Áudio procedural ═════════════
AmbientState GiraV10OmegaEngine::ambientAt(const World& w, double fx, double fy) const {
    AmbientState a;
    const int x = std::clamp(static_cast<int>(fx), 0, w.side() - 1), y = std::clamp(static_cast<int>(fy), 0, w.side() - 1);
    const Cell& c = w.cell(x, y);
    a.rainMmH = c.precipMmH; a.windMs = girassol::dm::hypot(c.u, c.v);
    for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx)
        if (w.inBounds(x + dx, y + dy)) a.fire = std::max(a.fire, w.cell(x + dx, y + dy).fire * (dx || dy ? 0.5 : 1.0));
    a.birds = c.fauna[static_cast<std::size_t>(Taxon::AveFrugivora)] + 0.3 * c.fauna[static_cast<std::size_t>(Taxon::AveRapina)];
    a.insects = c.fauna[static_cast<std::size_t>(Taxon::Ortoptero)] + c.fauna[static_cast<std::size_t>(Taxon::Hemiptero)];
    a.daylight = std::max(0.0, girassol::dm::sin((w.hourOfDay() - 6.0) / 12.0 * phys::kPi));
    for (int dy = -2; dy <= 2; ++dy) for (int dx = -2; dx <= 2; ++dx)
        if (w.inBounds(x + dx, y + dy) && w.cell(x + dx, y + dy).terrain == Terrain::River) a.river = std::max(a.river, 1.0 - 0.3 * std::max(std::abs(dx), std::abs(dy)));
    double best = 1e18;
    for (const auto& e : w.events) if (e.active && (e.type == WeatherEventType::Tempestade || e.type == WeatherEventType::Furacao || e.type == WeatherEventType::Granizo)) {
        const double dkm = girassol::dm::hypot(e.x - fx, e.y - fy) * w.cfg.cellSizeM / 1000.0;
        if (dkm < best && dkm < 40.0) { best = dkm; a.thunderDistanceKm = dkm; a.thunderPan = clampSafe((e.x - fx) / (girassol::dm::hypot(e.x - fx, e.y - fy) + 1e-9), -1.0, 1.0); }
    }
    a.thunderAgeS = std::fmod(thunderClockS_, 12.0);
    return a;
}

namespace audio {
std::vector<std::int16_t> render(const AmbientState& s, int frames, int sr, std::uint64_t seed) {
    frames = std::clamp(frames, 0, 1 << 20); sr = std::clamp(sr, 8000, 96000);
    std::vector<std::int16_t> out(static_cast<std::size_t>(frames) * 2, 0);
    Rng rng(seed ^ 0xA0D10ULL);
    double b0 = 0, b1 = 0, b2 = 0, brown = 0, brownT = 0, lpW = 0, lpR = 0, hpPrev = 0;
    double drop = 0, crackle = 0, chirpT = -1, chirpF = 3000, phase = 0, insectPh = 0;
    const double rainA = 0.35 * std::sqrt(clampSafe(s.rainMmH / 20.0, 0.0, 1.5));
    const double windA = 0.4 * clampSafe(s.windMs / 20.0, 0.0, 1.5);
    const double fireA = 0.5 * clampSafe(s.fire, 0.0, 1.0);
    const double birdRate = 0.8 * clampSafe(s.birds, 0.0, 2.0) * s.daylight;
    const double insectA = 0.05 * clampSafe(s.insects, 0.0, 2.0) * (1.0 - s.daylight);
    const double riverA = 0.15 * clampSafe(s.river, 0.0, 1.0);
    const double thDelay = s.thunderDistanceKm >= 0 ? thunderDelayS(s.thunderDistanceKm) : -1.0;
    const double thA = s.thunderDistanceKm >= 0 ? 0.9 / (1.0 + 0.3 * s.thunderDistanceKm) : 0.0;
    const double thLp = s.thunderDistanceKm >= 0 ? girassol::dm::exp(-2.0 * phys::kPi * std::max(40.0, 400.0 / (1.0 + s.thunderDistanceKm)) / sr) : 0.0;
    const double t0 = thDelay >= 0 ? std::fmod(thDelay - s.thunderAgeS + 120.0, 12.0) : -1.0;
    for (int i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / sr;
        const double white = rng.uniform(-1.0, 1.0);
        // ruído rosa (filtro de Paul Kellet, 3 polos)
        b0 = 0.99765 * b0 + white * 0.0990460; b1 = 0.96300 * b1 + white * 0.2965164; b2 = 0.57000 * b2 + white * 1.0526913;
        const double pink = (b0 + b1 + b2 + white * 0.1848) * 0.2;
        brown = clampSafe(brown + 0.02 * white, -1.0, 1.0) * 0.999;
        // vento: rosa passa-baixa com rajadas (LFO lento)
        const double gust = 0.6 + 0.4 * girassol::dm::sin(2.0 * phys::kPi * 0.13 * t + 1.7) * girassol::dm::sin(2.0 * phys::kPi * 0.031 * t);
        lpW += 0.05 * (pink - lpW);
        double L = windA * gust * lpW * 3.0, R = windA * gust * lpW * 2.6;
        // chuva: ruído branco passa-alta + gotas impulsivas
        const double hp = white - hpPrev; hpPrev = white;
        if (rainA > 0 && rng.uniform() < 40.0 * rainA / sr * 60.0) drop = rng.uniform(0.3, 1.0);
        drop *= 0.995;
        L += rainA * (0.35 * hp + 0.5 * drop * white); R += rainA * (0.35 * hp - 0.5 * drop * white);
        // rio: rosa grave
        lpR += 0.02 * (pink - lpR);
        L += riverA * lpR * 4.0; R += riverA * lpR * 4.0;
        // fogo: estalos (Poisson) + rugido browniano
        if (fireA > 0 && rng.uniform() < 30.0 * fireA / sr) crackle = rng.uniform(0.5, 1.0);
        crackle *= 0.97;
        L += fireA * (0.6 * crackle * white + 0.5 * brown); R += fireA * (0.6 * crackle * white + 0.5 * brown);
        // pássaros: chilreios FM (varredura 2–5 kHz)
        if (chirpT < 0 && birdRate > 0 && rng.uniform() < birdRate / sr) { chirpT = 0; chirpF = rng.uniform(2000.0, 5000.0); }
        if (chirpT >= 0) {
            const double env = girassol::dm::sin(phys::kPi * chirpT / 0.15);
            phase += 2.0 * phys::kPi * (chirpF + 1500.0 * girassol::dm::sin(2.0 * phys::kPi * 18.0 * chirpT)) / sr;
            const double v = 0.12 * env * girassol::dm::sin(phase);
            L += v * 0.7; R += v * 1.0;
            chirpT += 1.0 / sr; if (chirpT > 0.15) chirpT = -1;
        }
        // insetos noturnos: portadora 4.5 kHz com AM de 30 Hz
        insectPh += 2.0 * phys::kPi * 4500.0 / sr;
        const double ins = insectA * (0.5 + 0.5 * girassol::dm::sin(2.0 * phys::kPi * 30.0 * t)) * girassol::dm::sin(insectPh);
        L += ins; R += ins * 0.8;
        // trovão: rumor browniano com atraso d/343 e decaimento de 3 s; distância filtra agudos
        if (t0 >= 0 && t >= t0) {
            const double age = t - t0;
            brownT = thLp * brownT + (1.0 - thLp) * white * 8.0;
            const double env = girassol::dm::exp(-age / 3.0) * (age < 0.05 ? age / 0.05 : 1.0);
            const double th = thA * env * brownT;
            L += th * (1.0 - 0.5 * s.thunderPan); R += th * (1.0 + 0.5 * s.thunderPan);
        }
        out[static_cast<std::size_t>(2 * i)] = static_cast<std::int16_t>(std::lround(girassol::dm::tanh(L) * 29490.0));
        out[static_cast<std::size_t>(2 * i + 1)] = static_cast<std::int16_t>(std::lround(girassol::dm::tanh(R) * 29490.0));
    }
    return out;
}
} // namespace audio

std::vector<std::int16_t> GiraV10OmegaEngine::renderAudio(const World& w, int frames, int sr) {
    const auto a = ambientAt(w, cam_.x.x, cam_.y.x);
    const auto pcm = audio::render(a, frames, sr, (static_cast<std::uint64_t>(w.tick()) << 20) ^ audioCounter_++);
    thunderClockS_ += static_cast<double>(std::max(0, frames)) / std::max(8000, sr);
    return pcm;
}

// ═════════════ FABRIK ═════════════
namespace ik {
double dist(const Vec3& a, const Vec3& b) noexcept { return std::sqrt(sq(a.x - b.x) + sq(a.y - b.y) + sq(a.z - b.z)); }
namespace {
Vec3 along(const Vec3& from, const Vec3& to, double len) {
    const double d = dist(from, to);
    if (d < 1e-12) return {from.x + len, from.y, from.z};
    const double t = len / d;
    return {from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t, from.z + (to.z - from.z) * t};
}
} // namespace
int fabrik(std::vector<Vec3>& p, const Vec3& target, double tol, int maxIter) {
    const std::size_t n = p.size();
    if (n < 2) return 0;
    std::vector<double> len(n - 1);
    double total = 0;
    for (std::size_t i = 0; i + 1 < n; ++i) { len[i] = dist(p[i], p[i + 1]); total += len[i]; }
    const Vec3 root = p[0];
    if (dist(root, target) >= total) {   // alvo inalcançável: estende a cadeia em linha reta
        for (std::size_t i = 0; i + 1 < n; ++i) p[i + 1] = along(p[i], target, len[i]);
        return 1;
    }
    int it = 0;
    while (it < maxIter && dist(p[n - 1], target) > tol) {
        p[n - 1] = target;                                          // passe para trás
        for (std::size_t i = n - 1; i-- > 0;) p[i] = along(p[i + 1], p[i], len[i]);
        p[0] = root;                                                // passe para frente
        for (std::size_t i = 0; i + 1 < n; ++i) p[i + 1] = along(p[i], p[i + 1], len[i]);
        ++it;
    }
    return it;
}
} // namespace ik

std::string GiraV10OmegaEngine::poseJson(const World& w, std::uint32_t id) const {
    const Citizen* z = findC(w, id);
    if (!z) return "{}";
    const double k = std::min(1.0, 0.45 + std::min(18.0, z->ageYears) / 18.0 * 0.55);   // escala corporal pela idade
    const double slope = girassol::dm::tan(clampSafe(static_cast<double>(w.cell(z->x, z->y).slopeDeg), 0.0, 45.0) * phys::kPi / 180.0);
    const double ph = static_cast<double>(w.tick() % 24) * 0.7;
    auto S = [&](double x, double y, double zz) { return Vec3{x * k, y * k, zz * k}; };
    Vec3 handR = S(0.35, 0.95, 0.15), handL = S(-0.35, 0.95, 0.10);
    switch (z->lastAction) {
        case Action::Cacar: handR = S(0.25, 1.55, 0.55); handL = S(-0.15, 1.30, 0.45); break;           // arremesso de lança
        case Action::Construir: handR = S(0.20, 0.95 + 0.2 * girassol::dm::sin(ph), 0.45); handL = S(-0.10, 0.90, 0.40); break;
        case Action::Coletar: case Action::ColetarMaterial: handR = S(0.20, 0.25, 0.35); handL = S(-0.15, 0.30, 0.30); break;
        case Action::Tratar: case Action::FabricarRemedio: case Action::FabricarArma: handR = S(0.12, 0.85, 0.35); handL = S(-0.12, 0.85, 0.35); break;
        case Action::Conversar: if (z->mute) { handR = S(0.18, 1.25, 0.30); handL = S(-0.18, 1.20, 0.30); } break;   // LIBRAS: mãos no espaço de sinalização
        default: break;
    }
    std::vector<std::pair<std::string, std::vector<Vec3>>> chains;
    auto chain = [&](const std::string& name, std::vector<Vec3> j, const Vec3& tgt) {
        ik::fabrik(j, tgt, 1e-4, 24); chains.emplace_back(name, std::move(j));
    };
    chain("bracoDireito", {S(0.20, 1.45, 0), S(0.20, 1.15, 0), S(0.20, 0.88, 0)}, handR);
    chain("bracoEsquerdo", {S(-0.20, 1.45, 0), S(-0.20, 1.15, 0), S(-0.20, 0.88, 0)}, handL);
    chain("pernaDireita", {S(0.10, 1.00, 0), S(0.10, 0.55, 0.02), S(0.10, 0.12, 0)}, S(0.10, 0.12 + slope * 0.15, 0.15));
    chain("pernaEsquerda", {S(-0.10, 1.00, 0), S(-0.10, 0.55, 0.02), S(-0.10, 0.12, 0)}, S(-0.10, 0.12 - slope * 0.15, -0.15));
    chain("coluna", {S(0, 1.00, 0), S(0, 1.25, 0), S(0, 1.50, 0), S(0, 1.65, 0)}, S(0, 1.65, z->lastAction == Action::Coletar ? 0.30 : 0.02));
    std::ostringstream j;
    j << "{\"citizen\":" << id << ",\"action\":\"" << actionName(z->lastAction) << "\",\"scale\":" << r3(k) << ",\"chains\":{";
    for (std::size_t c = 0; c < chains.size(); ++c) {
        j << (c ? "," : "") << '"' << chains[c].first << "\":[";
        for (std::size_t i = 0; i < chains[c].second.size(); ++i) {
            const auto& p = chains[c].second[i];
            j << (i ? "," : "") << '[' << r3(p.x) << ',' << r3(p.y) << ',' << r3(p.z) << ']';
        }
        j << ']';
    }
    j << "}}";
    return j.str();
}

} // namespace girassol::omega
