#include "xlsx_internal.h"

#include "xiaotu/error.h"

#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>

namespace xiaotu::xlsx_internal {

bool is_space(char ch) {
  return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

std::size_t find_open_tag(std::string_view xml, std::size_t from, std::string_view name) {
  std::size_t position = from;
  const std::string needle = "<" + std::string(name);
  while ((position = xml.find(needle, position)) != std::string_view::npos) {
    const std::size_t after = position + needle.size();
    if (after < xml.size() && (is_space(xml[after]) || xml[after] == '>' || xml[after] == '/')) {
      return position;
    }
    position = after;
  }
  return std::string_view::npos;
}

std::size_t tag_end(std::string_view xml, std::size_t open) {
  char quote = '\0';
  for (std::size_t i = open + 1; i < xml.size(); ++i) {
    const char ch = xml[i];
    if (quote != '\0') {
      if (ch == quote)
        quote = '\0';
    } else if (ch == '"' || ch == '\'') {
      quote = ch;
    } else if (ch == '>') {
      return i;
    }
  }
  return std::string_view::npos;
}

std::string attribute(std::string_view tag, std::string_view name) {
  const std::string needle = std::string(name) + "=";
  std::size_t position = 0;
  while ((position = tag.find(needle, position)) != std::string_view::npos) {
    const bool boundary = position == 0 || is_space(tag[position - 1]);
    if (boundary) {
      const std::size_t value_start = position + needle.size();
      if (value_start < tag.size() && (tag[value_start] == '"' || tag[value_start] == '\'')) {
        const char quote = tag[value_start];
        const std::size_t value_end = tag.find(quote, value_start + 1);
        if (value_end != std::string_view::npos) {
          return std::string(tag.substr(value_start + 1, value_end - value_start - 1));
        }
      }
    }
    position += needle.size();
  }
  return {};
}

namespace {

int hex_value(char ch) {
  if (ch >= '0' && ch <= '9')
    return ch - '0';
  if (ch >= 'a' && ch <= 'f')
    return ch - 'a' + 10;
  if (ch >= 'A' && ch <= 'F')
    return ch - 'A' + 10;
  return -1;
}

void append_utf8(std::string& out, std::uint32_t code) {
  if (code <= 0x7F) {
    out.push_back(static_cast<char>(code));
  } else if (code <= 0x7FF) {
    out.push_back(static_cast<char>(0xC0 | (code >> 6)));
    out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
  } else if (code <= 0xFFFF) {
    out.push_back(static_cast<char>(0xE0 | (code >> 12)));
    out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
  } else if (code <= 0x10FFFF) {
    out.push_back(static_cast<char>(0xF0 | (code >> 18)));
    out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
  }
}

bool parse_hex_entity(std::string_view entity, std::uint32_t& code) {
  if (entity.size() <= 2 || (entity[1] != 'x' && entity[1] != 'X'))
    return false;
  for (std::size_t k = 2; k < entity.size(); ++k) {
    const int digit = hex_value(entity[k]);
    if (digit < 0)
      return false;
    code = code * 16 + static_cast<std::uint32_t>(digit);
  }
  return true;
}

bool parse_decimal_entity(std::string_view entity, std::uint32_t& code) {
  if (entity.size() <= 1)
    return false;
  for (std::size_t k = 1; k < entity.size(); ++k) {
    if (!std::isdigit(static_cast<unsigned char>(entity[k])))
      return false;
    code = code * 10 + static_cast<std::uint32_t>(entity[k] - '0');
  }
  return true;
}

void append_named_entity(std::string& out, std::string_view entity) {
  if (entity == "amp") {
    out.push_back('&');
  } else if (entity == "lt") {
    out.push_back('<');
  } else if (entity == "gt") {
    out.push_back('>');
  } else if (entity == "quot") {
    out.push_back('"');
  } else if (entity == "apos") {
    out.push_back('\'');
  }
}

bool is_named_entity(std::string_view entity) {
  return entity == "amp" || entity == "lt" || entity == "gt" || entity == "quot" ||
         entity == "apos";
}

void append_entity(std::string& out, std::string_view value, std::size_t start, std::size_t end) {
  const std::string_view entity = value.substr(start + 1, end - start - 1);
  if (is_named_entity(entity)) {
    append_named_entity(out, entity);
    return;
  }
  std::uint32_t code = 0;
  const bool valid = !entity.empty() && entity[0] == '#' &&
                     (entity.size() > 1 && (entity[1] == 'x' || entity[1] == 'X')
                          ? parse_hex_entity(entity, code)
                          : parse_decimal_entity(entity, code));
  if (valid) {
    append_utf8(out, code);
  } else {
    out.append(value.substr(start, end - start + 1));
  }
}

std::string strip_phonetic(std::string text) {
  std::size_t position = 0;
  while ((position = text.find("<rPh", position)) != std::string::npos) {
    const std::size_t end = text.find("</rPh>", position);
    if (end == std::string::npos)
      break;
    text.erase(position, end + 6 - position);
  }
  return text;
}

} // namespace

std::string xml_unescape(std::string_view value) {
  std::string out;
  out.reserve(value.size());
  for (std::size_t i = 0; i < value.size(); ++i) {
    if (value[i] != '&') {
      out.push_back(value[i]);
      continue;
    }
    const std::size_t end = value.find(';', i + 1);
    if (end == std::string_view::npos) {
      out.push_back(value[i]);
      continue;
    }
    append_entity(out, value, i, end);
    i = end;
  }
  return out;
}

std::string collect_text(std::string_view xml) {
  const std::string cleaned = strip_phonetic(std::string(xml));
  std::string out;
  std::size_t position = 0;
  while (true) {
    const std::size_t open = find_open_tag(cleaned, position, "t");
    if (open == std::string_view::npos)
      break;
    const std::size_t end_of_tag = tag_end(cleaned, open);
    if (end_of_tag == std::string_view::npos)
      break;
    if (cleaned[end_of_tag - 1] == '/') {
      position = end_of_tag + 1;
      continue;
    }
    const std::size_t close = cleaned.find("</t>", end_of_tag + 1);
    if (close == std::string_view::npos)
      break;
    out += xml_unescape(std::string_view(cleaned).substr(end_of_tag + 1, close - end_of_tag - 1));
    position = close + 4;
  }
  return out;
}

std::vector<std::string> parse_shared_strings(const ZipArchive& archive) {
  std::vector<std::string> values;
  const ZipEntry* entry = archive.find("xl/sharedStrings.xml");
  if (entry == nullptr)
    return values;

  const std::string xml = archive.extract(*entry);
  std::size_t position = 0;
  while (true) {
    const std::size_t open = find_open_tag(xml, position, "si");
    if (open == std::string_view::npos)
      break;
    const std::size_t end_of_tag = tag_end(xml, open);
    if (end_of_tag == std::string_view::npos)
      invalid("xlsx 的共享字符串损坏");
    if (xml[end_of_tag - 1] == '/') {
      values.emplace_back();
      position = end_of_tag + 1;
      continue;
    }
    const std::size_t close = xml.find("</si>", end_of_tag + 1);
    if (close == std::string::npos)
      invalid("xlsx 的共享字符串损坏");
    values.push_back(
        collect_text(std::string_view(xml).substr(end_of_tag + 1, close - end_of_tag - 1)));
    position = close + 5;
  }
  return values;
}

} // namespace xiaotu::xlsx_internal
