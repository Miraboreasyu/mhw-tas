# mhw-tas v1.2.0 新手快速上手指南（Getting Started）

> [English Getting Started](GETTING_STARTED_EN.md) | [返回 README](../README.md) | [完整中文用户手册](USER_MANUAL.md) | [确定性技术说明](DETERMINISM_NOTES.md)

`mhw-tas` 是一套面向 **Monster Hunter: World — Iceborne（Steam 15.23，Build `15539686`）** 的确定性 TAS（Tool-Assisted Speedrun）引擎，支持 **DX11 Path P1 零误差（0-ULP）实时回退与 5 槽位即时存档**、**游戏内完整控制面板与 12 组全局快捷键**，以及独立外部编辑器 **`mhw_tas_studio.exe`**。

由于 MHW TAS 需要底层加载器、确定性 RNG 内核、统一叠加层与任务重开插件协同工作，本指南将带你 **一步到位配齐完整生态（含 `mhw-dynres` 动态分辨率稳帧搭配）**，并在 5 分钟内跑通第一条录像与回退流程。

---

## 1. 多 Mod 协同生态总览（Mod Stack Matrix）

### 1.1 组件清单（必需 / 强烈推荐 / 可选）

| 层级 | 组件 | 仓库 / 来源 | 必需程度 | 核心作用 |
| :--- | :--- | :--- | :--- | :--- |
| **底层加载器** | **Stracker's Loader** (`dinput8.dll`) | Nexus Mods（社区标准） | **必需** | 加载 `nativePC\plugins\` 下的 C++ 原生 DLL 插件 |
| **底层加载器** | **`!CRCBypass.dll`** | Nexus Mods（15.23 必备） | **必需** | 解除 15.23 内存校验保护，允许安装底层 Hook |
| **底层加载器** | **补丁版 SharpPluginLoader (`winmm.dll`)** | 已内置于 [`Miraboreasyu/mhw-rng`](https://github.com/Miraboreasyu/mhw-rng) 发布包根目录 | **必需** | 进程启动时通过静态导入提前预加载 `dinput8.dll`，使 `mhw_tas_boot.dll` 在 `MtMain` 前完成挂钩（启用 DX11 回退/即时存档必备）；同时修复返回标题画面时 `ResizeBuffers` 重复挂接窗口过程成环导致的**键鼠/手柄输入失灵**问题 |
| **确定性内核** | **`mhw-rng` (MIRA 微内核)** | [`Miraboreasyu/mhw-rng`](https://github.com/Miraboreasyu/mhw-rng) | **必需** | 提供确定性 RNG / MasterSeed / Hook 调度主机，承载 `rng_tas.dll` 及可选子插件 `rng_thk.dll`、`rng_crit.dll` |
| **TAS 引擎** | **`mhw-tas`** (`mhw_tas_boot.dll` + `rng_tas.dll` + 可选 `mhw_tas_studio.exe`) | **本仓库** ([`Miraboreasyu/mhw-tas`](https://github.com/Miraboreasyu/mhw-tas)) | **必需** | `mhw_tas_boot.dll`（Pre-`MtMain` 内存隔离，82 个字节校验 Boot Hook，仅导入 `KERNEL32.dll`，驱动 DX11 0-ULP 回退/即时存档）+ `rng_tas.dll`（31 个校验 Hook + 游戏内 UI + 快捷键） |
| **游戏内 UI & 快捷键** | **`mhw-overlay`** | [`Miraboreasyu/mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay) | **强烈推荐** | 统一 DX11/DX12/4K HDR 2D 叠加层：提供 **6 子视图 Studio 级游戏内 TAS 面板**、**12 组全局快捷键**、**Pin 只读常驻模式** 与 **4 个可独立隐藏的战斗 HUD** |
| **稳帧动态分辨率** | **`mhw-dynres`** | [`Miraboreasyu/mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) | **强烈推荐** | 基于硬件 GPU 时间戳动态调节游戏原生 `ContentScale`，**4K / 高画质 / 多叠加层同开时稳住目标帧率**，且对 TAS 确定性 **100% 零影响** |
| **无缝重开 & 配装** | **`Better-IN-Q`** | [`Miraboreasyu/Better-IN-Q`](https://github.com/Miraboreasyu/Better-IN-Q) | **强烈推荐** | 实现 `-r` / `Play -r` / `Rec -r` / `Restart F0` / `Verify10` 一键无缝重开、录像 `[betterinq]` 配装/猫饭绑定与 AutoRec 联动 |

> **为什么必须安装补丁版 SharpPluginLoader（`winmm.dll`）？**
> `MonsterHunterWorld.exe` 是在 `setDefaultAppAllocator` 已初始化 `sAllocatorTable[1]` **之后**才动态加载 `dinput8.dll` 的，因此仅安装 Stracker's Loader 会导致 `mhw_tas_boot.dll` 加载过晚（触发 `kBootTooLate`，禁用 DX11 回退与即时存档并降级为 Rerun-Only 模式）。由于 `winmm.dll` 由游戏在进程启动时静态导入，**补丁版 SharpPluginLoader `winmm.dll`**（已打包在 [`Miraboreasyu/mhw-rng`](https://github.com/Miraboreasyu/mhw-rng) 发布包根目录，并同步修复返回标题 `ResizeBuffers` 引发的 `WndProc` 输入失灵）能够提前预加载 `dinput8.dll`，确保 `mhw_tas_boot.dll` 在 `MtMain` 之前完成 Hook。

---

### 1.2 为什么强烈推荐搭配 `mhw-dynres`？（核心配合说明）

在 4K 高画质、复杂场景（如古代树森林、虚黑城黑龙火焰特效）下进行 **1x 实时 TAS 录制 / 回放观察**，或同时开启 `mhw-overlay` 面板与战斗 HUD 时，GPU 渲染负载波动很容易导致实时帧率跌破目标帧率（例如 60 FPS 或 90 FPS），让手操录制的体感发粘、节拍不稳。

[`Miraboreasyu/mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) 专门为此设计，与 `mhw-tas` 是绝配：

1. **硬件 GPU 时间戳闭环稳帧**：`mhw-dynres` 直接读取 GPU 帧耗时并驱动 MHW 原生 `ContentScale` 分辨率倍率，在特效爆发瞬间平滑微调渲染分辨率，死守你设定的目标帧率（如 `60` / `90` / `120 FPS`），让 1x 实录与回放观感始终丝滑。
2. **100% 0-ULP 确定性安全**：`mhw-dynres` **只调整渲染管线的画面缩放比例（`ContentScale`）**，绝不修改物理模拟步长、逻辑帧时钟、输入采样或任何 RNG 状态。同时 `rng_tas.dll` 内置了原版动态分辨率冻结 Hook（`sMhRender::updateDynamicResolution`），二者分工清晰、互不干扰，录制与验证结果保持 **0-ULP 完全一致**。
3. **与 `mhw-overlay` 零冲突无缝共存**：
   - 装有 `mhw-overlay` 时，`mhw-dynres` 自动将自己的控制页注册为统一面板里的 **`DynRes`** 标签页，并提供可选开关的 **`DynRes Status Pill`**（实时分辨率倍率/GPU 耗时角标）。
   - `mhw-dynres` 会**自动把裸按 `F10` 让渡给 `mhw-overlay` 的统一面板开关**，不再抢占快捷键；其自身热键（`F9` / `F11`）也与 `mhw-tas` 的 12 组默认热键完全避开。
4. **推荐用法**：在 `F10` -> `DynRes` 标签页中，将 **Target FPS** 设为与你在 `TAS -> Config` 中一致的目标帧率（如 `60` 或 `90`），并保留合适的分辨率下限（如 4K 下设 `0.70–1.00`）。

---

## 2. 完整安装目录结构

将各组件解压至游戏根目录 `<MHW Root>`（即包含 `MonsterHunterWorld.exe` 的文件夹）。请**特别核对 `mhw_tas_boot.dll` 与 `rng_tas.dll` 各自所在的层级**：

```text
<MHW Root>\
├── MonsterHunterWorld.exe
├── dinput8.dll                              # [必需] Stracker's Loader
├── winmm.dll                                # [必需] 补丁版 SharpPluginLoader (来自 mhw-rng 发布包根目录；提前预加载 dinput8.dll 以启用 DX11 回退)
└── nativePC\
    └── plugins\
        ├── !CRCBypass.dll                   # [必需] 15.23 CRC 绕过 (放在 plugins 根目录)
        ├── mhw_tas_boot.dll                 # [必需] 来自 mhw-tas-plugin-v1.2.0.zip (⚠️ 必须在 plugins\ 根目录，不可放进 mhw_rng\!)
        ├── mhw_rng.dll                      # [必需] MIRA 微内核 (来自 mhw-rng)
        ├── mhw_rng.ini                      # [必需] MIRA 配置 (来自 mhw-rng)
        ├── mhw_overlay.dll                  # [强烈推荐] 统一 2D 叠加层 (来自 mhw-overlay)
        ├── mhw_overlay.ini                  # [强烈推荐] 叠加层配置 (自动生成/来自 mhw-overlay)
        ├── mhw_dynres.dll                   # [强烈推荐] 动态分辨率稳帧 (来自 mhw-dynres)
        ├── mhw_dynres.ini                   # [强烈推荐] 动态分辨率配置 (自动生成/来自 mhw-dynres)
        ├── BetterINQ.dll                    # [强烈推荐] 任务重开与配装管理 (来自 Better-IN-Q)
        ├── BetterINQ\
        │   └── BetterINQ.ini                # [强烈推荐] 需配置 [Api] 白名单 (见下文)
        └── mhw_rng\
            ├── rng_tas.dll                  # [必需] 来自 mhw-tas-plugin-v1.2.0.zip (MIRA 子插件)
            ├── rng_thk.dll                  # [可选] AI 招式序列控制 (来自 mhw-rng)
            ├── rng_crit.dll                 # [可选] 会心掷骰控制 (来自 mhw-rng)
            └── tas\                         # [自动生成] 录像 *.mtas、指纹 *.fp.bin、mhw_tas.ini、auto\、backups\

<任意独立目录>\
└── mhw_tas_studio.exe                       # [可选] 来自 mhw-tas-studio-v1.2.0.zip，独立桌面编辑器
```

### Better-IN-Q API 白名单配置（启用 `-r` 自动重开必做）

编辑 `<MHW Root>\nativePC\plugins\BetterINQ\BetterINQ.ini`，确保包含：

```ini
[Api]
Enabled=1
Whitelist=tas.*.dll,rng_tas.dll
```

---

## 3. 推荐游戏内画面与环境设置

为获得完整的 **0-ULP 回退 / 即时存档体验** 与最佳录制稳定性，建议按如下设置配置游戏：

1. **强烈推荐使用 DirectX 11（`DirectX12Enable=Off`）**：
   - **DX11**：完整启用 Path P1 内存隔离架构，支持 **0-ULP 实时帧级回退（`-1F` / `-10F` / `-60F` / `-300F` / 任意帧）** 与 **`S1..S5` 五槽位即时存档**，状态栏显示绿色 **`0-ULP`** 徽章。
   - **DX12**：引擎会自动安全降级为 **`DX12:RERUN`** 模式——录制、回放、Turbo 快进、条件步进、游戏内面板、TAS Studio 与 **Rerun-to-Frame（从 F0 快进重跑至目标帧）** 均可正常使用，仅禁用内存级即时回退与 `S1..S5` 存档槽。
   - 切换方式：在主菜单「选项 -> 显示 -> DirectX 12 API」设为**关闭**，或编辑游戏根目录 `graphics_option.ini` 中 `DirectX12Enable=Off`，然后重启游戏。
2. **显示模式：无边框窗口（Borderless Windowed）**：
   - 配合 `mhw-overlay` 叠加层、Alt-Tab 切出桌面及双屏使用 `mhw_tas_studio.exe` 时最稳定，避免独占全屏切窗触发多余的 SwapChain 重建。
3. **帧率上限与 `Target FPS` 对齐**：
   - 游戏内「帧率上限」设为与 `TAS -> Config -> Target FPS` 一致的数值（如 `60` 或 `90`，或设为「无限制」交由 `mhw-dynres` + 垂直同步/驱动限帧协同控制），并确保 `mhw-dynres` 的 `Target FPS` 与之一致。
4. **存档与多人隔离建议**：
   - 建议准备一个专门的 TAS 练习存档位，按需在 Steam 属性中关闭 Steam Cloud 以免实验存档同步覆盖主力存档。
   - 默认已开启 `join_block = 1`（单人 TAS 期间自动锁房防切入），建议在「单人在线 / 私人集会所」中录制。
5. **重开前关闭游戏内聊天框**：
   - 触发 `-r` / `Restart F0` / `Verify10` 前请确保原生聊天输入框已关闭，避免游戏拦截键盘输入。
6. **跨存档回放时的确定性选项对齐（重要）**：
   - 在不同存档之间回放同一份 `.mtas` 时，请严格保持所有影响游戏逻辑的读盘选项一致：**镜头距离（Camera Distance）**、**冲刺操作（Dash Controls）**、**自动收刀（Auto-Sheathe）**、**方向键类型（Directional Control Type）**、**R1/R2 Swap**、**相机风格/追踪（camera style/tracking）** 等。
   - v1.2.0 的 `[options]` 段会尝试在内存中临时同步确定性关键选项（不触碰 HUD、伤害数字、震动、按键提示图标等），但若跨存档仍出现偏移，请先手动逐项核对并对齐上述游戏内选项。

---

## 4. 首次启动自检清单（Verification Checklist）

安装完成后启动游戏至标题画面或集会所，检查以下两个日志即可确认全部组件已正确就位：

### 4.1 检查 `<MHW Root>\nativePC\plugins\mhw_rng.log`

确认出现以下三条关键日志（行顺序可能略有不同）：

1. **Boot DLL 与 DX11 Path P1 回退隔离就绪**：
   ```text
   [tas] Rewind connected to mhw_tas_boot.dll (bootHooked=1 tooLate=0 isD3D12=0 seg=1 slot21=0x... slot22=0x... err='')
   ```
   - `bootHooked=1` 且 `tooLate=0`：说明 `mhw_tas_boot.dll` 已成功在 `MtMain` 前介入并完成内存槽位隔离。
   - `isD3D12=0`：确认运行在 DX11 模式（若为 `1` 则处于 `DX12:RERUN` 降级模式）。
2. **全部 31 个底层 Hook 校验通过**：
   ```text
   [tas] 31/31 hooks installed (chained=0)
   ```
   - 必须看到 `31/31 hooks installed`（若有合规链式共存插件，`chained` 可能大于 `0`，属正常现象）。
3. **统一叠加层与 12 组全局热键挂载成功**：
   ```text
   [tas] Attached to mhw_overlay.dll ABI v1 (build=3, tab=..., layers=[...], hotkeys=12)
   ```
   - 看到 `ABI v1` 与 `hotkeys=12` 即表示游戏内 TAS 抽屉面板、4 个战斗 HUD 与 12 组快捷键全部激活。

### 4.2 检查 `<MHW Root>\nativePC\plugins\mhw_overlay.log`

- 确认 DX11（或 DX12）渲染后端初始化成功，且已注册 `TAS` 标签页（以及你安装的 `DynRes` 等协同标签页）。
- 在游戏中按 **`F10`**，屏幕右侧应弹出统一叠加层抽屉，顶部可见 `TAS`、`Overlay`（以及 `DynRes` 等）标签页。

---

## 5. 五分钟快速上手工作流

### 5.1 工作流 A：纯游戏内键盘 / 手柄工作流（推荐入门）

装好 `mhw-overlay` 后，你无需切出游戏即可完成录制、回放、回退、即时存档、条件步进、微调帧与 RNG 配置：

1. **一键暂停并打开 TAS 面板（`F6`）**：
   - 在任务中或集会所按下 **`F6`** —— 引擎立即暂停并自动展开叠加层直达 **`TAS -> Play`** 子视图，键盘/手柄焦点自动落入面板内容区。
   - 再次按下 **`F6`** —— 立即恢复运行并收起面板（零多余按键）。
2. **挑选录像 & 一键重开录制 / 回放**：
   - 在 **`TAS -> Play`** 下方 `Tape & Better-IN-Q` 区域：
     - 用 `All / Manual / Auto` 筛选已有录像，在 **`Tape` 下拉选择器** 中一键选中并加载；或直接在输入框填入新录像名（如 `fatalis_p1`）。
     - 点 **`Rec -r`** —— 通过 Better-IN-Q 自动重开任务并从严格同步的 **Frame 0** 开始录制。
     - 录完一段后按 **`F6`** 暂停，点 **`Save`** 或 **`Stop`** 保存为 `nativePC\plugins\mhw_rng\tas\<name>.mtas` + `.fp.bin`。
     - 点 **`Play -r`** —— 从 Frame 0 零误差回放当前录像；途中随时按 **`F8`** 回退、**`F5` / `Shift+F5`** 读写 `S1` 即时存档，或点 **`TakeOver`** / 按 **`Alt+F6`**（自动收起面板）从当前帧无缝接管续录！
3. **12 组全局快捷键速查表**（默认零冲突，可在 `TAS -> Config` 开关或在 `mhw_tas.ini` 的 `[hotkeys]` 自定义）：

| 默认快捷键 | 动作 | 说明 |
| :--- | :--- | :--- |
| **`F6`** | Pause & Open Panel | 首次按下：暂停并直达 `TAS` 面板；再次按下：恢复并关闭面板 |
| **`Pause`** | Pause / Resume | 纯暂停 / 恢复游戏逻辑（不开关面板） |
| **`F7`** | Fast-Forward Toggle | 开关 Turbo 快进（默认 `RenderSkip` 模式） |
| **`F8`** | Quick Rewind (`-60F`) | 快速回退 60 帧（可在 `Config` 滑块调节 `hotkey_rewind_step_f`） |
| **`Shift+F8`** | Precision Rewind (`-10F`) | 精细回退 10 帧（可在 `Config` 滑块调节 `hotkey_rewind_small_f`） |
| **`PageDown`** | Step `+1F` | 暂停状态下精确单帧前进 `+1F` |
| **`Shift+PageDown`** | Step `+5F` | 暂停状态下前进 `+5F` |
| **`PageUp`** | Step `-1F` | 精确回退 `-1F`（基于 Path P1 检查点 0-ULP 重建） |
| **`F5`** | Quick Load `S1` | 一键读档即时存档槽位 `S1` |
| **`Shift+F5`** | Quick Save `S1` | 一键保存当前精确状态至槽位 `S1`（面板内可操作全部 `S1..S5`） |
| **`Alt+F6`** | TakeOver Splice | 回放中途从当前帧立即接管并实录续接（**自动收起叠加层面板**将焦点交还游戏） |
| **`Alt+F8`** | Restart Quest `F0` | 经由 Better-IN-Q 重开当前任务并停在 Frame 0 |

4. **用 `F10` 统一面板定制常驻信息与战斗 HUD**：
   - 按 **`F10`** 打开统一抽屉（手柄亦可直接方向键/肩键导航）：
     - **Pin 只读遥测模式**：先切到 **`TAS -> Info`**（含玩家坐标/斩味/冰咒槽/大剑蓄力过充余量/取消窗/卡肉、怪物血量/全部位破坏与硬直软化条），再切到 **`Overlay`** 标签页开启 **Pinned Read-Only** —— 面板变为半透明点击穿透的常驻监控窗，不抢任何游戏操作。
     - **按需隐藏任意 HUD 挂件**：在 `TAS -> Config -> HUD Widgets` 或 `Overlay` 标签页中，可独立开关以下 4 个战斗 HUD：
       - `Frame & Rewind`（顶部帧号与绿色回退进度条 + 金色菱形存档点，**默认开启**）
       - `Monster HP & Gauge`（右上怪物血量、头破/硬直、耐力/冰咒/蓄力，**默认开启**）
       - `Monster Action`（怪物招式 ID/距离/偏角 & 玩家取消/无敌标记，默认关闭，按需开启）
       - `Input Viewer`（右下实时手柄摇杆/按键与锁存叠加显示，默认关闭，按需开启）
     - 按 **`ScrollLock`** 可随时一键隐藏全部叠加层以截纯净画面（Clean Screenshot）。

---

### 5.2 工作流 B：桌面外部编辑器 `mhw_tas_studio.exe`（深度编帧 & 分支对比）

当你需要批量编辑几百帧输入、精修键鼠/快捷栏、做相机平滑插值或对比多条路线分支时，推荐使用独立桌面工具 **`mhw_tas_studio.exe`**（支持双屏或同屏并排）：

1. 解压 `mhw-tas-studio-v1.2.0.zip` 到任意目录，直接双击运行 `mhw_tas_studio.exe`。
2. 它会通过 **64 KB Seqlock 共享内存 + Named Pipe RPC** 自动热连接正在运行的 `MonsterHunterWorld.exe`（也支持离线打开和保存任意 `.mtas` 文件）。
3. 典型进阶用法：
   - **22 列虚拟化 Piano-Roll**：批量勾选/拖拽填充按键、编辑 `Hotbar`、`KBM/Mouse` 弹窗与 `Marker` 书签，支持无限步 Undo/Redo。
   - **相机精确控制**：使用 `CAM(N-1)->Act(N)` 一键锁头与最短弧相机插值（Shortest-Arc Ramp），配合内存热改即测（`Rewind->Cursor` / `Rerun-to-Cursor`）秒看效果。
   - **Branches 分支对比**：在右侧面板并排比较不同分支录像在相同帧数下的怪物血量、头破次数与阶段进度。

---

## 6. 实验性（Experimental）功能：内嵌配装 / 道具 / 径向 / 猫饭 / 游戏选项

> **实验性（Experimental）声明**：以下内嵌数据段与临时 scratch 应用机制属于实验性功能，跨存档兼容性与不同存档进度下的边界情况仍可能继续调整；请先备份存档，并以重新验证结果为准。

### 6.1 自包含的 `.mtas` 段

v1.2.0 可在 `.mtas` 中加入以下可选段，均以 Base64 承载并带帧头 CRC32 校验（旧录像不含这些段时保持原有行为）：

- **`[equip]`**：武器类型/ID、轻重弩客制零件、猎虫、特殊强化、克制强化（攻击/会心/防御/镶嵌槽/吸血/属性等）、防具与等级、护石、衣装与升级、装饰品，以及可选的武器外观、挂饰、自定义零件、冥赤觉醒、防具外观 ID 与染色。
- **`[items]`**：24 格道具袋、16 格弹药、40 格道具栏、40 格弹药栏、4 组径向轮盘 × 8 槽、径向名称、当前手柄/键鼠激活轮盘。
- **`[item_hide]`**：`0x190` 字节 / 3200 个道具可见性位。
- **`[food]`**：8 项猫饭数值。
- **`[options]`**：`0x80` 字节 `cUserData` 用户选项块，仅按确定性掩码同步游戏逻辑相关项。

### 6.2 无需 Better-IN-Q 的应用机制与安全默认值

- **回放应用不要求 Better-IN-Q**：应用内嵌装备/道具/径向/猫饭/选项时**不需要安装 Better-IN-Q**，即使当前存档并不拥有录像中的装备、装饰品、克制强化、道具袋物品或联动动作（例如 Witcher Igni）也可生效；临时 scratch 槽会在离开任务前与早期 pre-HUD 阶段在内存中解锁联动动作（Witcher Igni / FF14 Jump / RE 等），随后自动还原。
- **注意边界**：`-r` / 自动化重开流程仍和以前一样依赖 Better-IN-Q；`$rng tas equip biq` 抓取 Better-IN-Q 配装时也需要 Better-IN-Q。只有“回放中应用内嵌数据”本身不依赖 BIQ。
- **零永久存档改动**：内嵌数据只在任务出发前 / pre-HUD 阶段通过 scratch 槽临时写入内存，并在任务退出、世界离开、原生恢复或 `stop` 时自动还原；不会写入永久存档。
- **运行时开关默认值（不持久化到 `mhw_tas.ini`）**：`Apply` 默认 **ON**、`Items/Radial` 默认 **ON**、`Embed on Rec` 默认 **ON**；**`Layered` / `apply_layered` 默认 OFF**，保留玩家自己的防具外观以及武器外观/挂饰。仅当你显式开启 `Layered` 后，才会应用录像中的防具/武器外观与染色。

### 6.3 与 Better-IN-Q 共存

当内嵌 `[food]` 处于激活状态且需要会话补丁时，插件只在当前会话通过临时 `PatchSessionConfig` 向 Better-IN-Q 发送 `BETTERINQ_PATCH_FOOD`（`food = -1`），抑制 Better-IN-Q 的全局猫饭覆盖，避免录像猫饭被覆盖；**不会修改 `BetterINQ.ini`**。

### 6.4 精确操作入口

**控制台指令**：

```text
$rng tas equip [status]                         # 查询状态（别名 loadout）
$rng tas equip stamp [tape]                     # 写入当前内存状态/指定录像（别名 attach / save）
$rng tas equip biq [setId|auto] [tape]          # 从 Better-IN-Q 配装抓取（别名 frombiq）
$rng tas equip clear [tape]                     # 清除全部 5 个内嵌段（别名 remove）
$rng tas equip on|off                           # 开关回放应用（也接受 1|0）
$rng tas equip layered on|off                   # 开关录像外观/染色应用
$rng tas equip items on|off                     # 开关道具袋/栏位/径向应用
$rng tas equip record on|off                    # 开关录制时自动内嵌
```

**Overlay 控件（`TAS -> Play -> Embedded Tape Loadout`）**：

- 状态标签：`[EMBEDDED] Equip + Items + Radial`、`[EMBEDDED] Equip only (no items)`、`[NONE] No embedded loadout in tape`。
- 按钮：`Stamp Live`、`Stamp BIQ Set`、`Clear Embedded`。
- 复选框：`Apply`、`Layered`、`Items/Radial`、`Embed on Rec`。

**Studio 控件（`Embedded Tape Loadout:`）**：

- 状态标签：`[Equip + Items + Radial]`、`[Equip only]`、`[None]`。
- 按钮：`Stamp Live -> Tape`、`Stamp from BIQ -> Tape`、`Clear Embedded`。
- 复选框：`Apply`、`Layered`、`Items/Radial`、`Embed on Rec`。

### 6.5 跨存档确定性警告（必读）

> **跨存档回放警告**：在不同存档文件之间回放录像时，以下游戏内玩法选项必须严格一致：**镜头距离（Camera Distance）**、**冲刺操作（Dash Controls）**、**自动收刀（Auto-Sheathe）**、**方向键类型（Directional Control Type）**、**R1/R2 Swap**、**相机风格/追踪（camera style/tracking）** 等。`[options]` 会尝试自动、临时且按掩码同步这些确定性关键选项（不触碰 HUD、伤害数字、震动、按键提示图标等），但如果跨存档仍出现偏移，请仍以手动核对并对齐上述游戏内设置为准，而不要只依赖自动同步。

---

## 7. 常见问题与排查（FAQ）

### Q1：面板顶部一直显示橙色 `DX12:RERUN` 或灰色 `NO BOOT`，无法使用回退与 `S1..S5`？
- **显示 `DX12:RERUN`**：你当前运行在 DirectX 12 模式。Path P1 0-ULP 回退隔离仅支持 DX11——请在游戏主菜单关闭 DirectX 12（或设置 `graphics_option.ini` 中 `DirectX12Enable=Off`）后重启游戏。
- **显示 `NO BOOT`**：说明 `mhw_tas_boot.dll` 未被加载器加载。请确认 `mhw_tas_boot.dll` 放在 **`<MHW Root>\nativePC\plugins\mhw_tas_boot.dll`**（Stracker's Loader 插件根目录），**不要**错放进 `nativePC\plugins\mhw_rng\`！
- **日志出现 `tooLate=1`（`kBootTooLate`，DX11 回退与即时存档被禁用，退回 Rerun-Only）**：`MonsterHunterWorld.exe` 在 `setDefaultAppAllocator` 初始化 `sAllocatorTable[1]` 之后才动态加载 `dinput8.dll`，仅装 Stracker's Loader 会导致 `mhw_tas_boot.dll` 加载过晚。请务必将 [`Miraboreasyu/mhw-rng`](https://github.com/Miraboreasyu/mhw-rng) 发布包根目录的**补丁版 SharpPluginLoader `winmm.dll`** 放入 `<MHW Root>\winmm.dll`，借其静态导入在进程启动极早期预加载 `dinput8.dll`（同时勿中途热注入 `mhw_tas_boot.dll`）。

### Q2：按 `F6` / `F10` 没反应，也看不到游戏内 TAS 面板和战斗 HUD？
- 游戏内图形面板与 12 组全局快捷键由 **`mhw-overlay`** 提供。请确认已从 [`Miraboreasyu/mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay) 安装 `nativePC\plugins\mhw_overlay.dll`，并在 `mhw_rng.log` 中检查是否输出 `[tas] Attached to mhw_overlay.dll ABI v1 ...`。
- 若你不想装叠加层，依然可以按 `~` 打开 MIRA 控制台使用 `$rng tas ...` 指令，或直接配合外部桌面工具 `mhw_tas_studio.exe` 工作。

### Q3：开场过场动画（CG）没有自动跳过，或希望延迟几帧再跳过？
- 检查 `TAS -> Config` 中的 **`Auto-Skip Quest CG`** 是否被误关（`mhw_tas.ini` 中 `auto_skip_cg = 0`）。
- 当 `auto_skip_cg = OFF` 时，遇到可跳过过场需要你手动按键跳过（若完整看完不跳，录像会记录 `auto_skip_cg = 0`）；重新勾选该项（或执行 `$rng tas config auto_skip_cg on`）即可恢复自动跳过并在首个可操作帧精确对齐 Frame 0。
- 如需让自动跳过稍作等待（例如避开极早期的特定画面/音频边界），可在 `TAS -> Config` 调节 **`CG Skip Delay`** 滑块或预设按钮（`0T / 20T / 25T / 30T`），或执行 `$rng tas config auto_skip_cg_delay <N>`。录制时所用的实际 CG 跳过策略会自动写入 `.mtas` `[meta]`，回放该录像时始终按录像自身的策略严格复现。

### Q4：同时装了 `mhw-dynres` 后按 `F10` 是谁响应？会冲突吗？
- **不会冲突**。`mhw-dynres` 检测到 `mhw_overlay.dll` 存在时，会**自动让出裸按 `F10`** 给 `mhw-overlay` 作为统一抽屉面板开关，并把自己挂载到抽屉的 **`DynRes`** 标签页中；`mhw-dynres` 自己的 `F9` / `F11` 快捷键也与 `mhw-tas` 的 12 组热键完全无重叠。

### Q5：点击 `Play -r` / `Rec -r` 提示 Better-IN-Q 连接失败或被白名单拒绝？
- 确认 `BetterINQ.dll` 已安装，并检查 `<MHW Root>\nativePC\plugins\BetterINQ\BetterINQ.ini` 已写入：
  ```ini
  [Api]
  Enabled=1
  Whitelist=tas.*.dll,rng_tas.dll
  ```
- 修改 INI 后需重启游戏生效。

### Q6：返回标题画面或切换分辨率后键鼠/手柄突然失灵？
- 这是原版 SharpPluginLoader `winmm.dll` 在 `ResizeBuffers` 时重复挂接窗口过程导致回调成环的已知问题。请务必使用 [`Miraboreasyu/mhw-rng`](https://github.com/Miraboreasyu/mhw-rng) 发布包根目录自带的**补丁版 `winmm.dll`** 替换 `<MHW Root>\winmm.dll`。

### Q7：与第三方 Mod（如 `WorldTuningTool.dll`、`QuestLoader.dll` 等）共存的注意事项？
- `rng_tas.dll` 支持底层 E9 链式 Hook（`mhw_rng.log` 中可见 `chained=N`），但在进行**严格确定性验证（`verify`）**或**共享 `.mtas` 录像**时，任何会修改怪物数值、任务脚本、物理帧率或全局内存布局的第三方 Mod（例如 `WorldTuningTool.dll`、`QuestLoader.dll`、帧生成/改帧率插件等）都可能改变模拟状态，导致与纯净环境录像不同步（Desync）。
- **最佳实践**：做公开/可复现 TAS 录制与 `verify` 验证时，仅保留本指南第 1 节列出的标准 TAS 生态栈；若录像本身依赖自定义任务，请在分享 `.mtas` 时注明所需任务 Mod 及版本。

### Q8：实验性内嵌配装回放还需要 Better-IN-Q 吗？为什么跨存档仍可能偏移？
- **应用内嵌数据本身不需要 Better-IN-Q**：实验性 scratch 槽会在内存中临时提供装备、道具、径向、猫饭和选项，`stop` / 任务退出后自动还原，也不会改动永久存档。但 `-r` 自动重开仍依赖 Better-IN-Q，`stamp biq` 也需要 BIQ。
- **跨存档偏移先手动对齐游戏选项**：请确保两个存档的**镜头距离（Camera Distance）**、**冲刺操作（Dash Controls）**、**自动收刀（Auto-Sheathe）**、**方向键类型（Directional Control Type）**、**R1/R2 Swap**、**相机风格/追踪（camera style/tracking）** 完全一致。`[options]` 虽会尝试临时自动同步确定性关键项（不触碰 HUD/伤害数字/震动/按键图标），但跨存档不一致时仍需手动核对；视觉/存档差异也可先用 `$rng tas verify` 与 `$rng tas rebaseline` 确认回放自身是否一致。

---

下一步：想深入了解全部 `$rng tas` 控制台命令、`.mtas` 文件格式与 `verify` 偏移诊断，请继续阅读 [完整中文用户手册](USER_MANUAL.md)。
