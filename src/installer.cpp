#include "installer.hpp"
#include <bcrypt.h>
#include <knownfolders.h>
#include <shlobj.h>
#include <softpub.h>
#include <wintrust.h>
#include <wrl/client.h>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace setup {
namespace {
constexpr wchar_t uninstall_root[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\NexusSetup.";

[[noreturn]] void fail(const std::wstring &why) { throw why; }

#ifdef NEXUS_SETUP_EMBEDDED
std::string_view embedded(unsigned id) {
    if (id > 65535) fail(L"Demasiados archivos en el paquete.");
    const auto module = GetModuleHandleW(nullptr);
    const auto entry = FindResourceW(module, MAKEINTRESOURCEW(id), RT_RCDATA);
    const auto handle = entry ? LoadResource(module, entry) : nullptr;
    const auto bytes = handle ? static_cast<const char *>(LockResource(handle)) : nullptr;
    const DWORD length = entry ? SizeofResource(module, entry) : 0;
    if (!bytes || !length) fail(L"Recurso de instalación vacío o ausente.");
    return {bytes, length};
}
#endif

std::string narrow(const std::wstring &w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

fs::path known_folder(REFKNOWNFOLDERID id) {
    PWSTR raw = nullptr;
    const HRESULT hr = SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw);
    fs::path path = SUCCEEDED(hr) && raw ? fs::path(raw) : fs::path();
    CoTaskMemFree(raw);
    if (path.empty()) fail(L"No se pudo resolver una carpeta del sistema.");
    return path;
}

fs::path with_suffix(const fs::path &p, const wchar_t *suffix) { return fs::path(p.wstring() + suffix); }

bool present(const fs::path &p) {
    std::error_code ec;
    return fs::exists(p, ec);
}

void move_file(const fs::path &from, const fs::path &to) {
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        fail(L"No se pudo mover (¿archivo en uso?): " + from.wstring());
}

// Los archivos en uso se eliminan en el siguiente arranque.
void discard(const fs::path &p) noexcept {
    if (!DeleteFileW(p.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND)
        MoveFileExW(p.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
}

std::string sha256(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) fail(L"No se pudo leer: " + file.wstring());
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_HASH_HANDLE hash{};
    unsigned char digest[32]{};
    std::vector<char> buffer(64 * 1024);
    bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
              BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    while (ok && in) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        ok = BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()), static_cast<ULONG>(in.gcount()), 0) >= 0;
    }
    ok = ok && !in.bad() && BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!ok) fail(L"No se pudo calcular SHA-256.");
    std::string text;
    for (unsigned char b : digest) {
        text += "0123456789abcdef"[b >> 4];
        text += "0123456789abcdef"[b & 15];
    }
    return text;
}

bool trusted_signature(const fs::path &file) noexcept {
    WINTRUST_FILE_INFO info{};
    info.cbStruct = sizeof(info);
    info.pcwszFilePath = file.c_str();
    WINTRUST_DATA data{};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &info;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG result = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
    return result == ERROR_SUCCESS;
}

// Ejecuta una herramienta de System32 con argumentos construidos aquí.
bool run_system(const wchar_t *tool, const std::wstring &arguments) {
    wchar_t system[MAX_PATH]{};
    if (!GetSystemDirectoryW(system, MAX_PATH)) return false;
    const std::wstring exe = std::wstring(system) + L"\\" + tool;
    std::wstring command = L"\"" + exe + L"\" " + arguments;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &process))
        return false;
    DWORD code = 1;
    if (WaitForSingleObject(process.hProcess, 30000) == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return code == 0;
}

fs::path shortcut_path(const Shortcut &s) {
    const auto base = known_folder(s.location == "desktop" ? FOLDERID_PublicDesktop : FOLDERID_CommonPrograms);
    return base / (widen(s.name) + L".lnk");
}

void create_shortcut(const Shortcut &s, const fs::path &root) {
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    const fs::path target = root / widen(s.target);
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        FAILED(link->SetPath(target.c_str())) || FAILED(link->SetWorkingDirectory(root.c_str())) ||
        FAILED(link.As(&file)) || FAILED(file->Save(shortcut_path(s).c_str(), TRUE)))
        fail(L"No se pudo crear el acceso directo: " + widen(s.name));
}

