// 命令行解析；各数值选项仍使用原来的 stoi/stod 转换。
#pragma once

#include <array>
#include <iostream>
#include <stdexcept>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "options.h"

namespace db_bench {

inline PhaseSpec parse_phase(const std::string& text) {
  PhaseSpec spec;
  std::stringstream stream(text);
  std::string item;
  while (std::getline(stream, item, ',')) {
    const auto equal = item.find('=');
    if (equal == std::string::npos) continue;
    const std::string key = item.substr(0, equal);
    const int value = std::stoi(item.substr(equal + 1));
    if (key == "writers") spec.writers = value;
    if (key == "readers") spec.readers = value;
  }
  return spec;
}

enum class OptionKind { kInt, kDouble, kString, kPhase };

struct ValueOption {
  std::string_view name;
  OptionKind kind;
  int Options::*int_value = nullptr;
  double Options::*double_value = nullptr;
  std::string Options::*string_value = nullptr;
};

inline constexpr std::array<ValueOption, 11> kValueOptions = {{
    {.name = "--writers", .kind = OptionKind::kInt, .int_value = &Options::writers},
    {.name = "--readers", .kind = OptionKind::kInt, .int_value = &Options::readers},
    {.name = "--duration", .kind = OptionKind::kDouble, .double_value = &Options::duration},
    {.name = "--warmup", .kind = OptionKind::kDouble, .double_value = &Options::warmup},
    {.name = "--lines", .kind = OptionKind::kInt, .int_value = &Options::lines},
    {.name = "--items", .kind = OptionKind::kInt, .int_value = &Options::items},
    {.name = "--seed-docs", .kind = OptionKind::kInt, .int_value = &Options::seed_docs},
    {.name = "--read-think-ms",
     .kind = OptionKind::kDouble,
     .double_value = &Options::read_think_ms},
    {.name = "--wal-max-mb", .kind = OptionKind::kDouble, .double_value = &Options::wal_max_mb},
    {.name = "--phase", .kind = OptionKind::kPhase},
    {.name = "--db-dir", .kind = OptionKind::kString, .string_value = &Options::db_dir},
}};

inline const ValueOption* find_value_option(const std::string& arg) {
  for (const auto& option : kValueOptions) {
    if (option.name == arg) return &option;
  }
  return nullptr;
}

inline void apply_value_option(const ValueOption& option, const std::string& value,
                               Options& options, std::vector<std::string>& phases) {
  switch (option.kind) {
    case OptionKind::kInt:
      options.*(option.int_value) = std::stoi(value);
      break;
    case OptionKind::kDouble:
      options.*(option.double_value) = std::stod(value);
      break;
    case OptionKind::kPhase:
      phases.push_back(value);
      break;
    case OptionKind::kString:
      options.*(option.string_value) = value;
      break;
  }
}

inline std::string next_value(int argc, char** argv, int& index, const std::string& arg) {
  if (index + 1 >= argc) throw std::runtime_error("缺少参数值: " + arg);
  return argv[++index];
}

inline void print_usage(const char* program) {
  std::cout << "用法: " << program
            << " [--writers N] [--readers N] [--duration S] [--warmup S]"
               " [--lines N] [--items N] [--seed-docs N] [--read-think-ms MS]"
               " [--wal-max-mb MB] [--phase writers=W,readers=R ...] [--db-dir DIR]"
               " [--keep-db]\n";
}

// 返回 false 表示 --help 要求立即结束；未知参数和缺值仍抛出原异常。
inline bool parse_argument(int argc, char** argv, int& index, Options& options,
                           std::vector<std::string>& phases) {
  const std::string arg = argv[index];
  if (arg == "--help" || arg == "-h") {
    print_usage(argv[0]);
    return false;
  }
  if (arg == "--keep-db") {
    options.keep_db = true;
    return true;
  }
  const ValueOption* option = find_value_option(arg);
  if (option == nullptr) throw std::runtime_error("未知参数: " + arg);
  const std::string value = next_value(argc, argv, index, arg);
  apply_value_option(*option, value, options, phases);
  return true;
}

inline void finalize_phases(Options& options, const std::vector<std::string>& phase_texts) {
  if (phase_texts.empty()) {
    options.phases.emplace_back(options.writers, options.readers);
    return;
  }
  for (const auto& phase : phase_texts) {
    const auto spec = parse_phase(phase);
    options.phases.emplace_back(spec.writers, spec.readers);
  }
}

inline bool parse_args(int argc, char** argv, Options& options) {
  std::vector<std::string> phases;
  for (int index = 1; index < argc; ++index) {
    if (!parse_argument(argc, argv, index, options, phases)) return false;
  }
  finalize_phases(options, phases);
  return true;
}

}  // namespace db_bench
