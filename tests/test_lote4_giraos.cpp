// Lote 4 — testes de contrato do GiraOS e acessibilidade vocal.
#include "girassol/giraos.hpp"
#include "test_util.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

using namespace girassol;
using namespace girassol::os;

namespace {
std::filesystem::path tempRoot(const std::string& label) {
    const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::filesystem::temp_directory_path() / ("girassol_lote4_" + label + "_" + std::to_string(tick));
}
void le16(std::vector<std::uint8_t>& b, std::uint16_t v) {
    b.push_back(static_cast<std::uint8_t>(v & 0xffU));
    b.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xffU));
}
void le32(std::vector<std::uint8_t>& b, std::uint32_t v) {
    for (unsigned s = 0; s < 32U; s += 8U) b.push_back(static_cast<std::uint8_t>((v >> s) & 0xffU));
}
struct ZipFixtureEntry { std::string name; std::string data; std::uint32_t crc = 0; std::uint32_t offset = 0; };
std::vector<std::uint8_t> storedZip(const std::vector<std::pair<std::string, std::string>>& inputs) {
    std::vector<std::uint8_t> zip;
    std::vector<ZipFixtureEntry> entries;
    for (const auto& item : inputs) {
        ZipFixtureEntry entry{item.first, item.second, 0U, 0U};
        entry.crc = UniversalFileCodec::crc32(reinterpret_cast<const std::uint8_t*>(entry.data.data()), entry.data.size());
        entry.offset = static_cast<std::uint32_t>(zip.size());
        le32(zip, 0x04034b50U); le16(zip, 20U); le16(zip, 0U); le16(zip, 0U);
        le16(zip, 0U); le16(zip, 0U); le32(zip, entry.crc);
        le32(zip, static_cast<std::uint32_t>(entry.data.size())); le32(zip, static_cast<std::uint32_t>(entry.data.size()));
        le16(zip, static_cast<std::uint16_t>(entry.name.size())); le16(zip, 0U);
        zip.insert(zip.end(), entry.name.begin(), entry.name.end());
        zip.insert(zip.end(), entry.data.begin(), entry.data.end());
        entries.push_back(std::move(entry));
    }
    const auto centralOffset = static_cast<std::uint32_t>(zip.size());
    for (const auto& entry : entries) {
        le32(zip, 0x02014b50U); le16(zip, 0x0314U); le16(zip, 20U);
        le16(zip, 0U); le16(zip, 0U); le16(zip, 0U); le16(zip, 0U);
        le32(zip, entry.crc); le32(zip, static_cast<std::uint32_t>(entry.data.size()));
        le32(zip, static_cast<std::uint32_t>(entry.data.size()));
        le16(zip, static_cast<std::uint16_t>(entry.name.size())); le16(zip, 0U); le16(zip, 0U);
        le16(zip, 0U); le16(zip, 0U); le32(zip, 0x81a40000U); le32(zip, entry.offset);
        zip.insert(zip.end(), entry.name.begin(), entry.name.end());
    }
    const auto centralSize = static_cast<std::uint32_t>(zip.size()) - centralOffset;
    le32(zip, 0x06054b50U); le16(zip, 0U); le16(zip, 0U);
    le16(zip, static_cast<std::uint16_t>(entries.size())); le16(zip, static_cast<std::uint16_t>(entries.size()));
    le32(zip, centralSize); le32(zip, centralOffset); le16(zip, 0U);
    return zip;
}
}

