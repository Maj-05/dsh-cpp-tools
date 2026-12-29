# Pocket Tools 统一构建脚本
# 使用 winget 安装的 MinGW-W64 (GCC 16.2)
$ErrorActionPreference = 'Stop'
$g = Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Packages\BrechtSanders.WinLibs.POSIX.UCRT.LLVM_Microsoft.Winget.Source_8wekyb3d8bbwe\mingw64\bin\g++.exe'
if (-not (Test-Path -LiteralPath $g -PathType Leaf)) {
  $g = (Get-Command g++.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
}
& $g --version
$root = $PSScriptRoot
$inc = Join-Path $root 'common\include'
$common = @(
  (Join-Path $root 'common\src\json.cpp'),
  (Join-Path $root 'common\src\mcp.cpp'),
  (Join-Path $root 'common\src\util.cpp')
)

$apps = @(
  @{ Name='pocket-search';  Src=(Join-Path $root 'apps\search\main.cpp') },
  @{ Name='pocket-binaria'; Src=(Join-Path $root 'apps\binaria\main.cpp') },
  @{ Name='pocket-convert'; Src=(Join-Path $root 'apps\convert\main.cpp') }
)

foreach ($app in $apps) {
  if (-not (Test-Path $app.Src)) { Write-Host "SKIP $($app.Name): source not ready"; continue }
  $out = Join-Path $root "$($app.Name).exe"
  Write-Host "Building $($app.Name)..."
  & $g -std=c++20 -O2 -I $inc $app.Src $common -o $out 2>&1
  if ($LASTEXITCODE -ne 0) { throw "Build failed: $($app.Name)" }
  Write-Host "  -> $out ($((Get-Item $out).Length) bytes)"
}

# 复制运行时 DLL，保证 exe 可独立运行
$bin = Split-Path $g
Get-ChildItem $bin -Filter '*.dll' | Where-Object { $_.Name -match 'libstdc\+\+|libgcc|libwinpthread|libssp' } |
  ForEach-Object { Copy-Item $_.FullName (Join-Path $root $_.Name) -Force }
Write-Host "Runtime DLLs copied. Build complete."
