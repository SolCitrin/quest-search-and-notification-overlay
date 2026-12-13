# 1.7.0-test11: compiles and runs tools\test_gather_rules.cpp (the item count rules, without Skyrim). Exit code 0 = all passed.
$ErrorActionPreference = 'Continue'
$project = Split-Path $PSScriptRoot -Parent
$vs = & 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe' -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'MSVC not found' }
$out = "$project\build-ng16\gather-rules"
New-Item -ItemType Directory -Force -Path $out | Out-Null
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && cl /nologo /std:c++latest /EHsc /W4 /WX /Fo`"$out\\`" /Fe`"$out\test.exe`" `"$project\tools\test_gather_rules.cpp`" && `"$out\test.exe`""
$rules = $LASTEXITCODE
# 1.7.0-test12: the colours in QuickLoot's window, for every preset.
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && cl /nologo /std:c++latest /EHsc /W4 /WX /Fo`"$out\\`" /Fe`"$out\test_colour.exe`" `"$project\tools\test_loot_colour.cpp`" && `"$out\test_colour.exe`" `"$project\src\quests\ItemHighlight.cpp`""
exit [Math]::Max([Math]::Abs($rules), [Math]::Abs($LASTEXITCODE))
