# tama-passport 交接单（V1.2.6，2026-12-07 21:0x）

> **V1.2.6（2026-12-07）按键跟手 + 每帧开销 + 息屏降频。**
> 里程碑：`dist/tama-passport1.2.6.bin`（909,600 B / `0xDE120`，
> SHA256 `263B02D0F3CB630F0E8287522022A65B91BB916CB01C69ABDF8A456640316E3F`），已刷 COM5。
> 1) **按键处理搬到 `dg_step()` 之前**：旧顺序先跑完整帧的仿真、再消费键队列，
>    任何按键写完 K0 都要等下一帧（20 ms）才被 ROM 看到。现在同帧生效。
> 2) **`AC_TAP_US` 40 ms → 0**：A 按下当帧就注入 150 ms tap，A+C 的 1.2 s 判定不变。
> 3) **`on_button()` 里 `xTaskNotifyGive()`**：主循环用 `ulTaskNotifyTake()` 等待，
>    按键到来立即唤醒（帧节奏仍 20 ms，靠 `next += FRAME_MS` 维持）。
>    注意 resync 判断必须用**有符号**差 `(int32_t)(now - next)`——`next` 现在是未来时刻，
>    无符号比较会每帧都判"落后"，把循环钉在 1 ms（本版踩过一次）。
> 4) **`console_poll()` 空闲降频**（有数据时每帧读，空闲时每 2 帧）：`con` 122 → 65 µs/帧。
> 5) **`lcd_sample()` 加 169 B `memcmp` 快路径**：98% 的帧画面没变，跳过 512 格扫描。
> 6) **删 qbox 死块**（`s_qbox_hist` / `ev3_wait` 只写不读）+ 三个死变量。
> 7) **息屏降频 80 MHz**（`screen_set()`，抄 digimon round 119）；唤醒回 160 MHz 并强制整幅重绘。
>    息屏路径未真机验证（菜单 AUTO 值没改成，见审计报告）。
> 8) 新增 `LAT` 命令：固件侧按键延迟（BSP 回调 → K0 电平）的 n/avg/max，`BTN` 命令可复现。
>
> 实测（COM5，V1.2.6，ANGEL 槽 30 s 干净窗口）：
> `PERF frames=1541 busy=978 max=4858 over=0 sim=713 con=65 miss=0 gap=20999`
> 对照 V1.2.5 同时长窗口：`busy=1196 con=122 sim=790` → busy −18%、con −47%、sim −10%。
> 固件侧按键延迟（`LAT`，6 次）：A `avg 1099 max 3544 µs`，B `avg 612 max 671 µs`，
> C `avg 597 max 625 µs`（V1.2.5 的 A 要 40–60 ms holdback + 一帧排队）。
> 回归：长按 A 1.5 s 仍 `A+C injected`、松开后按画面变化提前释放（held 719 ms）；
> 长按 OK 1.7 s 仍 `menu open`。
> 审计报告：`docs/AUDIT-2026-12-07-INPUT-LATENCY.md`、`AUDIT-2026-12-07-POWER-PERF.md`、
> `AUDIT-2026-12-07-ROM-KEYSCAN.md`、`AUDIT-2026-12-07-DEADCODE.md`，
> 汇总见 `docs/AUDIT-2026-12-07-PERF-POWER-INPUT.md`。

> **V1.2.5（2026-12-07）定版：敲击结案 + 版本号单一来源。**
> 里程碑 `milestones/2026-12-07_v1.2.5-knock-closed/`（app 909,152 B / `0xDDF60`，
> SHA256 `7294C4A1…C36FEF0B`）。
> 1) 设置面板与启动日志的版本串改为运行时读 `esp_app_get_description()->version`，
> 删掉 `#define TAMA_VERSION "V1.1.4"` 这个从 V1.1.4 起就没更新的硬编码副本
> （镜像里同时存在两个版本号）；`main/CMakeLists.txt` 补 `PRIV_REQUIRES esp_app_format`。
> 2) 敲击功能结案：Angel 的敲壳经真机对照实验证伪（敲与不敲结果一样），
> 详见 `docs/CONCLUSION-2026-12-07-KNOCK-CLOSED.md`；固件维持事件门控，Morino 不受影响。
>
> **敲击功能结案（2026-12-07）：Angel / Umino 的敲壳不可还原。**
> 真机对照实验：蝙蝠出现后**敲与不敲结果完全一样**——蝙蝠照退、巧克力照吃。
> 串口 `EVLOG` 同期 20+ 条记录全部 `209=0`，事件门控从未放行，K0 bit3 一次没被驱动，
> 而结果与敲击时无差别。ROM 侧三条独立支撑（事件 3 在一小时 ROM 时间里零发生、
> 另一条入口结构性不可达、K0 中断从未使能）见
> `docs/CONCLUSION-2026-12-07-KNOCK-CLOSED.md`。
> **只有 Morino 的敲击是真的**，固件维持 V1.2.4 现状不动：Morino 无条件注入，
> Angel/Umino 挂 `dg_ram(0x209) != 0` 的门（实测恒 0，等于永久关闭、零副作用），
> 万一将来换 ROM 版本能自动生效。
>
> **V1.2.4（2026-12-07）敲击 gate 三台重开，但加事件门控。**
> 上一版（V1.2.3）判定「Angel/Umino 的采样器是死代码」——**那个结论错了**，
> 错因是探针从头到尾没按过键。查官方说明书后重做动态验证：Angel 的
> `0x0A42` 在「图标 5（ほめる）+ B + 事件进行中」的条件下真的会跑（实测 7 次）。
> 但「事件进行中」这个前提在真机上不成立，见上面的结案。
>
> **V1.2.3（2026-12-06）敲击 gate 收回 Morino 一台（判断已作废，勿照做）。**
> 当时依据的「0x0A42 不可达」是探针未按键造成的假阴性。
> 唯一保留的成果是版本号构建依赖的修复（见 §9）。
>
> **V1.2.2（2026-12-06）敲击通道扩到三台（已作废）。**
> `s_knock_gate` 从「只槽 4」改成槽 3 / 4 / 6（ANGEL / MORINO / UMINO）；
> Angel 与 Morino 用边沿计数波形（mode 1 静默 / mode 2 敲击），Umino 用
> 电平判定波形（mode 3 恒低 / mode 4 恒高）。镜像 `0xDDF08` = 909,104 B。
> **静态验证已完成，Angel / Umino 的事件验证待做**：
> `docs/HANDOFF-2026-12-06-KNOCK-3MODELS.md`。
>
> **V1.2.1（2026-12-06）冷启动设时助手默认关闭。**
> `boot_assist_tick()` 不再自动替玩家按 `A A B A B C B`——空档开机停在设时屏，由玩家
> 自己按 A/B 调时间、C 确认。`ASSIST` 命令仍可显式武装一次（台架用）。
> 起因：P1 上序列跑完会把 ROM 留在 `M004=0` 的中间态，A/B 全部失效、只有 C 能退出；
> P1J 因设时状态机只需 5 键而不受影响。详见 `docs/VERIFY-2026-12-06-FOUR-MODELS.md` §6。
> 镜像 `0xDDF00` = 909,056 B。里程碑：`milestones/2026-12-06_v1.2.1-no-assist/`。
>
> **V1.2.0（2026-12-06）输入层重写：固件只做传感器。**
> 删除 core 级事件守卫、事件重排队（`REOPEN 5C=3`）、敲击时补按 B、每帧清 `0x20/0x21`、
> `PRED` 写 `0x5C`；固件现在只碰 `K0 bit3` 的边沿序列。
> 判定模型与实测数据：`docs/KNOCK-MODEL-2026-12-06.md`；
> 里程碑包：`milestones/2026-12-06_v1.2.0-pure-sensor/`。
> 镜像版本串改由 `firmware/tama-passport/version.txt` 提供（`CMakeLists.txt` 里
> `set(PROJECT_VER ...)`），不再依赖 `git describe`。


> **最新一轮进度另见 `docs/HANDOVER-2026-12-03.md`**（八槽、图标段实测、皮肤改版、
> A+C 墓碑重置、V1.1.0 收口）。本文件仍是架构 / 按键 / 控制台命令 / 红线的主参考。
>
> 项目：`<workspace>\tama-passport`（2026-12-02 从 `<workstation>\tama-passport` 整体迁入，
> 见根目录 `MIGRATION-NOTE-2026-12-02.md`）
> 目标：把 Tamagotchi 的 E0C6200 系列 ROM 跑在 FoloToy AI Passport（ESP32-C3，320×240 横屏，三键）。
> 真机 **COM5 可刷**，**COM6 绝对不要碰**（另一台在跑 digimon / cardputerADV 的活）。
>
> **V1.1.0 起八台全开：`DG_ROM_SLOTS = 8`，槽位顺序按 `tama_models.h` 的 skin 编号**
> （0=P1 1=P1J 2=P2 3=ANGEL 4=MORINO 5=MOTHRA 6=UMINO 7=GENJINTCH）。
> V1.0「只支持 P1/P2/ANGEL」的冻结已解除，四台归档机型重新纳入支持范围。

---

## 0. 2026-11-12 审计轮（代码已改，**未刷机**）

完整报告：`docs/AUDIT-2026-11-12.md`。这一轮只动代码与主机工具，**没有刷机、没有真机验证**。

- **致命漏洞两处已修**：`dg_step()` 的取指结果没夹 12 位就索引 4096 项函数指针表（host 用全 0xFF
  镜像实测 `0xC0000005`）；`dg_state_load()` 会把恶意存档里的 `osc1_div` 恢复成 0 导致 `dg_step()` 死循环。
- **取指热路径**去掉两次软件取模，host 实测 34.0 → 40.5 Mstep/s（+19 %）。`SKIP TIME` 同样受益。
- **长按 A → A+C 恢复双闸门**：rc5 里判据变量只赋值不比较，宠物界面长按 A 也会注入。现在要求
  “画面未变”或“B 之后 30 s 内”。
- **冷启动 assist 在启动路径补上 `load_slot()` 门控**；`BATT` 掉线回 `-1`；`SKIP` 上限 24 h；
  跳时后 pacing 重置；RET/RETD/RETS 的 SP 环绕；`dg_rom_store_init()` 二次调用；存档单事务；
  音频相位定点；电量采样移出 LVGL 锁。