TEST(lote4_vfs_sandbox_permissoes_mmap_streaming) {
    const auto root = tempRoot("vfs");
    try {
        GirassolVFS fs(root);
        std::string payload(20000U, 'x');
        payload.replace(4090U, 12U, "GIRASSOL-VFS");
        fs.writeText("workspace/chunk.bin", payload);
        auto window = fs.mapRead("workspace/chunk.bin", 4090U, 64U);
        CHECK(static_cast<bool>(window));
        CHECK(window.size() == 64U);
        CHECK(std::string(reinterpret_cast<const char*>(window.data()), 12U) == "GIRASSOL-VFS");
        bool traversal = false;
        try { (void)fs.readText("../outside.txt"); } catch (const std::exception&) { traversal = true; }
        CHECK(traversal);
        std::filesystem::create_symlink(root.parent_path(), root / "workspace" / "escape-link");
        bool symlinkRejected = false;
        try { (void)fs.readText("workspace/escape-link/CMakeLists.txt"); }
        catch (const std::exception&) { symlinkRejected = true; }
        CHECK(symlinkRejected);
        // O snapshot recusa qualquer symlink; removemos o link hostil antes de testar snapshot normal.
        std::filesystem::remove(root / "workspace" / "escape-link");
        bool oversizedWindowRejected = false;
        try { (void)fs.mapRead("workspace/chunk.bin", 0U, 64U * 1024U * 1024U + 1U); }
        catch (const std::exception&) { oversizedWindowRejected = true; }
        CHECK(oversizedWindowRejected);
        fs.setPermissions("workspace/chunk.bin", FsPermission::Read);
        bool denied = false;
        try { fs.writeText("workspace/chunk.bin", "blocked"); } catch (const std::exception&) { denied = true; }
        CHECK(denied);
        {
            GirassolVFS reopened(root);
            CHECK(reopened.permissions("workspace/chunk.bin") == FsPermission::Read);
            bool deniedAfterRestart = false;
            try { reopened.writeText("workspace/chunk.bin", "still blocked"); }
            catch (const std::exception&) { deniedAfterRestart = true; }
            CHECK(deniedAfterRestart);
            const auto rootEntries = reopened.list();
            CHECK(std::find(rootEntries.begin(), rootEntries.end(), ".vfsmeta") == rootEntries.end());
        }
        CHECK(fs.bytesUsed() >= payload.size());
        CHECK(fs.snapshot("unit-test") == "unit-test");
        CHECK(fs.exists(".snapshots/unit-test/workspace/chunk.bin"));
        sqlite3* db = fs.openSqliteWal("state/test.db");
        CHECK(db != nullptr);
        if (db) {
            char* err = nullptr;
            const int rc = sqlite3_exec(db, "CREATE TABLE IF NOT EXISTS wal_probe(id INTEGER PRIMARY KEY);", nullptr, nullptr, &err);
            CHECK(rc == SQLITE_OK);
            if (err) sqlite3_free(err);
            sqlite3_stmt* mode = nullptr;
            CHECK(sqlite3_prepare_v2(db, "PRAGMA journal_mode;", -1, &mode, nullptr) == SQLITE_OK);
            if (mode) {
                CHECK(sqlite3_step(mode) == SQLITE_ROW);
                const auto* value = sqlite3_column_text(mode, 0);
                CHECK(value != nullptr && std::string(reinterpret_cast<const char*>(value)) == "wal");
                sqlite3_finalize(mode);
            }
            sqlite3_close(db);
        }
    } catch (const std::exception& e) { CHECK_MSG(false, e.what()); }
    std::filesystem::remove_all(root);
}

TEST(lote4_shell_pipeline_redirecionamento_diagnostico) {
    const auto root = tempRoot("shell");
    try {
        GirassolVFS fs(root);
        GirassolShell shell(fs, 3ULL * 1024ULL * 1024ULL * 1024ULL);
        const auto result = shell.execute("echo girassol | stdin > workspace/pipeline.txt");
        CHECK(result.find("redirecionado") != std::string::npos);
        CHECK(fs.readText("workspace/pipeline.txt") == "girassol\n");
        CHECK(shell.execute("pwd") == "/\n");
        CHECK(shell.execute("diag").find("offline=OK") != std::string::npos);
        CHECK(shell.execute("echo beta | grep beta | wc") == "1 1 5\n");
        CHECK(shell.execute("ps").find("gira-shell") != std::string::npos);
        CHECK(shell.execute("mem").find("budget=") != std::string::npos);
        CHECK(shell.execute("comando-inexistente").find("erro:") == 0U);
        CHECK(shell.execute("cat ../../etc/passwd").find("erro:") == 0U);
    } catch (const std::exception& e) { CHECK_MSG(false, e.what()); }
    std::filesystem::remove_all(root);
}

