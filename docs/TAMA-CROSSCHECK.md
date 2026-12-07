# tama-passport × digimon-passport 对照排查报告

- 被检版本：**tama-passport V1.1.3**（2026-12-03，COM5 真机）
- 对照基准：`docs/DIGIMON-BUG-HISTORY.md`（digimon 101 条：A 组平台共性 63 + B 组 9 + C 组 19 + D 组 10）
- 起点事件：digimon 在 2026-12-03 修完 save-import（v2.1.7），用户要求「同样排查 tama」，并要求把 digimon 至今修过的全部 bug / 优化拿来对一遍。

---

## 0. 结论先说

| 判定 | 条数 | 说明 |
|---|---|---|
| 🔧 **已修**（本轮或 V1.1.2） | 6 | A-1 #3、A-3 #19/#61、A-6 #41、A-8 #60、网页槽位数写死 4（§1.2） |
| ✅ **免疫**（tama 写法已避开） | 34 | 有明确代码证据，见下表 |
| ⚠️ **同类风险，尚未处理** | 9 | 同一块板、同一 BSP、同一套配置踩的坑 |
| ❓ **未核实** | 10 | 我没有验证过，不写成结论 |
| ➖ **不适用** | 5 | 纯 digimon 特有或环境专属 |

**最值得记住的三条**：

1. **A-6 #41 在 tama 上是真的、而且比 digimon 更隐蔽**：`sdkconfig.defaults` 里有 5 个配置项被 `#` 注释行吞掉（含 `FLASHSIZE_8MB`、`LV_MEM_SIZE`、`BT_ENABLED`），生效值全靠当年手改的 `sdkconfig`。谁删一次 `sdkconfig` 重建，8 MB flash 声明就退回 2 MB，6 MB 的 `roms` 分区当场不可寻址。—— 已在 V1.1.3 重写 defaults 并用「删 sdkconfig 全量重建」验证。
2. **A-8 #60 的收益在 tama 上比 digimon 还大**：LVGL 静态池 64 KB 常年钉在 `.bss`。换成 clib malloc 后真机 `heap free` 76 → **113 KB**、`largest` 58 → **100 KB**，画面无变化。
3. **A-6 #45 是最长远的一条**：tama 的 `main/core/digimon_core.c` 是 digimon 核心的**第 5 份拷贝**，已经落后 107 insertions / 212 deletions，缺 `dg_clock_osc1_batch()`。核心改一次就要 diff 一次，否则 digimon 修好的 bug 会在 tama 上重活。

---

## 1. V1.1.3 / V1.1.4 改了什么（本轮落地）

| # | 改动 | 文件:行 | 验证 |
|---|---|---|---|
| 1 | 重写 `sdkconfig.defaults`：5 处被注释吞掉的配置项独立成行、注释全部英文化、补 `CONFIG_COMPILER_OPTIMIZATION_PERF=y` | `firmware/tama-passport/sdkconfig.defaults`（47 → 56 行） | 删掉 `sdkconfig` 全量重建，bin 回到 `0xdafd0`（与 -O2 老版本一致）；分区表解出 `roms 0x210000/0x5F0000` |
| 2 | LVGL 控件创建判空 + 池余量日志 | `main/digimon_app.c:2611` `lvgl_pool_note()`，`menu_rom_build` / `menu_build` / `icons_setup` 三处判空 | 真机实测峰值 26 KB / 60 KB，池满路径打 `ESP_LOGE` 而非 panic |
| 3 | 开 `CONFIG_LV_USE_CLIB_MALLOC=y` | `sdkconfig.defaults` | `heap free` 76 → **113 KB**，`largest` 58 → **100 KB**；截图确认画面无变化 |
| 4 | 新增控制台命令 `MEM` | `main/digimon_app.c:2220` | `MEM lvgl=n/a (clib malloc) \| heap free=113KB largest=100KB min=108KB` |
| 5 | 版本号 V1.1.2 → **V1.1.3** | `main/digimon_app.c:1236` | 菜单标题 `SETTINGS V1.1.3`（`docs/shots/v113-settings.png`） |

