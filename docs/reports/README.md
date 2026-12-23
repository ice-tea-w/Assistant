# 项目报告（PPT）

## 软件工程课程报告（dsh-ppt 生成，21 页）

- `Assistant-软件工程课程报告-v0.4.1.html` —— 交互放映版（浏览器打开；支持翻页、页码跳转、审阅批注与导出）。
- `Assistant-软件工程课程报告-v0.4.1.pptx` —— 可编辑 PPTX，可用 PowerPoint / WPS 打开并修改。
- `Assistant-软件工程课程报告-v0.4.1.pdf` —— 同内容 PDF，用于打印或提交。
- `Assistant-软件工程课程报告-v0.4.1.json` —— dsh-ppt 工程文件，可用 `ppt_edit` 继续修改或重新导出。

由 DSH 的 dsh-ppt 技能生成，主题 stripe-craft（linear-craft 品味配方）。数据来源：仓库 README、
`docs/architecture/`、`docs/devlog/`、git 历史与当前构建截图；截图位于 `assets/`。
性能数字为开发机 Release 实测（NVMe SSD，可用 `assistant_bench` 复现）。

## 早期自制报告（python-pptx，28 页）

- `Assistant-项目报告-v0.4.1.pptx` —— 28 页项目报告，2026-12-23 版（v0.4.1），含 6 张当前构建的真实界面截图。
- `Assistant-项目报告-v0.4.1.pdf` —— 同内容 PDF，便于直接预览/打印。
- `assets/` —— 报告里用到的界面截图（由 `tools` 之外的截图脚本从 `--show-panel --page=N` 的真实窗口采集）。
- `make_report.py` —— 生成脚本（python-pptx）。改了内容或截图后重跑即可：

```powershell
python docs\reports\make_report.py
```
