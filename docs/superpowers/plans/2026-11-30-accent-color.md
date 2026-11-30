# 强调色实现计划

**目标：** 在首选项中设置并持久化全局强调色。
**规格：** ../specs/2026-11-30-accent-color-design.md
**架构：** Configuration 存储 RGB 颜色；OptionsDialog 使用 ZzColorPickerButton 编辑；UiRuntime 通过既有主题变更信号应用颜色。

- [x] 配置与运行时：在 configuration.h/.cpp 增加强调色存取与默认回退，在 uiruntime.cpp 启动及主题应用时设置控制器。验证配置保存重载、无效值、主题切换和多窗口刷新。
- [x] 首选项：在 optionsdialog.ui/.cpp 与 optionsdialogpages.cpp 添加颜色按钮，沿用应用/确定/取消行为，补全三语翻译。验证取消不保存、应用保存。
- [x] 验证：构建 ci_build，运行相关主题/翻译/运行时测试及完整 CTest，检查实际界面布局。

审查重点：旧配置默认值、取消的副作用、切换主题丢失颜色、透明色输入、后备界面覆盖配置。

验证结果：ci_build 构建成功；完整 CTest 94/94 通过；已检查浅色/深色视图页截图。独立审查发现的颜色弹层翻译遗漏已补全，并验证既有弹层随界面语言切换。
