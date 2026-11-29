// Projeto Girassol — detmath.hpp (Fase A.2)
// Funções transcendentais DETERMINÍSTICAS: só usam +, −, ×, ÷, sqrt, frexp/ldexp/floor/nearbyint/fmod (todas exigidas
// pelo IEEE 754 a serem exatas ou corretamente arredondadas). Com -ffp-contract=off dão o MESMO resultado bit a bit em
// ARM64 e x86-64, ao contrário da libm (cuja exp/log/pow/sin/cos variam por plataforma e versão).
// Erros medidos em tests/test_fase_a2_detmath.cpp (tipicamente <= 3 ulp; pow: ver nota abaixo).
#pragma once

namespace girassol::dm {

[[nodiscard]] double exp(double x) noexcept;     // r in [-ln2/2, ln2/2], Taylor grau 13; erro <~ 1 ulp
[[nodiscard]] double expm1(double x) noexcept;   // |x|<0.5: série; senão exp(x)-1
[[nodiscard]] double log(double x) noexcept;     // m in [sqrt(1/2), sqrt 2), 2 atanh(f/(2+f)); erro <~ 2 ulp
[[nodiscard]] double log1p(double x) noexcept;   // truque de Kahan: log(u) x/(u-1)
[[nodiscard]] double log2(double x) noexcept;    // exata em potências de 2
[[nodiscard]] double log10(double x) noexcept;
[[nodiscard]] double pow(double x, double y) noexcept;  // |y| inteiro <= 32: quadrados sucessivos; senão exp(y log x) (erro rel. <~ |y ln x| 2.2e-16)
[[nodiscard]] double sin(double x) noexcept;     // redução Cody–Waite (3 partes) + núcleo fdlibm
[[nodiscard]] double cos(double x) noexcept;
[[nodiscard]] double tan(double x) noexcept;
[[nodiscard]] double atan(double x) noexcept;
[[nodiscard]] double tanh(double x) noexcept;
[[nodiscard]] double cbrt(double x) noexcept;    // Newton, 8 iterações fixas
[[nodiscard]] double hypot(double x, double y) noexcept;  // a sqrt(1 + (b/a)^2), sem overflow
[[nodiscard]] double fmod(double x, double y) noexcept;   // exata por definição IEEE; apenas repassa

} // namespace girassol::dm
