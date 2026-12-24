#include "setup/manifest.hpp"
#include <algorithm>

namespace setup {
namespace {
char lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
bool digit(char c) noexcept { return c >= '0' && c <= '9'; }

std::string_view trim(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

bool version_text(std::string_view v) noexcept {
    if (v.empty() || v.size() > 32 || !digit(v.front()) || !digit(v.back())) return false;
    for (std::size_t i = 0; i < v.size(); ++i)
        if (!digit(v[i]) && (v[i] != '.' || v[i - 1] == '.')) return false;
    return true;
}

bool boolean(std::string_view v, bool &out) noexcept {
    if (v != "true" && v != "false") return false;
    out = v == "true";
    return true;
}

bool ends_with(std::string_view s, std::string_view end) noexcept {
    return s.size() >= end.size() && same_path(s.substr(s.size() - end.size()), end);
}
}

bool same_path(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const char x = a[i] == '/' ? '\\' : lower(a[i]);
        const char y = b[i] == '/' ? '\\' : lower(b[i]);
        if (x != y) return false;
    }
    return true;
}

bool safe_id(std::string_view id) noexcept {
    if (id.empty() || id.size() > 64 || id.front() == '.' || id.back() == '.') return false;
    return std::all_of(id.begin(), id.end(), [](char c) {
        return digit(c) || (lower(c) >= 'a' && lower(c) <= 'z') || c == '.' || c == '-' || c == '_';
    });
}

bool safe_name(std::string_view n) noexcept {
    if (n.empty() || n.size() > 120 || n.back() == '.' || n.back() == ' ' || n == "." || n == "..") return false;
    return std::all_of(n.begin(), n.end(), [](char c) {
        return static_cast<unsigned char>(c) >= 32 && std::string_view("\\/:*?\"<>|").find(c) == std::string_view::npos;
    });
}

bool safe_relative_path(std::string_view p) noexcept {
    if (p.empty() || p.size() > 200) return false;
    std::size_t begin = 0;
    for (std::size_t i = 0; i <= p.size(); ++i)
        if (i == p.size() || p[i] == '\\' || p[i] == '/') {
            if (!safe_name(p.substr(begin, i - begin))) return false;
            begin = i + 1;
        }
    return true;
}

int compare_versions(std::string_view a, std::string_view b) noexcept {
    auto next = [](std::string_view &s) noexcept {
        unsigned long long n = 0;
        while (!s.empty() && digit(s.front())) {
            if (n < 1000000000ULL) n = n * 10 + static_cast<unsigned>(s.front() - '0');
            s.remove_prefix(1);
        }
        if (!s.empty()) s.remove_prefix(1);
        return n;
    };
    while (!a.empty() || !b.empty()) {
        const auto x = next(a), y = next(b);
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

bool parse(std::string_view text, Manifest &m, std::string &error) {
    m = {};
    if (text.size() > 1024 * 1024 || text.find('\0') != std::string_view::npos) {
        error = "manifiesto demasiado grande o binario";
        return false;
    }
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
    std::string section;
    std::vector<std::string> seen;
    unsigned line_number = 0;
    auto fail = [&](const char *why) {
        error = "linea " + std::to_string(line_number) + ": " + why;
        return false;
    };
    while (!text.empty()) {
        ++line_number;
        const auto end = text.find('\n');
        auto line = trim(text.substr(0, end));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (line.empty() || line.front() == '#') continue;
        if (line.front() == '[') {
            if (line.back() != ']') return fail("seccion sin cerrar");
            section = std::string(line.substr(1, line.size() - 2));
            seen.clear();
            if (section == "file") m.files.emplace_back();
            else if (section == "shortcut") m.shortcuts.emplace_back();
            else if (section == "autostart") m.autostarts.emplace_back();
            else if (section == "service") m.services.emplace_back();
            else if (section == "require") m.requirements.emplace_back();
            else if (section != "product") return fail("seccion desconocida");
            continue;
        }
        const auto equals = line.find('=');
        if (equals == std::string_view::npos) return fail("se esperaba clave = valor");
        const std::string key(trim(line.substr(0, equals)));
        const std::string value(trim(line.substr(equals + 1)));
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) return fail("clave repetida");
        seen.push_back(key);
        std::string *target = nullptr;
        if (section == "product") {
            if (key == "id") target = &m.id;
            else if (key == "name") target = &m.name;
            else if (key == "version") target = &m.version;
            else if (key == "publisher") target = &m.publisher;
            else if (key == "arch") target = &m.arch;
            else if (key == "min_build") {
                if (value.empty() || value.size() > 6 || !std::all_of(value.begin(), value.end(), digit))
                    return fail("min_build no valido");
                m.min_build = static_cast<unsigned>(std::stoul(value));
                continue;
            }
        } else if (section == "file") {
            auto &f = m.files.back();
            if (key == "source") target = &f.source;
            else if (key == "dest") target = &f.dest;
            else if (key == "sha256") target = &f.sha256;
            else if (key == "signed") {
                if (!boolean(value, f.require_signature)) return fail("se esperaba true o false");
                continue;
            }
        } else if (section == "shortcut") {
            auto &s = m.shortcuts.back();
            if (key == "name") target = &s.name;
            else if (key == "target") target = &s.target;
            else if (key == "location") target = &s.location;
        } else if (section == "autostart") {
            auto &a = m.autostarts.back();
            if (key == "name") target = &a.name;
            else if (key == "target") target = &a.target;
            else if (key == "elevated") {
                if (!boolean(value, a.elevated)) return fail("se esperaba true o false");
                continue;
            }
        } else if (section == "service") {
            auto &s = m.services.back();
            if (key == "name") target = &s.name;
            else if (key == "display") target = &s.display;
            else if (key == "binary") target = &s.binary;
            else if (key == "start") target = &s.start;
        } else if (section == "require") {
            auto &r = m.requirements.back();
            if (key == "id") target = &r.id;
            else if (key == "min_version") target = &r.min_version;
        }
        if (!target) return fail("clave desconocida");
        *target = value;
    }
    return validate(m, error);
}

bool validate(const Manifest &m, std::string &error) {
    auto fail = [&](const std::string &why) { error = why; return false; };
    if (!safe_id(m.id)) return fail("id no valido");
    if (!safe_name(m.name)) return fail("name no valido");
    if (!version_text(m.version)) return fail("version no valida");
    if (!safe_name(m.publisher)) return fail("publisher no valido");
    if (m.arch != "x64") return fail("solo se admite arch = x64");
    if (m.files.empty()) return fail("sin archivos");
    auto installed = [&](const std::string &path) {
        return std::any_of(m.files.begin(), m.files.end(), [&](const File &f) { return same_path(f.dest, path); });
    };
    for (std::size_t i = 0; i < m.files.size(); ++i) {
        const File &f = m.files[i];
        if (!safe_relative_path(f.source) || !safe_relative_path(f.dest)) return fail("ruta no permitida");
        if (same_path(f.dest, "NexusSetup.exe") || same_path(f.dest, "installed.nxm") ||
            same_path(f.dest, "journal.nxj") || ends_with(f.dest, ".nxold") || ends_with(f.dest, ".nxnew"))
            return fail("nombre reservado: " + f.dest);
        if (f.sha256.size() != 64 || !std::all_of(f.sha256.begin(), f.sha256.end(), [](char c) {
                return digit(c) || (lower(c) >= 'a' && lower(c) <= 'f');
            }))
            return fail("sha256 no valido: " + f.dest);
        for (std::size_t j = 0; j < i; ++j)
            if (same_path(m.files[j].dest, f.dest)) return fail("destino repetido: " + f.dest);
    }
    for (const auto &s : m.shortcuts)
        if (!safe_name(s.name) || !installed(s.target) || (s.location != "startmenu" && s.location != "desktop"))
            return fail("acceso directo no valido");
    for (const auto &a : m.autostarts)
        if (!safe_id(a.name) || !installed(a.target)) return fail("inicio automatico no valido");
    for (const auto &s : m.services)
        if (!safe_id(s.name) || !safe_name(s.display) || !installed(s.binary) ||
            (s.start != "auto" && s.start != "manual"))
            return fail("servicio no valido");
    for (const auto &r : m.requirements)
        if (!safe_id(r.id) || !version_text(r.min_version)) return fail("requisito no valido");
    return true;
}
}
