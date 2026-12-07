# Fenestra 接入经验

> 本文件只记录与 xiaotu 相关的内容。标记为 `pending-verification` 的条目来自 2026-12-05 对 Fenestra `f9463c4` 的静态阅读，尚未在小兔双平台宿主中运行验证。

## 普通页面需显式引入 IPC 引导脚本，About 由框架处理

- 日期：2026-12-05；状态：pending-verification
- 证据：Fenestra `include/fns/frontend/ipc_client.h`；`tools/cli/src/templates_extra.cpp`；`src/kernel/runtime_about.cpp`

### 现象

只链接 `fns_kernel`、`fns_platform` 并使用 `@fenestra-js/client`，不代表普通 HTTP 页面自然拥有 `window.__fns`。

### 日志特征

若未引导，调用 IPC 时可能出现 `window.__fns 未注入`；`@fenestra-js/client` 只封装 invoke/onEvent，不负责创建桥。

### 根因

Fenestra 的普通应用模板显式引入 `fns-ipc.js`；内置 About 页则在框架内部拼装并加载该脚本。两类页面的接入方式不同。

### 修法

从锁定的 Fenestra 版本同步 IPC 引导脚本到 `frontend/src/fns-ipc.js`，在应用入口最先引入；增加版本一致性检查和最小 `about.info` 冒烟。升级 Fenestra 时同步更新，不手工修改协议实现。

### 判据

最小宿主中先验证 `window.__fns.invoke("about.info")`，再开发其他原生命令；不能仅凭页面能打开就判断 IPC 可用。

### 涉及项目

xiaotu / mdpad / mote。

## 2.0 直接采用 Fenestra v1 单 artifact 清单，不迁移 schema v2

- 日期：2026-12-05；状态：verified（契约静态核实，发布实现待实测）
- 证据：Fenestra `updater/include/fns/updater/manifest.h`、`updater/src/manifest.cpp`；2.0 已确认无 1.x 用户、不兼容旧更新协议

### 现象

旧 xiaotu schema v2 在一个清单中包含多平台、灰度/白名单、强制、最低 OS 和账套升级字段；Fenestra 内置 v1 只描述 version、release_seq、单个 url、sha256、size、notes、channel。

### 根因

两条产品线的首版策略不同：2.0 没有历史客户端，不需要旧多平台/灰度协议；继续适配 v2 只会保留无用户的历史包袱。

### 修法

删除旧 manifest_v2/guard/appcast/relayup 发布链。2.x 按 `macos-arm64`、`windows-x64-nsis`、`windows-x64-portable` 分别生成 v1 签名信封和独立 URL；`release_seq` 使用持续递增的 build。验签、渠道、防降级/replay 全部使用 Fenestra 编排。

### 判据

feed/key/state 必须属于 `xiaotu2`；不同平台或安装形态不能共用一个 artifact URL。错误签名、低 SemVer、低 seq、跨 channel 必须拒绝；不得重新引入旧灰度和强制字段。v1 没有 product/major 字段，不能宣称框架自动拒绝“签名有效但 product 错误”的清单；每次发布必须递增 SemVer，同版本 build 变化不会提示新版。

### 涉及项目

xiaotu2 / fenestra。

## 更新安装与重启必须释放单实例并完成业务收尾

- 日期：2026-12-05；状态：pending-verification
- 证据：Fenestra `updater/include/fns/updater/apply.h`、`include/fns/kernel/runtime.h`；xiaotu 现有更新停机与备份逻辑

### 现象

直接替换程序后重启，可能撞上单实例锁；数据库仍有在途写或未保存草稿时安装，会造成数据风险。

### 日志特征

Windows 新进程可能被判定为 Secondary；macOS/Windows 若未释放单实例，relaunch 行为不一致。安装器成功退出也不代表安装版本正确。

### 根因

Fenestra relaunch 文档要求先 `release_single_instance()`；`pre_apply` 是进入安装前可取消的收尾点，进入 apply 后只应做安装与校验。

### 修法

在 `pre_apply` 中等待/取消写请求、保存草稿并完成 2.x 必要备份；按实际分发形态选择 macOS app bundle、Windows NSIS 或绿色树策略，校验安装路径和版本；成功后释放单实例并保留启动参数重启。绿色 ZIP 还需先安全解压到暂存目录，Fenestra 不会自动完成这一步。

### 判据

测试必须覆盖用户取消、草稿保存失败、在途写未结束、安装器退出码为 0 但版本回读失败、重启后数据库探针失败和恢复。不能只验证“安装包能打开”。`.old` 只是备份，不是自动回滚；2.0 首版不承诺自动回滚，只提供失败诊断、重新安装和 `.old` 手动恢复，若以后要求健康检查失败自动恢复，需另建状态机。

### 涉及项目

xiaotu2 / fenestra。

## 子项目消费 Fenestra 时要控制测试与安装目标

- 日期：2026-12-05；状态：pending-verification
- 证据：`mdpad/CMakeLists.txt`；Fenestra 根 `CMakeLists.txt`

### 现象

直接 `add_subdirectory` 可能把框架自身测试、安装规则和平台依赖带入 xiaotu 构建，增加 CI 时间和目标冲突。

### 根因

Fenestra 作为独立项目与作为子目录时的默认开关不同，测试注册还受顶层 testing 配置影响。

### 修法

参照 mdpad：锁定 `FENESTRA_ROOT` 与提交，按需开启 `FENESTRA_ENABLE_UPDATER`，关闭不必要的框架测试、验收和安装；显式链接 `fns_kernel fns_platform fns_updater`，Windows 复制 WebView2 loader。

### 判据

配置后检查目标列表与 CTest 数量，确认没有意外注册框架 e2e；CI 分别验证 macOS 与 Windows，不把本机未编译的 Windows 分支标为通过。

### 涉及项目

xiaotu / mdpad / mote / fenestra。
