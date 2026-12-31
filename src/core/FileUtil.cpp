#include "fixedgpudlss/FileUtil.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <system_error>

#include "fixedgpudlss/Sha256.hpp"
#include "fixedgpudlss/StringUtil.hpp"

// Unit: FileUtil. See include/fixedgpudlss/FileUtil.hpp for the contract.
namespace fgd::fsutil {

namespace fs = std::filesystem;

bool exists(const fs::path& path) {
    std::error_code ec;
    return fs::exists(path, ec);
}

bool isRegularFile(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

bool isDirectory(const fs::path& path) {
    std::error_code ec;
    return fs::is_directory(path, ec);
}

std::optional<std::string> readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::string out((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!in.eof() && in.fail()) return std::nullopt;
    return out;
}

bool createDirectories(const fs::path& path) {
    if (path.empty()) return false;
    std::error_code ec;
    fs::create_directories(path, ec);
    return !ec || fs::is_directory(path, ec);
}

bool writeFile(const fs::path& path, std::string_view data, bool createParents) {
    if (createParents && path.has_parent_path()) {
        if (!createDirectories(path.parent_path())) return false;
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    return static_cast<bool>(out);
}

bool writeFileAtomic(const fs::path& path, std::string_view data) {
    if (path.has_parent_path() && !createDirectories(path.parent_path())) return false;
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path tmp = path;
    tmp += ".fgd-tmp-" + std::to_string(now);
    if (!writeFile(tmp, data, false)) return false;
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) {
        // Windows does not replace an existing target with rename; remove then retry.
        std::error_code ec2;
        fs::remove(path, ec2);
        fs::rename(tmp, path, ec2);
        if (ec2) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    return true;
}

bool copyFile(const fs::path& from, const fs::path& to, bool overwrite) {
    std::error_code ec;
    if (to.has_parent_path()) createDirectories(to.parent_path());
    const auto opts = overwrite ? fs::copy_options::overwrite_existing : fs::copy_options::none;
    return fs::copy_file(from, to, opts, ec) && !ec;
}

bool removeFile(const fs::path& path) {
    std::error_code ec;
    return fs::remove(path, ec);
}

bool removeTree(const fs::path& path) {
    std::error_code ec;
    fs::remove_all(path, ec);
    return !ec;
}

std::string sha256File(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    Sha256 hasher;
    char buffer[64 * 1024];
    while (in) {
        in.read(buffer, sizeof(buffer));
        const std::streamsize got = in.gcount();
        if (got > 0) hasher.update(buffer, static_cast<size_t>(got));
    }
    return hasher.hexDigest();
}

std::string formatBytes(uint64_t bytes) {
    return str::formatBytes(bytes);
}

std::string expandUser(const std::string& input) {
    if (input.empty() || input[0] != '~') return input;
    const char* home = std::getenv("HOME");
#ifdef _WIN32
    if (!home) home = std::getenv("USERPROFILE");
#endif
    if (!home) return input;
    if (input.size() == 1) return home;
    if (input[1] == '/') return std::string(home) + input.substr(1);
    return std::string(home) + input.substr(1);
}

std::vector<fs::path> listDirectory(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
        out.push_back(entry.path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<fs::path> listFilesRecursive(const fs::path& dir, int maxDepth,
                                         const std::vector<std::string>& extensions) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return out;

    fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        if (it.depth() > maxDepth) {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_symlink(ec)) continue;
        if (!it->is_regular_file(ec)) continue;
        if (!extensions.empty()) {
            const std::string ext = str::lower(it->path().extension().string());
            bool wanted = false;
            for (const auto& allowed : extensions) {
                if (str::lower(allowed) == ext) {
                    wanted = true;
                    break;
                }
            }
            if (!wanted) continue;
        }
        out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace fgd::fsutil
