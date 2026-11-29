// Projeto Girassol v3.1.0 — world.hpp
// Estado unificado da biosfera computacional. Todas as camadas compartilham o mesmo World
// e são acopladas por fluxos explícitos (ver grafo em DOCS_TEOREMAS_E_CIENCIA.md §1).
#pragma once
#include "girassol/common.hpp"
#include "girassol/memory_tier_manager.hpp"
#include "girassol/scales.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace girassol {

// ───────────────────────────── Terreno ─────────────────────────────
enum class Terrain : std::uint8_t { Ocean = 0, Lake, River, Wetland, Plain, Hill, Mountain, Volcano };
[[nodiscard]] const char* terrainName(Terrain t) noexcept;
[[nodiscard]] inline bool isWater(Terrain t) noexcept { return t == Terrain::Ocean || t == Terrain::Lake || t == Terrain::River; }

// ───────────────────────────── Fauna (todos os grandes grupos) ─────────────────────────────
enum class Taxon : std::uint8_t {
    MamiferoHerbivoro = 0, MamiferoCarnivoro, Primata, Quiroptero, AveFrugivora, AveRapina,
    Reptil, Anfibio, Peixe, Coleoptero, Lepidoptero, Himenoptero, Diptero, Ortoptero, Odonato,
    Hemiptero, Isoptero, Aracnideo, Crustaceo, Molusco, Anelideo,
    // Lote 2: expansão taxonômica/funcional (reservatórios, piscívoros e bioindicadores)
    Roedor, Marsupial, AveAquatica, Efemeroptero, Count
};
inline constexpr int kTaxa = static_cast<int>(Taxon::Count);

enum class Guild : std::uint8_t { Herbivoro, Carnivoro, Onivoro, Polinizador, Decompositor, Vetor, Insetivoro, Aquatico };

struct TaxonSpec {
    Taxon id;
    const char* nome;          // PT-BR
    const char* exemplos;      // espécies brasileiras representativas
    Guild guild;
    bool ectotermo;
    bool aquatico;
    double tOptK;              // ótimo térmico [K]
    double tSigmaK;            // largura da curva de desempenho térmico [K]
    double rMaxPerYear;        // taxa intrínseca
    double k0PerKm2;           // capacidade de suporte de referência [ind km^-2]
    double massKg;             // massa corporal média
    double dispersal;          // fração difundida por hora (<= 0.05, estabilidade)
    double phMin;              // pH mínimo tolerado (anfíbios/peixes/moluscos sensíveis)
    bool caçavel;
};
[[nodiscard]] const std::array<TaxonSpec, kTaxa>& taxonTable();

struct TrophicLink { Taxon pred; Taxon prey; double attack; double handling; double efficiency; };
[[nodiscard]] const std::vector<TrophicLink>& trophicLinks();

// ───────────────────────────── Célula ─────────────────────────────
enum class CellWeather : std::uint8_t { CeuLimpo = 0, Nublado, Garoa, Chuva, ChuvaForte, ChuvaTorrencial, Neve, Neblina, Geada, Granizo };
[[nodiscard]] const char* cellWeatherName(CellWeather w) noexcept;

