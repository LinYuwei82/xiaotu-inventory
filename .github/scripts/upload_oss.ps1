param(
  [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Version,
  [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Channel
)

$ErrorActionPreference = 'Stop'
python -m pip install --quiet oss2
$v = $Version
$env:VERSION = $Version
$env:UPLOAD_SETUP = "dist/xiaotu-inventory-$v-win64-setup.exe"
$env:UPLOAD_ZIP = "dist/xiaotu-inventory-$v-win64.zip"
$env:UPLOAD_MANIFEST = 'dist/manifest.json'
$env:UPLOAD_SHELL = "dist/xiaotu-shell-$v-win64.exe"
$env:UPLOAD_SHELL_TREE = "dist/xiaotu-shell-$v-win64-tree.zip"
$env:UPLOAD_SHELL_MANIFEST = 'dist/shell/manifest.json'
$env:UPLOAD_SHELL_RELAYUP_MANIFEST = 'dist/shell-relayup/manifest.json'
$env:UPLOAD_SHELL_TREE_RELAYUP_MANIFEST = 'dist/shell-relayup-tree/manifest.json'
$notesFile = "docs/release-notes-$v.html"
if (Test-Path -LiteralPath $notesFile) {
  $env:UPLOAD_NOTES_PATH = $notesFile
  $env:UPLOAD_NOTES_KEY = "xiaotu/release-notes-$v.html"
}
$env:CHANNEL = $Channel
python "$PSScriptRoot\upload_oss.py"
