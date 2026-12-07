param(
  [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Version
)

$ErrorActionPreference = 'Stop'
python -m pip install --quiet oss2
$env:VERSION = $Version
python "$PSScriptRoot\purge_orphans.py"
