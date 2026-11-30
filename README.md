# mhw-tas v1.0.0 (`rng_tas.dll` & `mhw_tas_studio.exe`)

> [English README](README_EN.md) | [中文使用手册](docs/USER_MANUAL.md) | [English User Manual](docs/USER_MANUAL_EN.md) | [确定性技术说明](docs/DETERMINISM_NOTES.md)

面向 **Monster Hunter: World — Iceborne（Steam 15.23，Build `15539686`）** 的确定性 TAS（Tool-Assisted Speedrun）运行时插件与独立外部 Dear ImGui 帧表编辑器，基于 MIRA（`mhw_rng`）插件架构构建。

---

## v1.0.0 核心特性

- **27 个静态校验底层 Hook + 1 个 MIRA RNG Pre-Hook + Patch P1**：
  - 全确定性 60 Hz / 多帧率（`30..240 FPS`，含 `60`/`90`/`120`/`144`/`165`/`240`）虚拟时钟与固定步长，消除真实 QPC 计时、单位排序与动画插值漂移。
  - 完整多设备输入捕获与回放：手柄 `cPad[0/1/Merged]` + `mHoldSec[32]`、完整 102 动作键鼠动作位图与 64-bit UI 位图、快捷栏 `F1..F4`/`1..8`、`cPlayerCommandController` 46-bit 指令/摇杆、鼠标按键/滚轮以及无视差 `uMhCamera` 绝对视角强制同步。
  - **Turbo Tier-2 渲染跳帧（`ffmode skip`）+ 确定性作用域多线程（`ffmt tier1a|tier1b`，支持 `ff_mt_1x = off|auto|on`）**：非预览帧在 `sRender::dispatchRenderWorkers` 层安全中和重型渲染与后处理计算着色器（保留 `System_CopyToBackBuffer` 屏幕预览与 DX12 Barrier），并在受控作用域内开启多线程场景/摄影机/Instance 与纯单位 MoveLine 并行执行，兼顾 3x–4.5x+ 快进速度与 0-diff 确定性；默认开启 **1x 录制/回放有界多线程 `ff_mt_1x = auto`**，当实时 1x 帧率因 CPU 过载低于目标帧率时自动单向锁存介入并发送一条聊天提示，同时严格保持 `verify` 1x 试炼纯单线程交叉验证。
  - **Wwise Queue1 背压与降噪**：高倍快进期间安全过滤非预览帧的无状态空间音频遥测（op 4/5/6/17），防止音频队列溢出卡死。
  - **Frame-0 同步屏障与状态清零**：在首个可操作帧（`f0_anchor = "ctrl"`）对称清零墙体探测环、自动运镜弹簧、50 帧 `dt` 环、肩部领先 IIR、Lerp 锚点、`cpAnimationLayer` 残留态以及惰性武器攻击碰撞节点。
  - **AutoRec 自动循环录制与防切入保护**：`autorec on` 自动按每次重启滚存至 `tas/auto/` 并带 RNG 自动重随与上限裁剪；`joinblock` 在单人 TAS 期间自动锁定房间防止中途加入破坏确定性。
  - **自包含 `.mtas` v1 格式 & `.fp.bin` 帧指纹诊断**：单文件内聚 `[meta]`、`[betterinq]`、`[rng]`（含 `master_seed`、`[thk_preset_body]`、`crit_mode`/`rate`、`sweetspot_mode`）、`[markers]` 与无损 RLE `[inputs]`；支持 `verify`（2–100 次连续重开比对）与 6 类 1st-frame-divergence 根因诊断。
  - **独立外部编辑器 TAS Studio (`mhw_tas_studio.exe`)**：64 KB Seqlock 只读共享内存 + Overlapped Named Pipe 主线程 RPC 双通道热连接，支持 22 列虚拟化 Piano Roll 帧编辑（独立动作键、`DU/DR/DD/DL`、`ST/BK`、可点击 `Hotbar`、`KBM/Mouse` 全功能弹窗与标记列）、撤销/重做、暂停输入锁存（Step Latch）、`CAM(N-1)->Act(N)` 一键锁头与最短弧相机插值、11 种条件步进（`stepuntil`）、分支对比（Branches）与内存热改即测（Rerun-to-Cursor），并可离线打开/保存任意 `.mtas` 文件。