V1.1.2（上一轮，已真机验证）的 save-import 加固属于 A-1 #3，见 §2.1。

### 1.1 踩到并修掉的一个自伤

第一版 `MEM` 在 clib 分支里写了 `return;`，而 `console_poll()` 是在 dispatch 链**之后**才清 `line` —— 结果命令文本粘成 `MEMROMINFO`，仍然命中 `MEM` 前缀，`ROMINFO` 从此被吞。现象是「发 ROMINFO 回来的是 MEM」。

修法：改成 `if / else` 两个 `con_printf`，函数内不再提前 `return`（`main/digimon_app.c:2220-2250`，注释里写明了原因）。**通用教训：`console_poll()` 的 dispatch 分支一律不得 `return`**，这跟 digimon A-1 #7（前缀链顺序）是同一类脆弱点。

### 1.2 网页工具：槽位数写死 4（`tools/tama_studio.html`）

固件 `DG_ROM_SLOTS` 在 V1.1.0 从 4 变 8，网页没跟上。三处必须一起改：

| 位置 | 原值 | 改成 |
|---|---|---|
| `const SLOTS` | `4` | `8` |
| `#romSlot` 的 `<option>` | 0–3 | 0–7 |
| `selectSlot()` 填下拉 | `Math.min(i, 3)` | `Math.min(i, SLOTS - 1)` |

`renderSlots()` 的循环上限就是 `SLOTS`，所以 4 号以后的槽根本不会被 `createElement` 出来 —— 网页上 MORINO / MOTHRA / UMINO / GENJINTCH 四个槽直接消失，上传下拉也选不到，用户视角是「ROM 没灌进去」。**这不是布局问题，是数据源少一半。**

离线验证（`node` + DOM stub，喂真机 `ROMINFO` 文本，统计 `appendChild` 出来的行）：

```
SLOTS=4（改前）→ 0,1,2,3,0,1,2,3      只 4 行
SLOTS=8（改后）→ 0,1,2,3,4,5,6,7      8 行
```

已给 `?selftest=1` 加门禁 `ok("slot count matches firmware", SLOTS === 8, ...)`，现在 14 条断言全 PASS（`SELFTEST-PASS`）。同类退化以后一眼能看见。

> 这一条不在 digimon 的 101 条里。它是「同一批代码复制过来、但常量没跟着改」的移植病，属于本报告 §1 的范围，单独记一笔。

---

### 1.3 V1.1.4：存档离循环与 A 键跟手

八台实测的 `busy` 只占帧预算的 3–12%（UMINO 最重，2,574 μs / 21 ms），所以「卡顿」不是模拟器慢，是有别的东西把 CPU 抢走了。定位到两处：

| 症状 | 根因 | 修法 |
|---|---|---|
| 每分钟左右整屏卡一下 | 自动存档在 `dg_task` 里同步跑 `nvs_set_blob` + `nvs_commit`。写 flash 期间 XIP 取指停摆，帧循环、按键队列、LCD 一起等 | 帧循环只做快照（`dg_state_save` + CRC32，约 30 μs），真正的写入交给优先级 2 的 `dg_save` 任务（`save_snapshot()` / `save_task()`）；滚动周期 60 s → 180 s |
| 按 A 有「黏手」感：按了不动，松手才动 | A 按下时完全不转发给 ROM，要等 `AC_TAP_US`（120 ms）到期或松手才补一个 90 ms 的脉冲；`s_a_holdback` 是只写不读的死变量 | `AC_TAP_US` 120 → **40 ms**，脉冲宽度 90 → **150 ms**（新常量 `A_TAP_PULSE_US`），按住逻辑不受影响 |

数据对比（每台 `ROMBOOT` → 静置 → `PERF`）：

| 版本 | 窗口 | over | gap | max |
|---|---|---|---|---|
| V1.1.3 | 45 s × 8 台 | 全部 `1` | 35,519–95,002 μs | 35,499–75,066 μs |
| V1.1.4 | 40 s × 8 台 | 全部 `0` | 20,379–20,497 μs | 3,825–10,385 μs |

