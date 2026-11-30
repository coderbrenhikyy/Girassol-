// Projeto Girassol — astronomy.cpp: efemérides do Sol, Lua, planetas e estrelas; maré; luz solar direta.
#include "girassol/GirassolAstronomy.hpp"

#include <algorithm>
#include <cmath>

namespace girassol::astro {
namespace {

inline double rad(double d) noexcept { return d * kDeg; }
inline double deg(double r) noexcept { return r / kDeg; }
inline double norm360(double a) noexcept { a = std::fmod(a, 360.0); return a < 0 ? a + 360.0 : a; }
inline double norm180(double a) noexcept { a = norm360(a); return a > 180.0 ? a - 360.0 : a; }
inline double sinD(double d) noexcept { return std::sin(rad(d)); }
inline double cosD(double d) noexcept { return std::cos(rad(d)); }
inline double jdTT(double jdUT) noexcept { return jdUT + kDeltaTSeconds / 86400.0; }
inline double centuries(double jd) noexcept { return (jd - 2451545.0) / 36525.0; }

Eq eclipticToEquatorial(double lambdaDeg, double betaDeg, double epsDeg, double distKm) noexcept {
    const double l = rad(lambdaDeg), b = rad(betaDeg), e = rad(epsDeg);
    const double ra = std::atan2(std::sin(l) * std::cos(e) - std::tan(b) * std::sin(e), std::cos(l));
    const double dec = std::asin(std::clamp(std::sin(b) * std::cos(e) + std::cos(b) * std::sin(e) * std::sin(l), -1.0, 1.0));
    return {norm360(deg(ra)), deg(dec), distKm};
}

// Lua — Meeus tabela 47.A (D, M, M', F, Σl [1e-6 °], Σr [1e-3 km]) e 47.B (Σb [1e-6 °])
struct LR { signed char d, m, mp, f; int l, r; };
struct LB { signed char d, m, mp, f; int b; };
constexpr LR kLR[] = {
    {0,0,1,0,6288774,-20905355},{2,0,-1,0,1274027,-3699111},{2,0,0,0,658314,-2955968},{0,0,2,0,213618,-569925},
    {0,1,0,0,-185116,48888},{0,0,0,2,-114332,-3149},{2,0,-2,0,58793,246158},{2,-1,-1,0,57066,-152138},
    {2,0,1,0,53322,-170733},{2,-1,0,0,45758,-204586},{0,1,-1,0,-40923,-129620},{1,0,0,0,-34720,108743},
    {0,1,1,0,-30383,104755},{2,0,0,-2,15327,10321},{0,0,1,2,-12528,0},{0,0,1,-2,10980,79661},
    {4,0,-1,0,10675,-34782},{0,0,3,0,10034,-23210},{4,0,-2,0,8548,-21636},{2,1,-1,0,-7888,24208},
    {2,1,0,0,-6766,30824},{1,0,-1,0,-5163,-8379},{1,1,0,0,4987,-16675},{2,-1,1,0,4036,-12831},
    {2,0,2,0,3994,-10445},{4,0,0,0,3861,-11650},{2,0,-3,0,3665,14403},{0,1,-2,0,-2689,-7003},
    {2,0,-1,2,-2602,0},{2,-1,-2,0,2390,10056},{1,0,1,0,-2348,6322},{2,-2,0,0,2236,-9884},
    {0,1,2,0,-2120,5751},{0,2,0,0,-2069,0},{2,-2,-1,0,2048,-4950},{2,0,1,-2,-1773,4130},
    {2,0,0,2,-1595,0},{4,-1,-1,0,1215,-3958},{0,0,2,2,-1110,0},{3,0,-1,0,-892,3258},
    {2,1,1,0,-810,2616},{4,-1,-2,0,759,-1897},{0,2,-1,0,-713,-2117},{2,2,-1,0,-700,2354},
    {2,1,-2,0,691,0},{2,-1,0,-2,596,0},{4,0,1,0,549,-1423},{0,0,4,0,537,-1117},
    {4,-1,0,0,520,-1571},{1,0,-2,0,-487,-1739},{2,1,0,-2,-399,0},{0,0,2,-2,-381,-4421},
    {1,1,1,0,351,0},{3,0,-2,0,-340,0},{4,0,-3,0,330,0},{2,-1,2,0,327,0},
    {0,2,1,0,-323,1165},{1,1,-1,0,299,0},{2,0,3,0,294,0},{2,0,-1,-2,0,8752}};
constexpr LB kLB[] = {
    {0,0,0,1,5128122},{0,0,1,1,280602},{0,0,1,-1,277693},{2,0,0,-1,173237},{2,0,-1,1,55413},{2,0,-1,-1,46271},
    {2,0,0,1,32573},{0,0,2,1,17198},{2,0,1,-1,9266},{0,0,2,-1,8822},{2,-1,0,-1,8216},{2,0,-2,-1,4324},
    {2,0,1,1,4200},{2,1,0,-1,-3359},{2,-1,-1,1,2463},{2,-1,0,1,2211},{2,-1,-1,-1,2065},{0,1,-1,-1,-1870},
    {4,0,-1,-1,1828},{0,1,0,1,-1794},{0,0,0,3,-1749},{0,1,-1,1,-1565},{1,0,0,1,-1491},{0,1,1,1,-1475},
    {0,1,1,-1,-1410},{0,1,0,-1,-1344},{1,0,0,-1,-1335},{0,0,3,1,1107},{4,0,0,-1,1021},{4,0,-1,1,833},
    {0,0,1,-3,777},{4,0,-2,1,671},{2,0,0,-3,607},{2,0,2,-1,596},{2,-1,1,-1,491},{2,0,-2,1,-451},
    {0,0,3,-1,439},{2,0,2,1,422},{2,0,-3,-1,421},{2,1,-1,1,-366},{2,1,0,1,-351},{4,0,0,1,331},
    {2,-1,1,1,315},{2,-2,0,-1,302},{0,0,1,3,-283},{2,1,1,-1,-229},{1,1,0,-1,223},{1,1,0,1,223},
    {0,1,-2,-1,-220},{2,1,-1,-1,-220},{1,0,1,1,-185},{2,-1,-2,-1,181},{0,1,2,1,-177},{4,0,-2,-1,176},
    {4,-1,-1,-1,166},{1,0,1,-1,-164},{4,0,1,-1,132},{1,0,-1,-1,-119},{4,-1,0,-1,115},{2,-2,0,1,107}};

// Estrelas brilhantes J2000: nome, constelação, AR (h m s), Dec (sinal, ° ' "), V, B−V
struct StarRow { const char* n; const char* c; double h, m, s; int sg; double d, dm, ds; float v, bv; };
constexpr StarRow kStars[] = {
    {"Sírius","Cão Maior",6,45,8.9,-1,16,42,58,-1.46f,0.00f},{"Adhara","Cão Maior",6,58,37.5,-1,28,58,20,1.50f,-0.21f},
    {"Wezen","Cão Maior",7,8,23.5,-1,26,23,36,1.84f,0.68f},{"Mirzam","Cão Maior",6,22,42.0,-1,17,57,21,1.98f,-0.23f},
    {"Aludra","Cão Maior",7,24,5.7,-1,29,18,11,2.45f,-0.08f},
    {"Canopus","Carina",6,23,57.1,-1,52,41,44,-0.74f,0.15f},{"Miaplacidus","Carina",9,13,12.0,-1,69,43,2,1.67f,0.07f},
    {"Avior","Carina",8,22,30.8,-1,59,30,34,1.86f,1.28f},{"Aspidiske","Carina",9,17,5.4,-1,59,16,31,2.21f,0.18f},
    {"Theta Carinae","Carina",10,42,57.4,-1,64,23,39,2.76f,-0.22f},
    {"Rigil Kentaurus","Centauro",14,39,36.5,-1,60,50,2,-0.27f,0.71f},{"Hadar","Centauro",14,3,49.4,-1,60,22,23,0.61f,-0.23f},
    {"Menkent","Centauro",14,6,40.9,-1,36,22,12,2.06f,1.01f},{"Muhlifain","Centauro",12,41,31.0,-1,48,57,35,2.17f,-0.01f},
    {"Epsilon Centauri","Centauro",13,39,53.3,-1,53,27,59,2.30f,-0.22f},{"Eta Centauri","Centauro",14,35,30.4,-1,42,9,28,2.33f,-0.19f},
    {"Zeta Centauri","Centauro",13,55,32.4,-1,47,17,18,2.55f,-0.22f},{"Delta Centauri","Centauro",12,8,21.5,-1,50,43,21,2.52f,-0.12f},
    {"Acrux","Cruzeiro do Sul",12,26,35.9,-1,63,5,57,0.76f,-0.24f},{"Mimosa","Cruzeiro do Sul",12,47,43.3,-1,59,41,19,1.25f,-0.23f},
    {"Gacrux","Cruzeiro do Sul",12,31,9.9,-1,57,6,48,1.63f,1.59f},{"Pálida (Imai)","Cruzeiro do Sul",12,15,8.7,-1,58,44,56,2.79f,-0.23f},
    {"Intrometida","Cruzeiro do Sul",12,21,21.6,-1,60,24,4,3.59f,1.42f},
    {"Arcturus","Boieiro",14,15,39.7,1,19,10,57,-0.05f,1.23f},{"Izar","Boieiro",14,44,59.2,1,27,4,27,2.37f,0.97f},
    {"Muphrid","Boieiro",13,54,41.1,1,18,23,52,2.68f,0.58f},
    {"Vega","Lira",18,36,56.3,1,38,47,1,0.03f,0.00f},{"Sulafat","Lira",18,58,56.6,1,32,41,22,3.25f,-0.05f},
    {"Capella","Cocheiro",5,16,41.4,1,45,59,53,0.08f,0.80f},{"Menkalinan","Cocheiro",5,59,31.7,1,44,56,51,1.90f,0.08f},
    {"Hassaleh","Cocheiro",4,56,59.6,1,33,9,58,2.69f,1.53f},
    {"Rigel","Órion",5,14,32.3,-1,8,12,6,0.13f,-0.03f},{"Betelgeuse","Órion",5,55,10.3,1,7,24,25,0.42f,1.85f},
    {"Bellatrix","Órion",5,25,7.9,1,6,20,59,1.64f,-0.22f},{"Alnilam (Três Marias)","Órion",5,36,12.8,-1,1,12,7,1.69f,-0.18f},
    {"Alnitak (Três Marias)","Órion",5,40,45.5,-1,1,56,34,1.77f,-0.21f},{"Mintaka (Três Marias)","Órion",5,32,0.4,-1,0,17,57,2.23f,-0.22f},
    {"Saiph","Órion",5,47,45.4,-1,9,40,11,2.07f,-0.17f},{"Meissa","Órion",5,35,8.3,1,9,56,3,3.39f,-0.18f},
    {"Hatysa","Órion",5,35,26.0,-1,5,54,36,2.77f,-0.24f},
    {"Prócion","Cão Menor",7,39,18.1,1,5,13,30,0.34f,0.42f},{"Gomeisa","Cão Menor",7,27,9.0,1,8,17,22,2.89f,-0.10f},
    {"Achernar","Erídano",1,37,42.8,-1,57,14,12,0.46f,-0.16f},{"Cursa","Erídano",5,7,51.0,-1,5,5,11,2.79f,0.13f},
    {"Acamar","Erídano",2,58,15.7,-1,40,18,17,2.88f,0.14f},
    {"Altair","Águia",19,50,47.0,1,8,52,6,0.76f,0.22f},{"Tarazed","Águia",19,46,15.6,1,10,36,48,2.72f,1.52f},
    {"Alshain","Águia",19,55,18.8,1,6,24,24,3.71f,0.86f},
    {"Aldebaran","Touro",4,35,55.2,1,16,30,33,0.86f,1.54f},{"Elnath","Touro",5,26,17.5,1,28,36,27,1.65f,-0.13f},
    {"Alcyone (Plêiades)","Touro",3,47,29.1,1,24,6,18,2.87f,-0.09f},{"Atlas (Plêiades)","Touro",3,49,9.7,1,24,3,12,3.62f,-0.08f},
    {"Electra (Plêiades)","Touro",3,44,52.5,1,24,6,48,3.70f,-0.11f},{"Maia (Plêiades)","Touro",3,45,49.6,1,24,22,4,3.87f,-0.07f},
    {"Merope (Plêiades)","Touro",3,46,19.6,1,23,56,54,4.18f,-0.06f},{"Taygeta (Plêiades)","Touro",3,45,12.5,1,24,28,2,4.30f,-0.11f},
    {"Ain","Touro",4,28,36.9,1,19,10,50,3.53f,1.01f},{"Tianguan","Touro",5,37,38.7,1,21,8,33,3.00f,-0.19f},
    {"Antares","Escorpião",16,29,24.5,-1,26,25,55,0.96f,1.83f},{"Shaula","Escorpião",17,33,36.5,-1,37,6,13,1.62f,-0.22f},
    {"Sargas","Escorpião",17,37,19.1,-1,42,59,52,1.86f,0.40f},{"Dschubba","Escorpião",16,0,20.0,-1,22,37,18,2.29f,-0.12f},
    {"Larawag","Escorpião",16,50,9.8,-1,34,17,36,2.29f,1.15f},{"Kappa Scorpii","Escorpião",17,42,29.3,-1,39,1,48,2.39f,-0.22f},
    {"Acrab","Escorpião",16,5,26.2,-1,19,48,19,2.62f,-0.07f},{"Fang","Escorpião",15,58,51.1,-1,26,6,51,2.89f,-0.19f},
    {"Lesath","Escorpião",17,30,45.8,-1,37,17,45,2.70f,-0.22f},{"Iota Scorpii","Escorpião",17,47,35.1,-1,40,7,37,2.99f,0.51f},
    {"Mu Scorpii","Escorpião",16,51,52.2,-1,38,2,51,3.04f,-0.20f},{"Tau Scorpii","Escorpião",16,35,53.0,-1,28,12,58,2.82f,-0.25f},
    {"Sigma Scorpii","Escorpião",16,21,11.3,-1,25,35,34,2.89f,0.13f},{"G Scorpii","Escorpião",17,49,51.5,-1,37,2,36,3.21f,1.17f},
    {"Eta Scorpii","Escorpião",17,12,9.2,-1,43,14,21,3.33f,0.41f},{"Zeta Scorpii","Escorpião",16,54,35.0,-1,42,21,41,3.62f,1.37f},
    {"Espiga","Virgem",13,25,11.6,-1,11,9,41,0.97f,-0.23f},{"Porrima","Virgem",12,41,39.6,-1,1,26,58,2.74f,0.36f},
    {"Vindemiatrix","Virgem",13,2,10.6,1,10,57,33,2.83f,0.94f},
    {"Pólux","Gêmeos",7,45,18.9,1,28,1,34,1.14f,1.00f},{"Castor","Gêmeos",7,34,35.9,1,31,53,18,1.58f,0.03f},
    {"Alhena","Gêmeos",6,37,42.7,1,16,23,57,1.93f,0.00f},{"Tejat","Gêmeos",6,22,57.6,1,22,30,49,2.88f,1.64f},
    {"Mebsuta","Gêmeos",6,43,55.9,1,25,7,52,3.06f,1.38f},
    {"Fomalhaut","Peixe Austral",22,57,39.0,-1,29,37,20,1.16f,0.09f},
    {"Deneb","Cisne",20,41,25.9,1,45,16,49,1.25f,0.09f},{"Sadr","Cisne",20,22,13.7,1,40,15,24,2.23f,0.67f},
    {"Aljanah","Cisne",20,46,12.7,1,33,58,13,2.48f,1.03f},{"Fawaris","Cisne",19,44,58.5,1,45,7,51,2.87f,-0.03f},
    {"Albireo","Cisne",19,30,43.3,1,27,57,35,3.05f,1.13f},
    {"Régulo","Leão",10,8,22.3,1,11,58,2,1.35f,-0.11f},{"Denebola","Leão",11,49,3.6,1,14,34,19,2.14f,0.09f},
    {"Algieba","Leão",10,19,58.4,1,19,50,29,2.08f,1.15f},{"Zosma","Leão",11,14,6.5,1,20,31,25,2.56f,0.12f},
    {"Chertan","Leão",11,14,14.4,1,15,25,46,3.33f,-0.01f},{"Ras Elased","Leão",9,45,51.1,1,23,46,27,2.98f,0.81f},
    {"Adhafera","Leão",10,16,41.4,1,23,25,2,3.43f,0.31f},
    {"Alnair","Grou",22,8,14.0,-1,46,57,40,1.74f,-0.13f},{"Tiaki","Grou",22,42,40.1,-1,46,53,5,2.07f,1.62f},
    {"Mirfak","Perseu",3,24,19.4,1,49,51,40,1.79f,0.48f},{"Algol","Perseu",3,8,10.1,1,40,57,20,2.09f,-0.05f},
    {"Alioth","Ursa Maior",12,54,1.7,1,55,57,35,1.77f,-0.02f},{"Dubhe","Ursa Maior",11,3,43.7,1,61,45,3,1.79f,1.07f},
    {"Alkaid","Ursa Maior",13,47,32.4,1,49,18,48,1.86f,-0.10f},{"Mizar","Ursa Maior",13,23,55.5,1,54,55,31,2.23f,0.02f},
    {"Merak","Ursa Maior",11,1,50.5,1,56,22,57,2.37f,-0.02f},{"Phecda","Ursa Maior",11,53,49.8,1,53,41,41,2.44f,0.00f},
    {"Megrez","Ursa Maior",12,15,25.6,1,57,1,57,3.31f,0.08f},
    {"Polaris","Ursa Menor",2,31,49.1,1,89,15,51,1.98f,0.60f},{"Kochab","Ursa Menor",14,50,42.3,1,74,9,20,2.08f,1.47f},
    {"Pherkad","Ursa Menor",15,20,43.7,1,71,50,2,3.05f,0.05f},
    {"Kaus Australis","Sagitário",18,24,10.3,-1,34,23,5,1.85f,-0.03f},{"Nunki","Sagitário",18,55,15.9,-1,26,17,48,2.05f,-0.13f},
    {"Ascella","Sagitário",19,2,36.7,-1,29,52,48,2.60f,0.08f},{"Kaus Media","Sagitário",18,20,59.6,-1,29,49,41,2.70f,1.38f},
    {"Kaus Borealis","Sagitário",18,27,58.2,-1,25,25,18,2.82f,1.04f},{"Alnasl","Sagitário",18,5,48.5,-1,30,25,27,2.99f,1.00f},
    {"Phi Sagittarii","Sagitário",18,45,39.4,-1,26,59,27,3.17f,-0.11f},{"Tau Sagittarii","Sagitário",19,6,56.4,-1,27,40,13,3.32f,1.19f},
    {"Atria","Triângulo Austral",16,48,39.9,-1,69,1,40,1.91f,1.44f},{"Beta Trianguli Australis","Triângulo Austral",15,55,8.6,-1,63,25,50,2.85f,0.29f},
    {"Gamma Trianguli Australis","Triângulo Austral",15,18,54.6,-1,68,40,46,2.87f,0.00f},
    {"Peacock","Pavão",20,25,38.9,-1,56,44,6,1.94f,-0.20f},
    {"Regor","Vela",8,9,31.9,-1,47,20,12,1.83f,-0.22f},{"Alsephina","Vela",8,44,42.2,-1,54,42,32,1.96f,0.04f},
    {"Suhail","Vela",9,7,59.8,-1,43,25,57,2.21f,1.66f},{"Markeb","Vela",9,22,6.8,-1,55,0,38,2.47f,-0.18f},
    {"Mu Velorum","Vela",10,46,46.2,-1,49,25,12,2.69f,0.90f},
    {"Naos","Popa",8,3,35.0,-1,40,0,12,2.21f,-0.27f},{"Pi Puppis","Popa",7,17,8.6,-1,37,5,51,2.70f,1.62f},
    {"Tureis","Popa",8,7,32.6,-1,24,18,15,2.78f,0.43f},
    {"Alphard","Hidra",9,27,35.2,-1,8,39,31,1.98f,1.44f},
    {"Hamal","Áries",2,7,10.4,1,23,27,45,2.00f,1.15f},{"Sheratan","Áries",1,54,38.4,1,20,48,29,2.64f,0.13f},
    {"Diphda","Baleia",0,43,35.4,-1,17,59,12,2.04f,1.02f},{"Menkar","Baleia",3,2,16.8,1,4,5,23,2.54f,1.64f},
    {"Alpheratz","Andrômeda",0,8,23.3,1,29,5,26,2.06f,-0.11f},{"Mirach","Andrômeda",1,9,43.9,1,35,37,14,2.07f,1.58f},
    {"Almach","Andrômeda",2,3,54.0,1,42,19,47,2.10f,1.37f},
    {"Rasalhague","Ofiúco",17,34,56.1,1,12,33,36,2.08f,0.15f},{"Sabik","Ofiúco",17,10,22.7,-1,15,43,29,2.43f,0.06f},
    {"Zeta Ophiuchi","Ofiúco",16,37,9.5,-1,10,34,2,2.56f,0.02f},{"Yed Prior","Ofiúco",16,14,20.7,-1,3,41,40,2.75f,1.58f},
    {"Enif","Pégaso",21,44,11.2,1,9,52,30,2.38f,1.52f},{"Scheat","Pégaso",23,3,46.5,1,28,4,58,2.44f,1.67f},
    {"Markab","Pégaso",23,4,45.7,1,15,12,19,2.49f,-0.04f},{"Algenib","Pégaso",0,13,14.2,1,15,11,1,2.83f,-0.23f},
    {"Schedar","Cassiopeia",0,40,30.4,1,56,32,14,2.24f,1.17f},{"Caph","Cassiopeia",0,9,10.7,1,59,8,59,2.28f,0.34f},
    {"Navi","Cassiopeia",0,56,42.5,1,60,43,0,2.47f,-0.15f},{"Ruchbah","Cassiopeia",1,25,49.0,1,60,14,7,2.68f,0.13f},
    {"Segin","Cassiopeia",1,54,23.7,1,63,40,12,3.37f,-0.15f},
    {"Alphecca","Coroa Boreal",15,34,41.3,1,26,42,53,2.22f,-0.02f},
    {"Eltanin","Dragão",17,56,36.4,1,51,29,20,2.23f,1.52f},
    {"Alpha Lupi","Lobo",14,41,55.8,-1,47,23,17,2.30f,-0.15f},{"Beta Lupi","Lobo",14,58,31.9,-1,43,8,2,2.68f,-0.22f},
    {"Beta Arae","Altar",17,25,18.0,-1,55,31,47,2.84f,1.46f},{"Alpha Arae","Altar",17,31,50.5,-1,49,52,34,2.95f,-0.17f},
    {"Ankaa","Fênix",0,26,17.0,-1,42,18,22,2.40f,1.09f},
    {"Phact","Pomba",5,39,38.9,-1,34,4,27,2.65f,-0.12f},
    {"Arneb","Lebre",5,32,43.8,-1,17,49,20,2.58f,0.21f},{"Nihal","Lebre",5,28,14.7,-1,20,45,34,2.84f,0.82f},
    {"Gienah","Corvo",12,15,48.4,-1,17,32,31,2.59f,-0.11f},{"Kraz","Corvo",12,34,23.2,-1,23,23,48,2.65f,0.89f},
    {"Algorab","Corvo",12,29,51.9,-1,16,30,56,2.95f,-0.05f},
    {"Zubeneschamali","Libra",15,17,0.4,-1,9,22,59,2.61f,-0.11f},{"Zubenelgenubi","Libra",14,50,52.7,-1,16,2,30,2.75f,0.15f},
    {"Unukalhai","Serpente",15,44,16.1,1,6,25,32,2.63f,1.17f},
    {"Kornephoros","Hércules",16,30,13.2,1,21,29,23,2.77f,0.94f},{"Rasalgethi","Hércules",17,14,38.9,1,14,23,25,3.35f,1.44f},
    {"Deneb Algedi","Capricórnio",21,47,2.4,-1,16,7,38,2.87f,0.29f},
    {"Sadalsuud","Aquário",21,31,33.5,-1,5,34,16,2.87f,0.83f},{"Sadalmelik","Aquário",22,5,47.0,-1,0,19,11,2.95f,0.97f},
    {"Alpha Tucanae","Tucano",22,18,30.1,-1,60,15,35,2.86f,1.39f},
    {"Beta Hydri","Hidra Macho",0,25,45.1,-1,77,15,15,2.80f,0.62f},{"Alpha Hydri","Hidra Macho",1,58,46.2,-1,61,34,11,2.86f,0.28f},
    {"Alpha Muscae","Mosca",12,37,11.0,-1,69,8,8,2.69f,-0.20f},
    {"Sigma Octantis (polar do sul)","Oitante",21,8,46.9,-1,88,57,23,5.45f,0.27f},
    {"Ômega Centauri (aglomerado)","Centauro",13,26,47.3,-1,47,28,46,3.90f,0.60f},
    {"47 Tucanae (aglomerado)","Tucano",0,24,5.7,-1,72,4,53,4.09f,0.85f},
};

double hash01(std::uint32_t x) noexcept {
    x ^= x >> 16; x *= 0x7FEB352DU; x ^= x >> 15; x *= 0x846CA68BU; x ^= x >> 16;
    return static_cast<double>(x & 0xFFFFFFU) / 16777216.0;
}
double valueNoise2(double x, double y, std::uint32_t salt) noexcept {
    const double fx = std::floor(x), fy = std::floor(y);
    const auto ix = static_cast<std::int32_t>(fx), iy = static_cast<std::int32_t>(fy);
    const double ux = x - fx, uy = y - fy, sx = ux * ux * (3 - 2 * ux), sy = uy * uy * (3 - 2 * uy);
    auto h = [&](std::int32_t a, std::int32_t b) { return hash01(static_cast<std::uint32_t>(a) * 73856093U ^ static_cast<std::uint32_t>(b) * 19349663U ^ salt * 83492791U); };
    const double a = h(ix, iy), b = h(ix + 1, iy), c = h(ix, iy + 1), d = h(ix + 1, iy + 1);
    return (a * (1 - sx) + b * sx) * (1 - sy) + (c * (1 - sx) + d * sx) * sy;
}
double angSepDeg(double ra1, double de1, double ra2, double de2) noexcept {
    const double c = sinD(de1) * sinD(de2) + cosD(de1) * cosD(de2) * cosD(ra1 - ra2);
    return deg(std::acos(std::clamp(c, -1.0, 1.0)));
}

// Planetas: elementos J2000 e taxas por século (Standish, tabela 1): a, e, I, L, ϖ, Ω
struct Elem { double a, e, I, L, w, O, da, de, dI, dL, dw, dO; };
constexpr Elem kMercury{0.38709927, 0.20563593, 7.00497902, 252.25032350, 77.45779628, 48.33076593,
                        0.00000037, 0.00001906, -0.00594749, 149472.67411175, 0.16047689, -0.12534081};
constexpr Elem kVenus{0.72333566, 0.00677672, 3.39467605, 181.97909950, 131.60246718, 76.67984255,
                      0.00000390, -0.00004107, -0.00078890, 58517.81538729, 0.00268329, -0.27769418};
constexpr Elem kEarth{1.00000261, 0.01671123, -0.00001531, 100.46457166, 102.93768193, 0.0,
                      0.00000562, -0.00004392, -0.01294668, 35999.37244981, 0.32327364, 0.0};
constexpr Elem kMars{1.52371034, 0.09339410, 1.84969142, -4.55343205, -23.94362959, 49.55953891,
                     0.00001847, 0.00007882, -0.00813131, 19140.30268499, 0.44441088, -0.29257343};
constexpr Elem kJupiter{5.20288700, 0.04838624, 1.30439695, 34.39644051, 14.72847983, 100.47390909,
                        -0.00011607, -0.00013253, -0.00183714, 3034.74612775, 0.21252668, 0.20469106};
constexpr Elem kSaturn{9.53667594, 0.05386179, 2.48599187, 49.95424423, 92.59887831, 113.66242448,
                       -0.00125060, -0.00050991, 0.00193609, 1222.49362201, -0.41897216, -0.28867794};

struct Vec { double x, y, z; };
Vec helioEcliptic(const Elem& el, double T) noexcept {
    const double a = el.a + el.da * T, e = el.e + el.de * T, I = rad(el.I + el.dI * T), L = el.L + el.dL * T, w = el.w + el.dw * T, O = el.O + el.dO * T;
    const double om = rad(w - O), Om = rad(O);
    double M = rad(norm180(L - w));
    double E = M + e * std::sin(M);
    for (int k = 0; k < 8; ++k) E -= (E - e * std::sin(E) - M) / (1 - e * std::cos(E));
    const double xp = a * (std::cos(E) - e), yp = a * std::sqrt(1 - e * e) * std::sin(E);
    const double co = std::cos(om), so = std::sin(om), cO = std::cos(Om), sO = std::sin(Om), cI = std::cos(I), sI = std::sin(I);
    return {(co * cO - so * sO * cI) * xp + (-so * cO - co * sO * cI) * yp,
            (co * sO + so * cO * cI) * xp + (-so * sO + co * cO * cI) * yp,
            (so * sI) * xp + (co * sI) * yp};
}

} // namespace

double julianDay(int year, int month, double day) noexcept {
    if (month <= 2) { year -= 1; month += 12; }
    const int A = year / 100, B = 2 - A + A / 4;
    return std::floor(365.25 * (year + 4716)) + std::floor(30.6001 * (month + 1)) + day + B - 1524.5;
}

double gmstDeg(double jdUT) noexcept {
    const double T = centuries(jdUT);
    return norm360(280.46061837 + 360.98564736629 * (jdUT - 2451545.0) + 0.000387933 * T * T - T * T * T / 38710000.0);
}

double meanObliquityDeg(double jd) noexcept {
    const double T = centuries(jd);
    return 23.0 + 26.0 / 60.0 + (21.448 - 46.8150 * T - 0.00059 * T * T + 0.001813 * T * T * T) / 3600.0;
}

Eq sunEquatorial(double jdUT) noexcept {
    const double T = centuries(jdTT(jdUT));
    const double L0 = norm360(280.46646 + 36000.76983 * T + 0.0003032 * T * T);
    const double M = norm360(357.52911 + 35999.05029 * T - 0.0001537 * T * T);
    const double e = 0.016708634 - 0.000042037 * T - 0.0000001267 * T * T;
    const double C = (1.914602 - 0.004817 * T - 0.000014 * T * T) * sinD(M) + (0.019993 - 0.000101 * T) * sinD(2 * M) + 0.000289 * sinD(3 * M);
    const double v = M + C;
    const double R = 1.000001018 * (1 - e * e) / (1 + e * cosD(v));
    const double Om = 125.04 - 1934.136 * T;
    const double lambda = L0 + C - 0.00569 - 0.00478 * sinD(Om);
    const double eps = meanObliquityDeg(jdTT(jdUT)) + 0.00256 * cosD(Om);
    return eclipticToEquatorial(lambda, 0.0, eps, R * kAuKm);
}

double equationOfTimeMin(double jdUT) noexcept {
    const double T = centuries(jdTT(jdUT));
    const double L0 = rad(norm360(280.46646 + 36000.76983 * T + 0.0003032 * T * T));
    const double M = rad(norm360(357.52911 + 35999.05029 * T - 0.0001537 * T * T));
    const double e = 0.016708634 - 0.000042037 * T;
    const double y = std::pow(std::tan(rad(meanObliquityDeg(jdTT(jdUT))) / 2.0), 2.0);
    const double E = y * std::sin(2 * L0) - 2 * e * std::sin(M) + 4 * e * y * std::sin(M) * std::cos(2 * L0)
                   - 0.5 * y * y * std::sin(4 * L0) - 1.25 * e * e * std::sin(2 * M);
    return deg(E) * 4.0;
}

void moonEcliptic(double jdUT, double& lambdaDeg, double& betaDeg, double& distKm) noexcept {
    const double T = centuries(jdTT(jdUT));
    const double T2 = T * T, T3 = T2 * T, T4 = T3 * T;
    const double Lp = norm360(218.3164477 + 481267.88123421 * T - 0.0015786 * T2 + T3 / 538841.0 - T4 / 65194000.0);
    const double D = norm360(297.8501921 + 445267.1114034 * T - 0.0018819 * T2 + T3 / 545868.0 - T4 / 113065000.0);
    const double M = norm360(357.5291092 + 35999.0502909 * T - 0.0001536 * T2 + T3 / 24490000.0);
    const double Mp = norm360(134.9633964 + 477198.8675055 * T + 0.0087414 * T2 + T3 / 69699.0 - T4 / 14712000.0);
    const double F = norm360(93.2720950 + 483202.0175233 * T - 0.0036539 * T2 - T3 / 3526000.0 + T4 / 863310000.0);
    const double A1 = norm360(119.75 + 131.849 * T), A2 = norm360(53.09 + 479264.290 * T), A3 = norm360(313.45 + 481266.484 * T);
    const double E = 1 - 0.002516 * T - 0.0000074 * T2;
    double sl = 0, sr = 0, sb = 0;
    for (const auto& t : kLR) {
        const double arg = t.d * D + t.m * M + t.mp * Mp + t.f * F;
        const double ef = std::abs(t.m) == 1 ? E : (std::abs(t.m) == 2 ? E * E : 1.0);
        sl += t.l * ef * sinD(arg);
        sr += t.r * ef * cosD(arg);
    }
    for (const auto& t : kLB) {
        const double arg = t.d * D + t.m * M + t.mp * Mp + t.f * F;
        const double ef = std::abs(t.m) == 1 ? E : (std::abs(t.m) == 2 ? E * E : 1.0);
        sb += t.b * ef * sinD(arg);
    }
    sl += 3958 * sinD(A1) + 1962 * sinD(Lp - F) + 318 * sinD(A2);
    sb += -2235 * sinD(Lp) + 382 * sinD(A3) + 175 * sinD(A1 - F) + 175 * sinD(A1 + F) + 127 * sinD(Lp - Mp) - 115 * sinD(Lp + Mp);
    lambdaDeg = norm360(Lp + sl / 1e6);
    betaDeg = sb / 1e6;
    distKm = 385000.56 + sr / 1000.0;
}

Eq moonEquatorial(double jdUT) noexcept {
    double l, b, d;
    moonEcliptic(jdUT, l, b, d);
    const double T = centuries(jdTT(jdUT));
    const double Om = 125.04452 - 1934.136261 * T;
    const double Ls = 280.4665 + 36000.7698 * T, Lm = 218.3165 + 481267.8813 * T;
    const double dpsi = (-17.20 * sinD(Om) - 1.32 * sinD(2 * Ls) - 0.23 * sinD(2 * Lm) + 0.21 * sinD(2 * Om)) / 3600.0;   // nutação em longitude
    const double deps = (9.20 * cosD(Om) + 0.57 * cosD(2 * Ls) + 0.10 * cosD(2 * Lm) - 0.09 * cosD(2 * Om)) / 3600.0;
    return eclipticToEquatorial(l + dpsi, b, meanObliquityDeg(jdTT(jdUT)) + deps, d);
}

double refractionDeg(double h) noexcept {
    if (h < -1.5) return 0.0;
    const double R = 1.02 / std::tan(rad(h + 10.3 / (h + 5.11)));   // minutos de arco (Saemundsson 1986)
    return std::max(0.0, R) / 60.0;
}

Hz horizontal(const Eq& e, double jdUT, double latDeg, double lonDeg, bool refraction) noexcept {
    const double H = rad(norm360(gmstDeg(jdUT) + lonDeg - e.ra));
    const double ph = rad(latDeg), de = rad(e.dec);
    double alt = deg(std::asin(std::clamp(std::sin(ph) * std::sin(de) + std::cos(ph) * std::cos(de) * std::cos(H), -1.0, 1.0)));
    const double az = norm360(deg(std::atan2(-std::cos(de) * std::sin(H), std::sin(de) * std::cos(ph) - std::cos(de) * std::sin(ph) * std::cos(H))));
    if (e.distKm > 0 && e.distKm < 2.0e6) alt -= deg(std::asin(6378.14 / e.distKm)) * cosD(alt);   // paralaxe (Lua)
    if (refraction) alt += refractionDeg(alt);
    return {az, alt};
}

Eq equatorialFromHorizontal(const Hz& h, double jdUT, double latDeg, double lonDeg) noexcept {
    const double ph = rad(latDeg), A = rad(h.az), a = rad(h.alt);
    const double sd = std::sin(ph) * std::sin(a) + std::cos(ph) * std::cos(a) * std::cos(A);
    const double dec = std::asin(std::clamp(sd, -1.0, 1.0));
    const double Hh = std::atan2(-std::sin(A) * std::cos(a), std::cos(ph) * std::sin(a) - std::sin(ph) * std::cos(a) * std::cos(A));
    return {norm360(gmstDeg(jdUT) + lonDeg - deg(Hh)), deg(dec), 0.0};
}

MoonPhase moonPhase(double jdUT) noexcept {
    MoonPhase p;
    const Eq s = sunEquatorial(jdUT), m = moonEquatorial(jdUT);
    double lm, bm, dm; moonEcliptic(jdUT, lm, bm, dm);
    // longitude eclíptica aparente do Sol (mesma teoria do sunEquatorial)
    const double T = centuries(jdTT(jdUT));
    const double L0 = norm360(280.46646 + 36000.76983 * T), M = norm360(357.52911 + 35999.05029 * T);
    const double C = 1.914602 * sinD(M) + 0.019993 * sinD(2 * M) + 0.000289 * sinD(3 * M);
    const double ls = norm360(L0 + C);
    const double cosPsi = std::clamp(cosD(bm) * cosD(lm - ls), -1.0, 1.0);
    const double psi = std::acos(cosPsi);
    const double R = s.distKm;
    const double i = std::atan2(R * std::sin(psi), dm - R * std::cos(psi));
    p.elongationDeg = deg(psi);
    p.phaseAngleDeg = deg(i);
    p.illuminated = (1 + std::cos(i)) / 2;
    const double age = norm360(lm - ls);   // 0 nova, 90 quarto crescente, 180 cheia, 270 quarto minguante
    p.ageDays = age / 360.0 * 29.530589;
    p.waxing = age < 180.0;
    const double a0 = rad(s.ra), d0 = rad(s.dec), a = rad(m.ra), d = rad(m.dec);
    p.brightLimbDeg = norm360(deg(std::atan2(std::cos(d0) * std::sin(a0 - a), std::sin(d0) * std::cos(d) - std::cos(d0) * std::sin(d) * std::cos(a0 - a))));
    const double id = std::min(p.phaseAngleDeg, 170.0);
    p.magnitude = -12.73 + 0.026 * id + 4e-9 * std::pow(id, 4.0) + 5.0 * std::log10(dm / 384400.0);
    p.illuminanceLux = 2.54e-6 * std::pow(10.0, -0.4 * p.magnitude) * (p.phaseAngleDeg > 175.0 ? 0.0 : 1.0);
    p.semidiameterDeg = deg(std::asin(1737.4 / dm));
    if (age < 11.0 || age >= 349.0) p.name = "Lua nova";
    else if (age < 79.0) p.name = "Lua crescente";
    else if (age < 101.0) p.name = "Quarto crescente";
    else if (age < 169.0) p.name = "Crescente gibosa";
    else if (age < 191.0) p.name = "Lua cheia";
    else if (age < 259.0) p.name = "Minguante gibosa";
    else if (age < 281.0) p.name = "Quarto minguante";
    else p.name = "Lua minguante";
    return p;
}

Eq precessFromJ2000(double raDeg, double decDeg, double jd) noexcept {
    const double t = centuries(jd);
    const double zeta = (2306.2181 * t + 0.30188 * t * t + 0.017998 * t * t * t) / 3600.0;
    const double z = (2306.2181 * t + 1.09468 * t * t + 0.018203 * t * t * t) / 3600.0;
    const double th = (2004.3109 * t - 0.42665 * t * t - 0.041833 * t * t * t) / 3600.0;
    const double a0 = rad(raDeg + zeta), d0 = rad(decDeg), T = rad(th);
    const double A = std::cos(d0) * std::sin(a0);
    const double B = std::cos(T) * std::cos(d0) * std::cos(a0) - std::sin(T) * std::sin(d0);
    const double C = std::sin(T) * std::cos(d0) * std::cos(a0) + std::cos(T) * std::sin(d0);
    return {norm360(deg(std::atan2(A, B)) + z), deg(std::asin(std::clamp(C, -1.0, 1.0))), 0.0};
}

std::array<Planet, 5> planets(double jdUT) noexcept {
    const double T = centuries(jdTT(jdUT));
    const Vec earth = helioEcliptic(kEarth, T);
    const double eps = rad(23.43928);
    const Elem* els[5] = {&kMercury, &kVenus, &kMars, &kJupiter, &kSaturn};
    const char* names[5] = {"Mercúrio", "Vênus", "Marte", "Júpiter", "Saturno"};
    const float col[5][3] = {{0.95f, 0.88f, 0.80f}, {1.0f, 0.98f, 0.92f}, {1.0f, 0.62f, 0.42f}, {1.0f, 0.95f, 0.85f}, {1.0f, 0.92f, 0.72f}};
    std::array<Planet, 5> out{};
    const double rE = std::sqrt(earth.x * earth.x + earth.y * earth.y + earth.z * earth.z);
    for (int k = 0; k < 5; ++k) {
        const Vec p = helioEcliptic(*els[k], T);
        const Vec g{p.x - earth.x, p.y - earth.y, p.z - earth.z};
        const double x = g.x, y = std::cos(eps) * g.y - std::sin(eps) * g.z, zz = std::sin(eps) * g.y + std::cos(eps) * g.z;
        const double delta = std::sqrt(x * x + y * y + zz * zz), r = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
        const double ra = norm360(deg(std::atan2(y, x))), dec = deg(std::asin(zz / delta));
        const Eq now = precessFromJ2000(ra, dec, jdTT(jdUT));
        const double ci = std::clamp((r * r + delta * delta - rE * rE) / (2 * r * delta), -1.0, 1.0);
        const double i = deg(std::acos(ci)), l5 = 5.0 * std::log10(r * delta);
        double mag = 0;
        switch (k) {
            case 0: mag = -0.42 + l5 + 0.0380 * i - 0.000273 * i * i + 2e-6 * i * i * i; break;
            case 1: mag = -4.40 + l5 + 0.0009 * i + 0.000239 * i * i - 6.5e-7 * i * i * i; break;
            case 2: mag = -1.52 + l5 + 0.016 * i; break;
            case 3: mag = -9.40 + l5 + 0.005 * i; break;
            default: mag = -8.88 + l5 + 0.044 * i; break;
        }
        out[static_cast<std::size_t>(k)] = Planet{names[k], Eq{now.ra, now.dec, delta * kAuKm}, mag, col[k][0], col[k][1], col[k][2]};
    }
    return out;
}

const std::vector<Star>& brightStars() {
    static const std::vector<Star> v = [] {
        std::vector<Star> s;
        for (const auto& r : kStars)
            s.push_back(Star{r.n, r.c, (r.h + r.m / 60.0 + r.s / 3600.0) * 15.0, r.sg * (r.d + r.dm / 60.0 + r.ds / 3600.0), r.v, r.bv});
        return s;
    }();
    return v;
}

void galactic(double raDeg, double decDeg, double& lDeg, double& bDeg) noexcept {
    constexpr double aG = 192.85948, dG = 27.12825, lN = 122.93192;
    const double sb = sinD(decDeg) * sinD(dG) + cosD(decDeg) * cosD(dG) * cosD(raDeg - aG);
    bDeg = deg(std::asin(std::clamp(sb, -1.0, 1.0)));
    lDeg = norm360(lN - deg(std::atan2(cosD(decDeg) * sinD(raDeg - aG), sinD(decDeg) * cosD(dG) - cosD(decDeg) * sinD(dG) * cosD(raDeg - aG))));
}

const std::vector<Star>& faintStars() {
    static const std::vector<Star> v = [] {
        std::vector<Star> s;
        std::uint32_t k = 1;
        while (s.size() < 3200 && k < 60000) {
            const double u = hash01(k * 2654435761U), w = hash01(k * 40503U + 7U), acc = hash01(k * 97U + 13U), mg = hash01(k * 31337U + 3U), c = hash01(k * 7919U + 11U);
            ++k;
            const double dec = deg(std::asin(2.0 * u - 1.0)), ra = 360.0 * w;
            double l, b; galactic(ra, dec, l, b);
            if (acc > 0.30 + 0.70 * std::exp(-std::pow(b / 18.0, 2.0))) continue;   // concentração no plano galáctico
            // contagem cumulativa N(<m) ∝ 10^(0,5 m) entre V 3,5 e 6,3
            const double lo = std::pow(10.0, 0.5 * 3.5), hi = std::pow(10.0, 0.5 * 6.3);
            const double m = std::log10(lo + mg * (hi - lo)) / 0.5;
            s.push_back(Star{"", "", ra, dec, static_cast<float>(m), static_cast<float>(-0.2 + 1.7 * c * c)});
        }
        return s;
    }();
    return v;
}

double bvToKelvin(double bv) noexcept {
    bv = std::clamp(bv, -0.4, 2.0);
    return 4600.0 * (1.0 / (0.92 * bv + 1.7) + 1.0 / (0.92 * bv + 0.62));
}

void bvToRgb(double bv, float& r, float& g, float& b) noexcept {
    // corpo negro → sRGB linear (ajuste de Tanner Helland reescalonado), máximo = 1
    const double t = bvToKelvin(bv) / 100.0;
    double R, G, B;
    if (t <= 66) { R = 255; G = 99.4708025861 * std::log(t) - 161.1195681661; }
    else { R = 329.698727446 * std::pow(t - 60, -0.1332047592); G = 288.1221695283 * std::pow(t - 60, -0.0755148492); }
    if (t >= 66) B = 255; else if (t <= 19) B = 0; else B = 138.5177312231 * std::log(t - 10) - 305.0447927307;
    R = std::clamp(R, 0.0, 255.0) / 255.0; G = std::clamp(G, 0.0, 255.0) / 255.0; B = std::clamp(B, 0.0, 255.0) / 255.0;
    auto lin = [](double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); };
    R = lin(R); G = lin(G); B = lin(B);
    const double mx = std::max({R, G, B, 1e-6});
    r = static_cast<float>(R / mx); g = static_cast<float>(G / mx); b = static_cast<float>(B / mx);
}

