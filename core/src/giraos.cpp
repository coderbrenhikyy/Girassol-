// Projeto Girassol v3.1.0 — GiraOS core implementation (Lote 4).
#include "girassol/giraos.hpp"

#include <sqlite3.h>
#include <zlib.h>

#include <algorithm>
#include <atomic>
#include <array>
#include <cerrno>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>
#include <unistd.h>

namespace girassol::os {
namespace {

std::atomic<std::uint64_t> gVfsTempSequence{1U};

[[nodiscard]] std::string permissionKey(const std::string& path) {
    static constexpr char hex[] = "0123456789abcdef";
    std::string key;
    key.reserve(path.size() * 2U);
    for (const char raw : path) {
        const auto ch = static_cast<unsigned char>(raw);
        key.push_back(hex[ch >> 4U]);
        key.push_back(hex[ch & 0x0fU]);
    }
    return key.empty() ? std::string("root") : key;
}

[[nodiscard]] std::string trim(const std::string& value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1U);
}

[[nodiscard]] std::vector<std::string> lex(const std::string& input) {
    std::vector<std::string> tokens;
    std::string current;
    char quote = '\0';
    bool escaped = false;
    for (const char c : input) {
        if (escaped) { current.push_back(c); escaped = false; continue; }
        if (c == '\\' && quote != '\'') { escaped = true; continue; }
        if (quote != '\0') {
            if (c == quote) quote = '\0';
            else current.push_back(c);
            continue;
        }
        if (c == '"' || c == '\'') { quote = c; continue; }
        if (c == '|' || c == '<' || c == '>') {
            if (!current.empty()) { tokens.push_back(current); current.clear(); }
            if (c == '>' && !tokens.empty() && tokens.back() == ">") tokens.back() = ">>";
            else tokens.emplace_back(1, c);
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c)) != 0) {
            if (!current.empty()) { tokens.push_back(current); current.clear(); }
        } else current.push_back(c);
    }
    if (escaped) current.push_back('\\');
    if (quote != '\0') throw std::runtime_error("aspas nao terminadas");
    if (!current.empty()) tokens.push_back(current);
    return tokens;
}

[[nodiscard]] std::string join(const std::vector<std::string>& values, std::size_t from) {
    std::string out;
    for (std::size_t i = from; i < values.size(); ++i) {
        if (!out.empty()) out.push_back(' ');
        out += values[i];
    }
    return out;
}

[[nodiscard]] std::uint16_t u16(const std::vector<std::uint8_t>& b, std::size_t p) {
    if (p + 2U > b.size()) throw std::runtime_error("ZIP truncado");
    return static_cast<std::uint16_t>(static_cast<unsigned>(b[p]) |
        (static_cast<unsigned>(b[p + 1U]) << 8U));
}
[[nodiscard]] std::uint32_t u32(const std::vector<std::uint8_t>& b, std::size_t p) {
    if (p + 4U > b.size()) throw std::runtime_error("ZIP truncado");
    return static_cast<std::uint32_t>(static_cast<std::uint32_t>(b[p]) |
        (static_cast<std::uint32_t>(b[p + 1U]) << 8U) |
        (static_cast<std::uint32_t>(b[p + 2U]) << 16U) |
        (static_cast<std::uint32_t>(b[p + 3U]) << 24U));
}

struct ZipEntry {
    std::string name;
    std::uint16_t flags = 0;
    std::uint16_t method = 0;
    std::uint32_t crc = 0;
    std::uint32_t compressed = 0;
    std::uint32_t uncompressed = 0;
    std::uint32_t localOffset = 0;
    bool directory = false;
};

[[nodiscard]] std::string safeZipName(const std::string& raw) {
    if (raw.empty() || raw.front() == '/' || raw.front() == '\\' ||
        raw.find('\\') != std::string::npos || raw.find(':') != std::string::npos ||
        raw.find('\0') != std::string::npos) throw std::runtime_error("caminho ZIP absoluto ou invalido");
    std::stringstream stream(raw);
    std::string part;
    std::string normalized;
    while (std::getline(stream, part, '/')) {
        if (part.empty() && normalized.empty()) continue;
        if (part.empty() || part == "." || part == "..") throw std::runtime_error("path traversal no ZIP");
        if (!normalized.empty()) normalized.push_back('/');
        normalized += part;
    }
    if (normalized.empty()) throw std::runtime_error("entrada ZIP sem nome");
    return normalized;
}

[[nodiscard]] std::vector<std::uint8_t> inflateRaw(const std::uint8_t* data, std::size_t compressed,
                                                   std::size_t uncompressed) {
    if (compressed > std::numeric_limits<uInt>::max() || uncompressed > std::numeric_limits<uInt>::max())
        throw std::runtime_error("entrada ZIP grande demais para o decoder");
    std::vector<std::uint8_t> out(uncompressed);
    z_stream stream{};
    stream.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(data));
    stream.avail_in = static_cast<uInt>(compressed);
    stream.next_out = reinterpret_cast<Bytef*>(out.data());
    stream.avail_out = static_cast<uInt>(out.size());
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) throw std::runtime_error("falha ao iniciar inflate");
    const int rc = inflate(&stream, Z_FINISH);
    const auto produced = stream.total_out;
    inflateEnd(&stream);
    if (rc != Z_STREAM_END || produced != uncompressed) throw std::runtime_error("deflate ZIP invalido");
    return out;
}

[[nodiscard]] std::vector<std::uint8_t> extractZipEntry(const std::vector<std::uint8_t>& zip, const ZipEntry& e, std::size_t centralOffset) {
    const std::size_t p = e.localOffset;
    if (p > zip.size() || p + 30U > zip.size() || u32(zip, p) != 0x04034b50U)
        throw std::runtime_error("cabecalho local ZIP invalido");
    const std::uint16_t localFlags = u16(zip, p + 6U);
    const std::uint16_t localMethod = u16(zip, p + 8U);
    const std::size_t nameLength = u16(zip, p + 26U);
    const std::size_t extraLength = u16(zip, p + 28U);
    if (localFlags != e.flags || localMethod != e.method) throw std::runtime_error("cabecalho local diverge do central directory");
    if (p + 30U + nameLength > zip.size()) throw std::runtime_error("nome local ZIP truncado");
    const std::string localName(reinterpret_cast<const char*>(zip.data() + p + 30U), nameLength);
    const std::string expectedName = e.directory ? e.name + "/" : e.name;
    if (localName != expectedName) throw std::runtime_error("nome local ZIP diverge do manifesto central");
    const std::size_t dataOffset = p + 30U + nameLength + extraLength;
    if (dataOffset > centralOffset || e.compressed > centralOffset - dataOffset)
        throw std::runtime_error("dados ZIP fora dos limites ou sobrepostos ao diretório central");
    std::vector<std::uint8_t> payload;
    if (e.method == 0U) {
        if (e.compressed != e.uncompressed) throw std::runtime_error("tamanho STORE ZIP inconsistente");
        payload.assign(zip.begin() + static_cast<std::ptrdiff_t>(dataOffset),
                       zip.begin() + static_cast<std::ptrdiff_t>(dataOffset + e.compressed));
    } else if (e.method == 8U) {
        payload = inflateRaw(zip.data() + dataOffset, e.compressed, e.uncompressed);
    } else throw std::runtime_error("metodo de compressao ZIP nao suportado");
    if (UniversalFileCodec::crc32(payload.data(), payload.size()) != e.crc)
        throw std::runtime_error("CRC32 ZIP divergente em " + e.name);
    return payload;
}

