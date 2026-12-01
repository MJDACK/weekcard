# Build WeekCard (C++ / Win32 + GDI+)
# 用 MinGW-w64 的 g++；也可以自己换成 MSVC（cl.exe），链接 gdiplus/comctl32/comdlg32/shell32。
# 用法： powershell -ExecutionPolicy Bypass -File build.ps1

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$src = Join-Path $root "src"
$out = Join-Path $root "WeekCard.exe"

$gxx = "C:\mingw64\bin\g++.exe"
if (-not (Test-Path $gxx)) {
    $cmd = Get-Command g++.exe -ErrorAction SilentlyContinue
    if ($cmd) { $gxx = $cmd.Source } else { throw "g++.exe not found (install MinGW-w64 or edit this script)" }
}

$files = @("main.cpp", "model.cpp", "ics.cpp", "settings.cpp") | ForEach-Object { Join-Path $src $_ }

# 先关掉正在跑的实例，否则 exe 被占用
Get-Process WeekCard -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400

& $gxx -std=c++17 -O2 -municode -mwindows -s -static -static-libgcc -static-libstdc++ -o $out `
    @files `
    -lgdiplus -lcomctl32 -lcomdlg32 -lole32 -luuid -lshell32 -lshlwapi
if ($LASTEXITCODE -ne 0) { throw "build failed" }

$f = Get-Item $out
Write-Host ("built: {0}  {1:N0} KB" -f $f.Name, ($f.Length / 1KB))
