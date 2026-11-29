// Projeto Girassol v3.1.0 — ecology.cpp
// Mata nativa (Mata Atlântica), 21 grandes grupos de fauna, Lotka–Volterra generalizado
// com resposta funcional de Holling II, curvas de desempenho térmico, polinização,
// decomposição (Q10), ciclo de N, dispersão difusiva estável e reservatórios zoonóticos.
// Integrador exponencial positivo: x_{n+1} = x_n exp(dt g(x_n)) — Teorema T6.
#include "girassol/detmath.hpp"
#include "girassol/world.hpp"

namespace girassol {
using namespace phys;

const std::array<TaxonSpec, kTaxa>& taxonTable() {
    static const std::array<TaxonSpec, kTaxa> k = {{
        {Taxon::MamiferoHerbivoro, "Mamíferos herbívoros", "anta, capivara, veado-catingueiro, cutia, paca", Guild::Herbivoro, false, false, 298, 15, 0.5, 20, 25, 0.010, 0.0, true},
        {Taxon::MamiferoCarnivoro, "Mamíferos carnívoros", "onça-pintada, jaguatirica, lobo-guará, quati", Guild::Carnivoro, false, false, 298, 15, 0.25, 0.5, 30, 0.020, 0.0, false},
        {Taxon::Primata, "Primatas", "bugio, mico-leão-dourado, muriqui, macaco-prego", Guild::Onivoro, false, false, 298, 12, 0.3, 30, 5, 0.008, 0.0, true},
        {Taxon::Quiroptero, "Morcegos", "morcegos frugívoros, nectarívoros, insetívoros, vampiro", Guild::Polinizador, false, false, 298, 12, 0.4, 200, 0.03, 0.020, 0.0, false},
        {Taxon::AveFrugivora, "Aves frugívoras e insetivoras", "tucano, sabiá-laranjeira, jacu, papagaio, beija-flor", Guild::Onivoro, false, false, 298, 14, 0.8, 300, 0.4, 0.030, 0.0, true},
        {Taxon::AveRapina, "Aves de rapina", "gavião-real, carcará, coruja-buraqueira", Guild::Carnivoro, false, false, 298, 15, 0.3, 2, 1.5, 0.030, 0.0, false},
        {Taxon::Reptil, "Répteis", "jararaca, jiboia, teiú, jacaré-de-papo-amarelo, jabuti", Guild::Carnivoro, true, false, 303, 6, 0.6, 50, 2, 0.006, 0.0, true},
        {Taxon::Anfibio, "Anfíbios", "sapo-cururu, perereca, rã-pimenta, cobra-cega", Guild::Insetivoro, true, false, 297, 5, 2.0, 2000, 0.05, 0.008, 5.0, false},
        {Taxon::Peixe, "Peixes", "lambari, traíra, acará, robalo, bagre", Guild::Aquatico, true, true, 298, 6, 1.5, 5000, 0.3, 0.020, 5.5, true},
        {Taxon::Coleoptero, "Coleópteros", "besouro rola-bosta, joaninha, serra-pau, vaga-lume", Guild::Decompositor, true, false, 298, 7, 6, 1e6, 1e-4, 0.015, 0.0, false},
        {Taxon::Lepidoptero, "Lepidópteros", "borboleta-azul (Morpho), mariposas, lagartas", Guild::Polinizador, true, false, 299, 6, 8, 5e5, 5e-4, 0.030, 0.0, false},
        {Taxon::Himenoptero, "Himenópteros", "abelhas sem ferrão (jataí, urucu), formigas, vespas", Guild::Polinizador, true, false, 300, 6, 6, 2e6, 1e-4, 0.020, 0.0, false},
        {Taxon::Diptero, "Dípteros", "Aedes aegypti, Anopheles darlingi, flebotomíneos, moscas", Guild::Vetor, true, false, 300, 5, 20, 5e6, 2e-6, 0.040, 0.0, false},
        {Taxon::Ortoptero, "Ortópteros", "gafanhotos, grilos, esperanças", Guild::Herbivoro, true, false, 302, 6, 5, 2e5, 1e-3, 0.025, 0.0, false},
        {Taxon::Odonato, "Odonatos", "libélulas, donzelinhas", Guild::Insetivoro, true, false, 299, 6, 3, 5e4, 1e-3, 0.025, 5.0, false},
        {Taxon::Hemiptero, "Hemípteros", "cigarras, percevejos, barbeiro (Triatoma infestans)", Guild::Vetor, true, false, 299, 7, 4, 3e5, 1e-4, 0.010, 0.0, false},
        {Taxon::Isoptero, "Isópteros", "cupins (Nasutitermes, Cornitermes)", Guild::Decompositor, true, false, 300, 6, 3, 5e6, 5e-6, 0.004, 0.0, false},
        {Taxon::Aracnideo, "Aracnídeos", "aranhas, escorpião-amarelo, carrapatos, opiliões", Guild::Insetivoro, true, false, 299, 7, 3, 2e5, 1e-3, 0.010, 0.0, false},
        {Taxon::Crustaceo, "Crustáceos", "caranguejo-de-água-doce, camarão-pitu, tatuzinho", Guild::Aquatico, true, true, 298, 6, 2, 1e4, 0.05, 0.010, 6.0, true},
        {Taxon::Molusco, "Moluscos", "caramujo Biomphalaria, caracóis, mexilhão-de-rio", Guild::Herbivoro, true, true, 298, 6, 3, 1e5, 0.01, 0.005, 6.0, false},
        {Taxon::Anelideo, "Anelídeos", "minhocas, minhocuçu, sanguessugas", Guild::Decompositor, true, false, 295, 7, 2, 1e6, 0.005, 0.003, 4.5, false},
        // Lote 2
        {Taxon::Roedor, "Roedores", "preá, rato-do-mato, ouriço-cacheiro, serelepe", Guild::Herbivoro, false, false, 298, 14, 3.0, 500, 0.3, 0.020, 0.0, true},
        {Taxon::Marsupial, "Marsupiais", "gambá-de-orelha-preta, cuíca, cuíca-d'água", Guild::Onivoro, false, false, 297, 13, 1.5, 50, 1.2, 0.015, 0.0, false},
        {Taxon::AveAquatica, "Aves aquáticas", "garça-branca, biguá, martim-pescador, socó", Guild::Carnivoro, false, false, 298, 14, 0.5, 5, 1.0, 0.030, 0.0, true},
        {Taxon::Efemeroptero, "Efemerópteros", "efêmeras (ninfas bioindicadoras de água limpa)", Guild::Aquatico, true, true, 293, 5, 10, 1e5, 1e-4, 0.020, 5.5, false},
    }};
    return k;
}

const std::vector<TrophicLink>& trophicLinks() {
    using T = Taxon;
    static const std::vector<TrophicLink> k = {
        {T::MamiferoCarnivoro, T::MamiferoHerbivoro, 2.0, 1.0, 0.30}, {T::MamiferoCarnivoro, T::Primata, 1.0, 1.0, 0.30},
        {T::MamiferoCarnivoro, T::Reptil, 0.5, 1.0, 0.20},
        {T::AveRapina, T::AveFrugivora, 1.5, 1.0, 0.25}, {T::AveRapina, T::Reptil, 0.8, 1.0, 0.25}, {T::AveRapina, T::Primata, 0.5, 1.0, 0.2},
        {T::AveRapina, T::Anfibio, 0.5, 1.0, 0.2},
        {T::Reptil, T::Anfibio, 2.0, 1.0, 0.25}, {T::Reptil, T::MamiferoHerbivoro, 0.3, 1.0, 0.2}, {T::Reptil, T::AveFrugivora, 0.5, 1.0, 0.2},
        {T::Anfibio, T::Diptero, 3.0, 0.8, 0.3}, {T::Anfibio, T::Coleoptero, 1.0, 0.8, 0.3}, {T::Anfibio, T::Ortoptero, 1.5, 0.8, 0.3},
        {T::Anfibio, T::Aracnideo, 1.0, 0.8, 0.3},
        {T::Peixe, T::Odonato, 1.0, 0.8, 0.3}, {T::Peixe, T::Crustaceo, 1.5, 0.8, 0.3}, {T::Peixe, T::Diptero, 2.0, 0.8, 0.3},
        {T::Quiroptero, T::Lepidoptero, 1.5, 0.8, 0.3}, {T::Quiroptero, T::Diptero, 2.0, 0.8, 0.3}, {T::Quiroptero, T::Coleoptero, 1.0, 0.8, 0.3},
        {T::Odonato, T::Diptero, 4.0, 0.6, 0.35},
        {T::Aracnideo, T::Diptero, 3.0, 0.7, 0.3}, {T::Aracnideo, T::Ortoptero, 2.0, 0.7, 0.3}, {T::Aracnideo, T::Lepidoptero, 1.5, 0.7, 0.3},
        {T::Aracnideo, T::Hemiptero, 1.5, 0.7, 0.3},
        {T::AveFrugivora, T::Ortoptero, 1.0, 1.0, 0.25}, {T::AveFrugivora, T::Lepidoptero, 1.0, 1.0, 0.25}, {T::AveFrugivora, T::Coleoptero, 0.8, 1.0, 0.25},
        {T::Primata, T::Ortoptero, 0.5, 1.0, 0.2},
        {T::Himenoptero, T::Lepidoptero, 0.8, 0.8, 0.25},   // vespas/formigas predadoras de lagartas
        // Lote 2: roedores (presa-chave), marsupiais onívoros, aves piscívoras, efêmeras
        {T::MamiferoCarnivoro, T::Roedor, 1.5, 1.0, 0.25}, {T::AveRapina, T::Roedor, 2.0, 1.0, 0.25}, {T::Reptil, T::Roedor, 1.5, 1.0, 0.25},
        {T::Marsupial, T::Aracnideo, 1.0, 0.8, 0.25}, {T::Marsupial, T::Ortoptero, 1.0, 0.8, 0.25}, {T::Marsupial, T::Coleoptero, 0.8, 0.8, 0.25},
        {T::AveAquatica, T::Peixe, 1.5, 1.0, 0.25}, {T::AveAquatica, T::Crustaceo, 1.0, 1.0, 0.25}, {T::AveAquatica, T::Anfibio, 0.8, 1.0, 0.2},
        {T::Peixe, T::Efemeroptero, 2.0, 0.8, 0.3}, {T::Odonato, T::Efemeroptero, 1.0, 0.6, 0.3},
    };
    return k;
}

namespace ecology_math {
double thermalPerformance(double T, double tOpt, double sigma) noexcept {
    return girassol::dm::exp(-sq((T - tOpt) / std::max(0.5, sigma)));
}
double hollingII(double prey, double a, double h) noexcept {
    const double x = std::max(0.0, prey);
    return a * x / (1.0 + a * h * x);
}
double exponentialStep(double x, double rate, double dt, double maxLog) noexcept {
    const double l = clampSafe(rate * dt, -maxLog, maxLog);
    return std::max(0.0, x) * girassol::dm::exp(l);
}
double rossMacdonaldR0(double m, double a, double b, double c, double mu, double eip, double r) noexcept {
    if (mu <= 0 || r <= 0) return 0.0;
    return m * a * a * b * c * girassol::dm::exp(-mu * eip) / (r * mu);
}
double degreeDayEip(double T) noexcept {
    // Modelo de graus-dia (Detinova; Paaijmans et al. 2009): EIP = DD / (T − T_min), T_min = 16 °C, DD = 111.
    const double tc = T - kT0;
    if (tc <= 16.5) return 60.0;
    return clampSafe(111.0 / (tc - 16.0), 4.0, 60.0);
}
} // namespace ecology_math

namespace {
using namespace ecology_math;

double vegCover(const Cell& c) { return 1.0 - girassol::dm::exp(-0.15 * c.biomass); }

double carrying(const World& w, const Cell& c, int i, bool hasOca, bool hasStructure) {
    const auto& s = taxonTable()[static_cast<std::size_t>(i)];
    const bool water = isWater(c.terrain);
    const double cov = vegCover(c);
    const double moist = clampSafe(c.soilMoisture / 0.3, 0.0, 1.0);
    if (s.aquatico) {
        if (!water && c.terrain != Terrain::Wetland) return 0.0;
        if (static_cast<Taxon>(i) == Taxon::Molusco && c.terrain == Terrain::Ocean) return 0.2;
        if (static_cast<Taxon>(i) == Taxon::Efemeroptero)   // bioindicador: só água doce limpa
            return c.terrain == Terrain::Ocean ? 0.0 : std::max(0.0, 1.0 - 1.5 * c.waterPathogen);
        return c.terrain == Terrain::Ocean ? 0.6 : 1.0;
    }
    if (static_cast<Taxon>(i) == Taxon::AveAquatica) {
        if (water) return c.terrain == Terrain::Ocean ? 0.4 : 0.8;
        if (c.terrain == Terrain::Wetland) return 1.0;
        return 0.05 + 0.1 * vegCover(c);
    }
    if (water) {
        if (static_cast<Taxon>(i) == Taxon::Odonato || static_cast<Taxon>(i) == Taxon::Diptero) return 0.5;
        if (static_cast<Taxon>(i) == Taxon::AveFrugivora || static_cast<Taxon>(i) == Taxon::Quiroptero) return 0.1;
        return 0.0;
    }
    const double season = 0.6 + 0.4 * thermalPerformance(c.T, 299.0, 6.0);
    switch (static_cast<Taxon>(i)) {
        case Taxon::Coleoptero: case Taxon::Isoptero: case Taxon::Anelideo:
            return (0.2 + c.litter / (c.litter + 2.0)) * (0.3 + 0.7 * moist) * smoothstep(3.5, 5.0, c.soilPh);
        case Taxon::Diptero: {
            const double breeding = c.surfaceWaterMm / (c.surfaceWaterMm + 20.0) + (c.terrain == Terrain::Wetland ? 0.8 : 0.0);
            return (0.15 + breeding + (hasStructure ? 0.5 : 0.0)) * season;   // criadouros domésticos (Aedes)
        }
        case Taxon::Hemiptero: return cov * season + (hasOca ? 0.8 : 0.0);    // barbeiro em cobertura de palha
        case Taxon::Lepidoptero: case Taxon::Himenoptero: return (0.1 + cov) * season;
        case Taxon::Anfibio: return (0.1 + cov) * (0.2 + 0.8 * moist) + (c.terrain == Terrain::Wetland ? 0.5 : 0.0);
        case Taxon::Odonato: return 0.2 + (c.terrain == Terrain::Wetland ? 0.8 : 0.0);
        case Taxon::Roedor: return (0.2 + cov) * season + (hasStructure ? 0.3 : 0.0);   // comensais de aldeia
        case Taxon::Marsupial: return 0.1 + cov + (hasStructure ? 0.2 : 0.0);
        default: break;
    }
    (void)w;
    return 0.05 + cov;
}
} // namespace

void stepEcology(World& w, double dt) {
    const double dy = dt / (365.25 * 86400.0);   // anos
    const double hrs = dt / 3600.0;
    const int n = w.side();
    const auto& tbl = taxonTable();
    const auto& links = trophicLinks();
    std::vector<std::uint8_t> oca(w.cells_.size(), 0), built(w.cells_.size(), 0);
    for (const auto& s : w.structures) if (!s.destroyed) {
        const auto i = static_cast<std::size_t>(w.idx(s.x, s.y));
        built[i] = 1; if (s.type == StructureType::Oca) oca[i] = 1;
    }
    std::array<double, kTaxa> faunaMean{};
    const double hourD = w.hourOfDay();
    const double daylight = clampSafe(girassol::dm::sin(kPi * (hourD - 6.0) / 12.0), 0.0, 1.0);
    const double cellArea = w.cfg.cellSizeM * w.cfg.cellSizeM;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            Cell& c = w.cell(x, y);
            const auto ci = static_cast<std::size_t>(w.idx(x, y));
            const bool water = isWater(c.terrain);
            // ── Polinização (Klein et al. 2007): fPol = 0.5 + 0.5 P/(P + 0.3)
            const double pol = c.fauna[static_cast<std::size_t>(Taxon::Himenoptero)] + 0.6 * c.fauna[static_cast<std::size_t>(Taxon::Lepidoptero)]
                             + 0.4 * c.fauna[static_cast<std::size_t>(Taxon::Quiroptero)] + 0.3 * c.fauna[static_cast<std::size_t>(Taxon::AveFrugivora)];
            const double fPol = 0.5 + 0.5 * pol / (pol + 0.3);
            if (!water) {
                // ── Mata nativa: logística modulada por T, água, N, polinização e pH (ex. integrador positivo)
                const double bmax = std::max(2.0, 30.0 * (1.0 - std::max(0.0f, c.elevation - 1200.0f) / 1500.0));
                const double fT = thermalPerformance(c.T, 298.0, 9.0);
                const double fW = clampSafe((c.soilMoisture - 0.06) / 0.20, 0.0, 1.0);
                const double fN = c.nitrogen / (c.nitrogen + 3.0);
                const double fPh = smoothstep(3.8, 5.0, c.soilPh);
                const double herbivory = 0.02 * c.fauna[static_cast<std::size_t>(Taxon::MamiferoHerbivoro)]
                                       + 0.03 * c.fauna[static_cast<std::size_t>(Taxon::Ortoptero)]
                                       + 0.02 * c.fauna[static_cast<std::size_t>(Taxon::Lepidoptero)]
                                       + 0.01 * c.fauna[static_cast<std::size_t>(Taxon::Isoptero)]
                                       + 0.005 * c.fauna[static_cast<std::size_t>(Taxon::Roedor)];
                const double rB = 0.35 * fT * fW * fN * (0.7 + 0.3 * fPol) * fPh;
                const double before = c.biomass;
                c.biomass = exponentialStep(c.biomass, rB * (1.0 - c.biomass / bmax) - 0.02 - herbivory, dy, 0.5);
                c.biomass += 0.05 * dy * std::max(0.0, 1.0 - c.biomass / bmax) * fW;        // chuva de sementes (regeneração)
                const double growth = std::max(0.0, c.biomass - before);
                c.nitrogen = std::max(0.0, c.nitrogen - growth * 1000.0 * 0.004);           // absorção de N (C:N ~ 250 na madeira)
                const double fall = 0.03 * dy * c.biomass;
                c.litter += fall + 0.02 * dy * before;
                // ── Decomposição (Q10 = 2) acelerada por decompositores
                const double dec = (c.fauna[static_cast<std::size_t>(Taxon::Coleoptero)] + c.fauna[static_cast<std::size_t>(Taxon::Isoptero)]
                                  + c.fauna[static_cast<std::size_t>(Taxon::Anelideo)]) / 3.0;
                const double kd = 1.5 * chem::q10Factor(2.0, c.T, 298.0) * (0.2 + 0.8 * clampSafe(c.soilMoisture / 0.3, 0.0, 1.0))
                                * (0.4 + 0.6 * clampSafe(dec, 0.0, 1.5));
                const double decomposed = c.litter * (1.0 - girassol::dm::exp(-kd * dy));
                c.litter -= decomposed;
                c.nitrogen += decomposed * 1000.0 * 0.012;                                    // mineralização
                c.nitrogen = clampSafe(c.nitrogen - 0.1 * dy * c.nitrogen, 0.0, 200.0);      // lixiviação
                // ── Ervas medicinais (sub-bosque) e frutos (dependem de polinizadores)
                const double hmax = 0.05 + 0.25 * vegCover(c);
                c.herbs = exponentialStep(c.herbs, 3.0 * fT * fW * (1.0 - c.herbs / hmax), dy, 0.5) + 0.01 * dy;
                const double frug = c.fauna[static_cast<std::size_t>(Taxon::AveFrugivora)] + c.fauna[static_cast<std::size_t>(Taxon::Primata)]
                                  + 0.5 * c.fauna[static_cast<std::size_t>(Taxon::Quiroptero)];
                c.fruit += 0.004 * c.biomass * fPol * fT * hrs;
                c.fruit *= girassol::dm::exp(-(0.02 + 0.01 * frug) * hrs);
                c.fruit = clampSafe(c.fruit, 0.0, 200.0);
            }
            // ── Fauna: Lotka–Volterra generalizado + Holling II, integrador exponencial
            std::array<double, kTaxa> g{};
            // Lote 2: microclima do sub-bosque para ectotérmicos terrestres
            const double tUnder = water ? c.T : climate_math::understoryTemperature(c.T, c.biomass, daylight);
            // carcaças: necrófagos (besouros, moscas, urubus/carcarás) aceleram a decomposição
            const double scav = 0.2 + c.fauna[static_cast<std::size_t>(Taxon::Coleoptero)] + c.fauna[static_cast<std::size_t>(Taxon::Diptero)]
                              + c.fauna[static_cast<std::size_t>(Taxon::AveRapina)];
            const double carrionFood = c.carrionKg / (c.carrionKg + 20.0);
            if (c.carrionKg > 0) {
                const double eaten = c.carrionKg * (1.0 - girassol::dm::exp(-0.02 * scav * hrs));
                c.carrionKg -= eaten;
                c.litter += 0.7 * eaten / cellArea;
                c.nitrogen += eaten * 0.03 * 1000.0 / cellArea;          // ~3% N na massa fresca
                if (c.carrionKg < 1e-3) c.carrionKg = 0.0;
            }
            for (int i = 0; i < kTaxa; ++i) {
                const auto& s = tbl[static_cast<std::size_t>(i)];
                const double K = carrying(w, c, i, oca[ci] != 0, built[ci] != 0);
                const double tEff = (s.ectotermo && !s.aquatico) ? tUnder : c.T;
                const double perf = thermalPerformance(tEff, s.tOptK, s.ectotermo ? s.tSigmaK : 15.0);
                const double xi = c.fauna[static_cast<std::size_t>(i)];
                const bool predator = s.guild == Guild::Carnivoro;
                const double r = s.rMaxPerYear * perf;
                const double logistic = K > 1e-6 ? r * (1.0 - xi / K) : -2.0 * s.rMaxPerYear - 1.0;
                const double baseMort = predator ? 0.25 : 0.05 * s.rMaxPerYear;
                double phStress = 0.0;
                const double ph = s.aquatico ? std::min(c.rainPh + 0.5, 7.5) : c.soilPh;
                if (s.phMin > 0 && ph < s.phMin) phStress = 2.0 * (s.phMin - ph);
                g[static_cast<std::size_t>(i)] = (predator ? 0.3 * logistic : logistic) - baseMort - phStress;
                const auto ti = static_cast<Taxon>(i);
                if (ti == Taxon::Coleoptero || ti == Taxon::Diptero || ti == Taxon::AveRapina) g[static_cast<std::size_t>(i)] += 0.5 * carrionFood;
            }
            for (const auto& L : links) {
                const auto pi = static_cast<std::size_t>(L.pred), qi = static_cast<std::size_t>(L.prey);
                const double fr = hollingII(c.fauna[qi], L.attack, L.handling);
                g[pi] += L.efficiency * fr;
                g[qi] -= L.attack * c.fauna[pi] / (1.0 + L.attack * L.handling * c.fauna[qi]);
            }
            for (int i = 0; i < kTaxa; ++i) {
                auto& xi = c.fauna[static_cast<std::size_t>(i)];
                xi = exponentialStep(xi, g[static_cast<std::size_t>(i)], dy, 1.0);
                if (xi < 1e-9) xi = 0.0;
                xi = std::min(xi, 5.0);
                faunaMean[static_cast<std::size_t>(i)] += xi;
            }
            // ── Patógenos hídricos: crescem com T e matéria orgânica, decaem com UV/diluição
            const double wgrow = 0.02 * chem::q10Factor(2.5, c.T, 298.0) * (c.surfaceWaterMm > 5 || water ? 1.0 : 0.2);
            c.waterPathogen = clampSafe(c.waterPathogen + hrs * (wgrow * c.waterPathogen * (1.0 - c.waterPathogen) + 1e-5 - 0.015 * c.waterPathogen), 0.0, 1.0);
            c.soilEggs = std::max(0.0, c.soilEggs * girassol::dm::exp(-hrs / (24.0 * 60.0)));
        }
    // ── Dispersão (difusão discreta, combinação convexa => positividade). Máscara aquática.
    std::vector<double> buf(w.cells_.size());
    for (int i = 0; i < kTaxa; ++i) {
        const auto& s = tbl[static_cast<std::size_t>(i)];
        const double D = std::min(0.24, s.dispersal * hrs);
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const Cell& c = w.cell(x, y);
                const double xi = c.fauna[static_cast<std::size_t>(i)];
                double acc = 0.0;   // Laplaciano discreto com fluxo nulo na borda (conservativo)
                const int nb[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (const auto& d : nb) {
                    const int xx = x + d[0], yy = y + d[1];
                    if (!w.inBounds(xx, yy)) continue;
                    const Cell& o = w.cell(xx, yy);
                    if (s.aquatico && !(isWater(o.terrain) || o.terrain == Terrain::Wetland)) continue;
                    acc += o.fauna[static_cast<std::size_t>(i)] - xi;
                }
                buf[static_cast<std::size_t>(w.idx(x, y))] = xi + D * acc;
            }
        for (std::size_t k = 0; k < w.cells_.size(); ++k) w.cells_[k].fauna[static_cast<std::size_t>(i)] = std::max(0.0, buf[k]);
    }
    // ── Reservatórios zoonóticos (SIS logístico em populações animais)
    const double N = static_cast<double>(w.cells_.size());
    for (int i = 0; i < kTaxa; ++i) {
        auto& P = w.zoonoticPrevalence[static_cast<std::size_t>(i)];
        const double dens = faunaMean[static_cast<std::size_t>(i)] / N;
        P = clampSafe(P + dy * (3.0 * dens * P * (1.0 - P) - 1.5 * P + 0.01), 0.0, 1.0);
    }
}

} // namespace girassol
