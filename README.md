# mhw-tas v1.2.0 (`mhw_tas_boot.dll` + `rng_tas.dll` & `mhw_tas_studio.exe`)

> **[新手快速上手指南（推荐先读）](docs/GETTING_STARTED.md)** | **[English Getting Started](docs/GETTING_STARTED_EN.md)** | [English README](README_EN.md) | [中文使用手册](docs/USER_MANUAL.md) | [English User Manual](docs/USER_MANUAL_EN.md) | [确定性技术说明](docs/DETERMINISM_NOTES.md)

面向 **Monster Hunter: World — Iceborne（Steam 15.23，Build `15539686`）** 的确定性 TAS（Tool-Assisted Speedrun）运行时引擎与独立外部 Dear ImGui 帧表编辑器，基于 MIRA（[`mhw-rng`](https://github.com/Miraboreasyu/mhw-rng)）微内核构建，原生协同 [`mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay)、[`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) 与 [`Better-IN-Q`](https://github.com/Miraboreasyu/Better-IN-Q)。

> **首次安装请务必先阅读 [新手快速上手指南（Getting Started）](docs/GETTING_STARTED.md)**——内含完整多 Mod 生态搭配（含 `mhw-dynres` 稳帧说明）、精确目录树、DX11 设置、启动日志自检与 5 分钟实操工作流。

---

## v1.2.0 更新日志与核心特性

### v1.2.0 最新特性
- **猎人跟随式回放自由环绕相机（`FreeCam`）**：
  - 默认关闭（`freecam_enable = 0`），需显式启用：`$rng tas freecam on`、叠加层 `Play` / `Config`、Studio 工具栏 `FreeCam -> Enable`，或在 `mhw_tas.ini` 中设置 `freecam_enable = 1`。在 TAS 回放（1x / 慢放 `Playing`，以及 `PAUSED [PLAY]` / 空白 `Paused`）中，推动实体右摇杆、拖动鼠标（脱离前需超过防误碰阈值：150 ms 内累计 8 counts）或滚动鼠标滚轮，即可将渲染视角脱离为跟随猎人的自由环绕相机；在 `Idle`、`Recording`、`PAUSED [REC]`、`Verify10`、`Turbo`、`Restarting` 与实时多人任务中自动旁路。全程不修改 `.mtas` 录像帧或已录制的游戏输入，`uMhCamera` 模拟相机保持 100% 确定性；仅覆写并在每帧恢复 `sCamera::Viewport[0]` 的渲染矩阵。
  - **操作**：实体右摇杆 / 鼠标拖动环绕猎人旋转偏航与俯仰；滚轮缩放环绕距离（`80..3500 cm`，无地形碰撞）；按实体 **`R3`**（或可配置热键 `[hotkeys] key_freecam_reset`、UI `Reset View`、`$rng tas freecam reset`）立即切回录像原相机，并触发干净的 TAA / 运动模糊相机切换（camera cut）。
  - **确定性与仅观看会话护栏**：在 **`Paused`** 中旋转 / 缩放会保存并恢复 `cUnit` MoveLine 剔除掩码，对模拟影响为 `0 ULP`，恢复播放继续逐位一致回放。在活跃 **`Playing`** 中脱离会因相机视锥可见性 / LOD 副作用将本次回放标记为 `FREECAM:VIEW` 仅观看会话；在干净的 `Play` 重开、`Rewind` 或 `LoadSlot` 前，`Take Over Record`、`SaveStateSlot`、`RebaselineFp`、Rewind 环形缓存捕获以及 `SaveTape` 的 `.fp.bin` 覆写均被拦截。设置 `freecam_pause_only = 1` 可将脱离严格限制在 `Paused` 帧，避免活跃 `Playing` 被污染。
  - **CLI 与 INI**：`$rng tas freecam [status|on|off|toggle|reset|pause_only <0|1>|invert_y <0|1>|sens <mouse> [stick] [zoom]|mouse <0.01..2.0>|stick <20..720>|zoom <1.02..1.50>]`（别名 `fc` / `free_cam`；`pause_only` / `invert_y` 同时支持 `on|off|toggle|status`），以及 `$rng tas config freecam_*`；`mhw_tas.ini` 使用 `freecam_enable`（默认 `0`）、`freecam_pause_only`、`freecam_invert_y`、`freecam_mouse_sens`（默认 `0.12`）、`freecam_stick_sens`（默认 `160` d/s）、`freecam_zoom_step`（默认 `1.12`）与 `[hotkeys] key_freecam_reset`。
  - **叠加层与 Studio UI**：游戏内叠加层 `Play` 与 `Config` 视图提供 FreeCam 开关 / 参数控制、`Reset Cam (R3)` / `Reset View (R3)` 与 `FREECAM` / `FREECAM:VIEW` 状态胶囊（`Config` 紧凑显示 `FC:VIEW`）；`mhw_tas_studio.exe` 工具栏提供 `FreeCam` 弹出菜单（Enable、Pause-Only、Invert Y、Reset View）。
- **Rewind / LoadSlot 稳定性与路径修复**：
  - `mhw_tas_boot.dll` 的隔离范围扩展至 **99 个**字节校验 Hook：`sShareRecord` 路由至 `Slot 0x21`，`sWwiseDriver` 音效库（soundbank）生命周期路由至 `Slot 0x22`，`sMhRender` 动态 RT 缓存路由至 `Slot 0x21` 并置于非追踪资源加载状态，`nDraw::Material` 内嵌的 `nTimeline` / `MaterialAnimation::Work` 子分配路由至 `Slot 0x21`；僵尸 FIFO 上限为 `512 MB` / `8192` 个 Slab，并优先保留 `Slot 0x0C`。
  - Rewind 的 `.bss` 快照纳入 Havok `hkLargeBlockAllocator`（`0x051FC390..0x051FC540`），与 `Slot 0x17` 一并快照 / 恢复；同时加固 Win32 UTF-8 <-> Wide 录像路径转换缓冲区。
- **实验性（Experimental）内嵌配装 / 道具 / 径向菜单 / 猫饭 / 游戏选项（回放无需 Better-IN-Q）**：
  - **明确标记为实验性功能**：`.mtas` 可携带以下自包含的 Base64 + 帧头 CRC32 段：`[equip]`（武器类型/ID、弩枪客制零件、猎虫、特殊强化、克制强化、防具与等级、护石、衣装与升级、装饰品，以及可选武器外观/挂饰/自定义零件/冥赤觉醒、防具外观与染色）、`[items]`（24 格道具袋、16 格弹药、40 格道具栏、40 格弹药栏、4 组 × 8 槽径向轮盘、径向名称与当前手柄/键鼠轮盘）、`[item_hide]`（`0x190` 字节 / 3200 可见性位）、`[food]`（8 项猫饭数值）与 `[options]`（`0x80` 字节 `cUserData` 用户选项块，仅按掩码同步确定性相关项）。
  - **应用内嵌数据不依赖 Better-IN-Q**：回放期间应用内嵌装备/道具/径向/猫饭/选项**无需安装 Better-IN-Q**，且可在不拥有对应装备、装饰品、克制强化、道具袋物品或联动动作（如巫师 Igni）的存档上生效；临时 scratch 槽会在离开任务前与 HUD 初始化前于内存中解锁联动动作（Witcher Igni / FF14 Jump / RE 等）并自动恢复。注意：`-r` 等自动重开流程仍依赖 Better-IN-Q，`stamp biq` 抓取 BIQ 配装时亦需要 BIQ。
  - **零永久存档改动与安全默认值**：所有内嵌数据仅通过 scratch 槽在内存中临时应用，并在任务退出、离图、原生恢复或 `stop` 时自动还原，不写入永久存档。运行时开关不持久化到 `mhw_tas.ini`：`Apply` 默认开启、`Items/Radial` 默认开启、`Embed on Rec` 默认开启，而 **`Layered` / `apply_layered` 默认关闭**，以保留玩家自己的防具外观以及武器外观/挂饰；只有显式开启后才应用录像中的外观与染色。
  - **与 Better-IN-Q 共存**：当内嵌 `[food]` 生效时，插件仅在当前会话通过临时 `PatchSessionConfig` 向 Better-IN-Q 发送 `food = -1` 抑制其全局猫饭覆盖，**不会修改 `BetterINQ.ini`**，避免录像猫饭被覆盖。
  - **精确入口**：控制台 `$rng tas equip [status]`（别名 `loadout`）、`$rng tas equip stamp [tape]`（别名 `attach` / `save`）、`$rng tas equip biq [setId|auto] [tape]`（别名 `frombiq`）、`$rng tas equip clear [tape]`（别名 `remove`）、`$rng tas equip on|off`、`$rng tas equip layered on|off`、`$rng tas equip items on|off`、`$rng tas equip record on|off`；叠加层 `Embedded Tape Loadout` 区提供 `Stamp Live` / `Stamp BIQ Set` / `Clear Embedded` 与 `Apply` / `Layered` / `Items/Radial` / `Embed on Rec` 复选框；Studio 的 `Embedded Tape Loadout:` 区提供 `Stamp Live -> Tape` / `Stamp from BIQ -> Tape` / `Clear Embedded` 与同名复选框。
  - **跨存档确定性关键提醒（必须阅读）**：跨不同存档文件回放时，所有影响游戏逻辑的读盘选项必须严格一致，包括 **镜头距离（Camera Distance）**、**冲刺操作（Dash Controls）**、**自动收刀（Auto-Sheathe）**、**方向键类型（Directional Control Type）**、**R1/R2 Swap**、**相机风格/追踪（camera style/tracking）** 等。`[options]` 会尝试在内存中临时同步确定性关键选项（不触碰 HUD、伤害数字、震动、按键提示图标等），但它不是万能兜底；若跨存档仍出现偏移，请先手动逐项核对并对齐上述游戏内选项。
- **Hub Warmup QuickReset 与 Frame-0 `uEnemy` 非活跃槽清理**：
  - 新增持久化配置 **`hub_warmup_quickreset`**（`0/1`，默认 `1`；解析别名 `hub_warmup`）与 `$rng tas hub_warmup [on|off|status]`：针对从集会所出发的 `Play` / `RerunTo`（含 `.fp.bin`）、`Verify10` 及换装 `ResetToHub -> HubApplyLoadout`，自动将一次性的 Hub 预热进场串接为立即的同类任务内 `QuickReset`（`setId = -1`），目标实现 Hub 出发与 QuickReset 的 0-ULP 对齐。
  - Frame-0 同步屏障新增 `ResetActiveEnemiesF0StateSEH`：非破坏性清理非活跃 `uEnemy` 动画槽（仅 `motId == -1`）、延迟碰撞非活跃节点与死亡/重复活跃项，同时保留活跃动作槽与计时器。
- **Playing 亚毫米 ULP 容差与有符号 ULP 十六进制诊断**：
  - 新增持久化配置 **`play_ulp_tolerance`**（`0/1`，默认 `1`；解析别名 `ulp_tolerance`）与 `$rng tas ulp_tolerance [on|off|status]`。仅在 **`Playing`** 模式容忍不超过 **`0.005 cm`** 的有限浮点舍入漂移（`plPos` / `emPos`），并带近零 ULP 误报保护及动作/标记/HP/RNG/任务计时/耐力/冰咒槽/头破等子状态一致性校验；**`Verify` 仍严格保持 0-ULP**。
  - 新增有符号 ULP 十六进制差异格式 `field=0xEXP->0xACT(ulp=+N,d=...)`（如 `plPos.x=0x44E9C81F->0x44E9C822(ulp=+3,d=...)`），并将 `-0.0/+0.0` 规范化，便于亚 ULP 偏移定位。
- **录像原子重命名（Tape Rename）**：
  - 新增 `$rng tas rename <new_name>`（当前录像）或 `$rng tas rename <old_name> <new_name>`（别名 `ren` / `mv`），原子移动 `.mtas` 与可选 `.fp.bin`（后者失败会回滚 `.mtas`），支持仅大小写改名、拒绝目标碰撞、可将 `auto/` 录像提升为手动录像；仅允许在 `Idle` / `Paused` 且未处于 AutoRec 时执行。
  - 叠加层 `TAS -> RNG -> Branches & Tapes` 提供 `Ren Cur` 与逐条 `Ren`（内联 `OK` / `X`）；Studio 提供 `Rename Cur` 与逐条 `Ren`（内联 `OK` / `Cancel`）。
- **基础设施与发行工程**：
  - 新增 Profile A 精确捕获服务 API：`include/mhw_tas_capture_api.h`，服务名 `mhw.tas.capture`（API v1），提供 post-main-move / cmd-ctrl / move-line / contacts / pre-active-tick 固定回调。
  - Hook 工程迁移至 `mhw_hook` 子模块（`third_party/mhw_hook`）；`mhw_tas_boot.dll` 增至 **99 个**字节校验 Hook，并增加启动退出期 `MtScalableAllocator::operator delete`（`MtScalableAllocator_HeaderDelete`）保护，避免对 boot 头页指针执行 `MtDefaultAllocator::Free` 时读取非法 `[ptr - 0x10]`。
  - 新增 GitHub Actions 滚动 `nightly` 构建：自动编译插件与 Studio、运行离线测试、打包 nightly 发行包并发布预发行版本；Release 标签包仍固定为 `mhw-tas-plugin-v1.2.0.zip` 与 `mhw-tas-studio-v1.2.0.zip`。
  - 同时持久化 `play_end_mode`（`pause` / `end_quest` / `continue`，默认 `pause`），可在 `TAS -> Config -> On Play End`、Studio `End:Pause` / `End:Quest` / `End:Unfrz` 或 `$rng tas play_end` 配置。

### 上一周期增强（CG 跳过策略与 Live TakeOver）
- **开场过场动画（CG）跳过延迟与录像级确定性策略**：
  - 新增可持久化配置 **`auto_skip_cg_delay`**（`0..3600` ticks，默认 `0`），可在 `TAS -> Config`（滑块与 `0T / 20T / 25T / 30T` 快捷按钮）、`$rng tas config auto_skip_cg_delay <N>` 或 `mhw_tas.ini` 中设定检测到可跳过开场 CG 后等待的 tick 数再触发自动跳过。
  - **录像写入与回放强制对齐**：录制或 `Restart F0` 锁存 Frame 0 时，`.mtas` `[meta]` 自动记录该次实际的 `auto_skip_cg`（自动跳过、手动跳过或自然播完 `auto_skip_cg = 0`）与 `cg_skip_delay_ticks`；回放 / `verify` / 带录像重启时严格按录像自身的 CG 策略与目标帧率（在 `BeginRestartSequence` 阶段提前锁定 `target_fps`）执行，并屏蔽实机手动按键跳过，彻底消除跨配置回放导致的预帧 0 阶段漂移。
- **游戏内 Live `TakeOver` 自动收起面板**：
  - 点击 `TAS -> Play` 的 `TakeOver` 按钮或按下全局热键 `Alt+F6` 进入实时接管续录时，自动关闭叠加层面板将操作焦点直接交还游戏（`Splice [P]` 暂停接管仍保留面板方便逐帧微调）。

### v1.1.0 核心里程碑特性
- **DX11 Path P1 生产级 0-ULP 实时回退与 5 槽位即时存档（`mhw_tas_boot.dll` + `src/state_runtime/`）**：
  - Pre-`MtMain` 启动隔离插件 **`mhw_tas_boot.dll`**（99 个静态校验字节序言、16B 原子 CAS 安全、与 `rng_tas.dll` 零碰撞、仅导入 `KERNEL32.dll`），在引擎分配器表初始化前完成堆槽位隔离（`Slot 0x21/0x22`）与纪元引用计数隔离，并在退出期保护 boot 头页分配器的 `operator delete` 路径。
  - DX11 下支持 **0-ULP 精确回退**（`-1F` / `-10F` / `-60F` / `-300F` / 跳转任意帧 / 跳至标记点 / 跳至首帧偏移）与 **`S1..S5` 五槽位即时存档**；DX12 下自动安全降级为 `DX12:RERUN` 模式（录制/回放/快进/重跑全部不受影响）。
  - 可配置环形检查点预算（`256..4096 MB`，界面预设 `512 / 1024 / 2048 MB`）、关键帧间隔（`15..600 F`，界面预设 `30 / 60 / 120 F`）与可选悬垂指针诊断扫描（`rewind_diag_scan`）。
- **游戏内 Studio 级 6 子视图叠加层面板 + 4 个战斗 HUD + 12 组全局热键（集成 [`mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay) ABI v1）**：
  - **6 大子视图**：`Play`（播放/录制/回退/`S1..S5`/Smart Jump/慢放/录像下拉选择器/Better-IN-Q 配装绑定）、`Step`（全部 11 种条件步进 `stepuntil` + 完整暂停输入锁存）、`Frames`（Mini Piano-Roll/单帧编辑/Undo-Redo/Markers）、`RNG`（实时种子/THK/Crit/大剑刃中运 Sweetspot/MIRA 指令/指纹偏移/分支管理与滚动备份）、`Info`（完整玩家+怪物全部位遥测，完美适配 **Pinned Read-Only** 常驻监控）、`Config`（帧率/AutoRec/AutoSkip/CG Skip Delay/JoinBlock/FF/MT/Rewind/HUD/热键一站式配置）。
  - **4 个可独立隐藏的战斗 HUD**：`Frame & Rewind`（默认开启）、`Monster HP & Gauge`（默认开启）、`Monster Action`（按需开启）、`Input Viewer`（按需开启），支持 `ScrollLock` 洁净截图。
  - **12 组零冲突全局快捷键**（`F6` 一键暂停直达 `TAS -> Play` / 二次恢复关闭，`Pause`、`F7`、`F8`/`Shift+F8`、`PageDown`/`Shift+PageDown`/`PageUp`、`F5`/`Shift+F5`、`Alt+F6`、`Alt+F8`），支持面板开关与 `mhw_tas.ini` `[hotkeys]` 自定义。
- **31 个字节校验底层 Hook + 1 个 MIRA RNG Pre-Hook + Patch P1**：
  - 在 v1.0.0 基础上新增 `sMhMain::move`、`WwiseQueue1::drain`、`sMhCamera::move` 与 `sMhRender::updateDynamicResolution` 冻结 Hook，进一步稳固回退边界与 [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) 0-ULP 协同。
- **离线验证与回归升级**：**71/71 离线单元与 IPC/Rewind/Overlay/Embedded-Loadout/FreeCam 回归套件全部通过**（含 99 个 Boot Hook + 31 个 TAS Hook 字节级序言校验）。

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

## 安装 v1.2.0 发布包

从 [Releases](https://github.com/Miraboreasyu/mhw-tas/releases) 页面下载两个纯净压缩包：

1. **`mhw-tas-plugin-v1.2.0.zip`**
   - 压缩包内**仅包含游戏直接加载的两个 DLL**：
     - `nativePC/plugins/mhw_tas_boot.dll`（Pre-`MtMain` 隔离启动插件）
     - `nativePC/plugins/mhw_rng/rng_tas.dll`（MIRA TAS 核心子插件）
   - 直接解压到游戏根目录 `<GameDir>\` 即可。
2. **`mhw-tas-studio-v1.2.0.zip`**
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

:: 4. 校验 99 个 Boot Hook 序言、零碰撞及 KERNEL32.dll-only 导入
python boot\verify_boot_prologues.py

:: 5. 运行全部 71 个离线单元测试与 IPC/Rewind/Overlay/Embedded-Loadout/FreeCam 回归套件
::    （设置 MHW_TEXT_BIN=path\to\text_1523.bin 开启全部 31 个 Hook 序言字节级校验）
run_tests.bat

:: 6. 生成并校验 dist\ 下的纯净 v1.2.0 发布压缩包
::    （mhw-tas-plugin-v1.2.0.zip / mhw-tas-studio-v1.2.0.zip）
python tools\package_release.py
python tools\package_release.py --check
```

---

## 许可协议

本项目采用自定义的源码可见许可 **MIT + NO ANTHROPIC License（`MITNA-Strict-1.0`，SPDX：`LicenseRef-MITNA-Strict-1.0`）**，详见 [LICENSE](LICENSE)。该许可在未修改的 MIT 许可文本之外附加 NA-STRICT-1.0 限制，**并非 OSI 认可的开源许可，也不是单纯的 MIT License**。第三方依赖版权与许可声明见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
