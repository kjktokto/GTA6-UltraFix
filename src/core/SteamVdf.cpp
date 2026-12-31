#include "fixedgpudlss/SteamVdf.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

#include "fixedgpudlss/FileUtil.hpp"
#include "fixedgpudlss/Platform.hpp"
#include "fixedgpudlss/StringUtil.hpp"

// Unit: SteamVdf. See include/fixedgpudlss/SteamVdf.hpp for the contract.
namespace fgd {

static bool vdfNodeLooksLikeObject(const VdfNode& node) {
    return !node.children.empty();
}

const VdfNode* VdfNode::find(std::string_view key) const {
    for (const auto& [name, node] : children) {
        if (name == key) return &node;
    }
    return nullptr;
}

std::string VdfNode::stringValue(std::string_view key) const {
    const VdfNode* node = find(key);
    return node ? node->value : std::string();
}

namespace {

enum class TokType { String, LBrace, RBrace, End };

struct Token {
    TokType type = TokType::End;
    std::string text;
};

std::vector<Token> tokenize(std::string_view text) {
    std::vector<Token> tokens;
    size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
            while (i < text.size() && text[i] != '\n') ++i;
            continue;
        }
        if (c == '{') {
            tokens.push_back({TokType::LBrace, "{"});
            ++i;
            continue;
        }
        if (c == '}') {
            tokens.push_back({TokType::RBrace, "}"});
            ++i;
            continue;
        }
        if (c == '"') {
            ++i;
            std::string value;
            while (i < text.size()) {
                const char ch = text[i++];
                if (ch == '"') break;
                if (ch == '\\' && i < text.size()) {
                    const char esc = text[i++];
                    switch (esc) {
                        case 'n': value.push_back('\n'); break;
                        case 't': value.push_back('\t'); break;
                        case 'r': value.push_back('\r'); break;
                        case '\\': value.push_back('\\'); break;
                        case '"': value.push_back('"'); break;
                        default: value.push_back(esc); break;
                    }
                } else {
                    value.push_back(ch);
                }
            }
            tokens.push_back({TokType::String, value});
            continue;
        }
        if (c == '[') {
            // Platform conditional tokens like [$WIN32] follow a value and are ignored.
            while (i < text.size() && text[i] != ']') ++i;
            if (i < text.size()) ++i;
            continue;
        }
        size_t start = i;
        while (i < text.size()) {
            const char ch = text[i];
            if (std::isspace(static_cast<unsigned char>(ch)) || ch == '{' || ch == '}' || ch == '"') break;
            ++i;
        }
        if (i > start) tokens.push_back({TokType::String, std::string(text.substr(start, i - start))});
        else ++i;
    }
    tokens.push_back({TokType::End, ""});
    return tokens;
}

class VdfParser {
public:
    explicit VdfParser(std::vector<Token> tokens) : tokens_(std::move(tokens)) {}

    bool parse(VdfNode& root, std::string* error) {
        root = VdfNode{};
        while (peek().type != TokType::End) {
            if (peek().type == TokType::RBrace) {
                if (error) *error = "unexpected '}'";
                return false;
            }
            const std::string key = consumeString();
            if (key.empty() && peek().type != TokType::LBrace) {
                if (error) *error = "expected key";
                return false;
            }
            VdfNode node;
            if (!parseValue(node, error)) return false;
            root.children.emplace_back(key, std::move(node));
        }
        return true;
    }

private:
    std::vector<Token> tokens_;
    size_t pos_ = 0;

    const Token& peek() const { return tokens_[std::min(pos_, tokens_.size() - 1)]; }
    Token take() {
        const Token t = peek();
        if (pos_ + 1 < tokens_.size()) ++pos_;
        return t;
    }

    std::string consumeString() {
        if (peek().type == TokType::String) return take().text;
        return {};
    }

    bool parseValue(VdfNode& node, std::string* error) {
        if (peek().type == TokType::LBrace) {
            take();
            while (true) {
                if (peek().type == TokType::End) {
                    if (error) *error = "unterminated object";
                    return false;
                }
                if (peek().type == TokType::RBrace) {
                    take();
                    return true;
                }
                const std::string key = consumeString();
                if (key.empty()) {
                    if (error) *error = "expected key in object";
                    return false;
                }
                VdfNode child;
                if (!parseValue(child, error)) return false;
                node.children.emplace_back(key, std::move(child));
            }
        }
        if (peek().type == TokType::String) {
            node.value = take().text;
            return true;
        }
        if (error) *error = "expected value";
        return false;
    }
};

} // namespace

std::optional<VdfNode> parseVdf(std::string_view text, std::string* error) {
    auto tokens = tokenize(text);
    VdfParser parser(std::move(tokens));
    VdfNode root;
    if (!parser.parse(root, error)) return std::nullopt;
    return root;
}

