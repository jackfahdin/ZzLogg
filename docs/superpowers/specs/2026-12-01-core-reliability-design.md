# ZzLogg 核心链路复查

基线：`118e6e8`，2026-12-01。范围包括设置、搜索与高亮、文件加载与监视、会话恢复、自更新与发布。此次仅分析，未修改仓库文件。

验证：当前 Linux 构建的 CTest **95/95 通过**，日志 `/tmp/zzlogg-audit-full-tests.log`。另外用链接当前真实库的临时程序复现测试未覆盖的路径；配置和样本均使用临时目录。未进行 Windows 实机验收。测试通过不代表下面这些边界行为正确。

## 第一批：正确性与交互问题

### 1. 加载时切换编码，可能留下空白页面（优先）

- **已实测**：约 124 MiB、4,194,304 行文件，正常打开可以读完；在加载 3% 时切到 UTF-8，加载变成 Interrupted，行数变为 0，之后没有重新开始。
- 原因：`updateEncoding()` 无条件取消加载，而数据层只在换行编码参数变化时重新索引。兼容换行参数的编码切换取消后没有重启。
- 建议：仅在确实需要重新索引时取消，并保证重新排队；其余情况保留正在进行的加载。
- 位置：[crawlerwidget.cpp:1692](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/ui/src/crawlerwidget.cpp:1692)、[logdata.cpp:295](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/logdata/src/logdata.cpp:295)。

### 2. 搜索匹配成功，但带捕获组的正则可能完全不高亮

- **已实测**：`(foo)?bar` 搜索 `bar`，过滤命中但高亮范围为 0；`foo(bar)` 搜索 `foobar`，只高亮 `bar`。
- 原因：主搜索复用了自定义高亮的捕获组规则。存在捕获组时放弃整体命中，可选组未参加匹配时就没有颜色。
- 建议：主搜索按完整命中着色，自定义高亮仍保留原来的捕获组语义。
- 位置：[abstractlogview.cpp:2374](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/ui/src/abstractlogview.cpp:2374)、[highlighterset.cpp:209](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/ui/src/highlighterset.cpp:209)。

### 3. 合法的组合正则被误报为引号不配对