double milkyWayDisk(double l, double b) noexcept {
    const double lc = norm180(l);
    // disco estelar mais largo e brilhante em direção ao centro (Sagitário/Escorpião), bojo central
    const double width = 6.0 + 5.0 * std::exp(-std::pow(lc / 40.0, 2.0));
    double I = std::exp(-std::pow(b / width, 2.0)) * (0.35 + 0.65 * std::pow(std::cos(rad(lc) / 2.0), 2.0));
    I += 0.55 * std::exp(-(lc * lc) / (22.0 * 22.0) - (b * b) / (10.0 * 10.0));
    // estrutura granulosa (nuvens estelares)
    const double n = 0.6 * valueNoise2(l / 4.0, b / 4.0, 3) + 0.4 * valueNoise2(l / 1.6, b / 1.6, 9);
    I *= 0.7 + 0.6 * n;
    // poeira: Grande Fenda (Cisne → Escorpião) e faixas escuras ao longo do plano
    if (std::abs(lc) < 70.0) {
        const double dn = valueNoise2(l / 3.0, b / 2.0, 17);
        I *= 1.0 - 0.65 * std::exp(-std::pow((b + 1.0) / 2.6, 2.0)) * (0.45 + 0.55 * dn) * std::exp(-std::pow(lc / 65.0, 4.0));
    }
    return std::clamp(I, 0.0, 1.6);
}

