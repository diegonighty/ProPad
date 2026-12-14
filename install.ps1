# Copia ProPad.exe a una carpeta permanente, crea el acceso en el menu Inicio y lo abre.
$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot 'build\ProPad.exe'
$target = Join-Path $env:LOCALAPPDATA 'Programs\ProPad'
$exe = Join-Path $target 'ProPad.exe'

if (Get-Process ProPad -ErrorAction SilentlyContinue) {
    if (Test-Path $exe) { Start-Process $exe -ArgumentList '--exit' -Wait }
    Wait-Process -Name ProPad -Timeout 10 -ErrorAction SilentlyContinue
}
New-Item -ItemType Directory -Force $target | Out-Null
Copy-Item $source $exe -Force
# El codigo fuente va junto al programa para poder recompilarlo despues.
$code = Join-Path $target 'source'
if ($PSScriptRoot -ne $code) {
    New-Item -ItemType Directory -Force $code | Out-Null
    foreach ($item in 'src', 'tests', 'build.ps1', 'install.ps1', 'README.md') {
        Copy-Item (Join-Path $PSScriptRoot $item) $code -Recurse -Force
    }
}

$shell = New-Object -ComObject WScript.Shell
$link = $shell.CreateShortcut((Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\ProPad.lnk'))
$link.TargetPath = $exe
$link.Save()

Start-Process $exe
Start-Sleep -Seconds 4
Get-Process ProPad | ForEach-Object { "ProPad abierto. PID $($_.Id), memoria privada $([math]::Round($_.PrivateMemorySize64/1MB,1)) MB" }
Write-Host "Instalado en $exe"
