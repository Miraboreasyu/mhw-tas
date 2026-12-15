# mhw-tas v1.1.1 (`mhw_tas_boot.dll` + `rng_tas.dll` & `mhw_tas_studio.exe`)

> **[新手快速上手指南（推荐先读）](docs/GETTING_STARTED.md)** | **[English Getting Started](docs/GETTING_STARTED_EN.md)** | [English README](README_EN.md) | [中文使用手册](docs/USER_MANUAL.md) | [English User Manual](docs/USER_MANUAL_EN.md) | [确定性技术说明](docs/DETERMINISM_NOTES.md)

面向 **Monster Hunter: World — Iceborne（Steam 15.23，Build `15539686`）** 的确定性 TAS（Tool-Assisted Speedrun）运行时引擎与独立外部 Dear ImGui 帧表编辑器，基于 MIRA（[`mhw-rng`](https://github.com/Miraboreasyu/mhw-rng)）微内核构建，原生协同 [`mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay)、[`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) 与 [`Better-IN-Q`](https://github.com/Miraboreasyu/Better-IN-Q)。

> **首次安装请务必先阅读 [新手快速上手指南（Getting Started）](docs/GETTING_STARTED.md)**——内含完整多 Mod 生态搭配（含 `mhw-dynres` 稳帧说明）、精确目录树、DX11 设置、启动日志自检与 5 分钟实操工作流。

---

## v1.1.1 更新日志与核心特性

### v1.1.1 改进与最新特性
- **开场过场动画（CG）跳过延迟与录像级确定性策略**：
  - 新增可持久化配置 **`auto_skip_cg_delay`**（`0..3600` ticks，默认 `0`），可在 `TAS -> Config`（滑块与 `0T / 20T / 25T / 30T` 快捷按钮）、`$rng tas config auto_skip_cg_delay <N>` 或 `mhw_tas.ini` 中设定检测到可跳过开场 CG 后等待的 tick 数再触发自动跳过。
  - **录像写入与回放强制对齐**：录制或 `Restart F0` 锁存 Frame 0 时，`.mtas` `[meta]` 自动记录该次实际的 `auto_skip_cg`（自动跳过、手动跳过或自然播完 `auto_skip_cg = 0`）与 `cg_skip_delay_ticks`；回放 / `verify` / 带录像重启时严格按录像自身的 CG 策略与目标帧率（在 `BeginRestartSequence` 阶段提前锁定 `target_fps`）执行，并屏蔽实机手动按键跳过，彻底消除跨配置回放导致的预帧 0 阶段漂移。
- **游戏内 Live `TakeOver` 自动收起面板**：
  - 点击 `TAS -> Play` 的 `TakeOver` 按钮或按下全局热键 `Alt+F6` 进入实时接管续录时，自动关闭叠加层面板将操作焦点直接交还游戏（`Splice [P]` 暂停接管仍保留面板方便逐帧微调）。

### v1.1.0 核心里程碑特性
- **DX11 Path P1 生产级 0-ULP 实时回退与 5 槽位即时存档（`mhw_tas_boot.dll` + `src/state_runtime/`）**：
  - Pre-`MtMain` 启动隔离插件 **`mhw_tas_boot.dll`**（81 个静态校验字节序言、16B 原子 CAS 安全、与 `rng_tas.dll` 零碰撞、仅导入 `KERNEL32.dll`），在引擎分配器表初始化前完成堆槽位隔离（`Slot 0x21/0x22`）与纪元引用计数隔离。
  - DX11 下支持 **0-ULP 精确回退**（`-1F` / `-10F` / `-60F` / `-300F` / 跳转任意帧 / 跳至标记点 / 跳至首帧偏移）与 **`S1..S5` 五槽位即时存档**；DX12 下自动安全降级为 `DX12:RERUN` 模式（录制/回放/快进/重跑全部不受影响）。
  - 可配置环形检查点预算（`256..4096 MB`，界面预设 `512 / 1024 / 2048 MB`）、关键帧间隔（`15..600 F`，界面预设 `30 / 60 / 120 F`）与可选悬垂指针诊断扫描（`rewind_diag_scan`）。
- **游戏内 Studio 级 6 子视图叠加层面板 + 4 个战斗 HUD + 12 组全局热键（集成 [`mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay) ABI v1）**：
  - **6 大子视图**：`Play`（播放/录制/回退/`S1..S5`/Smart Jump/慢放/录像下拉选择器/Better-IN-Q 配装绑定）、`Step`（全部 11 种条件步进 `stepuntil` + 完整暂停输入锁存）、`Frames`（Mini Piano-Roll/单帧编辑/Undo-Redo/Markers）、`RNG`（实时种子/THK/Crit/大剑刃中运 Sweetspot/MIRA 指令/指纹偏移/分支管理与滚动备份）、`Info`（完整玩家+怪物全部位遥测，完美适配 **Pinned Read-Only** 常驻监控）、`Config`（帧率/AutoRec/AutoSkip/CG Skip Delay/JoinBlock/FF/MT/Rewind/HUD/热键一站式配置）。
  - **4 个可独立隐藏的战斗 HUD**：`Frame & Rewind`（默认开启）、`Monster HP & Gauge`（默认开启）、`Monster Action`（按需开启）、`Input Viewer`（按需开启），支持 `ScrollLock` 洁净截图。
  - **12 组零冲突全局快捷键**（`F6` 一键暂停直达 `TAS -> Play` / 二次恢复关闭，`Pause`、`F7`、`F8`/`Shift+F8`、`PageDown`/`Shift+PageDown`/`PageUp`、`F5`/`Shift+F5`、`Alt+F6`、`Alt+F8`），支持面板开关与 `mhw_tas.ini` `[hotkeys]` 自定义。
- **31 个字节校验底层 Hook + 1 个 MIRA RNG Pre-Hook + Patch P1**：
  - 在 v1.0.0 基础上新增 `sMhMain::move`、`WwiseQueue1::drain`、`sMhCamera::move` 与 `sMhRender::updateDynamicResolution` 冻结 Hook，进一步稳固回退边界与 [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) 0-ULP 协同。
- **离线验证与回归升级**：**67/67 离线单元与 IPC/Rewind/Overlay 回归套件全部通过**（含 81 个 Boot Hook + 31 个 TAS Hook 字节级序言校验）。

### 核心基础能力（继承自 v1.0.0）
- 全确定性 `30..240 FPS`（含 `60`/`90`/`120`/`144`/`165`/`240`）固定步长虚拟时钟与多设备完整输入捕获/回放（手柄、102 键鼠动作位图、快捷栏、鼠标滚轮、无视差 `uMhCamera` 绝对视角同步）。
- **Turbo Tier-2 渲染跳帧（`ffmode skip`）+ 确定性作用域多线程（`ffmt tier1a|tier1b`，默认 `ff_mt_1x = auto`）** 与 **Wwise Queue1 背压降噪**。
- **Frame-0 同步屏障**、`AutoRec` 自动滚存、单人 `joinblock` 锁房、自包含 `.mtas` v1 格式与 `.fp.bin` 6 类首帧偏移诊断。
- **独立外部编辑器 TAS Studio (`mhw_tas_studio.exe`)**：64 KB Seqlock SHM + Named Pipe RPC 双通道热连接，22 列虚拟化 Piano-Roll、撤销/重做、`CAM(N-1)->Act(N)` 锁头与最短弧相机插值、分支对比与就地重跑，亦支持离线编辑 `.mtas`。
- **纯净 Release 发行包**：`mhw_tas_boot.dll` 与 `rng_tas.dll` 均仅导入 `KERNEL32.dll`；开发诊断开关在 Release 构建下编译期剔除。

---

## 环境前置要求（简版）

> 详细的多 Mod 生态矩阵、[`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) 配合指南与目录树见 **[新手快速上手指南](docs/GETTING_STARTED.md)**。

1. **游戏版本**：*Monster Hunter: World — Iceborne* Steam 15.23（Build `15539686`），**强烈推荐 DirectX 11**（启用完整 0-ULP 回退与 `S1..S5` 即时存档）。
2. **必需组件**：Stracker's Loader（`dinput8.dll`）、`!CRCBypass.dll`、**补丁版 SharpPluginLoader（`winmm.dll`）** 与 [`mhw-rng`](https://github.com/Miraboreasyu/mhw-rng)（`mhw_rng.dll`；补丁版 `winmm.dll` 已内置于 `mhw-rng` 发布包根目录）。
   - **为何必须安装补丁版 `winmm.dll`**：`MonsterHunterWorld.exe` 在 `setDefaultAppAllocator` 初始化 `sAllocatorTable[1]` **之后**才动态加载 `dinput8.dll`，仅装 Stracker's Loader 会导致 `mhw_tas_boot.dll` 加载过晚（`kBootTooLate`，禁用 DX11 回退与即时存档并降级为 Rerun-Only）。由于 `winmm.dll` 在进程启动时由游戏静态导入，**补丁版 SharpPluginLoader `winmm.dll`**（同步修复返回标题 `ResizeBuffers` 引发的 `WndProc` 输入失灵）可提前预加载 `dinput8.dll`，使 `mhw_tas_boot.dll` 在 `MtMain` 前成功挂钩。
3. **强烈推荐协同组件**：
   - [`mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay)（游戏内 6 子视图面板、4 个战斗 HUD 与 12 组全局热键）
   - [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres)（硬件 GPU 时间戳动态分辨率稳帧，100% 0-ULP 确定性安全，与 `mhw-overlay` 零冲突共存）
   - [`Better-IN-Q`](https://github.com/Miraboreasyu/Better-IN-Q)（在 `BetterINQ\BetterINQ.ini` 中配置 `[Api] Enabled=1`、`Whitelist=tas.*.dll,rng_tas.dll`）

---

## 安装 v1.1.1 发布包

从 [Releases](https://github.com/Miraboreasyu/mhw-tas/releases) 页面下载两个纯净压缩包：

1. **`mhw-tas-plugin-v1.1.1.zip`**
   - 压缩包内**仅包含游戏直接加载的两个 DLL**：
     - `nativePC/plugins/mhw_tas_boot.dll`（Pre-`MtMain` 隔离启动插件）
     - `nativePC/plugins/mhw_rng/rng_tas.dll`（MIRA TAS 核心子插件）
   - 直接解压到游戏根目录 `<GameDir>\` 即可。
2. **`mhw-tas-studio-v1.1.1.zip`**
   - 压缩包内仅包含独立可执行程序 `mhw_tas_studio.exe`。
   - 解压到任意文件夹，直接双击运行或带 `--tape path\to\tape.mtas` / `--pid <pid>` 启动。

---

## 快速上手

- **游戏内控制（搭配 `mhw-overlay`）**：按 **`F6`** 一键暂停并直达 `TAS -> Play`（再按 `F6` 恢复关闭），使用 `Tape` 下拉菜单选带、`Rec -r` / `Play -r` 自动重开录制/回放、`F8` 回退、`Shift+F5`/`F5` 读写 `S1`、`Alt+F6` 接管续录（自动收起面板）；按 **`F10`** 打开统一叠加层管理 HUD 与 `DynRes`。
- **控制台指令（按 `~` 打开 MIRA 控制台）**：
  ```text
  $rng tas record -r my_tape
  $rng tas stop
  $rng tas verify 2 my_tape --ff-all
  ```
- **外部桌面编辑**：运行 `mhw_tas_studio.exe` 自动附着 `MonsterHunterWorld.exe` 进行深度 Piano-Roll 与分支对比。

---

## 从源码编译与测试

需要安装 MSVC x64 工具链（Visual Studio 2022 / Build Tools，C++17）。

```bat
:: 1. （可选）从旁系 SDK 目录同步纯 C 头文件到 include\
sync_sdk.bat

:: 2. 编译 Release 版本 build\rng_tas.dll (TAS_DEV_TOOLS=0) 及 build\mhw_tas_boot.dll
build.bat

::    或编译带开发者诊断指令的 --dev 版本并部署到游戏目录
build.bat --dev --deploy

:: 3. 编译独立编辑器 build\mhw_tas_studio.exe
studio\build_studio.bat

:: 4. 校验 81 个 Boot Hook 序言、零碰撞及 KERNEL32.dll-only 导入
python boot\verify_boot_prologues.py

:: 5. 运行全部 67 个离线单元测试与 IPC/Rewind/Overlay 回归套件
::    （设置 MHW_TEXT_BIN=path\to\text_1523.bin 开启全部 31 个 Hook 序言字节级校验）
run_tests.bat

:: 6. 生成并校验 dist\ 下的纯净 v1.1.1 发布压缩包
python tools\package_release.py
python tools\package_release.py --check
```

---

## 开源协议

本项目基于 [MIT License](LICENSE) 开源；第三方依赖版权与许可声明见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