- **纯净 Release 发行包**：`TAS_DEV_TOOLS`（`prof`/`probe`/`autoverify.ini`）与测试注入开关在 Release 构建下编译期剔除；`rng_tas.dll` 仅导入 `KERNEL32.dll`。

---

## 环境前置要求

1. **游戏版本**：*Monster Hunter: World — Iceborne* Steam 15.23（Build `15539686`）。
2. **MIRA（`mhw_rng.dll`）与配套组件**：
   - 将核心插件 `mhw_rng.dll` 及 `BetterINQ.dll` 放入 `<GameDir>\nativePC\plugins\`；
   - MIRA 子插件（`rng_tas.dll` 以及可选的 `rng_thk.dll`、`rng_crit.dll`）放入 `<GameDir>\nativePC\plugins\mhw_rng\`。
   - 若使用 SharpPluginLoader（`winmm.dll`），请使用已修复 `ResizeBuffers` 窗口过程成环问题的补丁版 `winmm.dll`。
3. **Better-IN-Q 白名单（用于 `-r` / `restart` / `verify` / `rerun` 自动重开任务）**：
   - 编辑 `<GameDir>\nativePC\plugins\BetterINQ\BetterINQ.ini`：
     ```ini
     [Api]
     Enabled=1
     Whitelist=tas.*.dll,rng_tas.dll
     ```

---

## 安装发布包

从 Release 页面下载两个压缩包：

1. **`mhw-tas-plugin-v1.0.0.zip`**
   - 压缩包内仅包含 `nativePC/plugins/mhw_rng/rng_tas.dll`。
   - 直接解压到游戏根目录 `<GameDir>\`，确认文件路径为：
     `<GameDir>\nativePC\plugins\mhw_rng\rng_tas.dll`。
2. **`mhw-tas-studio-v1.0.0.zip`**
   - 压缩包内仅包含独立可执行程序 `mhw_tas_studio.exe`。
   - 解压到任意文件夹，直接双击运行或带 `--tape path\to\tape.mtas` / `--pid <pid>` 启动。

> 详细的安装说明、全指令参数、Studio 快捷键与常见问题排查请阅读 [中文用户手册](docs/USER_MANUAL.md)。

---

## 快速上手

1. 启动游戏并在据点选择你想录制的单人任务（或在任务中准备）。
2. 按 `~` 打开 MIRA 控制台：
   - 录制新录像（经由 Better-IN-Q 自动重开并在首个可操作帧同步）：
     ```text
     $rng tas record -r my_tape
     ```
   - 停止并保存录制（保存为 `nativePC\plugins\mhw_rng\tas\my_tape.mtas` 与 `.fp.bin`）：
     ```text
     $rng tas stop
     ```
   - 以 Turbo 快进重新验证确定性（例如连续重开 2 次验证）：
     ```text
     $rng tas verify 2 my_tape --ff-all
     ```
3. 运行 `mhw_tas_studio.exe`，它将自动附着运行中的 `MonsterHunterWorld.exe`，提供帧级暂停/步进、条件断点、Piano Roll 编辑、相机轨迹插值、分支对比与就地重跑功能。

---

## 从源码编译与测试

需要安装 MSVC x64 工具链（Visual Studio 2022 / Build Tools，C++17）。

```bat
:: 1. （可选）从旁系 SDK 目录同步 7 个纯 C 头文件到 include\
sync_sdk.bat

:: 2. 编译 Release 版本 build\rng_tas.dll (TAS_DEV_TOOLS=0)
build.bat

::    或编译带开发者诊断指令 (prof/probe/autoverify.ini) 的 --dev 版本并部署到游戏目录
build.bat --dev --deploy

:: 3. 编译独立编辑器 build\mhw_tas_studio.exe
studio\build_studio.bat

:: 4. 运行全部 64 个离线单元测试与 IPC 回归套件
::    （可选：设置 MHW_TEXT_BIN=path\to\text_1523.bin 开启机器码与 Hook 序言字节级校验）
run_tests.bat

:: 5. 生成并校验 dist\ 下的纯净 v1.0.0 发布压缩包
python tools\package_release.py
python tools\package_release.py --check
```

---

## 开源协议

本项目基于 [MIT License](LICENSE) 开源；第三方依赖版权与许可声明见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
