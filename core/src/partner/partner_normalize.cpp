#include "partner/partner_preview_internal.h"

#include <string>

namespace xiaotu::partner_preview_internal {
namespace {

bool decode_lead(unsigned char lead, char32_t& cp, std::size_t& extra) {
  if (lead < 0x80) {
    cp = lead;
    extra = 0;
  } else if ((lead & 0xE0) == 0xC0) {
    cp = lead & 0x1F;
    extra = 1;
  } else if ((lead & 0xF0) == 0xE0) {
    cp = lead & 0x0F;
    extra = 2;
  } else if ((lead & 0xF8) == 0xF0) {
    cp = lead & 0x07;
    extra = 3;
  } else {
    return false;
  }
  return true;
}

bool decode_continuations(std::string_view text, std::size_t i, std::size_t extra,
                          char32_t& cp) {
  for (std::size_t k = 1; k <= extra; ++k) {
    const auto ch = static_cast<unsigned char>(text[i + k]);
    if ((ch & 0xC0) != 0x80) return false;
    cp = (cp << 6) | (ch & 0x3F);
  }
  return true;
}

std::u32string decode_utf8(std::string_view text) {
  std::u32string out;
  out.reserve(text.size());
  std::size_t i = 0;
  while (i < text.size()) {
    char32_t cp = 0;
    std::size_t extra = 0;
    if (!decode_lead(static_cast<unsigned char>(text[i]), cp, extra)) {
      ++i;
      continue;
    }
    if (i + extra >= text.size() + (extra == 0 ? 1 : 0)) break;
    if (!decode_continuations(text, i, extra, cp)) {
      ++i;
      continue;
    }
    out.push_back(cp);
    i += extra + 1;
  }
  return out;
}

std::string encode_utf8(const std::u32string& text) {
  std::string out;
  out.reserve(text.size() * 3);
  for (char32_t cp : text) {
    if (cp < 0x80) {
      out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
      out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }
  return out;
}

char32_t normalize_code_point(char32_t cp) {
  if (cp >= 0xFF01 && cp <= 0xFF5E) cp -= 0xFEE0;
  if (cp == 0x3000) cp = U' ';
  if (cp >= U'a' && cp <= U'z') cp = cp - U'a' + U'A';
  if (cp == U'\t' || cp == U'\n' || cp == U'\r') cp = U' ';
  return cp;
}

std::u32string collapse_spaces(const std::u32string& decoded) {
  std::u32string collapsed;
  bool previous_space = true;
  for (char32_t cp : decoded) {
    cp = normalize_code_point(cp);
    if (cp == U' ') {
      if (!previous_space) collapsed.push_back(cp);
      previous_space = true;
    } else {
      collapsed.push_back(cp);
      previous_space = false;
    }
  }
  while (!collapsed.empty() && collapsed.back() == U' ') collapsed.pop_back();
  return collapsed;
}

// 全角转半角、英文转大写、空白折叠；比较口径与方案第 3.1 节一致。
std::string normalize_common(std::string_view text) {
  return encode_utf8(collapse_spaces(decode_utf8(text)));
}

}  // namespace

std::string normalize_name(std::string_view text) { return normalize_common(text); }

std::string normalize_tax_no(std::string_view text) {
  const std::string common = normalize_common(text);
  std::string out;
  for (const char ch : common) {
    if (ch != ' ' && ch != '-') out.push_back(ch);
  }
  return out;
}

std::string normalize_phone(std::string_view text) {
  const std::string common = normalize_common(text);
  std::string out;
  for (const char ch : common) {
    if (ch != ' ' && ch != '-' && ch != '(' && ch != ')' && ch != '+') out.push_back(ch);
  }
  if (out.size() > 11 && out.rfind("86", 0) == 0) out = out.substr(2);
  return out;
}

PreviewSide side_of_key(std::string_view key) {
  if (key.rfind("C:", 0) == 0) return PreviewSide::Customer;
  if (key.rfind("S:", 0) == 0) return PreviewSide::Supplier;
  if (key.rfind("P:", 0) == 0) return PreviewSide::Partner;
  return PreviewSide::LedgerOnly;
}

}  // namespace xiaotu::partner_preview_internal
