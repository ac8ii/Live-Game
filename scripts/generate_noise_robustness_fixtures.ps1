param(
    [string]$OutputRoot = ""
)

$ErrorActionPreference = "Stop"

if ([string]::IsNullOrWhiteSpace($OutputRoot)) {
    $timestamp = Get-Date -Format "yyyyMMdd_HHmmss"
    $OutputRoot = Join-Path "scratch" "noise_robustness_fixtures_$timestamp"
}
New-Item -ItemType Directory -Path $OutputRoot -Force | Out-Null

$sampleRate = 16000

Add-Type -Language CSharp -TypeDefinition @"
using System;
using System.IO;
using System.Text;

public static class LiveGameNoiseFixtureWaveGenerator
{
    static double NoiseAt(int index, string kind, int sampleRate)
    {
        double white = Math.Sin((index * 12.9898) + 78.233) * 43758.5453;
        double random = ((white - Math.Floor(white)) * 2.0) - 1.0;
        switch (kind)
        {
            case "traffic_moderate":
                return (Math.Sin(index * 2.0 * Math.PI * 85.0 / sampleRate) * 0.70) + (random * 0.30);
            case "traffic_heavy":
                return (Math.Sin(index * 2.0 * Math.PI * 85.0 / sampleRate) * 0.75) + (random * 0.35);
            case "explosions":
            {
                int period = sampleRate * 3;
                int within = index % period;
                double burst = within < (sampleRate / 5) ? Math.Exp(-within / 1100.0) : 0.0;
                return (random * 0.25) + (burst * Math.Sin(index * 2.0 * Math.PI * 52.0 / sampleRate));
            }
            case "music":
                return (Math.Sin(index * 2.0 * Math.PI * 220.0 / sampleRate)
                        + (Math.Sin(index * 2.0 * Math.PI * 330.0 / sampleRate) * 0.55)
                        + (Math.Sin(index * 2.0 * Math.PI * 440.0 / sampleRate) * 0.35)) / 1.9;
            case "crowd":
                return (random * 0.55) + (Math.Sin(index * 2.0 * Math.PI * 650.0 / sampleRate) * 0.20);
            default:
                return random;
        }
    }

    public static void Write(string path, int sampleRate, int durationMs, double speechAmplitude, double noiseAmplitude, string noiseKind, bool continuous)
    {
        int count = Math.Max(1, (sampleRate * durationMs) / 1000);
        int dataBytes = count * 2;
        using (var writer = new BinaryWriter(File.Open(path, FileMode.Create)))
        {
            writer.Write(Encoding.ASCII.GetBytes("RIFF"));
            writer.Write(36 + dataBytes);
            writer.Write(Encoding.ASCII.GetBytes("WAVE"));
            writer.Write(Encoding.ASCII.GetBytes("fmt "));
            writer.Write(16);
            writer.Write((short)1);
            writer.Write((short)1);
            writer.Write(sampleRate);
            writer.Write(sampleRate * 2);
            writer.Write((short)2);
            writer.Write((short)16);
            writer.Write(Encoding.ASCII.GetBytes("data"));
            writer.Write(dataBytes);
            for (int i = 0; i < count; ++i)
            {
                double t = (double)i / sampleRate;
                double envelope = 1.0;
                if (!continuous)
                {
                    int period = sampleRate * 2;
                    int within = i % period;
                    if (within >= (period * 3 / 4)) envelope = 0.0;
                }
                double speech = speechAmplitude * envelope
                    * ((Math.Sin(2.0 * Math.PI * 185.0 * t) * 0.42)
                       + (Math.Sin(2.0 * Math.PI * 740.0 * t) * 0.30)
                       + (Math.Sin(2.0 * Math.PI * 1480.0 * t) * 0.18));
                double noise = noiseAmplitude * NoiseAt(i, noiseKind, sampleRate);
                double bounded = Math.Max(-0.95, Math.Min(0.95, speech + noise));
                writer.Write((short)(bounded * 32767.0));
            }
        }
    }
}
"@

function Write-WavPcm16 {
    param(
        [string]$Path,
        [float[]]$Samples
    )
    $writer = [System.IO.BinaryWriter]::new([System.IO.File]::Open($Path, [System.IO.FileMode]::Create))
    try {
        $dataBytes = $Samples.Length * 2
        $writer.Write([Text.Encoding]::ASCII.GetBytes("RIFF"))
        $writer.Write([int](36 + $dataBytes))
        $writer.Write([Text.Encoding]::ASCII.GetBytes("WAVE"))
        $writer.Write([Text.Encoding]::ASCII.GetBytes("fmt "))
        $writer.Write([int]16)
        $writer.Write([int16]1)
        $writer.Write([int16]1)
        $writer.Write([int]$sampleRate)
        $writer.Write([int]($sampleRate * 2))
        $writer.Write([int16]2)
        $writer.Write([int16]16)
        $writer.Write([Text.Encoding]::ASCII.GetBytes("data"))
        $writer.Write([int]$dataBytes)
        foreach ($sample in $Samples) {
            $bounded = [Math]::Max(-0.95, [Math]::Min(0.95, [double]$sample))
            $writer.Write([int16]($bounded * 32767))
        }
    }
    finally {
        $writer.Dispose()
    }
}