[[nodiscard]] bool isKeyword(const std::string& s, IdeLanguage language) {
    static const std::set<std::string> cpp{"alignas","auto","bool","break","case","catch","char","class","const","constexpr","continue","double","else","enum","false","for","if","int","long","namespace","new","nullptr","private","public","return","short","signed","sizeof","static","struct","switch","template","this","throw","true","try","using","virtual","void","while"};
    static const std::set<std::string> py{"and","as","assert","async","await","break","class","def","elif","else","except","False","finally","for","from","global","if","import","in","is","lambda","None","not","or","pass","raise","return","True","try","while","with","yield"};
    static const std::set<std::string> kt{"as","class","data","else","false","fun","if","import","in","interface","is","null","object","package","private","public","return","sealed","suspend","this","true","val","var","when"};
    if (language == IdeLanguage::Python) return py.count(s) != 0U;
    if (language == IdeLanguage::KotlinAndroid) return kt.count(s) != 0U;
    if (language == IdeLanguage::Cpp20) return cpp.count(s) != 0U;
    return false;
}

} // namespace

MappedRegion::~MappedRegion() {
    if (mapping_ && mapping_ != MAP_FAILED) munmap(mapping_, mappingSize_);
}
MappedRegion::MappedRegion(MappedRegion&& other) noexcept
    : mapping_(other.mapping_), mappingSize_(other.mappingSize_), data_(other.data_), size_(other.size_) {
    other.mapping_ = nullptr; other.mappingSize_ = 0; other.data_ = nullptr; other.size_ = 0;
}
MappedRegion& MappedRegion::operator=(MappedRegion&& other) noexcept {
    if (this == &other) return *this;
    if (mapping_ && mapping_ != MAP_FAILED) munmap(mapping_, mappingSize_);
    mapping_ = other.mapping_; mappingSize_ = other.mappingSize_; data_ = other.data_; size_ = other.size_;
    other.mapping_ = nullptr; other.mappingSize_ = 0; other.data_ = nullptr; other.size_ = 0;
    return *this;
}

GirassolVFS::GirassolVFS(std::filesystem::path root) {
    std::filesystem::create_directories(root);
    root_ = std::filesystem::canonical(std::move(root));
    if (!std::filesystem::is_directory(root_)) throw std::runtime_error("raiz VFS nao e diretorio");
    std::filesystem::create_directories(root_ / "apps");
    std::filesystem::create_directories(root_ / "workspace");
    std::filesystem::create_directories(root_ / "docs");
    std::filesystem::create_directories(root_ / "inbox");
    const auto metadataRoot = root_ / ".vfsmeta";
    std::error_code metadataError;
    const auto metadataStatus = std::filesystem::symlink_status(metadataRoot, metadataError);
    if (!metadataError && std::filesystem::is_symlink(metadataStatus))
        throw std::runtime_error("diretorio interno de metadados e symlink");
    std::filesystem::create_directories(metadataRoot / "permissions");
    const auto permissionStatus = std::filesystem::symlink_status(metadataRoot / "permissions", metadataError);
    if (metadataError || std::filesystem::is_symlink(permissionStatus))
        throw std::runtime_error("diretorio de permissoes VFS invalido");
    const auto welcome = root_ / "docs" / "Inicio.md";
    if (!std::filesystem::exists(welcome)) {
        std::ofstream file(welcome, std::ios::binary);
        file << "# Bem-vindo ao GiraOS\n\nAmbiente local e offline-first do Girassol.\n\nUse help no terminal para consultar os comandos virtuais.\n";
    }
}

std::string GirassolVFS::normalize(const std::string& path) const {
    if (path.size() > 4096U || path.find('\0') != std::string::npos || path.find('\\') != std::string::npos)
        throw std::runtime_error("caminho VFS invalido ou excessivamente longo");
    std::filesystem::path p(path);
    if (p.is_absolute()) p = p.relative_path();
    std::string out;
    for (const auto& component : p) {
        const std::string part = component.string();
        if (part.empty() || part == ".") continue;
        if (part == "..") throw std::runtime_error("path traversal bloqueado");
        if (part == ".vfsmeta") throw std::runtime_error("namespace interno do VFS e reservado");
        if (!out.empty()) out.push_back('/');
        out += part;
    }
    return out;
}

std::filesystem::path GirassolVFS::resolve(const std::string& path) const {
    const std::string rel = normalize(path);
    std::filesystem::path candidate = root_;
    std::stringstream stream(rel);
    std::string part;
    while (std::getline(stream, part, '/')) {
        if (part.empty()) continue;
        candidate /= part;
        std::error_code ec;
        const auto status = std::filesystem::symlink_status(candidate, ec);
        if (!ec && std::filesystem::is_symlink(status)) throw std::runtime_error("symlink proibido no VFS");
    }
    const auto relative = candidate.lexically_relative(root_);
    if (relative.empty() && candidate != root_) throw std::runtime_error("caminho fora do sandbox");
    for (const auto& component : relative) if (component == "..") throw std::runtime_error("caminho fora do sandbox");
    return candidate;
}

