$ErrorActionPreference = "Stop"
# stdin contains JSON-escaped user text. Only length-framed binary PCM and
# synthesis timestamps are written to stdout.
$sentences = ConvertFrom-Json ([Console]::In.ReadToEnd())
$voice = New-Object -ComObject SAPI.SpVoice
$token = $voice.GetVoices("Name=Microsoft Haruka Desktop;Language=411")
if ($token.Count -ne 1) { throw "Microsoft Haruka Desktop (Japanese) is required." }
$voice.Voice = $token.Item(0)
$voice.Rate = 0
$output = New-Object System.IO.BinaryWriter([Console]::OpenStandardOutput())
foreach ($sentence in $sentences) {
    $stream = New-Object -ComObject SAPI.SpMemoryStream
    try {
        $stream.Format.Type = 18
        $voice.AudioOutputStream = $stream
        # SVSFIsNotXML treats each sentence as plain text.
        [void]$voice.Speak([string]$sentence, 16)
        [byte[]]$pcm = $stream.GetData()
        if ($pcm.Length -eq 0 -or ($pcm.Length % 2) -ne 0) { throw "Invalid PCM output." }
        $output.Write([uint32]$pcm.Length)
        $output.Write([int64][DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds())
        $output.Write($pcm)
        $output.Flush()
    } finally {
        [void][Runtime.InteropServices.Marshal]::ReleaseComObject($stream)
    }
}