std::wstring task_name(const Manifest &m, const Autostart &a) {
    return L"\"NexusSetup\\" + widen(m.id) + L"\\" + widen(a.name) + L"\"";
}

void stop_service(const std::wstring &name) {
    const SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!manager) fail(L"No se pudo abrir el administrador de servicios.");
    const SC_HANDLE service = OpenServiceW(manager, name.c_str(), SERVICE_STOP | SERVICE_QUERY_STATUS);
    bool stopped = !service;
    if (service) {
        SERVICE_STATUS status{};
        ControlService(service, SERVICE_CONTROL_STOP, &status);
        for (int i = 0; i < 100 && !stopped; ++i) {
            stopped = QueryServiceStatus(service, &status) && status.dwCurrentState == SERVICE_STOPPED;
            if (!stopped) Sleep(100);
        }
        CloseServiceHandle(service);
    }
    CloseServiceHandle(manager);
    if (!stopped) fail(L"El servicio no se detuvo: " + name);
}

void configure_service(const Service &s, const fs::path &root) {
    const std::wstring name = widen(s.name), display = widen(s.display);
    const std::wstring binary = L"\"" + (root / widen(s.binary)).wstring() + L"\"";
    const DWORD start = s.start == "auto" ? SERVICE_AUTO_START : SERVICE_DEMAND_START;
    const SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CREATE_SERVICE);
    if (!manager) fail(L"No se pudo abrir el administrador de servicios.");
    SC_HANDLE service = CreateServiceW(manager, name.c_str(), display.c_str(), SERVICE_ALL_ACCESS,
                                       SERVICE_WIN32_OWN_PROCESS, start, SERVICE_ERROR_NORMAL, binary.c_str(),
                                       nullptr, nullptr, nullptr, nullptr, nullptr);
    bool ok = service != nullptr;
    if (!service && GetLastError() == ERROR_SERVICE_EXISTS) {
        service = OpenServiceW(manager, name.c_str(), SERVICE_ALL_ACCESS);
        // Solo se reconfigura un servicio que ya apunta a esta instalación.
        DWORD bytes = 0;
        if (service) QueryServiceConfigW(service, nullptr, 0, &bytes);
        std::vector<unsigned char> data(bytes);
        auto *config = reinterpret_cast<QUERY_SERVICE_CONFIGW *>(data.data());
        ok = service && bytes && QueryServiceConfigW(service, config, bytes, &bytes) &&
             _wcsicmp(config->lpBinaryPathName, binary.c_str()) == 0 &&
             ChangeServiceConfigW(service, SERVICE_WIN32_OWN_PROCESS, start, SERVICE_ERROR_NORMAL, binary.c_str(),
                                  nullptr, nullptr, nullptr, nullptr, nullptr, display.c_str());
    }
    if (ok && start == SERVICE_AUTO_START)
        ok = StartServiceW(service, 0, nullptr) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING;
    if (service) CloseServiceHandle(service);
    CloseServiceHandle(manager);
    if (!ok) fail(L"No se pudo configurar el servicio: " + name);
}

void delete_service(const std::wstring &name, const std::wstring &binary) noexcept {
    const SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!manager) return;
    if (const SC_HANDLE service = OpenServiceW(manager, name.c_str(), SERVICE_QUERY_CONFIG | DELETE)) {
        alignas(QUERY_SERVICE_CONFIGW) unsigned char data[8192];
        auto *config = reinterpret_cast<QUERY_SERVICE_CONFIGW *>(data);
        DWORD bytes = 0;
        if (QueryServiceConfigW(service, config, sizeof(data), &bytes) &&
            _wcsicmp(config->lpBinaryPathName, binary.c_str()) == 0)
            DeleteService(service);
        CloseServiceHandle(service);
    }
    CloseServiceHandle(manager);
}