TEST(lote4_ide_modal_buffer_parser_e_diagnostico) {
    const auto root = tempRoot("ide");
    try {
        GirassolVFS fs(root);
        GiraIdeSuite ide(fs);
        ide.open("workspace/main.cpp", IdeLanguage::Cpp20);
        ide.feed("i");
        ide.insertText("int main() { return 0; }\n");
        ide.feed(std::string(1, static_cast<char>(27)));
        CHECK(ide.mode() == IdeMode::Normal);
        CHECK(ide.command("w"));
        CHECK(fs.readText("workspace/main.cpp").find("int main") != std::string::npos);
        CHECK(ide.diagnostics().empty());
        const auto tokens = ide.highlight(0U);
        CHECK(!tokens.empty());
        CHECK(tokens.front().kind == "keyword");
        ide.open("workspace/broken.py", IdeLanguage::Python);
        ide.feed("i");
        ide.insertText("def f(:\n");
        ide.feed(std::string(1, static_cast<char>(27)));
        CHECK(!ide.diagnostics().empty());
    } catch (const std::exception& e) { CHECK_MSG(false, e.what()); }
    std::filesystem::remove_all(root);
}

TEST(lote4_codec_tlv_crc32_e_browser_offline) {
    const auto root = tempRoot("codec");
    try {
        GirassolVFS fs(root);
        const std::string raw = "{\"offline\":true}";
        const std::vector<std::uint8_t> payload(raw.begin(), raw.end());
        auto encoded = UniversalFileCodec::encode(FileFormat::Json, payload);
        CHECK(UniversalFileCodec::inspect(encoded) == FileFormat::Json);
        CHECK(UniversalFileCodec::decode(encoded) == payload);
        encoded[17] ^= 0x01U;
        bool crcRejected = false;
        try { (void)UniversalFileCodec::decode(encoded); } catch (const std::exception&) { crcRejected = true; }
        CHECK(crcRejected);
        fs.writeText("docs/cidadaos.md", "# Enciclopedia\n\nArquivo local de teste.\n");
        GiraOfflineBrowser browser(fs);
        const auto page = browser.open("gira://docs/cidadaos.md");
        CHECK(page.title == "Enciclopedia");
        CHECK(page.body.find("Arquivo local") != std::string::npos);
        bool netRejected = false;
        try { (void)browser.open("https://example.com"); } catch (const std::exception&) { netRejected = true; }
        CHECK(netRejected);
    } catch (const std::exception& e) { CHECK_MSG(false, e.what()); }
    std::filesystem::remove_all(root);
}

