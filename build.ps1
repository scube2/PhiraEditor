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
           'blockrender.cpp', 'preview_gpu.cpp', 'audio_doc.cpp', 'beat.cpp', 'chart.cpp', 'eval.cpp', 'json.cpp',
           'zip.cpp', 'common.cpp')
$srcs = @()
foreach ($n in $names) { $srcs += (Join-Path $srcDir $n) }

$exeOut = Join-Path $outDir 'PhiraEditor.exe'
$a = @('-O3', '-std=c++11', '-w', '-DUNICODE', '-D_UNICODE', '-municode', '-mwindows',
       '-I', $incDir, '-I', $thirdDir) + $srcs +
      @('-o', $exeOut, '-L', $acDir, '-laudio_core', '-lwinmm', '-lole32', '-lcomdlg32',
        '-lshell32', '-lgdi32', '-luser32', '-lgdiplus', '-lmsimg32', '-static-libgcc', '-static-libstdc++')
& $gxx @a
if ($LASTEXITCODE -ne 0) {
    Write-Output '[build failed] PhiraEditor.exe'
    exit 1
}
Write-Output '[build ok] release\PhiraEditor.exe'

# 音频分析模块（由原 audio_analyzer 界面代码编译为 PEr 进程内 DLL，不再有单独的 AAr 可执行文件）
$modSrc = Join-Path $srcDir 'audio_module\audio_module.cpp'
$modOut = Join-Path $outDir 'audio_module.dll'
if (Test-Path -LiteralPath $modSrc) {
    $m = @('-O3', '-std=c++11', '-w', '-shared', '-DUNICODE', '-D_UNICODE',
           '-I', (Join-Path $srcDir 'audio_module'), $modSrc, '-o', $modOut,
           '-L', $acDir, '-laudio_core', '-lwinmm', '-lole32', '-lcomdlg32',
           '-lshell32', '-lgdi32', '-luser32', '-lmfplat', '-lmfuuid',
           '-static-libgcc', '-static-libstdc++')
    & $gxx @m
    if ($LASTEXITCODE -ne 0) {
        Write-Output '[build failed] release\audio_module.dll'
        exit 1
    }
    Write-Output '[build ok] release\audio_module.dll'
} else {
    Write-Output "[warn] 缺少音频分析模块源码：$modSrc"
}

# 同步运行所需依赖与资源到 release\
Copy-Item (Join-Path $acDir 'audio_core.dll') $outDir -Force
$kfDll = Join-Path $root 'third_party\keyframe_core\keyframe_core.dll'
if (Test-Path -LiteralPath $kfDll) {
    Copy-Item $kfDll $outDir -Force
} else {
    Write-Output "[warn] 关键帧检测模块尚未生成（新模型训练/导出后放入 $kfDll），本次不复制 keyframe_core.dll"
}
$ortDll = Join-Path $root 'third_party\keyframe_core\onnxruntime.dll'
if (-not (Test-Path -LiteralPath $ortDll)) {
    $ortDll = Join-Path $root 'third_party\keyframe_core\snapshot_engine\onnxruntime.dll'
}
if (Test-Path -LiteralPath $ortDll) {
    Copy-Item $ortDll $outDir -Force
}
Copy-Item (Join-Path $root 'assets\default_picture.png') $outDir -Force
Copy-Item (Join-Path $root 'assets\fonts\cmdysj.ttf') (Join-Path $outDir 'fonts\cmdysj.ttf') -Force
Copy-Item (Join-Path $root 'assets\skins\*') (Join-Path $outDir 'skins') -Recurse -Force
Write-Output '[done] 运行 release\PhiraEditor.exe（需保留同目录 dll、字体与 skins 材质包）'

