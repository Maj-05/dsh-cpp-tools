# MCP stdio 冒烟测试：验证 pocket-search 的 initialize/tools/list/index/search 全链路
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'pocket-search.exe'
$in = Join-Path $root '_smoke_in.txt'
$out = Join-Path $root '_smoke_out.txt'
$err = Join-Path $root '_smoke_err.txt'
$apiDir = Join-Path (Split-Path $root -Parent) 'api'

function Req($id, $method, $params) {
  @{ jsonrpc='2.0'; id=$id; method=$method; params=$params } | ConvertTo-Json -Compress -Depth 10
}
$reqs = @(
  (Req 1 'initialize' @{}),
  (Req 2 'tools/list' @{}),
  (Req 3 'tools/call' @{ name='index_dir'; arguments=@{ dir=$apiDir; exts='.txt'; maxFileKB=2000 } }),
  (Req 4 'tools/call' @{ name='search'; arguments=@{ q='lootboxItemCountMultiplier'; limit=3 } })
)
[IO.File]::WriteAllLines($in, $reqs)

$p = [System.Diagnostics.Process]::new()
$p.StartInfo.FileName = $exe
$p.StartInfo.WorkingDirectory = $root
$p.StartInfo.RedirectStandardInput = $true
$p.StartInfo.RedirectStandardOutput = $true
$p.StartInfo.RedirectStandardError = $true
$p.StartInfo.UseShellExecute = $false
$null = $p.Start()
foreach ($line in $reqs) { $p.StandardInput.WriteLine($line) }
$p.StandardInput.Close()
$stdout = $p.StandardOutput.ReadToEnd()
$stderr = $p.StandardError.ReadToEnd()
$p.WaitForExit(20000) | Out-Null

$lines = @($stdout -split "`r?`n" | Where-Object { $_.Trim() })
if ($lines.Count -ne 4) { throw "Expected 4 responses, got $($lines.Count). stderr=$stderr`nstdout=$stdout" }
$r1 = $lines[0] | ConvertFrom-Json
if ($r1.result.serverInfo.name -ne 'pocket-search') { throw 'initialize failed' }
$r2 = $lines[1] | ConvertFrom-Json
if ($r2.result.tools.Count -ne 4 -or $r2.result.tools.name -notcontains 'forget_dir') { throw 'tools/list failed' }
$r4 = $lines[3] | ConvertFrom-Json
$text = $r4.result.content[0].text
if ($text -notmatch 'Core\.members\.txt') { throw "search failed: $text" }
Write-Host "MCP smoke test PASSED (4/4 responses)"
Remove-Item $in, $out, $err -Force -ErrorAction SilentlyContinue
