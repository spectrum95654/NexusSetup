# Rellena los SHA-256 de una plantilla y escribe package.nxm en la carpeta de archivos.
param([Parameter(Mandatory)][string]$Template, [Parameter(Mandatory)][string]$Payload, [switch]$Embed)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $Payload).ProviderPath
$resources = @('#pragma code_page(65001)', ('900 RCDATA "{0}/package.nxm"' -f $root.Replace('\','/')))
$id = 1000
$source = $null
$lines = foreach ($line in Get-Content -LiteralPath $Template -Encoding UTF8) {
    if ($line -match '^\s*source\s*=\s*(.+?)\s*$') {
        $source = $Matches[1]
        if ($Embed) {
            $path = [IO.Path]::GetFullPath((Join-Path $root $source))
            if (!$path.StartsWith(($root.TrimEnd('\') + '\'), [StringComparison]::OrdinalIgnoreCase) -or
                !(Test-Path -LiteralPath $path -PathType Leaf) -or $id -gt 65535) {
                throw "Invalid payload: $source"
            }
            $resources += ('{0} RCDATA "{1}"' -f $id, $path.Replace('\','/'))
            $id++
        }
    }
    if ($line -match '^\s*sha256\s*=\s*@SHA256@\s*$') {
        $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $Payload $source)).Hash.ToLower()
        "sha256 = $hash"
    } else { $line }
}
$lines | Set-Content -LiteralPath (Join-Path $Payload 'package.nxm') -Encoding UTF8

if ($Embed) {
    if ($id -eq 1000) { throw "Empty payload" }
    $resources | Set-Content -LiteralPath (Join-Path $root 'package.rc') -Encoding UTF8
}
