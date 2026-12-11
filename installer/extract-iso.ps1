# Extracts an Xbox 360 game ISO into the game folder with extract-xiso
# (https://github.com/XboxDev/extract-xiso), downloaded on first use.
param([Parameter(Mandatory)][string]$Iso, [Parameter(Mandatory)][string]$Dest,
      [Parameter(Mandatory)][string]$ToolDir)
$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
New-Item -ItemType Directory -Force -Path $ToolDir | Out-Null
$exe = Join-Path $ToolDir 'extract-xiso.exe'
if (-not (Test-Path $exe)) {
  Write-Host '    Downloading extract-xiso...'
  $rel = Invoke-RestMethod -Uri 'https://api.github.com/repos/XboxDev/extract-xiso/releases/latest' `
           -Headers @{ 'User-Agent' = 'sciv-online' }
  $asset = $rel.assets | Where-Object { $_.name -match 'win' -and $_.name -match '64' -and $_.name -match '\.zip$' } |
           Select-Object -First 1
  if (-not $asset) { $asset = $rel.assets | Where-Object { $_.name -match 'win' -and $_.name -match '\.zip$' } | Select-Object -First 1 }
  if (-not $asset) { throw 'No Windows build of extract-xiso found in the latest release.' }
  $zip = Join-Path $ToolDir 'extract-xiso.zip'
  Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $zip -UseBasicParsing
  $tmp = Join-Path $ToolDir 'x'
  if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
  Expand-Archive -Path $zip -DestinationPath $tmp
  $found = Get-ChildItem -Path $tmp -Recurse -Filter 'extract-xiso.exe' | Select-Object -First 1
  if (-not $found) { throw 'extract-xiso.exe not found in the downloaded package.' }
  Copy-Item $found.FullName $exe
}
$out = Join-Path $Dest '_sciv_iso'
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
Write-Host "    Extracting $([IO.Path]::GetFileName($Iso)) (several minutes)..."
& $exe -x -d $out $Iso
if ($LASTEXITCODE -ne 0) { throw "extract-xiso failed (code $LASTEXITCODE)." }
$xex = Get-ChildItem -Path $out -Recurse -Filter 'default.xex' | Select-Object -First 1
if (-not $xex) { throw 'This ISO has no default.xex. Is it the Soulcalibur IV Xbox 360 disc?' }
# Move the game files next to the ISO (same drive: instant). Keeps files the player already has there.
Get-ChildItem -Path $xex.DirectoryName -Force | ForEach-Object {
  $target = Join-Path $Dest $_.Name
  if (-not (Test-Path $target)) { Move-Item -LiteralPath $_.FullName -Destination $target }
}
Remove-Item -Recurse -Force $out
Write-Host '    ISO extracted.'
