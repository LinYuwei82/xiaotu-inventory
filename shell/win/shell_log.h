#pragma once

// 壳的启动耗时日志（shell-boot.log）：相对 WinMain 入口的毫秒数 + 阶段名。
// 每次启动先写一行头（时间/版本/构建号/pid）；文件超过 256 KB 时轮转为
// shell-boot.log.1（只保留上一份）。所有失败静默，绝不因为日志影响启动。

namespace xiaotu::shell {

// 在 WinMain 最开头调用一次：记录计时起点、按需轮转日志并写启动头行。
void boot_log_init();

// 追加一行 "<ms>ms <stage>"。
void boot_log(const wchar_t* stage);

}  // namespace xiaotu::shell
