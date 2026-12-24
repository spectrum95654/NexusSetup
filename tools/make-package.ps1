# Rellena los SHA-256 de una plantilla y escribe package.nxm en la carpeta de archivos.
param([Parameter(Mandatory)][string]$Template, [Parameter(Mandatory)][string]$Payload)
$ErrorActionPreference = 'Stop'
$source = $null
$lines = foreach ($line in Get-Content -LiteralPath $Template -Encoding UTF8) {
    if ($line -match '^\s*source\s*=\s*(.+?)\s*$') { $source = $Matches[1] }
    if ($line -match '^\s*sha256\s*=\s*@SHA256@\s*$') {
        $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $Payload $source)).Hash.ToLower()
        "sha256 = $hash"
    } else { $line }
}
$lines | Set-Content -LiteralPath (Join-Path $Payload 'package.nxm') -Encoding UTF8
