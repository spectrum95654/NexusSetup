# NexusSetup

Instalador universal basado en manifiestos declarativos. v0.2.0: sin compilar ni probar.

## Ecosistema Nexus

- Repositorio: [NexusSetup](https://github.com/spectrum95654/NexusSetup)
- Dependencias directas: [NexusUI](https://github.com/spectrum95654/NexusUI), [GDIEngine](https://github.com/spectrum95654/GDIEngine)
- Relacionados: [PredatorNative](https://github.com/spectrum95654/PredatorNative), [NexusControl](https://github.com/spectrum95654/NexusControl), [NexusEngine](https://github.com/spectrum95654/NexusEngine)

## Uso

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
