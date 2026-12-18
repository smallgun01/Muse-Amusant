<#
.SYNOPSIS
  Runs Build-AmusantV2.ps1 for one variant while asking Windows not to sleep.

.DESCRIPTION
  Calls SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED) for this
  process's own thread only: a per-process request that ends when the script
  exits (the finally block clears it). No power plan or other system setting is
  changed, and the display may still turn off. Activates ESP-IDF v6.0.3 first
  (the build script checks the version). Never flashes anything.

.EXAMPLE
  .\scripts\v2\Invoke-AmusantBuildAwake.ps1 -Variant Diag
#>
param(
    # Validated at run time against config/v2/sources.json (single source of truth for the variant set).
    [Parameter(Mandatory = $true)]
    [string]$Variant,
    [string]$IdfExport = "C:\esp\v6.0.3\esp-idf\export.ps1"
)
$ErrorActionPreference = "Stop"
$repo = Resolve-Path (Join-Path $PSScriptRoot "..\..")
$manifestVariants = @((Get-Content -Raw -LiteralPath (Join-Path $repo "config\v2\sources.json") | ConvertFrom-Json).variants.PSObject.Properties.Name)
if ($manifestVariants -notcontains $Variant) {
    throw "Variant '$Variant' is not declared in config/v2/sources.json. Supported: $($manifestVariants -join ', ')"
}
Add-Type -Namespace Amusant -Name Power -MemberDefinition '[DllImport("kernel32.dll")] public static extern uint SetThreadExecutionState(uint flags);'
$ES_CONTINUOUS = [uint32]2147483648
$ES_SYSTEM_REQUIRED = [uint32]1
$previous = [Amusant.Power]::SetThreadExecutionState($ES_CONTINUOUS -bor $ES_SYSTEM_REQUIRED)
if ($previous -eq 0) { Write-Warning "SetThreadExecutionState failed; the machine may sleep during the build." }
try {
    Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue
    $ErrorActionPreference = "Continue"   # export.ps1 writes progress to stderr
    . $IdfExport *> $null
    $ErrorActionPreference = "Stop"
    Push-Location $repo
    try {
        $log = Join-Path $repo ".cache\v2\evidence\build-g1-$Variant.log"
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $log) | Out-Null   # fresh clone: no .cache yet
        $ErrorActionPreference = "Continue"
        & (Join-Path $repo "scripts\v2\Build-AmusantV2.ps1") -Variant $Variant *>&1 | Tee-Object -FilePath $log
        $ok = $?
        Write-Host ("BUILD-RESULT ok=" + $ok)
        if (-not $ok) { exit 1 }
    } finally { Pop-Location }
} finally {
    [void][Amusant.Power]::SetThreadExecutionState($ES_CONTINUOUS)   # clear our request
}