struct Cell {
    // terreno
    Terrain terrain = Terrain::Plain;
    float elevation = 0.f;        // m
    float slopeDeg = 0.f;
    float faultStress = 0.f;      // MPa (falhas tectônicas)
    float magmaPressure = 0.f;    // 0..1 (só Volcano)
    // atmosfera
    double T = 298.0;             // K, ar próximo à superfície
    double q = 0.012;             // umidade específica kg/kg
    double qc = 0.0;              // água de nuvem kg/kg
    double p = phys::kP0;         // Pa
    double u = 0.0, v = 0.0;      // m/s
    double precipMmH = 0.0;       // última taxa de precipitação
    double snowMm = 0.0;          // equivalente em água
    double sulfate = 0.0;         // mol/L na água de nuvem
    double nitrate = 0.0;         // mol/L
    double aerosolAod = 0.02;     // profundidade óptica de aerossóis
    double rainPh = 5.6;
    double cloudFrac = 0.0;
    CellWeather weather = CellWeather::CeuLimpo;
    // hidrologia/solo
    double soilMoisture = 0.30;   // m3/m3
    double surfaceWaterMm = 0.0;
    double soilPh = 5.5;
    double nitrogen = 10.0;       // g N m^-2 mineral
    double soilEggs = 0.0;        // ovos de helmintos (índice)
    // mata nativa
    double biomass = 0.0;         // kg m^-2 acima do solo
    double litter = 0.0;          // kg m^-2 serrapilheira
    double herbs = 0.0;           // kg m^-2 ervas medicinais
    double fire = 0.0;            // intensidade 0..1
    double fruit = 0.0;           // kcal m^-2 disponível (dependente de polinização)
    // fauna (densidade adimensional x = N / K0)
    std::array<double, kTaxa> fauna{};
    // patógenos ambientais
    double waterPathogen = 0.0;   // carga bacteriana relativa 0..1
    std::array<double, 3> vectorInfected{}; // prevalência em vetores: dengue, malária, chagas
    // estatística móvel para ondas de calor/frio e seca
    double tMean30d = 298.0;
    double soilMean30d = 0.30;
    int heatDays = 0, coldDays = 0, dryDays = 0;
    std::int32_t structureId = -1;
    double carrionKg = 0.0;       // carcaças/restos de caça (kg na célula) → necrófagos e decompositores
};

// ───────────────────────────── Eventos climáticos dinâmicos ─────────────────────────────
enum class WeatherEventType : std::uint8_t {
    Tempestade = 0, Granizo, Tornado, TrombaDaguaMarinha, CabecaDagua, Furacao, CicloneExtratropical,
    FrenteFria, Terremoto, Tsunami, ChuvaAcida, Nevasca, Geada, Neblina, Seca, OndaDeCalor,
    OndaDeFrio, Enchente, Deslizamento, Incendio, TempestadeDeAreia, ErupcaoVulcanica,
    Microexplosao, Vendaval, TempestadeGeomagnetica, ArcoIris, Meteoro, Count
};
inline constexpr int kWeatherEventTypes = static_cast<int>(WeatherEventType::Count);
[[nodiscard]] const char* weatherEventName(WeatherEventType t) noexcept;

struct WeatherEvent {
    std::uint32_t id = 0;
    WeatherEventType type = WeatherEventType::Tempestade;
    double x = 0, y = 0;          // centro (células, contínuo)
    double radiusCells = 1.0;
    double intensity = 0.0;       // unidade natural: m/s (vento), magnitude, mm/h, cm (granizo)...
    double vx = 0, vy = 0;        // deslocamento [células/h]
    int ageHours = 0;
    int durationHours = 1;
    std::string scale;            // EF2, Cat 3, M6.1, VEI 3, pH 4.3 ...
    bool active = true;
};

// ───────────────────────────── Patógenos ─────────────────────────────
enum class PathogenKind : std::uint8_t { Virus, Bacteria, Parasita };
enum class Route : std::uint8_t { Direta, Vetorial, Hidrica, Solo, Zoonotica };
inline constexpr int kPathogens = 9;
struct PathogenSpec {
    int id; const char* nome; PathogenKind kind; Route route;
    double beta;            // taxa de transmissão por hora (unidade conforme rota)
    double incubDays, infectDays, immunityDays;
    double mortalityPerDay; // hazard base no estado I
    int vectorSlot;         // índice em Cell::vectorInfected (-1 se não vetorial)
    Taxon vector;           // vetor/reservatório
    int remedy;             // RemedyType mais eficaz
};
[[nodiscard]] const std::array<PathogenSpec, kPathogens>& pathogenTable();

enum class InfState : std::uint8_t { S = 0, E, I, R };
/// Infecção individual: estado clínico SEIRS + dinâmica intra-hospedeiro (Lote 2):
/// load = carga patogênica relativa L ∈ [0,1]; effector = resposta imune efetora E ∈ [0,1];
/// drug = concentração normalizada do remédio ativo C ≥ 0; drugEff = eficácia (0..1) do remédio ativo.
struct Infection {
    InfState st = InfState::S; float timerH = 0; float virulence = 1.0f;
    float load = 0.0f; float effector = 0.0f; float drug = 0.0f; float drugEff = 0.0f;
};

