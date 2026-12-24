#pragma once
#include <string>
#include <string_view>
#include <vector>

// Manifiesto declarativo (portable, UTF-8). No admite comandos ni scripts.
namespace setup {
struct File { std::string source, dest, sha256; bool require_signature = false; };
struct Shortcut { std::string name, target, location = "startmenu"; };
struct Autostart { std::string name, target; bool elevated = false; };
struct Service { std::string name, display, binary, start = "auto"; };
struct Requirement { std::string id, min_version; };

struct Manifest {
    std::string id, name, version, publisher, arch = "x64";
    unsigned min_build = 0;
    std::vector<File> files;
    std::vector<Shortcut> shortcuts;
    std::vector<Autostart> autostarts;
    std::vector<Service> services;
    std::vector<Requirement> requirements;
};

bool parse(std::string_view text, Manifest &out, std::string &error);
bool validate(const Manifest &m, std::string &error);
// <0, 0, >0. Solo versiones numéricas separadas por puntos.
int compare_versions(std::string_view a, std::string_view b) noexcept;
bool safe_id(std::string_view id) noexcept;
bool safe_relative_path(std::string_view path) noexcept;
bool safe_name(std::string_view name) noexcept;
bool same_path(std::string_view a, std::string_view b) noexcept; // ASCII sin mayúsculas
}
