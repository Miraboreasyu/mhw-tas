# MHW TAS v1.2.0 中文用户手册

> [返回 README](../README.md) | [快速上手指南](GETTING_STARTED.md) | [English User Manual](USER_MANUAL_EN.md) | [确定性技术说明](DETERMINISM_NOTES.md)

本手册面向 **Monster Hunter: World — Iceborne（Steam 15.23，Build `15539686`）** 的 `mhw_tas_boot.dll` + `rng_tas.dll` v1.2.0 与外部桌面工具 `mhw_tas_studio.exe` v1.2.0 用户。

---

## 目录

1. [安装与前置配置](#1-安装与前置配置)
2. [核心概念：Frame-0、Path P1 回退环、`.mtas` 与 `.fp.bin`](#2-核心概念frame-0path-p1-回退环mtas-与-fpbin)
3. [录制工作流](#3-录制工作流)
4. [回放、暂停、帧步进、DX11 实时回退与 Turbo 快进](#4-回放暂停帧步进dx11-实时回退与-turbo-快进)
5. [游戏内叠加层面板、HUD 与 12 组全局快捷键（`mhw-overlay`）](#5-游戏内叠加层面板hud-与-12-组全局快捷键mhw-overlay)
6. [确定性验证（`verify`）与偏移排查](#6-确定性验证verify与偏移排查)
7. [MHW TAS Studio 图形编辑器指南](#7-mhw-tas-studio-图形编辑器指南)
8. [游戏内控制台指令完整参考（`$rng tas`）](#8-游戏内控制台指令完整参考rng-tas)
9. [`.mtas` v1 录像文件格式](#9-mtas-v1-录像文件格式)
10. [常见问题与排查（FAQ）](#10-常见问题与排查faq)

---

## 1. 安装与前置配置

### 1.1 前置依赖
- **游戏版本**：*Monster Hunter: World — Iceborne* Steam 15.23（Build `15539686`）。**强烈建议使用 DirectX 11（`DirectX12Enable=Off`）**以启用完整 Path P1 0-ULP 实时回退与 `S1..S5` 即时存档（DX12 下自动安全降级为 `DX12:RERUN` 重跑模式）。
- **底层加载器**：
  - Stracker's Loader（`<GameDir>\dinput8.dll`）
  - `<GameDir>\nativePC\plugins\!CRCBypass.dll`
  - **补丁版 SharpPluginLoader（`<GameDir>\winmm.dll`）**：已打包在 [`mhw-rng`](https://github.com/Miraboreasyu/mhw-rng) 发布包根目录。由于游戏在 `setDefaultAppAllocator` 初始化之后才动态加载 `dinput8.dll`，必须借助静态导入的 `winmm.dll` 在进程启动极早期预加载 `dinput8.dll`，使 `mhw_tas_boot.dll` 在 `MtMain` 前成功挂钩（否则触发 `tooLate=1` 并退回 Rerun-Only）；该补丁版同时修复返回标题/切分辨率时 `ResizeBuffers` 重挂 `WndProc` 成环导致的输入失灵。
- **MIRA 核心（`mhw_rng.dll`）与 Better-IN-Q**：
  - 将 `mhw_rng.dll` 放入 `<GameDir>\nativePC\plugins\mhw_rng.dll`。
  - 若使用自动重开（`-r` / `restart` / `verify` / `rerun` / `Restart F0`），安装 `BetterINQ.dll` 并配置 `<GameDir>\nativePC\plugins\BetterINQ\BetterINQ.ini`：
    ```ini
    [Api]
    Enabled=1
    Whitelist=tas.*.dll,rng_tas.dll
    ```
- **强烈推荐协同插件（`<GameDir>\nativePC\plugins\`）**：
  - [`mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay)（`mhw_overlay.dll`）：提供游戏内 6 子视图 TAS 抽屉面板、4 个战斗 HUD 与 12 组全局快捷键。
  - [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres)（`mhw_dynres.dll`）：基于硬件 GPU 时间戳动态调节 `ContentScale`，高画质下稳住目标帧率且 0-ULP 确定性安全。
- **MIRA 子插件目录（`<GameDir>\nativePC\plugins\mhw_rng\`）**：
  - `rng_tas.dll`（主 TAS 运行时）
  - 可选协同插件：`rng_thk.dll`（AI 招式预设与随机控制）、`rng_crit.dll`（会心掷骰模式与序列控制）

### 1.2 安装 Release v1.2.0 压缩包
1. 解压 **`mhw-tas-plugin-v1.2.0.zip`** 到游戏根目录 `<GameDir>\`，确保两个 DLL 位于准确位置：
   - `<GameDir>\nativePC\plugins\mhw_tas_boot.dll`（Pre-`MtMain` 隔离启动插件，**必须在 `plugins\` 根目录**）
   - `<GameDir>\nativePC\plugins\mhw_rng\rng_tas.dll`（MIRA TAS 核心子插件）
2. 解压 **`mhw-tas-studio-v1.2.0.zip`** 到任意文件夹，获得独立外部编辑器 `mhw_tas_studio.exe`。

### 1.3 运行时数据目录（`tas\`）与 `mhw_tas.ini`
插件运行时的所有录像、指纹、报告、日志与配置统一保存在：
`<GameDir>\nativePC\plugins\mhw_rng\tas\`

自动生成文件清单：
- `mhw_tas.ini`：持久化用户偏好（由控制台指令、`TAS -> Config` 面板或 Studio 自动写入）：
  - `[tas]` 节：
    - `auto_skip_cg`（`0/1`，默认 `1`）：是否自动跳过可跳过的开场任务过场动画（CG）
    - `auto_skip_cg_delay`（`0..3600` ticks，默认 `0`）：检测到可跳过开场 CG 后延迟多少 tick 再触发自动跳过
    - `join_block`（`0/1`，默认 `1`）：单人 TAS 期间自动锁定当前任务/集会房间防他人加入
    - `hub_warmup_quickreset`（`0/1`，默认 `1`）：将一次性的 Hub 预热进场串接为立即的同类任务内 `QuickReset`（`setId = -1`），用于 Hub 出发与 QuickReset 的 0-ULP 对齐（解析别名 `hub_warmup`）
    - `play_ulp_tolerance`（`0/1`，默认 `1`）：仅允许 `Playing` 模式容忍 `<= 0.005 cm` 的亚毫米浮点 ULP 舍入漂移；`Verify` 始终严格 0-ULP（解析别名 `ulp_tolerance`）
    - `play_end_mode`（`pause` / `end_quest` / `continue`，默认 `pause`）：回放到达尾帧后的动作（暂停 / 调用 Better-IN-Q 结束任务回据点 / 解除冻结继续运行）
    - `auto_rec`（`0/1`，默认 `0`）与 `auto_rec_max_resets`（`1..500`，默认 `20`）
    - `target_fps`（`30..240`，默认 `60.00`）
    - `ff_mode`（`render` 或 `skip`，默认 `skip`）与 `ff_preview_ms`（`16..1000`，默认 `100`）
    - `ff_mt_mode`（`off` / `tier1a` / `tier1b`，默认 `tier1a`）、`ff_mt_1x`（`off` / `auto` / `on`，默认 `auto`）、`ff_mt_threads`（`0` 表示 `auto`，或 `2..15`）与 `ff_mt_vfx_lines`（`0/1`，默认 `1`：开启确定性 `Line 19/34` VFX 多线程）
    - `rewind_enabled`（`0/1`，默认 `1`）：是否启用 DX11 Path P1 实时回退与即时存档
    - `rewind_interval_f`（`15..600`，默认 `120`）：环形关键帧捕获间隔（帧）
    - `rewind_budget_mb`（`256..4096`，默认 `2048`）：环形检查点内存预算（MB）
    - `rewind_diag_scan`（`0/1`，默认 `0`）：是否在每次回退恢复后运行全量悬垂指针诊断扫描
    - **说明**：实验性内嵌配装的 `Apply` / `Layered` / `Items/Radial` / `Embed on Rec` 是运行时开关，**不会写入 `mhw_tas.ini`**；其中 `Layered`（内部选项 `apply_layered`）默认 **OFF**，以保留玩家自己的防具外观与武器外观/挂饰。
  - `[hotkeys]` 节：
    - 12 组热键绑定（`key_pause_panel`、`key_pause`、`key_ff_toggle`、`key_rewind_back`、`key_rewind_small`、`key_step_1f`、`key_step_5f`、`key_step_back_1f`、`key_load_s1`、`key_save_s1`、`key_takeover`、`key_restart`，设为 `None` 可禁用）
    - `hotkey_rewind_step_f`（`1..3600`，默认 `60`）与 `hotkey_rewind_small_f`（`1..600`，默认 `10`）
- `<tape>.mtas` & `<tape>.fp.bin`：录像输入文件与 64 字节逐帧基准指纹文件
- `auto\*.mtas` & `backups\*.mtas`：AutoRec 录像与覆盖前滚动备份（均位于 `tas\` 目录内，手动录像默认保留最多 20 份滚动备份）
- `verify10_report.txt` & `desync_last.txt`：最近一次确定性验证报告与首帧偏移诊断报告
- `logs\rewind_failure_*.log`：若 DX11 回退遇到门禁超时、预检失败或恢复期异常，自动输出结构化失败报告

---

## 2. 核心概念：Frame-0、Path P1 回退环、`.mtas` 与 `.fp.bin`

- **Frame-0 同步屏障（Sync Barrier）**：使用 `-r` / `restart` 启动任务时，插件通过 Better-IN-Q 重开任务、自动切换 MIRA 至 `TAKEOVER` 模式、重置 RNG Epoch/`rng_thk`/`rng_crit` 序列、同步清空镜头/骨骼 IIR/动画槽/碰撞残余状态，并锁定固定步长与单线程执行环境，直到玩家处于首个可操作帧开始第 0 帧（`f0_anchor = "ctrl"` 表示黑屏淡出期间即可操作的首帧；旧录像兼容 `"post_load"`）。Frame-0 还会执行 `ResetActiveEnemiesF0StateSEH`：非破坏性清理非活跃 `uEnemy` 动画槽（仅 `motId == -1`）、延迟碰撞非活跃节点与死亡/重复活跃项，同时保留活跃动作槽与计时器。若开启 `hub_warmup_quickreset`，从集会所出发的 `Play` / `RerunTo`（含 `.fp.bin`）、Hub 出发 `Verify10` 与换装 `ResetToHub -> HubApplyLoadout` 会先走一次性 Hub 预热进场，再立即串接同类任务内 `QuickReset`（`setId = -1`），以追求 0-ULP 对齐。
- **开场 CG 策略与预帧 0 确定性对齐**：
  - 录制或空白 `Restart F0` 到达 Frame 0 时，引擎将本次实际的 CG 跳过策略写入 `.mtas` `[meta]`（`auto_skip_cg` 与 `cg_skip_delay_ticks`）：无论是自动跳过（含 `auto_skip_cg_delay`）、在 `auto_skip_cg = OFF` 时手动按键跳过（自动记录手动跳过所处的 tick 延迟），还是完整播完未跳过（记录 `auto_skip_cg = 0`）。
  - 回放 / `verify` / 载带重开时，`BeginRestartSequence` 会在重开伊始立即将虚拟时钟锁定为录像 `[meta] fps`，并在预帧 0 阶段严格按录像自身的 CG 策略执行并屏蔽实机手动按键跳过，确保不同本地配置下的预帧 0 淡入相位 0-ULP 一致。
- **DX11 Path P1 回退环与 Greenzone（`mhw_tas_boot.dll` + `src/state_runtime/`）**：
  - 在 DX11 下，`mhw_tas_boot.dll` 在 `MtMain` 初始化前完成堆槽位隔离（`Slot 0x21/0x22`）、`MEM_WRITE_WATCH` 脏页追踪与引用计数纪元隔离（Mechanism 3）；`rng_tas.dll` 内置的 `src/state_runtime/` 与 `TasRewindRing` 定期将仿真堆增量压缩存成环形关键帧（即“绿区 Greenzone”）。
  - 跳转任意帧时，引擎会原子回滚至不晚于目标帧的最近关键帧，再通过 Turbo 静默追帧至精确目标帧；`S1..S5` 槽位则保存完整独立的压缩快照，不受环形淘汰影响（仅在读条/切图/过场/任务切换等 Scope Guardrail 边界或主动清空时释放）。
- **`.mtas` 文本录像**：记录元数据 `[meta]`（含 `quest_id`、`fps`、`shortcut_page`、`active_device`、`f0_anchor`、`auto_skip_cg`、`cg_skip_delay_ticks`）、配装绑定 `[betterinq]`、全套随机种子与协同规则 `[rng]` / `[thk_preset_body]`、关键标记 `[markers]` 及逐帧无损输入 `[inputs]`。v1.2.0 起还可携带实验性的自包含 Base64 + 帧头 CRC32 段：`[equip]`、`[items]`、`[item_hide]`、`[food]`、`[options]`；旧录像缺少这些段时完全兼容。
- **`.fp.bin` 指纹侧车文件**：记录每一帧的玩家位置/姿态/动作/斩味/蓄力/冰咒槽、怪物血量/头破/动作/阶段、THK 与会心游标，以及 FNV-1a 32-bit 精确状态摘要（每帧 64 字节），用于在回放或 `verify` 时精准定位“第几帧、哪个字段、因为什么原因”发生偏移。

---

## 3. 录制工作流

### 3.1 单次录制（`record`）
- 在集会所或任务中，可点击叠加层 `TAS -> Play -> Rec -r`，或打开 MIRA 控制台（按 `~`）执行：
  ```text
  $rng tas record -r my_tape
  ```
  - 可选参数：`set=<ID>` 指定 Better-IN-Q 配装组；`set=-1` / `set=keep` / `set=skip` 保留当前装备；省略则默认自动继承当前配置。
  - 若从集会所出发，插件会在出发前自动应用目标配装与猫饭/补给道具袋；若在任务中快速重开且配装未变，将走快速 `QuickReset` 路径避免反复读条。
- 狩猎完成或准备结束录制时，运行 `$rng tas stop`（或在面板点 `Stop`），提交当前帧并保存 `my_tape.mtas` 与 `my_tape.fp.bin`，同时自动恢复 MIRA RNG 模式与用户原本的 THK/Crit 设置。
- 若中途想放弃当前录制而不覆盖磁盘上已有同名 `.mtas`：运行 `$rng tas abort`（或在面板点 `Abort Rec`）。

### 3.2 自动循环录制（`autorec`）
适合刷开局/连续凹招的连续尝试：
- 开启：`$rng tas autorec on`（或在 `TAS -> Config` 勾选 `Auto-Record (Solo)` / Studio 工具栏点击 `AutoRec`）。
- 当检测到你手动通过 Better-IN-Q 重开/出发（限单人模式），插件会自动重置为随机 `MasterSeed`、自动进入录制，每次在“再次重开/结算离场/回据点”时统一收尾保存至 `tas\auto\Q<quest_id>_YYYYMMDD_HHMMSS_<tag>_<frames>F.mtas`（超过 `auto_rec_max_resets` 上限时自动清理最旧的未通关录像，**永久保留通关录像**）。

### 3.3 接管续录（`takeover` / `splice`）
在回放任意录像的途中，随时在任意关键帧截断后续输入并接手继续录制（也可搭配回退或 `S1..S5` 读档后接管）：
- 快捷键 **`Alt+F6`** 或面板 **`TakeOver`**：立即从当前帧截断尾部并进入 `LIVE REC` 续录，同时**自动收起叠加层面板**把操作焦点立即交还给游戏。
- 面板 **`Splice [P]`** 或控制台指令：
  ```text
  $rng tas takeover          # 立即从当前帧开始 LIVE REC 续录
  $rng tas takeover paused   # 从当前帧进入 PAUSED [REC]，配合步进与锁存精确雕帧
  $rng tas takeover 4        # 以 1/4 慢放实时续录
  ```
- 搭配回退一步到位接管：`$rng tas rewind <frame|-N> splice`（或在叠加层 `Frames` 点击 `Splice->Sel`）可先回退到指定帧再立即进入 `PAUSED [REC]` 接管。
- `takeover` 会在内存中截断当前帧之后的帧，增加 `rerecords` 计数，并禁止 `stop` 时静默覆盖磁盘原文件——完成后请手动执行 `$rng tas save <new_name>`、在面板点 `Save As` 或在 Studio 中保存。

### 3.4 录像原子重命名（`rename`）
无需手工搬文件，即可把当前录像或指定录像改名；`.mtas` 与可选 `.fp.bin` 会成对原子移动，若 `.fp.bin` 移动失败会回滚 `.mtas`：

```text
$rng tas rename <new_name>                 # 重命名当前录像（别名 ren / mv）
$rng tas rename <old_name> <new_name>      # 重命名指定录像，也可把 auto/ 下录像提升为手动名
```

- 支持仅大小写不同的改名；若目标名已存在会拒绝覆盖；仅允许在 `Idle` / `Paused` 且非 AutoRec 会话中执行。
- 叠加层入口：`TAS -> RNG -> Branches & Tapes` 中的 `Ren Cur` 与逐条 `Ren`（内联 `OK` / `X`）。
- Studio 入口：`Rename Cur` 与逐条 `Ren`（内联 `OK` / `Cancel`）。

---

## 4. 回放、暂停、帧步进、DX11 实时回退与 Turbo 快进

### 4.1 加载与回放
```text
$rng tas play -r my_tape       # 自动切换任务、加载录像、应用 [betterinq]/[rng] 后从 F0 回放
$rng tas play my_tape          # 直接从当前所处状态开始回放
$rng tas rerun 1200 turbo      # 从 F0 重跑当前内存录像（支持未保存修改），并在第 1200 帧自动暂停
```

### 4.2 暂停、步进与慢放
```text
$rng tas pause                 # 冻结主逻辑循环
$rng tas resume                # 恢复运行
$rng tas step 5                # 精确推进 5 帧并再次暂停
$rng tas slow 4                # 锁定 1/4 速度慢放（支持 1..60，1=原速）
```

### 4.3 条件步进（`stepuntil`）
不安装额外钩子、零超调地自动运行到满足条件的精确帧并暂停（亦可在叠加层 `TAS -> Step` 图形化操作）：
```text
$rng tas stepuntil charge 3        # 直到大剑蓄力达到 3 阶
$rng tas stepuntil overcharge 10   # 直到距离大剑过蓄的剩余帧数 <= 10
$rng tas stepuntil cancel roll     # 直到翻滚/衍生取消窗口开启
$rng tas stepuntil hitstop_end     # 直到卡肉结束可无缝输入下一动作
$rng tas stepuntil emact 107       # 直到目标怪物进入指定动作 ID
$rng tas stepuntil flinch          # 直到怪物发生任意部位硬直
$rng tas stepuntil partbreak       # 直到任意部位破坏计数增加（可用 p1..p16 或 headbreak）
$rng tas stepuntil phase           # 直到怪物阶段变化
$rng tas stepuntil off             # 取消条件步进
```
完整 11 种条件类型：`charge [1-3]`、`overcharge [N]`、`cancel [any|charge|charge_buf|tackle|tackle_buf|roll|roll_buf|slinger|guard|sheathe|move|yb]`、`plact [id]`、`idle`、`hitstop`、`hitstop_end`、`emact [id]`、`flinch [any|p1..p16]`、`partbreak [any|p1..p16]`（含别名 `headbreak`）、`phase`。

### 4.4 快进模式（`ff`、`ffmode`、`ffmt`）
```text
$rng tas ff 1500                   # 开启快进并精确在 F1500 自动暂停
$rng tas ff arena                  # 开启快进并在标记 'arena' 处自动暂停
$rng tas ff -r my_tape 1500        # 重开至 F0 后快进到 F1500 暂停
$rng tas ff off                    # 关闭快进

$rng tas ffmode skip 200           # 使用 GPU 跳渲染模式，每 200ms 刷新一次预览画面（16..1000ms）
$rng tas ffmode render             # 保留完整 3D 渲染画面仅解除 FPS 限制

$rng tas ffmt tier1a auto          # 开启确定性作用域多线程（推荐默认，含默认开启的 VFX L19/34）
$rng tas ffmt tier1b 8             # 进阶开启相机 Umbra 剔除并行，指定 8 线程（2..15）
$rng tas ffmt 1x auto              # 1x 录制/回放多线程策略：off | auto(默认) | on | status（持久化至 mhw_tas.ini）
$rng tas ffmt vfx off              # 如需对比或排查可单独关闭 L19/34 VFX 多线程（默认为 on）
$rng tas ffmt off                  # 退回纯单线程
```
> - **1x 有界自动多线程（`ff_mt_1x = auto`）**：默认在检测到持续 CPU 过载时单向锁存开启并在游戏内发送一条聊天提示，帮助 1x 录制/回放尽量稳住目标帧率；`Pause` / `Slow-Mo` / 换段仍稳态保持护盾，`Stop` 后自动复位，且 `$rng tas verify` 的 1x 试炼始终锁定纯单线程用于 0-diff 交叉验证。
> - 当触发保护性跳线（foreign-thread RNG tripwire）时，`ffmt` 会立即自动退回单线程保护确定性；可用 `$rng tas ffmt reset` 重新武装。

### 4.5 DX11 Path P1 实时回退与 5 槽位即时存档（`rewind`、`state`）
在 DirectX 11 下且 `<GameDir>\nativePC\plugins\mhw_tas_boot.dll`（搭配补丁版 `winmm.dll`）正常就位时，引擎会自动激活绿区关键帧捕获（状态徽章显示 **`0-ULP`**）：
```text
$rng tas rewind status             # 查看回退引擎状态、绿区范围 [F..F]、RAM 占用、关键帧间隔与失败计数
$rng tas rewind -60                # 相对当前帧回退 60 帧（亦支持 -1、-10、-300 等）
$rng tas rewind 1200               # 精确回退（或绿区内前向追帧）至 F1200 并自动暂停
$rng tas rewind 1200 splice        # 回退至 F1200 后直接进入 PAUSED [REC] 接管续录
$rng tas rewind 1200 nofallback    # 仅允许内存回退，若目标不在绿区内则拒绝而不降级为 RerunTo
$rng tas rewind budget 2048        # 设置环形检查点内存预算（256..4096 MB）
$rng tas rewind interval 60        # 设置关键帧捕获间隔（15..600 F）
$rng tas rewind diag on            # 开关恢复期悬垂指针诊断扫描（默认 off）
$rng tas rewind clear [all]        # 清空回退环；加 all/slots 同时清空 S1..S5 存档槽

$rng tas state list                # 列出 S1..S5（CLI 索引 0..4）已保存帧号
$rng tas state save 0 opening      # 将当前状态保存到槽位 0（界面显示为 S1）
$rng tas state load 0              # 从槽位 0（S1）0-ULP 恢复状态
```
> - **作用域护栏（Scope Guardrails）**：当发生读条、过场、换区、任务切换或玩家 Pointer 变更时，引擎会自动清空旧回退环与槽位防止跨世界错配；若仅玩家猫车（HP <= 0），引擎只暂停捕获新关键帧而**保留**已有绿区与 `S1..S5` 存档，方便直接读档重打。
> - **DX12 安全降级**：若运行于 DirectX 12，所有 `rewind` / `Smart Jump` 请求默认平滑回退为 **`RerunTo`**（从 Frame 0 快进重跑至目标帧），状态显示 **`DX12:RERUN`**。

### 4.6 Hub Warmup QuickReset 与 Frame-0 `uEnemy` 清理
```text
$rng tas hub_warmup [on|off|status]        # 默认 on；持久化为 mhw_tas.ini 的 hub_warmup_quickreset
$rng tas config hub_warmup_quickreset on   # config 入口；省略值查询，也接受 1|0 / true|false 与别名 hub_warmup
```
- 当从集会所（Hub）进入任务并触发 `Play` / `RerunTo`（含 `.fp.bin`）、Hub 出发 `Verify10`，或执行换装 `ResetToHub -> HubApplyLoadout` 时，引擎先执行一次性的 Hub 预热进场，再立即串接同类任务内 `QuickReset`（`setId = -1`），使 Hub 出发与常规任务内 QuickReset 的路径更一致，降低 3-ULP 级骨骼/动画残余差异。
- Frame-0 同步屏障中的 `ResetActiveEnemiesF0StateSEH` 只做非破坏性清理：处理 `motId == -1` 的非活跃 `uEnemy` 动画槽、延迟碰撞非活跃节点与死亡/重复活跃项，不破坏仍活跃的招式槽与计时器。

### 4.7 Playing 亚毫米 ULP 容差与有符号 ULP 诊断
```text
$rng tas ulp_tolerance [on|off|status]     # 默认 on；持久化为 play_ulp_tolerance（别名 ulptol / play_ulp_tolerance）
$rng tas config play_ulp_tolerance off     # config 入口；省略值查询，也接受 1|0 / true|false 与别名 ulp_tolerance
```
- 仅在 **`Playing`** 模式启用：允许 `plPos` / `emPos` 中有限浮点数出现不超过 **`0.005 cm`** 的舍入漂移，并带有近零 ULP 误报保护与子字段完整性校验（离散动作/标记/HP/RNG/任务计时/耐力/冰咒槽/头破等必须一致；Frame 0、仅哈希漂移、缺失/伪造/歧义快照以及较大运动漂移都会被拒绝）。
- **`Verify` / `CompareFingerprints` 始终严格 0-ULP**，不受 `play_ulp_tolerance` 放宽。
- 偏移报告新增有符号 ULP 十六进制诊断，把 `-0.0/+0.0` 规范化后输出 `field=0xEXP->0xACT(ulp=+N,d=...)`，例如 `plPos.x=0x44E9C81F->0x44E9C822(ulp=+3,d=...)`，方便区分 1~数个 ULP 的正常浮点舍入与真实逻辑偏移。

### 4.8 实验性（Experimental）：内嵌配装 / 道具 / 径向 / 猫饭 / 游戏选项
> **实验性（Experimental）声明**：此内嵌数据段与临时 scratch 槽机制为实验性功能；请在共享录像前重新跑 `verify`，并避免在唯一主力存档上做高风险测试。

#### 4.8.1 `.mtas` 内嵌内容
全部内嵌段均为自包含 Base64 + 帧头 CRC32：

- **`[equip]`**：武器类型/ID、轻重弩客制零件、猎虫、特殊强化、克制强化、防具与等级、护石、衣装与升级、装饰品；可选武器外观、挂饰、自定义零件、冥赤觉醒、防具外观 ID 与染色。
- **`[items]`**：24 格道具袋、16 格弹药、40 格道具栏、40 格弹药栏、4 组径向轮盘 × 8 槽、径向名称、当前手柄/键鼠激活轮盘。
- **`[item_hide]`**：`0x190` 字节 / 3200 个可见性位。
- **`[food]`**：8 项猫饭数值。
- **`[options]`**：`0x80` 字节 `cUserData` 用户选项块（只按掩码同步确定性关键项）。

#### 4.8.2 回放应用无需 Better-IN-Q、零永久存档改动
- **无需 Better-IN-Q**：回放时应用内嵌装备、道具、径向、猫饭与选项**不依赖 Better-IN-Q**，可在未拥有对应装备、装饰品、克制强化、道具袋物品或联动动作（如 Witcher Igni）的存档上生效。临时 scratch 槽会在离开任务前与早期 pre-HUD 阶段于内存中临时解锁联动动作（Witcher Igni / FF14 Jump / RE 等），并在离开时恢复。
- **注意**：`-r` / 自动重开流程仍依赖 Better-IN-Q；`$rng tas equip biq` 从 Better-IN-Q 抓取配装时也需要 Better-IN-Q。
- **零永久存档改动**：临时应用只写内存与 scratch 槽，在任务退出、离开世界、原生恢复或 `stop` 时自动还原，不永久改写存档。
- **默认值**：`Apply` / `Items/Radial` / `Embed on Rec` 默认 **ON**；**`Layered` / `apply_layered` 默认 OFF**，保留玩家自己的防具外观以及武器外观/挂饰；仅显式开启 `Layered` 后才应用录像外观与染色。以上均为运行时开关，不持久化至 `mhw_tas.ini`。
- **与 Better-IN-Q 共存**：内嵌 `[food]` 生效时，仅在当前会话通过临时 `PatchSessionConfig` 发送 `BETTERINQ_PATCH_FOOD`（`food = -1`）抑制 BIQ 全局猫饭覆盖，**不会修改 `BetterINQ.ini`**。

#### 4.8.3 精确 CLI 与界面入口
```text
$rng tas equip [status]                 # 查询状态（别名 loadout）
$rng tas equip stamp [tape]             # 写入当前内存配装/道具/猫饭/选项至当前或指定录像（别名 attach / save）
$rng tas equip biq [setId|auto] [tape]  # 从 Better-IN-Q 配装编号或当前激活组抓取（别名 frombiq）
$rng tas equip clear [tape]             # 清除全部 5 个内嵌段（别名 remove）
$rng tas equip on|off                   # 回放应用开关（也接受 1|0）
$rng tas equip layered on|off           # 外观/染色应用开关
$rng tas equip items on|off             # 道具袋/栏位/径向应用开关
$rng tas equip record on|off            # 录制时自动内嵌开关
```
- **Overlay (`TAS -> Play -> Embedded Tape Loadout`)**：状态 `[EMBEDDED] Equip + Items + Radial` / `[EMBEDDED] Equip only (no items)` / `[NONE] No embedded loadout in tape`；按钮 `Stamp Live` / `Stamp BIQ Set` / `Clear Embedded`；复选框 `Apply` / `Layered` / `Items/Radial` / `Embed on Rec`。
- **Studio (`Embedded Tape Loadout:`)**：状态 `[Equip + Items + Radial]` / `[Equip only]` / `[None]`；按钮 `Stamp Live -> Tape` / `Stamp from BIQ -> Tape` / `Clear Embedded`；复选框 `Apply` / `Layered` / `Items/Radial` / `Embed on Rec`。

#### 4.8.4 跨存档确定性警告（必读）
> 在不同存档文件之间回放同一录像时，所有会参与游戏逻辑结算的读盘选项必须严格一致：**镜头距离（Camera Distance）**、**冲刺操作（Dash Controls）**、**自动收刀（Auto-Sheathe）**、**方向键类型（Directional Control Type）**、**R1/R2 Swap**、**相机风格/追踪（camera style/tracking）** 等。`[options]` 会尝试在内存中临时、按掩码自动同步确定性关键选项（不触碰 HUD、伤害数字、震动、按键提示图标等），但它不能保证覆盖跨存档所有差异；若跨存档仍出现 Desync，请先手动逐项核对并对齐上述游戏内选项，再重新 `verify` / `rebaseline`。

---

## 5. 游戏内叠加层面板、HUD 与 12 组全局快捷键（`mhw-overlay`）

安装 `mhw_overlay.dll` 后，`rng_tas.dll` 自动注册独立的 **`TAS`** 标签页、4 个可独立隐藏的战斗 HUD 图层与 12 组全局热键：

### 5.1 6 大功能子视图（`TAS` 标签页）
1. **`Play`**：
   - `Transport`：`Pause/Resume`、`FF` 开关、`+1F/+5F/+10F`、`-1F/-10F/-60F/-300F`、`FF To`、`TakeOver`（点击后自动收起面板）、`Splice [P]`、`Stop`、`Play -r`、`Rec -r`、`Restart F0`、`Abort Rec`、`Verify10`。
   - `Savestates (S1..S5)`：5 个独立即时存档槽位的一键 `Save` / `Load`。
   - `Smart Jump & Slow-Mo`：`Target F` + `Turbo` 复选框、`Rewind->F`（绿区内即时回退，绿区外透明回退 `RerunTo`）、`Rerun->F` 与 `1/1 .. 1/16` 慢放快捷按钮。
   - `Tape & Better-IN-Q`：`All / Manual / Auto` 筛选、一键下拉加载 `Tape` 选择器、新建/另存输入、`Quest ID` 与 Better-IN-Q 配装组匹配提示（`[MATCH]` / `[NAME->#N]` / `[MISMATCH]`）及 `Bind to Tape`。
   - **实验性 `Embedded Tape Loadout`**：状态 `[EMBEDDED] Equip + Items + Radial` / `[EMBEDDED] Equip only (no items)` / `[NONE] No embedded loadout in tape`；按钮 `Stamp Live` / `Stamp BIQ Set` / `Clear Embedded`；复选框 `Apply` / `Layered` / `Items/Radial` / `Embed on Rec`。
2. **`Step`**：
   - 全部 11 种 `stepuntil` 条件步进选择与参数微调（`MaxF`、蓄力等级、过蓄余量、12 种取消过滤、动作 ID、部位 `Any / Part 1..16`）。
   - 完整 **Pause Input Latch（暂停输入锁存器）**：全部 16 个手柄键独立 `H`（持续按住）/ `P`（单帧脉冲）开关、`Hotbar 1F Pulse`（`F1..F4` / `K1..K8`）、左右摇杆方向预设与极坐标/直角坐标滑块，以及相机视角覆盖（含 `From Live` 与 `Aim Head -> Latch` 一键锁头）。
3. **`Frames`**：
   - `Follow Playhead`、实时 `Undo / Redo` 计数与按钮、Mini Piano-Roll（`[cursor-6 .. cursor+14]`，高亮当前帧、绿区与偏移帧）。
   - 选中帧操作（`Rewind->Sel`、`Splice->Sel`、`Ins +1/+5`、`Del`、`Trunc`）、单帧快速编辑器（`Y/B/A/X/LB/RB/LT/RT`、L-Stick、相机覆盖、`Aim Head->F`）以及 `Markers` 书签增删/跳转/快进。
4. **`RNG`**：
   - 实时 `Mode`、`MasterSeed`、`THK`、`Crit` 与大剑 `Sweetspot` 统计，快捷切换 `Vanilla` / `1.03x Always` / `1.00x Never` 或序列 `seq`，一键 `Apply Tape [rng] -> Game` 与 `$rng` 命令直通执行框。
   - `Fingerprint & Desync`：显示 `Rec / Ref` 指纹数量、首帧偏移报警（带 `Jump Desync` 一键跳转首帧偏移与 `Rebaseline .fp`）、可折叠最近 16 帧指纹环。
   - `Branches & Tapes` & `Rolling Backups`：分支 `Fork`、录像列表过滤/加载/重命名（`Ren Cur` 与逐条 `Ren`，内联 `OK` / `X`）/二次确认删除，以及滚动备份恢复。
5. **`Info`**：
   - 玩家动作/坐标/视角/HP/耐力、冰咒槽、大剑蓄力与过蓄剩余帧、取消窗与预输入缓冲徽标、卡肉与霸体/无敌标记。
   - 目标怪物（含黑龙阶段/蓝火/头破）全部位破坏与硬直/软化倒计时进度条，以及运行时 Hook/帧率/BIQ 诊断。配合 `Overlay` 标签页的 **Pinned Read-Only** 模式可化为半透明点击穿透常驻监控窗。
6. **`Config`**：
   - `Target FPS`（`30/60/90/120/144/165/240`）、`Auto-Record (Solo)`、`Auto-Skip Quest CG`、`Block Online Joins`、**`On Play End`**（`Pause` / `End Quest` / `Unfreeze`）、**`CG Skip Delay`**（`0..180+` ticks 滑块与 `0T / 20T / 25T / 30T` 预设按钮）、`FF Mode & Preview ms`（`Skip/Render` + `50/100/200/500ms`）、`Scoped-MT 1x`（`Off/Auto/On` + `Reset MT Tripwire`）。
   - `Rewind Engine` 开关、`Dangling-Ptr Diag Scan`、`512/1024/2048MB`、`KF 30/60/120F`、`Clear Rewind Ring`。
   - `HUD Widgets` 4 个图层的单源同步可见性开关与 `[hotkeys]` 12 组热键启用/冲突检测/步长滑块及 `Save INI`。

### 5.2 4 个战斗 HUD 图层与 12 组全局热键
- **战斗 HUD**（全部支持 `ScrollLock` 洁净截图自动隐藏及透明度调节）：
  1. `Frame & Rewind`（默认开启）：顶部居中模式徽章、帧号、绿区回退范围条与金色菱形存档点标记。
  2. `Monster HP & Gauge`（默认开启）：右上角怪物血量、头破/硬直与大剑蓄力/冰咒槽。
  3. `Monster Action`（默认关闭）：怪物动作 ID、与头部距离/偏角及玩家取消/无敌状态。
  4. `Input Viewer`（默认关闭）：右下角实时双摇杆/按键及暂停锁存叠加指示。
- **12 组全局默认快捷键**（均避开 `F10` 统一抽屉、`ScrollLock` 洁净截图、`F9/F11` `mhw-dynres`、`F12` Steam、`~` MIRA 控制台、`Insert/Home` Better-IN-Q 等热键）：
  - `F6`：暂停并打开面板直达 `TAS`（若已在该页暂停打开，则再次按下立即恢复并关闭面板）
  - `Pause`：纯暂停 / 恢复（不开关面板）
  - `F7`：开关 Turbo 快进
  - `F8` / `Shift+F8`：快速回退 `-60F`（`hotkey_rewind_step_f`） / 精细回退 `-10F`（`hotkey_rewind_small_f`）
  - `PageDown` / `Shift+PageDown` / `PageUp`：步进 `+1F` / `+5F` / 回退 `-1F`
  - `F5` / `Shift+F5`：快速读档 / 存档槽位 `S1`
  - `Alt+F6`：实时 `TakeOver` 接管续录（**自动收起叠加层面板**）
  - `Alt+F8`：经由 Better-IN-Q 重开任务并停在 Frame 0

---

## 6. 确定性验证（`verify`）与偏移排查

用于验证“同样一份录像在多次重开 / 1x vs Turbo 下是否 100% 比特对齐”：

```text
$rng tas verify 10 my_tape             # 10 次全部 1x 验证
$rng tas verify 2 my_tape --ff         # Trial 1 1x 基准 vs Trial 2 Turbo 对比
$rng tas verify 2 my_tape --ff-all     # Trial 1 & Trial 2 全部以 Turbo 验证
$rng tas verify 2 my_tape --ff-all --frames 25000
                                       # 仅验证前 25000 帧（适用于已通关录像在击杀前触发重开）
```

> **提示**：对于已经在尾部击杀怪物并进入通关结算的完整录像，Better-IN-Q 在结算画面会拒绝重开。验证这类录像时请使用 `--frames <击杀前帧数>` 限定验证长度（例如前 25000 帧）。

验证完成后查看 `<GameDir>\nativePC\plugins\mhw_rng\tas\verify10_report.txt`：
- `trials_passed = X / Y`：若为 `Y / Y` 且 `EXACT`，说明跨重开 / 1x vs Turbo 0-diff 完全一致。
- `ref_fp_status`：`EXACT` / `DIFF` / `NONE`，表示 Trial 1 是否与录制时生成的基准 `.fp.bin` 完全一致。若在本机更新配置或使用不同存档槽回放导致 `ref_fp_status=DIFF`，确认 2 次回放自身 `2/2 PASS` 后，可执行 `$rng tas rebaseline` 将最新完整回放指纹刷新为新基准。
- **严格 0-ULP 语义**：`play_ulp_tolerance` 只在 `Playing` 下生效，`Verify` / `CompareFingerprints` 始终严格 0-ULP；若跨存档回放出现偏移，请先核对并对齐**镜头距离（Camera Distance）**、**冲刺操作（Dash Controls）**、**自动收刀（Auto-Sheathe）**、**方向键类型（Directional Control Type）**、**R1/R2 Swap**、**相机风格/追踪（camera style/tracking）** 等游戏内选项，即便 `[options]` 已尝试临时自动同步。
- 若出现偏移，查看 `desync_last.txt` 中的分类原因（亦可在叠加层 `TAS -> RNG` 一键 `Jump Desync`）：
  - `FRAME_INDEX_MISMATCH`：帧序号错位
  - `INPUT_OR_CAMERA`：玩家坐标/朝向/视角或输入注射不一致
  - `RNG_OR_THK`：THK 游标或怪物 AI 招式分支不一致
  - `CRIT_OR_HITBOX`：会心游标、怪物血量或部位破坏值不一致
  - `PRE_ANCHOR_CAMP_DRIFT`：营地加载或入场期间姿态/动作时间提前漂移
  - `HASH_ONLY_SUBTLE`：主要状态一致，仅冰咒槽/子四元数等存在亚 ULP 级哈希差异
  - 亚 ULP 诊断会同时输出有符号十六进制差异 `field=0xEXP->0xACT(ulp=+N,d=...)`（`-0.0/+0.0` 已规范化），例如 `plPos.x=0x44E9C81F->0x44E9C822(ulp=+3,d=...)`；请结合 `ulp` 与 `d` 判断是浮点舍入还是真实逻辑漂移。

---

## 7. MHW TAS Studio 图形编辑器指南

直接运行 `mhw_tas_studio.exe`（支持命令行 `--pid <pid>` 或 `--tape <path>`）：

- **连接模式**：
  - 游戏运行时自动检测 `MonsterHunterWorld.exe` 并建立 64 KB Seqlock 共享内存 + Named Pipe RPC 双通道连接；未检测到游戏时提供 **`Launch MHW`** 一键通过 Steam 启动并自动附着。
  - 游戏未运行时作为纯离线编辑器使用：支持工具栏 `Open...` / `Save As...` 浏览、编辑、保存任意 `.mtas` 文件（支持 Unicode 路径）。
- **顶部工具栏与控制区**：
  - `Pause/Resume` / `Step +1/+5/+10` / **`-300F / -60F / -10F / -1F` 即时回退** / **`States`（`S1..S5` 存读档弹窗 + `512/1024/2048MB` 预算 + `Dangling-Ptr Diag Scan` + `Clear Ring`）** / `Stop` / `Abort Rec` / `Play -r` / `Restart F0` / `Rec -r` / `Take Over` / `Splice [P]` / `FF` / `FF Mode (Skip|Render)` / `Target FPS` / `1xMT:Off|Auto|On` / **`End:Pause` / `End:Quest` / `End:Unfrz`**（`play_end_mode`）（及 `MT:NT` / `MT:TRIP`、`REWIND [Xs / YMB]` / `DX12: RERUN ONLY` / `REWIND:NO BOOT` 徽标与失败日志 Toast）。
  - `Q` 任务 ID 与 `BIQ Set` 配装选择器，支持在本地配装与录像 `[betterinq]` 配装间绑定切换。
  - `Save` / `Load` / `Backups`：显式读写磁盘 `.mtas` 与滚动备份恢复，防止误覆盖。
- **Piano Roll 帧表（22 列分离、支持虚拟化万帧流畅滚动）**：
  - 独立点击切换手柄动作键（`Y/B/A/X/LB/RB/LT/RT/L3/R3`）、**D-Pad（`DU/DR/DD/DL`）** 与 **系统键（`ST/BK`）**；支持 2D 圆盘交互编辑左/右摇杆及相机 `CAM(pitch, yaw)` / `CAM->` 平滑插值。
  - 独立的 **Hotbar** 与 **KBM/Mouse** 列：点击任意帧单元格或批量栏 `Edit KBM / Mouse [Range]...` 打开全功能弹窗，支持 `F1..F4`/`K1..K8` 快捷栏、常见键鼠 PL 动作与任意 PL Action ID（`0..101`）、鼠标 PL/UI 按键及滚轮、`Active Device`（手柄/键鼠）与原始十六进制掩码编辑；**Marker** 列独立显示帧标记。
  - 支持批量选中帧范围填充（Pad / D-Pad / Hotbar / KBM / 摇杆）、插入、删除、截断与完整 **Undo (`Ctrl+Z`) / Redo (`Ctrl+Y`)**。
  - **一键内存测试（`Rewind -> F[K+off]` / `Re-run -> F[K+off]`）**：修改第 `K` 帧后若位于绿区内，优先瞬间 DX11 回退至 `<= K` 关键帧并 Turbo 追帧到 `K+off`；绿区外自动回退至从 Frame-0 重跑到 `K+off` 暂停。
- **Camera（镜头编辑与锁头辅助）**：
  - `CAM(N-1)->Act(N)`：根据怪物头部位置与猎人位置自动计算零视差水平/俯仰角（支持 `Yaw Only` 与自定义 `Yaw Offset`），一键写入上一帧或输入锁存器，并在跨 `±180°` 边界时自动走最短圆弧插值。
- **Step Latch & Condition Step（暂停锁存与条件步进）**：
  - 暂停时配置好下一帧要按下的按键（`Pulse` 单帧脉冲或 `Hold` 持续按住）、摇杆/快捷栏与相机，然后 `+1F` 逐帧雕出完美时机，或触发全部 11 种条件步进。
- **RNG / Sweetspot & Branches**：
  - 在编辑器内查看/修改当前录像的 `master_seed`、`crit`、`sweetspot` 参数；
  - **实验性 `Embedded Tape Loadout:`**：状态 `[Equip + Items + Radial]` / `[Equip only]` / `[None]`；按钮 `Stamp Live -> Tape` / `Stamp from BIQ -> Tape` / `Clear Embedded`；复选框 `Apply` / `Layered` / `Items/Radial` / `Embed on Rec`。
  - `Branches` 页扫描 `.mtas` 头部与 `.fp.bin` 里程碑，支持一键 `Fork / Save` 新分支并与主干录像并排对比血量、头破、帧数与 rerecords。
  - **录像重命名**：`Rename Cur` 重命名当前录像，逐条录像提供 `Ren`，内联输入后 `OK` / `Cancel`；后端原子移动 `.mtas` + 可选 `.fp.bin`，失败可回滚。
- **Studio 全局快捷键**（非输入框焦点时生效）：
  - `Space`：暂停 / 恢复
  - `F` / `G` / `H`：`+1F` / `+5F` / `+10F` 步进
  - `Backspace` / `Shift+Backspace` / `Ctrl+Backspace`：`-1F` / `-10F` / `-60F` DX11 即时回退
  - `F5..F9` / `Shift+F5..F9`：加载 / 保存即时存档 `S1..S5`
  - `Ctrl+Z` / `Ctrl+Y`：撤销 / 重做
  - `Ctrl+S`：保存录像

---

## 8. 游戏内控制台指令完整参考（`$rng tas`）

> 以下列出 Release 构建（`rng_tas.dll` v1.2.0）支持的全部指令。仅开发调试用途的 `prof`、`probe` 以及无头自动化 `autoverify.ini` 不包含在 Release 构建中，仅在源码以 `build.bat --dev` 编译时启用。

| 指令 | 参数与用法 | 说明 |
| :--- | :--- | :--- |
| `status` | `$rng tas status` | 显示模式、当前/总帧数、FPS、`AutoSkipCG`（含 `+NT` 延迟）、Hook 状态（`H0` 健康度）、多线程、跳渲染、回退环与实时玩家/怪物遥测 |
| `record` / `rec` | `record [-r] [name] [set=<id\|auto\|keep\|skip>]` | 立即从当前帧录制，或 `-r` 经由 Better-IN-Q 重开到 Frame-0 后开始录制 |
| `autorec` | `autorec [on\|off\|status]` | 开启/关闭自动循环录制（仅限单人模式，自动滚存至 `tas/auto/`） |
| `play` | `play [-r] [name] [set=<id\|auto\|keep\|skip>]` | 从当前状态或 Frame-0 重开后回放指定/当前录像 |
| `takeover` / `splice` | `takeover [paused] [1..60\|slowN]` | 截断当前帧之后的尾部并无缝续录（支持 `paused` 与 `1/N` 慢放） |
| `stop` | `$rng tas stop` | 停止录制/回放/验证；新建录制自动存盘（`takeover` 不覆盖原盘文件）并还原环境 |
| `abort` | `$rng tas abort` | 放弃本次未存盘录制并还原，绝不覆盖磁盘同名 `.mtas` |
| `pause` / `resume` | `pause` / `resume` | 冻结主模拟循环 / 恢复运行 |
| `step` | `step [N]` | 暂停状态下精确推进 `N` 帧（默认 `1`） |
| `stepuntil` / `su` | `stepuntil <cond> [arg] [maxF] \| off` | 条件断点步进并在命中首帧精确暂停 |
| `rerun` | `rerun <frame> [1x\|turbo] [questId] [set=...]` | 从 F0 重跑当前内存录像至指定帧暂停（不落盘覆盖） |
| `rewind` / `rew` | `rewind <frame\|-N\|status\|clear [all]\|budget <MB>\|interval <F>\|on\|off\|diag on\|off> [splice] [nofallback]` | DX11 即时回退至指定帧/相对帧数，或管理回退环预算/间隔/诊断扫描 |
| `state` / `slot` | `state <save\|load\|list> <0..4> [label]` | 读写或列出 `0..4`（对应界面 `S1..S5`）5 个独立即时存档槽位 |
| `ff` / `turbo` | `ff [-r <name>] [frame\|marker\|off]` | 切换、定时帧/标记、重开快进，或 `ff off` 关闭 |
| `ffmode` | `ffmode [render\|skip] [preview_ms]` | 切换 `render`（纯解除帧率）与 `skip`（GPU 跳场景渲染 + `16..1000` ms 预览间隔） |
| `ffmt` | `ffmt [off\|tier1a\|tier1b\|1x [off\|auto\|on\|status]\|vfx [on\|off]\|reset\|status] [auto\|2..15]` | 配置确定性作用域多线程模式、1x 策略（默认 `auto`）、L19/34 VFX 开关与线程数，或重置保护跳线 |
| `fps` | `fps [status\|30..240]` | 查询或设置目标确定性帧率（保存至 `mhw_tas.ini`） |
| `slow` | `slow <1..60>` | 精确 `1/N` 慢放倍率（`1` 为原速） |
| `restart` | `restart [questId] [pause\|rec\|play] [set=...]` | 手动触发 Better-IN-Q Frame-0 同步重开 |
| `verify` / `verify10` | `verify [N] [name] [--ff\|--ff-all] [--frames K]` | 连续 `N` 次重开验证所有帧指纹一致并输出 `verify10_report.txt` |
| `rebaseline` | `$rng tas rebaseline` | 用最近一次完整回放/验证捕获的指纹刷新当前录像的 `.fp.bin` |
| `marker` / `mk` | `marker [list \| add <name> [frame] \| del <name>]` | 管理录像帧标记 |
| `latch` | `latch <status\|clear\|btn\|hotbar\|stick\|cam>` | 配置暂停输入锁存（如 `latch btn Y+B pulse`、`latch hotbar F1+3 pulse`、`latch cam 5 180`） |
| `sweetspot` / `swsp` | `sweetspot [status\|vanilla\|always\|never\|seq <pat> [loop\|hold\|vanilla]\|rate <0..100>\|reset]` | 控制通用武器刃中运（仅在甜点与非甜点碰撞胶囊同时命中时公平介入） |
| `joinblock` | `joinblock [on\|off\|status]` | 控制单人 TAS 期间是否自动锁定房间防他人加入 |
| `hub_warmup` | `hub_warmup [on\|off\|status]` | 持久化 `hub_warmup_quickreset`（默认 `on`）；别名 `hubwarmup` / `hub_warmup_quickreset` |
| `ulp_tolerance` | `ulp_tolerance [on\|off\|status]` | 持久化 `play_ulp_tolerance`（默认 `on`）；别名 `ulptol` / `play_ulp_tolerance` |
| `play_end` | `play_end [pause\|end_quest\|continue\|status]` | 设置/查询 `play_end_mode`（别名 `playend` / `on_play_end` / `play_end_mode`） |
| `equip` / `loadout` | `equip [status \| stamp [tape] \| biq [setId\|auto] [tape] \| clear [tape] \| on\|off \| layered on\|off \| items on\|off \| record on\|off]` | 管理实验性内嵌配装/道具/径向/猫饭/选项段；`stamp` 别名 `attach`/`save`，`biq` 别名 `frombiq`，`clear` 别名 `remove` |
| `rename` / `ren` / `mv` | `rename <new_name>` 或 `rename <old_name> <new_name>` | 原子重命名 `.mtas` + 可选 `.fp.bin`（支持仅大小写改名与 `auto/` 提取，拒绝覆盖） |
| `config` / `cfg` | `config [auto_skip_cg on\|off \| auto_skip_cg_delay <0..3600> \| join_block on\|off \| hub_warmup_quickreset on\|off \| play_ulp_tolerance on\|off \| play_end_mode pause\|end_quest\|continue \| ff_mt_1x off\|auto\|on \| ff_mt_vfx_lines on\|off \| auto_rec_max_resets <1..500> \| rewind_enabled on\|off \| rewind_interval_f <15..600> \| rewind_budget_mb <256..4096> \| rewind_diag_scan on\|off]` | 查询或持久化配置项到 `mhw_tas.ini` |
| `save` / `load` | `save [name]` / `load [name]` | 将当前内存录像读写至 `tas\<name>.mtas` |
| `help` | `$rng tas help` | 在控制台打印命令摘要 |

---

## 9. `.mtas` v1 录像文件格式

`.mtas` 为纯 UTF-8 文本格式，主要包含以下节：

```ini
# MHW:I 15.23 TAS Tape (.mtas v1)
[meta]
format_version = 1
game_build = "15.23-15539686"
quest_id = 66845
fps = 60.0000
total_frames = 120
rerecords = 0
branch = "main"
shortcut_page = 0
active_device = 0
f0_anchor = "ctrl"
# 可选开场 CG 策略字段（缺省等同 auto_skip_cg = 1, cg_skip_delay_ticks = 0）：
# auto_skip_cg = 0
# cg_skip_delay_ticks = 25

[betterinq]
set_id = -1
set_name = ""
food_id = -1
palico_deploy = false

[rng]
master_seed = 0x0000000000003039
thk_preset = ""
crit_mode = ""
crit_rate = "auto"
sweetspot_mode = "vanilla"

# 可选实验性内嵌段（均为 Base64 + 帧头 CRC32；缺少时保持旧录像行为）：
# [equip]
# blob = "<Base64 framed-CRC32 equipment blob>"
# [items]
# blob = "<Base64 framed-CRC32 pouch/ammo/bar/radial blob>"
# [item_hide]
# blob = "<Base64 framed-CRC32 0x190-byte hidden-item bits>"
# [food]
# blob = "<Base64 framed-CRC32 8 meal stat ints>"
# [options]
# blob = "<Base64 framed-CRC32 0x80-byte cUserData options>"

[markers]
0     = "camp_f0"

[inputs]
# <dur> | <buttons+F1..F4+K1..K8> | <L-stick> | <R-stick> | <camera>
30    | NONE | L(0,0) | = | =
15    | Y+RB | L(0,1) | = | CAM(5.0,180.0)
```

规则要点：
- `[meta]` 开场 CG 策略：`auto_skip_cg`（`0/1`，未显式写出时默认 `1` 兼容旧录像）与 `cg_skip_delay_ticks`（`0..3600`，未写出时默认 `0`）。
- 可选实验性内嵌段：`[equip]` / `[items]` / `[item_hide]` / `[food]` / `[options]` 各含一行 `blob = "<Base64>"`，负载带魔数、版本、载荷长度与帧头 CRC32 校验；损坏或缺失段会被安全拒绝/跳过，旧录像无需包含这些段。`[item_hide]` 为 `0x190` 字节（3200 位），`[options]` 为 `0x80` 字节 `cUserData` 块并只按掩码临时同步确定性关键项。
- 跨存档回放时，仍请手动确保**镜头距离（Camera Distance）**、**冲刺操作（Dash Controls）**、**自动收刀（Auto-Sheathe）**、**方向键类型（Directional Control Type）**、**R1/R2 Swap**、**相机风格/追踪（camera style/tracking）** 等游戏内选项一致；`[options]` 的自动临时屏蔽同步不触碰 HUD、伤害数字、震动与按键提示图标，也不能替代手动核对。
- `[inputs]` 每行 5 列用 `|` 分隔：
  1. `<dur>`：持续帧数（十进制正整数 `>= 1`）
  2. 按键列：可用 `NONE`/`0` 表示空按键，或组合 `Y/B/A/X/LB/RB/LT/RT/L3/R3/DU/DR/DD/DL/START/BACK`、`F1..F4`、`K1..K8` 及底层捕获前缀（`CMD:` / `P0:` / `P1:` / `KBM:` / `KBPL:` / `KBUI:` / `DEV:` / `MPL:` / `MUI:`）
  3. 左摇杆列：`=` 或 `L(x,y)`（可选 `LM(...)`、`CL(...)`）
  4. 右摇杆/扳机列：`=` 或 `R(x,y)`（可选 `RM(...)`、`T(lt,rt)`、`CR(...)`、`P1L(...)` 等）
  5. 相机列：`=` 表示不覆盖，`CAM(pitch,yaw)` 固定视角，`CAM->(pitch,yaw)` 从上一已知视角跨 `dur` 帧按最短圆弧平滑插值

---

## 10. 常见问题与排查（FAQ）

1. **`restart` / `verify` / `record -r` 提示 `ERR_NOT_WHITELISTED` 或未响应？**
   - 检查 `<GameDir>\nativePC\plugins\BetterINQ\BetterINQ.ini` 中 `[Api]` 是否设置 `Enabled=1` 且 `Whitelist` 包含 `tas.*.dll,rng_tas.dll`。
   - 检查角色是否处于**任务结算/领奖画面**：插件出于安全考虑会在结算画面拒绝重开，请先领取奖励或返回据点后再操作。
2. **回退状态提示 `DX12:RERUN` / `NO BOOT` 或日志出现 `tooLate=1`？**
   - `DX12:RERUN`：当前运行在 DX12，请切换至 DX11（`DirectX12Enable=Off`）后重启以启用 Path P1 0-ULP 回退与 `S1..S5`。
   - `NO BOOT`：确认 `mhw_tas_boot.dll` 放在 `<GameDir>\nativePC\plugins\mhw_tas_boot.dll`（不要放进 `mhw_rng\`）。
   - `tooLate=1`：必须将 `mhw-rng` 发布包根目录自带的**补丁版 SharpPluginLoader `winmm.dll`** 放入 `<GameDir>\winmm.dll` 以提前预加载 `dinput8.dll`。
3. **开局如果被其他插件抢先 Hook 了 `sMain::updateTiming`（`status` 显示 `H0=CHAINED`）怎么办？**
   - `rng_tas.dll` 内置 Hook #0 存活看门狗，会在检测到第三方 E9 跳转链断链时自动重新接入现有跳转链（`status` 中显示 `H0=CHAINED` 且 `rech >= 1`），无需手动处理。
4. **打开 Steam 覆盖层、切屏或回标题后按键失灵？**
   - `rng_tas.dll` 会在回放/验证/暂停/重开期间自动清除 `0xFFFFFFFF` 失焦锁罩；同时请使用已修复 `ResizeBuffers` 重挂窗口过程问题的**补丁版 `winmm.dll`**。
5. **回放老录像时提示与 `.fp.bin` 不一致 (`ref_fp_status=DIFF`)，但连续两次回放自身 `2/2 PASS`？**
   - 说明当前游戏存档状态（例如猫饭、护石、装备或版本更新前的旧录制基准）与当初录制 `.fp.bin` 时的基准不同，而回放引擎本身 100% 确定性一致。运行 `$rng tas rebaseline` 刷新 `.fp.bin` 即可。
6. **回放时本地关掉了 `auto_skip_cg` 或修改了 `auto_skip_cg_delay`，为何过场还是按原速度跳过了？**
   - 这是预期行为：录像录制时会将自身的 `auto_skip_cg` 与 `cg_skip_delay_ticks` 写入 `.mtas` `[meta]`（老录像默认自动 0-tick 跳过）。回放/验证时强制遵循录像自带策略并屏蔽实机手动跳 CG 按键，避免因本地设置不同引发预帧 0 淡入相位漂移。
7. **快进时 `ffmt` 显示 `TRIPPED` 降级回单线程？**
   - 说明游戏某个非豁免线程触发了 MIRA RNG 调用（保护机制自动生效以确保 0-diff 确定性）。可先使用 `$rng tas status` / `$rng tas ffmt status` 查看信息，并运行 `$rng tas ffmt reset` 重新武装。
8. **1x 录制/回放遇到慢放怎么办（CPU vs GPU 排查）？**
   - **CPU 瓶颈**（高单位数地图、90/120+ FPS 或中端 CPU）：默认的 `ff_mt_1x = auto` 会在检测到持续 CPU 过载后自动开启多线程加速并给出聊天提示，也可手动设为 `$rng tas ffmt 1x on`。
   - **GPU 瓶颈**（如 4K HDR 全屏火焰/体积雾导致 `present` 等待显卡）：建议搭配 [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) 自动动态缩放 `ContentScale` 稳住帧率，或在录制时适当降低画质、回放出片再切回 4K 最高画质——引擎无 GPU→CPU 玩法回读，高低画质 0-diff 完全兼容。
9. **实验性内嵌配装回放还需要 Better-IN-Q 吗？为何跨存档仍会偏移？**
   - **应用内嵌数据无需 Better-IN-Q**：临时 scratch 槽会在任务出发前/pre-HUD 于内存中提供配装、道具、径向、猫饭与选项，并在退出/`stop` 后恢复，不永久修改存档；但 `-r` 自动重开仍依赖 BIQ，`equip biq` 也需要 BIQ 才能抓取配装组。
   - 跨存档偏移时，请先核对并对齐**镜头距离（Camera Distance）**、**冲刺操作（Dash Controls）**、**自动收刀（Auto-Sheathe）**、**方向键类型（Directional Control Type）**、**R1/R2 Swap**、**相机风格/追踪（camera style/tracking）** 等选项；`[options]` 虽会尝试临时自动同步（不含 HUD/伤害数字/震动/按键图标），仍以手动对齐为最终依据。
10. **`rename` 失败，或 `Playing` 仍出现极微小位置偏移？**
   - `rename` 仅在 `Idle` / `Paused` 且非 AutoRec 会话允许；目标名已存在会被拒绝；`.fp.bin` 移动失败会自动回滚 `.mtas`。检查目标名是否只含合法字符及是否仍在录制/回放中。
   - `play_ulp_tolerance` 仅在 `Playing` 容忍 `<= 0.005 cm` 的有限浮点舍入漂移并做子状态一致性保护；`Verify` 始终严格 0-ULP。若 `Playing` 仍有偏移，可查看 `desync_last.txt` 的有符号 ULP 十六进制差异 `field=0xEXP->0xACT(ulp=+N,d=...)`，并确认跨存档选项一致、Scratch 配装已正确内嵌。
