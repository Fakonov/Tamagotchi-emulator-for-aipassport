# digimon-passport 历史 bug 与优化汇总（供 tama-passport 对照排查）

> 生成时间：2026-12-03 · 只读汇总，未修改 `<workspace>\digimon-passport` 任何文件。
> 来源：`PROGRESS.md`（round 1–130 + 2.1.7，5,954 行）、`docs/HANDOFF.md`、`docs/AUDIT-R2.md`、
> `docs/AUDIT-R3.md`、`docs/HANDOVER-2026-11-11.md`、`docs/METHODOLOGY.md`，
> 以及与文档结论逐条核对过的固件源码。
> **路径约定**：`main/xxx.c` / `core/xxx.c` 均相对 `firmware/digimon-passport/`；
> `PROGRESS.md:NNNN` 指该文件行号；`HANDOFF 坑N` 指 `docs/HANDOFF.md` §「必踩的坑」第 N 条。
>
> **tama 继承关系（决定了 A 组几乎全是"是"）**：`<workspace>\tama-passport\firmware\tama-passport\main\`
> 下是同一批文件的副本 —— `digimon_app.c`（191,621 B）、`dg_rom_store.c`（11,046 B）、
> `core\digimon_core.c`（124,303 B）、`main.c`、`digimon_segmap.h` 全部同名同构。
> 也就是说：**下面每一条带 `main/digimon_app.c:NNNN` 或 `core/digimon_core.c:NNNN` 的修法，
> 在 tama 里都是"同一个函数的同一行"**。只有 B 组（ROM 语义）与 C 组的 ROM 相关数字不迁移。

**关键基线数字（digimon 侧，实测）**：app 1,147,536 B（2.1.7）/ full 3,211,264 B；开机 `free heap=142,052`；
50.00 fps；`.bss` 10,400 B；LVGL 池 29,232 B；玻璃画布 pitch 6 = 70,272 B（pitch 7 = 90,944 B）；
存档 blob 1,304 B；NVS 24 KB（6 页）。

---

## A. 平台共性 bug（可迁移到 tama）

### A-1 串口 / 协议 / 控制台

| # | 症状（用户可见） | 根因（一句话+关键代码） | 修法（文件:行 或 代码要点） | 是否通用 |
|---|---|---|---|---|
| 1 | ROM 上传对着约一半的镜像必失败，回 `ROMBAD` | `strtol` 装进 32 位 `long`，CRC ≥ 0x80000000 触发 ERANGE 返回 `LONG_MAX`，与真 CRC 不等（`main/digimon_app.c:1220` 旧代码 vs `dg_rom_store.c:298` 的 `expect_crc != crc`） | 新增 `parse_unum()`（`main/digimon_app.c:1392`），ROMIN 的 len/crc 走它（`:1724-1725`）；实测真 CRC `0x833b4c8b` 由 ROMBAD 变 ROMOK（round 116） | 是 |
| 2 | 脚本一次性灌 32 KB ROM → `got != len` 上传失败；PC 工具却一直正常 | USB-Serial-JTAG 的 RX 环被一把推爆，无流控、无软件 ring buffer | 上传按 4 ms/行节奏发（`tools/audit/r2/romin_probe.py` 里已写死这条）；固件侧不改（round 116） | 是 |
| 3 | 网页「导入备份」弹「设备没接受这份存档」，设备却回了 `SAVE OK`，日志零 W/E | 网页 `sendRaw` 无流控，2,730 B 一口气推；设备 `con_getc()`=`fgetc(stdin)` 直读 64 B 硬件 FIFO，`SAVEBEGIN` 首行被顶掉 → `save_import` 只置 `started`（`main/digimon_app.c:1478`，提前 `break` 在 `:1505`），末尾打 `IMPORTTIMEOUT` | 网页逐行 `await sleep(12)`（`SAVEBEGIN` 后 +30 ms）；固件补 `W import: SAVEEND with no data (started=… got=…)` 与 `timed out (…ms…)`；`nvs_open` 失败回 `IMPORTFAIL`；`nvs_set_blob` 只在 `ESP_ERR_NVS_NOT_ENOUGH_SPACE`/`NO_FREE_PAGES` 时才 `nvs_erase_key` 重试；`load_slot()` 返回值不再丢弃（round 2.1.7，2026-12-03；真机复测未做，PROGRESS.md:5940 明确记录） | 是 |
| 4 | 网页点「断开」后页面彻底失去响应，只能关浏览器 | 先 `reader.cancel()` 再清 `state.port`，读循环重新 `getReader()`，`port.close()` 永久等锁 | 必须先置 `state.connected=false; state.port=null`，再 cancel（400 ms 兜底）→ `releaseLock` → close（800 ms 兜底）（HANDOFF 坑28） | 是 |
| 5 | 一关串口，设备就自己重启（`alive frame` 回 250），看着像固件崩溃 | USB-Serial-JTAG 的 DTR/RTS 组合：`DTR=0` 或 `RTS=1` 都复位；只有 `DTR=1,RTS=0`（esptool 的 idle）不复位 | 网页 `disconnect()` 改为 `SAVE` → `setSignals({dataTerminalReady:true,requestToSend:false})` → `port.close()`；命令行脚本未改，所以观测自重启必须保持同一条连接（round 91 五轮） | 是 |
| 6 | 网页读 `STATE` "读到了但不完整"，页面字段被切一半 | `con_printf()` 的 `char buf[192]`，而 STATE 整行 198 字符，正好切在 `age=` 的 `a` 上（DUMP 只 ~120 字符，从没暴露） | 缓冲加宽到 `char buf[384]`（`main/digimon_app.c:1413`）；以后再加长协议行要回头核对（round 64 / 坑25） | 是 |
| 7 | PC 工具「重置存档」按钮不删存档，反而存了一次盘 | `console_poll()` 是前缀链，`SAVE` 排在 `SAVEDEL` 前面先命中 | `SAVEDEL` 分支移到 `SAVE` 之前（`main/digimon_app.c:1895`），按"长前缀先匹配"（AUDIT-R2 §3.2 / round 116） | 是 |
| 8 | 串口打 `SKIP 120` 后屏幕冻住两分半，像死机 | 进度卡只在菜单路径里 `remove_flag(HIDDEN)`，命令路径 `label=NULL` 只改一个隐藏标签 | 显示/隐藏搬进 `rom_skip_minutes()`，`label==NULL` 也自造 `SKIP %dM` 标签（`main/digimon_app.c:575-599`）（坑29） | 是 |

### A-2 NVS / 存档 / 掉电

| # | 症状（用户可见） | 根因（一句话+关键代码） | 修法（文件:行 或 代码要点） | 是否通用 |
|---|---|---|---|---|
| 9 | 刷完机存档、ROM、皮肤全没了 | 整片镜像覆盖 `0x9000–0xF000`，NVS 被清 | 日常升级只刷 `0x10000`（`-AppOnly`）；分区表变过（v3）必须多刷一次 `0x8000`；只有救砖/换机才刷 `0x0`（HANDOFF 坑6 / HANDOFF:817-829） | 是 |
| 10 | 打完一场再看 `bouts` 又变回 0（真机丢计数） | 计数在打完那一刻变，滚动存档 60 s 才跑一次 | 主循环看门狗：`s_bouts_seen != dg_ram(0x099)` 立刻 `save_slot()`，日志 `battle counter %u -> %u, saving`；`save_slot()` 成功后重设基线，`load_slot()` 后 `s_bouts_valid=false`（`main/digimon_app.c:3933-3938`，round 86） | 是（任何"计数/进度类"状态） |
| 11 | `SKIP 2H` 完成后拔电重启，跳过的两小时白跳 | 跳过改的是 RAM，自动存档 60 s 才跑一次，而用户看到"卡住"第一反应是拔电 | 跳完立刻 `save_slot(s_rom_idx)`（`main/digimon_app.c:665`）（坑20） | 是 |
| 12 | 载入坏/跨架构存档后整机卡死，6 s 也不复位；慢速模式 tick 冻结 | `dg_state_load()` 里 `while (osc1_counter <= 0) { counter += 0; }`，blob 中 `osc1_div=0` 时死循环 | 加载后夹 `osc1_div ∈ [1×,16×]`、`osc1_counter` 非负（`core/digimon_core.c:2862-2863`，round 116 / AUDIT-R2 §3.4） | 是 |
| 13 | 主机工具读真机存档，字段整体错位、体重/年龄全乱 | 存档是 32 位 ABI 布局 memcpy：固件 1,304 B，x86_64 是 1,312 B（`rom` 指针 4→8 + `dg_sound` 的 `double` 对齐） | 主机侧 `memcpy` 按 **+4 字节**平移；探针 `tools/audit/r3/offsetof_probe.c`（坑33） | 是 |
| 14 | 退出设置面板时面板"慢动作收起"，像卡了一下 | `save_ui_settings()` 的 NVS commit 有 ~100 ms flash 停顿，夹在关面板与弹 SKIP 卡之间 | 把 commit 挪到跳过之后（坑22） | 是 |
| 15 | 掉电/拔电丢最近一段进度（最长 5 min） | 自动存档周期 5 min，窗口过长 | 自动存档 5 min → 1 min（round 104）；关键事件（对战计数、跳时、进卡片面板前）一律**立即** `save_slot()`（round 86 / round 92 补） | 是 |

### A-3 LVGL / 显示

| # | 症状（用户可见） | 根因（一句话+关键代码） | 修法（文件:行 或 代码要点） | 是否通用 |
|---|---|---|---|---|
| 16 | 屏幕边框突然变成亮蓝色 | `lv_color_hex()` 吃 **RGB888**，而画布缓冲是 RGB565：把 `0x6BCA` 这种 565 常量塞进样式 | 样式常量统一写 24-bit RGB888，源码里已留注释 `NOTE: the values above are 24-bit RGB888 for lv_color_hex()`（`main/digimon_app.c:239`）（round 56 / 坑8） | 是 |
| 17 | 开机屏只剩一片默认底色 `f7f7f7`，所有控制台命令 NO REPLY | pitch 8 的画布要 118,272 B，LVGL 初始化后 largest 只有 114,688 B，`heap_caps_malloc` 返 NULL → `digimon_app_start()` 返回 `ESP_ERR_NO_MEM` | pitch 8 → 7（90,944 B）→ 最终 6（70,272 B）；**大缓冲必须先量 `largest` 再 malloc**（round 67 / round 89 / 坑11） | 是 |
| 18 | 改 8bpp 后玻璃全黑；回滚版本每帧越界、整机卡死按键失效 | LVGL 9 的 `LV_COLOR_FORMAT_I8` + `lv_canvas_set_palette()` 渲染全黑；回滚时只改了类型没改分配大小（45 KB 缓冲按 RGB565 写 90 KB） | 放弃 I8 画布走 RGB565；**改缓冲类型必须连分配大小一起改**，改完先确认 glass 有输出（round 89） | 是 |
| 19 | 长按进 BATTLE 按 B，设备当场重启，且这局进度没存 | LVGL 池（`CONFIG_LV_MEM_SIZE_KILOBYTES=32`，实测 total 29,232 B）被 26 个控件吃爆；`lv_obj_create()` 池满**不报错返 NULL**，`menu_card_refresh()` 里 `lv_label_set_text(NULL,…)` → panic | 面板 26 → 10 个控件（每行 1 个 label）；**每个控件建完判空**，池满打 `only N of 8 rows fit the LVGL pool`；加 `lvgl_pool_log()`（`total/free/biggest/used/frag/max`）；进面板前先 `save_slot()`（round 92 补，固件 0xDA1E0→0xDA3A0=893,856 B） | 是 |
| 20 | 长按开菜单偶发卡一下 | 四处面板都是 `LV_OPA_90` + `shadow_width=12` + `shadow_opa=40`，而 `LV_DRAW_SW_SHADOW_CACHE_SIZE=0`：300×200 全做 alpha blend + 每像素距离算阴影 | 阴影 12→6 px、`OPA_40→25`；或 `LV_OPA_90→LV_OPA_COVER`；先拿仿真 `png_diff` 对比再定（AUDIT-R3 §3.3） | 是 |
| 21 | 每次刷新多花约 0.9–1.3 ms CPU（全屏 flush 时最明显，静态分析推算） | `esp_lvgl_port` 在 `disp_flush` 末尾无条件 `lv_draw_sw_rgb565_swap()`（`esp_lvgl_port_disp.c:739`），全画布 35,136 个半字逐个 load/rev8/store | `.color_format = LV_COLOR_FORMAT_RGB565_SWAPPED` + `swap_bytes=false`（`bsp_display_lvgl.c`）；**必须同改 `rounded_flush_event()` 的格式判断**，否则 30 px 圆角掩码静默失效、四角又变方（round 125 / AUDIT-R3 §3.1） | 是 |
| 22 | 靠屏幕四角的 UI 被削掉一角 | 显示接入层对**每次** flush 都套 30 px 圆角遮罩 | 只影响 `x>290 && y<30` 区域：关键元素避开这块（坑5） | 是（BSP 层） |
| 23 | 仪表盘图标变成一团黑；图标"粘"在上一状态、深色底板残留 | 亮态用实心剪影；`blit_slot()` 在样式 C 下把"玻璃底色"像素跳过（上一张点亮贴图的深色底板残留）；且 `render_lcd` 每次矩阵变化都置 `s_icon_stale=true`，8 槽全重贴，`s_icon_stale` 又优先于 `state==s_icon_state` 的短路 | 亮态改"深底+白色原图"；跳过改成从 `dg_backdrop` 写回背景色、每次贴图完整覆盖；`s_icon_stale` 只由**全量重画**置位；按 bit 选 `ICON_FILLED/ICON_OUTLINE`，只失效真变化的槽（`main/digimon_app.c:1069-1094`）（坑7 / round 93 十一轮 / round 125） | 是 |
| 24 | 从游戏切回空槽，`NO ROM` 字叠在一只死宠物上 | `render_lcd()` 一停，画布就冻在上一帧，没人擦 | `ui_rom_state_locked()` 里先 `glass_blank()` 再贴标签，并 `s_icon_stale=true` 让图标带以灭态重贴（`main/digimon_app.c:3492-3515`）（坑17） | 是 |
| 25 | RETAIL 主题下连续的点并成实心色带，看不到点之间的间隔 | 两个主题对"点亮格"画法不一致：CLASSIC = 6×6 亮块 + 右/下各 1 px `gap` 线；RETAIL（改前）= 整格 7×7 全涂点亮色，网格线只画在未点亮格上 | RETAIL 分支在点亮格上同样画 `edge_y \|\| dx == p - 1` 的 `gap` 线，两主题逐像素同构；顺带把 `tone[2]` `0x29C5`→`0x21A4`（压暗 6%），并把两处内联的"压暗 6%"收敛成 `dim565(v,num,den)`（round 121，固件 752,400 B） | 是（主题层） |
| 26 | 每个包含 backdrop 头的 TU 都报 `"DG_BACKDROP_H" redefined` | include guard 和高度宏**同名** | guard 改 `DG_BACKDROP_H_INCLUDED`（round 125） | 是 |
| 27 | 重生成背景后画面变灰块 | `tools/gen_backdrop.py` 是 R2 之前的版本，**仍输出 RGB565 70,272 B**，而固件按 I8 调色板下标读 | 只用 `tools/gen_backdrop_i8.py`（默认 dry-run 写 `_tmp/`，`--apply` 才覆盖）；生成器与固件格式必须成对维护（round 129） | 是（工具链同构） |
| 28 | 脏矩形改造后个别格子越刷越暗 / 顶部收边线被擦 | 样式 C 的格边界外 1 px 会把邻格二次压暗；`MAT_Y-1` 的收顶线是独立一块 | `dgp_cell` **只读背景图、不读画布**（重复画同一格幂等），`dgp_fill/top_line/cell` 抽成 `main/dg_glass_paint.h` 纯函数；主机测试 `src/glass_paint_test.c` 断言"增量画布"与"每步全量重算"逐字节相同（round 125 / AUDIT-R3 §5.2） | 是 |

### A-4 音频

| # | 症状（用户可见） | 根因（一句话+关键代码） | 修法（文件:行 或 代码要点） | 是否通用 |
|---|---|---|---|---|
| 29 | 整机完全没声音，但驱动/喇叭都正常；`SND active=0 freq=0` | ROM 自己的静音锁存 `M(0x17) bit3`（`0x0EDA` 的 `XOR MX,8`）；而 `dg_state_save` 整块 `memcpy(&g_cpu)`，锁存跟着存档走 → 重启又从旧存档恢复成 8 | 控制台 `SNDON` 清 bit3（或 `RAMW 17 0`）后**必须落盘一次**（60 s 自动存或 `SAVEOUT`）；`SND` 多打 `m17=`（round 91） | 部分：机制（外设锁存随 blob 往返）通用，地址不通用 |
| 30 | 每次息屏都刷两条 `E i2s_common: i2s_channel_disable(1262): the channel has not been enabled yet` | `esp_codec_dev_delete()` 内部的 `close()` 已经把两个通道停了，随后的 `audio_disable_i2s_channels()` 又停一次，驱动对"重复 disable"打 E 级日志 | BSP 新增 `s_i2s_on` 状态位并在四处维护：`i2s_full_duplex_init()`/`audio_prepare_i2s_reopen()` 的 enable、`audio_disable_i2s_channels()` 的 disable、`audio_delete_codec()`（只在 `s_opened` 时置 false）；`audio_cleanup()` 回滚路径也加 guard（round 121；round 125 真机未复发） | 是（BSP 层） |
| 31 | 极少数情况下唤醒后没声音，且没有第二次尝试 | `s_audio_asleep = true` 在 `bsp_audio_sleep()` **失败时也置位**（`main/digimon_app.c:3565-3568`），固件层认为已睡；失败路径可停在"`audio_delete_codec()` 成功、`es8311_force_sleep()` 失败"的半睡状态 | 未落地。建议：失败时置 `false` 并允许 5 s 后重试一次（与 wake 的重试对称）（AUDIT-R3 §3.6） | 是 |
| 32 | 连续打几场机内对战后偶发死机/重启，屏瞬黑、无 panic 文本 | 未定位。静态证据：`CONFIG_ESP_BROWNOUT_DET=y` 且电平 7（≈2.8 V，最敏感档）；无 `RTC_NOINIT`、无 coredump 分区；`CONFIG_COMPILER_STACK_CHECK_MODE_NONE` | 判别法：插 USB 打同样场次，不复现即坐实 brownout（降电平 / 限音量 / 换电池）；复现则查 panic。`tools/audit/r3/battle_repro.py` 已就绪（round 126） | 是（同板同电源设计） |

### A-5 时序 / 帧循环 / 看门狗

| # | 症状（用户可见） | 根因（一句话+关键代码） | 修法（文件:行 或 代码要点） | 是否通用 |
|---|---|---|---|---|
| 33 | 游戏时间比真机慢 2.7 倍 | 帧预算按"每帧 3000 条**指令**"设，但 `dg_step()` 是一次 `clock()` 调用，实测只有 **0.366 指令/调用**（HALT 空转）→ 3000 次/帧 ≈55k 指令/s，实时要 151k | `INSTR_PER_FRAME` 3000 → 8300（8300×50 ≈152k 指令/s）（PROGRESS.md:100-105，round 4） | 是（同一解释器结构） |
| 34 | 玩家反馈"游戏时钟越跑越快"，实测每天快 4.8 分钟 | 旧写法 `tick_target = now + TICKS_PER_FRAME` 从不扣回超推（快模式 0.22 tick/步、慢 6~7 tick/步，平均多推 **+2.85 tick/帧**）；且 `OSC1_HZ*FRAME_MS/1000` 是整型，655.36 截成 655（每天又慢 47 s），两个错互相抵消，拖到社区反馈才暴露 | `osc1_frame_budget()` 用 `esp_timer_get_time()` 差值算预算（`main/digimon_app.c:201`），`s_frame_rem` 存 1/1000 tick 余数、`s_frame_over` 存上一帧超推并在下一帧预扣，单帧上限 4 帧（80 ms）；`rom_skip_minutes()` 收尾三个量清零（round 128 / 坑54） | 是 |
| 35 | `SKIP 24H` 玻璃闪一下就没了，时间没跳（开机超 ~12.4 h 必现） | `dg_osc1_ticks()` 是 32 位、36.4 h 回绕；`target = start + total` 加法回绕后落到"早已过去"，循环一次都不跑 | 改成累加已跑 tick + 差值：`uint64 total`，`acc += (uint32_t)(now-last)`（`main/digimon_app.c:584`，`rom_skip_minutes` 头注释写明了这个 bug）（round 112 / 坑53） | 是 |
| 36 | `SKIP 5` 之后设备重启、`age` 回退，跳的时间丢了 | 让出粒度每 8 个 batch（64k 步）才 `vTaskDelay(1)`，5 min 档只有 6 个 batch，一次都轮不到 → 6.3 s 后任务看门狗复位 | 改 `if ((batch & 1) == 0)`：每 16k 步（≈0.05 s）让 1 ms，开销约 2%（2H 150 s → 153 s）；判据是串口必须有 `skip done: SKIP 5M at N steps`（`main/digimon_app.c:634`）（坑38） | 是 |
| 37 | `SKIP 2H` 要 3 分钟以上，用户以为卡死 | 原每 4096 步让 1 ms，浪费 95% CPU | 65536 步让 1 ms 并顺带刷进度（注释在 `main/digimon_app.c:625-633`）（坑21） | 是 |
| 38 | 想通过改 RAM 把时间"写快"→ 蛋永远不孵 | ROM 只在**自己的 tick 计数器跨过** `next_evolution_at` 时判定进化，直接改 stage/clock 无效 | SKIP 只能真跑：C3 ≈337k step/s ≈**1.26 s / 游戏分钟**（坑19） | 部分：机制通用，时间常数不通用 |
| 39 | 息屏后降频到 80 MHz 反而卡顿/唤醒画错 | 息屏时主循环仍在跑 `render_lcd`/`render_icons`/`battery_ui_update` 与 PCM 入队，每次 flush 还要拿驱动的 APB 锁 | `s_screen_off` 时跳过整块 LVGL 与 PCM；`dg_cpu_set(80)` 用 `portENTER_CRITICAL(&s_pwr_mux)` 包住；唤醒置 `s_pic_valid=false`/`s_icon_state=0xFF`/`s_icon_stale=true`/`s_force_batt=true` 强制全量重绘（round 119） | 是 |
| 40 | 熄屏后立刻按电源开关，丢掉一个存档窗口 | 自动熄屏只关背光/降频，不落盘 | 未落地。建议熄屏时顺手 `save_slot()`（1 次/熄屏，代价 20–100 ms 且发生在没人看屏时）（AUDIT-R3 §3.7） | 是 |

### A-6 ROM 存储 / 分区表 / 核心

| # | 症状（用户可见） | 根因（一句话+关键代码） | 修法（文件:行 或 代码要点） | 是否通用 |
|---|---|---|---|---|
| 41 | `roms` 分区根本不存在：`partitions.csv` 形同虚设，ROM 无处可存 | `sdkconfig.defaults` 里 `CONFIG_PARTITION_TABLE_CUSTOM=y` 那行被拼在一段 `#` 注释的末尾，被整行吞掉 → 一直用 IDF 内置 `partitions_singleapp.csv`（factory 1 MB、无 roms） | 确认 `CUSTOM=y`，并**校验产物**：`build/partition_table/partition-table.bin` 里必须真有 `roms @0x210000 size 0x5f0000`；改后布局 nvs 0x9000/0x6000、phy 0xf000/0x1000、factory 0x10000/0x200000（坑14） | 是（BSP 模板默认单 app） |
| 42 | ROM 上传中途掉线后，槽读成空、旧 ROM 也没了 | 若先写 header 再写数据，半截数据会被当成有效镜像 | **槽头是提交点**：先擦写 16 KB 数据、校验 CRC，最后才擦写头扇区（`main/dg_rom_store.c`）（坑16） | 是（tama 同一份 `dg_rom_store.c`） |
| 43 | ROM 没传完就开跑 / ROM 分区损坏 → 段错误 | 取指后直接 `dg_op_tbl[op]`，op 不受 12 位限制，`0xFFFF` 越界 61,439 项（`dg_init(NULL,0)` 后 step 实测两次崩） | `op = dg_rom_get_word(...) & 0x0FFF`（`core/digimon_core.c:2595`）（AUDIT-R2 §3.3 / round 116） | 是 |
| 44 | 改了固件，仿真里画面一点没变 | `idf.py build` **不重建** `FoloToy-AI-Passport-full.bin`，模拟器悄悄跑上一次的旧镜像 | 合并镜像统一走 `tools/mk_full_bin.py`（坑15） | 是 |
| 45 | 修好的 bug 在另一块板/另一个分支上又出现 | 核心在仓库里有 4 份拷贝；`digimon-cardputer` 那份连 `& 0x0FFF` 掩码都没吃上（仍是 `addr % size`） | 单一源码 + 定期 `diff`；移植分支必须从主线同步核心（AUDIT-R2 §3.7） | **是（重点）**：tama 已复制 `core\digimon_core.c`（124,303 B），必须与 digimon 主线对齐 |