// ───────────────────────────── Tecnologia, itens, estruturas ─────────────────────────────
enum Tech : std::uint32_t {
    TechFogo = 1u << 0, TechPedra = 1u << 1, TechCordoaria = 1u << 2, TechLanca = 1u << 3,
    TechArco = 1u << 4, TechZarabatana = 1u << 5, TechErvas = 1u << 6, TechCascaAmarga = 1u << 7,
    TechSoro = 1u << 8, TechCeramica = 1u << 9, TechOca = 1u << 10, TechTaipa = 1u << 11,
    TechPesca = 1u << 12, TechLibras = 1u << 13, TechLatrina = 1u << 14, TechArmadilha = 1u << 15,
    // Lote 2
    TechCataplasma = 1u << 16, TechVermifugo = 1u << 17, TechMeliponicultura = 1u << 18, TechCurtume = 1u << 19,
    TechOsso = 1u << 20,
};
inline constexpr int kTechCount = 21;
[[nodiscard]] const char* techName(int bit) noexcept;

enum class WeaponType : std::uint8_t { Nenhuma = 0, Lanca, ArcoFlecha, Zarabatana, Armadilha, Borduna, Count };
inline constexpr int kWeaponTypes = static_cast<int>(WeaponType::Count);
enum class RemedyType : std::uint8_t { ChaDeErvas = 0, CascaAmarga, SoroCaseiro, Cataplasma, Vermifugo, MelPropolis, Count };
inline constexpr int kRemedyTypes = static_cast<int>(RemedyType::Count);
[[nodiscard]] const char* weaponName(WeaponType w) noexcept;
[[nodiscard]] const char* remedyName(RemedyType r) noexcept;

enum class StructureType : std::uint8_t { Oca = 0, Casa };
/// Etapas de obra (Lote 2). progress = (índice da etapa + stageProgress) / 5; Ocupada ⇒ progress = 1.
enum class BuildStage : std::uint8_t { Coleta = 0, Fundacao, Estrutura, Cobertura, Isolamento, Ocupada, Ruina, Count };
struct Structure {
    std::uint32_t id = 0;
    StructureType type = StructureType::Oca;
    int x = 0, y = 0;
    double progress = 0.0;        // 0..1 (1 = pronta)
    double integrity = 1.0;       // 0..1
    std::uint32_t ownerId = 0;
    int capacity = 6;
    bool destroyed = false;
    // Lote 2: obra por etapas, estoque de materiais no canteiro, modelo térmico RC e degradação
    BuildStage stage = BuildStage::Coleta;
    double stageProgress = 0.0;   // 0..1 dentro da etapa
    bool stagePaid = false;       // materiais da etapa atual já consumidos do estoque
    double stockWood = 0.0, stockFiber = 0.0, stockStone = 0.0;   // kg no canteiro
    double insulationR = 0.0;     // resistência térmica da envoltória [m² K / W]
    double hideKg = 0.0;          // couro curtido usado como isolamento/forro
    double indoorT = 298.0;       // temperatura interna [K]
    double ageDays = 0.0;
    double wetness = 0.0;         // umidade da cobertura (palha molhada apodrece mais rápido)
    int occupants = 0;            // ocupantes na última hora
};

// ───────────────────────────── Cidadãos ─────────────────────────────
struct VoiceProfile {
    double f0Hz = 120.0;          // frequência fundamental
    double formantScale = 1.0;    // comprimento do trato vocal (1/L)
    double rate = 1.0;            // velocidade de fala
    double breathiness = 0.1;
    double jitter = 0.01;
};

enum class Action : std::uint8_t {
    Dormir = 0, Beber, Coletar, Cacar, Pescar, ColetarMaterial, Construir, FabricarArma,
    FabricarRemedio, Tratar, Conversar, Namorar, Explorar, Abrigar, Descansar, Count
};
[[nodiscard]] const char* actionName(Action a) noexcept;

/// Estados afetivos (Lote 2) com histerese entre limiares de subida e descida.
enum class RomanceStatus : std::uint8_t { Conhecido = 0, Amizade, Interesse, Namoro, Parceria, Rompido, Count };
struct Affinity {
    std::uint32_t other = 0; double value = 0.0;
    double trust = 0.2;           // confiança [0,1]
    double attraction = 0.0;      // atração [0,1]
    double conflict = 0.0;        // conflito [0,1]
    RomanceStatus status = RomanceStatus::Conhecido;
    double hoursTogether = 0.0;
};

