<#
  precheck.ps1 - controle avant / apres packaging de Mars LFG (brief 3.35, R11).
  Lecture seule : ne modifie, ne deplace et ne supprime rien (le zip est ouvert en lecture).
  Ne montre jamais la valeur d'un token ou d'une cle.

  Avant la build (depuis la racine du repo ou n'importe ou) :
    powershell -NoProfile -ExecutionPolicy Bypass -File Project\Outils\Packaging\precheck.ps1
  Apres la build, avec le zip :
    powershell -NoProfile -ExecutionPolicy Bypass -File Project\Outils\Packaging\precheck.ps1 -Zip D:\out\ProphetieProduction_MarsLFG.zip
  Seulement le zip : ajouter -SkipConfig.
  Code de sortie : 0 si tout est OK, 1 s'il y a au moins une ligne ROUGE.
#>
param(
  [string]$Repo = '',
  [string]$Zip = '',
  [switch]$SkipConfig,
  [long]$LimitBytes = 1000000000,
  [string]$ExpectedName = 'ProphetieProduction_MarsLFG.zip'
)
$ErrorActionPreference = 'Stop'
$script:Red = 0
function Line([bool]$Ok, [string]$What) {
  if ($Ok) { Write-Host ("OK     " + $What) -ForegroundColor Green }
  else { Write-Host ("ROUGE  " + $What) -ForegroundColor Red; $script:Red++ }
}
if (-not $Repo) { $Repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path }
$proj = Join-Path $Repo 'Project'

if (-not $SkipConfig) {
  Write-Host "== Avant la build : $Repo"
  # 1. Plugins
  $up = Join-Path $proj 'MegaJam2026.uproject'
  if (-not (Test-Path $up)) { Line $false "uproject introuvable : $up" }
  else {
    $u = Get-Content $up -Raw | ConvertFrom-Json
    $nne = @($u.Plugins | Where-Object { $_.Name -eq 'NNEDenoiser' })
    Line ($nne.Count -eq 1 -and $nne[0].Enabled -eq $false) 'plugin NNEDenoiser desactive dans le uproject'
    foreach ($p in @($u.Plugins | Where-Object { $_.Enabled -eq $true })) {
      $allow = @($p.TargetAllowList)
      $editorOnly = ($allow.Count -gt 0) -and (@($allow | Where-Object { $_ -ne 'Editor' }).Count -eq 0)
      Line $editorOnly ("plugin active " + $p.Name + $(if ($editorOnly) { ' (editeur seulement)' } else { ' : aussi dans le jeu, a verifier' }))
    }
  }
  # 2. Ground2K jamais cuit
  $game = Join-Path $proj 'Config\DefaultGame.ini'
  $g = if (Test-Path $game) { Get-Content $game -Raw } else { '' }
  Line ($g -match '(?m)^\s*\+DirectoriesToNeverCook=\(Path="/Game/Site/Ground2K"\)') 'Ground2K dans DirectoriesToNeverCook (DefaultGame.ini)'
  # 3. Token AFS : presence seulement, jamais la valeur
  $eng = Join-Path $proj 'Config\DefaultEngine.ini'
  $tokenLines = @()
  if (Test-Path $eng) { $tokenLines = @(Get-Content $eng | Where-Object { $_ -match '^\s*SecurityToken\s*=\s*\S' }) }
  Line ($tokenLines.Count -eq 0) $(if ($tokenLines.Count -eq 0) { 'pas de token AFS dans Config/DefaultEngine.ini' } else { 'token AFS PRESENT dans Config/DefaultEngine.ini (SecurityToken=, valeur masquee) : le vider avant la build' })
}

if ($Zip) {
  Write-Host "== Apres la build : $Zip"
  if (-not (Test-Path $Zip)) { Line $false "zip introuvable : $Zip" }
  else {
    $f = Get-Item $Zip
    Line ($f.Name -eq $ExpectedName) ("nom du zip : " + $f.Name + $(if ($f.Name -ne $ExpectedName) { " (attendu $ExpectedName)" } else { '' }))
    $mo = [math]::Round($f.Length / 1MB, 1)
    Line ($f.Length -lt $LimitBytes) ("taille $mo Mo (" + $f.Length + " octets) contre la limite de 1 Go (" + $LimitBytes + " octets)")
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $z = [System.IO.Compression.ZipFile]::OpenRead($f.FullName)
    try {
      $names = @($z.Entries | ForEach-Object { $_.FullName.Replace('\', '/') } | Where-Object { -not $_.EndsWith('/') })
      Write-Host ("       " + $names.Count + " fichiers dans le zip")
      $checks = [ordered]@{
        'fichiers .pdb'                 = { param($n) $n -match '\.pdb$' }
        'logs (.log, Saved/Logs)'       = { param($n) $n -match '\.log$' -or $n -match '/Saved/Logs/' }
        'fichiers .bak'                 = { param($n) $n -match '\.bak' }
        'Play.bat'                      = { param($n) $n -match '(^|/)Play\.bat$' }
        'captures (Validation/, Screenshots/, scene_*.png)' = { param($n) $n -match '(^|/)Validation/' -or $n -match '/Screenshots/' -or $n -match '(^|/)scene_[^/]*\.png$' }
      }
      foreach ($k in $checks.Keys) {
        $hits = @($names | Where-Object { & $checks[$k] $_ })
        Line ($hits.Count -eq 0) ("aucun : " + $k + $(if ($hits.Count) { " - trouve " + $hits.Count + ", ex. " + (($hits | Select-Object -First 3) -join ', ') } else { '' }))
      }
      # Un .ini en clair avec un token rempli (la valeur n'est jamais lue a l'ecran)
      $leak = 0
      foreach ($e in @($z.Entries | Where-Object { $_.FullName -match '\.ini$' })) {
        $r = New-Object System.IO.StreamReader($e.Open())
        try { if ($r.ReadToEnd() -match '(?m)^\s*SecurityToken\s*=\s*\S') { $leak++ } } finally { $r.Dispose() }
      }
      Line ($leak -eq 0) $(if ($leak -eq 0) { 'aucun token AFS dans un .ini en clair du zip (le .pak n est pas lu : d ou le controle avant la build)' } else { "token AFS dans $leak .ini du zip (valeur masquee)" })
    } finally { $z.Dispose() }
  }
}

if (-not $Zip -and $SkipConfig) { Write-Host 'Rien a controler : donner -Zip ou retirer -SkipConfig.' }
Write-Host ''
if ($script:Red -eq 0) { Write-Host 'RESULTAT : OK' -ForegroundColor Green; exit 0 }
Write-Host ("RESULTAT : ROUGE (" + $script:Red + " ligne(s))") -ForegroundColor Red; exit 1
