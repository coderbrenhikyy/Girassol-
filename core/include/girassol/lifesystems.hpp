// Projeto Girassol v3.1.0 — lifesystems.hpp (Lote 2)
// Sistemas de vida da aba Mundo: construção por etapas com modelo térmico RC, fabricação por receitas
// (armas com durabilidade/desgaste, remédios com matriz de eficácia), resistência antimicrobiana,
// caça em máquina de estados, vínculos afetivos com histerese, imunidade intra-hospedeiro,
// feridas, sintomas e percepção acessível (surdos/mudos). Funções puras em *_math para testes.
#pragma once
#include "girassol/world.hpp"

#include <array>
#include <vector>

namespace girassol {

// ───────────────────────────── Construção ─────────────────────────────
[[nodiscard]] const char* buildStageName(BuildStage s) noexcept;
struct StageReq { double wood = 0, fiber = 0, stone = 0, hours = 1; };
[[nodiscard]] StageReq stageRequirement(StructureType t, BuildStage s) noexcept;

namespace build_math {
[[nodiscard]] double envelopeAreaM2(StructureType t) noexcept;
[[nodiscard]] double thermalMassJK(StructureType t) noexcept;
/// R da envoltória por etapa concluída (palha/taipa + isolamento + couro), escalado pela integridade.
[[nodiscard]] double envelopeR(StructureType t, BuildStage s, double hideKg, double integrity) noexcept;
/// Passo exato do modelo RC de 1 nó: C dTi/dt = UA (To − Ti) + Q.
[[nodiscard]] double indoorStep(double tIn, double tOut, double qW, double uaWK, double cJK, double dtS) noexcept;
[[nodiscard]] double indoorEquilibrium(double tOut, double qW, double uaWK) noexcept;
/// Taxa de degradação [1/h]: idade + chuva (palha molhada) + vento + cupins + chuva ácida.
[[nodiscard]] double degradationRate(StructureType t, double precipMmH, double windMs, double termites, double rainPh, double wetness) noexcept;
[[nodiscard]] double decayStep(double integrity, double kPerH, double dtH) noexcept;
} // namespace build_math

/// Inicia um canteiro (etapa Coleta) para o cidadão; nullptr se não sabe construir ou não há lugar.
Structure* startStructure(World& w, Citizen& z);
/// Uma hora de trabalho na obra/manutenção; retorna true se houve progresso.
bool workOnStructure(World& w, Citizen& z, Structure& s);
/// Materiais que ainda faltam (canteiro + inventário) para a etapa atual ou manutenção.
void missingMaterials(const Structure& s, const Citizen& z, double& wood, double& fiber, double& stone) noexcept;
[[nodiscard]] Structure* structureById(World& w, std::int32_t id) noexcept;
[[nodiscard]] const Structure* structureById(const World& w, std::int32_t id) noexcept;
/// Temperatura percebida [K]: interna se abrigado em estrutura com cobertura, externa caso contrário.
[[nodiscard]] double perceivedTemperature(const World& w, const Citizen& z, bool* sheltered = nullptr) noexcept;

// ───────────────────────────── Fabricação ─────────────────────────────
enum class Target : std::uint8_t { Ferimento = 0, Bacteria, Virus, Parasita, Sintoma, Desidratacao, Count };
inline constexpr int kTargets = static_cast<int>(Target::Count);

struct WeaponSpec { WeaponType type; const char* nome; double hunt; double defense; double wear; double stealth; };
[[nodiscard]] const std::array<WeaponSpec, kWeaponTypes>& weaponTable();

enum class RecipeKind : std::uint8_t { Arma = 0, Remedio, Ferramenta };
struct Recipe {
    const char* nome; RecipeKind kind; int output; std::uint32_t techs;
    double wood, fiber, stone, herbs, waterL, bone, minPollinators; double hours;
};
[[nodiscard]] const std::vector<Recipe>& recipeTable();
[[nodiscard]] bool canCraft(const Citizen& z, const Recipe& r, const Cell& c) noexcept;
/// Executa a receita (consome insumos, produz item, registra). Retorna true se fabricou.
bool craft(World& w, Citizen& z, const Recipe& r);

[[nodiscard]] double remedyTargetEfficacy(RemedyType r, Target t) noexcept;
/// Eficácia intrínseca do remédio contra o patógeno p (antes da resistência), ∈ [0,1].
[[nodiscard]] double remedyEfficacy(RemedyType r, int pathogen) noexcept;
[[nodiscard]] int bestRemedyFor(int pathogen) noexcept;
[[nodiscard]] bool resistanceApplies(int pathogen) noexcept;   // bactérias e parasitas

namespace craft_math {
[[nodiscard]] double weaponEffectiveness(double base, double quality, double durability) noexcept;
[[nodiscard]] double wearPerUse(double baseWear, double preyMassKg, bool wet) noexcept;
/// Equação do replicador (seleção de cepas resistentes): r' = r(1−r)(s u − c), solução logística exata.
[[nodiscard]] double resistanceStep(double r, double pressure, double s, double c, double dtDays) noexcept;
} // namespace craft_math

// ───────────────────────────── Caça ─────────────────────────────
[[nodiscard]] const char* huntPhaseName(HuntPhase p) noexcept;
namespace hunt_math {
/// Teoria da busca de Koopman: p = 1 − exp(−σ x v (0.5 + s) / (1 + d)).
[[nodiscard]] double detectionProbability(double density, double visibility, double skill, double distCells) noexcept;
/// Rastro decai com τ = 12 h / (1 + P/2) (chuva lava pegadas e odor).
[[nodiscard]] double trailDecay(double trail, double precipMmH, double dtH) noexcept;
/// Fator de odor: vento soprando do caçador para a presa (cos > 0) denuncia a aproximação.
[[nodiscard]] double scentFactor(double windU, double windV, double dx, double dy) noexcept;
[[nodiscard]] double killProbability(double efficacy, double skill, double visibility, double preyMassKg) noexcept;
struct CarcassYield { double meatKg = 0, hideKg = 0, boneKg = 0, offalKg = 0; };
/// Partição conservativa da carcaça: carne + couro + osso + vísceras/restos = massa (exato).
[[nodiscard]] CarcassYield carcassYield(double massKg, bool boneKnife) noexcept;
[[nodiscard]] double processingHours(double massKg, bool knife) noexcept;
[[nodiscard]] double carryCapacityKg(double ageYears, double health) noexcept;
[[nodiscard]] double preyVigilance(Taxon t) noexcept;
[[nodiscard]] double preyDanger(Taxon t) noexcept;
} // namespace hunt_math
/// Avança 1 hora da máquina de estados de caça do cidadão.
void stepHunt(World& w, Citizen& z);

// ───────────────────────────── Vínculos afetivos ─────────────────────────────
[[nodiscard]] const char* romanceStatusName(RomanceStatus s) noexcept;
namespace romance_math {
[[nodiscard]] double compatibility(const Citizen& a, const Citizen& b) noexcept;
[[nodiscard]] bool attractedTo(const Citizen& a, const Citizen& b) noexcept;
[[nodiscard]] double attractionStep(double a, double comp, double eff, double gain) noexcept;
/// Transição com histerese (limiares de subida > descida). ab = vínculo de a→b, ba = b→a.
[[nodiscard]] RomanceStatus nextStatus(RomanceStatus cur, const Affinity& ab, const Affinity& ba, bool eligible, bool bothFree) noexcept;
[[nodiscard]] double relax(double x, double target, double tauH, double dtH) noexcept;
} // namespace romance_math
[[nodiscard]] Affinity* findBond(Citizen& a, std::uint32_t b) noexcept;
[[nodiscard]] const Affinity* findBond(const Citizen& a, std::uint32_t b) noexcept;
Affinity& bond(Citizen& a, std::uint32_t b);
/// Encontro romântico: sinais/conversa, atração, confiança, evolução de status, gravidez.
void courtEncounter(World& w, Citizen& z, Citizen& o);
/// Apoio mútuo, conflitos (escassez, ciúme), luto e bem-estar (mood) com relaxação exata.
void stepRelationships(World& w, Citizen& z, double hrs);
[[nodiscard]] Citizen* citizenById(World& w, std::int64_t id) noexcept;
[[nodiscard]] const Citizen* citizenById(const World& w, std::int64_t id) noexcept;

// ───────────────────────────── Imunidade, feridas e sintomas ─────────────────────────────
namespace immune_math {
struct HostParams { double rho = 0, kappa = 0, alpha = 0, delta = 0; };   // por dia
[[nodiscard]] HostParams hostParams(const PathogenSpec& sp, double immunity) noexcept;
/// Bernoulli exato: L' = L (r − ρ L) com coeficientes congelados no passo. L ∈ [0, max(L0, r/ρ)].
[[nodiscard]] double loadStep(double L, double rNet, double rho, double dtDays) noexcept;
/// Linear exato em E: E' = α L (1 − E) − δ E.
[[nodiscard]] double effectorStep(double E, double L, double alpha, double delta, double dtDays) noexcept;
[[nodiscard]] double drugDecay(double C, double halfLifeH, double dtH) noexcept;
/// Farmacodinâmica Emax: k = Kmax · eff · (1 − res) · C / (EC50 + C)  [1/dia].
[[nodiscard]] double drugKill(double C, double eff, double resistance) noexcept;
} // namespace immune_math

struct Symptoms { double severity = 0, fever = 0, anorexia = 0, diarrhea = 0, cough = 0, pain = 0, mobility = 1; };
[[nodiscard]] Symptoms symptomsOf(const Citizen& z) noexcept;
[[nodiscard]] const char* symptomSummary(const Symptoms& s) noexcept;
/// Atualiza a dinâmica intra-hospedeiro de uma infecção ativa (E/I); retorna true se resolveu (I→R).
bool stepWithinHost(World& w, Citizen& z, int p, double hrs);
/// Aplica remédio do curandeiro ao paciente (infecção p ou p = −1 para ferida). Retorna eficácia efetiva.
double administerRemedy(World& w, Citizen& healer, Citizen& patient, RemedyType r, int pathogen);
void stepWounds(World& w, Citizen& z, double hrs);
/// Atualização diária da resistência (replicador) a partir da pressão de tratamento do dia.
void stepResistanceDaily(World& w);
/// Deslocamento de 1 célula em direção ao alvo respeitando terreno e mobilidade (crédito fracionário).
bool moveCitizenToward(World& w, Citizen& z, int tx, int ty);

// ───────────────────────────── Percepção acessível ─────────────────────────────
[[nodiscard]] const char* channelName(Channel c) noexcept;
[[nodiscard]] bool isDangerous(WeatherEventType t) noexcept;
/// Canal pelo qual z percebe diretamente o evento (Nenhum se fora do alcance de todos os sentidos).
[[nodiscard]] Channel perceiveEvent(const World& w, const Citizen& z, const WeatherEvent& e) noexcept;
/// Calcula alertas da hora: percepção direta + propagação social (voz, LIBRAS, toque).
void propagateAlerts(World& w);
/// Pedido de socorro de `caller` alcança `listener` a dist (Chebyshev)?
[[nodiscard]] bool helpReaches(const Citizen& caller, const Citizen& listener, int dist, bool daylight) noexcept;

} // namespace girassol
