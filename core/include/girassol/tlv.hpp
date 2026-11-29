// Projeto Girassol v3.1.0 — tlv.hpp (Lote 3)
// Serialização binária determinística TLV + CRC32, complementar ao SQLite WAL.
//
// Formato (tudo little-endian, independente de ABI/struct padding):
//   arquivo  := "GIRA" u16 versão  registro*  registroFinal
//   registro := u16 tag  u32 len  byte[len]  u32 crc32(tag‖len‖payload)
//   final    := tag 0xFFFF, len 4, payload = u32 crc32(de todos os bytes anteriores), crc do registro
// Teorema T19 (DOCS_LOTE3): todo erro de 1 bit e toda rajada de até 32 bits dentro de um registro é
// detectada; leitura nunca acessa fora do buffer (limites verificados antes de cada leitura).
#pragma once
#include "girassol/world.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace girassol::tlv {

using Bytes = std::vector<std::uint8_t>;

/// CRC-32 IEEE 802.3 (polinômio refletido 0xEDB88320, init/xorout 0xFFFFFFFF). crc32("123456789") = 0xCBF43926.
[[nodiscard]] std::uint32_t crc32(const std::uint8_t* data, std::size_t n, std::uint32_t prev = 0) noexcept;
[[nodiscard]] inline std::uint32_t crc32(const Bytes& b) noexcept { return crc32(b.data(), b.size()); }

inline constexpr std::uint16_t kVersion = 1;
inline constexpr std::uint16_t kTagEnd = 0xFFFF;
// Tags de registro do checkpoint do mundo.
enum Tag : std::uint16_t {
    TagMeta = 1, TagCells = 2, TagCitizens = 3, TagStructures = 4, TagResistance = 5, TagClimate = 6,
    TagDaily = 7,           // escala estelar + buffers do dia (conversas, caças, registros, percepção)
    TagCognitionFirst = 0x200, TagCognitionLast = 0x205,   // CognitionSystem (Lema L9 completo)
    TagOmegaFirst = 0x100   // 0x100..0x1FF reservado ao GiraV10OmegaEngine
};

/// Escritor de payload (primitivas LE).
class Writer {
public:
    void u8(std::uint8_t v) { b_.push_back(v); }
    void u16(std::uint16_t v) { for (int i = 0; i < 2; ++i) b_.push_back(static_cast<std::uint8_t>(v >> (8 * i))); }
    void u32(std::uint32_t v) { for (int i = 0; i < 4; ++i) b_.push_back(static_cast<std::uint8_t>(v >> (8 * i))); }
    void u64(std::uint64_t v) { for (int i = 0; i < 8; ++i) b_.push_back(static_cast<std::uint8_t>(v >> (8 * i))); }
    void i64(std::int64_t v) { u64(static_cast<std::uint64_t>(v)); }
    void f64(double v);
    void f32(float v);
    void str(const std::string& s);
    [[nodiscard]] const Bytes& bytes() const noexcept { return b_; }
    Bytes take() { return std::move(b_); }
private:
    Bytes b_;
};

/// Leitor com verificação de limites: qualquer leitura além do fim marca falha e devolve 0.
class Reader {
public:
    Reader(const std::uint8_t* p, std::size_t n) noexcept : p_(p), n_(n) {}
    std::uint8_t u8() noexcept;
    std::uint16_t u16() noexcept;
    std::uint32_t u32() noexcept;
    std::uint64_t u64() noexcept;
    std::int64_t i64() noexcept { return static_cast<std::int64_t>(u64()); }
    double f64() noexcept;
    float f32() noexcept;
    std::string str(std::size_t maxLen = 4096);
    [[nodiscard]] bool ok() const noexcept { return ok_; }
    [[nodiscard]] bool atEnd() const noexcept { return pos_ == n_; }
    [[nodiscard]] std::size_t remaining() const noexcept { return n_ - pos_; }
private:
    bool need(std::size_t k) noexcept { if (!ok_ || k > n_ - pos_) { ok_ = false; return false; } return true; }
    const std::uint8_t* p_; std::size_t n_; std::size_t pos_ = 0; bool ok_ = true;
};

struct Record { std::uint16_t tag = 0; Bytes payload; };

/// Monta um arquivo completo a partir de registros (ordem preservada).
[[nodiscard]] Bytes encodeFile(const std::vector<Record>& records);
/// Decodifica e valida: magic, versão, CRC de cada registro, CRC global e registro final.
/// Em qualquer falha devolve nullopt e descreve o motivo em *err.
[[nodiscard]] std::optional<std::vector<Record>> decodeFile(const Bytes& file, std::string* err);

/// Registros do estado do mundo (células, cidadãos, estruturas, resistência, globais climáticas, RNG).
[[nodiscard]] std::vector<Record> worldRecords(const World& w);
/// Aplica registros num World construído com a MESMA configuração (seed, gridSide). Retorna false
/// (sem alterar o mundo) se a geometria não bater ou algum registro estiver truncado.
bool applyWorldRecords(World& w, const std::vector<Record>& recs, std::string* err);

bool writeFileAtomic(const std::string& path, const Bytes& data, std::string* err);
[[nodiscard]] std::optional<Bytes> readFile(const std::string& path, std::string* err);

} // namespace girassol::tlv