/// Máquina de estados da caça (Lote 2): detecção → rastreamento → abordagem → abate → processamento → transporte.
enum class HuntPhase : std::uint8_t { Nenhuma = 0, Deteccao, Rastreamento, Abordagem, Abate, Processamento, Transporte, Count };
struct HuntState {
    HuntPhase phase = HuntPhase::Nenhuma;
    Taxon target = Taxon::MamiferoHerbivoro;
    int tx = 0, ty = 0;           // célula estimada da presa
    double trail = 0.0;           // força do rastro [0,1]
    double hours = 0.0;           // horas na fase atual
    double carcassKg = 0.0;       // massa abatida
    double meatKg = 0.0, hideKg = 0.0, boneKg = 0.0;   // carga em transporte
    double workH = 0.0;           // horas de processamento acumuladas
};

/// Canal de percepção/expressão (acessibilidade: surdos percebem por visão/tato; mudos se expressam por LIBRAS/gestos).
enum class Channel : std::uint8_t { Nenhum = 0, Audio, Visual, Tatil, Social, Libras, Count };

struct Citizen {
    std::uint32_t id = 0;
    std::string name;
    bool female = false;
    double ageYears = 20.0;
    int x = 0, y = 0;
    bool alive = true;
    // homeostase
    double gutKcal = 1500.0;       // conteúdo gástrico [0, 2500]
    double reserveKcal = 60000.0;  // reservas corporais [0, 90000]
    double waterDeficitL = 0.5;    // déficit hídrico [0, 8]; morte >= 7
    double fatigue = 0.2;          // [0,1]
    double curiosity = 0.5;        // [0,1]
    double health = 1.0;           // [0,1]
    double immunity = 0.8;         // [0,1]
    double bodyTempStress = 0.0;   // [0,1]
    // traços e habilidades
    double intelligence = 0.5, sociability = 0.5;
    double skillHunt = 0.1, skillBuild = 0.1, skillCraft = 0.1, skillHeal = 0.1;
    bool mute = false, deaf = false;
    VoiceProfile voice;
    std::uint32_t knowledge = 0;   // bitmask Tech
    // inventário
    double foodKcal = 0, waterL = 0, wood = 0, fiber = 0, stone = 0, herbsKg = 0;
    WeaponType weapon = WeaponType::Nenhuma;
    double weaponDurability = 0.0;
    double weaponQuality = 0.0;    // 0..1 (habilidade do artesão, ponta de osso)
    double hideKg = 0.0, boneKg = 0.0;   // subprodutos da caça (couro → isolamento/roupa; osso → ferramentas)
    double boneKnife = 0.0;        // durabilidade da faca de osso (0 = sem faca)
    std::array<int, kRemedyTypes> remedies{};
    // social
    std::vector<Affinity> affinities;
    std::int64_t partnerId = -1;
    std::int64_t motherId = -1;          ///< mãe biológica (amamentação e cuidado parental)
    double pregnancyH = -1.0;      // <0: não grávida
    std::int32_t homeId = -1;
    std::array<Infection, kPathogens> inf{};
    std::vector<std::uint8_t> visited; // bitset de células visitadas (curiosidade/novidade)
    Action lastAction = Action::Descansar;
    std::string causeOfDeath;
    int kills = 0, conversations = 0;
    // Lote 2: bem-estar, feridas, mobilidade, caça em etapas, orientação afetiva e percepção
    double mood = 0.6;             // bem-estar/motivação [0,1]
    double grief = 0.0;            // luto [0,1]
    double wound = 0.0;            // gravidade de ferimento [0,1]
    double woundLoad = 0.0;        // contaminação bacteriana da ferida [0,1]
    double dressing = 0.0;         // curativo ativo (cataplasma/mel) [0,1]
    double sickness = 0.0;         // gravidade sintomática agregada [0,1]
    double mobility = 1.0;         // fração de deslocamento possível por hora
    double moveCredit = 0.0;
    bool canMove = true;
    std::uint8_t orientation = 0;  // 0 = heterossexual, 1 = homossexual, 2 = bissexual
    HuntState hunt;
    std::int64_t alertEventId = -1;          ///< evento perigoso percebido nesta hora (-1 = nenhum)
    Channel alertChannel = Channel::Nenhum;  ///< canal pelo qual o alerta chegou
    std::int64_t helpTarget = -1;            ///< pedido de socorro ouvido/visto (id do paciente)
};