void GirassolVFS::require(const std::string& path, FsPermission permission) const {
    if (hasPermission(permissions(path), permission)) return;
    throw std::runtime_error("permissao VFS negada: " + path);
}
FsPermission GirassolVFS::permissions(const std::string& path) const {
    const std::string rel = normalize(path);
    std::lock_guard lock(mutex_);
    std::string current = rel;
    for (;;) {
        const auto cached = permissions_.find(current);
        if (cached != permissions_.end()) return cached->second;
        if (!current.empty()) {
            const auto marker = root_ / ".vfsmeta" / "permissions" / (permissionKey(current) + ".perm");
            const int fd = ::open(marker.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
            if (fd >= 0) {
                std::uint8_t bits = 0xffU;
                const ssize_t count = ::read(fd, &bits, 1U);
                ::close(fd);
                if (count == 1 && (bits & 0xf8U) == 0U) {
                    const auto loaded = static_cast<FsPermission>(bits);
                    permissions_.emplace(current, loaded);
                    return loaded;
                }
                return FsPermission::None;
            }
            if (errno != ENOENT) return FsPermission::None;
        }
        const auto slash = current.find_last_of('/');
        if (slash == std::string::npos) break;
        current.resize(slash);
    }
    return FsPermission::Read | FsPermission::Write;
}
void GirassolVFS::setPermissions(const std::string& path, FsPermission value) {
    const std::string rel = normalize(path);
    if (rel.empty()) throw std::runtime_error("permissoes globais da raiz nao podem ser alteradas");
    (void)resolve(path);
    const auto markerDir = root_ / ".vfsmeta" / "permissions";
    std::filesystem::create_directories(markerDir);
    const auto marker = markerDir / (permissionKey(rel) + ".perm");
    const auto temp = marker.string() + ".tmp-" + std::to_string(static_cast<long long>(getpid())) + "-" +
                      std::to_string(gVfsTempSequence.fetch_add(1U, std::memory_order_relaxed));
    const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) throw std::runtime_error("nao foi possivel gravar metadado de permissao VFS");
    const std::uint8_t bits = static_cast<std::uint8_t>(value);
    const ssize_t written = ::write(fd, &bits, 1U);
    const int syncResult = written == 1 ? ::fsync(fd) : -1;
    const int closeResult = ::close(fd);
    if (written != 1 || syncResult != 0 || closeResult != 0) {
        ::unlink(temp.c_str());
        throw std::runtime_error("falha ao persistir permissao VFS");
    }
    std::error_code ec;
    std::filesystem::rename(temp, marker, ec);
    if (ec) {
        ::unlink(temp.c_str());
        throw std::runtime_error("falha ao confirmar permissao VFS: " + ec.message());
    }
    std::lock_guard lock(mutex_);
    permissions_[rel] = value;
}
bool GirassolVFS::exists(const std::string& path) const { return std::filesystem::exists(resolve(path)); }
void GirassolVFS::createDirectories(const std::string& path) {
    const std::string rel = normalize(path);
    const auto parent = std::filesystem::path(rel).parent_path().generic_string();
    require(parent, FsPermission::Write);
    const auto target = resolve(path);
    std::filesystem::create_directories(target);
    (void)resolve(path);
}
void GirassolVFS::write(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    require(path, FsPermission::Write);
    const auto target = resolve(path);
    const std::string parentRel = std::filesystem::path(normalize(path)).parent_path().generic_string();
    require(parentRel, FsPermission::Write);
    std::filesystem::create_directories(target.parent_path());
    (void)resolve(path);
    const auto sequence = gVfsTempSequence.fetch_add(1U, std::memory_order_relaxed);
    const auto temp = target.string() + ".tmp-" + std::to_string(static_cast<long long>(getpid())) + "-" + std::to_string(sequence);
    int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) throw std::runtime_error("nao foi possivel criar temporario VFS: " + std::string(std::strerror(errno)));
    bool committed = false;
    try {
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            const auto remaining = bytes.size() - offset;
            const auto chunk = std::min<std::size_t>(remaining, static_cast<std::size_t>(std::numeric_limits<ssize_t>::max()));
            const ssize_t written = ::write(fd, bytes.data() + offset, chunk);
            if (written < 0) {
                if (errno == EINTR) continue;
                throw std::runtime_error("falha ao gravar temporario VFS: " + std::string(std::strerror(errno)));
            }
            if (written == 0) throw std::runtime_error("gravacao VFS sem progresso");
            offset += static_cast<std::size_t>(written);
        }
        if (::fsync(fd) != 0) throw std::runtime_error("fsync VFS falhou: " + std::string(std::strerror(errno)));
        const int closeResult = ::close(fd);
        fd = -1;
        if (closeResult != 0) throw std::runtime_error("close VFS falhou: " + std::string(std::strerror(errno)));
        std::error_code ec;
        std::filesystem::rename(temp, target, ec);
        if (ec) throw std::runtime_error("falha no commit atomico VFS: " + ec.message());
        committed = true;
    } catch (...) {
        if (fd >= 0) ::close(fd);
        ::unlink(temp.c_str());
        throw;
    }
    if (!committed) ::unlink(temp.c_str());
}
void GirassolVFS::writeText(const std::string& path, const std::string& text) {
    write(path, std::vector<std::uint8_t>(text.begin(), text.end()));
}
std::vector<std::uint8_t> GirassolVFS::read(const std::string& path) const {
    require(path, FsPermission::Read);
    const auto target = resolve(path);
    std::ifstream in(target, std::ios::binary);
    if (!in) throw std::runtime_error("arquivo VFS nao encontrado: " + path);
    in.seekg(0, std::ios::end);
    const auto end = in.tellg();
    if (end < 0) throw std::runtime_error("falha ao medir arquivo VFS");
    const auto size = static_cast<std::size_t>(end);
    std::vector<std::uint8_t> out(size);
    in.seekg(0, std::ios::beg);
    if (!out.empty()) in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (!in && !out.empty()) throw std::runtime_error("falha ao ler arquivo VFS");
    return out;
}
std::string GirassolVFS::readText(const std::string& path) const {
    const auto bytes = read(path);
    return std::string(bytes.begin(), bytes.end());
}
std::vector<std::string> GirassolVFS::list(const std::string& path) const {
    require(path, FsPermission::Read);
    const auto dir = resolve(path);
    if (!std::filesystem::is_directory(dir)) throw std::runtime_error("nao e diretorio VFS");
    std::vector<std::string> out;
    for (const auto& item : std::filesystem::directory_iterator(dir)) {
        if (item.path().filename() == ".vfsmeta" || item.is_symlink()) continue;
        out.push_back(item.path().filename().string());
    }
    std::sort(out.begin(), out.end());
    return out;
}
void GirassolVFS::remove(const std::string& path) {
    const auto rel = normalize(path);
    if (rel.empty()) throw std::runtime_error("nao e permitido remover a raiz VFS");
    require(path, FsPermission::Write);
    const auto target = resolve(path);
    std::filesystem::remove_all(target);
}
void GirassolVFS::rename(const std::string& from, const std::string& to) {
    require(from, FsPermission::Write);
    require(to, FsPermission::Write);
    const auto src = resolve(from);
    const auto dst = resolve(to);
    std::filesystem::create_directories(dst.parent_path());
    if (std::filesystem::exists(dst)) throw std::runtime_error("destino VFS ja existe");
    std::filesystem::rename(src, dst);
}
MappedRegion GirassolVFS::mapRead(const std::string& path, std::uint64_t offset, std::size_t windowBytes) const {
    require(path, FsPermission::Read);
    if (windowBytes == 0U || windowBytes > 64U * 1024U * 1024U) throw std::runtime_error("janela mmap fora do limite (1..64 MiB)");
    const auto target = resolve(path);
    const int fd = open(target.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) throw std::runtime_error("open mmap falhou: " + std::string(std::strerror(errno)));
    struct stat st{};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || offset >= static_cast<std::uint64_t>(st.st_size)) {
        close(fd); throw std::runtime_error("offset mmap fora do arquivo");
    }
    const long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) { close(fd); throw std::runtime_error("tamanho de pagina desconhecido"); }
    const auto pageSize = static_cast<std::uint64_t>(page);
    const auto aligned = (offset / pageSize) * pageSize;
    const auto delta = static_cast<std::size_t>(offset - aligned);
    const auto available = static_cast<std::uint64_t>(st.st_size) - offset;
    const auto visible = std::min<std::uint64_t>(available, static_cast<std::uint64_t>(windowBytes));
    const auto mapBytes64 = static_cast<std::uint64_t>(delta) + visible;
    if (mapBytes64 > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        close(fd); throw std::runtime_error("mapeamento mmap excede size_t");
    }
    void* mapping = mmap(nullptr, static_cast<std::size_t>(mapBytes64), PROT_READ, MAP_PRIVATE, fd, static_cast<off_t>(aligned));
    const int savedErrno = errno;
    close(fd);
    if (mapping == MAP_FAILED) throw std::runtime_error("mmap falhou: " + std::string(std::strerror(savedErrno)));
    MappedRegion out;
    out.mapping_ = mapping;
    out.mappingSize_ = static_cast<std::size_t>(mapBytes64);
    out.data_ = static_cast<const std::uint8_t*>(mapping) + delta;
    out.size_ = static_cast<std::size_t>(visible);
    return out;
}
std::string GirassolVFS::snapshot(const std::string& snapshotId) {
    if (snapshotId.empty() || snapshotId.size() > 64U ||
        !std::all_of(snapshotId.begin(), snapshotId.end(), [](unsigned char c) { return std::isalnum(c) != 0 || c == '-' || c == '_'; }))
        throw std::runtime_error("id de snapshot invalido");
    const std::string stagingRel = ".snapshots/.tmp-" + snapshotId;
    const std::string finalRel = ".snapshots/" + snapshotId;
    if (exists(finalRel)) throw std::runtime_error("snapshot ja existe");
    createDirectories(stagingRel);
    try {
        const auto src = root_;
        const auto dst = resolve(stagingRel);
        std::size_t count = 0;
        for (const auto& item : std::filesystem::recursive_directory_iterator(src)) {
            if (item.is_symlink()) throw std::runtime_error("snapshot abortado: symlink detectado");
            const auto rel = std::filesystem::relative(item.path(), src);
            if (*rel.begin() == ".snapshots") continue;
            const auto target = dst / rel;
            if (item.is_directory()) std::filesystem::create_directories(target);
            else if (item.is_regular_file()) {
                if (++count > 10000U) throw std::runtime_error("snapshot excedeu 10000 arquivos");
                std::filesystem::create_directories(target.parent_path());
                std::filesystem::copy_file(item.path(), target, std::filesystem::copy_options::overwrite_existing);
            }
        }
        rename(stagingRel, finalRel);
        return snapshotId;
    } catch (...) {
        try { remove(stagingRel); } catch (...) {}
        throw;
    }
}
sqlite3* GirassolVFS::openSqliteWal(const std::string& path) const {
    require(path, FsPermission::Write);
    const auto target = resolve(path);
    std::filesystem::create_directories(target.parent_path());
    (void)resolve(path);
    sqlite3* db = nullptr;
    const int rc = sqlite3_open_v2(target.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
    if (rc != SQLITE_OK) {
        const std::string message = db ? sqlite3_errmsg(db) : "sem conexao";
        if (db) sqlite3_close(db);
        throw std::runtime_error("SQLite VFS: " + message);
    }
    char* error = nullptr;
    const int pragmaRc = sqlite3_exec(db,
        "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA foreign_keys=ON; PRAGMA trusted_schema=OFF;",
        nullptr, nullptr, &error);
    if (pragmaRc != SQLITE_OK) {
        const std::string message = error ? error : sqlite3_errmsg(db);
        sqlite3_free(error); sqlite3_close(db);
        throw std::runtime_error("SQLite WAL: " + message);
    }
    sqlite3_limit(db, SQLITE_LIMIT_LENGTH, 64 * 1024 * 1024);
    return db;
}
std::uint64_t GirassolVFS::bytesUsed() const {
    std::uint64_t total = 0;
    for (const auto& item : std::filesystem::recursive_directory_iterator(root_)) {
        if (item.is_symlink()) continue;
        if (item.is_regular_file()) {
            const auto size = item.file_size();
            if (size > std::numeric_limits<std::uint64_t>::max() - total) return std::numeric_limits<std::uint64_t>::max();
            total += size;
        }
    }
    return total;
}

GirassolShell::GirassolShell(GirassolVFS& vfs, std::uint64_t budget) : vfs_(vfs), memoryBudgetBytes_(budget) {
    if (memoryBudgetBytes_ == 0U) {
        struct sysinfo info{};
        if (::sysinfo(&info) == 0) {
            const auto total = static_cast<std::uint64_t>(info.totalram);
            const auto unit = static_cast<std::uint64_t>(info.mem_unit);
            if (unit != 0U && total <= std::numeric_limits<std::uint64_t>::max() / unit)
                memoryBudgetBytes_ = total * unit;
        }
    }
}
std::string GirassolShell::runCommand(const std::vector<std::string>& args, const std::string& input) {
    if (args.empty()) return {};
    const auto pathArg = [&](std::size_t i) {
        if (i >= args.size()) throw std::runtime_error("argumento de caminho ausente");
        if (!args[i].empty() && args[i].front() == '/') return args[i];
        return cwd_ == "/" ? "/" + args[i] : cwd_ + "/" + args[i];
    };
    const std::string& cmd = args[0];
    if (cmd == "help") return "help pwd ls cd cat echo write mkdir rm stat ps mem diag snapshot grep wc sort stdin\n";
    if (cmd == "pwd") return cwd_ + "\n";
    if (cmd == "echo") return join(args, 1U) + "\n";
    if (cmd == "cd") {
        const std::string target = args.size() > 1U ? args[1] : "/";
        if (target.empty()) throw std::runtime_error("diretorio vazio");
        const std::string candidate = target.front() == '/' ? target : (cwd_ == "/" ? "/" + target : cwd_ + "/" + target);
        if (!vfs_.exists(candidate)) throw std::runtime_error("diretorio nao existe");
        (void)vfs_.list(candidate);
        cwd_ = candidate;
        return {};
    }
    if (cmd == "ls") {
        const auto names = vfs_.list(args.size() > 1U ? pathArg(1U) : cwd_);
        std::string out;
        for (const auto& name : names) out += name + "\n";
        return out;
    }
    if (cmd == "cat") return vfs_.readText(pathArg(1U));
    if (cmd == "write") {
        if (args.size() < 3U) throw std::runtime_error("uso: write CAMINHO TEXTO");
        vfs_.writeText(pathArg(1U), join(args, 2U));
        return "gravado\n";
    }
    if (cmd == "mkdir") { vfs_.createDirectories(pathArg(1U)); return "diretorio criado\n"; }
    if (cmd == "rm") { vfs_.remove(pathArg(1U)); return "removido\n"; }
    if (cmd == "stat") {
        const auto p = pathArg(1U);
        if (!vfs_.exists(p)) throw std::runtime_error("nao encontrado");
        const auto fsPath = vfs_.root() / std::filesystem::path(p).relative_path();
        return std::filesystem::is_directory(fsPath) ? "diretorio\n" : "arquivo\n";
    }
    if (cmd == "ps") return "PID  PROCESSO\n1    girassol-vfs\n2    gira-shell\n3    gira-ide\n4    trigger-watch\n";
    if (cmd == "mem") {
        std::ostringstream out;
        out << "VFS=" << vfs_.bytesUsed() << " bytes; budget=" << memoryBudgetBytes_ << " bytes\n";
        return out.str();
    }
    if (cmd == "diag") return "GiraOS: sandbox=OK; offline=OK; shell=deterministico; sqlite=WAL-capable\n";
    if (cmd == "snapshot") {
        const std::string id = args.size() > 1U ? args[1] : "manual";
        return "snapshot " + vfs_.snapshot(id) + "\n";
    }
    if (cmd == "grep") {
        if (args.size() < 2U) throw std::runtime_error("uso: grep TEXTO");
        std::istringstream stream(input);
        std::string line, out;
        while (std::getline(stream, line)) if (line.find(args[1]) != std::string::npos) out += line + "\n";
        return out;
    }
    if (cmd == "wc") {
        const std::size_t lines = static_cast<std::size_t>(std::count(input.begin(), input.end(), '\n')) +
                                  (!input.empty() && input.back() != '\n' ? 1U : 0U);
        std::istringstream wordStream(input);
        const std::size_t words = static_cast<std::size_t>(std::distance(std::istream_iterator<std::string>(wordStream),
                                                                          std::istream_iterator<std::string>()));
        std::ostringstream out;
        out << lines << " " << words << " " << input.size() << "\n";
        return out.str();
    }
    if (cmd == "sort") {
        std::istringstream stream(input);
        std::vector<std::string> lines;
        std::string line;
        while (std::getline(stream, line)) lines.push_back(line);
        std::stable_sort(lines.begin(), lines.end());
        std::string out;
        for (const auto& item : lines) out += item + "\n";
        return out;
    }
    if (cmd == "stdin") return input;
    throw std::runtime_error("comando virtual desconhecido: " + cmd);
}
std::string GirassolShell::execute(const std::string& command) {
    try {
        const auto tokens = lex(command);
        if (tokens.empty()) return {};
        std::vector<std::vector<std::string>> stages(1);
        std::string inputPath, outputPath;
        bool append = false;
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            if (tokens[i] == "|") {
                if (stages.back().empty()) throw std::runtime_error("pipeline vazio");
                stages.emplace_back();
            } else if (tokens[i] == "<" || tokens[i] == ">" || tokens[i] == ">>") {
                if (i + 1U >= tokens.size()) throw std::runtime_error("redirecionamento sem caminho");
                const std::string op = tokens[i++];
                if (op == "<") inputPath = tokens[i];
                else { outputPath = tokens[i]; append = op == ">>"; }
            } else stages.back().push_back(tokens[i]);
        }
        std::string in;
        if (!inputPath.empty()) in = vfs_.readText(inputPath.front() == '/' ? inputPath : cwd_ + "/" + inputPath);
        std::string out;
        for (const auto& stage : stages) {
            if (stage.empty()) throw std::runtime_error("comando vazio no pipeline");
            out = runCommand(stage, in);
            in = out;
        }
        if (!outputPath.empty()) {
            const std::string target = outputPath.front() == '/' ? outputPath : cwd_ + "/" + outputPath;
            if (append && vfs_.exists(target)) out = vfs_.readText(target) + out;
            vfs_.writeText(target, out);
            return "redirecionado\n";
        }
        return out;
    } catch (const std::exception& e) { return std::string("erro: ") + e.what() + "\n"; }
}

