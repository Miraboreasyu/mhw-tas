# MHW TAS v1.0.0 中文用户手册

> [返回 README](../README.md) | [English User Manual](USER_MANUAL_EN.md) | [确定性技术说明](DETERMINISM_NOTES.md)

本手册面向 **Monster Hunter: World — Iceborne（Steam 15.23，Build `15539686`）** 的 `rng_tas.dll` v1.0.0 与外部桌面工具 `mhw_tas_studio.exe` 用户。

---

## 目录

1. [安装与前置配置](#1-安装与前置配置)
2. [核心概念：Frame-0、`.mtas` 与 `.fp.bin`](#2-核心概念frame-0mtas-与-fpbin)
3. [录制工作流](#3-录制工作流)
4. [回放、暂停、帧步进、慢放与 Turbo 快进](#4-回放暂停帧步进慢放与-turbo-快进)
5. [确定性验证（`verify`）与偏移排查](#5-确定性验证verify与偏移排查)
6. [MHW TAS Studio 图形编辑器指南](#6-mhw-tas-studio-图形编辑器指南)
7. [游戏内控制台指令完整参考（`$rng tas`）](#7-游戏内控制台指令完整参考rng-tas)
8. [`.mtas` v1 录像文件格式](#8-mtas-v1-录像文件格式)
9. [常见问题与排查（FAQ）](#9-常见问题与排查faq)

---

## 1. 安装与前置配置

### 1.1 前置依赖
- **游戏版本**：Steam 15.23（Build `15539686`）。
- **MIRA 核心（`mhw_rng.dll`）与 Better-IN-Q**：
  - 将 `mhw_rng.dll` 放入 `<GameDir>\nativePC\plugins\mhw_rng.dll`。
  - 若使用自动重开（`-r` / `restart` / `verify` / `rerun`），将 `BetterINQ.dll` 放入 `<GameDir>\nativePC\plugins\BetterINQ.dll`（或对应的插件加载目录），并在 `<GameDir>\nativePC\plugins\BetterINQ\BetterINQ.ini` 中启用 API 白名单：
    ```ini
    [Api]
    Enabled=1
    Whitelist=tas.*.dll,rng_tas.dll
    ```
- **MIRA 子插件目录（`<GameDir>\nativePC\plugins\mhw_rng\`）**：
  - `rng_tas.dll`（主 TAS 运行时）
  - 可选协同插件：`rng_thk.dll`（AI 招式预设与随机控制）、`rng_crit.dll`（会心掷骰模式与序列控制）

### 1.2 安装 Release v1.0.0 压缩包
1. 解压 **`mhw-tas-plugin-v1.0.0.zip`** 到游戏根目录 `<GameDir>\`，确保产生：
   `<GameDir>\nativePC\plugins\mhw_rng\rng_tas.dll`
2. 解压 **`mhw-tas-studio-v1.0.0.zip`** 到任意文件夹，获得 `mhw_tas_studio.exe`。

### 1.3 运行时文件与 `mhw_tas.ini`
插件运行时的所有录像、指纹、报告与配置统一保存在：
`<GameDir>\nativePC\plugins\mhw_rng\tas\`

常用自动生成文件：
- `mhw_tas.ini`：持久化用户偏好（由 `$rng tas` 指令自动写入，无需手动编辑）：
  - `auto_skip_cg`（`0/1`）：开场可跳过过场动画自动跳过
  - `join_block`（`0/1`）：单人 TAS 期间自动锁定当前任务/集会房间禁止他人加入
  - `auto_rec`（`0/1`）与 `auto_rec_max_resets`（`1..500`）
  - `target_fps`（`30..240`）
  - `ff_mode`（`render` 或 `skip`）与 `ff_preview_ms`（`16..1000`，默认 `100`）
  - `ff_mt_mode`（`off` / `tier1a` / `tier1b`）、`ff_mt_threads`（`0` 表示 `auto`，或 `2..15`）与 `ff_mt_vfx_lines`（`0/1`，默认 `1`：开启确定性 `MoveL19/34` VFX 多线程）
- `<tape>.mtas` & `<tape>.fp.bin`：录像输入文件与 64 字节逐帧基准指纹文件
- `auto\*.mtas` / `backups\*.mtas`：AutoRec 录像与覆盖前滚动备份（均位于 `tas\` 目录内，最多保留 20 份）
- `verify10_report.txt` & `desync_last.txt`：最近一次确定性验证报告与首帧偏移诊断报告

---

## 2. 核心概念：Frame-0、`.mtas` 与 `.fp.bin`

- **Frame-0 同步屏障（Sync Barrier）**：使用 `-r` / `restart` 启动任务时，插件会通过 Better-IN-Q 重开任务、自动切换 MIRA 至 `TAKEOVER` 模式、重置 RNG Epoch/`rng_thk`/`rng_crit` 序列、同步清空镜头与碰撞残余状态，并锁定固定步长与单线程执行环境，直到玩家处于首个可操作帧（`f0_anchor = "ctrl"`）开始第 0 帧。
- **`.mtas` 文本录像**：记录元数据 `[meta]`（含 `quest_id`、`fps`、`shortcut_page`、`active_device`、`f0_anchor`）、配装绑定 `[betterinq]`、全套随机种子与协同规则 `[rng]` / `[thk_preset_body]`、关键标记 `[markers]` 及逐帧无损输入 `[inputs]`。
- **`.fp.bin` 指纹侧车文件**：记录每一帧的玩家位置/姿态/动作/斩味/蓄力/冰咒槽、怪物血量/头破/动作/阶段、THK 与会心游标，以及 FNV-1a 32-bit 精确状态摘要（每帧 64 字节），用于在回放或 `verify` 时精准定位“第几帧、哪个字段、因为什么原因”发生偏移。

---

## 3. 录制工作流

### 3.1 单次录制（`record`）
- 在集会所或任务中，打开 MIRA 控制台（按 `~`）执行：
  ```text
  $rng tas record -r my_tape
  ```
  - 可选参数：`set=<ID>` 指定 Better-IN-Q 配装组；`set=-1` / `set=keep` 保留当前装备；省略则默认自动继承当前配置。
  - 若从集会所出发，插件会在出发前自动应用目标配装与猫饭/补给道具袋；若在任务中快速重开且配装未变，将走快速 `QuickReset` 路径避免反复读条。
- 狩猎完成或准备结束录制时，运行：
  ```text
  $rng tas stop
  ```
  此时插件会提交当前帧并保存 `my_tape.mtas` 与 `my_tape.fp.bin`，同时自动恢复 MIRA RNG 模式与用户原本的 THK/Crit 设置。
- 若中途想放弃当前录制而不覆盖磁盘上已有同名 `.mtas`：
  ```text
  $rng tas abort
  ```

### 3.2 自动循环录制（`autorec`）
适合刷开局/连续凹招的连续尝试：
- 开启：`$rng tas autorec on`
- 当检测到你手动通过 Better-IN-Q 重开/出发（限单人模式），插件会自动重置为随机 `MasterSeed`、自动进入录制，每次在“再次重开/结算离场/回据点”时统一收尾保存至 `tas\auto\Q<quest_id>_YYYYMMDD_HHMMSS_<tag>_<frames>F.mtas`（超过 `auto_rec_max_resets` 上限时自动清理最旧的未通关录像，**保留通关录像**）。

### 3.3 接管续录（`takeover` / `splice`）
在回放任意录像的途中，随时在任意关键帧截断后续输入并接手继续录制：
- 在回放或暂停中执行：
  ```text
  $rng tas takeover          # 立即从当前帧开始 LIVE REC 续录
  $rng tas takeover paused   # 从当前帧进入 PAUSED [REC]，配合步进与锁存精确雕帧
  $rng tas takeover 4        # 以 1/4 慢放实时续录
  ```
- `takeover` 会在内存中截断当前帧之后的帧，增加 `rerecords` 计数，并禁止 `stop` 时静默覆盖磁盘原文件——完成后请手动执行 `$rng tas save <new_name>` 或在 Studio 中另存。

---

## 4. 回放、暂停、帧步进、慢放与 Turbo 快进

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
不安装额外钩子、零超调地自动运行到满足条件的精确帧并暂停：
```text
$rng tas stepuntil charge 3        # 直到大剑蓄力达到 3 阶
$rng tas stepuntil overcharge 10   # 直到距离大剑过蓄的剩余帧数 <= 10
$rng tas stepuntil cancel roll     # 直到翻滚/衍生取消窗口开启
$rng tas stepuntil hitstop_end     # 直到卡肉结束可无缝输入下一动作
$rng tas stepuntil emact 107       # 直到目标怪物进入指定动作 ID
$rng tas stepuntil flinch          # 直到怪物发生任意部位硬直
$rng tas stepuntil headbreak       # 直到头部破坏计数增加（或使用 partbreak 指定部位）
$rng tas stepuntil phase           # 直到怪物阶段变化
$rng tas stepuntil off             # 取消条件步进
```
完整谓词：`charge [1-3]`、`overcharge [N]`、`cancel [any|charge|charge_buf|tackle|tackle_buf|roll|roll_buf|slinger|guard|sheathe|move|yb]`、`plact [id]`、`idle`、`hitstop`、`hitstop_end`、`emact [id]`、`flinch [any|p1..p16]`、`partbreak [any|p1..p16]`、`headbreak`、`phase`。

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

---

## 5. 确定性验证（`verify`）与偏移排查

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
- 若出现偏移，查看 `desync_last.txt` 中的分类原因：
  - `FRAME_INDEX_MISMATCH`：帧序号错位
  - `INPUT_OR_CAMERA`：玩家坐标/朝向/视角或输入注射不一致
  - `RNG_OR_THK`：THK 游标或怪物 AI 招式分支不一致
  - `CRIT_OR_HITBOX`：会心游标、怪物血量或部位破坏值不一致
  - `PRE_ANCHOR_CAMP_DRIFT`：营地加载或入场期间姿态/动作时间提前漂移
  - `HASH_ONLY_SUBTLE`：主要状态一致，仅冰咒槽/子四元数等存在亚 ULP 级哈希差异

---

## 6. MHW TAS Studio 图形编辑器指南

直接运行 `mhw_tas_studio.exe`（支持命令行 `--pid <pid>` 或 `--tape <path>`）：

- **连接模式**：
  - 游戏运行时自动检测 `MonsterHunterWorld.exe` 并建立共享内存 + 管道双通道连接。
  - 游戏未运行时作为纯离线编辑器使用：支持工具栏 `Open...` / `Save As...` 浏览、编辑、保存任意 `.mtas` 文件。
- **顶部工具栏与控制区**：
  - `Rec -r` / `Play -r` / `Stop` / `Pause` / `Step +1/+5/+10` / `FF` / `FF Mode (render|skip)` / `Target FPS` / `1xMT:Off|Auto|On`（以及 `MT:NT` / `MT:TRIP` 状态徽标）。
  - `Q` 任务 ID 与 `BIQ Set` 配装选择器，支持在本地配装与录像 `[betterinq]` 配装间绑定切换。
  - `Save` / `Reload` / `Bind`：显式读写磁盘 `.mtas`，防止误覆盖。
- **Piano Roll 帧表（22 列分离、支持虚拟化万帧流畅滚动）**：
  - 独立点击切换手柄动作键（`Y/B/A/X/LB/RB/LT/RT/L3/R3`）、**D-Pad（`DU/DR/DD/DL`）** 与 **系统键（`ST/BK`）**；支持 2D 圆盘交互编辑左/右摇杆及相机 `CAM(pitch, yaw)` / `CAM->` 平滑插值。
  - 独立的 **Hotbar** 与 **KBM/Mouse** 列：点击任意帧单元格或批量栏 `Edit KBM / Mouse [Range]...` 打开全功能弹窗，支持 `F1..F4`/`K1..K8` 快捷栏、常见键鼠 PL 动作与任意 PL Action ID（`0..101`）、鼠标 PL/UI 按键及滚轮、`Active Device`（手柄/键鼠）与原始十六进制掩码编辑；**Marker** 列独立显示帧标记。
  - 支持批量选中帧范围填充（Pad / D-Pad / Hotbar / KBM / 摇杆）、插入、删除、截断与完整 **Undo (`Ctrl+Z`) / Redo (`Ctrl+Y`)**。
  - **一键内存测试（`RerunTo`）**：修改某段帧后点击 Rerun，直接从 Frame-0 快进重跑到改动点后自动暂停观察结果。
- **Camera（镜头编辑与锁头辅助）**：
  - `CAM(N-1)->Act(N)`：根据怪物头部位置与猎人位置自动计算零视差水平/俯仰角（支持 `Yaw Only` 与自定义 `Yaw Offset`），一键写入上一帧或输入锁存器，并在跨 `±180°` 边界时自动走最短圆弧插值。
- **Step Latch & Condition Step（暂停锁存与条件步进）**：
  - 暂停时配置好下一帧要按下的按键（`Pulse` 单帧脉冲或 `Hold` 持续按住）、摇杆/快捷栏与相机，然后 `+1F` 逐帧雕出完美时机。
- **RNG / Sweetspot & Branches**：
  - 在编辑器内查看/修改当前录像的 `master_seed`、`crit`、`sweetspot` 参数；
  - `Branches` 页扫描 `.mtas` 头部与 `.fp.bin` 里程碑，支持一键 `Fork / Save` 新分支并与主干录像并排对比血量、头破、帧数与 rerecords。
- **常用全局快捷键**（非输入框焦点时生效）：
  - `Space`：暂停 / 恢复
  - `F` / `G` / `H`：`+1F` / `+5F` / `+10F` 步进
  - `Ctrl+Z` / `Ctrl+Y`：撤销 / 重做
  - `Ctrl+S`：保存录像

---

## 7. 游戏内控制台指令完整参考（`$rng tas`）

> 以下列出 Release 构建（`rng_tas.dll` v1.0.0）支持的全部指令。仅开发调试用途的 `prof`、`probe` 以及无头自动化 `autoverify.ini` 不包含在 Release 构建中，仅在源码以 `build.bat --dev` 编译时启用。

| 指令 | 参数与用法 | 说明 |
| :--- | :--- | :--- |
| `status` | `$rng tas status` | 显示模式、当前/总帧数、FPS、Hook 状态（`H0` 健康度）、多线程与跳渲染计数、RNG 模式、实时玩家/怪物遥测 |
| `record` / `rec` | `record [-r] [name] [set=<id\|auto\|keep>]` | 立即从当前帧录制，或 `-r` 经由 Better-IN-Q 重开到 Frame-0 后开始录制 |
| `autorec` | `autorec [on\|off\|status]` | 开启/关闭自动循环录制（仅限单人模式，自动滚存至 `tas/auto/`） |
| `play` | `play [-r] [name] [set=<id\|auto\|keep>]` | 从当前状态或 Frame-0 重开后回放指定/当前录像 |
| `takeover` / `splice` | `takeover [paused] [1..60\|slowN]` | 截断当前帧之后的尾部并无缝续录（支持 `paused` 与 `1/N` 慢放） |
| `stop` | `$rng tas stop` | 停止录制/回放/验证；新建录制自动存盘（`takeover` 不覆盖原盘文件）并还原环境 |
| `abort` | `$rng tas abort` | 放弃本次未存盘录制并还原，绝不覆盖磁盘同名 `.mtas` |
| `pause` / `resume` | `pause` / `resume` | 冻结主模拟循环 / 恢复运行 |
| `step` | `step [N]` | 暂停状态下精确推进 `N` 帧（默认 `1`） |
| `stepuntil` / `su` | `stepuntil <cond> [arg] [maxF] \| off` | 条件断点步进并在命中首帧精确暂停 |
| `rerun` | `rerun <frame> [1x\|turbo] [questId] [set=...]` | 从 F0 重跑当前内存录像至指定帧暂停（不落盘覆盖） |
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
| `config` / `cfg` | `config [auto_skip_cg on\|off \| join_block on\|off \| ff_mt_1x off\|auto\|on \| ff_mt_vfx_lines on\|off \| auto_rec_max_resets N]` | 查询或持久化配置项到 `mhw_tas.ini` |
| `save` / `load` | `save [name]` / `load [name]` | 将当前内存录像读写至 `tas\<name>.mtas` |
| `help` | `$rng tas help` | 在控制台打印命令摘要 |

---

## 8. `.mtas` v1 录像文件格式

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

[markers]
0     = "camp_f0"

[inputs]
# <dur> | <buttons+F1..F4+K1..K8> | <L-stick> | <R-stick> | <camera>
30    | NONE | L(0,0) | = | =
15    | Y+RB | L(0,1) | = | CAM(5.0,180.0)
```

规则要点：
- `[inputs]` 每行 5 列用 `|` 分隔：
  1. `<dur>`：持续帧数（十进制正整数 `>= 1`）
  2. 按键列：可用 `NONE`/`0` 表示空按键，或组合 `Y/B/A/X/LB/RB/LT/RT/L3/R3/DU/DR/DD/DL/START/BACK`、`F1..F4`、`K1..K8` 及底层捕获前缀（`CMD:` / `P0:` / `P1:` / `KBM:` / `KBPL:` / `KBUI:` / `DEV:` / `MPL:` / `MUI:`）
  3. 左摇杆列：`=` 或 `L(x,y)`（可选 `LM(...)`、`CL(...)`）
  4. 右摇杆/扳机列：`=` 或 `R(x,y)`（可选 `RM(...)`、`T(lt,rt)`、`CR(...)`、`P1L(...)` 等）
  5. 相机列：`=` 表示不覆盖，`CAM(pitch,yaw)` 固定视角，`CAM->(pitch,yaw)` 从上一已知视角跨 `dur` 帧按最短圆弧平滑插值

---

## 9. 常见问题与排查（FAQ）

1. **`restart` / `verify` / `record -r` 提示 `ERR_NOT_WHITELISTED` 或未响应？**
   - 检查 `<GameDir>\nativePC\plugins\BetterINQ\BetterINQ.ini` 中 `[Api]` 是否设置 `Enabled=1` 且 `Whitelist` 包含 `tas.*.dll,rng_tas.dll`。
   - 检查角色是否处于**任务结算/领奖画面**：插件出于安全考虑会在结算画面拒绝重开，请先领取奖励或返回据点后再操作。
2. **开局如果被其他插件抢先 Hook 了 `sMain::updateTiming`（`status` 显示 `H0=CHAINED`）怎么办？**
   - `rng_tas.dll` 内置 Hook #0 存活看门狗，会在检测到第三方 E9 跳转链断链时自动重新接入现有跳转链（`status` 中显示 `H0=CHAINED` 且 `rech >= 1`），无需手动处理。
3. **打开 Steam 覆盖层或切屏后按键失灵？**
   - `rng_tas.dll` 会在回放/验证/暂停/重开期间自动清除 `0xFFFFFFFF` 失焦锁罩；若同时安装了 SharpPluginLoader，请使用已修复 `ResizeBuffers` 重挂窗口过程问题的 `winmm.dll`。
4. **回放老录像时提示与 `.fp.bin` 不一致 (`ref_fp_status=DIFF`)，但连续两次回放自身 `2/2 PASS`？**
   - 说明当前游戏存档状态（例如猫饭、护石、装备或版本更新前的旧录制基准）与当初录制 `.fp.bin` 时的基准不同，而回放引擎本身 100% 确定性一致。运行 `$rng tas rebaseline` 刷新 `.fp.bin` 即可。
5. **快进时 `ffmt` 显示 `TRIPPED` 降级回单线程？**
   - 说明游戏某个非豁免线程触发了 MIRA RNG 调用（保护机制自动生效以确保 0-diff 确定性）。可先使用 `$rng tas status` 查看信息，并运行 `$rng tas ffmt reset` 重新武装。
6. **1x 录制/回放遇到慢放怎么办（CPU vs GPU 排查）？**
   - **CPU 瓶颈**（高单位数地图、90/120+ FPS 或中端 CPU）：默认的 `ff_mt_1x = auto` 会在检测到持续 CPU 过载后自动开启多线程加速并给出聊天提示，也可手动设为 `$rng tas ffmt 1x on`。
   - **GPU 瓶颈**（如 4K HDR 全屏火焰/体积雾导致 DX12 `present` 等待显卡）：多线程只能加速 CPU，无法突破纯 GPU 渲染上限；此时建议**录制时先降低游戏分辨率或画质/体积渲染**，录制完成并校验后，**回放出片再切回 4K 最高画质**——由于引擎不存在 GPU→CPU 玩法回读，低画质录制与高画质回放保持 0-diff 兼容。
