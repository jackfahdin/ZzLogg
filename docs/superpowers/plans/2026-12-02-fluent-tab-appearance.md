# Fluent 标签栏接入

**目标：** 将现有标签栏接入 ZzPureTools 的标签外观和指示条动画。
**授权与选择：** 用户请求移植，并在选项回复中选择 PivotSlide（下划线滑动）。
**设计：** 通过 ZzControlAppearance 给现有 QTabBar 设置 PivotSlide，由全局 ZzFluentStyle 绘制和驱动动画。保留现有 QTabWidget 与 CrawlerTabBar 行为。文件、筛选结果、首选项、高亮规则四处显式设置；页面内容仍即时切换，不新增整页转场或设置选项。非 Fluent 样式忽略此库属性。
**技术栈：** Qt Widgets / ZzFluentUI。

- [x] 在 tabbedcrawlerwidget.cpp、logpage.cpp、optionsdialog.cpp、highlightersdialog.cpp 的创建位置设置外观。
- [x] 构建 ci_build，运行现有文档工作区、设置主题、翻译和运行时界面测试，检查 diff。
- [x] 记录验证结果；用户随后授权提交并推送主线。

**验证：** ci_build 构建成功；document_workspace、options_theme、application_translation、runtime_contract、application_smoke 五组 CTest 全部通过；git diff --check 通过。
