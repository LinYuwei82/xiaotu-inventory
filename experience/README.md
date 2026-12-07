# xiaotu-inventory · 长期经验库

本目录沉淀小兔进销存可复用的问题、判断与项目规则，配合仓库 `docs/`、测试和提交历史使用。  
跨项目通用经验仍以 `lin-notes` 为上游；本库只保留与本项目直接相关、可在本仓库核实的内容。

## 与 docs 的分工

- `experience/`：为什么会踩坑、如何识别、下次依据什么判断。
- `docs/`：产品决策、操作手册、设计方案、发布步骤和某次工作的完整记录。
- 代码与测试：当前事实的最终来源。旧文档、记忆卡和本库条目都可能过期，动手前必须回仓核实。

## 目录

```text
INDEX.md                       经验索引
rules/engineering.md           架构、数据、测试与代码规模规则
rules/release.md               签名、灰度、发布和回滚规则
projects/xiaotu/lessons.md     本项目踩坑与判据
projects/fenestra/lessons.md   Fenestra 在本项目中的实测与接入约束
templates/lesson.md            新条目模板
scripts/check_secrets.py       脱敏扫描（纯 Python 标准库）
```

## 条目格式

默认使用六段：

1. **现象**：可观察到的问题，不复述方案。
2. **日志特征**：错误码、关键日志、CI 分布或测试表现；没有就写“暂无”。
3. **根因**：经证据确认的原因；未确认的推断明确标记“假设”。
4. **修法**：实际采取的动作或已批准的约束，附文件/提交/测试。
5. **判据**：下次如何快速识别、预防或验证。
6. **涉及项目**：相关仓库与适用边界。

每条注明日期、适用版本/提交和状态：

- `verified`：已有代码、测试、发布或运行证据。
- `pending-verification`：静态阅读或方案推导出的约束，尚未完成运行验证，不能写成已验证结论。
- `superseded`：已被新事实取代；保留历史并链接新条目。

## 何时更新

- 一个重构阶段完成并验证后。
- 缺陷定位、线上异常、发布或回滚结束后。
- 发现旧经验失效时：更新状态和替代链接，不直接删除历史。
- 新增一条经验时同步更新 `INDEX.md`，确保能从问题关键词找到结论。

## 脱敏硬规则

禁止把以下内容写入本库：

- 口令、访问令牌、API 密钥、私钥、签名种子；
- 账号、Apple ID、SSH 登录信息；
- 员工、客户、供应商或其他个人数据；
- 内网地址、内部主机名、私有仓库凭据；
- 真实账套内容、客户单据和可识别经营数据。

只记录脱敏后的错误码、函数名、相对路径、提交号和统计结论。扫描脚本可能误报，提交者仍需人工检查。

## 手动扫描

```bash
# 默认只扫描 experience/ 工作区
python3 experience/scripts/check_secrets.py

# 只扫描暂存区中的 experience 文件（Git 钩子使用）
python3 experience/scripts/check_secrets.py --staged

# 需要排查整个仓库时显式指定 --all；存量代码可能产生误报
python3 experience/scripts/check_secrets.py --all
python3 experience/scripts/check_secrets.py --all --staged
```

现有 `tools/hooks/pre-commit` 已追加本库的暂存区脱敏检查，并保留 PS1 BOM 与签名公钥检查。不要把 `core.hooksPath` 改到其他目录而绕过它。
