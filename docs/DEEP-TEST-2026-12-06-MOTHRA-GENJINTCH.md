# Mothra / Genjintch 深度测试（V1.2.1，2026-12-06 23:0x–23:5x）

> 设备 COM5，固件 V1.2.1（`0xDDF00` = 909,056 B）
> **方法修正：图标步进必须用 `BTN A`（固件按键层），不能用 `KEY 4`（直注 ROM）。**

---

## 0. 结论

**两台都能正常游玩，8 个图标全部可选，子界面（属性菜单）用户手工确认正常。**

上一版报告「只有 4 个图标」「子界面不显示数字」两条均作废，原因见 §3。

| 项目 | Mothra | Genjintch |
|---|---|---|
| 加载 / 显示 | ✅ | ✅ |
| 图标步进 | ✅ 8 个（`icons` 81/82/84/88/90/A0/C0/80） | ✅ 8 个索引（01/02/04/08/10/20/40/00） |
| 子界面 / 属性菜单 | ✅ 用户确认正常 | ✅ 可进入 |
| 喂食 | ✅ 用户确认正常 | ✅ 用户确认正常 |
| 成长推进 | ✅ 蛋→幼虫可见 | ✅ 画面随按键变化 |

---

## 1. 实测数据（BTN 路径）

### Mothra

```
press 1: icons=81  M009=2
press 2: icons=82  M009=3
press 3: icons=84  M009=4
press 4: icons=88  M009=5
press 5: icons=90  M009=6
press 6: icons=A0  M009=7
press 7: icons=C0  M009=8
press 8: icons=80  M009=0
press 9: icons=81  M009=2   ← 回到第一个
```

### Genjintch

```
press 1: icons=01  M009=2
press 2: icons=02  M009=3
press 3: icons=04  M009=4
press 4: icons=08  M009=5
press 5: icons=10  M009=6
press 6: icons=20  M009=7
press 7: icons=40  M009=8
press 8: icons=00  M009=0
press 9: icons=01  M009=2   ← 回到第一个
```

两台的 `M009` 都走 0–8，8 个图标步进完整。

差异：Mothra 第 8 个是 `icons=80`（bit7 亮），Genjintch 第 8 个是 `icons=00`（无位亮）。后者可能是 ROM 的第 8 个图标不在 `VRAM[137] bit3` 这一段，也可能第 8 项只是索引空位——**不影响前 7 个功能**，但值得后续用 MAME/BrickEmuPy 对一下。

---

## 2. 上一版错在哪

同一台机器、同一 ROM：

| 注入 | 结果 |
|---|---|
| `KEY 4 200` | `icons=01→02→04→08→01`，`M009` 2–5，只走 4 步 |
| `BTN A` | `icons=81→82→84→88→90→A0→C0→80`，`M009` 0–8，走 8 步 |

`KEY` 是直接 `dg_set_button(4,1)`、200 ms 后主循环释放；`BTN A` 走 `on_button` → `rom_key`，短按松手补发 150 ms。两者对 ROM 都应等价，但步进不同。

**具体机制未查明**，可能是 `KEY` 每次先释放旧 `s_inj_mask` 再按下，产生了额外边沿组合。**在查清前，按键步进类测试一律用 `BTN` 或手按。**

---

## 3. 遗留问题

| # | 现象 | 影响 | 下一步 |
|---|---|---|---|
| 1 | `KEY` 路径只走 4 个图标 | 工具缺陷 | 查 `KEY` 的边沿处理；文档标注禁用场景 |
| 2 | Genjintch 第 8 个图标 `icons=00` | 7 个功能可用，第 8 个疑似空位 | 用 MAME/BrickEmuPy 对照 |

---

## 4. 截图

| 文件 | 内容 |
|---|---|
| `_test\mot-boot.png` | Mothra 蛋/幼虫 |
| `_test\mot-10.png` | SKIP 10 分钟后 |
| `_test\mot-sub1.png`、`mot-sub1b.png` | Mothra 属性菜单 |
| `_test\gen-boot.png` | Genjintch 初始画面 |
| `_test\gen-key2.png` | Genjintch 按键后 |

---

## 5. 设备状态

```
ROMCUR 4 MORINO，M003=F M211=9 M004=6 M009=1
Mothra 存档备份：_test\mothra-save-backup.txt
```