bool owns_service(const std::wstring &name, const std::wstring &binary) noexcept {
    bool owned = false;
    const SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!manager) return false;
    if (const SC_HANDLE service = OpenServiceW(manager, name.c_str(), SERVICE_QUERY_CONFIG)) {
        alignas(QUERY_SERVICE_CONFIGW) unsigned char data[8192];
        auto *config = reinterpret_cast<QUERY_SERVICE_CONFIGW *>(data);
        DWORD bytes = 0;
        owned = QueryServiceConfigW(service, config, sizeof(data), &bytes) &&
                _wcsicmp(config->lpBinaryPathName, binary.c_str()) == 0;
        CloseServiceHandle(service);
    }
    CloseServiceHandle(manager);
    return owned;
}

std::wstring service_command(const Service &s, const fs::path &root) {
    return L"\"" + (root / widen(s.binary)).wstring() + L"\"";
}

void set_value(HKEY key, const wchar_t *name, const std::wstring &value) {
    if (RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE *>(value.c_str()),
                       static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) != ERROR_SUCCESS)
        fail(L"No se pudo escribir el registro.");
}

void register_product(const Manifest &m, const fs::path &root) {
    HKEY key{};
    const std::wstring path = uninstall_root + widen(m.id);
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr,
                        &key, nullptr) != ERROR_SUCCESS)
        fail(L"No se pudo registrar el producto.");
    try {
        set_value(key, L"DisplayName", widen(m.name));
        set_value(key, L"DisplayVersion", widen(m.version));
        set_value(key, L"Publisher", widen(m.publisher));
        set_value(key, L"InstallLocation", root.wstring());
        set_value(key, L"UninstallString",
                  L"\"" + (root / L"NexusSetup.exe").wstring() + L"\" uninstall " + widen(m.id));
    } catch (...) {
        RegCloseKey(key);
        throw;
    }
    RegCloseKey(key);
}

void apply_integration(const Manifest &m, const fs::path &root) {
    for (const auto &s : m.services) configure_service(s, root);
    for (const auto &s : m.shortcuts) create_shortcut(s, root);
    for (const auto &a : m.autostarts) {
        const std::wstring arguments = L"/Create /F /SC ONLOGON /TN " + task_name(m, a) + L" /TR \"\\\"" +
                                       (root / widen(a.target)).wstring() + L"\\\"\"" +
                                       (a.elevated ? L" /RL HIGHEST" : L" /RL LIMITED");
        if (!run_system(L"schtasks.exe", arguments)) fail(L"No se pudo crear el inicio automático.");
    }
    register_product(m, root);
}

void remove_integration(const Manifest &m, const fs::path &root) noexcept {
    try {
        for (const auto &s : m.services) {
            const std::wstring name = widen(s.name), command = service_command(s, root);
            if (!owns_service(name, command)) continue;
            try { stop_service(name); } catch (...) {}
            delete_service(name, command);
        }
        for (const auto &s : m.shortcuts) DeleteFileW(shortcut_path(s).c_str());
        for (const auto &a : m.autostarts) run_system(L"schtasks.exe", L"/Delete /F /TN " + task_name(m, a));
        RegDeleteKeyExW(HKEY_LOCAL_MACHINE, (uninstall_root + widen(m.id)).c_str(), KEY_WOW64_64KEY, 0);
    } catch (...) {}
}

// Diario: "R ruta" (había un archivo) o "N ruta" (nuevo). Borrarlo confirma.
void recover(const fs::path &root) {
    const fs::path journal = root / L"journal.nxj";
    std::ifstream in(journal, std::ios::binary);
    if (!in) { if(present(journal)) fail(L"Diario inaccesible."); return; }
    std::string line;
    while (std::getline(in, line)) {
        if (line.size() < 3 || !safe_relative_path(std::string_view(line).substr(2))) continue;
        const fs::path dest = root / widen(line.substr(2));
        const fs::path old = with_suffix(dest, L".nxold");
        if (present(old)) move_file(old, dest);
        else if (line[0] == 'N') discard(dest);
    }
    if(in.bad()) fail(L"Error al leer el diario.");
    in.close();
    if(!DeleteFileW(journal.c_str())) fail(L"No se pudo cerrar la recuperación.");
}