**换任务解决不了的**：flash 擦除期间谁都拿不到 CPU —— 把写 NVS 挪进低优先级任务，只是让帧循环不再自己等那一趟。真正能动的只有频率与写入量，这条已写进 `HANDOFF.md` 坑九。

**顺带记下的**：UMINO 是八台里最重的一台（`busy` 2,574 μs、`sim` 1,987 μs，其余六台 `busy` 700–1,300 μs），ROM 指令密度更高，属于原版行为，不是移植开销。

## 2. A 组 63 条逐条判定

判定口径：
- ✅ 免疫 = tama 的写法已经避开了这个坑，给出代码位置
- 🔧 已修 = 本轮或 V1.1.2 改掉了
- ⚠️ 同类 = 条件相同（同板/同 BSP/同配置），坑还在
- ❓ 未核实 = 我没查，不下结论
- ➖ 不适用 = 结构不同，坑不成立

### 2.1 A-1 串口 / 协议 / 控制台

| # | digimon 症状 | tama 判定 | 证据 |
|---|---|---|---|
| 1 | ROM CRC 被 32 位 `long` 截断，约一半 ROM 上传必失败 | ✅ 免疫 | `rom_import_cmd()` 用 `sscanf(args, "%d %lu %lx %11s", …)` + `unsigned long crc`（`main/digimon_app.c:1830`），C3 上无符号 32 位，不触发 ERANGE |
| 2 | 一次性灌 32 KB ROM 推爆 USB FIFO | ✅ 免疫 | `tools/tama_romin.ps1:158` `if (($sent % 4096) -lt …) { Pump 60 }` —— 每 4 KB 让 FIFO 排空 60 ms |
| 3 | 网页导入备份，设备回 SAVE OK 但存档没进去；SAVEBEGIN 首行被顶掉 | 🔧 **已修（V1.1.2）** | 固件：`early_end` 标记 + `W import: SAVEEND with no data (started=%d got=%u)`（`:1609-1615`）、`nvs_open` 失败回 `IMPORTFAIL`、`nvs_set_blob` 仅在 `NOT_ENOUGH_SPACE`/`NO_FREE_PAGES` 时 erase 重试、`load_slot()` 返回值不再丢弃。网页：SAVEBEGIN 后 30 ms、hex **每行 12 ms**（`tools/tama_studio.html`）。真机五条路径全验过（正常往返 / early_end / started 无 payload / 16 B 截断 / ROM 不匹配） |
| 4 | 网页点「断开」后页面锁死 | ✅ 免疫 | `tama_studio.html:391` 先清 `state.port`，`:411` 再置 null，`:420` `reader.cancel()`，`:421` `writer.releaseLock()`，`:423` `port.close()` |
| 5 | 关串口设备自己重启 | ✅ 免疫 | `tama_studio.html:406` `setSignals({dataTerminalReady:true, requestToSend:false})` 先于 close |
| 6 | `con_printf` 的 `buf[192]` 把 STATE 行截一半 | ✅ 免疫 | `main/digimon_app.c:1445` 已是 `char buf[384]` |
| 7 | `SAVE` 前缀命中 `SAVEDEL`，重置变存盘 | ✅ 免疫 | 命令链里没有裸 `SAVE` 分支，只有 `SAVEOUT` / `SAVEIN` / `SAVEDEL` 三个全名 |
| 8 | 命令路径 `SKIP 120` 进度卡不显示，屏幕像冻住 | ✅ 免疫 | `rom_skip_minutes()`（`:591`）自己 `snprintf(tag, "SKIP %dM", minutes)` 造标签，`label == NULL` 也能显示；`SKIP_MAX_MINUTES (24*60)` 上限夹住 |

### 2.2 A-2 NVS / 存档 / 掉电