// ───────────────────────────── Log / histórico ─────────────────────────────
enum class LogKind : std::uint8_t { Clima, Evento, Fauna, Caca, Construcao, Fabricacao, Namoro, Conversa, Doenca, Nascimento, Morte, Descoberta, Rollover, Astro };
struct LogEntry { std::int64_t tick = 0; LogKind kind = LogKind::Clima; std::uint32_t actor = 0; std::string text; };

struct ConversationLine {
    // Inicialização explícita de todos os membros: evita leitura de bool indeterminado (UB detectado
    // no Clang Release: fromLlm = 2 quando o LLM não estava pronto).
    std::int64_t tick = 0; std::uint32_t speaker = 0; std::uint32_t listener = 0;
    std::string text; bool libras = false; std::string topic; bool fromLlm = false;
};

struct HuntRecord {
    std::int64_t tick = 0; std::uint32_t hunter = 0; Taxon prey = Taxon::MamiferoHerbivoro; bool success = false;
    double kcal = 0.0; WeaponType weapon = WeaponType::Nenhuma;
};
struct HuntStageRecord {
    std::int64_t tick = 0; std::uint32_t hunter = 0; HuntPhase phase = HuntPhase::Nenhuma; Taxon prey = Taxon::MamiferoHerbivoro;
    int x = 0, y = 0; std::string detail;
};
struct CraftRecord { std::int64_t tick = 0; std::uint32_t citizen = 0; std::string recipe; bool weapon = false; double quality = 0.0; };
/// Estatística diária de percepção acessível (alertas por canal; "perdidos" = em perigo sem alerta).
struct PerceptionStats { int audio = 0, visual = 0, tactile = 0, social = 0, libras = 0, missed = 0; };

struct DailySummary {
    std::int64_t day = 0;
    double meanT = 0, meanRh = 0, totalPrecipMm = 0, meanWind = 0, meanBiomass = 0;
    int population = 0, births = 0, deaths = 0, events = 0, structures = 0;
    std::array<double, kTaxa> fauna{};
    std::array<int, kPathogens> infected{};
    bool refounded = false;
};

struct WorldConfig {
    std::uint64_t seed = 20260101;
    int gridSide = 48;
    double cellSizeM = 4000.0;
    double latitudeDeg = -22.9;    // Rio de Janeiro
    double startDayOfYear = 15.0;  // verão austral
    int foundingCitizens = 12;
    int maxCitizens = 64;
    std::uint64_t historyCapacity = 4096;
    bool allowVolcano = true;
    double co2ppm = 280.0;         // pré-industrial: mundo inicia sem indústria
};

class ILlmBackend;   // llm_bridge.hpp

struct ClimateGlobals {
    double synopticU = 2.0, synopticV = -1.0;  // vento de grande escala (OU)
    double lapseRate = 6.5e-3;                 // K/m ambiente (OU)
    double shear06 = 8.0;                      // cisalhamento 0–6 km [m/s]
    double enso = 0.0;                         // oscilador atrasado (Suarez–Schopf)
    std::deque<double> ensoHistory;            // atraso delta
    double sstAnomaly = 0.0;
    double co2ppm = 280.0;
    double frontTimerH = 120.0;
    double meanT = 298, meanRh = 0.7, meanWind = 2, totalPrecip = 0;
    double absorbedSw = 0;
};

class World {
public:
    explicit World(const WorldConfig& cfg);
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    // ciclo principal: 1 tick = 1 hora simulada
    void step();
    void stepN(int n) { for (int i = 0; i < n; ++i) step(); }

    // fundação: terreno vazio + mata nativa, sem estruturas humanas
    void foundSettlement();

