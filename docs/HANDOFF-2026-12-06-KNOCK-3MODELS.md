# 交接单：三机型敲击通道适配（V1.2.2，2026-12-06 23:2x）

> **⚠ 本单的改造已被 V1.2.3 撤回。**
> 2026-12-06 23:5x 的可达性审计（`AUDIT-2026-12-06-KNOCK-REACHABILITY.md`）证明：
> Angel 的 `0x0A42` 与 4 个调用点在 60 分钟 ROM 时间里 0 命中，Umino 的
> `0x0A61 jp nz,0AA9` 执行 21 943 次从不跳，三台 K0 中断 ISR 都用 `and B,0x7`
> 丢掉 bit3。**只有 Morino 真的读这一位**，gate 已收回槽 4。
> 本单 §3 的「待验证」项已全部跑完，结论是「不成立」，不要再按本单开 gate。


> 上一版：V1.2.1（`boot_assist_tick` 默认关，`0xDDF00` = 909,056 B）
> 这一版：**V1.2.2**，`0xDDF08` 区间实测 **909,104 B**，已刷 COM5（`Hash of data verified`）
> 目的：把卡在 K0 bit3 的敲击通道从「只开 Morino」扩到 Angel / Morino / Umino 三台。

---

## 0. 一句话状态

**代码已改、已编译、已刷机；静态确认三台 gate 已开，但 Angel / Umino 的"敲击改变事件走向"还没有真机复现。**

下一轮只需要做事件验证，不需要再改代码（除非验证出问题）。

---

## 1. 改了什么

### 1.1 型号开关

`firmware/tama-passport/main/digimon_app.c`，ROM 加载处：

```c
s_knock_gate = (idx == 3 || idx == 4 || idx == 6) ? 1 : 0;
s_knock_knock_mode = (idx == 6) ? 4 : 2;   /* Umino: held high, no edges */
s_knock_idle_mode  = (idx == 6) ? 3 : 1;   /* Umino: held low */
s_knock_jit_state = s_knock_gate ? s_knock_idle_mode : 0;
dg_knock_jitter(s_knock_jit_state);
```

槽位：`3 = ANGEL`、`4 = MORINO`、`6 = UMINO`。

### 1.2 波形按机型分两种

| 机型 | 判定函数 | 静默 | 敲击 | 理由 |
|---|---|---|---|---|
| Angel | `0x0A42` | mode 1（每 3 读翻） | mode 2（每读翻） | 与 Morino `0x0A44` 逐指令同构，数上升沿 |
| Morino | `0x0A44` | mode 1 | mode 2 | 同上 |
| Umino | `0x0AB5` | mode 3（恒低） | mode 4（恒高） | `and A,0x8; jp z` 是**电平判定**，不是边沿计数 |

### 1.3 敲击与恢复

```c
if (s_knock_gate) {
    s_knock_jit_until_us = esp_timer_get_time() + KNOCK_JIT_US;
    if (s_knock_jit_state != s_knock_knock_mode) {
        dg_knock_jitter(s_knock_knock_mode);
        s_knock_jit_state = s_knock_knock_mode;
    }
    ...
}
...
if (s_knock_gate && s_knock_jit_state == s_knock_knock_mode && now >= until) {
    s_knock_jit_state = s_knock_idle_mode;
    dg_knock_jitter(s_knock_jit_state);
}
```

---

## 2. 静态验证（已完成）

`ROMBOOT` 逐槽 + `KNOCK` 读 `gate`：

```
slot 3 ANGEL   gate=1
slot 6 UMINO   gate=1
slot 4 MORINO  gate=1
slot 5 MOTHRA  gate=0
```

Morino 在加载后立刻出现 `KJIT knock -> mode2 1500ms`（环境噪声 peak=1142 触发），说明新代码路径在跑。

**Umino 的 `mode4` 没有被日志抓到**（`KTH 100` 后 4 秒内没有触发），需要下一轮用真实敲击确认。

---

## 3. 待验证（下一轮的核心）

### 3.1 Angel：蝙蝠偷巧克力 / 散步叫回