void write_journal(const fs::path &root, const std::string &text) {
    const HANDLE file = CreateFileW((root / L"journal.nxj").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (file == INVALID_HANDLE_VALUE) fail(L"No se pudo crear el diario de recuperación.");
    DWORD written = 0;
    const bool ok = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
                    written == text.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (!ok) fail(L"No se pudo escribir el diario de recuperación.");
}

void log_line(const std::string &id, const std::wstring &message) noexcept {
    try {
        const fs::path dir = known_folder(FOLDERID_ProgramData) / L"NexusSetup";
        fs::create_directories(dir);
        std::ofstream out(dir / L"setup.log", std::ios::app | std::ios::binary);
        SYSTEMTIME t{};
        GetLocalTime(&t);
        out << t.wYear << '-' << t.wMonth << '-' << t.wDay << ' ' << t.wHour << ':' << t.wMinute << ' ' << id << ' '
            << narrow(message) << "\r\n";
    } catch (...) {}
}

void check_requirements(const Manifest &m) {
    using RtlGetVersionFn = LONG(WINAPI *)(OSVERSIONINFOW *);
    const auto query = reinterpret_cast<RtlGetVersionFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
    OSVERSIONINFOW os{};
    os.dwOSVersionInfoSize = sizeof(os);
    if (!query || query(&os) != 0 || os.dwBuildNumber < m.min_build)
        fail(L"Esta versión de Windows no cumple los requisitos.");
    for (const auto &r : m.requirements) {
        const std::string have = installed_version(r.id);
        if (have.empty() || compare_versions(have, r.min_version) < 0)
            fail(L"Falta la dependencia " + widen(r.id) + L" " + widen(r.min_version));
    }
}
}

std::wstring widen(const std::string &s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) fail(L"Texto UTF-8 no válido.");
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

bool load_manifest(const fs::path &file, Manifest &m, std::wstring &error) {
    try {
#ifdef NEXUS_SETUP_EMBEDDED
        if (file.empty()) {
            const auto data = embedded(900);
            std::string why;
            if (data.size() > 1024 * 1024 || !parse(data, m, why))
                fail(L"Manifiesto integrado no válido: " + widen(why));
            return true;
        }
#endif
        std::ifstream in(file, std::ios::binary);
        if (!in) fail(L"No se encontró el manifiesto: " + file.wstring());
        std::string text(1024 * 1024 + 1, '\0');
        in.read(text.data(), static_cast<std::streamsize>(text.size()));
        if(in.bad() || in.gcount()>1024*1024) fail(L"Manifiesto ilegible o demasiado grande.");
        text.resize(static_cast<std::size_t>(in.gcount()));
        std::string why;
        if (!parse(text, m, why)) fail(L"Manifiesto no válido: " + widen(why));
        return true;
    } catch (const std::wstring &why) {
        error = why;
    } catch (const std::exception &) {
        error = L"Error al leer el manifiesto.";
    }
    return false;
}

fs::path install_directory(const std::string &id) {
    if (!safe_id(id)) fail(L"Identificador no válido.");
    return known_folder(FOLDERID_ProgramFiles) / L"NexusApps" / widen(id);
}

std::string installed_version(const std::string &id) {
    if (!safe_id(id)) return {};
    wchar_t value[64]{};
    DWORD bytes = sizeof(value);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, (uninstall_root + widen(id)).c_str(), L"DisplayVersion",
                     RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, value, &bytes) != ERROR_SUCCESS)
        return {};
    return narrow(value);
}

