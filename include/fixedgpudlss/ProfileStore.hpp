#pragma once

#include "fixedgpudlss/Json.hpp"
#include "fixedgpudlss/Types.hpp"

#include <filesystem>
#include <string>
#include <vector>

// ProfileStore — contract only; the corresponding unit under src/ carries the implementation.
namespace fgd {

struct Profile {
    std::string id;
    std::string name;
    std::string description;
    std::string category;
    std::vector<FixAction> actions;
};

class ProfileStore {
public:
    ProfileStore();

    void reload();
    const std::vector<Profile>& all() const { return profiles_; }
    const Profile* find(const std::string& id) const;

    static bool parseProfile(const Json& root, Profile& out, std::string* error = nullptr);

private:
    std::vector<Profile> profiles_;
    void loadBuiltinFallbacks();
    bool loadFromDirectory(const std::filesystem::path& dir, std::vector<std::string>* warnings = nullptr);
};

} // namespace fgd
