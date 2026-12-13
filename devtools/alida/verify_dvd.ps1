# Windows integration check for the original Alida DVD in an Alida-enabled build.
# Run with PowerShell 7 or later. Make the build's runtime DLLs available on PATH.
# Logs and isolated configuration are written to a new child of OutputDirectory.

param(
    [Parameter(Mandatory)] [string] $ScummVM,
    [Parameter(Mandatory)] [string] $GameRoot,
    [Parameter(Mandatory)] [string] $OutputDirectory,
    [string] $MenuTheme = "builtin",
    [string] $ExtraPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$executable = (Resolve-Path -LiteralPath $ScummVM).Path
$source = (Resolve-Path -LiteralPath $GameRoot).Path
$output = [System.IO.Path]::GetFullPath($OutputDirectory)
$sourcePrefix = $source.TrimEnd('\') + '\'
if ($output.Equals($source, [StringComparison]::OrdinalIgnoreCase) -or
    $output.StartsWith($sourcePrefix, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Choose an output directory outside the original game data.'
}
$run = New-Item -ItemType Directory -Force -Path (Join-Path $output ("alida-" + [Guid]::NewGuid().ToString('N')))
$config = Join-Path $run.FullName 'scummvm.ini'
$saveDirectory = New-Item -ItemType Directory -Path (Join-Path $run.FullName 'saves')
Set-Content -LiteralPath $config -Encoding utf8 -Value @(
    '[scummvm]', 'enable_unsupported_game_warning=false', 'autosave_period=0', 'alida_verify_slots=true',
    "savepath=$($saveDirectory.FullName)"
)

function Invoke-ScummVM {
    param([string] $Name, [string[]] $Options, [switch] $AllowFailure, [int] $TimeoutSeconds = 30, [string] $GameConfig = $config)
    $info = [System.Diagnostics.ProcessStartInfo]::new($executable)
    $info.WorkingDirectory = Split-Path -Parent $executable
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.Environment['SDL_VIDEODRIVER'] = 'dummy'
    $info.Environment['SDL_AUDIODRIVER'] = 'dummy'
    $info.Environment['SDL_RENDER_DRIVER'] = 'software'
    $backendLog = Join-Path $run.FullName "$Name-backend.log"
    $baseOptions = @('--console', "--config=$GameConfig", "--logfile=$backendLog")
    if ($ExtraPath) {
        $baseOptions += "--extrapath=$ExtraPath"
    }
    foreach ($argument in ($baseOptions + $Options)) {
        $info.ArgumentList.Add($argument)
    }
    $process = [System.Diagnostics.Process]::Start($info)
    try {
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        $exited = $process.WaitForExit($TimeoutSeconds * 1000)
        if (-not $exited) {
            $process.Kill()
            $process.WaitForExit()
        }
        $log = $stdout.GetAwaiter().GetResult() + "`n" + $stderr.GetAwaiter().GetResult()
        $logPath = Join-Path $run.FullName "$Name.log"
        Set-Content -LiteralPath $logPath -Value $log -Encoding utf8 -NoNewline
        if (-not $exited -or (-not $AllowFailure -and $process.ExitCode -ne 0)) {
            throw "ScummVM did not finish $Name successfully. See $logPath."
        }
        return $log
    } finally {
        $process.Dispose()
    }
}

$incomplete = Join-Path $run.FullName 'incomplete'
New-Item -ItemType Directory -Path (Join-Path $incomplete 'Alida Game') | Out-Null
Set-Content -LiteralPath (Join-Path $incomplete 'Alida Game/Alida.exe') -Value 'MZ' -Encoding ascii
$negative = Invoke-ScummVM 'detect-incomplete' @('--detect', "--path=$incomplete") -AllowFailure
if ($negative -match 'alida:alida') {
    throw "The incomplete fixture was detected as Alida. See $($run.FullName)."
}

$detected = Invoke-ScummVM 'detect-dvd' @('--detect', "--path=$source")
if ($detected -notmatch '(?m)^alida:alida\s+Alida \(DVD/Windows\)') {
    throw "The expected DVD was not detected. See $($run.FullName)."
}

$added = Invoke-ScummVM 'add-dvd' @('--add', "--path=$source")
if ($added -notmatch '(?m)^\s*Target:\s+(\S+)') {
    throw "No launcher target was created. See $($run.FullName)."
}
$target = $Matches[1]

$verified = Invoke-ScummVM 'verify-data' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifydata', $target
)
if ($verified -notmatch '120548 script bytes, 76 handlers' -or
    $verified -notmatch 'read 740 cards and 5891 control references' -or
    $verified -notmatch 'read 3692 controls; 0 card control references unresolved' -or
    $verified -notmatch 'read 7 substacks, 7 cards and 135 controls in substacks' -or
    $verified -notmatch 'decoded 96 embedded images' -or
    [regex]::Matches($verified, '(?m)^Alida: decoded (?:Alida Game|Alida V)/').Count -ne 11) {
    throw "The projector, cards or media did not match the reference DVD. See $($run.FullName)."
}
$library = Invoke-ScummVM 'verify-library' @('--debuglevel=1', '--debugflags=verifylibrary', $target) -TimeoutSeconds 125
if ($library -notmatch 'Alida: checked 1196 QuickTime files, 147 AIFF files and 4735 images with 0 failures') {
    throw "The external QuickTime, AIFF or image library failed. See $($run.FullName)."
}
$startup = Invoke-ScummVM 'verify-startup' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifystartup', $target
)
if ($startup -notmatch "(?m)^Alida: startup selected DVD language '[EFSI]'" -or
    $startup -notmatch "Alida: initial script state direction='1', ambienceOff='0'" -or
    $startup -notmatch "Alida: active startup card 'StartCard'" -or
    $startup -notmatch 'Alida: composed startup card with 5 images' -or
    $startup -notmatch 'Alida: decoded startup cursor at hotspot 8,2') {
    throw "The original startup did not reach the expected initial card, graphics and cursor. See $($run.FullName)."
}
$saved = Invoke-ScummVM 'verify-save' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifysave', $target
) -TimeoutSeconds 125
if ($saved -notmatch "Alida: player 'tempMovie' finished 'Alida Opening F\.mov' after 1023 frames" -or
    $saved -notmatch 'Alida: wrote the original save script payload' -or
    $saved -notmatch "Alida: saved and restored 'wharfSouth' with the original scripts") {
    throw "The original wharf save did not round-trip. See $($run.FullName)."
}
$intro = Invoke-ScummVM 'verify-intro' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifyintro', $target
) -TimeoutSeconds 300
if ($intro -notmatch "Alida: new game reached card 'Monitor & Sound'" -or
    $intro -notmatch "Alida: player 'tempMovie' finished 'Alida Opening F\.mov' after 1023 frames" -or
    $intro -notmatch "Alida: opening sequence reached card 'wharfSouth'" -or
    $intro -notmatch 'Alida: composed the wharf card with [1-9]\d* image or video layers' -or
    $intro -notmatch "Alida: start player 'waterMovie' with 'wharfSouthWater21\.mov'" -or
    $intro -notmatch "Alida: start player 'music' with 'mOoze3\.aif'" -or
    $intro -notmatch "Alida: start player 'ambience' with 'aWharfAmbience\.aif'" -or
    $intro -notmatch 'Alida: ran the first wharf idle message' -or
    $intro -notmatch "Alida: start player 'waterMovie' with 'wharfSouthWater20\.mov'" -or
    $intro -notmatch 'Alida: turned left to wharf view 20' -or
    $intro -notmatch 'Alida: entered the carriage tunnel and composed [1-9]\d* image or video layers' -or
    $intro -notmatch "Alida: start player 'ambience' with 'aConalAmbience\.aif'" -or
    $intro -notmatch 'Alida: reached the carriage platform and composed [1-9]\d* image or video layers' -or
    $intro -notmatch 'Alida: boarded the carriage' -or
    $intro -notmatch "Alida: player 'tempMovie' finished 'carriageRodNorthUp\.mov' after 8 frames" -or
    $intro -notmatch "Alida: player 'tempMovie' finished 'carriageFwd F\.mov' after 884 frames" -or
    $intro -notmatch "Alida: player 'tempMovie' finished 'carriageRodSouthDown\.mov' after 14 frames" -or
    $intro -notmatch "Alida: start player 'ambience' with 'aCarriageCaveAmb\.aif'" -or
    $intro -notmatch 'Alida: finished the carriage ride and composed [1-9]\d* image or video layers' -or
    $intro -notmatch "Alida: completed visual effect 'push left'" -or
    $intro -notmatch "Alida: completed visual effect 'push right'" -or
    $intro -notmatch "Alida: completed visual effect 'dissolve'" -or
    $intro -notmatch "Alida: start player 'ambience' with 'aPioneerAmbience\.aif'" -or
    $intro -notmatch 'Alida: reached the Pioneer entry and composed [1-9]\d* image or video layers' -or
    $intro -notmatch 'Alida: picked up and replaced the Pioneer rod' -or
    $intro -notmatch "Alida: player 'tempMovie' finished 'selector21\.mov' after 16 frames" -or
    $intro -notmatch "Alida: advanced Pioneer house 2's selector and composed 2 image or video layers" -or
    $intro -notmatch "Alida: cycled Pioneer house 2's selector back to position 1" -or
    $intro -notmatch "Alida: player 'tempMovie' finished 'selector11\.mov' after 16 frames" -or
    $intro -notmatch "Alida: set Pioneer house 1's selector and retained the rod, with 2 image or video layers" -or
    $intro -notmatch "Alida: set Pioneer house 3's selector to position 4" -or
    $intro -notmatch "Alida: player 'tempMovie' finished 'boardThrow\.mov' after 62 frames" -or
    $intro -notmatch "Alida: opened Pioneer house 4's panel and set its selector to position 3" -or
    $intro -notmatch "Alida: player 'tempMovie' finished 'selector5rodInsert\.mov' after 9 frames" -or
    $intro -notmatch 'Alida: inserted the rod and set all five Pioneer selectors' -or
    $intro -notmatch 'Alida: reached the gorge tunnel and composed [1-9]\d* image or video layers' -or
    $intro -notmatch "Alida: player 'tempMovie' finished 'selectorMaster\.mov' after 16 frames" -or
    $intro -notmatch "Alida: player 'tempMovie' finished 'gorgeCab F\.mov' after 331 frames" -or
    $intro -notmatch 'Alida: solved the Pioneer selectors and summoned the gorge cabin with [1-9]\d* image or video layers' -or
    $intro -notmatch 'Alida: crossed the gorge and reached the butte walkway with [1-9]\d* image or video layers' -or
    $intro -notmatch 'Alida: crossed the butte walkway to the sea forts' -or
    $intro -notmatch 'Alida: reached the Spherin and composed [1-9]\d* image or video layers' -or
    $intro -notmatch "Alida: player 'tempMovie' finished 'spherinSeaFort ani F\.mov' after 281 frames" -or
    $intro -notmatch 'Alida: used the Spherin handle and composed [1-9]\d* image or video layers' -or
    $intro -notmatch 'Alida: climbed to the sea fort landing and composed [1-9]\d* image or video layers' -or
    $intro -notmatch "Alida: saved and restored 'seafortsFort1First' with the original scripts") {
    throw "The new-game script, opening movie or route to the sea forts or original save round-trip failed. See $($run.FullName)."
}
$house2Clips = [regex]::Matches($intro, "Alida: player 'tempMovie' finished 'selector2[1-5]\.mov' after 16 frames")
if ($house2Clips.Count -ne 5) {
    throw "The Pioneer house 2 selector did not run all five original clips. See $($run.FullName)."
}
$slots = Invoke-ScummVM 'list-saves' @('--gfx-mode=surfacesdl', '--gui-theme=builtin', '--list-saves')
if ($slots -notmatch '(?m)^\s*1\s+Alida verification 1' -or
    $slots -notmatch '(?m)^\s*2\s+Alida verification 2') {
    throw "The engine did not register the two native save slots. See $($run.FullName)."
}
$loaded = Invoke-ScummVM 'verify-launcher-load' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifyload', '--save-slot=2', $target
)
if ($loaded -notmatch "Alida: launcher restored card 'seafortsFort1First' with selectors '21435'") {
    throw "Loading the Sea Forts slot at startup failed. See $($run.FullName)."
}
$prison = Invoke-ScummVM 'verify-fort-prison' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifyroute', '--save-slot=2', $target
) -TimeoutSeconds 60
if ($prison -notmatch "Alida: launcher restored card 'seafortsFort1First' with selectors '21435'" -or
    $prison -notmatch 'Alida: used the fort prison door handle' -or
    $prison -notmatch "Alida: start player 'music' with 'mP6\.aif'" -or
    $prison -notmatch 'Alida: completed the original timed fort prison lamp sequence') {
    throw "The prison continuation or timed lamp message failed. See $($run.FullName)."
}
$light = Invoke-ScummVM 'verify-light-puzzle' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifyroute', '--save-slot=1', $target
) -TimeoutSeconds 180
if ($light -notmatch "Alida: launcher restored card 'wharfSouth' with selectors '11113'" -or
    $light -notmatch 'Alida: reached the light puzzle controls' -or
    $light -notmatch "Alida: player 'tempMovie' finished 'TRunnerMove&spin F\.mov' after 222 frames" -or
    $light -notmatch "Alida: player 'tempMovie' finished 'TRunnerHatchOpen F\.mov' after 166 frames" -or
    $light -notmatch 'Alida: solved the original light puzzle and composed [1-9]\d* image or video layers' -or
    $light -notmatch "Alida: player 'tempMovie' finished 'activator at FC out\.mov' after 25 frames" -or
    $light -notmatch "Alida: player 'tempMovie' finished 'hatchCloseAtLightFC F\.mov' after 186 frames" -or
    $light -notmatch "Alida: player 'tempMovie' finished 'TRunnerFC-\)PLspin&trip F\.mov' after 750 frames" -or
    $light -notmatch "Alida: player 'tempMovie' finished 'hatchOpenAtPlanet F\.mov' after 202 frames" -or
    $light -notmatch "Alida: player 'tempMovie' finished 'activator at PL in\.mov' after 25 frames" -or
    $light -notmatch 'Alida: rode the T-Runner to the Planet and composed [1-9]\d* image or video layers' -or
    $light -notmatch 'Alida: turned on the original Planet switch liteSwitchEast' -or
    $light -notmatch 'Alida: turned on the original Planet switch liteSwitchWest' -or
    $light -notmatch 'Alida: activated both Planet switches and composed [1-9]\d* image or video layers' -or
    $light -notmatch "Alida: saved and restored 'planetCentre' with the original scripts") {
    throw "The light puzzle, T-Runner trip, Planet switches or third save slot failed. See $($run.FullName)."
}
$slots = Invoke-ScummVM 'verify-planet-slot' @('--list-saves')
if ($slots -notmatch '(?m)^\s*3\s+Alida verification 3') {
    throw "The Planet save is missing from the launcher. See $($run.FullName)."
}
$flyer = Invoke-ScummVM 'verify-planet-flyer' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifyroute', '--save-slot=3', $target
) -TimeoutSeconds 125
if ($flyer -notmatch "Alida: launcher restored card 'planetCentre' with selectors '11113'" -or
    $flyer -notmatch "Alida: player 'tempMovie' finished 'TFlyerHatchOpenPlanetExt F\.mov' after 175 frames" -or
    $flyer -notmatch 'Alida: the Planet T-Flyer refused the initial code' -or
    $flyer -notmatch "Alida: player 'tempMovie' finished 'TFlyerPL-\)JA F\.mov' after 1134 frames" -or
    $flyer -notmatch 'Alida: solved the Planet T-Flyer puzzle and arrived at Jack with [1-9]\d* image or video layers' -or
    $flyer -notmatch "Alida: saved and restored 'jackWalkFirst' with the original scripts") {
    throw "The Planet T-Flyer puzzle or its trip to Jack failed. See $($run.FullName)."
}
$slots = Invoke-ScummVM 'verify-jack-slot' @('--list-saves')
if ($slots -notmatch '(?m)^\s*4\s+Alida verification 4') {
    throw "The Jack save is missing from the launcher. See $($run.FullName)."
}
$jack = Invoke-ScummVM 'verify-jack-lift' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifyroute,verifyintro', '--save-slot=4', $target
) -TimeoutSeconds 300
if ($jack -notmatch "Alida: launcher restored card 'jackWalkFirst' with selectors '11113'" -or
    $jack -notmatch "Alida: Jack's northeast window received its original named card message and composed [1-9]\d* image or video layers" -or
    $jack -notmatch "Alida: player 'tempMovie' finished 'Buttes jacklift down 0 F\.mov' after 348 frames" -or
    $jack -notmatch "Alida: rode Jack's original lift to the Mangroves and composed [1-9]\d* image or video layers" -or
    $jack -notmatch "Alida: player 'tempMovie' finished 'hutSunTableOpenSys1 F\.mov' after 123 frames" -or
    $jack -notmatch 'Alida: set original hut 4 to planet 3 and turned its lamp on' -or
    $jack -notmatch 'Alida: set original hut 3 to planet 6 and turned its lamp on' -or
    $jack -notmatch 'Alida: set original hut 2 to planet 12 and turned its lamp on' -or
    $jack -notmatch 'Alida: set original hut 1 to planet 14 and turned its lamp on' -or
    $jack -notmatch "Alida: completed visual effect 'wipe left'" -or
    $jack -notmatch "Alida: completed visual effect 'wipe right'" -or
    $jack -notmatch 'Alida: displayed all nine original Mangrove logbook pages and returned to the hut' -or
    $jack -notmatch 'Alida: set all four original Mangrove hut tables and composed [1-9]\d* image or video layers' -or
    $jack -notmatch "Alida: player 'tempMovie' finished 'Buttes jacklift up 1 F\.mov' after 348 frames" -or
    $jack -notmatch "Alida: saved and restored 'jackWalkFirst' with the original scripts") {
    throw "The Jack window, lift, Mangrove hut tables or their save failed. See $($run.FullName)."
}
$slots = Invoke-ScummVM 'verify-observatory-slot' @('--list-saves')
if ($slots -notmatch '(?m)^\s*5\s+Alida verification 5') {
    throw "The save with all four Mangrove tables is missing from the launcher. See $($run.FullName)."
}
$observatory = Invoke-ScummVM 'verify-observatory' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifyroute', '--save-slot=5', $target
) -TimeoutSeconds 220
if ($observatory -notmatch "Alida: launcher restored card 'jackWalkFirst' with selectors '11113'" -or
    $observatory -notmatch "Alida: played the complete northeast hut signal at Jack's window" -or
    $observatory -notmatch "Alida: player 'tempMovie' finished 'imagerSys3_12\.mov' after 258 frames" -or
    $observatory -notmatch "Alida: player 'waterMovie' finished 'imagerSys2_14\.mov' after 200 frames" -or
    $observatory -notmatch "Alida: player 'tempSound2' finished 'imagerSys1_3\.mov' after 152 frames" -or
    $observatory -notmatch "Alida: player 'tempSound3' finished 'imagerSys4_6\.mov' after 103 frames" -or
    $observatory -notmatch "Alida: solved Jack's original imager puzzle" -or
    $observatory -notmatch "Alida: player 'tempMovie' finished 'jackTFlyerUp S\.mov' after 687 frames" -or
    $observatory -notmatch 'Alida: reached the Observatory with [1-9]\d* image or video layers' -or
    $observatory -notmatch 'Alida: displayed all eleven original Observatory table items' -or
    $observatory -notmatch "Alida: player 'tempMovie' finished 'spherinObserv ani F\.mov' after 548 frames" -or
    $observatory -notmatch 'Alida: played the original Observatory Spherin and composed [1-9]\d* image or video layers') {
    throw "The completed hut signal, Jack puzzle or Observatory trip failed. See $($run.FullName)."
}
$moon = Invoke-ScummVM 'verify-moon' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifymoon', '--save-slot=1', $target
) -TimeoutSeconds 260
if ($moon -notmatch "Alida: launcher restored card 'wharfSouth' with selectors '11113'" -or
    $moon -notmatch "Alida: player 'tempMovie' finished 'blackTines\.mov' after 40 frames" -or
    $moon -notmatch 'Alida: solved both original Moon tone melodies' -or
    $moon -notmatch "Alida: player 'tempMovie' finished 'TRunnerFC-\)SWspin&trip F\.mov' after 696 frames" -or
    $moon -notmatch 'Alida: rode the Moon T-Runner to the Switch and composed [1-9]\d* image or video layers' -or
    $moon -notmatch "Alida: player 'tempMovie' finished 'TFlyerSW-\)CO 0 F\.mov' after 1272 frames" -or
    $moon -notmatch 'Alida: solved the Switch T-Flyer puzzle and reached the Study passage with [1-9]\d* image or video layers' -or
    $moon -notmatch "Alida: saved and restored 'studyTflyer' with the original scripts") {
    throw "The Moon melodies, Switch transport or Study flight and save failed. See $($run.FullName)."
}
$slots = Invoke-ScummVM 'verify-study-slot' @('--list-saves')
if ($slots -notmatch '(?m)^\s*6\s+Alida verification 6') {
    throw "The Study save is missing from the launcher. See $($run.FullName)."
}
$model = Invoke-ScummVM 'verify-conservatory-model' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifymoon', '--save-slot=6', $target
) -TimeoutSeconds 390
if ($model -notmatch "Alida: launcher restored card 'studyTflyer' with selectors '11113'" -or
    $model -notmatch "Alida: player 'tempMovie' finished 'ptrollerBall ani\.mov' after 15 frames" -or
    $model -notmatch "Alida: player 'tempMovie' finished 'ballstone ani F\.mov' after 716 frames" -or
    $model -notmatch "Alida: player 'tempMovie' finished 'conservShutterDoor ani\.mov' after 133 frames" -or
    $model -notmatch 'Alida: solved the original Conservatory model and composed [1-9]\d* image or video layers' -or
    $model -notmatch "Alida: player 'tempMovie' finished 'TFlyerCO-\)SW 1 F\.mov' after 1254 frames" -or
    $model -notmatch 'Alida: set the original guitar Switch and composed [1-9]\d* image or video layers' -or
    $model -notmatch "Alida: saved and restored 'BchamberSecond' with the original scripts") {
    throw "The Conservatory model, return flight, guitar Switch or its save failed. See $($run.FullName)."
}
$slots = Invoke-ScummVM 'verify-guitar-switch-slot' @('--list-saves')
if ($slots -notmatch '(?m)^\s*7\s+Alida verification 7') {
    throw "The guitar Switch save is missing from the launcher. See $($run.FullName)."
}
$fret = Invoke-ScummVM 'verify-fret' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifymoon', '--save-slot=7', $target
) -TimeoutSeconds 260
if ($fret -notmatch "Alida: launcher restored card 'BchamberSecond' with selectors '11113'" -or
    $fret -notmatch "Alida: player 'tempMovie' finished 'TRunnerSW-\)FCspin&trip F\.mov' after 615 frames" -or
    $fret -notmatch "Alida: player 'tempMovie' finished 'fret 8\.mov' after 16 frames" -or
    $fret -notmatch 'Alida: holding the original fret button revealed the vault code at all twos' -or
    $fret -notmatch 'Alida: solved the original eight-selector fret puzzle' -or
    $fret -notmatch "Alida: player 'tempMovie' finished 'TRunnerFC-\)HDspin&trip F\.mov' after 891 frames" -or
    $fret -notmatch "Alida: saved and restored 'GibsMill-trunner' with the original scripts") {
    throw "The fret cabinet, return to the Moon, Peghead trip or its save failed. See $($run.FullName)."
}
$slots = Invoke-ScummVM 'verify-peghead-slot' @('--list-saves')
if ($slots -notmatch '(?m)^\s*8\s+Alida verification 8') {
    throw "The Peghead arrival save is missing from the launcher. See $($run.FullName)."
}
$peghead = Invoke-ScummVM 'verify-peghead' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifymoon', '--save-slot=8', $target
) -TimeoutSeconds 210
if ($peghead -notmatch "Alida: launcher restored card 'GibsMill-trunner' with selectors '11113'" -or
    $peghead -notmatch "Alida: player 'tempMovie' finished 'W cogs fwd F\.mov' after 337 frames" -or
    $peghead -notmatch "Alida: player 'tempMovie' finished 'S cogs fwd F\.mov' after 337 frames" -or
    $peghead -notmatch "Alida: player 'tempMovie' finished 'ROTA fwd 3 F\.mov' after 120 frames" -or
    $peghead -notmatch "Alida: player 'tempMovie' finished 'N cogs fwd F\.mov' after 337 frames" -or
    $peghead -notmatch 'Alida: set the original Peghead controllers and composed [1-9]\d* image or video layers' -or
    $peghead -notmatch "Alida: saved and restored 'GibsMill-trunner' with the original scripts") {
    throw "The Peghead controller sequence or its save failed. See $($run.FullName)."
}
$slots = Invoke-ScummVM 'verify-peghead-settings-slot' @('--list-saves')
if ($slots -notmatch '(?m)^\s*9\s+Alida verification 9') {
    throw "The Peghead settings save is missing from the launcher. See $($run.FullName)."
}
$conal = Invoke-ScummVM 'verify-conal' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifyconal', '--save-slot=1', $target
) -TimeoutSeconds 170
if ($conal -notmatch "Alida: launcher restored card 'wharfSouth' with selectors '11113'" -or
    $conal -notmatch "Alida: player 'tempMovie' finished 'conalLadder ani\.mov' after 237 frames" -or
    $conal -notmatch 'Alida: solved the original Conal thumb controls using the original mouse drags' -or
    $conal -notmatch "Alida: armed Arin's original vault independently of the central vault and composed [1-9]\d* image or video layers" -or
    $conal -notmatch "Alida: player 'tempMovie' finished 'MV jacklift up F\.mov' after 542 frames" -or
    $conal -notmatch "Alida: reached the original strummer with Arin's vault ready") {
    throw "The Conal thumb controls, ladder or Arin's vault failed. See $($run.FullName)."
}
$access = Invoke-ScummVM 'verify-pot-access' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifymoon', '--save-slot=9', $target
) -TimeoutSeconds 260
if ($access -notmatch "Alida: launcher restored card 'GibsMill-trunner' with selectors '11113'" -or
    $access -notmatch "Alida: player 'tempMovie' finished 'TRunnerHD-\)FCspin&trip F\.mov' after 946 frames" -or
    $access -notmatch "Alida: player 'tempMovie' finished 'TRunnerFC-\)PLspin&trip F\.mov' after 750 frames" -or
    $access -notmatch 'Alida: activated both Planet switches' -or
    $access -notmatch "Alida: saved and restored 'planetCentre' with the original scripts") {
    throw "The continuous route from the Peghead to the powered Planet or its save failed. See $($run.FullName)."
}
$slots = Invoke-ScummVM 'verify-pot-access-slot' @('--list-saves')
if ($slots -notmatch '(?m)^\s*10\s+Alida verification 10') {
    throw "The powered Planet save is missing from the launcher. See $($run.FullName)."
}
$turret = Invoke-ScummVM 'verify-turret' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifyturret', '--save-slot=1', $target
) -TimeoutSeconds 160
if ($turret -notmatch "Alida: player 'tempMovie' finished 'turretTVsphereGate ani\.mov' after 238 frames" -or
    $turret -notmatch 'Alida: solved all three original turret marbles and composed the unlocked sphere gate with [1-9]\d* image or video layers') {
    throw "The original turret marbles or the sphere gate failed. See $($run.FullName)."
}
$pots = Invoke-ScummVM 'verify-planet-pots' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifymoon', '--save-slot=10', $target
) -TimeoutSeconds 820
if ($pots -notmatch "Alida: launcher restored card 'planetCentre' with selectors '11113'" -or
    $pots -notmatch 'Alida: set the original NE Planet potentiometer to 01' -or
    $pots -notmatch 'Alida: set the original NW Planet potentiometer to 16' -or
    $pots -notmatch 'Alida: set the original SW Planet potentiometer to 17' -or
    $pots -notmatch 'Alida: set the original SE Planet potentiometer to 07' -or
    $pots -notmatch 'Alida: set all four original Planet potentiometers and composed [1-9]\d* image or video layers' -or
    $pots -notmatch "Alida: saved and restored 'planetCentre' with the original scripts") {
    throw "The four original Planet potentiometers or their save failed. See $($run.FullName)."
}
$slots = Invoke-ScummVM 'verify-pot-settings-slot' @('--list-saves')
if ($slots -notmatch '(?m)^\s*11\s+Alida verification 11') {
    throw "The completed Planet potentiometer save is missing from the launcher. See $($run.FullName)."
}
$ending = Invoke-ScummVM 'verify-good-ending' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifymoon', '--save-slot=11', $target
) -TimeoutSeconds 820
if ($ending -notmatch "Alida: launcher restored card 'planetCentre' with selectors '11113'" -or
    $ending -notmatch "Alida: player 'tempMovie' finished 'MVEndA\.mov' after 1122 frames" -or
    $ending -notmatch 'Alida: the first original strum released Arin' -or
    $ending -notmatch "Alida: player 'tempMovie' finished 'MVEndDb\.mov' after 736 frames" -or
    $ending -notmatch 'Alida: the second original strum trapped Kivas and restored the lift' -or
    $ending -notmatch "Alida: player 'tempMovie' finished 'ArinBalconyTrim F\.mov' after 1587 frames" -or
    $ending -notmatch 'Alida: reached the original positive ending and composed the credits with [1-9]\d* image or video layers' -or
    $ending -notmatch 'Alida: displayed all eight original ending credits pages' -or
    $ending -notmatch 'Alida: returned to the original start menu after the positive ending') {
    throw "The original positive ending, balcony scene, credits or return to the menu failed. See $($run.FullName)."
}
$vaults = Invoke-ScummVM 'verify-vault-finales' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifyvaultfinales', '--save-slot=11', $target
) -TimeoutSeconds 1250
if ($vaults -notmatch 'Alida: armed the original central vault with its two-button code' -or
    $vaults -notmatch 'Alida: both original vaults opened and Arin trapped Kivas on the first strum' -or
    $vaults -notmatch 'Alida: returned to the original start menu after the positive ending' -or
    $vaults -notmatch "Alida: reached the original strummer with Arin's vault locked" -or
    $vaults -notmatch "Alida: player 'tempMovie' finished 'MVEndCb.mov' after 1473 frames" -or
    $vaults -notmatch 'Alida: opening only the original central vault let Kivas win and reached the credits') {
    throw "An original ending with the central vault enabled failed. See $($run.FullName)."
}
$italianConfig = Join-Path $run.FullName 'scummvm-italian.ini'
$italianSettings = (Get-Content -LiteralPath $config -Raw) -replace "(?m)^\[$([regex]::Escape($target))\]", "[${target}]`nalida_subtitles=I"
Set-Content -LiteralPath $italianConfig -Encoding utf8 -NoNewline -Value $italianSettings
$prison = Invoke-ScummVM 'verify-prison-ending' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifyprisonending', '--save-slot=6', $target
) -TimeoutSeconds 245 -GameConfig $italianConfig
$captions = [regex]::Matches($prison, "Alida: decoded original subtitle image 'levalPrison1_(\d+)I\.jpg'")
$cueNumbers = @($captions | ForEach-Object { [int]$_.Groups[1].Value } | Sort-Object -Unique)
if ($cueNumbers.Count -ne 12 -or (Compare-Object $cueNumbers (1..12)) -or
    $prison -notmatch "Alida: player 'tempMovie' finished 'LevalPrison1\.mov' after 794 frames" -or
    $prison -notmatch "Alida: startup selected DVD language 'I'" -or
    $prison -notmatch 'Alida: solved the original Study prison dials' -or
    $prison -notmatch "Alida: player 'tempMovie' finished 'knockout ani\.mov' after 268 frames" -or
    $prison -notmatch 'Alida: reached the original prison ending and composed the credits with [1-9]\d* image or video layers') {
    throw "The Study prison device or its alternate ending failed. See $($run.FullName)."
}
$exact = Invoke-ScummVM 'verify-exact-save' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifyexactsave', '--save-slot=1', $target
) -TimeoutSeconds 65
if ($exact -notmatch 'Alida: wrote [1-9]\d* bytes for an exact scene save' -or
    $exact -notmatch 'Alida: exact save restored wharfCentre view 1, live water, ambient sound and a pending message') {
    throw "The exact view, original media, timed message or damaged-file handling could not be verified. See $($run.FullName)."
}
$exactStart = Invoke-ScummVM 'verify-exact-launcher' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifyload', '--save-slot=12', $target
)
if ($exactStart -notmatch "Alida: launcher restored card 'wharfCentre' with selectors '11113'" -or
    $exactStart -notmatch "Alida: start player 'waterMovie' with 'wharfCentreWater1\.mov'") {
    throw "The exact scene save did not load from a fresh ScummVM process. See $($run.FullName)."
}
$menus = Invoke-ScummVM 'verify-menus' @(
    '--gfx-mode=surfacesdl', "--gui-theme=$MenuTheme", '--debuglevel=1', '--debugflags=verifymenus', '--save-slot=12', $target
) -TimeoutSeconds 35
if ($menus -notmatch 'Alida: original Sound menu updated the DVD volume through menuPick' -or
    $menus -notmatch 'Alida: original File menu opened the native load chooser' -or
    $menus -notmatch 'Alida: original File menu opened the native save chooser' -or
    $menus -notmatch 'Alida: both native File dialogs closed and kept the original scene') {
    throw "The original Sound and File menus or the native slot dialogs failed. See $($run.FullName)."
}
$bud = Invoke-ScummVM 'verify-bud' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifybud', '--save-slot=8', $target
) -TimeoutSeconds 160
if ($bud -notmatch "Alida: player 'tempMovie' finished 'budUp F\.mov' after 1061 frames" -or
    $bud -notmatch 'Alida: raised the original Bud mechanism and composed [1-9]\d* image or video layers' -or
    $bud -notmatch "Alida: saved and restored 'underWalkContrllr' with the original scripts") {
    throw "The original Bud mechanism or its exact scene save failed. See $($run.FullName)."
}
$shaft = Invoke-ScummVM 'verify-bud-shaft' @(
    '--gfx-mode=surfacesdl', '--gui-theme=builtin', '--debuglevel=1', '--debugflags=verifybud', '--save-slot=13', $target
) -TimeoutSeconds 160
if ($shaft -notmatch "Alida: player 'tempMovie' finished 'budLiftDown\.mov' after 718 frames" -or
    $shaft -notmatch "Alida: player 'tempMovie' finished 'spherinBud ani F\.mov' after 633 frames" -or
    $shaft -notmatch 'Alida: rode the original Bud lift and played its Spherin with [1-9]\d* image or video layers') {
    throw "The original Bud lift and underground Spherin failed. See $($run.FullName)."
}
Write-Output "The complete opening-to-positive-ending route, alternate prison ending, Bud mechanism and lift, legacy saves and exact scene restoration passed. Logs in $($run.FullName)."
