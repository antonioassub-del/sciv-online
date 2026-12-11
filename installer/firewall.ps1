# Lets the game and the matchmaking server receive connections through
# Windows Firewall (needed to host matches). Asks for administrator once.
param([Parameter(Mandatory)][string]$Game)
$rules = @(
  @{ Name = 'SCIV Online - game';   Program = (Join-Path $Game 'sciv.exe') },
  @{ Name = 'SCIV Online - server'; Program = (Join-Path $Game 'sciv-server.exe') }
)
function Test-Rules {
  foreach ($r in $rules) {
    $f = Get-NetFirewallRule -DisplayName $r.Name -ErrorAction SilentlyContinue |
         Get-NetFirewallApplicationFilter -ErrorAction SilentlyContinue
    if (-not $f -or ($f.Program -notcontains $r.Program)) { return $false }
  }
  return $true
}
if (Test-Rules) { Write-Host '    Firewall already allows the game.'; exit 0 }
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
           [Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) {
  Write-Host '    Windows will ask for permission to allow the game through the firewall: click Yes.'
  try {
    $p = Start-Process powershell -Verb RunAs -Wait -PassThru -ArgumentList `
           "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Game `"$Game`""
  } catch { Write-Host '    Firewall permission declined: hosting matches may not work.'; exit 0 }
  if (Test-Rules) { Write-Host '    Firewall: game and server allowed.' }
  else { Write-Host '    Firewall rules were not added: hosting matches may not work.' }
  exit 0
}
foreach ($r in $rules) {
  netsh advfirewall firewall delete rule name="$($r.Name)" | Out-Null
  netsh advfirewall firewall add rule name="$($r.Name)" dir=in action=allow program="$($r.Program)" enable=yes profile=any | Out-Null
}
exit 0
