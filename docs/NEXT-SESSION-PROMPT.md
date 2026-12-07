# 新对话开场提示词（2026-12-02 版，复制粘贴用）

先读这两个文件，按顺序：

1. `<workspace>\tama-passport\docs\HANDOVER-2026-12-02.md` —— 上一轮做到哪、下一步怎么走
2. `<workspace>\tama-passport\docs\HANDOFF.md` —— 架构 / 按键语义 / 控制台命令 / 红线

然后继续 **tama-passport**：Tamagotchi E0C6200 系列 ROM 移植到 FoloToy AI Passport。

## 现在的位置

- **项目已在 D 盘**：`<workspace>\tama-passport`（旧 C 盘路径已删，别再用）。
- **设备是 COM5**（ESP32-C3，8 MB，MAC `98:c3:77:f5:93:a0`）。用户 2026-12-02 明确：
  "设备混着用，除非特别说明"。**COM6 仍然不碰。**
- 设备上跑的是**发布版 V1.0.0**（整片刷入，3,039,232 B），ROM 槽：0=P1、1=P2、2=ANGEL、3=空。
- 首发范围冻结在 P1 / P2 / ANGEL 三个机型，`DG_ROM_SLOTS = 4`。

## 上一轮的关键突破（本轮可以直接接着干）

**MORINO / MOTHRA / UMINO / GENJINTCH 的图标问题不是"ROM 不驱动"，是皮肤生成时漏隐藏了 6 个印刷图标。**

`gen_skins2.py` 原来只隐藏 `(16|137)_x` 这 8 个 id，而四台的真实图标段是：

| 机型 | 上排（左→右） | 下排（左→右） |
|---|---|---|
| MORINO | `16_0` `16_1` `16_2` `16_3` | `137_0` `137_1` `137_2` `137_3` |
| MOTHRA / UMINO / GENJINTCH | `16_0` `34_0` `36_0` `38_0` | `159_3` `157_3` `155_3` `137_3` |

已改好 `tools\gen_skins2.py` 并重出皮肤：MOTHRA / UMINO / GENJINTCH 玻璃区已清空，
其余五张 hash 未变。旧版在 `docs\ui-m1\skins\_bak-before-iconfix\`。

## 下一步（按顺序）

1. **把段表填进固件**：`tools\gen_icons.py` 现在给四台的 `byte` 写的是 `0xFF`（走模拟分支），
   改成上表里的真实段地址，重新生成 `main\tama_icons.h`。
2. **删模拟分支**：`main\digimon_app.c` 里的 `rom_screen()`、`sim_select_allowed()`、
   `sim_slot_count()`、`s_sim_slot` 整套删掉，换成 digimon 那种 `icon_bits()` 直读。
   参考 `<workspace>\digimon-passport\firmware\digimon-passport\main\digimon_app.c`
   L149-161（`ICON_SEG[8][2]`，注释写着 **"we must NOT invent a cursor"**）。
3. **上机验**：需要把 `DG_ROM_SLOTS` 改回 8（否则只有 4 个槽），或者轮流覆盖槽 3。
   四台皮肤单独写 `0x250000 + idx*0x25800`（idx 4..7），一次一张，写完 `ROMBOOT` 重载。
4. 按 A 循环 8 个图标，看皮肤上的位置对不对。

## 还没解决的（别当成已解决）

- **MORINO 蛋不孵化**：真机 `M003=F M211=9 M004=6/7`，探针 `M003=0 M004=C`，RAM 差 193 字节。
- `M(0x211)` 的语义不明（真机 9，探针 0/7/D）。
- UMINO / GENJINTCH 各有 3 个段的 bbox 混了背景 path，`scan_icon_segs.py` 能取最小 bbox，
  但精确中心还要再拆一层。
- 2026-11-12 审计版（903,536 B）的六条真机复验没做；设备上装的是发布版，不是审计版。

## 红线

- **COM5 可刷；COM6 绝对不要碰**。
- 只刷 app 写 `0x10000`；皮肤写 `0x250000 + idx*0x25800`，一次一张。
- 串口脚本必须释放 DTR/RTS（USB-JTAG 上 DTR 断言 = 芯片按在复位）。
- 连续 `ROMIN` 之间留 10 s，否则撞上 4.6 s 的冷启动设时序列，握手超时。
- 构建用 `build_local.ps1`（已改成 `$PSScriptRoot` + IDF venv python，别再走 `export.ps1`）。
- 不要用 `Set-Content -Encoding utf8` 写 `HANDOFF.md`（PS 5.1 会双重编码）。

## 工具

- 构建：`build_local.ps1` / `build_sim.ps1`
- 刷机：`esptool`（`.espressif\python_env\idf5.5_py3.11_env\Scripts\python.exe -m esptool`）
- ROM：`tools\tama_romin.ps1 -Port COM5 -Slot N -Rom <bin> -Name X`
- 截图：`tools\tama_shot.ps1 -Port COM5 -Out x.txt` + `python tools\tama_shot.py x.txt x.png`
- 串口：`tools\tama_con.ps1 -Port COM5 -Send "ROMINFO"`
- 皮肤：`tools\gen_skins2.py`；段几何：`tools\scan_icon_segs.py`；图标表：`tools\gen_icons.py`
- 工具链：`<workstation>\passport-toolkit`（`pt-build tama` / `pt-flash tama` / `pt-doctor`）