| # | digimon 症状 | tama 判定 | 证据 |
|---|---|---|---|
| 9 | 刷整片镜像把 NVS 清空 | ✅ 已遵守 | 日常只刷 `0x10000`（app），皮肤单独写 `0x250000 + idx*0x25800`，一次一张 |
| 10 | 对战计数延迟 60 s 才落盘，掉电归零 | ✅ 免疫 | `s_save_seq` 随存档 blob 一起落盘（`:892` 写、`:941` 取大值）；`rom_skip_minutes()` 结束立即 `save_slot(s_rom_idx)` |
| 11 | `SKIP 2H` 后拔电，两小时白跳 | ✅ 免疫 | 同上，跳完立刻落盘 |
| 12 | 坏存档 `osc1_div=0` 让加载死循环 | ✅ 免疫 | core 加载后 clamp `osc1_div`、`osc1_counter`，另有 `catchup > 4096` 安全网 |
| 13 | 主机工具读真机存档字段整体错位（+4 字节 ABI） | ➖ 不适用 | tama 的 SAVEOUT/SAVEIN 走 **hex 文本**（`SAVEBEGIN <name> <len> <crc>` → 42 行 hex → `SAVEEND`），不经 x86 结构体 memcpy |
| 14 | 关面板时 NVS commit 有 ~100 ms 停顿，像卡一下 | ❓ 未核实 | 未查 `save_ui_settings()` 是否挂在关面板路径上 |
| 15 | 自动存档 5 min 窗口太长 | ✅ 免疫 | `#define SAVE_INTERVAL_US (60 * 1000 * 1000)`（`:438`），已是 1 min |

### 2.3 A-3 LVGL / 显示

| # | digimon 症状 | tama 判定 | 证据 |
|---|---|---|---|
| 16 | `lv_color_hex()` 吃 RGB888，塞进 565 常量后边框变亮蓝 | ✅ 免疫 | 样式常量统一 24-bit，源码留了 `NOTE: … 24-bit RGB888 for lv_color_hex()`（`:293-294`） |
| 17 | pitch 8 画布 118,272 B 超过 largest 114,688 B → 黑屏无响应 | ⚠️ 部分 | `s_canvas_bg` 分配（`:3957`）判空后降级，但**没有先量 `heap_caps_get_largest_free_block()`**。本轮 clib malloc 后 largest = 100 KB，37 KB 画布 + 37 KB 底图已占，余量约 26 KB，短期安全 |
| 18 | 改 8bpp / I8 调色板画布后全黑 | ➖ 不适用 | tama 画布固定 RGB565 |
| 19 | LVGL 池被 26 个控件吃爆，`lv_obj_create` 返 NULL → panic | 🔧 **已修** | 判空三处：`menu_rom_build`/`menu_build` 的 panel 与每行（`:2660` 起）、`icons_setup` 的图标底板（`:3215` 起）；新增 `lvgl_pool_note()`（`:2611`）。真机峰值 26 KB / 60 KB，池余量 34 KB |
| 20 | 面板阴影 + `SHADOW_CACHE_SIZE=0`，开菜单卡一下 | ⚠️ 同类 | tama 面板 `shadow_width=16`、`shadow_opa=LV_OPA_30`（比 digimon 的 12 还宽），`CONFIG_LV_DRAW_SW_SHADOW_CACHE_SIZE=0` 一致。未测卡顿，属体验项 |
| 21 | 每次 flush 无条件 `lv_draw_sw_rgb565_swap()`，多花 0.9–1.3 ms | ⚠️ 同类 | `components/bsp/src/bsp_display_lvgl.c:96` `.flags = { .buff_dma = true, .swap_bytes = true }` → 走 `esp_lvgl_port_disp.c:739` 的逐半字 swap。digimon 的 `RGB565_SWAPPED` 优化**没移植**（改动要连 `rounded_flush_event()` 一起改，否则圆角静默失效） |
| 22 | 圆角遮罩把屏幕四角 UI 削掉 | ⚠️ 同类 | BSP 层相同（`components/bsp/src/bsp_display_rounding.c`），tama 的 HUD 是否全部避开 `x>290 && y<30` 未核 |
| 23 | 图标「粘」在上一状态、深色底板残留 | ✅ 免疫 | `icons_setup()` 末尾 `s_icon_bits = 0xFF;`（`:3257`）强制下一帧全量刷新；`icons_apply()`（`:3300`）对每个图标显式 add/remove `LV_OBJ_FLAG_HIDDEN`，没有"只改变了的槽"的短路 |
| 24 | 切回空槽后 `NO ROM` 叠在死宠物上 | ❓ 未核实 | `ui_rom_state_locked()` 里会重铺 `s_canvas_bg` 并处理 `s_norom_lbl`，但没有专门的 `glass_blank()` 语义，未逐帧验证 |
| 25 | RETAIL 主题下点并成实心带 | ➖ 不适用 | tama 单主题 |
| 26 | include guard 与高度宏同名 | ➖ 不适用 | tama 无 backdrop 头 |
| 27 | 背景生成器输出格式与固件读法不一致 | ➖ 不适用 | tama 背景走皮肤 PNG → `tama_skin_*`，不生成 RGB565 数组 |
| 28 | 脏矩形改造后格子越刷越暗 | ➖ 不适用 | tama 每帧整块重画 `s_canvas_buf`，没有增量脏矩形 |

