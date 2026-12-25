# NexusSetup

Instalador universal basado en manifiestos declarativos. v0.2.0: sin compilar ni probar.

## Ecosistema Nexus

- Repositorio: [NexusSetup](https://github.com/spectrum95654/NexusSetup)
- Dependencias directas: [NexusUI](https://github.com/spectrum95654/NexusUI), [GDIEngine](https://github.com/spectrum95654/GDIEngine)
- Relacionados: [PredatorNative](https://github.com/spectrum95654/PredatorNative), [NexusControl](https://github.com/spectrum95654/NexusControl), [NexusEngine](https://github.com/spectrum95654/NexusEngine)

## Instalador de un solo ejecutable

El flujo de cada aplicación compila primero el programa y después NexusSetup. La compilación independiente de este repositorio sigue generando el instalador genérico. Para crear el instalador de NexusControl desde la carpeta que contiene los repositorios, coloque NexusControl.exe en payload y ejecute en PowerShell 7 para Windows.

```powershell
./NexusSetup/tools/make-package.ps1 -Template NexusSetup/manifests/nexuscontrol.nxm -Payload payload -Embed
cmake -S NexusSetup -B setup-build -G "Visual Studio 17 2022" -A x64 "-DNEXUS_SETUP_PACKAGE_RC=$PWD/payload/package.rc"
cmake --build setup-build --config Release --target NexusSetup --parallel
Copy-Item setup-build/Release/NexusSetup.exe NexusControl_Setup_x64.exe
```

Distribuya solo el último EXE. El recurso 900 contiene el manifiesto y los recursos a partir de 1000 contienen los archivos en orden. Regenere el paquete al cambiar los binarios. Se verifica el SHA-256 de cada archivo antes de activarlo. La copia instalada de NexusSetup.exe también contiene los recursos y ocupa espacio adicional. No se requieren scripts en el equipo de destino.

## Uso con manifiesto externo

1. Ponga en una carpeta los archivos de la aplicación y `NexusSetup.exe`.
2. Genere el manifiesto: `tools/make-package.ps1 -Template manifests/nexuscontrol.nxm -Payload <carpeta>`
3. Ejecute `NexusSetup.exe` (usa `package.nxm`). Desinstalar: `NexusSetup.exe uninstall <id>`.

## Manifiesto

| Sección | Claves |
|---|---|
| `[product]` | id, name, version, publisher, arch, min_build |
| `[file]` | source, dest, sha256, signed |
| `[shortcut]` | name, target, location (startmenu o desktop) |
| `[autostart]` | name, target, elevated |
| `[service]` | name, display, binary, start (auto o manual) |
| `[require]` | id, min_version |

## Seguridad y límites

- Los hashes dan integridad, no autenticidad: el manifiesto no está firmado. Use `signed = true` con binarios Authenticode.
- No ejecuta comandos ni scripts del manifiesto.
- Instala en `Program Files\NexusApps\<id>`; la desinstalación conserva los archivos que no instaló. Registro: `ProgramData\NexusSetup\setup.log`.
- La ventana se centra en el monitor del puntero. Incluye progreso y opciones de accesos directos e inicio según el producto. Quedan pendientes la firma del manifiesto y la descarga de paquetes.
- La plantilla de PredatorNative no configura su residente ni migra una instalación del instalador anterior.
