#include "xlsx_internal.h"

#include <string>
#include <string_view>

#include "xiaotu/error.h"

namespace xiaotu::xlsx_internal {
namespace {

std::string normalize_target(std::string target) {
  if (target.front() == '/') {
    target.erase(target.begin());
  } else {
    target = "xl/" + target;
  }
  return target;
}

bool find_relationship_target(const ZipArchive& archive, std::string_view relationship,
                              std::string& target) {
  const ZipEntry* rels = archive.find("xl/_rels/workbook.xml.rels");
  if (rels == nullptr)
    return false;
  const std::string rels_xml = archive.extract(*rels);
  std::size_t position = 0;
  while (true) {
    const std::size_t open = find_open_tag(rels_xml, position, "Relationship");
    if (open == std::string_view::npos)
      break;
    const std::size_t end_of_tag = tag_end(rels_xml, open);
    if (end_of_tag == std::string_view::npos)
      break;
    const std::string_view tag = std::string_view(rels_xml).substr(open, end_of_tag - open + 1);
    if (attribute(tag, "Id") == relationship) {
      target = attribute(tag, "Target");
      return true;
    }
    position = end_of_tag + 1;
  }
  return false;
}

} // namespace

std::string resolve_first_sheet(const ZipArchive& archive) {
  const ZipEntry* workbook = archive.find("xl/workbook.xml");
  if (workbook == nullptr)
    invalid("xlsx 缺少 workbook.xml");
  const std::string workbook_xml = archive.extract(*workbook);

  std::string relationship;
  const std::size_t sheet = find_open_tag(workbook_xml, 0, "sheet");
  if (sheet != std::string_view::npos) {
    const std::size_t end_of_tag = tag_end(workbook_xml, sheet);
    if (end_of_tag == std::string_view::npos)
      invalid("xlsx 的 workbook.xml 损坏");
    relationship =
        attribute(std::string_view(workbook_xml).substr(sheet, end_of_tag - sheet + 1), "r:id");
  }

  if (!relationship.empty()) {
    std::string target;
    if (find_relationship_target(archive, relationship, target) && !target.empty()) {
      return normalize_target(target);
    }
  }
  if (archive.find("xl/worksheets/sheet1.xml") != nullptr)
    return "xl/worksheets/sheet1.xml";
  invalid("xlsx 中找不到工作表");
}

int column_index(std::string_view reference) {
  int index = 0;
  for (const char ch : reference) {
    if (ch >= 'A' && ch <= 'Z') {
      index = index * 26 + (ch - 'A' + 1);
    } else if (ch >= 'a' && ch <= 'z') {
      index = index * 26 + (ch - 'a' + 1);
    } else {
      break;
    }
  }
  return index - 1;
}

std::string column_letters(std::size_t index) {
  std::string name;
  for (++index; index > 0; index = (index - 1) / 26) {
    name.insert(name.begin(), static_cast<char>('A' + (index - 1) % 26));
  }
  return name;
}

} // namespace xiaotu::xlsx_internal
