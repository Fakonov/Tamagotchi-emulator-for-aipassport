# 会话归档（tama-passport）

本项目**没有独立的 DSH 工作区**——所有会话都发生在 `digimon-passport` 工作区里（cwd 相同）。
2026-11-12 做过一次统一整理：63 个会话 → 侧栏保留 6 个，其余归档。

因此：

- **全量索引**（含工作区、轮数、体积、路径）：`<workspace>\digimon-passport\docs\SESSION-ARCHIVE.md`
- **全文**（Markdown，可直接 grep）：`<archive>\sessions-md\`
- **原始日志**（`.zstd`，可回灌）：`<archive>\dsh-sessions-2026-11-12\`

## 与本项目直接相关的会话

| 时间 | Session | 状态 | 内容 |
|---|---|---|---|
| 11-06 20:41 | `eb7eb4d8` | 已归档 | 项目立项：Tama-Go 玩法、ROM 分析、`firmware/ai-passport-tamago-main/` 的来源 |
| 11-11 21:19 | `554d8cac` | **保留在侧栏** | 继续 tama-passport ROM 移植（主线） |
| 11-11 00:18 | `afe0184b` | **保留在侧栏** | 继续 tama-passport 刷机验证 |
| 11-11 11:52 | `b5bfb98f` | 已归档 | 拓麻歌子 P1 / P2 / ANGEL 游玩说明（语义参考） |

另外 `digimon-passport` 的若干条会话（双机联机、R2 审计、v2.1.0 收口）虽然标题写的是 digimon，
但期间的通用结论（串口限速、存档往返、模拟器 A/B）对本项目同样适用，需要时一并检索。

## 怎么查

```powershell
# 在全部归档里找某个关键词出现在哪些会话
Select-String -Path "<archive>\sessions-md\*\*.md" -Pattern "TamaGo|P1|ANGEL" -List

# 打开某一段会话原文
code "<archive>\sessions-md\--C-Users-<user>-digimon-passport--\eb7eb4d8-*.md"
```

## 以后再整理

```powershell
. "$env:USERPROFILE\passport-toolkit\env.ps1"
pt-export                 # 全文 → 归档盘
pt-prune -Keep 8          # 干跑
pt-prune -Keep 8 -Apply   # 真删（建议先完全退出 DSH）
```