- **主机工具**：网页工具的 hex CRC 曾解析成 `NaN`（ROM 下载 100 % 失败、`.sav` 头写成
  `SAVEBEGIN P1 1324 00000NaN`）；`tama_romin.ps1` 默认槽越界且永远等满 90 s、无退出码；
  `save_roundtrip.ps1` 空槽假绿；`tama_shot.py` 负坐标回绕；`mk_full_bin.py` 允许负数/越界槽。
  以上均已修，详见报告 §3。
- app 构建：`0xdc970`（903,536 B），`BUILD_EXIT=0`。2026-12-02 迁移后重建，长度一致。
- **待真机复验的六条**在报告 §6：宠物界面长按 A 不再注入、时钟界面仍能进 `SET`、空存档仍自动设时、
  三槽存档往返、`PERF` 的 `sim` 段下降、死亡画面长按 A 仍能出 A+C（官方的新蛋入口，见报告 §8）。

---

## 1. 现在在哪一步

> **2026-12-03 本轮**：详见 `docs/HANDOVER-2026-12-03.md`。
> 图标段实测确认**全部机型（含归档四台）只写 VRAM 16 / 137**；`gen_icons.py` 重写成
> 「像素法 + 点云回退」，八台各八个真实槽位；`digimon_app.c` 的模拟分支整套删除；
> `DG_ROM_SLOTS` 4 → **8**（0=P1 1=P1J 2=P2 3=ANGEL 4=MORINO 5=MOTHRA 6=UMINO
> 7=GENJINTCH，CRC 全对）；皮肤加图标带二次填平（`BAND_TOL=80`），八张已重刷。
> 真机：**P1 能孵化**（`SKIP 60` → `M004=F M211=6`）、喂食（`icons=01`）、拉屎、
> `SAVEOUT` 1304 B、硬复位后 `AGES 0=13511` 继续走时。app **894,640 B（0xda6b0）**。
> 仍然不孵出：MORINO（`M004` C→6→7 但不换形态）、MOTHRA（RAM 全 0，`pc=0x180` 待机）。
> 外观被用户点名「比 1.0.0 差」，按指示等功能到位再调。

- 外观、菜单、ROM 切换、存档、孵化流程可用；P1 / P2 / Angel 图标由 ROM 直驱。
- 显示拆三层：背景皮肤（可 ZOOM）/ 点阵画布 / 图标层；**图标层跟着背景一起缩放**。
- **长按 A → A+C 已对 P1/P2/ANGEL 打通**（判据从 RAM 字节换成「画面静止」，见 §6）。
- **三台 ROM 的存档都能导出 / 导入**：真机 `tools\save_roundtrip.ps1` 跑出 3/3 OK，
  wasm 模拟器同样 3/3（见 §10.1 与 `docs/rc/V1.0-rc2-save-roundtrip/`）。
- 本版 app：**902,736 B（0xDC650）**，已刷 `0x10000`，SHA256
  `85ACD2E23E3854C99ACA71C74F39866147A567790512C2D629FFD18600CABECF`，启动横幅 `V1.0-rc5`。
- **游戏内计时已校准到墙钟**：rc4 时快 0.89 %（每小时 +32 s），现在误差 0.00007 %
  （每天 −0.06 s）。实测窗口 121.46 s，ticks 3980006 / 理论 3980008.9。
- **长按 A → A+C 真机通了**：B 切到时钟后（状态位跟踪，无时间窗口）长按 A 1.2 s，
  直接落到 `HH:MM am + SET` 设时屏（`docs/shots/longa-mode.png`）。
- **冷启动设时已自动补齐**：空存档的 P1/P2 会自己走一遍 `A A B A B C B`，直接落在宠物界面
  并按期孵化（以前会永远卡在设时屏，被误当成"蛋不孵化"）。
- **本地网页工具 `tools/tama_studio.html`**（单文件，Web Serial）：导入/导出 ROM、导出/导入存档、
  宠物状态面板。协议与 `digimon_studio.html` 同一套路。
- 存档 NVS key 改成按 ROM CRC32（存档 `r%08x`、PLAY TIME `b%08x`），旧 `s<slot>` key 自动回退并迁移。
- 真机 ROM 槽：**0=P1（当前）、1=P2、2=ANGEL、3=空**。
- `ZOOM 100` / `ICONZ AUTO` / `ICONX 0` / `ICONY 0` / 音量 20%。
- **里程碑已归档**：`milestones/2026-11-11_v1.0-rc4-release/`（app、源包、7 张截图、sha256）。
  这一版是首发范围冻结后的第一个功能闭环候选：玩、存档、改时间三条路都真机走通。

---

## 2. 显示架构（自底向上）

| # | 层 | 内容 | 几何 | 实现 |
|---|---|---|---|---|
| 1 | 屏幕底色 | 外壳色（跟随 SHELL 配色） | 320×240 | `lv_screen` bg |
| 2 | **背景皮肤** | 外壳、边框、玻璃（**无图标**、玻璃已拉平） | 320×240 位图 @ (0,0) | `s_skin_img`，可 `ZOOM` 缩放 |
| 3 | **点阵画布** | 玻璃底色 + 6 px 网格 + 32×16 点阵 | **193×97 @ (63,71)** | `lv_canvas`，`lcd_sample()/lcd_paint()` |
| 4 | **印刷图标（常显）** | 8 个黑色 A8 掩膜 | 槽位见 `tama_icons.h` | `s_icon_ink[]`，`lv_image` |
| 5 | **亮态图标** | 深色圆角底（内缩 3 px）+ 玻璃色字形，只亮一个 | 同上 | `s_icon_bg[i]` + `s_icon_img[i]`；与第 4 层互斥 |
| 6 | HUD | ROM 名 + 电量百分比 | 右下角 | `battery_ui_build` |
| 7 | 覆盖层 | NO ROM / SKIP 卡片 / 设置面板（306×208，7 行） | 居中 | 按需显示 |

绘制顺序必须是 **2 → 3 → 4 → 5**，`build_ui()` 的创建顺序就是这个。

**图标层几何**（`icons_layout()`）：图标是 LVGL 对象、站在皮肤坐标系里，吃和皮肤同一条公式
（`lv_image_set_scale()` 绕图像中心缩放，不动点 = 面板中心 160,120）：

```
screen = 160 + (skin - 160) * z / 100 + nudge      (z = ICONZ 或 ZOOM)
```

实测 ZOOM 120 时图标在皮肤坐标里的漂移 **< 1.5 px**（旧版固定图标 10–13 px）。
对照图 `docs/shots/zoom-follow-compare.png`，量测脚本 `tools/zoom_align.py`。

---

## 3. 皮肤管线（`tools/gen_skins2.py`，8 张已重出）

1. **渲染时隐藏图标组**：`<style>[id="16_0"],[id="137_0"],…{display:none}</style>`。
   CSS id 选择器不能以数字开头（`#16_0` 无效），必须用属性选择器。
2. headless Edge 1:1 渲染 SVG → 按 `col_*` 网格矩形裁切 LANCZOS 缩放到 320×240。
3. **玻璃拉平**：与玻璃色通道差 ≤ 17/255 的像素写成玻璃色（去掉渐变与接缝）。
4. **图标带二次填平**（2026-12-03）：`ICON_BANDS = ((28,68),(172,216))`、
   `ICON_BAND_X = (56,264)` 内把容差提到 `BAND_TOL = 80`——`display:none` 只删图元，
   投影和抗锯齿边还烘在玻璃里，MOTHRA 最明显（比 `#FFFDDD` 深 12–25/255）；
   MORINO 的墨绿斜纹离玻璃色约 70/255，也是这一刀吃掉的。带外仍是 17，
   外壳与花瓣不受影响。
5. 矩阵矩形填玻璃色，并**向外扩 4 px**（`MAT_X-4 .. MAT_X+MAT_W+3`），
   否则点阵区四周留一圈 1 px 彩色接缝。

产物：`docs/ui-m1/skins/<MODEL>.png` 与 `.565`（153,600 B/张）。P1 原版备份 `docs/shots/skin0-backup.bin`。
注意 P1 / P1J / P2 **共用同一张脸图和 `#FFFBC6` 底色**，三张皮肤字节完全相同（hash 一致）——
P2 与 P1 的外观差别只有 HUD 文字与 ROM 内容，不是漏刷。

---

## 4. 图标管线（`tools/gen_icons.py`，A8）

- 几何从 SVG 里量，**像素法为主、点云回退**（2026-12-03 重写，原 `SIMULATED`/`0xFF` 分支已删）：
  1. `icon_ids()` 用 `ICON_BYTES = (16,34,36,38,137,155,157,159)` 白名单——`<g id="display">`
     的矩阵格子也叫 `0_0`/`2_0`，不过滤会混进十个点。
  2. 像素法：八个 id 各涂一种纯色（`TAG_RGB` 两两 L1 >120，`TAG_TOL=70`）→ Edge 渲一次 →
     按颜色读回 bbox。颜色距离不够会串色（第一版黄/橙只差 80，bbox 爆到 653×735）。
  3. 点云回退（bbox 缺失或 >90 时）：`ROW_BANDS=((288,368),(540,640))` 只留行带内的点 →
     `CLUSTER_R=40` 最大邻域 → bbox。回退命中 MORINO `137_1`/`137_0`、GENJINTCH `137_3`
     （这三个元素的 bbox 被背景装饰撑到 300–700 px）。`r=62` 会吞邻居。
  4. 排序 `(round((y0+y1)/120), x0)`：120 px 行桶分开两排、行内按 x。按 `(byte,bit)` 排
     MOTHRA 下排会错序。
- 八台各八个真实段：P1/P1J/P2/ANGEL/MORINO 用 `16_0..16_3 + 137_0..137_3`；
  MOTHRA/UMINO/GENJINTCH 的**面板 id** 是 `16_0/34_0/36_0/38_0 + 159_3/157_3/155_3/137_3`，
  但**段地址同样是 16/137**（`probe_iconseg` 实测 ROM 从不写 34/36/38/155/157/159）。
- alpha：`alpha = (局部模糊背景灰度 - 像素灰度) / 局部背景灰度`，`bl` 下限 24。
- 输出 `tama_icons.h`（295,158 B）：`{byte, bit, x, y, w, h, bits}`；
  另出 `docs/ui-m1/faces/_icons_sheet.png`（8×8）与 `_sheet_<MODEL>.png` 供目视核查。
- 完整 8×8 坐标表见 `docs/HANDOVER-2026-12-03.md` §2。

---

