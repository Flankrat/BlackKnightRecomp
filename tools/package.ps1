# Collects a playable build into a self-contained folder dist/<program> (no game data is
# included).
#   powershell -ExecutionPolicy Bypass -File tools/package.ps1 [-App <program name>]
# -App: the exe in out/ to package without ".exe": RecompArch (all games) or a game's
# standalone program (its recipe's app_name, e.g. BlackKnightRecomp). Default: the most
# recently built program in out/.
# The folder is portable: everything the program writes (installed game data in game/,
# saves in nand/, config.ini, the log, mods, new shaders) goes next to the exe, and paths in
# config.ini inside the folder are stored relative to it, so the folder can be copied or
# moved to another PC. On first run the exe asks for the player's disc image and installs
# the data into game/.
param([string]$App = "")
$root = Split-Path $PSScriptRoot
if (-not $App) {
    # newest program in out/ (not the helper tools or the instrumented _counts build)
    $pick = Get-ChildItem (Join-Path $root "out") -Filter *.exe -ErrorAction SilentlyContinue |
        Where-Object { $_.BaseName -notlike 'recomparch_*' -and $_.BaseName -notlike '*_counts' } |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if (-not $pick) { throw "build first (cmake --build --preset windows-clang)" }
    $App = $pick.BaseName
}
$dist = Join-Path $root "dist\$App"
$exe = Join-Path $root "out\$App.exe"
if (-not (Test-Path $exe)) { throw "out\$App.exe does not exist: build it first (RECOMP_GAMES picks the program)" }
"packaging $App"
New-Item -ItemType Directory -Force $dist | Out-Null
New-Item -ItemType Directory -Force (Join-Path $dist "game") | Out-Null
Copy-Item $exe $dist -Force
Copy-Item (Join-Path $root "README.md") $dist -Force
Copy-Item (Join-Path $root "LICENSE") $dist -Force   # GPL-2.0: the licence travels with the binary
# licences of the libraries built into the exe (collected by the build)
New-Item -ItemType Directory -Force (Join-Path $dist "licenses") | Out-Null
Copy-Item -Force (Join-Path $root "out\licenses\*") (Join-Path $dist "licenses")
# Ship a precompiled shader cache: the GX states recorded in data/shadercache (plus any the
# development build has seen in out/shadercache), compiled here with Microsoft's HLSL
# compiler. A fresh install then does not compile on first play, and under Wine/Proton the
# game does not depend on Wine's own HLSL compiler for these shaders.
$dstCache = Join-Path $dist "shadercache"
New-Item -ItemType Directory -Force $dstCache | Out-Null
Get-ChildItem $dstCache -Filter *.cso | Remove-Item   # blobs of an earlier package; rebuilt below
foreach ($k in "vs_keys.bin", "ps_keys.bin") {
    $bytes = [byte[]]@()
    foreach ($src in (Join-Path $root "data\shadercache\$k"), (Join-Path $root "out\shadercache\$k"), (Join-Path $dstCache $k)) {
        if (Test-Path $src) { $bytes += [IO.File]::ReadAllBytes($src) }
    }
    [IO.File]::WriteAllBytes((Join-Path $dstCache $k), $bytes)   # de-duplicated by the precompile step
}
& $exe --precompile-shaders $dstCache
if ($LASTEXITCODE -ne 0) { throw "shader precompilation failed" }
@"
You don't need to put anything here. Start $App.exe and select your own disc image
(ISO, RVZ, WIA or WBFS) in the file dialog, wherever it is on your PC. The launcher
installs the game data into this folder (game\<game ID>\); the image is not needed afterwards.

This whole program folder is portable: the game data, saves, settings and mods all stay
inside it, so you can copy or move it (for example to another PC) and keep playing. It
contains files from your own copy of the game, so it is for your own use: don't share or
upload it.

Optional, if you have one:
  textures\<game ID>\...                    (Dolphin-format HD texture pack; the folder is
                                            named by the game ID, e.g. RENE8P)
  mods\<mod name>\...                       (file-replacement mods; or get them in the game:
                                            Mods > Get mods)
"@ | Set-Content (Join-Path $dist "game\ABOUT_THIS_FOLDER.txt")
"packaged to $dist"