GiraIdeSuite::GiraIdeSuite(GirassolVFS& vfs) : vfs_(vfs) {}
void GiraIdeSuite::open(const std::string& path, IdeLanguage language) {
    path_ = path; language_ = language; buffer_ = vfs_.exists(path) ? vfs_.readText(path) : std::string();
    cursor_ = 0; mode_ = IdeMode::Normal;
}
void GiraIdeSuite::insertText(const std::string& text) {
    if (mode_ != IdeMode::Insert) throw std::runtime_error("buffer editavel apenas no modo INSERT");
    buffer_.insert(cursor_, text); cursor_ += text.size();
}
void GiraIdeSuite::feed(const std::string& keys) {
    for (const char key : keys) {
        if (static_cast<unsigned char>(key) == 27U) { mode_ = IdeMode::Normal; continue; }
        if (mode_ == IdeMode::Insert) {
            if (key == '\b' || key == 127) {
                if (cursor_ > 0U) { buffer_.erase(cursor_ - 1U, 1U); --cursor_; }
            } else { buffer_.insert(cursor_, 1U, key); ++cursor_; }
        } else if (mode_ == IdeMode::Command) {
            if (key == '\n') { const std::string cmd = commandBuffer_; commandBuffer_.clear(); mode_ = IdeMode::Normal; (void)command(cmd); }
            else if (key == '\b' || key == 127) { if (!commandBuffer_.empty()) commandBuffer_.pop_back(); }
            else commandBuffer_.push_back(key);
        } else {
            if (key == 'i' || key == 'a') mode_ = IdeMode::Insert;
            else if (key == 'v') mode_ = IdeMode::Visual;
            else if (key == ':') { mode_ = IdeMode::Command; commandBuffer_.clear(); }
            else if (key == 'h' && cursor_ > 0U) --cursor_;
            else if (key == 'l' && cursor_ < buffer_.size()) ++cursor_;
            else if (key == 'x' && cursor_ < buffer_.size()) buffer_.erase(cursor_, 1U);
            else if (key == 'd' && cursor_ < buffer_.size()) {
                const auto end = buffer_.find('\n', cursor_);
                buffer_.erase(cursor_, end == std::string::npos ? buffer_.size() - cursor_ : end - cursor_ + 1U);
            }
        }
    }
}
bool GiraIdeSuite::command(const std::string& raw) {
    const std::string cmd = trim(raw);
    if (cmd == "w" || cmd == "write" || cmd == "wq") { if (!save()) return false; if (cmd == "wq") mode_ = IdeMode::Normal; return true; }
    if (cmd == "q") { mode_ = IdeMode::Normal; return true; }
    if (cmd == "set ft=python") language_ = IdeLanguage::Python;
    else if (cmd == "set ft=cpp" || cmd == "set ft=cpp20") language_ = IdeLanguage::Cpp20;
    else if (cmd == "set ft=kotlin") language_ = IdeLanguage::KotlinAndroid;
    else if (cmd == "set ft=linux") language_ = IdeLanguage::Linux;
    else if (cmd == "set ft=windows") language_ = IdeLanguage::Windows;
    else return false;
    return true;
}
bool GiraIdeSuite::save() {
    if (path_.empty()) return false;
    vfs_.writeText(path_, buffer_);
    return true;
}
std::vector<IdeDiagnostic> GiraIdeSuite::diagnostics() const {
    std::vector<IdeDiagnostic> out;
    std::vector<std::pair<char, std::size_t>> stack;
    bool inString = false; char quote = '\0'; bool escape = false; bool lineComment = false;
    std::size_t line = 0, col = 0;
    for (std::size_t i = 0; i < buffer_.size(); ++i) {
        const char c = buffer_[i];
        if (c == '\n') { ++line; col = 0; lineComment = false; continue; }
        ++col;
        if (lineComment) continue;
        if (inString) {
            if (escape) escape = false;
            else if (c == '\\') escape = true;
            else if (c == quote) inString = false;
            continue;
        }
        if (c == '"' || c == '\'') { inString = true; quote = c; continue; }
        if (c == '#') { if (language_ == IdeLanguage::Python) lineComment = true; continue; }
        if (c == '/' && i + 1U < buffer_.size() && buffer_[i + 1U] == '/') { lineComment = true; continue; }
        if (c == '{' || c == '(' || c == '[') stack.emplace_back(c, i);
        else if (c == '}' || c == ')' || c == ']') {
            if (stack.empty()) out.push_back({line, col, "error", "fechamento sem abertura"});
            else {
                const char open = stack.back().first;
                const bool match = (open == '{' && c == '}') || (open == '(' && c == ')') || (open == '[' && c == ']');
                if (!match) out.push_back({line, col, "error", "delimitador incompativel"});
                else stack.pop_back();
            }
        }
    }
    for (const auto& entry : stack) {
        const auto pos = entry.second;
        const auto lineNo = static_cast<std::size_t>(std::count(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(pos), '\n'));
        out.push_back({lineNo, 0U, "error", "delimitador sem fechamento"});
    }
    if (inString) out.push_back({line, col, "warning", "string nao terminada"});
    return out;
}
std::vector<IdeToken> GiraIdeSuite::highlight(std::size_t lineIndex) const {
    std::vector<std::string> lines;
    std::stringstream stream(buffer_);
    std::string line;
    while (std::getline(stream, line)) lines.push_back(line);
    if (lineIndex >= lines.size()) return {};
    const std::string& text = lines[lineIndex];
    std::vector<IdeToken> tokens;
    std::size_t i = 0;
    while (i < text.size()) {
        const std::size_t begin = i;
        if (std::isspace(static_cast<unsigned char>(text[i])) != 0) { ++i; continue; }
        if (text[i] == '#' || (text[i] == '/' && i + 1U < text.size() && text[i + 1U] == '/')) {
            tokens.push_back({i, text.size(), "comment"}); break;
        }
        if (text[i] == '"' || text[i] == '\'') {
            const char quote = text[i++];
            while (i < text.size() && text[i] != quote) { if (text[i] == '\\' && i + 1U < text.size()) ++i; ++i; }
            if (i < text.size()) ++i;
            tokens.push_back({begin, i, "string"}); continue;
        }
        if (std::isalpha(static_cast<unsigned char>(text[i])) != 0 || text[i] == '_') {
            ++i;
            while (i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) != 0 || text[i] == '_')) ++i;
            const std::string word = text.substr(begin, i - begin);
            tokens.push_back({begin, i, isKeyword(word, language_) ? "keyword" : "identifier"}); continue;
        }
        if (std::isdigit(static_cast<unsigned char>(text[i])) != 0) {
            ++i; while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])) != 0) ++i;
            tokens.push_back({begin, i, "number"}); continue;
        }
        ++i; tokens.push_back({begin, i, "operator"});
    }
    return tokens;
}

