# 更新方式说明（PhiraEditor）

本文说明如何修改源码与资源、重新构建程序、验证以及发布到 GitHub。

## 1. 环境要求

- Windows 10 / 11（程序使用 Win32、Direct3D 11 动态加载、GDI+）。
- PowerShell（Windows 自带即可）。
- MinGW-w64 的 `g++`，支持 C++11；已在 TDM-GCC 4.9.2 上验证。
  - 脚本优先从 `PATH` 中查找 `g++`；找不到时使用默认路径 `C:\Program Files (x86)\Dev-Cpp\MinGW64\bin\g++.exe`。
  - 如需更换编译器路径，修改 `build.ps1` 顶部的 `$gxx` 默认值即可。
- 运行时无需安装额外图形库：D3D11 与 D3DCompiler 通过系统 DLL 动态加载；系统不支持 D3D11 时自动回退 GDI+ / WARP。

## 2. 目录说明

| 路径 | 作用 |
|---|---|
| `src/*.cpp` | 主程序源码（入口、界面、编辑、预览求值、GPU 渲染等） |
| `src/include/*.h` | 全部头文件 |
| `third_party/stb_vorbis.c` | OGG Vorbis 解码（供打击音效加载使用） |
| `third_party/audio_core/audio_core.dll` | 运行必需的解码 DLL |
| `third_party/audio_core/libaudio_core.a` | 链接时使用的导入库（预编译） |
| `assets/default_picture.png` | 默认封面 / 背景 |
| `assets/fonts/cmdysj.ttf` | 预览 HUD 字体 |
| `assets/skins/` | note-skin 材质包（贴图、打击音效、`info.yml`） |
| `release/` | 可直接运行的程序及同步好的运行资源 |
| `build.ps1` / `build.bat` | 一键构建脚本 |
| `tools/` | 开发辅助源码（音效 / 测试音频生成） |

## 3. 修改与本地构建

1. 关闭正在运行的 `release\PhiraEditor.exe`（否则链接或复制时可能无法覆盖文件）。
2. 按需修改：
   - 程序逻辑：修改 `src\` 下的 `.cpp` / `.h`；新增 `.cpp` 时要把文件名加入 `build.ps1` 的 `$names` 列表。
   - 界面素材：修改 `assets\` 下的字体、默认图或 `assets\skins\` 材质包。
   - 解码库：替换 `third_party\audio_core\` 中的 `audio_core.dll` 与 `libaudio_core.a`（两者必须来自同一次构建，头文件 `src\include\audio_core.h` 需与 DLL 接口一致）。
3. 在仓库根目录运行：

   ```bat
   build.bat
   ```

   或：

   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1
   ```

4. 脚本会：
   - 用 `g++ -O3 -std=c++11` 编译 `src\` 下 14 个源文件，输出 `release\PhiraEditor.exe`；
   - 把 `third_party\audio_core\audio_core.dll`、`assets\default_picture.png`、`assets\fonts\cmdysj.ttf` 复制到 `release\`；
   - 把 `assets\skins\` 同步到 `release\skins\`。
5. 如构建失败，检查 `build.ps1` 输出的 `[build failed]` 提示；常见原因是未找到 `g++` 或程序仍在运行。

## 4. 本地验证

- 双击 `release\PhiraEditor.exe`，确认同目录存在 `audio_core.dll`、`default_picture.png`、`fonts\cmdysj.ttf`、`skins\`。
- 打开一个 `.pez` / `.zip` 谱面试跑预览：检查音符下落、判定线运动、打击特效、HUD（分数 / 准确率 / 连击）、背景压暗裁切，以及预览右下角渲染后端标识。
- 测试 `Ctrl+S` / “另存为…”：未创建文件时创建保存；已打开文件原地保存；另存后仍停留在原文件。
- 测试编辑弹窗、撤销 / 重做、时间轴鼠标位置缩放（`Ctrl+滚轮`）。
- 修改功能后，建议同步更新 `README.md` 中对应的界面、快捷键、材质包或导出说明。

## 5. 发布到 GitHub

1. 确认工作区干净并只包含需要的文件：

   ```bat
   git status
   ```

   注意：`release\`、`assets\`、`third_party\audio_core\` 下的二进制文件需要随仓库提交，方便直接下载运行；不要提交个人谱面、测试截图或临时文件。

2. 提交并推送：

   ```bat
   git add .
   git commit -m "说明本次修改"
   git push origin main
   ```

   （如果默认分支名是 `master`，把 `main` 换成 `master`。）

3. 如果使用 GitHub Releases 发布可执行文件：在仓库页面 `Releases` → `Draft a new release`，填写版本标签与说明，将整个 `release\` 目录打包为 zip 上传（必须包含 exe、`audio_core.dll`、`default_picture.png`、`fonts\`、`skins\`）。

4. 首次上传前在 GitHub 新建同名空仓库（Repository name 填 `PhiraEditor`），**不要勾选 Add README、Add .gitignore、Add license**（本地已包含 README 与 `.gitignore`，避免产生分叉提交），然后在本目录关联远程仓库：

   ```bat
   git init
   git branch -M main
   git remote add origin https://github.com/<你的用户名>/PhiraEditor.git
   git add .
   git commit -m "Initial commit"
   git push -u origin main
   ```

## 6. 注意事项

- `release\` 是完整可运行目录；只复制 `PhiraEditor.exe` 而不带 `audio_core.dll`、`fonts\`、`skins\` 会导致解码失败或贴图 / 字体缺失。
- 不要直接编辑 `release\` 里的资源后忘记同步回 `assets\`，否则下次构建会被覆盖。
- 每次修改 `src\` 或资源后都重新运行 `build.bat`，确保 `release\` 与源码一致。
- 发布前请确认 README 中的目录结构与实际文件一致。