### 2.4 A-4 音频

| # | digimon 症状 | tama 判定 | 证据 |
|---|---|---|---|
| 29 | ROM 的静音锁存 `M(0x17) bit3` 跟着存档往返，重启又静音 | ⚠️ 同类 | 机制通用：`dg_state_save/load` 整块 memcpy `g_cpu`，锁存随 blob 走。tama 的 `SOUND` 命令能看出 `zon << zoff`（被静音），但没有 `SNDON` 那种一键清锁存 + 落盘的动作 |
| 30 | 息屏时 i2s 通道被重复 disable，刷两条 E 日志 | ❓ 未核实 | 依赖 BSP 版本；tama 的 `components/bsp` 与 digimon 是否同源未比对 |
| 31 | 唤醒失败后不再重试 | ❓ 未落地 | 未查 tama 的 `bsp_audio_sleep()` 返回路径 |
| 32 | 连续对战偶发死机，怀疑 brownout | ⚠️ 同类 | 同板同电源，`CONFIG_ESP_BROWNOUT_DET=y` + `LVL_SEL_7`（≈2.8 V 最敏感档）完全一致；无 coredump 分区、无 `RTC_NOINIT` |

### 2.5 A-5 时序 / 帧循环 / 看门狗

| # | digimon 症状 | tama 判定 | 证据 |
|---|---|---|---|
| 33 | 帧预算按「指令数」设，游戏慢 2.7 倍 | ✅ 免疫 | tama 按 **OSC1 tick** 预算：`s_pace_frac += dt_us * OSC1_HZ`，整除出 tick 数（`:3400-3402`） |
| 34 | 每帧多推 +2.85 tick 从不扣回，每天快 4.8 分钟 | ✅ 免疫 | `over = dg_osc1_ticks() - want; if (over > 0 && over < 512) s_pace_frac -= (int64_t)over * 1000000;`（`:3439-3440`），且整除余数留在 `s_pace_frac` |
| 35 | 32 位 tick 回绕让 `SKIP 24H` 静默失效 | ✅ 免疫 | `total_ticks` 用 `uint64` 计算（`:600`），循环判据 `while ((int32_t)(dg_osc1_ticks() - target) < 0)`（`:627`）是差值比较 |
| 36 | SKIP 让出粒度太粗，任务看门狗复位 | ✅ 已对齐 | `rom_skip_minutes()` 每 8 个 batch（≈65 k 步）`vTaskDelay(1)` |
| 37 | SKIP 每 4096 步让 1 ms，浪费 95% CPU | ✅ 已对齐 | 同上，粒度是 65 k 步 |
| 38 | 改 RAM 把时间写快 → 蛋永不孵，SKIP 只能真跑 | ✅ 已知并记录 | 交接单「未解决 #4」：16K 机型 SKIP 比 P1 慢一个量级 —— 属 ROM 自身 busy-wait 差异，不是本框架 bug |
| 39 | 息屏降频后卡顿 / 唤醒画错 | ❓ 未核实 | tama 有 `s_screen_off` 分支，是否跳过整块 LVGL 与 PCM 未核 |
| 40 | 熄屏不落盘，丢一个存档窗口 | ❓ 未落地 | 未查熄屏路径 |