std::uint32_t UniversalFileCodec::crc32(const std::uint8_t* data, std::size_t size) noexcept {
    std::uint32_t crc = 0xffffffffU;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1U) ^ (0xedb88320U & (0U - (crc & 1U)));
    }
    return ~crc;
}
std::vector<std::uint8_t> UniversalFileCodec::encode(FileFormat format, const std::vector<std::uint8_t>& payload) {
    if (static_cast<std::uint8_t>(format) < static_cast<std::uint8_t>(FileFormat::Text) ||
        static_cast<std::uint8_t>(format) > static_cast<std::uint8_t>(FileFormat::Tlv))
        throw std::runtime_error("formato de arquivo invalido");
    if (payload.size() > 256U * 1024U * 1024U) throw std::runtime_error("payload excede limite de 256 MiB");
    std::vector<std::uint8_t> out{'G','T','L','V',1U,static_cast<std::uint8_t>(format),0U,0U};
    const std::uint64_t n = static_cast<std::uint64_t>(payload.size());
    for (unsigned shift = 0; shift < 64U; shift += 8U) out.push_back(static_cast<std::uint8_t>((n >> shift) & 0xffU));
    out.insert(out.end(), payload.begin(), payload.end());
    const auto crc = crc32(payload.data(), payload.size());
    for (unsigned shift = 0; shift < 32U; shift += 8U) out.push_back(static_cast<std::uint8_t>((crc >> shift) & 0xffU));
    return out;
}
FileFormat UniversalFileCodec::inspect(const std::vector<std::uint8_t>& data) {
    if (data.size() < 20U || data[0] != 'G' || data[1] != 'T' || data[2] != 'L' || data[3] != 'V') return FileFormat::Text;
    const auto type = data[5];
    if (type < static_cast<std::uint8_t>(FileFormat::Text) || type > static_cast<std::uint8_t>(FileFormat::Tlv))
        throw std::runtime_error("tipo TLV desconhecido");
    return static_cast<FileFormat>(type);
}
std::vector<std::uint8_t> UniversalFileCodec::decode(const std::vector<std::uint8_t>& encoded) {
    if (encoded.size() < 20U || encoded[0] != 'G' || encoded[1] != 'T' || encoded[2] != 'L' || encoded[3] != 'V' || encoded[4] != 1U)
        throw std::runtime_error("cabecalho TLV invalido");
    const auto format = encoded[5];
    if (format < static_cast<std::uint8_t>(FileFormat::Text) || format > static_cast<std::uint8_t>(FileFormat::Tlv))
        throw std::runtime_error("tipo TLV invalido");
    std::uint64_t size = 0;
    for (unsigned i = 0; i < 8U; ++i) size |= static_cast<std::uint64_t>(encoded[8U + i]) << (i * 8U);
    if (size > 256ULL * 1024ULL * 1024ULL || size != encoded.size() - 20U) throw std::runtime_error("comprimento TLV invalido");
    const std::size_t n = static_cast<std::size_t>(size);
    const std::uint32_t expected = u32(encoded, 16U + n);
    const std::uint32_t actual = crc32(encoded.data() + 16U, n);
    if (expected != actual) throw std::runtime_error("CRC32 TLV invalido");
    return std::vector<std::uint8_t>(encoded.begin() + 16, encoded.begin() + static_cast<std::ptrdiff_t>(16U + n));
}

