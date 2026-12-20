# PhiraEditor 构建脚本（-O3）
# 用法：在仓库根目录双击 build.bat，或运行 powershell -ExecutionPolicy Bypass -File build.ps1
# 产物：release\PhiraEditor.exe 及运行所需资源（audio_core.dll / default_picture.png / fonts / skins）
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

$gxx = 'C:\Program Files (x86)\Dev-Cpp\MinGW64\bin\g++.exe'
$cmd = Get-Command g++ -ErrorAction SilentlyContinue
if ($cmd) { $gxx = $cmd.Source }
if (-not (Test-Path -LiteralPath $gxx)) {
    Write-Output "[build failed] 未找到 g++：请安装 MinGW-w64 / TDM-GCC，并把 g++ 加入 PATH，或安装到默认目录 $gxx"
    exit 1
}

$srcDir = Join-Path $root 'src'
$incDir = Join-Path $srcDir 'include'
$thirdDir = Join-Path $root 'third_party'
$acDir = Join-Path $thirdDir 'audio_core'
$outDir = Join-Path $root 'release'
New-Item -ItemType Directory -Force $outDir, (Join-Path $outDir 'fonts'), (Join-Path $outDir 'skins') | Out-Null

$names = @('main.cpp', 'app.cpp', 'ui.cpp', 'editbox.cpp', 'hitsound.cpp', 'noteskin.cpp',
           'preview_gpu.cpp', 'audio_doc.cpp', 'beat.cpp', 'chart.cpp', 'eval.cpp', 'json.cpp',
           'zip.cpp', 'common.cpp')
$srcs = @()
foreach ($n in $names) { $srcs += (Join-Path $srcDir $n) }

$exeOut = Join-Path $outDir 'PhiraEditor.exe'
$a = @('-O3', '-std=c++11', '-w', '-DUNICODE', '-D_UNICODE', '-municode', '-mwindows',
       '-I', $incDir, '-I', $thirdDir) + $srcs +
      @('-o', $exeOut, '-L', $acDir, '-laudio_core', '-lwinmm', '-lole32', '-lcomdlg32',
        '-lshell32', '-lgdi32', '-luser32', '-lgdiplus', '-static-libgcc', '-static-libstdc++')
& $gxx @a
if ($LASTEXITCODE -ne 0) {
    Write-Output '[build failed] PhiraEditor.exe'
    exit 1
}
Write-Output '[build ok] release\PhiraEditor.exe'

# 同步运行所需依赖与资源到 release\
Copy-Item (Join-Path $acDir 'audio_core.dll') $outDir -Force
Copy-Item (Join-Path $root 'assets\default_picture.png') $outDir -Force
Copy-Item (Join-Path $root 'assets\fonts\cmdysj.ttf') (Join-Path $outDir 'fonts\cmdysj.ttf') -Force
Copy-Item (Join-Path $root 'assets\skins\*') (Join-Path $outDir 'skins') -Recurse -Force
Write-Output '[done] 运行 release\PhiraEditor.exe（需保留同目录 dll、字体与 skins 材质包）'