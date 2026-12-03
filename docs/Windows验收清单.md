# Windows 验收清单（12600k 实机）

适用版本：1.0.42。目标：确认 MSVC 构建、未签名安装包、安装/启动/业务/升级/卸载全链路在真实 Windows 上可用。

> 本清单此前的实机核对记录在 1.0.28–1.0.34；再次执行时按当前版本号填写，不要沿用旧记录。

自动化优先：安装/覆盖/卸载/业务冒烟用 `tools\win\verify.ps1`，窗口记忆/打印预览/WebView2 缺失提示用 `tools\win\ui-checks.ps1`（需交互式桌面会话）；本清单保留给需要人工观察的项。

用法：逐条执行，在「结果」列填 **通过 / 不通过 / 未测**，附截图或命令输出；失败项贴完整报错原文，不要概括。

环境记录（先填）：

| 项 | 值 |
| --- | --- |
| Windows 版本 / 内部版本 | |
| 是否全新机器或干净账户 | |
| Visual Studio / MSVC 版本 | |
| CMake / Ninja 版本 | |
| 是否已装 WebView2 Runtime（版本号） | |

## 1. MSVC 编译

- [ ] 拉取 `main`，记录 commit：`git rev-parse --short HEAD`。
- [ ] 配置：`cmake --preset windows-app`（桌面版；只验服务端可用 `windows-release`）
- [ ] 构建：`cmake --build --preset windows-app`
- [ ] 测试：`ctest --test-dir build\windows --output-on-failure`

结果：______；commit：______；ctest 通过数：____ / ____。

### 1.1 C7560 生效（不再需要 `/we7560`）

- [ ] 在 VS 开发者命令行执行探针，确认指定初始化器错序被当作错误：

  ```bat
  > probe.cpp (
  echo struct S { int a; int b; };
  echo S s{ .b = 2, .a = 1 };
  )
  cl /nologo /std:c++20 /c probe.cpp
  ```

  期望：编译失败，报 **C7560**（designated initializers 顺序与声明不一致）。记下完整报错。
- [ ] 撤掉探针文件，确认没有留在仓库或构建目录里。
- [ ] 确认构建参数**不含** `/we7560`：`Select-String -Path build\windows\build.ninja -Pattern "/we7560"` 应无输出（MSVC 14.44 视其为无效参数，C7560 默认已是 error）。

结果：______；报错原文：______。

### 1.2 `/MT` 静态运行库

- [ ] `dumpbin /dependents build\windows\server\xiaotu-server.exe | findstr /i "vcruntime msvcp"`
  期望：**无输出**（不依赖 `vcruntime140.dll` / `msvcp140.dll`）。
- [ ] 对 `xiaotu-shell.exe` 重复一次，期望同样无输出。
- [ ] 服务端与壳的 exe 都存在：
  `build\windows\server\xiaotu-server.exe`、`build\windows\shell\win\xiaotu-shell.exe`
  （`windows-app` 预设的产物；旧的独立构建 `shell\win\build\xiaotu-shell.exe` 打包脚本也会兼容查找）。

结果：______。

## 2. 安装包

- [ ] 从 CI artifact `xiaotu-win-installer`（`windows-build.yml`）或 `xiaotu-windows-release`（`release-windows.yml`）下载，记录完整文件名与大小。
- [ ] 打开包内 `SIGNING.txt`，记录全文。
- [ ] 确认它与安装包实际签名状态一致：未签名包应写「未签名」，已签名包应写「已签名」且 `Get-AuthenticodeSignature` 为 `Valid`，不能两者矛盾。
- [ ] 右键包内 `xiaotu-server.exe` → 属性 → 详细信息，`文件版本`应为 1.0.42（与仓库根 `VERSION.txt` 一致，不能为空）；`xiaotu-shell.exe` 同样有值。

文件名：______；大小：______；`SIGNING.txt`：______。

## 3. 安装

- [ ] 在全新机器或清干净的账户上运行安装包。
- [ ] 全程**没有 UAC 提权弹窗**（`PrivilegesRequired=lowest`）。
- [ ] 安装路径为 `%LOCALAPPDATA%\Programs\小兔进销存`。
- [ ] 开始菜单出现「小兔进销存」（有壳时为窗口入口，无壳时为「浏览器访问」）。
- [ ] 有 `xiaotu-shell.exe` 时，桌面出现「小兔进销存」快捷方式（安装时勾选了桌面图标）。
- [ ] 数据目录为 `%LOCALAPPDATA%\com.simem.xiaotu`，安装后尚未启动时不生成数据库属正常。
- [ ] 缺 WebView2 的机器上，向导「附加任务」出现默认勾选的「下载并安装 WebView2 运行环境」；联网安装后壳可直接打开（取消勾选或断网时，完成页仍出现官方安装入口）。
- [ ] 静默安装（`/VERYSILENT /SUPPRESSMSGBOXES /NORESTART`）退出码 0，全程无弹窗等待；缺 WebView2 的机器上装完 Runtime 已就位。
- [ ] 在**无 WebView2 的干净 Win10 快照**里运行 `packaging\win\test_first_install.ps1`，报告为 `PASS`；参考基线：总耗时 67.6 s，其中 WebView2 引导器 64.9 s（Win10 Pro 19041，4 vCPU / 6 GB）。