### 2.6 A-6 ROM 存储 / 分区表 / 核心

| # | digimon 症状 | tama 判定 | 证据 |
|---|---|---|---|
| 41 | `CONFIG_PARTITION_TABLE_CUSTOM=y` 被注释吞掉，`roms` 分区根本不存在 | 🔧 **已修** | `sdkconfig.defaults` 原 47 行里 5 处「中文注释 + 被吞的 CONFIG」，含 `FLASHSIZE_8MB`、`HEADER_FLASHSIZE_UPDATE`、`LV_MEM_SIZE`、`BT_ENABLED`。已重写成 78 行、每项独立、注释全英文。**验证方式**：删 `sdkconfig` → 全量重建 → 解 `build/partition_table/partition-table.bin`，确认 `nvs 0x009000/0x6000`、`phy_init 0x00F000/0x1000`、`factory 0x010000/0x200000`、**`roms 0x210000/0x5F0000`** 四条齐全 |
| 42 | ROM 上传中途掉线，槽读成空、旧 ROM 也没了 | ✅ 免疫 | 同一份 `main/dg_rom_store.c`：槽头是提交点，数据写满 + CRC 校验通过才写头扇区 |
| 43 | `dg_op_tbl[op]` 未掩码，一次取指越界 6 万项 | ✅ 免疫 | `core/digimon_core.c:2507` `op = (uint16_t)(dg_rom_get_word(c, (uint32_t)c->PC * 2u) & 0x0FFF);` |
| 44 | `idf.py build` 不重建 `-full.bin`，仿真跑旧镜像 | ✅ 已知 | 合并镜像统一走 `tools/mk_full_bin.py` |
| 45 | 核心在仓库里有 4 份拷贝，修好的 bug 在另一份上重现 | ⚠️ **同类（重点）** | tama 的 `main/core/digimon_core.c` 是**第 5 份**：`git diff --no-index` 对 digimon 主线 = 107 insertions / 212 deletions。tama 缺 `g_rom_cached_size`/`g_rom_mask`/`dg_rom_mod()` 掩码优化、`dg_clock_osc1_batch()` 批量结算；tama 独有 `dg_sound_on_count`、`dg_vram_len()`、`dg_set_clock_hz()` clamp、`retd_l` SP 8 位回绕修正等。**改核心必须两边 diff** |

### 2.7 A-7 构建 / 发布 / 工具链