    [[nodiscard]] std::string snapshotJson(int maxCitizens = 32, int maxLines = 12) const;
    /// Lote 2: ficha completa de um cidadão (vínculos, infecções intra-hospedeiro, caça, casa, falas recentes). "{}" se não existe.
    [[nodiscard]] std::string citizenDetailJson(std::uint32_t id) const;
    [[nodiscard]] std::vector<float> mapLayers() const;   // 8 floats por célula
    [[nodiscard]] std::uint64_t stateHash() const;
    [[nodiscard]] int population() const noexcept;

    // acesso
    [[nodiscard]] Cell& cell(int x, int y) noexcept { assert(inBounds(x, y)); return cells_[static_cast<std::size_t>(idx(x, y))]; }
    [[nodiscard]] const Cell& cell(int x, int y) const noexcept { assert(inBounds(x, y)); return cells_[static_cast<std::size_t>(idx(x, y))]; }
    [[nodiscard]] int idx(int x, int y) const noexcept { return y * n_ + x; }
    [[nodiscard]] bool inBounds(int x, int y) const noexcept { return x >= 0 && y >= 0 && x < n_ && y < n_; }
    [[nodiscard]] int side() const noexcept { return n_; }
    [[nodiscard]] std::int64_t tick() const noexcept { return tick_; }
    [[nodiscard]] double hourOfDay() const noexcept { return static_cast<double>(tick_ % 24); }
    [[nodiscard]] double dayOfYear() const noexcept;
    [[nodiscard]] std::int64_t day() const noexcept { return tick_ / 24; }

    WeatherEvent& forceEvent(WeatherEventType t, double x, double y, double intensity);
    void log(LogKind k, std::uint32_t actor, std::string text);
    void setLlm(std::shared_ptr<ILlmBackend> llm) { llm_ = std::move(llm); }

    // dados públicos (acoplamento explícito entre subsistemas)
    WorldConfig cfg;
    std::vector<Cell> cells_;
    std::vector<WeatherEvent> events;
    std::vector<Structure> structures;
    std::vector<Citizen> citizens;
    std::deque<LogEntry> history;
    std::vector<ConversationLine> conversationsToday;
    std::vector<HuntRecord> huntsToday;
    std::vector<LogEntry> logToday;
    std::vector<DailySummary> summaries;
    std::array<double, kTaxa> zoonoticPrevalence{};
    // Lote 2: resistência antimicrobiana/antiparasitária por patógeno, tratamentos e registros diários
    std::array<double, kPathogens> resistance{};
    std::array<int, kPathogens> treatmentsToday{};
    std::vector<HuntStageRecord> huntStagesToday;
    std::vector<CraftRecord> craftedToday;
    PerceptionStats perceptionToday;
    PerceptionStats perceptionLastDay;
    ClimateGlobals climate;
    ScaleEngine scales;
    Rng rng;
    std::shared_ptr<ILlmBackend> llm_;
    std::uint32_t nextCitizenId = 1, nextStructureId = 1, nextEventId = 1;
    int birthsToday = 0, deathsToday = 0, eventsToday = 0;
    int refoundations = 0;
    std::int64_t tick_ = 0;
    int n_ = 0;
    std::array<int, kWeatherEventTypes> eventCounts{};
    /// Gancho de fim de dia (persistência SQLite, telemetria). Chamado antes de limpar buffers diários.
    std::function<void(World&, const DailySummary&)> onDayEnd;

private:
    void generateTerrain();
    void seedNativeForestAndFauna();
    void dailyRollover();
};

// ───── subsistemas (implementados em arquivos separados, todos operando sobre World&) ─────
void stepClimate(World& w, double dt);            // climate.cpp
void stepWeatherEvents(World& w, double dt);      // weather.cpp
void applyWeatherEvent(World& w, WeatherEvent& e, double dt);
void stepEcology(World& w, double dt);            // ecology.cpp
void stepPathogens(World& w, double dt);          // pathogens.cpp (+ immunity.cpp)
void stepStructures(World& w, double dt);         // construction.cpp (térmica + degradação)
void stepCitizens(World& w, double dt);           // citizens.cpp
/// trauma = true: o dano abre ferida (ferimento com risco de infecção bacteriana).
void harmCitizen(World& w, Citizen& z, double damage, const char* cause, bool trauma = false);
void killCitizen(World& w, Citizen& z, const std::string& cause);
/// forceSex: -1 = sorteio (p = 0.5), 0 = masculino, 1 = feminino (nome e voz coerentes com o sexo).
Citizen makeCitizen(World& w, int x, int y, double age, const Citizen* mother, const Citizen* father, int forceSex = -1);