std::vector<std::filesystem::path> findSteamRoots() {
    std::vector<std::filesystem::path> roots;
    const PlatformInfo& info = platformInfo();
    auto add = [&](const std::filesystem::path& p) {
        if (p.empty()) return;
        std::error_code ec;
        if (!std::filesystem::is_directory(p, ec)) return;
        auto canon = std::filesystem::weakly_canonical(p, ec);
        const auto chosen = ec ? p : canon;
        const std::string key = str::lower(chosen.string());
        for (const auto& existing : roots) {
            if (str::lower(existing.string()) == key) return;
        }
        roots.push_back(chosen);
    };

    add(getEnvVar("STEAM_COMPAT_CLIENT_INSTALL_PATH"));
    add(getEnvVar("STEAM_DIR"));
    add(getEnvVar("STEAM_ROOT"));
    add(info.home / ".steam/steam");
    add(info.home / ".steam/root");
    add(info.home / ".local/share/Steam");
    add(info.home / ".var/app/com.valvesoftware.Steam/.local/share/Steam");
    add(info.home / ".var/app/com.valvesoftware.Steam/data/Steam");
    add(info.home / "snap/steam/common/.local/share/Steam");
    add(getEnvVar("ProgramFiles(x86)") + "/Steam");
    add(getEnvVar("ProgramFiles") + "/Steam");
    return roots;
}

std::vector<std::filesystem::path> readSteamLibraries(const std::filesystem::path& steamRoot) {
    std::vector<std::filesystem::path> libraries;
    auto add = [&](const std::filesystem::path& p) {
        if (p.empty()) return;
        std::error_code ec;
        if (!std::filesystem::is_directory(p, ec)) return;
        auto canon = std::filesystem::weakly_canonical(p, ec);
        const auto chosen = ec ? p : canon;
        const std::string key = str::lower(chosen.string());
        for (const auto& existing : libraries) {
            if (str::lower(existing.string()) == key) return;
        }
        libraries.push_back(chosen);
    };

    add(steamRoot);
    const auto vdfPath = steamRoot / "steamapps" / "libraryfolders.vdf";
    auto text = fsutil::readFile(vdfPath);
    if (text) {
        std::string err;
        auto root = parseVdf(*text, &err);
        if (root) {
            const VdfNode* folders = root->find("libraryfolders");
            if (folders) {
                for (const auto& [key, node] : folders->children) {
                    if (vdfNodeLooksLikeObject(node)) {
                        const std::string path = node.stringValue("path");
                        if (!path.empty()) add(path);
                    } else if (!node.value.empty() && (node.value[0] == '/' || node.value[0] == '~')) {
                        add(node.value);
                    }
                }
            }
        }
    }
    return libraries;
}

std::vector<SteamAppInfo> readSteamApps(const std::filesystem::path& libraryPath) {
    std::vector<SteamAppInfo> apps;
    const auto steamapps = libraryPath.filename() == "steamapps" ? libraryPath : libraryPath / "steamapps";
    std::error_code ec;
    if (!std::filesystem::is_directory(steamapps, ec)) return apps;
    for (const auto& entry : std::filesystem::directory_iterator(steamapps, ec)) {
        if (ec) break;
        const std::string filename = entry.path().filename().string();
        if (!str::startsWith(filename, "appmanifest_") || !str::endsWith(filename, ".acf")) continue;
        auto text = fsutil::readFile(entry.path());
        if (!text) continue;
        auto root = parseVdf(*text);
        if (!root) continue;
        const VdfNode* state = root->find("AppState");
        if (!state) continue;
        SteamAppInfo app;
        app.appId = state->stringValue("appid");
        if (app.appId.empty()) {
            const std::string stem = filename.substr(std::string("appmanifest_").size(),
                                                     filename.size() - std::string("appmanifest_").size() - 4);
            app.appId = stem;
        }
        app.name = state->stringValue("name");
        app.installDir = state->stringValue("installdir");
        try {
            app.sizeOnDisk = std::stoull(state->stringValue("SizeOnDisk"));
        } catch (...) {
            app.sizeOnDisk = 0;
        }
        if (app.installDir.empty()) continue;
        app.gameDir = steamapps / "common" / app.installDir;
        if (!fsutil::isDirectory(app.gameDir)) continue;
        if (app.name.empty()) app.name = app.installDir;
        apps.push_back(std::move(app));
    }
    std::sort(apps.begin(), apps.end(), [](const SteamAppInfo& a, const SteamAppInfo& b) {
        return a.name < b.name;
    });
    return apps;
}

} // namespace fgd