结果：______；实际路径：______。

## 4. 首次启动

- [ ] 双击桌面/开始菜单入口，单机版能打开并显示登录或首屏。
- [ ] 首次使用按提示设置管理员口令，能登录。
- [ ] `%LOCALAPPDATA%\com.simem.xiaotu\app.db` 生成。
- [ ] `%LOCALAPPDATA%\com.simem.xiaotu\shell-boot.log` 首行为 `--- <本地时间> shell boot version=1.0.42 build=<构建号> pid=<pid> ---`，后续含 `server已拉起`、`拿到访问地址`、`导航开始`；文件超过 256 KB 时会轮转为 `shell-boot.log.1`。
- [ ] WebView2 缺失场景（虚拟机里先卸载 WebView2）：双击壳应给出明确提示，而不是白屏或闪退；按提示装回 WebView2 后可正常打开。
- [ ] 浏览器模式：`xiaotu-server.exe --server --port 8080` 能启动，浏览器打开 `http://localhost:8080/` 可登录。

结果：______；WebView2 缺失时实际表现：______。

## 5. 业务冒烟

确认「装出来的包真能用」，不是重复跑测试：

- [ ] 新建商品 1 个（填名称、单位、售价），保存成功。
- [ ] 新建客户 1 个，保存成功。
- [ ] 开一张采购入库单（商品、数量 10、单价 10），保存并审核。
- [ ] 库存余额中该商品数量为 10、金额为 100.00。
- [ ] 库存流水能查到这张入库单。
- [ ] 销售明细或采购明细导出 CSV，文件能打开且数字与页面一致。
- [ ] 打开审计页，能看到登录、建档、审核三类记录。

结果：______；异常项：______。

## 6. 升级

- [ ] 先安装上一版本（若有旧包）；没有旧包时用同版本覆盖安装。
- [ ] 覆盖安装前，在数据目录放一条可见数据（如新建商品「升级前测试」）。
- [ ] 覆盖安装完成后，数据目录未被清空，「升级前测试」仍在。
- [ ] 启动后数据库正常迁移（日志无迁移错误），`/api/health` 返回的 `schema_version` 为 v40。
- [ ] 关于/诊断处显示的版本号为新版本 1.0.42。
- [ ] relayup 更新：安装版自 1.0.39 起改为 Inno 全量更新，壳与 `xiaotu-server.exe` 一起升级（会完整安装一次并重启）；1.0.36–1.0.38 的安装版只替换 `xiaotu-shell.exe`。绿色版始终按 `archive` 模式整树替换程序目录，数据目录不变。
- [ ] 1.0.35 及更早、1.0.36/1.0.37 客户端按发行说明手动安装一次 1.0.42；1.0.38 起应用内更新恢复可用，1.0.41 起随包 relayup 升级到 0.3.7。
- [ ] 更新失败或新壳未就绪时，relayup 回滚二进制；1.0.38 起壳侧看门狗重新拉起程序并提示手动安装。

结果：______；`schema_version`：______。

## 7. 卸载

- [ ] 控制面板或设置中卸载。
- [ ] 程序目录 `%LOCALAPPDATA%\Programs\小兔进销存` 被清空或删除。
- [ ] 数据目录 `%LOCALAPPDATA%\com.simem.xiaotu` **保留**，卸载时弹窗提示该路径。
- [ ] 开始菜单与桌面快捷方式被清除。
- [ ] 注册表卸载项被清除：`HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\*` 下不再有「小兔进销存」。

结果：______；残留项：______。

## 8. 回报格式

每条给「通过 / 不通过 / 未测」+ 证据：

```text
[编号] 结果：通过/不通过/未测
证据：截图文件名 或 命令输出
备注：（失败时贴完整报错原文，不要概括）
```

汇总时列出：通过 __ 条、不通过 __ 条、未测 __ 条；不通过项按严重度排序。

## 已知不能验（不要白费力气）

- **真实针式打印机**：本机无设备，套打偏差、连续走纸、多层复写无法验；见 `docs/M4打印验收清单.md` 的「待真机」。
- **签名后的 SmartScreen 表现**：当前包未签名，只能验「未签名时如何放行」；签名后的信誉表现需购买证书后再看。
- **Apple 公证 / Gatekeeper 正式放行**：macOS 侧事项，Windows 机器无法验证。