OfflinePage GiraOfflineBrowser::open(const std::string& uri) const {
    constexpr std::string_view prefix = "gira://docs/";
    if (uri.rfind(prefix, 0U) != 0U || uri.find_first_of("?#") != std::string::npos || uri.find("://", 7U) != std::string::npos)
        throw std::runtime_error("navegador aceita apenas gira://docs/ local");
    const std::string relative = uri.substr(prefix.size());
    if (relative.empty()) throw std::runtime_error("pagina offline vazia");
    const std::string body = vfs_.readText("docs/" + relative);
    std::string title = relative;
    const auto first = body.find("# ");
    if (first != std::string::npos) {
        const auto end = body.find('\n', first);
        title = trim(body.substr(first + 2U, end == std::string::npos ? std::string::npos : end - first - 2U));
    }
    return {uri, title, body, "text/markdown; charset=utf-8"};
}

std::string GiraZipInstaller::install(const std::string& archivePath) {
    const auto zip = vfs_.read(archivePath);
    if (zip.size() < 22U || zip.size() > 256U * 1024U * 1024U) throw std::runtime_error("tamanho de ZIP invalido");
    const std::size_t searchStart = zip.size() > 65557U ? zip.size() - 65557U : 0U;
    std::size_t eocd = std::string::npos;
    for (std::size_t p = zip.size() - 22U;; --p) {
        if (u32(zip, p) == 0x06054b50U) { eocd = p; break; }
        if (p == searchStart) break;
    }
    if (eocd == std::string::npos) throw std::runtime_error("EOCD ZIP nao encontrado");
    const std::size_t commentLength = u16(zip, eocd + 20U);
    if (eocd + 22U + commentLength != zip.size()) throw std::runtime_error("comentario EOCD ZIP invalido");
    if (u16(zip, eocd + 4U) != 0U || u16(zip, eocd + 6U) != 0U ||
        u16(zip, eocd + 8U) != u16(zip, eocd + 10U)) throw std::runtime_error("ZIP multi-disco nao suportado");
    const std::uint16_t count = u16(zip, eocd + 10U);
    const std::uint32_t centralSize = u32(zip, eocd + 12U);
    const std::uint32_t centralOffset = u32(zip, eocd + 16U);
    if (count == 0U || count > 256U || centralSize == 0xffffffffU || centralOffset == 0xffffffffU ||
        static_cast<std::uint64_t>(centralOffset) + centralSize > eocd) throw std::runtime_error("central directory ZIP invalido/ZIP64");
    std::vector<ZipEntry> entries;
    std::set<std::string> names;
    std::size_t p = centralOffset;
    std::uint64_t totalUncompressed = 0;
    for (std::uint16_t i = 0; i < count; ++i) {
        if (u32(zip, p) != 0x02014b50U) throw std::runtime_error("central directory corrompido");
        const auto flags = u16(zip, p + 8U), method = u16(zip, p + 10U);
        const auto crc = u32(zip, p + 16U), compressed = u32(zip, p + 20U), uncompressed = u32(zip, p + 24U);
        const std::size_t nameLen = u16(zip, p + 28U), extraLen = u16(zip, p + 30U), commentLen = u16(zip, p + 32U);
        const std::uint32_t external = u32(zip, p + 38U), local = u32(zip, p + 42U);
        if (p + 46U + nameLen + extraLen + commentLen > zip.size()) throw std::runtime_error("entrada central ZIP truncada");
        constexpr std::uint16_t supportedFlags = 0x080eU; // deflate options, data descriptor e UTF-8
        if ((flags & static_cast<std::uint16_t>(~supportedFlags)) != 0U ||
            (method == 0U && (flags & 0x0006U) != 0U) || (method != 0U && method != 8U))
            throw std::runtime_error("flags de criptografia ou recurso ZIP nao suportados");
        if (compressed == 0xffffffffU || uncompressed == 0xffffffffU || local == 0xffffffffU)
            throw std::runtime_error("ZIP64 nao suportado");
        const std::string raw(reinterpret_cast<const char*>(zip.data() + p + 46U), nameLen);
        const bool directory = !raw.empty() && raw.back() == '/';
        const std::string name = safeZipName(directory ? raw.substr(0U, raw.size() - 1U) : raw);
        const unsigned unixType = (external >> 16U) & 0170000U;
        if (unixType == 0120000U) throw std::runtime_error("symlink ZIP proibido");
        if (!names.insert(name).second) throw std::runtime_error("entrada ZIP duplicada");
        if (uncompressed > 32U * 1024U * 1024U) throw std::runtime_error("arquivo ZIP excede 32 MiB");
        totalUncompressed += uncompressed;
        if (totalUncompressed > 128ULL * 1024ULL * 1024ULL) throw std::runtime_error("pacote ZIP excede 128 MiB");
        entries.push_back({name, flags, method, crc, compressed, uncompressed, local, directory});
        p += 46U + nameLen + extraLen + commentLen;
    }
    if (p != static_cast<std::size_t>(centralOffset) + centralSize) throw std::runtime_error("tamanho do central directory inconsistente");
    std::string manifest;
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> files;
    for (const auto& e : entries) {
        if (e.directory) continue;
        auto data = extractZipEntry(zip, e, static_cast<std::size_t>(centralOffset));
        if (e.name == "manifest.json") manifest.assign(data.begin(), data.end());
        files.emplace_back(e.name, std::move(data));
    }
    std::smatch match;
    const std::regex packagePattern(R"json("package"\s*:\s*"([A-Za-z0-9][A-Za-z0-9._-]{1,63})")json");
    const std::regex versionPattern(R"json("version"\s*:\s*"([0-9]+\.[0-9]+\.[0-9]+)")json");
    if (!std::regex_search(manifest, match, packagePattern)) throw std::runtime_error("manifest.json ausente ou sem package valido");
    const std::string packageId = match[1].str();
    if (!std::regex_search(manifest, match, versionPattern)) throw std::runtime_error("manifest.json sem versao semantica obrigatoria");
    const std::string staging = ".staging/" + packageId;
    const std::string destination = "apps/" + packageId;
    try {
        vfs_.createDirectories(staging);
        for (const auto& file : files) {
            if (file.first == "manifest.json") continue;
            vfs_.write(staging + "/" + file.first, file.second);
        }
        vfs_.write(staging + "/manifest.json", std::vector<std::uint8_t>(manifest.begin(), manifest.end()));
        const std::string backup = ".staging/rollback-" + packageId;
        const bool hadExisting = vfs_.exists(destination);
        if (hadExisting) {
            // Apps instalados ficam read/execute; a promoção de atualização eleva a permissão
            // somente durante o rename transacional e volta a restringi-la após o commit.
            vfs_.setPermissions(destination, FsPermission::Read | FsPermission::Write | FsPermission::Execute);
            vfs_.rename(destination, backup);
        }
        try {
            vfs_.rename(staging, destination);
            vfs_.setPermissions(destination, FsPermission::Read | FsPermission::Execute);
            if (vfs_.exists(backup)) vfs_.remove(backup);
        } catch (...) {
            if (vfs_.exists(backup) && !vfs_.exists(destination)) vfs_.rename(backup, destination);
            if (hadExisting) vfs_.setPermissions(destination, FsPermission::Read | FsPermission::Execute);
            throw;
        }
    } catch (...) {
        try { if (vfs_.exists(staging)) vfs_.remove(staging); } catch (...) {}
        throw;
    }
    vfs_.setPermissions(destination, FsPermission::Read | FsPermission::Execute);
    return packageId;
}

