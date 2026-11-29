// core/determinism/det_hash.hpp
// Hash canônico do estado do mundo, idêntico em ARM64 e x86-64.
//
// Regras (cada uma elimina uma fonte real de divergência entre arquiteturas):
//  1. Inteiros entram byte a byte em little-endian explícito (independe do host).
//  2. double/float entram pelo padrão de bits IEEE-754; NaN é canonizado,
//     porque x86 gera NaN "default" negativo (0xFFF8...) e ARM positivo (0x7FF8...).
//     -0.0 e +0.0 continuam distintos de propósito (divergência real).
//  3. Strings entram com o comprimento antes (sem ambiguidade de fronteira).
//  4. Nada de ponteiros, endereços, std::hash, tempo de parede ou ordem de
//     unordered_*: só valores, em ordem canônica definida pelo chamador.
//
// Algoritmo: FNV-1a de 64 bits (vetores de teste públicos em tests/).
// Não é criptográfico: serve para detectar divergência, não para segurança.
#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace girassol::det {

inline std::string to_hex(std::uint64_t v) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string s(16, '0');
  for (int i = 15; i >= 0; --i) {
    s[static_cast<std::size_t>(i)] = kDigits[v & 0xFu];
    v >>= 4;
  }
  return s;
}

class Hasher {
 public:
  static constexpr std::uint64_t kOffsetBasis = 0xcbf29ce484222325ULL;
  static constexpr std::uint64_t kPrime = 0x100000001b3ULL;
  static constexpr std::uint64_t kCanonicalNaN64 = 0x7ff8000000000000ULL;
  static constexpr std::uint32_t kCanonicalNaN32 = 0x7fc00000u;

  void byte(std::uint8_t b) noexcept {
    h_ = (h_ ^ b) * kPrime;
    ++bytes_;
  }
  void bytes(const void* p, std::size_t n) noexcept {
    const auto* q = static_cast<const std::uint8_t*>(p);
    for (std::size_t i = 0; i < n; ++i) byte(q[i]);
  }

  void u8(std::uint8_t v) noexcept { byte(v); }
  void u16(std::uint16_t v) noexcept { le(v, 2); }
  void u32(std::uint32_t v) noexcept { le(v, 4); }
  void u64(std::uint64_t v) noexcept { le(v, 8); }
  void i32(std::int32_t v) noexcept { u32(static_cast<std::uint32_t>(v)); }
  void i64(std::int64_t v) noexcept { u64(static_cast<std::uint64_t>(v)); }
  void boolean(bool v) noexcept { byte(v ? 1 : 0); }

  void f64(double v) noexcept {
    std::uint64_t b = std::bit_cast<std::uint64_t>(v);
    if (v != v) b = kCanonicalNaN64;
    u64(b);
  }
  void f32(float v) noexcept {
    std::uint32_t b = std::bit_cast<std::uint32_t>(v);
    if (v != v) b = kCanonicalNaN32;
    u32(b);
  }
  void str(std::string_view s) noexcept {
    u64(static_cast<std::uint64_t>(s.size()));
    bytes(s.data(), s.size());
  }

  template <class It>
  void f64_range(It first, It last) noexcept {
    for (; first != last; ++first) f64(static_cast<double>(*first));
  }

  [[nodiscard]] std::uint64_t value() const noexcept { return h_; }
  [[nodiscard]] std::uint64_t byte_count() const noexcept { return bytes_; }

 private:
  void le(std::uint64_t v, int n) noexcept {
    for (int i = 0; i < n; ++i) byte(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFFu));
  }
  std::uint64_t h_ = kOffsetBasis;
  std::uint64_t bytes_ = 0;
};

struct SectionDigest {
  std::string name;
  std::uint64_t hash = 0;
  std::uint64_t bytes = 0;
};

// Digest do mundo inteiro: uma seção por subsistema (clima, solo, hidrologia,
// fauna, cidadãos, RNG, tick...). Se o hash total divergir entre ARM64 e
// x86-64, a primeira seção diferente aponta o subsistema culpado.
class WorldDigest {
 public:
  // Abre uma seção. O Hasher devolvido vale até o próximo begin()/end()/total().
  Hasher& begin(std::string_view name) {
    close();
    open_name_.assign(name);
    cur_ = Hasher{};
    open_ = true;
    return cur_;
  }
  void end() { close(); }

  // Atalho: uma seção a partir de um buffer pronto (ex.: checkpoint TLV).
  void add_buffer(std::string_view name, const void* data, std::size_t n) {
    Hasher& h = begin(name);
    h.bytes(data, n);
    close();
  }

  [[nodiscard]] const std::vector<SectionDigest>& sections() {
    close();
    return sections_;
  }

  // Hash total = FNV sobre (nome, hash, bytes) de cada seção, em ordem.
  [[nodiscard]] std::uint64_t total() {
    close();
    Hasher t;
    for (const auto& s : sections_) {
      t.str(s.name);
      t.u64(s.hash);
      t.u64(s.bytes);
    }
    return t.value();
  }

  // Texto estável, uma linha por seção, para diff entre plataformas.
  [[nodiscard]] std::string report() {
    close();
    std::string r;
    for (const auto& s : sections_) {
      r += s.name;
      r += ' ';
      r += to_hex(s.hash);
      r += ' ';
      r += std::to_string(s.bytes);
      r += '\n';
    }
    r += "TOTAL ";
    r += to_hex(total());
    r += '\n';
    return r;
  }

  // Nome da primeira seção que difere ("" se idênticos; "<tamanho>" se o
  // número de seções difere).
  [[nodiscard]] static std::string first_divergence(WorldDigest& a, WorldDigest& b) {
    const auto& sa = a.sections();
    const auto& sb = b.sections();
    const std::size_t n = sa.size() < sb.size() ? sa.size() : sb.size();
    for (std::size_t i = 0; i < n; ++i) {
      if (sa[i].name != sb[i].name || sa[i].hash != sb[i].hash || sa[i].bytes != sb[i].bytes)
        return sa[i].name;
    }
    return sa.size() == sb.size() ? std::string() : std::string("<tamanho>");
  }

 private:
  void close() {
    if (!open_) return;
    sections_.push_back({open_name_, cur_.value(), cur_.byte_count()});
    open_ = false;
  }
  std::vector<SectionDigest> sections_;
  std::string open_name_;
  Hasher cur_;
  bool open_ = false;
};

}  // namespace girassol::det
