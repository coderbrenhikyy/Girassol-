// Projeto Girassol v3.1.0 — GiraOS virtual core (Lote 4).
#pragma once
#include "girassol/voice_ptbr.hpp"
#include "girassol/world.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
struct sqlite3;
namespace girassol::os {
enum class FsPermission : std::uint8_t { None = 0, Read = 1, Write = 2, Execute = 4 };
constexpr FsPermission operator|(FsPermission a, FsPermission b) noexcept { return static_cast<FsPermission>(static_cast<unsigned>(a) | static_cast<unsigned>(b)); }
constexpr bool hasPermission(FsPermission value, FsPermission bit) noexcept { return (static_cast<unsigned>(value) & static_cast<unsigned>(bit)) != 0U; }
class MappedRegion {
public:
    MappedRegion() = default;
    ~MappedRegion();
    MappedRegion(const MappedRegion&) = delete;
    MappedRegion& operator=(const MappedRegion&) = delete;
    MappedRegion(MappedRegion&& other) noexcept;
    MappedRegion& operator=(MappedRegion&& other) noexcept;
    [[nodiscard]] const std::uint8_t* data() const noexcept { return data_; }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] explicit operator bool() const noexcept { return data_ != nullptr; }
private:
    friend class GirassolVFS;
    void* mapping_ = nullptr;
    std::size_t mappingSize_ = 0;
    const std::uint8_t* data_ = nullptr;
    std::size_t size_ = 0;
};
class GirassolVFS {
public:
    explicit GirassolVFS(std::filesystem::path root);
    [[nodiscard]] const std::filesystem::path& root() const noexcept { return root_; }
    [[nodiscard]] bool exists(const std::string& path) const;
    void createDirectories(const std::string& path);
    void write(const std::string& path, const std::vector<std::uint8_t>& bytes);
    void writeText(const std::string& path, const std::string& text);
    [[nodiscard]] std::vector<std::uint8_t> read(const std::string& path) const;
    [[nodiscard]] std::string readText(const std::string& path) const;
    [[nodiscard]] std::vector<std::string> list(const std::string& path = "") const;
    void remove(const std::string& path);
    void rename(const std::string& from, const std::string& to);
    void setPermissions(const std::string& path, FsPermission permissions);
    [[nodiscard]] FsPermission permissions(const std::string& path) const;
    [[nodiscard]] MappedRegion mapRead(const std::string& path, std::uint64_t offset, std::size_t windowBytes) const;
    [[nodiscard]] std::string snapshot(const std::string& snapshotId);
    [[nodiscard]] sqlite3* openSqliteWal(const std::string& path) const;
    [[nodiscard]] std::uint64_t bytesUsed() const;
    [[nodiscard]] std::string normalize(const std::string& path) const;
private:
    [[nodiscard]] std::filesystem::path resolve(const std::string& path) const;
    void require(const std::string& path, FsPermission permission) const;
    std::filesystem::path root_;
    mutable std::mutex mutex_;
    mutable std::unordered_map<std::string, FsPermission> permissions_;
};
class GirassolShell {
public:
    explicit GirassolShell(GirassolVFS& vfs, std::uint64_t memoryBudgetBytes = 0);
    [[nodiscard]] std::string execute(const std::string& command);
    [[nodiscard]] const std::string& workingDirectory() const noexcept { return cwd_; }
private:
    [[nodiscard]] std::string runCommand(const std::vector<std::string>& args, const std::string& input);
    GirassolVFS& vfs_;
    std::uint64_t memoryBudgetBytes_;
    std::string cwd_ = "/";
};
enum class IdeMode : std::uint8_t { Normal, Insert, Visual, Command };
enum class IdeLanguage : std::uint8_t { Plain, Python, Cpp20, KotlinAndroid, Linux, Windows };
struct IdeDiagnostic { std::size_t line = 0; std::size_t column = 0; std::string severity; std::string message; };
struct IdeToken { std::size_t begin = 0; std::size_t end = 0; std::string kind; };
class GiraIdeSuite {
public:
    explicit GiraIdeSuite(GirassolVFS& vfs);
    void open(const std::string& path, IdeLanguage language);
    void setLanguage(IdeLanguage language) noexcept { language_ = language; }
    void insertText(const std::string& text);
    void feed(const std::string& keys);
    [[nodiscard]] bool command(const std::string& command);
    [[nodiscard]] bool save();
    [[nodiscard]] std::vector<IdeDiagnostic> diagnostics() const;
    [[nodiscard]] std::vector<IdeToken> highlight(std::size_t line) const;
    [[nodiscard]] const std::string& buffer() const noexcept { return buffer_; }
    [[nodiscard]] IdeMode mode() const noexcept { return mode_; }
    [[nodiscard]] std::size_t cursor() const noexcept { return cursor_; }
    [[nodiscard]] const std::string& path() const noexcept { return path_; }
private:
    GirassolVFS& vfs_;
    std::string path_;
    std::string buffer_;
    IdeMode mode_ = IdeMode::Normal;
    IdeLanguage language_ = IdeLanguage::Plain;
    std::size_t cursor_ = 0;
    std::string commandBuffer_;
};
enum class FileFormat : std::uint8_t { Text = 1, Json = 2, Markdown = 3, Audio = 4, Package = 5, Tlv = 6 };
class UniversalFileCodec {
public:
    [[nodiscard]] static std::uint32_t crc32(const std::uint8_t* data, std::size_t size) noexcept;
    [[nodiscard]] static std::vector<std::uint8_t> encode(FileFormat format, const std::vector<std::uint8_t>& payload);
    [[nodiscard]] static std::vector<std::uint8_t> decode(const std::vector<std::uint8_t>& encoded);
    [[nodiscard]] static FileFormat inspect(const std::vector<std::uint8_t>& encoded);
};
struct OfflinePage { std::string uri; std::string title; std::string body; std::string contentType = "text/markdown"; };
class GiraOfflineBrowser {
public:
    explicit GiraOfflineBrowser(GirassolVFS& vfs) : vfs_(vfs) {}
    [[nodiscard]] OfflinePage open(const std::string& uri) const;
private:
    GirassolVFS& vfs_;
};
class GiraZipInstaller {
public:
    explicit GiraZipInstaller(GirassolVFS& vfs) : vfs_(vfs) {}
    [[nodiscard]] std::string install(const std::string& archivePath);
private:
    GirassolVFS& vfs_;
};
enum class RecoveryAction : std::uint8_t { None, Throttle, RestoreSnapshot, SafeMode };
struct TriggerSignals { double memoryPressure = 0.0; double thermalCelsius = 25.0; bool stateCorrupt = false; bool moduleFailure = false; };
struct TriggerDecision { RecoveryAction action = RecoveryAction::None; std::string reason; std::uint64_t sequence = 0; };
class GiraTriggerEngine {
public:
    [[nodiscard]] TriggerDecision evaluate(const TriggerSignals& signals);
    void acknowledgeRecovery(bool success) noexcept;
    [[nodiscard]] const TriggerDecision& lastDecision() const noexcept { return last_; }
private:
    std::uint64_t sequence_ = 0;
    bool safeMode_ = false;
    TriggerDecision last_;
};
enum class CommunicationMode : std::uint8_t { Audio, SignAndWriting, VisualOnly };
struct VoiceNeeds { double hunger = 0.0; double thirst = 0.0; double pain = 0.0; double sickness = 0.0; double curiosity = 0.0; double romance = 0.0; };
struct VoiceEmission {
    CommunicationMode mode = CommunicationMode::Audio;
    VoiceProfile profile;
    std::vector<std::int16_t> pcm;
    bool visualIndicator = false;
    bool captionRequired = true;
    std::string accessibilityLabel;
};
class VoiceController {
public:
    [[nodiscard]] VoiceEmission render(const Citizen& speaker, const Citizen* listener, const std::string& text, int sampleRate = 22050) const;
    [[nodiscard]] static VoiceNeeds needsFor(const Citizen& speaker, const Citizen* listener) noexcept;
};
} // namespace girassol::os
