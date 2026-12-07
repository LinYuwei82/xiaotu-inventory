# 小兔经验库索引

> 重构方案：[体检与实施方案](../docs/重构方案-Fenestra-Vue3.md) · [文件级迁移与拆分清单](../docs/重构方案-文件级映射.md)

| 日期 | 范围 | 问题 | 结论 | 状态 / 证据 |
| --- | --- | --- | --- | --- |
| 2026-12-05 | 分叉 | 复制仓库会复制发布触发、feed、密钥目标和数据身份 | [大版本隔离](rules/release.md#大版本分叉先隔离发布目标) | 已核实旧工作流/路径；新仓尚未创建 |
| 2026-12-05 | 版本 | `2.0.0` 不能重置 build；现有版本比较在 major 更高时可能跳过 build 检查 | [build 单调规则](rules/engineering.md#仓库与产品线) | verified；`check_version_bump.py:138-147`，旧线最大 build 42 |
| 2026-12-05 | 数据 | 2.0 不兼容 1.x 数据，必须使用自己的 v1 初始 schema 和独立目录 | [数据与业务红线](rules/engineering.md#数据与业务红线) | 已确认；v40 最终结构需对象级导出验证 |
| 2026-12-05 | 发布 | 灰度比例未显式传入会默认全量，旧清单平台段还可能整段替换 | [发布链默认值](projects/xiaotu/lessons.md#发布链默认值把灰度放大成全量) | verified；`tools/release/manifest_v2.py`、发布工作流 |
| 2026-12-05 | CI | 自托管 runner 的服务身份看不到用户目录中的 Node | [runner PATH](projects/xiaotu/lessons.md#自托管-runner-的服务身份看不到用户目录工具链) | verified；历史提交与 CI 记录 |
| 2026-12-05 | CI | 同 SHA 不同触发方式一绿一红，先查实际 runner 归属 | [runner 归因](projects/xiaotu/lessons.md#同一提交不同触发方式一绿一红先查-runner-归属) | verified；历史 run 记录 |
| 2026-12-05 | 文档/协作 | 记忆卡和旧文档中的条目号、状态可能过期 | [结论回仓核实](projects/xiaotu/lessons.md#注入的记忆卡结论要回仓核实再进决策) | verified；当前文档与代码 |
| 2026-12-05 | 重构 | 静态文档的代码基线落后于 HEAD，不能据此判断功能现状 | [体检基线](projects/xiaotu/lessons.md#重构体检必须先固定-head-并区分静态事实与运行结论) | verified；HEAD `b1d3582` 与文档基线 |
| 2026-12-05 | Fenestra | 普通 HTTP 页面的 IPC 引导、About 和 updater 清单不是同一层能力 | [接入边界](projects/fenestra/lessons.md#普通页面需显式引入-ipc-引导脚本about-由框架处理) | 静态核实，待最小宿主实测 |
| 2026-12-05 | 更新 | v1 无 product 字段；每次发布需递增 SemVer；绿色 ZIP 需自行解压，`.old` 不是自动回滚 | [原生更新边界](projects/fenestra/lessons.md#20-直接采用-fenestra-v1-单-artifact-清单不迁移-schema-v2) | 契约静态核实，待双平台更新实测 |
| 2026-12-05 | 安全 | 主页面持有 IPC 与本机会话，需限制脚本外跳、新窗口和打印模板的脚本/远程资源 | [桌面边界](rules/engineering.md#http-与桌面边界) | Fenestra 导航实现静态核实，待 F1 实测 |
| 2026-12-05 | 数据 | `user_version=1` 无法区分 1.x/2.x，必须写入并校验 product/schema_line 指纹 | [数据与业务红线](rules/engineering.md#数据与业务红线) | verified；迁移加载器与 SQL 静态核实 |
| 2026-12-05 | 工程 | 单文件行数不能代表上帝函数/类，必须同时约束职责、函数、公开方法、协作依赖和依赖方向 | [文件、函数、类与模块规模](rules/engineering.md#文件函数类与模块规模) | 已确认为 2.x 硬门禁：文件 ≤500 行，无永久豁免；F1 建度量，F7 清存量 |
| 2026-12-05 | 网络部署 | 保留 `--server` 不等于保留旧浏览器 UI；桌面回环与网络浏览器共用新 Vue，但原生 IPC 只在桌面可用 | [HTTP 与桌面边界](rules/engineering.md#http-与桌面边界) | 已确认；CLI/edition 已静态核实，远程浏览器与安全验收待实施 |
| 2026-12-05 | 免登 | Windows 30 天免登必须迁移系统凭据、设置页、启动自动登录、撤销和失效处理，不能只保留开关 | [本机 30 天免登](rules/engineering.md#本机-30-天免登) | 产品决策已确认；Fenestra secret 接口静态核实，Windows 真机待验证 |
| 2026-12-05 | 数据 | 已发布迁移、金额数量、库存成本和幂等语义不属于 UI 重构范围 | [架构红线](rules/engineering.md) | 长期有效 |
