param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',
    [string]$Output = "$env:TEMP\RTC-RasterShadows"
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$outputPath = [System.IO.Path]::GetFullPath((Join-Path $Output $Configuration))
$objectPath = Join-Path $outputPath 'Objects'
New-Item -ItemType Directory -Path $objectPath -Force | Out-Null

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$visualStudio = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$visualStudio) {
    throw 'Visual Studio C++ tools unavailable.'
}

# 独立输出目录隔离测试 Shader，热重载测试不会改动项目源码。
$msbuild = Join-Path $visualStudio 'MSBuild\Current\Bin\MSBuild.exe'
& $msbuild "$root\SceneEditor\SceneEditor.vcxproj" /nologo /m:2 /v:minimal `
    "/p:Configuration=$Configuration" /p:Platform=x64 "/p:SolutionDir=$root\" `
    "/p:IntDir=$objectPath\" "/p:OutDir=$outputPath\"
if ($LASTEXITCODE -ne 0) {
    throw 'SceneEditor build failed.'
}

$includes = @('SceneEditor\Include', 'ThirdParty\Generated\glad\include',
    'ThirdParty\glm', 'ThirdParty\glfw\include', 'ThirdParty\yaml-cpp\include',
    'ThirdParty\tinyexr', 'ThirdParty\tinyexr\deps\miniz')
$arguments = @('/nologo', '/std:c++20', '/utf-8', '/EHsc', '/D_CRT_SECURE_NO_WARNINGS',
    '/DUNICODE', '/D_UNICODE', '/DYAML_CPP_STATIC_DEFINE')
if ($Configuration -eq 'Debug') {
    $arguments += @('/MDd', '/Od', '/D_DEBUG')
} else {
    $arguments += @('/MD', '/O2', '/DNDEBUG')
}
$arguments += $includes | ForEach-Object { '/I"' + (Join-Path $root $_) + '"' }
$arguments += '"' + (Join-Path $PSScriptRoot 'RasterShadows.cpp') + '"'
$arguments += Get-ChildItem -LiteralPath $objectPath -Filter '*.obj' |
    Where-Object { $_.Name -ne 'main.obj' } | ForEach-Object { '"' + $_.FullName + '"' }
$arguments | Set-Content -LiteralPath "$outputPath\probe.rsp" -Encoding utf8
$linkFlags = '/LTCG /OPT:REF'
if ($Configuration -eq 'Debug') {
    $linkFlags = '/DEBUG /OPT:NOICF /OPT:NOREF'
}
$vcvars = Join-Path $visualStudio 'VC\Auxiliary\Build\vcvars64.bat'
@"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
cl @probe.rsp /link $linkFlags /OUT:RasterShadows.exe opengl32.lib d3d12.lib dxgi.lib dxcompiler.lib /LIBPATH:"$env:VULKAN_SDK\Lib" vulkan-1.lib comdlg32.lib user32.lib gdi32.lib shell32.lib ole32.lib advapi32.lib imm32.lib version.lib winmm.lib
exit /b %errorlevel%
"@ | Set-Content -LiteralPath "$outputPath\build.cmd" -Encoding ascii

Push-Location -LiteralPath $outputPath
try {
    & cmd.exe /c build.cmd
    if ($LASTEXITCODE -ne 0) {
        throw 'Shadow probe link failed.'
    }
    & .\RasterShadows.exe $root
    if ($LASTEXITCODE -ne 0) {
        throw 'Shadow validation failed.'
    }
} finally {
    Pop-Location
}

Write-Output "Images and validation.yaml saved to $outputPath"