double milkyWay(double raDeg, double decDeg) noexcept {
    double l, b; galactic(raDeg, decDeg, l, b);
    double I = milkyWayDisk(l, b);
    // Saco de Carvão (junto ao Cruzeiro do Sul)
    I *= 1.0 - 0.75 * std::exp(-std::pow(angSepDeg(raDeg, decDeg, 192.8, -62.8) / 3.2, 2.0));
    // Nuvens de Magalhães
    I += 0.55 * std::exp(-std::pow(angSepDeg(raDeg, decDeg, 80.9, -69.76) / 4.2, 2.0));
    I += 0.32 * std::exp(-std::pow(angSepDeg(raDeg, decDeg, 13.2, -72.8) / 2.2, 2.0));
    return std::clamp(I, 0.0, 1.6);
}

double equilibriumTideM(double jdUT, double latDeg, double lonDeg) noexcept {
    const Eq m = moonEquatorial(jdUT), s = sunEquatorial(jdUT);
    const Hz hm = horizontal(Eq{m.ra, m.dec, 0.0}, jdUT, latDeg, lonDeg, false), hs = horizontal(s, jdUT, latDeg, lonDeg, false);
    const double cm = sinD(hm.alt), cs = sinD(hs.alt);   // cos(ângulo zenital)
    const double km = 0.5376 * std::pow(384400.0 / m.distKm, 3.0), ks = 0.2469 * std::pow(kAuKm / s.distKm, 3.0);
    return 0.69 * (km * (cm * cm - 1.0 / 3.0) + ks * (cs * cs - 1.0 / 3.0));
}

