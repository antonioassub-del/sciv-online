# Git on Windows without symlink support checks out symlinks as tiny text files
# holding the target path. Ask git for the exact symlink entries (mode 120000)
# in the repo and all submodules, and replace each with a copy of its target.
param([string]$Repo)
$repos = @((Resolve-Path $Repo).Path)
$subs = git -C $Repo submodule foreach --recursive --quiet 'echo "$toplevel/$sm_path"'
foreach ($s in $subs) { if ($s) { $repos += ($s -replace '/', '\') } }
$links = @()
foreach ($r in $repos) {
  git -C $r ls-files -s 2>$null | Where-Object { $_ -like '120000 *' } | ForEach-Object {
    $links += (Join-Path $r (($_ -split "`t", 2)[1] -replace '/', '\'))
  }
}
"symlinks encontrados: $($links.Count)"
for ($pass = 0; $pass -lt 3; $pass++) {
  foreach ($l in $links) {
    if (-not (Test-Path -LiteralPath $l -PathType Leaf)) { continue }
    $item = Get-Item -LiteralPath $l -Force
    if ($item.Length -ge 400) { continue }
    $t = [IO.File]::ReadAllText($l).Trim()
    $target = [IO.Path]::GetFullPath((Join-Path $item.DirectoryName $t))
    if (Test-Path -LiteralPath $target -PathType Leaf) {
      if ((Get-Item -LiteralPath $target).Length -ne $item.Length) { Copy-Item -LiteralPath $target -Destination $l -Force }
    } elseif ((Test-Path -LiteralPath $target -PathType Container) -and -not ($l.ToLower().StartsWith($target.ToLower().TrimEnd('\') + '\'))) {
      Remove-Item -LiteralPath $l -Force
      Copy-Item -LiteralPath $target -Destination $l -Recurse -Force
    }
  }
}
"symlinks corrigidos"
exit 0
