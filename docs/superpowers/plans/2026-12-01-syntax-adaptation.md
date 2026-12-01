# KSyntaxHighlighting 适配实施计划

目标：开放库内语法和主题，增强日志识别并提供直观的选择、预览、导入入口。
规格：../specs/2026-12-01-syntax-adaptation-design.md
技术：Qt 6/C++，现有 KSyntaxHighlighting，QSettings。

## 任务与进展

- [x] 引擎适配：CodeSyntax 枚举完整语法/主题，保留旧键，文件名及 Logcat 检测，长行状态处理，自定义资源导入与刷新。由独立工作者负责 codesyntax.h/.cpp 和 syntaxhighlighttest.cpp，先观察测试失败再实现。
- [x] 界面与设置：根工作者负责常用菜单、搜索分类选择器、实际着色预览、浅/深配色保存、导入交互及三语言文案。新增 SyntaxHighlightingDialog；修改 MainWindow、CrawlerWidget、Configuration 和关联测试。
- [x] 集成：验证旧会话、新语言切换、自动识别、导入失败回滚、配色重开和多标签刷新、过滤视图原行状态、10 万行之后以及长行边界。
- [x] 完整构建/CTest；独立审查；真实 Qt 截图（中文浅色和深色），报告结果。

## 接口约定

CodeSyntax::LanguageEntry 增加 section 与 extensions。新定义键由引擎稳定生成，旧 24 个键保持有效。
CodeSyntax::ThemeEntry {QString name; bool dark;}，availableThemes() 枚举配色。
setThemes(lightName, darkName) 支持空名称使用对应默认主题。
resourceDirectory() 返回当前数据目录下 syntax-highlighting。
importResource(filePath, bool theme, QString* error) 验证、原子导入并通知所有实例刷新。
reloadDefinitions() 刷新已存在的实例及后续目录枚举。

## 审查重点

错误扩展名/未知扩展名不能误判成另一种语言；.log 的 Logcat 内容需可识别。
旧 cpp/java 等会话键必须恢复；隐藏的内部辅助语法不应提供为用户选择项。
取消对话框不保存语法/配色；导入动作是独立、明确的持久操作。
导入损坏资源不得覆盖有效资源；多文档状态不得使用重载前的定义状态。
大文件和极长行不能无限分配或阻塞，不能跳过多行开头后错误着色后续内容。

## 验证记录

- `cmake --build out/build/highlight --target ci_build -j 8`：成功。
- `QT_QPA_PLATFORM=offscreen ctest --test-dir out/build/highlight --output-on-failure -j 4`：94/94 通过（最终运行 19.88 秒）。
- Xvfb 原生 xcb 运行 `syntaxDialogTranslatesAndRenders`：3 passed，0 failed；验证中文热切换、扩展名搜索、真实预览着色与状态栏 Logcat 自动识别。截图位于构建目录的 `tests/ui_acceptance/ui-captures/xcb/syntax-*.png`。
- 独立只读审查已完成，无 Critical。发现的引擎版本和主题颜色格式校验问题，以及关联的缺失匹配规则/关键词列表检查均经失败测试复现，再修复通过；无效导入保留现有文件。
- 审查中的大写扩展名兼容和预览总大小边界按功能完整性处理：分别复现 FILE.XML/FILE.PY/FILE.CPP 识别失败、32 条 3 KB 日志预览为空，修复后通过。保留 .C 的精确匹配优先级。
- 额外校验规则 XML 的可选 lineEndContext：省略时沿用库的默认 #stay，先观察导入失败再修复通过。
- 预览与主视图使用前景色；搜索与自定义高亮优先级保留，界面和手册已说明。极端源码长行仍保守降级，防止伪造跨行状态。
- 仅完成 Linux 构建、自动化与截图验证；Windows/macOS 实机外观未验证。
- 用户查看效果后要求分开提交：搜索栏悬浮提示修复与本次语法适配各自提交，暂不推送。