| 项 | 内容 |
|---|---|
| ROM | 槽 3，16384 B，`87bcb59f` |
| 触发 | 蝙蝠事件（约每 10–20 分钟？需观察）；散步（门图标） |
| 判定 | `0x0A42` → `0x0A53 cp YH,0x7` → 成功/失败 |
| 现在会发生什么 | 静默 mode1 → 85 边沿 → 失败（按 ROM 判据 16–111 为失败）；敲击 mode2 → 128 边沿 → 成功 |
| 怎么验 | 等蝙蝠出现 → `KNOCK` 看 `fire` 增长 → 看画面蝙蝠是否退场、AP 是否掉 |

**关键前提**：先确认 Angel 的 `0x0A42` 在真机上真的被调用（用 `KJIT` 日志的出现与否判断）。

### 3.2 Umino：北极熊

| 项 | 内容 |
|---|---|
| ROM | 槽 6，16384 B，`baae4199` |
| 触发 | 白天小睡时北极熊靠近（约每 50 分钟） |
| 操作 | 先按 A 开「よびかけ」图标，再敲 |
| 判定 | `0x0AB5 ld A,M(X)` → `and A,0x8` → `jp z`；命中则 `RAM[0xC7] += 1`，`0x0D61 cp M(0xC7),0x2` 有消费 |
| 怎么验 | 等报警 → 按 A 选图标 → 敲 → `RAM C0 8` 看 `0xC7` 是否增长 → 看熊是否退场 |

### 3.3 Morino：回归

已知可用（15 轮全过），新代码只改了模式变量，需确认没有回归：

```
等事件 3（约 4–5 分钟）→ 按 B → 连续敲 8–10 秒
期望：80=F→0，41=4，日志 KJIT knock -> mode2
```

---

## 4. 下一轮的操作要点

1. 串口用 `DTR=false / RTS=false`，115200。
2. **按键步进类测试用 `BTN`，不要用 `KEY`**（`KEY 4` 直注 ROM 只会走 4 个图标，见 `DEEP-TEST-2026-12-06-MOTHRA-GENJINTCH.md` §2）。
3. 截图：`serial-shot.ps1` + `tama_shot.py`，`missing_px=0` 才算成功。
4. `SKIP` 是同步阻塞，等 `skip done` 再发下一条。
5. Angel/Umino 的事件窗口不固定，建议先跑 10–15 分钟观察 `GATE`/`KNOCK`，不要盲敲。

---

## 5. 风险与未决

| # | 风险 | 说明 |
|---|---|---|
| 1 | Umino 的 `mode4` 未运行时验证 | 恒高可能让 ROM 一直计数；需要看 `RAM[0xC7]` 是否只在敲击时增长 |
| 2 | Angel 的 `0x0A42` 调用点是否可达 | 静态有 4 个调用点（`0x0253/0x0A17/0x0EBE/0x0EC3`），动态没跑到 |
| 3 | 环境噪声误触发 | `KTH 900` 下房间声就能触发（日志 peak 900–1900）；测事件前建议先 `KTH 1500` |
| 4 | 静默模型是构造的 | `mode 1` 的 85 边沿不是真机底噪实测 |

---

## 6. 产物

| 文件 | 说明 |
|---|---|
| `dist/tama-passport1.2.2.bin` | 909,104 B，已刷 COM5 |
| `firmware/tama-passport/main/digimon_app.c` | 三机型 gate + 分机型波形 |
| `firmware/tama-passport/version.txt` | `1.2.2` |
| `docs/AUDIT-2026-12-06-EVENING.md` | 三机型输入方式的证据链（§4） |
| `docs/DEEP-TEST-2026-12-06-MOTHRA-GENJINTCH.md` | 无敲击两台的深度测试 + `KEY`/`BTN` 教训 |
| `docs/VERIFY-2026-12-06-FOUR-MODELS.md` | 四机型验收 + V1.2.1 修复验证 |

---

## 7. 设备当前状态

```
V1.2.2，ROMCUR 4 MORINO，M003=F M211=6 M004=7 M009=1
```