// funções puras (testáveis isoladamente)
namespace climate_math {
[[nodiscard]] double saturationVaporPressure(double T) noexcept;           // Pa (Magnus–Alduchov–Eskridge)
[[nodiscard]] double saturationSpecificHumidity(double T, double p) noexcept;
[[nodiscard]] double relativeHumidity(double q, double T, double p) noexcept;
[[nodiscard]] double dewPoint(double q, double p) noexcept;                // K
[[nodiscard]] double moistLapseRate(double T, double p) noexcept;          // K/m
[[nodiscard]] double priestleyTaylorEt(double rnWm2, double T, double p) noexcept; // kg m^-2 s^-1
/// Penman–Monteith (FAO-56) com resistência aerodinâmica do dossel e estomática dependente do IAF.
[[nodiscard]] double penmanMonteithEt(double rnWm2, double T, double p, double q, double windMs, double lai, double canopyHeightM, bool daylight) noexcept;
[[nodiscard]] double leafAreaIndex(double biomassKgM2) noexcept;
[[nodiscard]] double canopyHeight(double biomassKgM2) noexcept;
/// Microclima do sub-bosque (amortecimento térmico do dossel; De Frenne et al. 2019).
[[nodiscard]] double understoryTemperature(double T, double biomassKgM2, double daylight) noexcept;
[[nodiscard]] double semiImplicitRadiativeT(double T, double forcing, double emiss, double heatCap, double dt) noexcept;
struct ColumnResult { double q = 0, qc = 0, precipKgM2 = 0, latentJm2 = 0; };
[[nodiscard]] ColumnResult columnMoistureStep(double T, double p, double q, double qc, double airMassKgM2, double dt) noexcept;
[[nodiscard]] double capeEstimate(double Ts, double qs, double p, double envLapse) noexcept;     // J/kg
[[nodiscard]] double hailDiameterCm(double cape) noexcept;
[[nodiscard]] double potentialIntensity(double sstK, double Ta, double qa, double p) noexcept;    // m/s (Emanuel)
[[nodiscard]] double hollandWind(double vmax, double rmax, double r, double B) noexcept;
[[nodiscard]] double rankineWind(double vmax, double rmax, double r) noexcept;
[[nodiscard]] const char* enhancedFujita(double v) noexcept;
[[nodiscard]] const char* saffirSimpson(double v) noexcept;
[[nodiscard]] double gutenbergRichterSample(double u, double mMin, double mMax, double b) noexcept;
[[nodiscard]] double mercalliIntensity(double M, double distKm, double depthKm) noexcept;
[[nodiscard]] double tsunamiHeight(double M, double distKm) noexcept;
[[nodiscard]] double slopeFactorOfSafety(double slopeDeg, double wetness) noexcept;
[[nodiscard]] double bagnoldThreshold(double grainM, double soilMoisture) noexcept;
[[nodiscard]] double lightningFlashRate(double cloudTopKm) noexcept;   // flashes/min (Price & Rind 1992)
[[nodiscard]] double cellHeatCapacity(const Cell& c) noexcept;        // J m^-2 K^-1 (camada de mistura)
/// Ascensão forçada (frentes, tempestades, ciclones): condensa vapor local + convergência de umidade,
/// liberando calor latente (energia conservada: a reevaporação posterior devolve exatamente o mesmo calor).
void forcedAscent(Cell& c, double dqc) noexcept;
} // namespace climate_math

namespace ecology_math {
[[nodiscard]] double thermalPerformance(double T, double tOpt, double sigma) noexcept;
[[nodiscard]] double hollingII(double prey, double attack, double handling) noexcept;
[[nodiscard]] double exponentialStep(double x, double rate, double dt, double maxLogStep) noexcept;
[[nodiscard]] double rossMacdonaldR0(double m, double a, double b, double c, double mu, double eipDays, double r) noexcept;
[[nodiscard]] double degreeDayEip(double T) noexcept; // dias de incubação extrínseca
} // namespace ecology_math

} // namespace girassol