// Registrar exactamente las opciones aceptadas. Nunca volver a copiar un manifiesto externo
// después de validar el paquete.
static std::string encode(const Manifest &m) {
    std::string s="[product]\nid="+m.id+"\nname="+m.name+"\nversion="+m.version+
        "\npublisher="+m.publisher+"\narch="+m.arch+"\nmin_build="+std::to_string(m.min_build)+"\n";
    for(auto &f:m.files) s+="[file]\nsource="+f.source+"\ndest="+f.dest+"\nsha256="+f.sha256+
        "\nsigned="+(f.require_signature?"true":"false")+"\n";
    for(auto &x:m.shortcuts) s+="[shortcut]\nname="+x.name+"\ntarget="+x.target+"\nlocation="+x.location+"\n";
    for(auto &x:m.autostarts) s+="[autostart]\nname="+x.name+"\ntarget="+x.target+"\nelevated="+(x.elevated?"true":"false")+"\n";
    for(auto &x:m.services) s+="[service]\nname="+x.name+"\ndisplay="+x.display+"\nbinary="+x.binary+"\nstart="+x.start+"\n";
    for(auto &x:m.requirements) s+="[require]\nid="+x.id+"\nmin_version="+x.min_version+"\n";
    return s;
}
bool install(const Manifest &m, const fs::path &package_file, std::wstring &error, HWND reporter) {
    fs::path root;
    std::vector<fs::path> staged;
    Manifest previous;
    bool upgrade = false, integrating = false;
    try {
        std::string why;
        if (!validate(m, why)) fail(widen(why));
        check_requirements(m);
        const std::string current = installed_version(m.id);
        if (!current.empty() && compare_versions(m.version, current) < 0)
            fail(L"Ya hay una versión más reciente instalada.");
        root = install_directory(m.id);
        fs::create_directories(root);
        recover(root);
        std::wstring ignored;
        const auto metadata=root/L"installed.nxm";
        upgrade=present(metadata);
        if(upgrade && (!load_manifest(metadata,previous,ignored) || !same_path(previous.id,m.id)))
            fail(L"El manifiesto anterior no es válido. No se modificó el producto.");
        const auto manifest_data=encode(m);
        if(manifest_data.size()>1024*1024) fail(L"Manifiesto demasiado grande.");
        auto pending=with_suffix(metadata,L".nxnew");
        staged.push_back(pending);
        std::ofstream saved(pending,std::ios::binary|std::ios::trunc);
        saved<<manifest_data;
        saved.close();
        if(!saved) fail(L"No se pudo preparar el manifiesto.");
        unsigned verified=0;

        // Se copia a la carpeta protegida y se verifica la copia, no el origen.
#ifdef NEXUS_SETUP_EMBEDDED
        if (!package_file.empty()) fail(L"Se esperaba un paquete integrado.");
        unsigned resource_id = 1000;
#else
        const fs::path source_root = package_file.parent_path();
#endif
        for (const auto &f : m.files) {
            const fs::path dest = root / widen(f.dest);
            const fs::path copy = with_suffix(dest, L".nxnew");
            fs::create_directories(dest.parent_path());
            staged.push_back(copy);
#ifdef NEXUS_SETUP_EMBEDDED
            const auto data = embedded(resource_id++);
            std::ofstream out(copy, std::ios::binary | std::ios::trunc);
            out.write(data.data(), static_cast<std::streamsize>(data.size()));
            out.close();
            if (!out) fail(L"No se pudo extraer: " + widen(f.source));
#else
            if (!CopyFileW((source_root / widen(f.source)).c_str(), copy.c_str(), FALSE))
                fail(L"No se pudo copiar: " + widen(f.source));
#endif
            std::string expected = f.sha256;
            for (char &c : expected) if (c >= 'A' && c <= 'F') c = static_cast<char>(c + 32);
            if (sha256(copy) != expected) fail(L"SHA-256 no coincide: " + widen(f.source));
            if (f.require_signature && !trusted_signature(copy)) fail(L"Firma no válida: " + widen(f.source));
            if(reporter) PostMessageW(reporter,WM_APP+41,10+60*(++verified)/m.files.size(),0);
        }

        if (upgrade)
            for (const auto &s : previous.services)
                if (owns_service(widen(s.name), service_command(s, root))) stop_service(widen(s.name));

        std::string journal;
        for (const auto &f : m.files)
            journal += (present(root / widen(f.dest)) ? "R " : "N ") + f.dest + "\n";
        journal+=upgrade ? "R installed.nxm\n" : "N installed.nxm\n";
        const auto own=root/L"NexusSetup.exe";
        const bool had_setup=present(own);
        journal+=had_setup ? "R NexusSetup.exe\n" : "N NexusSetup.exe\n";
        write_journal(root, journal);
        if(reporter) PostMessageW(reporter,WM_APP+41,75,0);
        for (const auto &f : m.files) {
            const fs::path dest = root / widen(f.dest);
            const fs::path old = with_suffix(dest, L".nxold");
            if (present(dest)) move_file(dest, old);
            move_file(with_suffix(dest, L".nxnew"), dest);
        }

        wchar_t self[32768]{};
        const DWORD length = GetModuleFileNameW(nullptr, self, 32768);

        if (!length || length >= 32768) fail(L"No se pudo localizar el instalador.");
        std::error_code ec;
        if (!fs::equivalent(self, own, ec)) {
            if(had_setup) move_file(own,with_suffix(own,L".nxold"));
            if(!CopyFileW(self,own.c_str(),TRUE)) fail(L"No se pudo copiar el desinstalador.");
        }
        if(reporter) PostMessageW(reporter,WM_APP+41,90,0);

        integrating = true;
        if (upgrade) remove_integration(previous, root);
        apply_integration(m, root);
        if(upgrade) move_file(metadata,with_suffix(metadata,L".nxold"));
        move_file(pending,metadata);
        if(!DeleteFileW((root/L"journal.nxj").c_str())) fail(L"No se pudo confirmar la instalación.");
        discard(with_suffix(metadata,L".nxold"));
        discard(with_suffix(own,L".nxold"));
        for (const auto &f : m.files) discard(with_suffix(root / widen(f.dest), L".nxold"));
        if (upgrade)
            for (const auto &f : previous.files) {
                bool kept = false;
                for (const auto &n : m.files) kept = kept || same_path(n.dest, f.dest);
                if (!kept) discard(root / widen(f.dest));
            }
        log_line(m.id, L"instalado " + widen(m.version));
        return true;
    } catch (const std::wstring &why) {
        error = why;
    } catch (const std::exception &) {
        error = L"Error del sistema de archivos.";
    }
    try {
        for (const auto &p : staged) discard(p);
        if (!root.empty()) {
            if (integrating) remove_integration(m, root);
            recover(root);
            if (upgrade) apply_integration(previous, root);
        }
    } catch (...) {
        error += L" No se pudo restaurar por completo; vuelva a ejecutar el instalador.";
    }
    log_line(m.id, L"fallo: " + error);
    return false;
}

