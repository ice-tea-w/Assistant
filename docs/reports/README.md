# 项目报告（PPT）

- `Assistant-项目报告-v0.4.1.pptx` —— 28 页项目报告，2026-12-23 版（v0.4.1），含 6 张当前构建的真实界面截图。
- `Assistant-项目报告-v0.4.1.pdf` —— 同内容 PDF，便于直接预览/打印。
- `assets/` —— 报告里用到的界面截图（由 `tools` 之外的截图脚本从 `--show-panel --page=N` 的真实窗口采集）。
- `make_report.py` —— 生成脚本（python-pptx）。改了内容或截图后重跑即可：

```powershell
python docs\reports\make_report.py
```

数据来源：仓库 README、`docs/architecture/`、`docs/devlog/`、git 历史；性能数字为开发机 Release 实测
（NVMe SSD，可用 `assistant_bench` 复现）。