function NoiseAt {
    param([int]$Index, [string]$Kind)
    $white = [Math]::Sin(($Index * 12.9898) + 78.233) * 43758.5453
    $random = (($white - [Math]::Floor($white)) * 2.0) - 1.0
    switch ($Kind) {
        "traffic_moderate" { return ([Math]::Sin($Index * 2.0 * [Math]::PI * 85.0 / $sampleRate) * 0.70) + ($random * 0.30) }
        "traffic_heavy" { return ([Math]::Sin($Index * 2.0 * [Math]::PI * 85.0 / $sampleRate) * 0.75) + ($random * 0.35) }
        "explosions" {
            $period = $sampleRate * 3
            $within = $Index % $period
            $burst = 0.0
            if ($within -lt ($sampleRate / 5)) { $burst = [Math]::Exp(-$within / 1100.0) }
            return ($random * 0.25) + ($burst * [Math]::Sin($Index * 2.0 * [Math]::PI * 52.0 / $sampleRate))
        }
        "music" { return ([Math]::Sin($Index * 2.0 * [Math]::PI * 220.0 / $sampleRate) + ([Math]::Sin($Index * 2.0 * [Math]::PI * 330.0 / $sampleRate) * 0.55) + ([Math]::Sin($Index * 2.0 * [Math]::PI * 440.0 / $sampleRate) * 0.35)) / 1.9 }
        "crowd" { return ($random * 0.55) + ([Math]::Sin($Index * 2.0 * [Math]::PI * 650.0 / $sampleRate) * 0.20) }
        default { return $random }
    }
}

function New-SyntheticSpeechFixture {
    param(
        [string]$Name,
        [string]$Transcript,
        [int]$DurationMs,
        [double]$SpeechAmplitude,
        [double]$NoiseAmplitude,
        [string]$NoiseKind,
        [bool]$Continuous
    )
    [LiveGameNoiseFixtureWaveGenerator]::Write((Join-Path $OutputRoot "$Name.wav"), $sampleRate, $DurationMs, $SpeechAmplitude, $NoiseAmplitude, $NoiseKind, $Continuous)
    Set-Content -Path (Join-Path $OutputRoot "$Name.txt") -Value $Transcript -Encoding UTF8
    $metadata = [ordered]@{
        name = $Name
        transcript = $Transcript
        duration_ms = $DurationMs
        sample_rate = $sampleRate
        speech_amplitude = $SpeechAmplitude
        noise_amplitude = $NoiseAmplitude
        noise_kind = $NoiseKind
        continuous = $Continuous
        description = "Deterministic synthetic speech-like voiced signal mixed with $NoiseKind noise."
    }
    $metadata | ConvertTo-Json -Depth 4 | Set-Content -Path (Join-Path $OutputRoot "$Name.json") -Encoding UTF8
}

$base = "Hold the north road and keep moving past the gate after the lantern falls we cross the bridge and signal Rowan from the tower"
$fixtures = @(
    @{Name="clean_speech_baseline"; Transcript=$base; DurationMs=45000; SpeechAmplitude=0.08; NoiseAmplitude=0.00; NoiseKind="clean"; Continuous=$false},
    @{Name="traffic_moderate"; Transcript=$base; DurationMs=45000; SpeechAmplitude=0.08; NoiseAmplitude=0.055; NoiseKind="traffic_moderate"; Continuous=$false},
    @{Name="traffic_heavy"; Transcript=$base; DurationMs=45000; SpeechAmplitude=0.08; NoiseAmplitude=0.14; NoiseKind="traffic_heavy"; Continuous=$false},
    @{Name="explosions"; Transcript=$base; DurationMs=45000; SpeechAmplitude=0.08; NoiseAmplitude=0.13; NoiseKind="explosions"; Continuous=$false},
    @{Name="background_music"; Transcript=$base; DurationMs=45000; SpeechAmplitude=0.08; NoiseAmplitude=0.075; NoiseKind="music"; Continuous=$false},
    @{Name="crowd_ambience"; Transcript=$base; DurationMs=45000; SpeechAmplitude=0.08; NoiseAmplitude=0.09; NoiseKind="crowd"; Continuous=$false},
    @{Name="continuous_noise_90s"; Transcript="$base keep your shield high and do not stop until the second bell rings"; DurationMs=90000; SpeechAmplitude=0.08; NoiseAmplitude=0.08; NoiseKind="crowd"; Continuous=$true},
    @{Name="short_soft_noise"; Transcript="wait here go now stay low"; DurationMs=30000; SpeechAmplitude=0.035; NoiseAmplitude=0.055; NoiseKind="traffic_moderate"; Continuous=$false},
    @{Name="repeated_real_phrases"; Transcript="stay close stay close wait for me wait for me go now go now"; DurationMs=30000; SpeechAmplitude=0.08; NoiseAmplitude=0.055; NoiseKind="crowd"; Continuous=$false}
)

foreach ($fixture in $fixtures) {
    New-SyntheticSpeechFixture @fixture
}

Write-Output $OutputRoot