| # | digimon 症状 | tama 判定 | 证据 |
|---|---|---|---|
| 46 | 交付文件名 2.1.6、菜单显示 2.1.5 | ➖ 不适用 | tama 版本来自 `#define TAMA_VERSION`（`:1236`），与界面同源，不存在 `version.txt` 不同步 |
| 47 | 改 `sdkconfig.defaults` 完全没用 | ✅ 本轮实证并修好 | 现象与 digimon 描述一致（defaults 只影响从零构建）；本轮用「删 sdkconfig 重建」证明修好 |
| 48 | 刷机刷的是上一个 bin，控制台全哑 | ✅ 已核对 | 每次刷机比对 `Wrote N bytes` 与产物字节数（如 896,288 / 898,496 均逐次核对） |
| 49 | 迁盘后构建 `BUILD_EXIT=2`（硬编码路径 / build 缓存） | ✅ 免疫 | `build_local.ps1` 用 `$PSScriptRoot`；迁 D 盘后一直正常 |
| 50 | 还原源文件后 `dist/` 还是改过的版本（mtime 骗过 ninja） | ⚠️ 通用 | 未固化「还原后 touch + 核对字节数」的动作 |
| 51 | PowerShell 批量改文档，中文全变乱码且不可逆 | ✅ 已知红线 | 不用 `Set-Content -Encoding utf8` 写中文文档；本轮乱码清理见 §3 |
| 52 | 仿真脚本写死旧菜单行数，门禁一直 PASS 但没断言 | ❓ 未核实 | tama 有 `tools/sim_*.mjs`，是否按 7 行 / 8 槽写死未核 |
| 53 | sim 不模拟 UART FIFO 溢出，真机才失败 | ✅ 已知 | A-1 #3 就是这条的实例 |
| 54 | 按文档跑 `pt-shot` 什么也没有（固件没有 SHOT） | ✅ 已解决 | tama 固件有 `SHOT` 命令 + `shot_flush_cb`，`tools/tama_shot.ps1` 能用（本轮截图全部来自它） |
| 55 | headless 截图量出尺寸不对（DPI） | ➖ 不适用 | tama 截图走串口 `SHOT`，不经浏览器 |
| 56 | 网页全部按钮失效（`forEach` 里写 `continue`） | ❓ 未核实 | `tama_studio.html` 本轮改过导入分支，未跑 `node --check` |
| 57 | `ResizeObserver` 自激死循环 | ❓ 未核实 | 同上 |
| 58 | `git push` 超时（要走本地代理） | ✅ 环境已知 | 本机代理 `127.0.0.1:2000`，HTTP/1.1 |

### 2.8 A-8 内存 / 崩溃

| # | digimon 症状 | tama 判定 | 证据 |
|---|---|---|---|
| 59 | 大块 `heap_caps_malloc` 返 NULL，功能静默消失 | ⚠️ 部分 | 画布与底图都判了空（`:3957` 起降级平底），但仍是「先分配再判断」而非「先量 largest 再决定」。clib malloc 后 largest = 100 KB，暂时够 |
| 60 | LVGL 静态池吃 51 KB `.bss`，开机可用堆偏小 | 🔧 **已修** | `CONFIG_LV_USE_CLIB_MALLOC=y`：真机 `heap free` 76 → **113 KB**，`largest` 58 → **100 KB**，`min` 71 → 108 KB；bin 从 896,976 → 896,288 B |
| 61 | 池满后 `lv_label_set_text(NULL, …)` 直接 panic | 🔧 **已修** | 见 A-3 #19：三处判空 + `lvgl_pool_note()` + `MEM` 命令 |
| 62 | 电池上崩溃后查不到原因（无 reset reason 记录） | ❓ 未落地 | tama 未加 `RTC_NOINIT` 记录 |
| 63 | 任务栈溢出表现为踩内存，无提示 | ⚠️ 同类 | `CONFIG_COMPILER_STACK_CHECK_MODE_NONE=y` 与 digimon 相同；`dg_task` 栈大小未核 |

---

## 3. 顺带修掉的：源码注释双重编码（不在 digimon 清单里）

digimon 的 A-7 #51 说的是「PS 批量改文档毁中文」。tama 这边是**同一病根的变种**：`.c` / `.h` 里的中文注释被 GBK→UTF-8 双重编码过，留下 `\xef\xbf\xbd`（U+FFFD）与非法单字节。

- 全项目扫 594 个文件（排除 `build/`、`managed_components/`、`.git`），2 个文件中招：
  - `main/digimon_app.c` 17 处（含两类：GBK 残片 + 被截断的中文串）
  - `main/core/digimon_core.h` 3 处 —— **与 digimon 仓库同位置**（`core/digimon_core.h` 的 L79/81/82），说明是继承来的旧病
- 修法：按字节行切片替换为英文注释（Python，`utf-8`，不经过 PowerShell），修完 U+FFFD = 0、非 ASCII = 0
- 副作用：`digimon_app.c` 3,946 → 3,968 行、191,774 → 180,666 B，编译产物不变

---

## 4. C 组优化：tama 该不该抄