### A-7 构建 / 发布 / 工具链

| # | 症状（用户可见） | 根因（一句话+关键代码） | 修法（文件:行 或 代码要点） | 是否通用 |
|---|---|---|---|---|
| 46 | 交付文件名 2.1.6，刷进去菜单却显示 2.1.5 | `version.txt` **不是 ninja 依赖**：只 `idf.py build` 不会重算 `PROJECT_VER`，`pack_app.py` 却按新版本号命名 | 改完 `version.txt` 必须 `idf.py reconfigure` 再 build，并解析 bin 的 `0x30` 偏移核对版本串；本轮真的生成过一个 1,146,816 B 的假 2.1.5（round 130 / HANDOVER-11-11） | 是 |
| 47 | 改 `sdkconfig.defaults` 完全没用（8 MB flash 没补、LVGL 池没变） | `defaults` 只影响"从零构建"；已有 `sdkconfig` 优先；且三类符号写法不同（普通 bool / choice 成员 / 派生字符串） | `defaults` 与 `sdkconfig` 同改；`LV_USE_CLIB_MALLOC` 写 `=n` 无效；flash size 属 choice，要写 `CONFIG_ESPTOOLPY_FLASHSIZE_8MB=y`（AUDIT-R2 §0.4 / round 114-116） | 是 |
| 48 | "编译成功、刷机成功"，但设备上 `STATE`/`AGES`/`RAM` 全部无响应 | 刷机命令跑的是**上一个** `0xD6B00`，新固件是 `0xD7030` | 刷完核对 `Wrote N bytes` 是否等于构建产物字节数，对不上就当没刷（round 64 / 坑26） | 是 |
| 49 | 迁到 D 盘后 `build_local.ps1` 每次 `BUILD_EXIT=2`；`idf.py` 拒绝构建 | 脚本硬编码 `<workstation>\digimon-passport`；`build/` 里缓存着旧项目路径 | 路径改 `$PSScriptRoot`；补 `ESP_ROM_ELF_DIR` 探测（手工拼 PATH 时没人设，链接后 OSError）；删掉 241 MB 的 `build/` 重建（round 129） | 是（tama 已同在 D 盘） |
| 50 | 还原了源文件、重新构建，`dist/` 里却还是改过的版本 | `Copy-Item` 保留 mtime，ninja 判定无需重编，`pack_app.py` 于是"keep already current" | 还原后 touch 一下源文件再编；用 sha256/字节数核对产物（round 129） | 是 |
| 51 | 用 PowerShell 批量改文档后整份中文变乱码且不可逆 | PS 5.1 的 `Get-Content -Raw` 按 ANSI 读，配 `-replace`+`WriteAllText` 回写就毁 | 改文本一律用 `edit` 工具或 python（`utf-8` + `surrogateescape` 保字节），不要用 `Set-Content -Encoding utf8`（坑30） | 是 |
| 52 | 仿真脚本写了 `MENU_ROWS = 7`，菜单早就是 5 行；门禁"一直 PASS"但一个字都没断言 | 23 个脚本各复制 90 行样板，抄着抄着就漂了；`dg_sim_wake.mjs` 按旧菜单走路，`AUTO OFF` 一直是 NEVER | 收敛成单入口 `tools/dg_sim.mjs --scenario=…`（只有一个截图入口），每个场景自带断言；菜单改行数必须回头改脚本（round 101 / round 119） | 是 |
| 53 | 仿真里上传 2,716 B 备份 `IMPORTOK`，真机同一条却失败 | sim 的 UART **不模拟 FIFO 溢出** | 这类问题只能真机验；sim 只验逻辑与画面（2.1.7 / 坑55） | 是 |
| 54 | 按 HANDOFF 跑 `pt-shot digimon` 截图，什么也没有 | 固件里没有 `shot_flush_cb`/`STRIPEND`/`SHOT`（`grep` 三样全空），工具等的是 `STRIP` 行 | 文档已过期：真机画面目前只能目视，要像素级证据得先给固件加一条 `SHOT` 命令（round 130） | 是（tama 同工具链） |
| 55 | headless 截图量出来的侧栏只有 187 px（应为 400） | 系统缩放影响 viewport 解释，DPI 会骗人 | 截图只核对布局关系，要真实尺寸用 `--dump-dom` 读 `getBoundingClientRect()`（坑31） | 是 |
| 56 | 网页能正常渲染，但所有按钮无反应、`?tab=` 不跳转 | `forEach` 回调里写了 `continue` —— 语法错误，整段 `<script>` 直接不执行 | 改完 JS 先跑 `node --check`（坑34） | 是（PC 工具） |
| 57 | 切到别的标签页回来页面像卡死 | `ResizeObserver` 盯 `body` + 回调里改 SVG 尺寸 = 自激死循环，主线程锁死 | 观察目标收窄到真正要量的容器（`#evoFlow`），回调里比较尺寸、没变就不重画（坑35） | 是 |
| 58 | `git push` 卡住超时 | 本机必须走本地代理，且 HTTP/2 会挂 | `git config http.proxy http://127.0.0.1:2000` + `http.version HTTP/1.1`（HANDOVER-2026-11-09） | 环境（同机同代理） |

