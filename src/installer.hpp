#pragma once
#include "setup/manifest.hpp"
#include <windows.h>
#include <filesystem>
#include <string>

// Operaciones de Windows. Requiere un proceso elevado y COM inicializado.
namespace setup {
std::wstring widen(const std::string &utf8);
bool load_manifest(const std::filesystem::path &file, Manifest &m, std::wstring &error);
std::filesystem::path install_directory(const std::string &id);
std::string installed_version(const std::string &id);
// Instala, actualiza o repara. No acepta una versión anterior a la instalada.
bool install(const Manifest &m, const std::filesystem::path &package_file, std::wstring &error, HWND reporter=nullptr);
bool uninstall(const std::string &id, std::wstring &error);
}
