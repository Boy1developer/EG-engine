$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent $PSScriptRoot
$buildDir = if ($env:EG_ENGINE_BUILD_DIR) {
    $env:EG_ENGINE_BUILD_DIR
} else {
    Join-Path $env:TEMP 'eg_engine_build'
}

$zigExe = python -c "import ziglang, pathlib; print(pathlib.Path(ziglang.__file__).parent / 'zig.exe')"
$ninjaExe = python -c "import ninja, pathlib; p=pathlib.Path(ninja.__file__).parent; options=[p.parent.parent / 'Scripts' / 'ninja.exe', p / 'data' / 'bin' / 'ninja.exe']; print(next(str(x) for x in options if x.exists()))"
if (-not (Test-Path $zigExe)) { throw "Zig compiler was not found: $zigExe" }
if (-not (Test-Path $ninjaExe)) { throw "Ninja was not found: $ninjaExe" }

New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
$arWrapper = Join-Path $buildDir 'zig-ar.cmd'
$ranlibWrapper = Join-Path $buildDir 'zig-ranlib.cmd'
Set-Content -LiteralPath $arWrapper -Encoding ascii -Value "@echo off`r`n`"$zigExe`" ar %*`r`n"
Set-Content -LiteralPath $ranlibWrapper -Encoding ascii -Value "@echo off`r`n`"$zigExe`" ranlib %*`r`n"

& cmake -S $projectRoot -B $buildDir -G Ninja `
    "-DCMAKE_MAKE_PROGRAM=$ninjaExe" `
    "-DCMAKE_C_COMPILER=$zigExe" `
    '-DCMAKE_C_COMPILER_ARG1=cc' `
    "-DCMAKE_CXX_COMPILER=$zigExe" `
    '-DCMAKE_CXX_COMPILER_ARG1=c++' `
    "-DEG_ENGINE_AR=$arWrapper" `
    "-DEG_ENGINE_RANLIB=$ranlibWrapper" `
    '-DEG_ENGINE_FETCH_IMGUI=ON'
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed.' }

& cmake --build $buildDir --config Debug --parallel
if ($LASTEXITCODE -ne 0) { throw 'EG Engine build failed.' }

Write-Host "Build completed: $buildDir"