### A-8 内存 / 崩溃

| # | 症状（用户可见） | 根因（一句话+关键代码） | 修法（文件:行 或 代码要点） | 是否通用 |
|---|---|---|---|---|
| 59 | 大块 `heap_caps_malloc` 返 NULL，功能静默消失（屏只剩底色） | LVGL 初始化后最大连续块只有 **114,688 B（112 KB）**，单笔超过这个数的分配必然返 NULL | 分配前先量 `heap_caps_get_largest_free_block()` 并打印；NULL 当错误处理，不要"顺手调大"（坑11 / round 67 的 `DIAG prealloc` 日志） | 是 |
| 60 | `.bss` 吃 51,384 B，开机可用堆偏小 | LVGL 自带 40 KB 静态池 | `CONFIG_LV_USE_CLIB_MALLOC=y` 换 libc malloc：`.bss` 51,384 → **10,400**，开机 `free heap=142,052`（round 116 / AUDIT-R2 §4.5） | 是 |
| 61 | 池满后某个操作直接 panic（Guru Meditation） | `lv_obj_create()` / `lv_label_create()` 池满**不报错返 NULL**，后续 set_text 解引用 NULL | 每个控件创建后判空；加池余量日志；关键路径先存档（round 92 补 / `main/digimon_app.c:2628` 附近的注释） | 是 |
| 62 | 电池上崩溃后完全查不到原因 | 固件只在 `app_main` 第一行打一次 `esp_reset_reason()`，一过启动就永久丢失；无 `RTC_NOINIT`、无 coredump 分区 | 未落地（用户决定先算了）。方案：`RTC_NOINIT` 记 reset reason + 启动计数 + 最小空闲堆 + 上一场计数，开机打印 + `RST` 命令读取（≈40 行、不改行为）（round 126） | 是 |
| 63 | 任务栈溢出时表现为"莫名其妙踩内存"，没有任何提示 | `CONFIG_COMPILER_STACK_CHECK_MODE_NONE`，`dg_task` 只有 4 KB | 打开 stack check，或至少给 `dg_task` 留足余量并周期性打印 `uxTaskGetStackHighWaterMark()`（round 126 表） | 是 |

