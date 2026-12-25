# 点击显示-蝙蝠版 · 原生 C 版 编译脚本（PowerShell 7）
# 用法：在本目录执行  pwsh -File .\build.ps1
# 依赖：MinGW-w64 gcc / windres（默认找 D:\Program_Files\mingw64\bin，否则用 PATH 里的 gcc）
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

$gcc = "D:\Program_Files\mingw64\bin\gcc.exe"
if (-not (Test-Path $gcc)) { $gcc = "gcc" }
$windres = Join-Path (Split-Path $gcc) "windres.exe"
if (-not (Test-Path $windres)) { $windres = "windres" }

New-Item -ItemType Directory -Force assets | Out-Null
if (Test-Path "..\assets\icon.ico") { Copy-Item "..\assets\icon.ico" "assets\icon.ico" -Force }

& $windres icon.rc -O coff -o icon.o
if ($LASTEXITCODE -ne 0) { throw "windres 失败" }

& $gcc -O3 -finput-charset=UTF-8 -fexec-charset=UTF-8 -s -static -mwindows `
    -o scarlet_out.exe gfx.c sprites.c fx.c main.c icon.o `
    -lgdiplus -lgdi32 -luser32 -lshell32 -ladvapi32 -lole32 -lwinmm
if ($LASTEXITCODE -ne 0) { throw "gcc 链接失败" }

# 先用 ASCII 文件名输出，再用 PowerShell 改名（MinGW gcc 直接写中文输出名会乱码）
Move-Item -LiteralPath "scarlet_out.exe" -Destination "..\点击显示-蝙蝠版.exe" -Force
Get-Item -LiteralPath "..\点击显示-蝙蝠版.exe" | Select-Object Name, Length