TriggerDecision GiraTriggerEngine::evaluate(const TriggerSignals& s) {
    ++sequence_;
    const double memoryPressure = std::isfinite(s.memoryPressure) ? girassol::clampSafe(s.memoryPressure, 0.0, 1.0) : 1.0;
    const double thermalCelsius = std::isfinite(s.thermalCelsius) ? girassol::clampSafe(s.thermalCelsius, -40.0, 150.0) : 90.0;
    TriggerDecision next; next.sequence = sequence_;
    if (safeMode_) { next.action = RecoveryAction::SafeMode; next.reason = "safe-mode aguardando confirmacao de recuperacao"; }
    else if (s.stateCorrupt) { next.action = RecoveryAction::RestoreSnapshot; next.reason = "corrupcao de estado: restaurar snapshot valido"; }
    else if (s.moduleFailure) { next.action = RecoveryAction::RestoreSnapshot; next.reason = "falha de modulo: reinicializar modulo isolado"; }
    else if (memoryPressure >= 0.95 || thermalCelsius >= 82.0) {
        next.action = RecoveryAction::Throttle;
        next.reason = memoryPressure >= 0.95 ? "pressao critica de memoria: reduzir buffers e lotes" : "limite termico: reduzir carga e frequencia de atualizacao";
    } else if (memoryPressure >= 0.85 || thermalCelsius >= 75.0) {
        next.action = RecoveryAction::Throttle; next.reason = "pressao moderada: aplicar tier adaptativo";
    } else { next.action = RecoveryAction::None; next.reason = "estado nominal"; }
    if (s.stateCorrupt && s.moduleFailure) { safeMode_ = true; next.action = RecoveryAction::SafeMode; next.reason = "corrupcao e falha simultaneas: safe mode"; }
    last_ = next;
    return last_;
}
void GiraTriggerEngine::acknowledgeRecovery(bool success) noexcept {
    if (success) safeMode_ = false;
}