---

## B. 纯 digimon 特有（与 tama 无关，列出但标注「不适用」）

| # | 事实 | 证据 | 结论 |
|---|---|---|---|
| B1 | 进化判定是**四个 nibble 逐个全等**（不是 `>=`），跨过那一分钟就永久丢失，ROM 还会把 next 写成 `0xFF`；`M(4A-4B)`/`M(4E-4F)` 是 **8-bit 二进制**，只有分钟是 BCD | round 61；`0x0596`（V1）/`0x059D`（V2/V3/V4）/`0x0594`（V1ES）；坑23 | 不适用 |
| B2 | 屏幕体重在 `M(56)` 个位 / `M(57)` 十位（两位 BCD，上限 99 g）；`M(68)` 是**种族基准体重**（Betamon=20 g），不是屏幕上那个数 | round 65；`src/probe_causal.c` 全 256 nibble 因果测试；坑32 | 不适用 |
| B3 | `0x1200` 的槽位顺序**不是**图鉴顺序：V1 实际 slot 9=Airdramon、slot 11=Numemon | round 68；`src/slot_dump.c`、`tools/gen_evo_rules.py` 的 `NAMES_V*`；坑36 | 不适用 |
| B4 | D-Link 协议：发起 = `M(0x08)` bit1；应答帧必须回 `~verdict`；`M(0x7A)` 四位全 `0xF` 才进动画；发送逐 nibble 位反转、接收要 `word=(word<<8)\|(word>>8)` | round 80/83/85；坑47-51 | 不适用（tama 若做联机需另逆向） |
| B5 | 宠物饿/睡/受伤时控制台 `KEY` 注入会被 ROM 忽略：`M(0x33)=3`、`M(0x05) bit0` 都会把交互挡在门外 | round 72-77/87；坑40/45/52 | 不适用 |
| B6 | 8 个功能图标是 ROM 真实驱动的 LCD 段，不是外壳丝印；图标带不是点阵的第 0/17 行，中间各有 2.4/2.5 格空白 | round 47；坑12/13 | 不适用 |
| B7 | 声音是 `M(0x17) bit3` 静音锁存 + `0x09F4` 发声子程序写 `0xF54`/`0xF74` | round 91 | 不适用 |
| B8 | SKIP 的成本是硬性的：C3 ≈337k step/s ≈1.26 s/游戏分钟；5M≈6 s、30M≈38 s、1H≈75 s、2H≈150 s | round 60 / 坑19/24 | 部分：常数不通用 |
| B9 | 菜单语义 A=下一行、B=改值/进二级、C=关闭/返回；长按 1.5 s 已到底 | `docs/HANDOFF.md` 工程约定 / AUDIT-R3 §6.1 | 不适用 |