// Solo elimina lo que se instaló; los datos creados por la aplicación se conservan.
bool uninstall(const std::string &id, std::wstring &error) {
    try {
        const fs::path root = install_directory(id);
        recover(root);
        Manifest m;
        if (!load_manifest(root / L"installed.nxm", m, error)) return false;
        if (!same_path(m.id, id)) fail(L"El manifiesto instalado no corresponde al producto.");
        for (const auto &s : m.services)
            if (owns_service(widen(s.name), service_command(s, root))) stop_service(widen(s.name));
        remove_integration(m, root);
        std::set<fs::path> folders;
        for (const auto &f : m.files) {
            const fs::path dest = root / widen(f.dest);
            discard(dest);
            for (fs::path p = dest.parent_path(); p != root && p.native().size() > root.native().size(); p = p.parent_path())
                folders.insert(p);
        }
        discard(root / L"installed.nxm");
        discard(root / L"NexusSetup.exe");
        for (auto it = folders.rbegin(); it != folders.rend(); ++it) RemoveDirectoryW(it->c_str());
        if (!RemoveDirectoryW(root.c_str()))
            MoveFileExW(root.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        log_line(id, L"desinstalado");
        return true;
    } catch (const std::wstring &why) {
        error = why;
    } catch (const std::exception &) {
        error = L"Error del sistema de archivos.";
    }
    log_line(id, L"fallo al desinstalar: " + error);
    return false;
}
}