double coastalTideM(double jdUT, double latDeg, double lonDeg) noexcept {
    return 3.0 * equilibriumTideM(jdUT - 2.5 / 24.0, latDeg, lonDeg);
}

SunLight sunLight(double altDeg, double tau550) noexcept {
    SunLight s;
    if (altDeg < -2.0) { s.airmass = 40; s.r = 1.0f; s.g = 0.4f; s.b = 0.1f; s.dniLux = 0; return s; }
    const double h = std::max(altDeg, -1.0);
    s.airmass = 1.0 / (std::sin(rad(h)) + 0.50572 * std::pow(h + 6.07995, -1.6364));
    auto tauR = [](double lu) { const double l4 = std::pow(lu, -4.0); return 0.008569 * l4 * (1 + 0.0113 / (lu * lu) + 0.00013 * l4); };
    const double lams[3] = {0.65, 0.55, 0.45};
    double T[3];
    for (int k = 0; k < 3; ++k) T[k] = std::exp(-(tauR(lams[k]) + tau550 * std::pow(lams[k] / 0.55, -1.3)) * s.airmass);
    const double mx = std::max({T[0], T[1], T[2], 1e-9});
    s.r = static_cast<float>(T[0] / mx); s.g = static_cast<float>(T[1] / mx); s.b = static_cast<float>(T[2] / mx);
    s.dniLux = 128000.0 * T[1];
    return s;
}