---

## C. 优化（非 bug，可评估移植）

| 项 | 数字（实测/推算） | 证据 | 备注 |
|---|---|---|---|
| 固件体积（总账） | v2.0.1 1,033,536 B → v2.1.0 **747,920 B**（−27.6%）；round 114 先降到 885,984 B（−14.3%） | round 114 / round 116；HANDOVER-11-11 | 当前 2.1.7 因 12 张背景涨回 1,147,536 B |
| 砖墙贴图 ARGB8888 → A8 + 运行时 recolor | −49,152 B flash（源码 410 KB → 103 KB） | round 114 | 纯样式资产，tama 可照做 |
| LVGL 部件裁剪（关 30 项，保留 THEME_DEFAULT） | −92,516 B text | round 114 / AUDIT-R2 §2 | 只关 theme 仅 −4,848 B，保留是对的 |
| 两处 `sscanf` → 手写 `parse_num()` | −12,188 B | round 114 | 顺带修了 CRC 缺陷（A-1 #1） |
| 8 种未用像素格式关掉 | `.flash.text` 536 k → 437 k | AUDIT-R3 §2 | 只用 RGB565 / RGB565_SWAPPED / A8 |
| `dg_backdrop` RGB565 → I8（206 色） | −34,624 B，逐像素等价 | AUDIT-R2 §4.2 | 12 张背景时代价 12×35,648 B |
| LVGL 池 → libc malloc | `.bss` 51,384 → 10,400；开机 free heap 142,052 | round 116 | 见 A-8 #60 |
| `fill_audio` double → uint32 定点 | 0.5–0.8 ms/帧 + 6.7 KB 软浮点 | round 114 / AUDIT-R2 §2 | 8 个频率中 6 个逐样本全等 |
| 时钟环批量化 | host 42–48 → 21–23 ns/step（**2.08×**）；C3 只兑现 **1.42×** | AUDIT-R2 §3.5 / round 116 | SKIP 3：4.15 s → **2.93 s**；30 min：41.5 → **29.3 s** |
| 脏矩形 | 一次真重绘 1,440 µs → 典型 3 格 **47 µs**、100 格 194 µs | AUDIT-R2 §3.6 / round 125 | 真问题是"最坏单帧 ≈9 ms"（1.44+0.34+7） |
| 免 flush 字节交换 | 省 ≈0.9–1.3 ms/全屏、菜单开关一次 ≈2.6 ms（150 KB）（均为 R3 静态分析推算，非实测） | AUDIT-R3 §3.1 / round 125 | 必须同改圆角掩码的格式判断 |
| 玻璃遮罩调色 | `#A8B29E`/22% → `#96B08A`/30%，只改 `tools/gen_backdrop.py` 的 `FILM`/`FILM_A`，固件尺寸不变（1,112,672 B） | round 93 十二轮 | 纯生成器参数；换背景后要重调 |
| 图标带只重贴变化的槽 | 340 µs/次 → 仅真变化槽 | AUDIT-R3 §3.2 / round 125 | 与脏矩形是同一改动的两半 |
| 唤醒源降频 | LVGL tick 5 → 20 ms（200 → 50 次/s）；按键轮询 5 → 20 ms | round 125 | ROM 采样 K0 只有 ~2 Hz，20 ms 仍有 2.5× 余量 |
| 息屏省电 | 18.8 mA；6 h40m 掉 25%（93%→68%）；待机推算 **≈26 h**；`age` 增量 23,996 s vs 墙钟 23,940 s（0.23%） | round 119 | 息屏 80 MHz + 停渲染 + 挂 codec |
| 稳定性基线 | 50.00 fps；pitch 7 画布 avg 1,895 µs / max 1,912 µs；连续 481,250 帧 / 10,869 s 无 WDT/panic | round 67 / round 116 | pitch 7 不是稳定性妥协，是内存预算 |
| 自动存档周期 | 5 min → 1 min | round 104 | 配合"关键事件立即存" |
| 仿真脚本收敛 | 23 个脚本 → `tools/dg_sim.mjs` 单入口，删 6 个纯截图脚本 | round 101 | 保留有断言的 12 个 |
| 已知未做（有数字，别再排） | FontAwesome 字体 15,553 B；16 张图标 I8 16×3,136 B；`s_last_pic` 512 → 64 B；`dg_vram()` 每帧两次 169 B 拷贝；`esp_timer_get_time()` 每帧 5–8 次；`console_poll` 9,314 B 表驱动；40 MHz；deep sleep；主循环 25 Hz；hoisting `dglink_tick`（A→B 仅省 ≈1 µs/帧，落在噪声内） | AUDIT-R2 §3.7 / §4.3 / AUDIT-R3 §10 | 都是实测后否掉的 |