VoiceNeeds VoiceController::needsFor(const Citizen& speaker, const Citizen* listener) noexcept {
    VoiceNeeds n;
    n.hunger = girassol::clampSafe(1.0 - speaker.gutKcal / 2500.0, 0.0, 1.0);
    n.thirst = girassol::clampSafe(speaker.waterDeficitL / 7.0, 0.0, 1.0);
    n.pain = girassol::clampSafe(std::max(speaker.wound, speaker.bodyTempStress * 0.6), 0.0, 1.0);
    n.sickness = girassol::clampSafe(speaker.sickness, 0.0, 1.0);
    n.curiosity = girassol::clampSafe(speaker.curiosity, 0.0, 1.0);
    if (listener) {
        n.romance = speaker.partnerId == static_cast<std::int64_t>(listener->id) ? 1.0 : 0.0;
        for (const auto& affinity : speaker.affinities) {
            if (affinity.other == listener->id) n.romance = std::max(n.romance, girassol::clampSafe(affinity.attraction, 0.0, 1.0));
        }
    }
    return n;
}
VoiceEmission VoiceController::render(const Citizen& speaker, const Citizen* listener,
                                      const std::string& text, int sampleRate) const {
    VoiceEmission out;
    const auto needs = needsFor(speaker, listener);
    out.profile = girassol::voice::profileFor(speaker.female, speaker.ageYears, speaker.id);
    const double urgency = std::max({needs.hunger, needs.thirst, needs.pain});
    out.profile = girassol::voice::expressive(out.profile, speaker.mood, urgency, needs.sickness);
    out.profile.f0Hz = girassol::clampSafe(out.profile.f0Hz *
        (1.0 - 0.045 * needs.hunger - 0.065 * needs.thirst - 0.08 * needs.pain +
         0.035 * needs.curiosity + 0.045 * needs.romance), 60.0, 400.0);
    out.profile.rate = girassol::clampSafe(out.profile.rate *
        (1.0 - 0.08 * needs.hunger - 0.11 * needs.thirst - 0.15 * needs.pain +
         0.06 * needs.curiosity + 0.04 * needs.romance), 0.6, 1.6);
    if (speaker.mute) {
        out.mode = CommunicationMode::SignAndWriting;
        out.visualIndicator = true; out.captionRequired = true;
        out.accessibilityLabel = "Comunicacao visual: gestos, sinais e escrita; sem emissao vocal";
        return out;
    }
    if (listener && listener->deaf) {
        out.mode = CommunicationMode::VisualOnly;
        out.visualIndicator = true; out.captionRequired = true;
        out.accessibilityLabel = "Atencao: cidadao surdo; mensagem visual com apoio de proximidade/contato";
        return out;
    }
    out.mode = CommunicationMode::Audio;
    out.pcm = girassol::voice::synthesize(text, out.profile, sampleRate);
    if (out.pcm.empty()) out.accessibilityLabel = "Audio indisponivel; legenda PT-BR";
    else out.accessibilityLabel = "Fala PT-BR sintetizada offline";
    return out;
}

} // namespace girassol::os
