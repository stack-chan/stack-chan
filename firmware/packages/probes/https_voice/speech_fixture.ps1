param([Parameter(Mandatory=$true)][string]$OutputPath)
$ErrorActionPreference = "Stop"
$voice = New-Object -ComObject SAPI.SpVoice
$token = $voice.GetVoices("Name=Microsoft Zira Desktop")
if ($token.Count -eq 0) { throw "The Windows Microsoft Zira Desktop voice is required." }
$voice.Voice = $token.Item(0)
$file = New-Object -ComObject SAPI.SpFileStream
$file.Format.Type = 18
$file.Open([IO.Path]::GetFullPath($OutputPath), 3, $false)
try {
    $voice.AudioOutputStream = $file
    $voice.Rate = 1
    [void]$voice.Speak("Stack Chan is drawing a face while speaking to you.", 0)
} finally {
    $file.Close()
}
