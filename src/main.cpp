// NexusSetup [manifiesto] | NexusSetup uninstall <id>
#include "installer.hpp"
#include <stdexcept>
#include "wizard.hpp"
#include "nexus/ui/dialogs.hpp"
#include <objbase.h>
#include <shellapi.h>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetProcessDPIAware();
    const HANDLE gate = CreateMutexW(nullptr, FALSE, L"Global\\NexusSetup");
    if (!gate || GetLastError() == ERROR_ALREADY_EXISTS) return 3;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 2;
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int result = 2;
    try {
        std::wstring error;
        if (!argv) {
            result = 2;
        } else if (argc == 3 && std::wstring(argv[1]) == L"uninstall") {
            std::string id;
            for (const wchar_t *p = argv[2]; *p; ++p) id += *p < 128 ? static_cast<char>(*p) : '?';
            if (!nexus::ui::confirm(L"Desinstalar", L"¿Desinstalar " + std::wstring(argv[2]) + L"?")) {
                result = 1;
            } else if (setup::uninstall(id, error)) {
                nexus::ui::notify(L"Desinstalación", L"Producto desinstalado. Sus datos se conservan.");
                result = 0;
            } else {
                nexus::ui::notify(L"Error", error, true);
            }
        } else {
#ifdef NEXUS_SETUP_EMBEDDED
            // An embedded installer never accepts a replacement manifest from disk.
            const std::filesystem::path package{};
#else
            wchar_t self[32768]{};
            GetModuleFileNameW(nullptr, self, 32768);
            const std::filesystem::path package =
                argc > 1 ? std::filesystem::absolute(argv[1])
                         : std::filesystem::path(self).parent_path() / L"package.nxm";
#endif
            setup::Manifest m;
            if (!setup::load_manifest(package, m, error)) {
                nexus::ui::notify(L"Error", error, true);
            } else {
                const std::string current = setup::installed_version(m.id);
                const wchar_t *action = current.empty() ? L"Instalar" : current == m.version ? L"Reparar" : L"Actualizar";
                result=setup::Wizard{}.run(m,package,action);
            }
        }
    } catch (...) {
        nexus::ui::notify(L"Error", L"Error inesperado.", true);
    }
    if (argv) LocalFree(argv);
    CoUninitialize();
    CloseHandle(gate);
    return result;
}
