param(
    [string]$OutputRoot = ""
)

if ([string]::IsNullOrWhiteSpace($OutputRoot)) {
    $stamp = Get-Date -Format "yyyyMMdd_HHmmss"
    $OutputRoot = Join-Path (Get-Location) "scratch\continuous_speech_fixtures_$stamp"
}

New-Item -ItemType Directory -Force -Path $OutputRoot | Out-Null
$script:UseSystemSpeech = $true
try {
    Add-Type -AssemblyName System.Speech -ErrorAction Stop
} catch {
    $script:UseSystemSpeech = $false
}

function New-RepeatedText {
    param([string[]]$Clauses, [int]$Repeat)
    $items = New-Object System.Collections.Generic.List[string]
    for ($i = 0; $i -lt $Repeat; $i++) {
        foreach ($clause in $Clauses) {
            $items.Add($clause)
        }
    }
    return ($items -join " ")
}

$fixtures = @(
    @{
        Name = "continuous_60s"
        Rate = 0
        Text = New-RepeatedText @(
            "The north gate is still open and the patrol is moving through the lower road",
            "keep your shield raised while I mark the safe path across the stones",
            "after the bell rings twice we run to the tower and wait for Rowan"
        ) 10
    },
    @{
        Name = "fast_90s"
        Rate = 3
        Text = New-RepeatedText @(
            "Move left now check the bridge grab the key ignore the broken cart",
            "watch the archer above us call the healer back and cover the stairs",
            "turn the wheel open the chamber follow my light and do not stop"
        ) 16
    },
    @{
        Name = "repeated_30s"
        Rate = 0
        Text = New-RepeatedText @(
            "Stay close and do not fall behind",
            "Stay close and do not fall behind",
            "Wait at the corner then move when I say go",
            "Go now go now"
        ) 7
    },
    @{
        Name = "short_pauses_45s"
        Rate = 0
        Text = New-RepeatedText @(
            "Hold here",
            "then cross after me",
            "pause by the lantern",
            "count two steps",
            "and push through the door"
        ) 12
    }
)

foreach ($fixture in $fixtures) {
    $name = $fixture.Name
    $wav = Join-Path $OutputRoot "$name.wav"
    $txt = Join-Path $OutputRoot "$name.txt"
    Set-Content -LiteralPath $txt -Value $fixture.Text -Encoding UTF8

    $written = $false
    if ($script:UseSystemSpeech) {
        try {
            $synth = New-Object System.Speech.Synthesis.SpeechSynthesizer -ErrorAction Stop
            $synth.Rate = [int]$fixture.Rate
            $synth.SetOutputToWaveFile($wav)
            $synth.Speak($fixture.Text)
            $synth.Dispose()
            $written = Test-Path -LiteralPath $wav
        } catch {
            if ($null -ne $synth) { $synth.Dispose() }
            $written = $false
        }
    }

    if (-not $written) {
        $stream = $null
        $voice = $null
        try {
            $voice = New-Object -ComObject SAPI.SpVoice
            $stream = New-Object -ComObject SAPI.SpFileStream
            $stream.Open($wav, 3, $false)
            $voice.AudioOutputStream = $stream
            $voice.Rate = [int]$fixture.Rate
            [void]$voice.Speak($fixture.Text, 0)
            $stream.Close()
            $written = Test-Path -LiteralPath $wav
        } finally {
            if ($null -ne $stream) {
                try { $stream.Close() } catch {}
            }
        }
    }

    if (-not $written) {
        throw "Failed to create fixture WAV: $wav"
    }
}

Write-Output $OutputRoot