## 5. 点阵渲染
- 画布 193×97 @ (63,71)，矩阵原点在画布内 (1,1)：多出的 1 px 画上/左封口线，
  右/下封口线由最后一列/行的格线形成 → 网格四边闭合。
- 每格 6×6：5 px 墨 + 右/下 1 px 格线；格线色 = 玻璃色 ×31/32（`DG_GRID_N`），**实线**（`DG_GRID_DITHER=0`）。
- **脏行重绘**：`lcd_sample()`（锁外）→ `lcd_paint()`（锁内，只填脏行带）。
- 整幅重绘从 y=0 开始擦（否则第 0 行留开机时的深橄榄色，像一条黑线）。

### 5.1 计时节拍（rc5 定稿）

ROM 的时间**跟着墙钟走，不跟帧数走**：

```c
dt_us = now_us - s_pace_last_us;            /* 距上一帧的墙钟微秒 */
s_pace_frac += dt_us * 32768;               /* 单位：us × Hz，int64 */
ticks = s_pace_frac / 1000000;              /* 这一帧该推进的 OSC1 tick */
want = dg_osc1_ticks() + ticks;
while (dg_osc1_ticks() < want) dg_step();
over = dg_osc1_ticks() - want;              /* 整指令超调 */
s_pace_frac -= over * 1000000;              /* 从余数里扣回去 */
```

三条教训（都踩过）：
1. **别用「每帧固定 +655」**：`32768*20/1000` 截掉 0.36，加上每帧整指令超调，实测**快 0.89 %**。
2. **别用「锚定开机时刻 + 追赶上限」**：一帧落后之后 `want` 永远追不上，反复重新锚定，
   ROM 时钟**直接停摆**（`age` 两分钟没动）。
3. **`s_pace_frac` 会变成负数**（扣超调所致），除完必须 `int64` → clamp 到 [0, 4000]，
   否则强转 `uint32_t` 会溢出成一个巨大的追赶目标。
4. 单帧 >200 ms（SKIP / 刷 NVS / 阻塞命令）直接丢弃该段，不追赶。

测速用 `TICK`（原始 ticks + `esp_timer` 微秒），**不要用 `STATE` 的 `age`**——它是整秒，
150 秒窗口里 ±1 秒就是 0.66 % 的噪声，看什么都像有误差。

---

## 5.5 设时流程与 A+C（真机实测，2026-11-11）

P1 的按键语义（`on_button` 的注释早就写了，之前一直按错的顺序测）：

| 键 | 作用 |
|---|---|
| A | 加数值（设时界面加小时/分钟） |
| **B** | **时钟 ⇄ 宠物切换**；设时界面里是"加分钟" |
| C | 完成设置 / 返回 |
| **长按 A → A+C** | **时钟界面 → 进时间设置（显示 SET）** ✅ 实测有效 |

上电设时一屏是 `HH:MM am` + `SET`：A 调、B 加分钟、C 完成 → 时钟（时间走动）→ B → 宠物。

**两个必须记住的点**：
1. **`ASSIST` 序列不是猜的**：`A A B A B C B`，每键按住 180 ms、间隔 400 ms，总长 4.6 s。
   少一步就停在 SET 屏；按住 120 ms 时 C 采不到（实测）。
2. **长按 A → A+C 的实现（2026-11-11 定稿）**：
   - **A 在按下时一律扣住不转发**（`s_a_holdback`，所有界面，菜单外）。这是关键：
     P1 收到"按住 A"会进图标选择，既抢走手势，又让 A+C 落在一个已经变了样的界面上。
     短按在**松手时补发一次 90 ms 点击**，长按则直接合成 A+C。
   - **合成后屏蔽物理 A 的释放**（`s_key_mask = 0`）：多余的一个 A 边沿会把刚打开的设时屏取消。
   - **效果**：长按 A 在任何界面都会把 A+C 送进 ROM。是否真的进设时**取决于 ROM 当前界面**——
     时钟界面会进（实测 `HH:MM am + SET`），宠物界面不会（ROM 语义，实测画面不变）。
     用户要改时间：先按 **B** 切到时钟，再长按 A。

---

## 6. 交互（V1.0 口径）

- 按键最短按住 `KEY_MIN_HOLD_US = 70 ms`。
- **长按 C 3 秒** → 打开设置面板（`MENU_HOLD_US`）；面板内 A 移动、B 改值、C 关闭。
- **长按 A 1.2 秒 → 注入 A+C**（时间设置用）。判据不是 RAM 字节，而是**画面静止**：
  A 按下时记 `vram_hash()`，1.2 秒后矩阵没变 → 认为 ROM 忽略了 A（时钟/设时界面就是这样）
  → `ac_inject(AC_UI_MS=1500)`；宠物界面按 A 会点亮图标、哈希变化 → 不注入。
  释放由帧循环处理：`rom_screen()` 变化或到期就松手。
- 菜单 7 行：`SKIP TIME / PLAY TIME / ROM / SET CLOCK / BRIGHT / VOLUME / AUTO OFF`。
  - `SET CLOCK`：关面板 + 注入 A+C，这是三键做不出 A+C 的正式入口。
  - `PLAY TIME` 清零两步确认；`ROM` 进入 4 槽子列表（空槽灰显，末行 RESET SAVE 需 B×3）。
  - `SKIP TIME` 在面板关闭时执行跳时。
- 默认音量 20%。

---

## 7. 控制台命令（USB 串口 115200）

| 命令 | 作用 |
|---|---|
| `GATE` | 闸门状态（screen/live/allowed/slot + M003/M211/M004/M009 + ac/a_armed） |
| `KEY <mask> <ms>` | 注入按键**给 ROM**（4=A 2=B 1=C 5=A+C），不经过固件按键逻辑 |
| `BTN <A\|B\|C> <1\|0>` | 注入按键**给固件**（走 `on_button` 事件队列：菜单、长按都能触发） |
| `AC <ms>` | 直接压 A+C（默认 1500，上限 10000） |
| `TAP [n]` | 给 ROM 注入 n 个 **A 线短脉冲**（默认 1 个，上限 16）。非阻塞：边沿由 `dg_step()` 按 OSC1 计时，36 ms 低 / 73 ms 高 |
| `TAPM <mask>` | 换敲击线：4=A（默认）2=B 1=C。真机音传感器接哪条线仍未定，见 `PROBE-tap-input.md` 4.3 |
| `TAPG <0\|1>` | 敲击门控：1 = 只在 ? 框（VRAM[137] bit0）亮时响应。MORINO 自动 1，其余七台自动 0 |
| `KTH <peak>` | 敲击阈值，默认 **900**；静音峰 60–130，键盘/桌面 420–850，重拍 1000–2600 |
| `KNOCK` | 敲击检测读数：`evt fire drop self gate peak floor blocks min tap_active` |
| `QFORCE <0\|1>` | **测试专用**：让 MORINO 的 ? 框常亮。帧循环监视 VRAM[137] bit0，暗了就在超时后补 `RAM[0x5C]=3`。不写 NVS，重启失效 |
| `MENU` / `SEL <row>` / `ACT` | 台架用：开关面板 / 选中行 / 执行 B 的动作 |
| `ZOOM <100..200>` | 背景皮肤缩放（存 NVS `bgz`） |
| `ICONZ <100..200\|AUTO>` / `ICONX/ICONY <±64>` | 图标层缩放与微调（NVS `icz`/`icx`/`icy`） |
| `SHOT` | 整屏按 320×40 条带 RLE 打串口 |
| `ROMINFO` / `ROMBOOT <slot>` / `ROMDEL <slot>` | 槽查看 / 启动 / 删除 |
| `ROMIN <slot> <len> <crc32> <name>` | 上传 ROM（随后 hex 行 + `ROMEND`）；主机侧 `tools/tama_romin.ps1` |
| `AGES` / `STATE` / `DUMP` / `RAM` / `PET` / `SKIP <min>` | 时长 / 状态 / 进化输入 / RAM nibble / 宠物字节 / 快进 |
| `BATT` | 电量百分比（`BATT 92`，`-1` = 电量计没应答）；网页状态面板用 |
| `ASSIST` | 重新武装冷启动设时序列（`SAVEDEL` 只复位核心、不重载 ROM，自动武装不会再触发） |
| `PERF` | 帧预算体检：`frames/total/busy/max/over/sim/con/miss/paint/gap` + `saves/saveavg`（离循环存档次数与 flash 写耗时），读完自清零 |
| `MEM` | 内存预算：LVGL 池用量/峰值/碎片 + `heap free`/`largest`/`min`（clib malloc 下池显示 `n/a`，看 heap） |
| `SAVEOUT` / `SAVEIN` / `SAVEDEL <slot>` | 存档导出 / 导入 / 删除 |

`SAVEOUT` 输出格式：`SAVEBEGIN <name> <len> <state_crc>` → 42 行 hex（32 B/行）→ `SAVEEND`。
出错时是 `SAVEEMPTY <name>` / `SAVEEMPTY <slot>` / `SAVEMISMATCH <name> blobcrc=… romcrc=… len=…`。
`SAVEIN` 先等 `IMPORTREADY`，再收 `SAVEBEGIN` + hex + `SAVEEND`，成功回 `IMPORTOK`，
失败回 `IMPORTBAD` / `IMPORTFAIL` / `IMPORTTIMEOUT <bytes>`。

主机侧脚本：`tools/tama_shot.ps1` + `tama_shot.py`（抓图，`missing_px=0` 才算成功）、
`tama_studio.html`（**单文件网页，Web Serial**：ROM/存档导入导出 + 宠物状态；Edge/Chrome 直接打开，
`?selftest=1` 跑纯逻辑自检 —— 14 条断言，含「槽位数必须等于 8」这条门禁，结果在页尾的
`#selftest` 里展开（平时 `display:none`，headless `--dump-dom` 仍能抓到文本）、
`tama_con.ps1`（**正式串口会话**：UTF-8、整体 deadline、设备静默即退出）、
`tama_romin.ps1`（ROM 上传，自动算 CRC32）、`tama_savein.ps1`（存档回灌：剥时间戳 + 按长度校验）、
`save_roundtrip.ps1`（**三槽存档往返验证**，一张表 + 退出码）、
`sim_save_roundtrip.mjs` / `sim_probe.mjs`（wasm 模拟器里跑同一份固件，不需要真机）、
`zoom_align.py`（图标层缩放校验）、`icon_boxes.py`（槽位框叠加）、`ram_match.py`（真机/探针 RAM 比对）。

