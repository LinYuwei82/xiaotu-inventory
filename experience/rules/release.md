# 发布规则

## 大版本分叉先隔离发布目标

- 完整复制仓库会同时复制 tag 触发、Release 目标、OSS 路径、签名公钥和 CI secrets。新仓首次打 tag 前，必须停用或改道旧发布/回滚工作流。
- 新远端未禁用自动流水线前，禁止 `git push --mirror`：它会把旧 `xiaotu-v1*` tag 推上去并可能立即触发发布。先推清理后的分支，确认无运行任务后再按需同步历史 tag。
- 2.x 使用独立 product（建议 `xiaotu2`）、`xiaotu2/` OSS prefix、独立签名密钥、独立 Release 仓库和最小权限凭据；不能只改 `VERSION.txt`。
- 首次非 dry-run 前，核对 `GITHUB_REPOSITORY`、tag 前缀、manifest product、feed URL、OSS key、key id 和构建号，并只读回读旧 stable feed，确认 1.x 未被改写。
- 1.x 与 2.x 不自动跨大版本升级；2.x 只接受 `xiaotu2` 独立信任根的 Fenestra v1 清单。无历史用户，不保留 schema v2、灰度/白名单/强制或旧客户端兼容。
- 首版按 macOS arm64、Windows x64 NSIS、Windows x64 绿色版分别发布；每个 manifest 只指向一个对应 artifact，不能把安装包更新到另一种安装形态。
- build 号不随 `2.0.0` 重置。新仓保留的旧 tag 只作历史与下界，2.x 发布 tag 使用独立前缀和独立序列，build 仍严格递增。

## 1.x 历史发布规则（仅旧仓，不适用于 2.x 新工具）

以下条目只用于维护旧仓 1.x，不得据此在 2.x 恢复 schema v2：

- 旧发布工作流必须显式解析“手动输入优先，其次仓库变量”；缺失或非 0–100 整数时失败，不得默认 100。
- 旧主清单与壳清单必须传入同一灰度比例；`--prev` 合并线上平台段时防止整段替换丢失灰度。
- 旧 `0` 停量档、白名单和 mandatory 语义保持不变。
- 旧 Ed25519 公钥、key id、canonical payload 和重签流程不得因 2.x 新密钥而改动。

## 2.x 验签与线上回读

- 2.x 使用全新 Ed25519 信任根和 Fenestra 签名信封；旧 1.x 公钥/私钥不复制为 2.x 信任锚。
- 每次发布递增 SemVer；build 只作持续递增的 release_seq。Fenestra 不判断是否有新版且不比较 build，控制器必须自行比较 SemVer。v1 清单没有 product/major 字段，不得声称框架会自动拒绝错误 product。
- 清单修改后必须重新签名并 verify；verify 必须发生在最终签名之后。
- 发布完成后只读回读 `xiaotu2` 对应平台/形态的清单，核对 version、release_seq、channel、url、sha256、size 和 key id；不能从本地文件或脚本日志推断线上状态。
- tag 推送成功不等于发布完成。Release 资产、清单、签名和实际客户端升级路径都验证后才能报告成功。
- 保留撤回清单、停止更新和上一稳定包回退能力；回退不能降低防降级/replay 状态到可被重放包利用的程度。

## CI 与自托管 runner

- 新增“缺依赖即失败”的硬门禁时，同一变更必须让所有相关 CI 路径具备该依赖，并打印工具版本用于分诊。
- Windows 服务方式运行的自托管 runner 只继承服务可见的系统环境，不能假设交互登录会话的用户 PATH 对作业可见。
- 同一 SHA 不同触发方式一绿一红时，先比较实际 job labels、runner、环境和触发脚本，再判断是否为代码回归。
- 只在 Windows 编译的分支不能靠 macOS 本地验证声称通过；CI 首编译是必要门禁，结论要落到具体 job/step。

## 版本与构建号

- 产品版本、构建号、schema、API 版本和 Fenestra pin 是不同事实，不得混为一个“版本号”。
- 发布构建必须显式提供构建号；开发占位构建不能用于发布。
- Fenestra 依赖锁定到经过本项目完整 smoke 的提交；升级 pin 是独立变更，必须验证 IPC、About、更新和双平台壳。
