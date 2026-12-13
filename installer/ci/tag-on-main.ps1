<#
.SYNOPSIS
  Says whether a commit is reachable from main. CI only (Phase 13, pull request 7).

.DESCRIPTION
  The signing job runs this before any sign-in: a tag may sign only if its commit went through
  a pull request and CI, which is what being on main means in this repository. A tag placed on
  any other commit is refused here, before Azure is asked for anything.

  Needs the full history (checkout with fetch-depth 0). Exit 0: on main. Exit 1: refused.
#>
param([Parameter(Mandatory = $true, Position = 0)][string]$Commit)

$ErrorActionPreference = 'Continue'
git fetch --quiet origin main 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) { Write-Host 'tag-on-main: main could not be fetched; refused'; exit 1 }
git merge-base --is-ancestor $Commit origin/main 2>&1 | Out-Null
if ($LASTEXITCODE -eq 0) {
    Write-Host "tag-on-main: $($Commit.Substring(0, [Math]::Min(7, $Commit.Length))) is on main"
    exit 0
}
Write-Host "tag-on-main: REFUSED: $($Commit.Substring(0, [Math]::Min(7, $Commit.Length))) is not reachable from main. Nothing is signed."
exit 1