> **坑一**：老的 `docs\rc\*\serial-console.ps1` 在设备不响应时会一直等，把 COM4 占死；
> 它还用 `Tee-Object` 往日志里灌 UTF-16，`0 1 : 0 6` 那种行会让 SAVEIN 解析器读不出 hex。
> 新脚本用 `tama_con.ps1`。
> **坑二**：`SAVEIN` 必须**先发 `SAVEBEGIN` 头行**再发 hex（固件见到头才开始收集）。
> **坑三**：不要用 `Set-Content -Encoding utf8` 改本文件（PS 5.1 会双重编码成乱码），
> 用编辑器或 `write` 工具。
> **坑四（2026-12-02）**：`tama_romin.ps1` 原先没有释放 DTR。USB-Serial-JTAG 上被看成
> “芯片一直按在复位”，表现是 `FAIL device never sent ROMREADY`，而设备其实在正常启动。
> 已补 `$sp.DtrEnable = $false` / `RtsEnable = $false`，与 `tama_shot.ps1`、`tama_con.ps1` 对齐。
> **坑五**：`ROMIN` 成功后固件会立刻切到新 ROM；该 ROM 没有存档时会跑 4.6 s 的冷启动设时
> 序列，期间 console 不响应。连续灌多个槽要留 10 s 间隔，否则握手超时、槽位不落盘。
> **坑六（2026-12-03，V1.1.3）**：`console_poll()` 的 dispatch 分支**一律不得 `return`**。
> 清 `line` 的动作在整条 if/else 链**之后**，中途 return 会把命令文本留在缓冲里，下一条命令
> 粘上去（`MEMROMINFO`）仍命中前面的前缀 —— 现象是「发 `ROMINFO` 回来的是 `MEM`」，而且
> 一轮接一轮地粘。写法是 `if / else` 两个输出分支，函数内不提前返回。
> **坑七（2026-12-03，V1.1.3）**：`sdkconfig.defaults` 已在 V1.1.3 重建为「每项独立成行 +
> 全英文注释」的形态，并在 `CONFIG_COMPILER_OPTIMIZATION_PERF=y`、`FLASHSIZE_8MB`、
> `PARTITION_TABLE_CUSTOM`、`LV_USE_CLIB_MALLOC` 上自给自足。**验证方式**：删掉 `sdkconfig`
> 全量重建，bin 必须回到 `0xdafd0` 附近，且 `build/partition_table/partition-table.bin`
> 要解出 `roms @0x210000 size 0x5F0000`；对不上就是 defaults 又漏了项。
> **坑八（2026-12-03，V1.1.3）**：网页的 `const SLOTS`、`#romSlot` 的 `<option>` 列表、
> `selectSlot()` 里的 `Math.min(i, SLOTS - 1)` 是三处**必须一起改**的槽位数。固件 `DG_ROM_SLOTS`
> 在 V1.1.0 从 4 变 8，网页漏改的结果是「一声不响只画 4 行」——4 号以后的槽在列表里根本不存在，
> 上传下拉也选不到，看起来像「ROM 没灌进去」。`?selftest=1` 里已加 `SLOTS === 8` 断言挡住这种退化。
> **坑九（2026-12-04，V1.1.4）**：**写 NVS 会停住整个芯片**。flash 擦写期间 XIP 取指停摆，
> 代码不在 IRAM 里的部分全部等 —— 所以「把存档挪到低优先级任务」只解决了一半：
> 帧循环不再自己等，但 flash 擦除时它照样拿不到 CPU。实测 `nvs_commit` 常见 5.8 ms、
> 撞上页 GC 时 43.8 ms。能动的只有**频率**与**写入量**：V1.1.4 把滚动存档 60 s 改成 180 s。
> 任何新增的持久化（设置、皮肤参数）都别在帧循环里直接写 NVS，走 `save_snapshot()` 的路子。
> **坑六（2026-12-03）**：`tama_romin.ps1` 的 `^ROMREADY` / `^ROMOK` 行首锚点必须去掉。
> 固件的 `con_printf` 有时不吐换行，握手会粘在状态行尾巴上
> （`…0001B69B0005BEDCROMREADY 3 16384`），锚定匹配永远失败。
> **坑七**：`SKIP <n>` 是**同步阻塞**的（1 小时 ≈ 75 秒真实时间，`2H` ≈ 150 秒）。
> 期间除 C 之外的串口命令全部排队，发 `GATE` 看起来像没回。等 `skip done …` 日志再发下一条。
> **坑八**：验证短按必须用 `KEY <mask> <ms>` **单次调用**。分两条 pwsh 发 `BTN A 1` /
> `BTN A 0`，进程启动开销会让 A 实际按住 ~1.1 s，撞上 `AC_HOLD_US=1200 ms` 的
> `a_still` 判据，误触发 A+C 注入。
> **坑十（2026-12-04，敲击）**：`knock_task` 与 `audio_task` 共用一个 codec，扬声器离麦克风 3 cm。
> 第一版把「正在播放」整段当静音窗，结果队列每帧都送静音块，`self=273/273`，麦克风被永久捂死。
> 现在按块峰值判断（≥200 才闭麦 30 ms），静音时 `self=0`。改这段之前先 `KNOCK` 看一眼 `self`。
> **坑十一**：噪声地板只能向下跟。守卫写成 `peak < floor*2` 时，略高于地板的块会把地板往上推
> （实测 25 s 内 76→152），3 倍判据的余量被自己吃光。现在只有 `peak < floor` 才下调。

---

## 8. 构建与刷机

```powershell
# 编译
powershell -NoProfile -ExecutionPolicy Bypass -File <workspace>\tama-passport\build_local.ps1

# 只刷 app（保留 NVS 存档、ROM、皮肤）
$esp = "<workstation>\.espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe"
& $esp -m esptool --chip esp32c3 -p COM4 -b 921600 write_flash --flash_mode dio --flash_freq 80m --flash_size 8MB 0x10000 <app.bin>

# 刷单张皮肤（一次一张；多地址一起写 esptool 会报 overlap）
& $esp -m esptool --chip esp32c3 -p COM4 -b 921600 write_flash 0x250000 <skin.565>

# 往槽里写 ROM（不刷机，只动 roms 分区）
powershell -NoProfile -ExecutionPolicy Bypass -File tools\tama_romin.ps1 -Slot 1 -Rom <rom.bin> -Name P2
```

**皮肤地址**：`0x250000 + idx*0x25800`（0=P1、1=P1J、2=P2、3=ANGEL、4=MORINO、
5=MOTHRA、6=UMINO、7=GENJINTCH）。八张的绝对地址依次是
`0x250000 / 0x275800 / 0x29B000 / 0x2C0800 / 0x2E6000 / 0x30B800 / 0x331000 / 0x356800`。
**`DG_ROM_SLOTS` 2026-12-03 起是 8**（8 × 0x8000 = 0x40000 正好顶到 `SKIN_BASE`），
分区内皮肤偏移仍是 `0x40000`，设备上已写好的皮肤一个都不用重刷。
整片镜像：`python tools\mk_full_bin.py --out <out> --rom … --skin …`。
模拟器镜像：`python tools\mk_full_bin.py --build firmware\tama-passport\build-sim --out <out>`。

---

## 9. 真机状态

### 2026-12-07 20:30 · V1.2.5（敲击结案 + 版本号单一来源）

- app **909,152 B（0xDDF60）**，SHA256 `7294C4A1321E575E1A72FA814F406BCF9502052BB58A880B959F786CC36FEF0B`，已刷 COM5。
- 设置面板截图实测 `SETTINGS V1.2.5`；镜像内 `esp_app_desc` 偏移 `0x30` = `1.2.5`，
  `V1.1.4` 与 `Vdev` 两个旧串均已从二进制中消失。
- 修法：删掉 `#define TAMA_VERSION "V1.1.4"`，标题与启动日志改为
  `esp_app_get_description()->version`；`main/CMakeLists.txt` 补 `PRIV_REQUIRES esp_app_format`。
  缓冲区 32→64（`-Werror=format-truncation`）。
- 里程碑：`milestones/2026-12-07_v1.2.5-knock-closed/`（app / source zip / README / sha256 / 两图）。

### 2026-12-07 01:30 · V1.2.4（敲击 gate 三台重开 + 事件门控）

- app **909,120 B（0xddf40）**，SHA256 `878ED78B040F9691E20802FEF777248705DE9AF4212D87D29E69BD68A0D376BC`，已刷 COM5。
- `KNOCK` 逐槽：`slot 3 ANGEL gate=1`、`slot 6 UMINO gate=1`、`slot 4 MORINO gate=1`；
  三台存档 `save restored`（UMINO seq 1715 / MORINO 1749 / ANGEL 由后续切换恢复）。
- **事件门控**：`const bool ev_live = (dg_ram(0x209) != 0);`
  `if (s_knock_gate && (s_knock_gate_model == 4 || ev_live))` ——
  Morino 无条件，Angel/Umino 只在 `RAM[0x209]` 非零（事件进行中）时注入。
- 官方说明书对这一位的用法（敲侧面、蝙蝠/散步两个场景、Umino 先按 `よびかけ`）
  见 `docs/AUDIT-2026-12-07-KNOCK-MECHANISM.md` §2。

### 2026-12-06 23:37 · V1.2.3（敲击 gate 收回 Morino 一台；判断已作废）

- app **909,088 B（0xddf20）**，SHA256 `11E17E2138006AD9E77A399B5CE16740DFA8C2629D67A7C6158E80454F8E1004`
  （构建中间版 `B70CBC42…` 里版本串还是 `1.2.0`，作废）。
- `KNOCK` 逐槽实测：`slot 3 ANGEL gate=0`、`slot 6 UMINO gate=0`、`slot 4 MORINO gate=1`。
- 三台存档在切换中全部 `save restored`（ANGEL seq 1713 / UMINO 1714 / MORINO 1708），
  设备停在 `ROMCUR 4 MORINO，M003=F M211=5 M004=6 M009=1`。
- **为什么收回**：主机核心跑 60 分钟 ROM 时间，Angel `0x0A42` 与 4 个调用点 0 命中；
  Umino `0x0A61 jp nz,0AA9` 执行 21 943 次从不跳；三台 K0 中断 ISR 都 `and B,0x7` 丢掉 bit3。
  证据：`docs/AUDIT-2026-12-06-KNOCK-REACHABILITY.md`。