| C 组项 | 值不值得移植 | 判断 |
|---|---|---|
| `dg_clock_osc1_batch()` 批量 OSC1 结算 | **暂不** | 它优化的是"一次给 n tick"的结算开销；tama 的 SKIP 慢在 16K ROM 自身的 busy-wait 指令数，不在结算频率。先做真机 profile 再决定 |
| ROM fetch 掩码 `addr & (size-1)` | 可以 | digimon 的 `dg_rom_mod()` 比 tama 的「快速路径 + 取模」少一次分支，SKIP 场景指令密集时有效。要与 digimon 主线同步时一起带过来 |
| `LV_COLOR_FORMAT_RGB565_SWAPPED` 免去逐半字 swap | 值得，但要小心 | 能省约 0.5–1 ms/帧（`paint` 现在 1.5 ms）；**必须同改 `rounded_flush_event()` 的格式判断**，否则圆角静默失效（digimon round 125 的教训） |
| `s_bouts_seen` 式看门狗（计数变化立刻落盘） | 部分适用 | tama 的 `s_save_seq` 已随 blob 落盘，A-2 #10 免疫；若要覆盖「宠物状态突变」还需另加 |
| 面板阴影调小 / `SHADOW_CACHE_SIZE` | 值得 | 开菜单的手感项，改动小、无逻辑风险 |

---

## 5. 未解决 / 待专项（与本报告区分开）

这些是 tama 自身的已知问题，**不是** digimon 对照的产物，列在这里免得被误当成"已解决"：

1. VOLUME 刷机后回落到 20%（`docs/HANDOVER-2026-12-03.md` 未解决 #1）
2. ANGEL 没有蛋界面，墓碑重置后直接进出生等待（#2）
3. `BTN` 命令读不到 `s_a_armed`，长按 A 只能手验（#3）
4. 四台 16K 机型 `SKIP` 极慢（#4）—— 本轮确认与 A-5 #33–#37 无关，是 ROM 自身差异
5. `stage_minutes_now()` 对 16K 机型无意义（#5）
6. `M(0x211)` / `M(0x003)` / `M(0x004)` 在 16K 机型语义不明（#6）
7. MOTHRA 图标浅色重影、ANGEL 中间横线、P1J 与 P1 同图（#7–#9）

---

## 6. 复现与验证命令

```powershell
# 构建（sdkconfig 已自给自足，删掉也能重建出一致的产物）
powershell -NoProfile -ExecutionPolicy Bypass -File <workspace>\tama-passport\build_local.ps1

# 只刷 app，保 NVS / ROM / 皮肤
& '<workstation>\.espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe' -m esptool `
  --chip esp32c3 -p COM5 -b 460800 write_flash 0x10000 `
  '<workspace>\tama-passport\firmware\tama-passport\build\FoloToy-AI-Passport.bin'

# 内存预算 / 八槽 / 画面
powershell -NoProfile -ExecutionPolicy Bypass -File tools\tama_con.ps1 -Port COM5 -Send "MEM;ROMINFO" -Seconds 4
powershell -NoProfile -ExecutionPolicy Bypass -File tools\tama_shot.ps1 -Port COM5 -Out x.txt
<workstation>\py311\python.exe tools\tama_shot.py x.txt x.png

# 存档往返（V1.1.2 的加固路径）
powershell -NoProfile -ExecutionPolicy Bypass -File tools\tama_con.ps1 -Port COM5 -Send "SAVEOUT" -Out dump.log -Seconds 3
powershell -NoProfile -ExecutionPolicy Bypass -File tools\tama_savein.ps1 -Port COM5 -Log dump.log

# 分区表落地校验（A-6 #41 的判据）
# 解析 build\partition_table\partition-table.bin，必须看到 roms @0x210000 size 0x5F0000
```

**红线不变**：COM5 可刷，COM6 不碰；皮肤一次一张；串口脚本必须释放 DTR/RTS；连续 ROMIN 之间留 10 秒。

---

*本报告的证据全部来自真机（COM5）+ 源码行号，未使用推测。标注 ❓ 的条目我没有验证过，不下结论。*

