# 下载进度实现计划

**目标：** 将更新大小统一为两位小数的 MB，同时显示百分比和实时 MB/s。
**规格：** ../specs/2026-11-30-download-progress-design.md
**架构：** Qt 窗口以 QElapsedTimer 和每秒一次的 QTimer 从 DownloadSnapshot 采样；下载服务和更新协议不变。

- [x] 修改 updatecheckuitest.cpp，覆盖 MB 格式、大文件、未知大小、速度变化/停滞/重试及三语展示，运行确认新断言失败。
- [x] 修改 updatecheckdialog.h/.cpp 的大小格式和窗口计速状态；补齐 en.ts、zh_CN.ts、zh_TW.ts。
- [x] 构建 ci_build，运行完整 CTest，检查下载状态截图和代码。

审查重点：除零和负数、累计值回退、重试沿用旧速度、停滞后仍显示速度、定时器在窗口销毁后的生命周期，以及定时刷新影响更新记录滚动/选择。

验证结果：原实现的三个新增用例均按预期失败；修改后 ci_build 成功，完整 CTest 94/94 通过。已检查简体中文下载窗口截图，大小/百分比/速度排版正常。独立审查未发现需要修复的问题。