- **顺带修掉版本号的老坑**：`CMakeLists.txt` 加了 `CMAKE_CONFIGURE_DEPENDS version.txt`，
  否则只改 `version.txt` 不会重新 configure，镜像里 `esp_app_desc`（偏移 `0x30`）保留旧串。
  本轮就踩了一次：先出的 909,088 B 镜像版本还是 `1.2.0`。
  另外 **`version.txt` 必须 UTF-8 无 BOM** —— PowerShell 5.1 的 `Set-Content -Encoding utf8`
  会写 BOM，CMake 把它带进 `PROJECT_VER`，`idf.py` 输出时在 GBK 控制台炸掉
  （`UnicodeEncodeError: '\ufeff'`，`BUILD_EXIT=1`）。写这个文件用
  `[System.IO.File]::WriteAllText(..., UTF8Encoding($false))`。

### 2026-12-04 19:58 · V1.1.4（响应性修复：存档离循环 + A 键跟手）

- app **897,632 B（0xdb1a0）**，`Hash of data verified.`
- 用户报的两个症状：八台机型**每分钟左右整屏卡一下**；按 A 有「黏手」感（按了不动，松手才动）。
- **根因一（卡顿）**：滚动存档在 `dg_task` 里同步跑 `nvs_set_blob` + `nvs_commit`。
  写 flash 期间 XIP 停摆，帧循环、按键队列、LCD 一起停 —— 实测最坏 43.8 ms、常见 5.8 ms。
  修法：主循环只做快照（`dg_state_save` + CRC32，约 30 μs），flash 写交给 `dg_save` 任务（优先级 2）；
  `PERF` 新增 `saves/saveavg` 证明它在循环外跑。周期同时 60 s → **180 s**
  （XIP 停摆换任务也躲不掉，能动的只有频率；切 ROM、退出菜单仍立刻存）。
- **根因二（跟手）**：A 键按下时**完全不转发**给 ROM，等 120 ms 或松手才补一个 90 ms 的 tap 脉冲 ——
  而 ROM 的键扫描 ISR 是 27.3 ms 一次，90 ms 只覆盖三次，偶发整次漏掉。
  修法：`AC_TAP_US` 120 ms → **40 ms**（落进一个扫描周期内），tap 脉冲 90 ms → **150 ms**（覆盖五次）。
- 实测（干净窗口：`ROMBOOT` → 14 s → `PERF` 清零 → 40 s → `PERF`）：
  八台全部 `over=0`、`miss=0`、`gap` ≈ 20.4 ms、`max` ≤ 10.4 ms。
- 跨 autosave 实测（195 s 窗口，10527 帧）：`saves=1 saveavg=5831 gap=20399 over=0`
  —— 存档在循环外跑，帧间隔没有任何一次被拉长。
- 数据：`docs/shots/perf-all-roms.log`（V1.1.3）、`docs/shots/perf-all-roms-v114.log`（V1.1.4）。

### 2026-12-03 23:50 · V1.1.3（历史，含 digimon 对照排查）

- app **896,288 B（0xdad20）**，`Hash of data verified.`，分区剩余 57%。
- `MEM lvgl=n/a (clib malloc) | heap free=113KB largest=100KB min=108KB`
  —— 换成 clib malloc 之前是 `free=76KB largest=58KB min=71KB`，收益是真金白银的 37 KB 堆、42 KB 最大连续块。
- `ROMINFO` 八槽 CRC 不变（`5c864cb1 / 15647a14 / 9f97539e / 87bcb59f / 647ea772 / 85e4bee9 / baae4199 / bbf6b4fe`），
  `ROMCUR 2 P2`，槽大小 P1/P1J/P2 = 12288、其余五台 16384。
- 存档往返复测通过：`SAVEBEGIN P2 1324 48435e00` → `restored P2 (seq 1501)` → `IMPORTOK P2`。
- 菜单：`SETTINGS V1.1.3`（`docs/shots/v113-settings.png`），ROM 面板 9 行全显示（`docs/shots/v113-final-rommenu.png`）。
- 截图：`docs/shots/v113-settings.png`、`v113-rommenu.png`、`v113-final-rommenu.png`、
  `v113-menu.png`、`v113-clib.png`。

### 2026-12-03 00:25 · V1.1.0（历史）

- app **894,640 B（0xda6b0）**，`Hash of data verified.`，分区剩余 57%。
- ROM 槽 **8 个全满**：0=P1 1=P1J 2=P2 3=ANGEL 4=MORINO 5=MOTHRA 6=UMINO 7=GENJINTCH，
  CRC 依次 `5c864cb1 / 15647a14 / 9f97539e / 87bcb59f / 647ea772 / 85e4bee9 / baae4199 / bbf6b4fe`。
- 皮肤八张全部重刷（图标带二次填平后的版本）。
- **P1 实测**：`SKIP 60` 孵出（`M004=F M211=6 icons=80`）→ `KEY 4 120` 喂食
  （`icons=01 painted=01 M004=E`）→ `SAVEOUT` 1304 B → 硬复位
  `AGES 0=13511` 继续走时。**这条线已经能养。**
- **MORINO / MOTHRA 不孵出**（详见 HANDOVER-2026-12-03 §7.1）：
  MORINO `M004` C→6→7 但不换形态；MOTHRA RAM 全 0，`pc=0x180` 待机循环。
- 面板关闭、`ZOOM 100`、`ICONZ AUTO`、音量 20%、亮度 100%、AUTO OFF NEVER。
- 抓图：`docs/shots/m1-p1.png`、`m1-p1-skip60.png`、`m1-p1-feed.png`、
  `m1-morino2.png`、`m1-mothra.png`、`m1-umino.png`、`m1-genjintch.png`、
  `m1-angel-skin2.png`。

---

## 10. 已知问题 / 待办

0. **敲击外壳已落地（2026-12-04 深夜，待真机手拍定标）**。链路三层都实测过：
   - 注入：`TAP 1` 后 `RAM[0x26]`（MORINO 键值提交位）分别读到 `4`/`2`/`1`（`TAPM 4/2/1`），
     且 `M004` 出现 `C→E→C` 变化 —— 不只是登记，ROM 状态机真的动了。
   - 脉冲宽度：**600 ticks（18 ms）在 B 线上漏采**，改 1200 ticks（36 ms）三条线全中。
     原因是 ROM 去抖要跨 2 个主循环（≈300 条指令），18 ms 正好压在门限上。
   - 检测：`knock_task` 读麦克风 20 ms 块算峰值，阈值默认 900。静止时 floor≈60、peak 60–130，
     60 秒零误触（阈值降到 400 也零）；有人活动时键盘/桌面冲击在 420–850，重物 2200–2600。
     **手指拍外壳与敲键盘在振幅上重叠，物理上分不开** —— 所以 MORINO 自动开 `TAPG 1`
     （只在 ? 框 VRAM[137] bit0 亮时注入），其余七台无此字段、保持 0。
   - 自激已修：播放块的峰值 ≥200 才闭麦 30 ms，静音 `self=0`（第一版 `self=273/273` 把话筒永久捂死）。
   - **仍未完成**：真人手拍外壳的一次「已知是手」的采样（用户三次未配合），
     以及捕食者窗口内的驱赶验证（待办 2）。真机试玩时先 `KNOCK;KTH 400` 抓分布，再定死阈值。
   - **? 框可以人为点亮（2026-12-05 01:0x）**：`POKE 5C 3`（RAM[0x5C] 是图标带控制）后
     约 1–2 秒，下排左一 ? 框实心亮起，同时中央出现一个大 `?`，`GATE` 读 `icons=10`，
     维持至少 5 秒，`M004` 跟着 7→6→F。截图 `docs/shots/qbox-forced2-2026-12-05.png`。
     之前用 `POKE 5C 3` 只观察到 `icons=90`（bit4+bit7）是因为读得太早/太晚，不是 POKE 无效。
     **存档可锁住这个状态**：点亮后 2 s 发 `SAVE`（写 1304 B），硬复位后
     `restored MORINO (seq 1804)` + `GATE icons=10` —— ? 框亮的状态能跨重启恢复。
   - **`QFORCE 1` 让 ? 框常亮**（测试专用、不入 NVS）：帧循环每 16 拍看一次 VRAM[137] bit0，
     暗了就补 `dg_ram_write(0x5C, 3)`。实测 `QFORCE 1` 后连续三次 `GATE`（间隔 3 s / 8 s）
     全部 `icons=10`。用户要手动拍壳测麦克风时用这个，比反复 POKE 稳。
   - 顺带修正：`PEEK <addr> <count> <gap>` 是**重复采样同一地址**，不是多地址读；
     `RAM[0x2C]`=上排图标、`RAM[0x2D]`=下排图标（`probe_morino_writes.c` 里的 watch 常量）。

1. ~~存档导出 / 导入~~ —— **rc2 已解决**。两个根因：`save_import()` 的行缓冲从不归零
   （一次开机里只有第一个 SAVEIN 能成功，所以真机 P1 行、P2/ANGEL 不行），以及主机脚本
   漏发 `SAVEBEGIN` 头行。存档 key 同时改成按 ROM CRC32。
   回归：`tools\save_roundtrip.ps1`（真机 3/3）、`tools\sim_save_roundtrip.mjs`（模拟器 3/3）。
   细节见 `docs/rc/V1.0-rc2-save-roundtrip/README.md`。
2. ~~删档后的新 P1 蛋不孵化~~ —— **rc4 已解决，且真相不是"不孵化"**：ROM 停在上电设时那一屏
   （矩阵显示 `HH:MM am` + `SET`），从来没进过宠物态。固件现在自动补 `A A B A B C B`，
   落地后 `SKIP 5` 分钟就孵化。实测两次（rc3 手工、rc4 自动）都成立。
   **补充（同日修复）**：assist 必须**只在空存档启动时**跑。原先靠 `M(0x009)==0` 判断，
   而 P1 的这个字节恒为 0，所以每次恢复存档都会把 `A A B A B C B` 按进一只好好的宠物里
   （日志实证：`restored P1 (seq 1218)` 之后紧跟 `cold boot: playing the time-set sequence`）。
   现在 `switch_rom` / `rom_activate` 用 `load_slot()` 的返回值决定，恢复成功就置 0xFF。
3. **长按 A→A+C 是启发式**：判据是「A 按住 1.2 秒画面不动」。宠物睡觉（画面本来不动）时
   长按 A 也会注入 A+C；实测该界面 A+C 无害，但这是设计取舍，不是证明。
   要严格判据得先在探针上把 P1 的时钟界面字节测出来。
