// Projeto Girassol v3.1.0 — crafting.cpp (Lote 2)
// Fabricação por receitas: recursos da mata/solo/fauna → armas (eficácia de caça/defesa, durabilidade, desgaste)
// e remédios (matriz de eficácia por alvo: ferimento, bactéria, vírus, parasita, sintoma, desidratação).
// Resistência: equação do replicador com solução logística exata (Teorema T12).
#include "girassol/detmath.hpp"
#include "girassol/lifesystems.hpp"

namespace girassol {
using namespace phys;

const std::array<WeaponSpec, kWeaponTypes>& weaponTable() {
    static const std::array<WeaponSpec, kWeaponTypes> k = {{
        {WeaponType::Nenhuma, "mãos", 0.00, 0.05, 0.000, 0.3},
        {WeaponType::Lanca, "lança", 0.55, 0.60, 0.050, 0.2},
        {WeaponType::ArcoFlecha, "arco e flecha", 0.90, 0.35, 0.040, 0.5},
        {WeaponType::Zarabatana, "zarabatana", 0.70, 0.10, 0.030, 0.8},
        {WeaponType::Armadilha, "armadilha", 0.60, 0.00, 0.080, 1.0},
        {WeaponType::Borduna, "borduna", 0.30, 0.50, 0.025, 0.1},
    }};
    return k;
}

const char* weaponName(WeaponType w) noexcept {
    const auto i = static_cast<int>(w);
    return (i >= 0 && i < kWeaponTypes) ? weaponTable()[static_cast<std::size_t>(i)].nome : "?";
}
const char* remedyName(RemedyType r) noexcept {
    static const char* k[] = {"chá de ervas", "casca amarga", "soro caseiro", "cataplasma", "vermífugo de erva-de-santa-maria", "mel e própolis"};
    const auto i = static_cast<int>(r); return (i >= 0 && i < kRemedyTypes) ? k[i] : "?";
}

const std::vector<Recipe>& recipeTable() {
    using K = RecipeKind;
    auto W = [](WeaponType t) { return static_cast<int>(t); };
    auto R = [](RemedyType t) { return static_cast<int>(t); };
    //                nome                         kind     out                         techs                                wood fib  stone herbs water bone  poll  h
    static const std::vector<Recipe> k = {
        {"arco e flecha",              K::Arma, W(WeaponType::ArcoFlecha), TechArco | TechCordoaria,        3.0, 2.0, 0.0, 0.00, 0.0, 0.0, 0.0, 3.0},
        {"zarabatana com dardo",       K::Arma, W(WeaponType::Zarabatana), TechZarabatana,                  2.0, 1.0, 0.0, 0.05, 0.0, 0.0, 0.0, 2.0},
        {"lança com ponta de osso",    K::Arma, W(WeaponType::Lanca),      TechLanca | TechOsso,            2.0, 0.0, 0.0, 0.00, 0.0, 0.5, 0.0, 2.0},
        {"lança de pedra lascada",     K::Arma, W(WeaponType::Lanca),      TechLanca | TechPedra,           2.0, 0.0, 1.0, 0.00, 0.0, 0.0, 0.0, 2.0},
        {"armadilha de laço",          K::Arma, W(WeaponType::Armadilha),  TechArmadilha | TechCordoaria,   1.0, 3.0, 0.0, 0.00, 0.0, 0.0, 0.0, 2.0},
        {"borduna",                    K::Arma, W(WeaponType::Borduna),    0u,                              3.0, 0.0, 0.0, 0.00, 0.0, 0.0, 0.0, 1.0},
        {"faca de osso",               K::Ferramenta, 0,                   TechOsso,                        0.0, 0.0, 0.0, 0.00, 0.0, 0.5, 0.0, 1.0},
        {"soro caseiro",               K::Remedio, R(RemedyType::SoroCaseiro), TechSoro,                    0.0, 0.0, 0.0, 0.00, 1.0, 0.0, 0.0, 0.5},
        {"casca amarga (quina)",       K::Remedio, R(RemedyType::CascaAmarga), TechCascaAmarga,             1.0, 0.0, 0.0, 0.10, 0.0, 0.0, 0.0, 1.0},
        {"cataplasma de folhas",       K::Remedio, R(RemedyType::Cataplasma),  TechCataplasma,              0.0, 0.3, 0.0, 0.25, 0.0, 0.0, 0.0, 1.0},
        {"vermífugo de erva-de-santa-maria", K::Remedio, R(RemedyType::Vermifugo), TechVermifugo,           0.0, 0.0, 0.0, 0.30, 0.0, 0.0, 0.0, 1.0},
        {"mel e própolis de jataí",    K::Remedio, R(RemedyType::MelPropolis), TechMeliponicultura,         0.2, 0.0, 0.0, 0.00, 0.0, 0.0, 0.3, 1.0},
        {"chá de ervas",               K::Remedio, R(RemedyType::ChaDeErvas),  TechErvas,                   0.0, 0.0, 0.0, 0.20, 0.0, 0.0, 0.0, 0.5},
    };
    return k;
}

bool canCraft(const Citizen& z, const Recipe& r, const Cell& c) noexcept {
    if ((z.knowledge & r.techs) != r.techs) return false;
    return z.wood + 1e-9 >= r.wood && z.fiber + 1e-9 >= r.fiber && z.stone + 1e-9 >= r.stone && z.herbsKg + 1e-9 >= r.herbs
        && z.waterL + 1e-9 >= r.waterL && z.boneKg + 1e-9 >= r.bone
        && c.fauna[static_cast<std::size_t>(Taxon::Himenoptero)] + 1e-9 >= r.minPollinators;
}

namespace craft_math {
double weaponEffectiveness(double base, double quality, double durability) noexcept {
    return std::max(0.0, base) * clampSafe(quality, 0.0, 1.2) * (0.5 + 0.5 * clampSafe(durability, 0.0, 1.0));
}
double wearPerUse(double baseWear, double massKg, bool wet) noexcept {
    return std::max(0.0, baseWear) * (1.0 + std::max(0.0, massKg) / 60.0) * (wet ? 1.3 : 1.0);
}
double resistanceStep(double r, double u, double s, double c, double dt) noexcept {
    r = clampSafe(r, 1e-4, 0.95);
    const double g = s * clampSafe(u, 0.0, 1.0) - c;               // aptidão relativa da cepa resistente
    const double odds = r / (1.0 - r) * girassol::dm::exp(g * dt);         // logística exata: log-odds lineares em t
    return clampSafe(odds / (1.0 + odds), 1e-4, 0.95);
}
} // namespace craft_math

bool craft(World& w, Citizen& z, const Recipe& r) {
    const Cell& c = w.cell(z.x, z.y);
    if (!canCraft(z, r, c)) return false;
    z.wood -= r.wood; z.fiber -= r.fiber; z.stone -= r.stone; z.herbsKg -= r.herbs; z.waterL -= r.waterL; z.boneKg -= r.bone;
    const double motivation = 0.7 + 0.6 * clampSafe(z.mood, 0.0, 1.0);
    double quality = 0.0;
    switch (r.kind) {
        case RecipeKind::Arma: {
            const auto t = static_cast<WeaponType>(r.output);
            const auto& sp = weaponTable()[static_cast<std::size_t>(r.output)];
            quality = clampSafe(0.5 + 0.4 * z.skillCraft * motivation + (r.bone > 0 ? 0.1 : 0.0), 0.3, 1.0);
            const double dur = 0.6 + 0.4 * z.skillCraft;
            const auto& cur = weaponTable()[static_cast<std::size_t>(z.weapon)];
            const double effNew = craft_math::weaponEffectiveness(sp.hunt + 0.3 * sp.defense, quality, dur);
            const double effOld = craft_math::weaponEffectiveness(cur.hunt + 0.3 * cur.defense, z.weaponQuality, z.weaponDurability);
            if (effNew >= effOld || z.weaponDurability <= 0.0) { z.weapon = t; z.weaponQuality = quality; z.weaponDurability = dur; }
            z.skillCraft = clampSafe(z.skillCraft + 0.03, 0.0, 1.0);
            w.log(LogKind::Fabricacao, z.id, z.name + " fabricou " + r.nome);
            break;
        }
        case RecipeKind::Remedio:
            z.remedies[static_cast<std::size_t>(r.output)]++;
            quality = clampSafe(0.7 + 0.3 * z.skillHeal, 0.0, 1.0);
            z.skillHeal = clampSafe(z.skillHeal + 0.02, 0.0, 1.0);
            if (r.minPollinators > 0) {   // meliponicultura: coleta sustentável reduz levemente a colônia local
                Cell& cm = w.cell(z.x, z.y);
                auto& h = cm.fauna[static_cast<std::size_t>(Taxon::Himenoptero)];
                h = std::max(0.0, h - 0.002);
            }
            w.log(LogKind::Fabricacao, z.id, z.name + " preparou " + r.nome);
            break;
        case RecipeKind::Ferramenta:
            z.boneKnife = clampSafe(0.6 + 0.4 * z.skillCraft, 0.0, 1.0);
            quality = z.boneKnife;
            z.skillCraft = clampSafe(z.skillCraft + 0.02, 0.0, 1.0);
            w.log(LogKind::Fabricacao, z.id, z.name + " fez uma " + r.nome);
            break;
    }
    w.craftedToday.push_back({w.tick(), z.id, r.nome, r.kind == RecipeKind::Arma, quality});
    return true;
}

double remedyTargetEfficacy(RemedyType r, Target t) noexcept {
    //                         Ferim  Bact  Vírus Paras Sint  Desid
    static const double k[kRemedyTypes][kTargets] = {
        {0.10, 0.15, 0.25, 0.05, 0.60, 0.10},   // chá de ervas (antitérmico/analgésico leve)
        {0.00, 0.10, 0.00, 0.20, 0.40, 0.00},   // casca amarga (quinina-like)
        {0.00, 0.20, 0.00, 0.00, 0.30, 0.95},   // soro de reidratação oral
        {0.80, 0.40, 0.00, 0.00, 0.30, 0.00},   // cataplasma (antisséptico tópico)
        {0.00, 0.00, 0.00, 0.20, 0.20, 0.00},   // vermífugo (ascaridol)
        {0.50, 0.50, 0.10, 0.00, 0.30, 0.00},   // mel/própolis (antimicrobiano, cicatrizante)
    };
    const auto i = static_cast<int>(r), j = static_cast<int>(t);
    if (i < 0 || i >= kRemedyTypes || j < 0 || j >= kTargets) return 0.0;
    return k[i][j];
}

namespace {
Target primaryTarget(int p) noexcept {
    switch (p) {
        case 0: return Target::Virus;
        case 1: case 2: return Target::Desidratacao;
        case 5: return Target::Bacteria;
        case 8: return Target::Virus;
        default: return Target::Parasita;
    }
}
double sensitivity(int p) noexcept { return p == 7 ? 0.4 : (p == 8 ? 0.05 : 1.0); }
} // namespace

double remedyEfficacy(RemedyType r, int p) noexcept {
    if (p < 0 || p >= kPathogens) return remedyTargetEfficacy(r, Target::Ferimento);
    double prim = remedyTargetEfficacy(r, primaryTarget(p));
    if (p == 3) { if (r == RemedyType::CascaAmarga) prim = 0.85; if (r == RemedyType::Vermifugo) prim = 0.05; }
    if (p == 4 && r == RemedyType::Vermifugo) prim = 0.75;
    if (p == 6 && r == RemedyType::Vermifugo) prim = 0.60;
    return clampSafe(std::max(prim, 0.5 * remedyTargetEfficacy(r, Target::Sintoma)) * sensitivity(p), 0.0, 1.0);
}

int bestRemedyFor(int p) noexcept {
    int best = 0; double bv = -1;
    for (int r = 0; r < kRemedyTypes; ++r) { const double e = remedyEfficacy(static_cast<RemedyType>(r), p); if (e > bv + 1e-12) { bv = e; best = r; } }
    return best;
}

bool resistanceApplies(int p) noexcept {
    if (p < 0 || p >= kPathogens) return false;
    return pathogenTable()[static_cast<std::size_t>(p)].kind != PathogenKind::Virus;
}

} // namespace girassol