TEST(lote4_zip_installer_manifest_integridade_e_traversal) {
    const auto root = tempRoot("zip");
    try {
        GirassolVFS fs(root);
        const auto good = storedZip({
            {"manifest.json", "{\"package\":\"org.girassol.demo\",\"version\":\"1.0.0\"}"},
            {"main.txt", "aplicativo local"}
        });
        fs.write("inbox/good.zip", good);
        GiraZipInstaller installer(fs);
        CHECK(installer.install("inbox/good.zip") == "org.girassol.demo");
        CHECK(fs.readText("apps/org.girassol.demo/main.txt") == "aplicativo local");
        const auto update = storedZip({
            {"manifest.json", "{\"package\":\"org.girassol.demo\",\"version\":\"1.1.0\"}"},
            {"main.txt", "aplicativo atualizado"}
        });
        fs.write("inbox/update.zip", update);
        CHECK(installer.install("inbox/update.zip") == "org.girassol.demo");
        CHECK(fs.readText("apps/org.girassol.demo/main.txt") == "aplicativo atualizado");
        const auto bad = storedZip({
            {"manifest.json", "{\"package\":\"org.girassol.bad\",\"version\":\"1.0.0\"}"},
            {"../escape.txt", "fora"}
        });
        fs.write("inbox/bad.zip", bad);
        auto encrypted = good;
        encrypted[6] = 0x40U;
        for (std::size_t i = 0; i + 4U <= encrypted.size(); ++i) {
            if (encrypted[i] == 0x50U && encrypted[i + 1U] == 0x4bU &&
                encrypted[i + 2U] == 0x01U && encrypted[i + 3U] == 0x02U) {
                encrypted[i + 8U] = 0x40U;
                break;
            }
        }
        fs.write("inbox/flags.zip", encrypted);
        bool unsupportedFlagsRejected = false;
        try { (void)installer.install("inbox/flags.zip"); } catch (const std::exception&) { unsupportedFlagsRejected = true; }
        CHECK(unsupportedFlagsRejected);
        bool rejected = false;
        try { (void)installer.install("inbox/bad.zip"); } catch (const std::exception&) { rejected = true; }
        CHECK(rejected);
        CHECK(!std::filesystem::exists(root.parent_path() / "escape.txt"));
    } catch (const std::exception& e) { CHECK_MSG(false, e.what()); }
    std::filesystem::remove_all(root);
}

TEST(lote4_trigger_engine_pressao_termica_corrupcao) {
    GiraTriggerEngine triggers;
    auto ok = triggers.evaluate({0.20, 42.0, false, false});
    CHECK(ok.action == RecoveryAction::None);
    auto hot = triggers.evaluate({0.20, 85.0, false, false});
    CHECK(hot.action == RecoveryAction::Throttle);
    auto corrupt = triggers.evaluate({0.30, 45.0, true, true});
    CHECK(corrupt.action == RecoveryAction::SafeMode);
    CHECK(triggers.evaluate({0.0, 25.0, false, false}).action == RecoveryAction::SafeMode);
    triggers.acknowledgeRecovery(true);
    CHECK(triggers.evaluate({0.0, 25.0, false, false}).action == RecoveryAction::None);
    CHECK(triggers.evaluate({std::numeric_limits<double>::quiet_NaN(), 25.0, false, false}).action == RecoveryAction::Throttle);
}

TEST(lote4_voz_ptbr_identidade_emocao_e_canais_acessiveis) {
    Citizen speaker;
    speaker.id = 101U; speaker.female = true; speaker.ageYears = 27.0;
    speaker.gutKcal = 1800.0; speaker.waterDeficitL = 0.5; speaker.curiosity = 0.8; speaker.mood = 0.7;
    Citizen second = speaker; second.id = 202U; second.female = false;
    Citizen listener; listener.id = 404U;
    VoiceController controller;
    const auto normal = controller.render(speaker, &listener, "Ola, tudo bem?", 16000);
    const auto distinct = controller.render(second, &listener, "Ola, tudo bem?", 16000);
    CHECK(normal.mode == CommunicationMode::Audio);
    CHECK(!normal.pcm.empty());
    CHECK(voice::timbreDistance(normal.profile, distinct.profile) >= 1.0);
    speaker.mute = true;
    const auto mute = controller.render(speaker, &listener, "Bom dia", 16000);
    CHECK(mute.mode == CommunicationMode::SignAndWriting);
    CHECK(mute.pcm.empty());
    CHECK(mute.visualIndicator && mute.captionRequired);
    speaker.mute = false; listener.deaf = true;
    const auto deaf = controller.render(speaker, &listener, "Bom dia", 16000);
    CHECK(deaf.mode == CommunicationMode::VisualOnly);
    CHECK(deaf.pcm.empty());
    CHECK(deaf.visualIndicator && deaf.accessibilityLabel.find("surdo") != std::string::npos);
    listener.deaf = false; speaker.waterDeficitL = 6.5; speaker.wound = 0.8;
    const auto distressed = controller.render(speaker, &listener, "Estou com sede", 16000);
    CHECK(distressed.profile.rate < normal.profile.rate);
}
