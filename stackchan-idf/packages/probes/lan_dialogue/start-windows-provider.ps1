param(
    [Parameter(Mandatory=$true)][string]$BindAddress,
    [string]$DataDirectory = "$env:LOCALAPPDATA/stackchan-dialogue",
    [string]$Model = "qwen3-4b-instruct-2507",
    [ValidateSet("reazonspeech","whisper")][string]$Recognizer = "reazonspeech",
    [string]$WhisperModel = "ggml-large-v3-turbo-q5_0.bin",
    [string]$EvidenceDirectory,
    [switch]$ShowText,
    [string]$Modes = "clean"
)
$ErrorActionPreference = "Stop"
$whisper = Join-Path $DataDirectory "whisper/engine/Release/whisper-server.exe"
$recognitionModel = Join-Path $DataDirectory "models/$WhisperModel"
$japaneseModel = Join-Path $DataDirectory "models/reazonspeech-k2"
$tls = Join-Path $DataDirectory "tls"
$required = @("$tls/server.pem","$tls/server-key.pem")
if ($Recognizer -eq "whisper") { $required += @($whisper,$recognitionModel) }
else { $required += "$japaneseModel/tokens.txt" }
foreach ($item in $required) {
    if (!(Test-Path -LiteralPath $item -PathType Leaf)) { throw "Missing provider dependency: $item" }
}
$lm = (Get-Command lms -ErrorAction Stop).Source
$python = (Get-Command python -ErrorAction Stop).Source
if ($Recognizer -eq "whisper" -and !(Get-NetTCPConnection -LocalPort 8178 -State Listen -ErrorAction SilentlyContinue)) {
    Start-Process -FilePath $whisper -WindowStyle Hidden -ArgumentList @(
        "-m", ('"{0}"' -f $recognitionModel), "--host","127.0.0.1","--port","8178","-t","6","-l","ja","-bs","1","-bo","1","-ng")
}
if (!(Get-NetTCPConnection -LocalPort 1234 -State Listen -ErrorAction SilentlyContinue)) {
    & $lm server start --bind 127.0.0.1 --port 1234
    if ($LASTEXITCODE) { throw "Failed to start LM Studio" }
}
$arguments = @("-u", (Join-Path $PSScriptRoot "windows_provider.py"),
    "--tls", $tls, "--bind", $BindAddress, "--modes", $Modes, "--model", $Model, "--keep-model-loaded",
    "--lmstudio-cpu", $lm)
if ($Recognizer -eq "reazonspeech") {
    $env:PYTHONPATH = (@((Join-Path $DataDirectory "sherpa"),$env:PYTHONPATH) -ne "") -join ";"
    $arguments += @("--reazonspeech", $japaneseModel)
}
if ($EvidenceDirectory) { $arguments += @("--evidence-dir", $EvidenceDirectory) }
if ($ShowText) { $arguments += "--show-text" }
& $python @arguments
exit $LASTEXITCODE