4. ~~**`M(0x89)`（字节 137）在真机上恒 0**~~ —— **2026-12-03 推翻**。`probe_icons2` 实测 P1 在
   `instr=4,350,000` 就把 v137 置成 `8`，一路保持到 51.6M；MOTHRA/GENJINTCH 的 v137
   ever-OR 是 `F`（四 bit 全写过）。下排图标不亮是 ROM 状态没到，不是 ROM 不写。
5. Angel 的 `M(0x10)` 是 0–9 多位值，可能同时亮多个（ROM 行为）。
6. **四台归档机型（MORINO/MOTHRA/UMINO/GENJINTCH）—— 2026-12-03 起重新纳入八槽**
   - ROM 已灌进槽 4–7 并真机启动，皮肤/图标/点阵都对。
   - **图标段已实测**：这四台的 ROM **从不写** 34/36/38/155/157/159 六个字节
     （`probe_iconseg` ever-OR 全 0），只写 byte 16 与 byte 137 ——和 P1 家族一致。
     SVG 里的 `34_0/36_0/...` 只是**面板图元 id**，皮肤按它们隐藏，但段表按 16/137 填。
   - **仍未孵出**：MORINO `M004` 随 SKIP/ASSIST 推进（C→6→7）但停在蛋；
     MOTHRA RAM 全 0、`pc=0x180` 待机循环、`SKIP 30` 后毫无变化。
     下一步用 MAME 对照（`<workstation>\mame`，zip 未解压）。
   - 旧的「`rom_screen()` CLOCK 判据要 `M(0x003)==0xF && M(0x211)==0`」和手工槽位
     一并删除（模拟分支整套删了），不要再按那条判据改固件。
   - `M(0x211)` 不是常量：P1 孵出后 6、蛋阶段 0，MORINO 一直 0。别拿它当「是否孵出」。
7. **SHELL 配色不在菜单里**：14 种外壳色仍定义在 `SHELLS[]`，但皮肤位图自带外壳，
   `apply_shell()` 只影响残留对象（屏幕底色 / rim / well）。属设计移除，不是 bug。
8. rc3/rc4/rc5/rc7 的网格方案都被否决过，最终「四边封口 + 3% 实线」是当前口径，改动前先确认。
9. **台架命令的坑已修**：菜单打开时曾经跳过 `console_poll()`（发 `MENU` 之后所有命令都读不到、
  USB FIFO 填满把主机写操作堵死）；`AC` 分支曾经把 `ACT` 当参数吃掉。现在 console 一直在线。

---

## 11. 探针工具（`<workstation>\tama-probe`）

`probe_shot.exe <rom> <script>`（`run/press/tap/dump/clock/ev`）、`probe_anim.exe`、`probe_trace.exe`
（需 `-DDG_MEM_TRACE=1`）、`vshow.py`（VRAM→ASCII）。
编译：`gcc -O2 -I firmware\tama-passport\main\core <src> digimon_core.c`（gcc 在 `<workstation>\w64devkit\bin`）。
1 条指令 ≈ 0.077 ms ROM 时间；70 ms ≈ 900 步。

`mor_hatch3.scr`（dump 名 `hh0..hh6`）跑 Morino 的设时→等待序列，关键字节：

| dump | M003 | M004 | M009 | M211 | 画面 |
|---|---|---|---|---|---|
| hh1 | 0 | C | 8 | 0 | 树 + 蛋（宠物界面） |
| hh2 | F | 7 | 8 | D | 设时/缩略图 |
| hh3/hh4 | F | 6 | 8 | D | 同上 |
| hh6 | 0 | C | 8 | 6 | 宠物界面 |

真机同一时刻是 `M003=F M211=9 M004=6/7`，**M211 对不上任何一行**，见 §10.6。

`p1_screens.scr` 是 P1 的对应脚本（dump 名 `wp0..wp4`）：设时界面 M003=0 M004=F、
宠物 M004=0/0xE、时钟 M004=B。同样没有稳定的单字节判据。

---

## 12. 红线

- **COM6 不要碰**；COM4 可刷。开刷前确认没有残留的 powershell 脚本占着端口。
- **只刷 app `0x10000`**，不整片刷 `0x0`（会清 NVS/存档）。
- 刷皮肤只写 `0x250000 + idx*0x25800`，写完 `ROMBOOT` 重载。
- 刷完核对 `Wrote N bytes` 与 hash。
- 改固件/皮肤后同步本文件；**别用 `Set-Content` 写它**（见 §7 坑三）。

---

## 13. 性能体检（V1.0-rc4 实测，`PERF`）

dev kit 上 10 秒窗口（约 573 帧）：

| 指标 | 值 | 说明 |
|---|---|---|
| 帧周期 | **20.5 ms** | gap 最大 20.5 ms，没有长停顿 |
| 主循环忙 | **1.26 ms/帧** | 占 20 ms 预算 6 % |
| 最坏帧 | 3.5 ms | 启动首帧除外（6.2 ms） |
| 超预算帧 | **0** | 整个窗口没有一帧超过 20 ms |
| 模拟段 | 0.70 ms | 655 OSC1 ticks |
| `console_poll` | 0.13 ms | 32 次 `fgetc` |
| LVGL 锁丢失 | **0** | 画面不会因为抢不到锁而晚一帧 |
| 重绘 | 112 次/573 帧（20 %） | 脏行重绘，符合 ROM 动画节奏 |

**试过又回退的**：`FRAME_MS` 20 → 16（62.5 fps）。帧间隔确实变 16.4 ms，但主循环与 LVGL 的
20 ms 刷新周期错拍，**锁丢失从 0 涨到 9 次/10 秒、最坏帧 3.5 → 11 ms**，观感更差，已回退。

### V1.1.4 八台实测（2026-12-04，干净窗口）

每台：`ROMBOOT n` → 14 s 预热 → `PERF`（清零，把 ROMBOOT 自己的同步存档排除掉）→ 40 s → `PERF`。
窗口 2283±3 帧（约 48 fps），`FRAME_MS` 仍是 20。

| 槽 | 机型 | total | busy | max | gap | over | sim | con | miss |
|---|---|---|---|---|---|---|---|---|---|
| 0 | P1 | 21038 | 1038 | **3951** | 20390 | 0 | 645 | 124 | 0 |
| 1 | P1J | 20939 | 939 | **3842** | 20379 | 0 | 607 | 122 | 0 |
| 2 | P2 | 21115 | 1115 | **6365** | 20415 | 0 | 652 | 123 | 0 |
| 3 | ANGEL | 21309 | 1309 | **7616** | 20495 | 0 | 882 | 129 | 0 |
| 4 | MORINO | 21118 | 1118 | **3825** | 20497 | 0 | 756 | 120 | 0 |
| 5 | MOTHRA | 20732 | 732 | **6461** | 20396 | 0 | 439 | 80 | 0 |
| 6 | UMINO | 22574 | **2574** | **10385** | 20393 | 0 | 1987 | 138 | 0 |
| 7 | GENJINTCH | 20737 | 737 | **5616** | 20398 | 0 | 433 | 81 | 0 |

- 单位全是 μs。`total`/`busy`/`sim`/`con` 是每帧平均，`max`/`gap` 是窗口内最坏值。
- **UMINO 是唯一明显偏重的**：`busy` 2.57 ms（12 % 预算），`sim` 1.99 ms 全是 ROM 自己的指令密度，
  不是固件的锅；`max` 10.4 ms 仍在 20 ms 预算内。
- V1.1.3 同口径（含 ROMBOOT 的同步存档，所以 `max`/`gap` 被污染成 35–95 ms）：
  `docs/shots/perf-all-roms.log`。V1.1.4：`docs/shots/perf-all-roms-v114.log`。
## 14. 功能清单（V1.0-rc4 口径）



| 预期功能 | 状态 | 备注 |
|---|---|---|
| 三键短按（A 选/B 确认/C 取消） | ✅ | 最短按住 70 ms |
| 长按 C 3 s 开设置面板 | ✅ | `MENU_HOLD_US` |
| 面板 7 行（含 SET CLOCK） | ✅ | `menu10.png` |
| 长按 A → A+C（时间设置） | ✅ 启发式 | 画面静止判据；`BTN` 注入与真机都验过 |
| SET CLOCK 显式入口 | ✅ | 关面板 + 注入 1.5 s |
| ROM 切换（4 槽 + 空槽灰显） | ✅ | `romlist4.png` |
| ROM 上传 / 删除 | ✅ | `ROMIN` / `ROMDEL` |
| 自动存档 + SAVEOUT/SAVEIN | ✅ | 三槽 round-trip 实测 3/3（rc2） |
| ROM 下载（ROMOUT） | ✅ | 12288/12288 B，CRC 5c864cb1 与表相符（rc3 实测） |
| 本地网页工具（ROM + 存档 + 状态） | ✅ | `tools/tama_studio.html`，自检 13/13 |
| PLAY TIME 计时 / 两步清零 | ✅ | |
| SKIP TIME 快进 | ✅ | OFF/5M/30M/1H/2H |
| 亮度 9 档 | ✅ | |
| 音量 11 档（默认 20%） | ✅ | |
| 自动关屏 6 档 | ✅ | |
| HUD（ROM 名 + 电量） | ✅ | |
| NO ROM 提示 | ✅ | |
| 背景 ZOOM | ✅ | |
| 图标层跟随缩放 | ✅ | |
| 外壳配色 14 色 | ➖ 移除 | 皮肤位图自带外壳（§10.7） |
| 四台模拟机型 | ➖ 归档 | 不再适配（§10.6） |

---

## 15. 发布记录

### V1.0.0 · 2026-11-11 · FoloToy 社区首发

