#include <cstddef>
#include <string>
#include <string_view>

#include "process_capture_internal.h"

namespace xiaotu::process_detail {
namespace {

bool ends_with(const std::string& value, const char* needle) {
  const std::string target(needle);
  return value.size() >= target.size() &&
         value.compare(value.size() - target.size(), target.size(), target) == 0;
}

void replace_all(std::string& text, const std::string& pattern, const std::string& replacement) {
  std::size_t pos = 0;
  while ((pos = text.find(pattern, pos)) != std::string::npos) {
    text.replace(pos, pattern.size(), replacement);
  }
}

// 处理 text[index] 起始的一个片段，返回下一个未处理位置。
// %1、%n 等占位符替换为空格，%% 还原为字面 %，其余原样保留。
std::size_t append_cleaned_token(const std::string& text, std::size_t index, std::string& out) {
  if (text[index] != '%') {
    out.push_back(text[index]);
    return index + 1;
  }
  if (index + 1 >= text.size()) {
    out.push_back('%');
    return index + 1;
  }
  const char next = text[index + 1];
  if (next == '%') {
    out.push_back('%');
    return index + 2;
  }
  if (next >= '0' && next <= '9') {
    std::size_t end = index + 1;
    while (end < text.size() && text[end] >= '0' && text[end] <= '9') ++end;
    out.push_back(' ');
    return end;
  }
  if (std::string_view("nNrRtT").find(next) != std::string_view::npos) {
    out.push_back(' ');
    return index + 2;
  }
  out.push_back('%');
  return index + 1;
}

std::string remove_message_placeholders(const std::string& text) {
  std::string without;
  without.reserve(text.size());
  for (std::size_t i = 0; i < text.size();) {
    i = append_cleaned_token(text, i, without);
  }
  return without;
}

std::string collapse_whitespace(const std::string& text) {
  std::string collapsed;
  bool pending_space = false;
  for (const char ch : text) {
    if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
      pending_space = true;
      continue;
    }
    if (pending_space && !collapsed.empty()) collapsed.push_back(' ');
    pending_space = false;
    collapsed.push_back(ch);
  }
  return collapsed;
}

std::string tighten_punctuation(std::string text) {
  static const char* kNoSpaceBefore[] = {",", ".", ";", ":", "!", "?", ")", "]", "}", "，",
                                         "。", "；", "：", "！", "？", "、", "）", "】",
                                         "》", "」", "』"};
  static const char* kNoSpaceAfter[] = {"(", "[", "{", "（", "【", "《", "「", "『", ":", "："};
  std::string tight;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char ch = text[i];
    if (ch == ' ' && !tight.empty()) {
      bool drop = false;
      for (const char* punctuation : kNoSpaceBefore) {
        const std::string target(punctuation);
        if (i + target.size() <= text.size() && text.compare(i + 1, target.size(), target) == 0) {
          drop = true;
          break;
        }
      }
      if (!drop) {
        for (const char* opening : kNoSpaceAfter) {
          if (ends_with(tight, opening)) {
            drop = true;
            break;
          }
        }
      }
      if (drop) continue;
    }
    tight.push_back(ch);
  }
  return tight;
}

void remove_empty_pairs(std::string& text) {
  static const char* kPairs[] = {"()", "[]", "{}", "（）", "【】", "《》",
                                 "「」", "『』", "\"\"", "''"};
  bool changed = true;
  while (changed) {
    changed = false;
    for (const char* pair : kPairs) {
      const std::string target(pair);
      std::size_t pos = 0;
      while ((pos = text.find(target, pos)) != std::string::npos) {
        text.erase(pos, target.size());
        changed = true;
      }
    }
  }
}

void trim_orphan_punctuation(std::string& text) {
  static const char* kFront[] = {" ",  "\t", ",", "，", ";", "；", ":", "：", "、",
                                 ")",  "）", "]", "】", "}", "》", "」", "』"};
  static const char* kBack[] = {" ",  "\t", ",", "，", ";", "；", ":", "：", "、",
                                "(",  "（", "[", "【", "{", "《", "「", "『"};
  bool changed = true;
  while (changed) {
    changed = false;
    for (const char* orphan : kFront) {
      const std::string target(orphan);
      if (text.compare(0, target.size(), target) == 0) {
        text.erase(0, target.size());
        changed = true;
      }
    }
    for (const char* orphan : kBack) {
      if (ends_with(text, orphan)) {
        text.erase(text.size() - std::string(orphan).size());
        changed = true;
      }
    }
  }
}

void remove_adjacent_leading_punctuation(std::string& text) {
  static const char* kLeading[] = {":", "：", ",", "，", ";", "；", "、"};
  static const char* kEnding[] = {".", "。", "!", "！", "?", "？"};
  bool changed = true;
  while (changed) {
    changed = false;
    for (const char* leading : kLeading) {
      for (const char* ending : kEnding) {
        replace_all(text, std::string(leading) + ending, ending);
        if (text.find(std::string(leading) + ending) != std::string::npos) changed = true;
      }
    }
  }
}

}  // namespace

std::string clean_windows_error_message(const std::string& text) {
  std::string cleaned = tighten_punctuation(collapse_whitespace(remove_message_placeholders(text)));
  remove_empty_pairs(cleaned);
  trim_orphan_punctuation(cleaned);
  remove_adjacent_leading_punctuation(cleaned);
  cleaned = collapse_whitespace(cleaned);
  while (!cleaned.empty() && cleaned.front() == ' ') cleaned.erase(cleaned.begin());
  while (!cleaned.empty() && cleaned.back() == ' ') cleaned.pop_back();

  std::string sentence = cleaned;
  bool removed = true;
  while (removed && !sentence.empty()) {
    removed = false;
    for (const char* ending : {".", "。", "!", "！", "?", "？"}) {
      if (ends_with(sentence, ending)) {
        sentence.erase(sentence.size() - std::string(ending).size());
        removed = true;
      }
    }
  }
  if (sentence.empty()) cleaned.clear();
  return cleaned;
}

std::string last_output_line(const std::string& output) {
  std::size_t end = output.size();
  while (end > 0) {
    const std::size_t start = output.find_last_of('\n', end - 1);
    const std::size_t from = start == std::string::npos ? 0 : start + 1;
    std::string line = output.substr(from, end - from);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
      line.pop_back();
    }
    if (!line.empty()) {
      const std::size_t first = line.find_first_not_of(" \t");
      return first == std::string::npos ? std::string() : line.substr(first);
    }
    if (start == std::string::npos) break;
    end = start;
  }
  return {};
}

std::string compact_output(const std::string& output, std::size_t max_bytes) {
  std::string text;
  for (const char ch : output) {
    if (ch != '\r') text.push_back(ch == '\n' ? ' ' : ch);
  }
  const std::size_t first = text.find_first_not_of(" \t");
  text = first == std::string::npos ? std::string() : text.substr(first);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.pop_back();
  if (text.size() > max_bytes) {
    text.resize(max_bytes);
    text += "…";
  }
  return text;
}

}  // namespace xiaotu::process_detail