---

## D. 早期致命 bug 时间线（按 round）

| round | 症状 → 根因 → 修法 |
|---|---|
| round 4 | 游戏比真机慢 2.7 倍 → 帧预算按"3000 条指令"设，而 `dg_step()` 一次调用只有 0.366 条指令（HALT 空转）→ `INSTR_PER_FRAME` 3000→8300（PROGRESS.md:100-105） |
| round 47 | 把屏幕上 8 个功能图标当"丝印"、没实现 → 实际是 ROM 真实驱动的 LCD 段 → 改成从 VRAM 读图标位、独立 band 绘制（PROGRESS.md:402；坑12） |
| round 61 | "stage 早超 next 却不进化"，差点去改 ROM 逻辑 → 诊断解码把 8-bit 二进制小时当 BCD，26:23 显示成 20:23；判定又是四 nibble 全等 → 按二进制解码小时 + `DUMP` 直接给 `stage/next/left`（PROGRESS.md:1335；坑23） |
| round 64 | `STATE`/`AGES`/`RAM` 全部无响应，排查一整轮 → 刷机命令跑的是上一个 `0xD6B00`（真固件 `0xD7030`）→ 刷完必须核对 `Wrote N bytes`；同轮把 `con_printf` 的 `buf[192]` 加宽到 384（STATE 198 字符）（PROGRESS.md:1653；坑25/26） |
| round 67 | 开机屏只剩 `f7f7f7`、控制台全 NO REPLY → pitch 8 画布 118,272 B > largest 114,688 B，`heap_caps_malloc` 返 NULL，`digimon_app_start()` 返回 `ESP_ERR_NO_MEM` → pitch 定 7（90,944 B），并立下"先量 largest"的规矩（PROGRESS.md:2036；坑11） |
| round 85 | 两台真机对战，一边结算一边不结算 → `dglink_start_rx()` 少了 CON_DGM 的字节交换，判定帧首 nibble 变成 `D/E` 被 ROM 当卡帧（`M(0x7A)` 永远缺 bit1）→ 加 `word=(word<<8)\|(word>>8)` + 三件半双工保护（PROGRESS.md:2939；坑51） |
| round 89 | 玻璃全黑，随后每帧越界、整机卡死重启不恢复 → LVGL 9 的 I8 画布渲染全黑；回滚时只改类型没改分配大小（45 KB 缓冲按 RGB565 写 90 KB）→ 放弃 I8，pitch 6（70,272 B）+ LVGL 池 32 KB（PROGRESS.md:3070） |
| round 92 补 | 长按进 BATTLE 按 B 当场重启、进度没存 → LVGL 池 29,232 B 被 26 个控件吃爆，`lv_obj_create()` 静默返 NULL，`lv_label_set_text(NULL,…)` panic → 控件 26→10、全员判空、池余量日志、进面板前先存档（PROGRESS.md:3419） |
| round 112 | `SKIP 24H` 玻璃闪一下就没跳（开机 >12.4 h 必现）→ 32 位 `dg_osc1_ticks()` 36.4 h 回绕，`start+total` 加法溢出后 target 落在过去 → 改 uint64 累加 + 差值（PROGRESS.md:4522；坑53） |
| round 128 | 玩家反馈"游戏时钟越跑越快"，实测每天快 4.8 分钟 → 每帧超推 +2.85 tick 从不扣回，且整型把 655.36 截成 655（每天又慢 47 s），两错互相抵消拖到社区反馈 → `osc1_frame_budget()` 按墙钟算 + 跨帧 carry + 单帧上限 80 ms（PROGRESS.md:5444；坑54） |

---

## 附：给 tama 的对照排查顺序（按"最容易复现且后果最重"排）

1. **A-1 #1 / #3**（CRC 上传、存档导入静默超时）—— 两者都是"用户能造出、日志还沉默"的失败，先跑协议回归。
2. **A-3 #17 / #19**（画布/池申请失败 → 黑屏或 panic）—— 同板同 LVGL 配置，先把 `largest` 与池余量打出来。
3. **A-5 #34 / #35**（时钟漂移、32 位回绕）—— tama 的时间尺度更长，回绕与超推只会更早暴露。
4. **A-2 #10 / #11 / #15**（存档窗口）—— 计数器/进度类状态一律"一变就存"。
5. **A-6 #41 / #42 / #45**（分区表注释吞配置、槽头提交点、核心多拷贝漂移）—— tama 已复制同一份 `core\digimon_core.c`，第 45 条是当前最现实的风险。

> 读不到的项：`docs/HANDOFF.md` 的「待办」里仍有未落地条目（`i2s` 噪音后续、浅睡、AUTO DIM 等），
> 本文只写已验证落地或明确登记为"未落地"的条目；没有证据的猜测一条未写。