| 项 | 值 |
|---|---|
| 项目 | 拓麻歌子三代合集 / Tamagotchi: Three Generations |
| `projectId` | **2210** |
| `revisionId` | **5373** |
| slug | `community-55af566b` |
| 状态 | **pending（待审核，尚未公开）** |
| 固件 sha256 | `f1dc78193a729dc77ee839eb381dedd598d38c49f27588edce6a537080108ba5`（3,039,232 B，与本地一致） |
| 凭据 | `<workstation>\.folotoy-publisher`（仓库外，不进版本库） |
| 发布包 | `<workstation>\Desktop\dsh sth\aip-tama\release\aip-tama-v1.0.0\` |

- 授权方式：官方一次性授权码 `authorize --code-stdin`，`scope=create_once`，已用尽；
  再要更新需重新申请授权码。
- 素材：封面 + 3 张玩法图（均 1152×1536 3:4，逐张打开确认过是成品）；中英简介与使用方法
  分开提交，首次发布 changelog 留空；标签 `family`（服务端只提供这一项适用）。
- 使用方法里带了网页工具的网盘地址
  （`pan.baidu.com/s/1wPWE5Ib3YcXJaOoWyL7k3A?pwd=67uw`，提取码 67uw）。
- 复查 `projects` 确认 `firmwareSha256` 与本地固件一致、`publishedRevision` 仍为 null。
- **注意**：`pending` 不等于已公开，审核通过前不要对外说"已上架"。

---

### V1.1.4 · 2026-12-04 · FoloToy 社区更新（待审）

| 项 | 值 |
|---|---|
| 项目 | 拓麻歌子七合一 / Tamagotchi: Seven in One（原「拓麻歌子模拟器」） |
| `projectId` | **2210** |
| `revisionId` | **7656** |
| slug | `community-55af566b` |
| 状态 | **pending（待审核）**；`publishedRevision` 仍是 5373（V1.0.0），玩家端未变 |
| 固件 | `tama-passport-V1.1.4.bin` 3,653,632 B，sha256 `fea52db7b5ab033ad8eb562960417b91f7190af202f88324400c2cb861b3c2ba` |
| 发布包 | `<workstation>\Desktop\dsh sth\aip-tama\release\aip-tama-v1.1.4\` |

- 授权：`update_once`（projectId 2210），一次性码已兑换，凭据 `<workstation>\.folotoy-publisher`（仓库外）。
- 提交脚本 `tools/community_submit.py`：`--preview` 只打印字段与哈希，正式跑走 `submit --project-id 2210 --auto`。
- 素材：封面 + 4 张玩法图（gallery-4 是八台真机截图重排的 3:4 版），逐张打开确认；分类 games，标签交服务端判断，未手工传。
- 文案：简介/使用方法/更新日志中英分开提交，changelog 只写 V1.1.4；按键名统一按设备丝印写「上键 / 下键 / OK」，不再用左中右。
- 复查：`projects` 返回 `revisionId=7656 status=pending`、`firmwareSha256` 与本地一致、`submissionResult` 已落地。

---

## 16. 发布包（V1.1.4）

V1.1.4 的两个包在 V1.1.3 基础上重打（固件换成 V1.1.4），**没有上传**。位置在 release 根目录下，一次发布一个子目录：

| 目录 | 内容 |
|---|---|
| <workstation>\Desktop\dsh sth\aip-tama\release\aip-tama-v1.1.4\ | 本地完整包（四件套 + 封面 + 社区文案 + SHA256SUMS），17 个文件 5,276,609 B |
| <workstation>\Desktop\dsh sth\aip-tama\release\aip-tama-v1.1.4-github\ | GitHub 公开树，610 个文件 3,214,219 B，两次提交（`e3178c1` v1.1.3 → `dade6df` v1.1.4，分支 main，无远端） |

本地包清单：FoloToy-AI-Passport-full.bin 3,653,632 B（刷 0x0，八张皮肤，ROM 区全 FF，app 段是 V1.1.4）、
FoloToy-AI-Passport.bin 897,632 B（刷 0x10000，V1.1.4）、tama_studio.html 45,923 B（data:image 计数 0）、
source-and-tools.zip 316,169 B / 82 entries、README.md 3,453 B、SHA256SUMS.txt 1,520 B（16 条）、
docs/cover/（cover + gallery-1..4，均 1152×1536）、docs/community/（中英简介/使用方法/更新日志 6 份）。

公开树脱敏规则（务必遵守，改动后重跑）：<workstation> → %USERPROFILE%、
<workspace>\tama-passport → <repo>、<workspace> → <workspaces>。
当前 0 命中、0 个 *.bin/*.exe/*.565。

mk_full_bin.py 的皮肤参数：--skin N=FILE 传八次（docs/ui-m1/skins/{P1,P1J,P2,ANGEL,MORINO,MOTHRA,UMINO,GENJINTCH}.565）。
注意 P1 / P1J / P2 三个 .565 **字节完全相同**（gen_skins2.py 的 MODELS 表三行共用源 SVG 与玻璃色），
所以对外口径是「七台机型」，不是八台。

发布前待办：GitHub 建仓库并加远端 → git push 走代理 127.0.0.1:2000 且带 -c http.version=HTTP/1.1；
FoloToy 社区需要重新申请授权码（v1.0.0 那次 create_once 已用尽，本次是 update）。

## 拍壳（shell tap）落地记录 — 2026-12-05

### 已实现（刷入 COM5，镜像 905,872 B）

1. **检测层**：`knock_task` 读 20 ms PCM 块，`peak >= max(900, floor*3)` 且距今 ≥350 ms 判为一次敲击。
   floor 只降不升（`(peak<floor*2)` 会给键盘建地板，实测 25 s 内 76→152，已改）。
   播放期用块峰值 ≥200 设 30 ms 抑制窗，否则 `self=273/273` 把麦克风永久捂死。
2. **注入层**：`dg_tap_burst/dg_tap_set_mask/dg_tap_service`，脉冲在 `dg_step()` 内按 OSC1 计数，
   **不能 `vTaskDelay`**——原 TAP 命令阻塞 30 ms，`dg_step` 停摆，ROM 根本没在执行。
   `DG_TAP_WIDTH_DEF 400`（低电平 ~12 ms 游戏时间）、`DG_TAP_GAP_DEF 800`。
3. **选线层**：`TAPM <mask>`，A=4 / B=2 / C=1 / K0 bit3=8。
4. **门控层**：`TAPG 1` 只在 `VRAM[137] bit0`（? 框）或 `RAM[0x4B]==0xF` 时注入；`rom_load` 里 MORINO 自动开，其余七台关。
5. **两段式**（本轮新增）：`0x032A callz 0018` → `0x032B fan B,0x6` → `0x032D jp nz,03CC`，
   **`0x03CC` 必须先有按键才进得去**。故消费块改为：先 `dg_tap_set_mask(0x4); dg_tap_burst(1)`（A 选中），
   300 ms 后 `dg_tap_set_mask(0x8); dg_tap_burst(16)`（16 次拍壳）���
6. **已验证**：`TAP 1` 后 `RAM[0x26]=4`；`TAPM 8` + `TAP 16` 后 `RAM[0x80]` 被消费；`POKE 5C 6` 能改画面。
7. **未打通**：完整「? 框亮 → 拍壳 → 捕食者退场」链路没有一次真机成功。

### 三个 subagent 的硬结论

- **`RAM[0x49]` 恒为 0**：唯一递增点是 `0x03BC`（事件 8 处理程序，靠 `ldpx` 从 0x48 自增到 0x49）。
  事件 8 要求 `RAM[0x09]==0xF`，而 `0x09` 全 ROM 没有 inc/add，**永远到不了 F**。
  → `0x0F8C cp M[0x49],M[0x3C]` 永不成立 → **`SKIP` 再久也不会有捕食者**，这是设计死代码，不是移植 bug。
- **`0x0F25 call 00DF` 要求 `RAM[0x5D]==0xD`**：真机 `0x5D` 不是 D，整段分钟链（`0x40 += 0xC` → `0x1F++` → 事件 6）根本没执行。
- **`0x09EB`（4B 清零）是死代码**：`0x0829` → `0x02CC` 返回的帧号 `0x76` 恒为 1（`0x0128` 每拍写 1），
  `0x09E9 cp A,0` 永远为假，跳 `0x09EE ld M(X),0xF` 把 4B 写回 F。
- **拍壳成功分支（`0x03E7-0x03EB`）不改 4B**，只恢复 `0x5D`、调 `0x03BA` 换造型、ret。原机靠 `0xA0` 切帧回宠物画面。
- **`0x40` 的 bit3 在 `0x017C and B,0x7` 被掩掉**，拍壳信号进不了键值；`0x0A44` 是独立轮询器。

### 未决疑点（下一轮先验这个）

`0x0334 pset 0x0D` 紧接 `0x0335 jp 0DB7`，而 `0x0DB7` 里是 `ld X,0x4B; ld M(X),0xF`。
**推测**：`pset 0x0D` 改写 X 页寄存器，`0x0DB8` 实际写的是 `RAM[0xD4B]`，不是 `RAM[0x04B]`——
这能解释「`POKE 5C 3` 有时候让 `PEEK 4B` 变 F、重启后又不变」的全部矛盾。
验证方法：给固件加一条能按页读写的命令（`PEEKP <page> <addr>`），或直接在 `0x0DB8` 下断点看 X 的高位。

### 调试命令（发版前全部摘掉）

`POKE / PEEK / WATCH / DRIVE / BENCH / MIC / TAP / TAPM / TAPG / KTH / KNOCK / AUTOH / AUTOHR / SAVE / QFORCE`

### 文档

- `<workspace>\tama-passport\docs\PROBE-shell-tap-final.md`（11,204 B）— 结论与三重证据
- `<workspace>\tama-passport\docs\PROBE-shell-tap-line.md`（27,806 B）— 反汇编控制流
- `<workspace>\tama-passport\docs\PROBE-shell-tap-sim.md`（18,134 B）— 模拟器探针
- `<workspace>\tama-passport\docs\PROBE-shell-tap-web.md`（24,803 B）— 手册与硬件
- `<workspace>\tama-passport\docs\PROBE-shell-tap-flow.md`（20,315 B）— 退出链路
- `<workspace>\tama-passport\docs\PROBE-predator-timer.md`（23,848 B）— 计时器
- `<workspace>\tama-passport\docs\ANGEL-PLAYBOOK.md` — 可复用手册

## 捕食者玩法收口 — 2026-12-05 16:0x

### 一、推翻旧结论的三条硬证据（真机 + 全表反汇编）

1. **`0x09EE` 写的不是 `RAM[0x4B]`。** 指令序列是 `0x09E8 B4B ld X,0x4B` →
   `0x09E9 DC0 cp A,0x0` → `0x09EA 6EE jp z,09EE` → `0x09EB E20 ld M(X),0x0` →
   `0x09ED B05 ld X,0x05` → `0x09EE E2F ld M(X),0xF`。`0x09ED` 先把 X 换成 **0x05**，
   所以 `0x09EE` 写的是 `RAM[0x05]=F`。旧文档「每帧把 4B 写回 F」是把两条指令读串了。
   真机 `PEEK 4B` 恒为 F 另有来源（`0x0DB8`），不能据此判定捕食者在场。
2. **`0x0F8A` 是彻底死代码，两条路径都到不了：**
   - `RAM[0x09]==0`：`0x0F1F/0x0F20 jp z,0F25` → `0x0F25 call 00DF` → `0x0F26 jp nz,0F40`
     （00DF 返回非零）→ `0x0F45/0x0F46/0x0F47 jp z,0F78` → `0x0F78 call 0FF6` → `0x0F79 jp c,0F7C`
     → `0x0F7C` 比较 `0x15<3` → 跳 `0F8A` 之前先返回；
     若 00DF 返回零则走 `0x0F27-0x0F3C`，直接进 `0x0F96/0x0FE9`。
     实测把 `0x09/0x15/0x4A/0x49/0x3C/0x5C` 全部按需 POKE 后，`PEEK 5C` 连续 50 次全 0。
   - `RAM[0x09]==F`：`0x0F23 E08 ld A,0x8` → `0x0F24 0EF jp 0FEF` 直接写事件 8 并返回，
     **根本走不到 `0x0F8A`**。
   两者互斥，因此 `0x0F8C cp M[0x49],M[0x3C]` 永远不会执行——这是 ROM 设计死代码，不是移植问题。
3. **真机 `RAM[0x09]` 是「生长计数」，不是模式号。** 唯一写入链是
   `0x0CD5 B08 ld X,0x08` / `0x0CD7 B09 ld X,0x09` → `0x0CD8 4E4 call 0CE4`，
   而 `0x0CE4 cp M(X),0x0 / jp z / add M(X),0x1 / jp nc / ld M(X),0xF` 是「逐分钟加一，满 F 锁死」。
   真机实测 `0x09=8`，`POKE 09 0` 后 1.5 s 内被自增回 8，`POKE 09 F` 后稳定为 F。

### 二、采用的方案：固件侧点阵叠加

既然 ROM 的捕食者链路不可达，就在扫描层自己画一个，和 ROM 原画同分辨率（1 点 = 1 格）：

- `digimon_app.c` 新增 `s_pred_art[DG_PRED_H]`（8×8 空心骷髅脸 + 锯齿嘴），
  `pred_dot(r,c)` 只读 `s_pred_on`；
- `lcd_sample()` 里 `if (!on && pred_dot(r, c)) on = 1;`，捕食者直接进影子缓冲，
  出现/消失都走原有脏区重绘，不需要额外管线；
- `s_pred_on` 仍由固件捕食者时钟置位，敲击消费分支 `s_pred_on = 0` 清的也是同一个变量，
  所以「拍壳 → 怪物退场」是一条链路。

### 三、敲击灵敏度（本轮修正）

旧版 `KNOCK` 实测 `fire=18 / 12 s`，安静时也触发——单点 ADC 瞬态就能过 900。改为：

- `knock_task` 在块内额外统计 `loud`（样本绝对值 > 400 的个数）；
- 触发条件加 `loud >= 6`；真敲（实测 peak 920）振铃几十个样本，环境噪声实测 `MIC 2000ms peak=125`，
  两者区分度足够；
- `KNOCK_DEBOUNCE_US` 350 ms → **500 ms**；
- `KTAP` 日志追加 `loud=` 字段，便于现场调参。

### 四、首次访问提前

`PRED <sec>` 默认 180 s，但新刷机要等三分钟才见第一次。改为：时钟首次装载时用
`min(period, 30 s)` 作为首发间隔，之后按 `PRED` 周期走。`PRED 0` 关闭。

### 五、真机验证（本轮截图证据）

| 状态 | GATE | 画面 |
|---|---|---|
| `PRED 6~8` 到点 | `icons=90 pred=1 pev=1` | 宠物左侧出现 8×8 骷髅脸 |
| `PRED 0` + `TAP 1` | `icons=80 pred=0` | 骷髅脸消失，只剩宠物 |
| 环境噪声 | `MIC 2000ms peak=125 mean=31` | 不触发 |

### 六、宠物死亡后的复活流程（用户口述，2026-12-05）

宠物死亡后：**长按 A 发送 A+C，然后按 B 重新进入孵化**。

> 说明：`A+C` 是长按 A 的同时按 C（低功耗/菜单组合键），松手后再按一次 B 选「重新孵化」。

## 麦克风误触成 B 键 — 2026-12-05 20:3x

### 症状（用户原话）

「只要麦克风那里有震动或者声音，就相当于按下 B 键」；宠物死后重新孵蛋，
「一直做蛋和时钟界面来回跳」。

### 根因

`digimon_app.c` 的敲击消费分支（原 4297 行）在 `dg_ram(0x4B) == 0x0F` 时执行：

```c
dg_tap_set_mask(0x2);
dg_tap_burst(2);          /* 两个 K0 bit1 脉冲 = ROM 眼里的 B 键 */
```

这段是早期想让 ROM 自己退出捕食者画面（`0x0BEF cp B,0x2`）留下的。问题在于
**`RAM[0x4B]` 在正常画面上恒为 0x0F**——真机 `PEEK 04B` 连采 8 次全是 F。
于是每次检测到敲击（任何声音/振动，`peak >= 900` 且 `loud >= 3`）都会往 ROM 塞
两个 B 键脉冲，ROM 随即切换画面：蛋 ↔ 时钟设置，看起来就是「乱跳」。

### 修法

整个 ROM 注入分支删掉，敲击只做固件自己的事：

```c
s_knock_evt--;
s_knock_fire++;
s_knock_clear++;
s_pred_on = 0;
```

捕食者是固件点阵层自绘的，退场不需要 ROM 配合。`s_knock_settle_us` 及其 300 ms
后的 `dg_tap_set_mask(0x8) + dg_tap_burst(16)` 也一并删除，变量保留未用。
`TAP`/`TAPM` 调试命令仍然走 `dg_tap_*`，不受影响。

### 验证

- 刷机后 `PEEK 04B` × 8 = 全 F，不再有 B 键注入；
- 连拍 4 张（间隔 0.9 s）`sha256` 完全一致，画面静止；
- `KNOCK` 读数 `fire=3 clear=3` 只统计，不再改 ROM 状态。

### 顺带发现（未改）

- `RAM[0x4A]` 真机稳定为 `0xC`（bit3 置位）。反汇编 `0x0CC5 fan M(X),0x8`
  决定 `0x0CB0` tick 处理走时间计数（`0x0CC7`）还是生长推进（`0x0CD0`，
  即 `call 0x0CE4` 推 `RAM[0x08]`/`RAM[0x09]`）。`POKE 4A 4` 能保持，
  但画面无变化，推测这条 tick 路径由 ROM 内部定时器触发、与显示无关。
- `RAM[0x09]` 同时被 `STATE` 当成 `mode` 打印，`POKE 09 1` 会让
  `STATE mode=1`，但画面不变——它不是显示模式选择器。
- 蛋阶段的 `VRAM[112..159]`（`0x270–0x29F`）内容会在几十秒里整体换一批，
  换完即稳定；对应屏幕上的两团像素，判断是蛋的孵蛋动画帧，不是渲染故障。
  （截图工具在 LVGL 刷新中途读 GRAM 会撕裂，固定出现在 y≈118，重拍即可。）

### 真机验收（20:43，用户口述 + 串口读数）

用户原话：「有个方形的骷髅脸，敲一下就消失了。」

| 项 | 读数 |
|---|---|
| 出现 | `GATE icons=90 painted=90 pred=1 pev=2` |
| 敲击 | `KNOCK fire=67 clear=67 drop=3 self=140 peak=105 floor=62 min=700` |
| 结果 | `pred=0`，`icons` 回 `80`，骷髅脸消失 |

- 麦克风链路（`knock_task` → `s_knock_evt`）与消费链路（`s_pred_on = 0` → 点阵重绘）**全部真机走通**，
  且不再向 ROM 注入任何按键；
- 门限现场调为 `KTH 700`：真敲历史峰值 920，环境噪声 72~125，中间留了三倍余量；
- 验收后节奏恢复 `PRED 180`，下次出现 179 s 后。

> 截图 `docs/shots/live-on.png` 与 `live-off.png` 只拍到 ROM 自己的画面，没拍到骷髅脸——
> 截图读 GRAM 的时机总落在 `pred` 切换或 ROM 刷新之间。骷髅脸的存在依据是用户目视 +
> `GATE pred=1`，不再用截图做判据。

## 15. V1.1.1 发版（2026-12-05 22:05）

版本号写入 `firmware/tama-passport/version.txt`（`1.1.1`），镜像 `0xDD570` = 906,608 B。

| 项目 | 内容 |
|---|---|
| 里程碑目录 | `<workspace>\tama-passport\milestones\2026-12-05_v1.1.1-clean-tap\` |
| 可烧写 | `tama-passport-V1.1.1-app.bin`，sha256 `0105f878…1823b` |
| 分发副本 | `<workspace>\tama-passport\dist\tama-passport1.1.1.bin`（哈希同上） |
| 文档 | `README.md` 八节，含「自绘已删、只留敲击链路」的说明与观察入口表 |
| 截图 | `screenshots\` 五张（clean-on / clean-pet / pred-on / pred-off / restored） |
| 源码包 | `source-and-tools.zip` |
| 校验 | `sha256.txt` 八行，全部回读一致 |

**相对 V1.1.0 的改动**：`s_pred_art[]`、`pred_dot()`、`lcd_sample()` 里那行叠加全部删除，
点阵上一个自绘像素都不留；敲击链路（麦克风检测 → `s_knock_evt` → `s_pred_on = 0`）原样保留。
观察敲击是否生效只剩三个口子：`?` 框（icons bit4）亮灭、`GATE pred=pev=`、`KNOCK fire=clear=drop=self=`。

发版前把 `rom_apply_patch()` 关掉（`if (0 && s_model->name && strstr(s_model->name, "MORINO"))`）。
函数本体保留，注释里记着为什么关：事件 8 能被 patch 唤起来（`RAM[0x148]` 0→F、`RAM[0x14B]`
被消费回 0），但 ROM 的绘制 `0x00F3` 在空闲帧循环里会把 VRAM 画成全黑。

**这一版的功能边界**（写进 README，别自己骗自己）：拍壳能触发、能计数、`?` 框会灭，
但屏幕上不会出现任何固件画的捕食者。真正的 ROM 原生捕食者还差 `RAM[0x14A]` bit3 自锁
与四道状态门槛（见 §14）。