- **已实测**：开启正则和组合筛选，输入 `"C:\\" or "ERROR"`，第一项本应匹配 `C:\`，实际报引号不配对。
- 原因：解析器只看引号前一个字符是否为反斜杠，没有按连续反斜杠的奇偶数判断转义。
- 建议：统一扫描转义和引号边界，覆盖末尾反斜杠、转义引号、多重反斜杠。
- 位置：[regularexpression.cpp:75](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/regex/src/regularexpression.cpp:75)。

### 4. 切换高亮规则会意外修改规则参数

- **已实测**：前一规则颜色变化幅度为 15，后一规则启用颜色变化且幅度为 80；仅切换到后一规则，数值就变成 15，并触发 changed 信号。随后应用会保存这个非用户主动修改的值。
- 原因：回填复选框触发编辑槽，槽函数读取仍属于上一条规则的数值控件，覆盖了新规则数据。
- 建议：回填界面时阻断编辑信号，用户操作时才更新规则；检查整组回填是否存在同类副作用。
- 位置：[highlighteredit.cpp:89](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/ui/src/highlighteredit.cpp:89)、[highlighteredit.cpp:138](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/ui/src/highlighteredit.cpp:138)。

### 5. 设置应用失败后，部分选项已经保存

- **已实测**：修改粗体并选择无效存储目录，点击应用返回失败，界面刷新通知为 0，但内存和磁盘中的粗体设置都已变为新值；随后取消也不回退。
- 原因：先修改全局配置并写盘，再校验/安排存储迁移，后续失败直接返回。
- 建议：先完成校验，使用配置副本准备修改；明确提交边界，成功后统一保存和通知。存储迁移失败时应保持一致、可解释的设置状态。
- 位置：[optionsdialog.cpp:397](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/ui/src/optionsdialog.cpp:397)、[optionsdialog.cpp:421](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/ui/src/optionsdialog.cpp:421)。

## 第二批：大文件性能

### 6. 日志追加一行就让语法高亮从头重算

- **代码及独立探针确认**：100001 行普通日志请求尾部高亮读取 100001 行；追加一行并按生产路径失效后，又读取 100002 行。内存数据源下两轮各约 0.23 秒，真实文件读取还有额外成本。
- 原因：追加和截断统一清空全部缓存与语法检查点。
- 建议：区分追加、截断、编码切换；追加保留稳定检查点，从旧末行附近的正确状态继续解析。不要为跨行语法随意猜测初始状态。
- 风险边界：已确认重复计算；真实持续写入场景的延迟、CPU 和尾部颜色恢复时间需进一步基准测试。
- 位置：[crawlerwidget.cpp:846](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/ui/src/crawlerwidget.cpp:846)、[codesyntax.cpp:534](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/ui/src/codesyntax.cpp:534)。

### 7. 单行密集搜索命中，高亮合并成本过高

- **Release 探针实测**：10000、20000、40000 个命中，范围合并分别约 41、167、689 ms，呈平方增长。数字是单次样本，不是跨机器保证。
- 此路径在 GUI 绘制阶段执行，且早于横向可见区域裁剪；不是只有巨型文件才会遇到，约 40 KB 的密集单行即可触发大量工作。
- 建议：对已排序命中做线性批量合并，保留重叠颜色优先级；补充密集命中性能预算，再考虑可见区域优化。
- 位置：[highlightedmatch.h:133](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/ui/include/highlightedmatch.h:133)、[abstractlogview.cpp:2465](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/ui/src/abstractlogview.cpp:2465)。

### 8. 大文件变更校验不能及时取消

- **代码确认，阻塞时长未测速**：默认完整哈希检查循环不读取取消标志，而关闭页面最终同步等待工作线程退出。
- 影响：检测大文件变更时关闭标签，必须等待剩余扫描；慢盘和网络文件尤其值得测试。
- 建议：在分块读取之间检查取消，并让取消有独立状态，避免误判为文件截断。
- 位置：[logdataworker.cpp:906](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/logdata/src/logdataworker.cpp:906)、[logdataworker.cpp:210](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/logdata/src/logdataworker.cpp:210)。

## 第三批：使用连续性和更新维护

### 9. 会话恢复没有恢复阅读位置和活动标签

- **代码确认**：保存 topLine 写死为 0；恢复不使用它，并固定选择最后一个标签。已核对 ViewContext，无其他补偿字段。
- 建议：保存实际首个可见行与当前文件标识，首次加载成功后恢复；文件缩短时裁剪行号，跟随模式单独处理。
- 位置：[documentworkspace.cpp:112](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/ui/src/documentworkspace.cpp:112)、[session.cpp:201](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/ui/src/session.cpp:201)。

### 10. 更新成功后缺少缓存与备份保留策略

- **代码审查确认**：每次 portable 更新创建 UUID 暂存目录，成功后保留解压文件和完整备份；安装版也保留 ProgramData 的更新事务文件，未找到按成功状态清理的流程。
- 建议：确认新程序成功启动后，保留最近一次有效备份与所有未完成事务，按容量/时间清理其他已完成事务。不能直接删除全部更新目录。
- 位置：[portableupdateinstaller.cpp:119](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/portableupdater/portableupdateinstaller.cpp:119)、[helper_win.cpp:154](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/portableupdater/helper_win.cpp:154)、[ZzLogg.iss:404](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/packaging/windows/ZzLogg.iss:404)。

### 11. Windows 便携版更新还有两项可靠性缺口

- **空间预检**：只检查缓存卷，没有检查安装卷。跨盘安装且目标盘不足时，程序退出后才复制失败；回滚后也不自动恢复旧程序。
- **异常终止恢复**：替换记录仅在内存，使用删除旧文件再放置新文件，进程强杀/断电不进入异常回滚，存在混合版本或缺少文件的风险。
- 建议：READY 前核算两卷空间；加入持久化事务及恢复入口，采用适合 Windows 的原子替换。必须做 Windows 双卷低空间、分阶段终止 helper 的故障注入验收。
- **范围限定**：这是便携版链路的代码风险，不代表注册安装版目前也存在同样问题；本轮未在 Windows 复现断电损坏。
- 位置：[package.cpp:176](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/portableupdater/package.cpp:176)、[transaction.cpp:126](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/portableupdater/transaction.cpp:126)、[transaction.cpp:149](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/src/portableupdater/transaction.cpp:149)。

### 12. 预览版滚动发布会使旧更新清单指向的新包校验失败

- **代码确认**：用户已查到预览版本 A，但下载前发布了 B；固定下载 URL 的资产被替换，A 的签名清单长度/哈希自然不再匹配。发布窗口还可能 404。
- 建议：feed 指向带唯一版本/序列号的不可变资产，并保留至少覆盖清单有效期。当前按 commit 获取清单的修复解决清单缓存，不解决包内容被替换。
- **范围限定**：预览通道问题；稳定版已有不可覆盖约束。
- 位置：[publish_release.py:160](/home/zz/.codex/worktrees/admin-update-restart/ZzLogg/scripts/ci/publish_release.py:160)。

## 建议实施顺序

1. 先修复 1–5，补真实交互回归：加载中操作、搜索成功后的实际着色、切换编辑项不修改数据、设置失败不留下半生效状态。
2. 接着处理 6–8，以读取次数、合并复杂度、取消延迟作为验收指标。
3. 补齐 9 和 10，改善重启后的使用连续性与长期占用。
4. 按便携版/预览通道使用情况安排 11–12；Windows 验收要独立执行。

本轮最有价值的是修正这些真实行为。界面统一可以排在其后，例如快速查找仍使用固定 PNG 图标、规则编辑颜色选择器与强调色选择器不一致；优先统一已有控件的主题与交互，不必重新调整已认可的布局。