SkyNow skyNow(double jdUT, double latDeg, double lonDeg) noexcept {
    SkyNow k;
    k.jdUT = jdUT; k.latDeg = latDeg; k.lonDeg = lonDeg;
    k.lstDeg = norm360(gmstDeg(jdUT) + lonDeg);
    k.sunEq = sunEquatorial(jdUT);
    k.moonEq = moonEquatorial(jdUT);
    k.sun = horizontal(k.sunEq, jdUT, latDeg, lonDeg, true);
    k.moon = horizontal(k.moonEq, jdUT, latDeg, lonDeg, true);
    k.phase = moonPhase(jdUT);
    if (k.moon.alt > -0.5) {
        const SunLight ml = sunLight(std::max(k.moon.alt, 0.0));
        k.moonLuxGround = k.phase.illuminanceLux * std::pow(10.0, -0.4 * 0.25 * ml.airmass);
    }
    double lim = 6.5;
    if (k.sun.alt > -18.0) lim = k.sun.alt > -6.0 ? -2.0 : 6.5 - (k.sun.alt + 18.0) / 12.0 * 5.0;
    if (k.moon.alt > 0.0) lim -= 1.6 * k.phase.illuminated;
    k.limitingMag = lim;
    k.tideM = coastalTideM(jdUT, latDeg, lonDeg);
    return k;
}

V3 dirFromHz(double azDeg, double altDeg, bool mirrorNS) noexcept {
    const double ca = std::cos(rad(altDeg));
    return {std::sin(rad(azDeg)) * ca, std::sin(rad(altDeg)), (mirrorNS ? 1.0 : -1.0) * std::cos(rad(azDeg)) * ca};
}

Hz hzFromDir(V3 d, bool mirrorNS) noexcept {
    const double l = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (l < 1e-12) return {0, 90};
    return {norm360(deg(std::atan2(d.x / l, (mirrorNS ? 1.0 : -1.0) * d.z / l))), deg(std::asin(std::clamp(d.y / l, -1.0, 1.0)))};
}

} // namespace girassol::astro
