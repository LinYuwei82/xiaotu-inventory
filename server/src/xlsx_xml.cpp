#include "xlsx_internal.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace xiaotu::xlsx_detail {

std::string xml_escape(const std::string& value) {
  std::string out;
  out.reserve(value.size());
  for (const unsigned char ch : value) {
    switch (ch) {
      case '&':
        out += "&amp;";
        break;
      case '<':
        out += "&lt;";
        break;
      case '>':
        out += "&gt;";
        break;
      case '"':
        out += "&quot;";
        break;
      case '\'':
        out += "&apos;";
        break;
      default:
        if (ch < 0x20 && ch != '\t' && ch != '\n' && ch != '\r') break;
        out.push_back(static_cast<char>(ch));
    }
  }
  return out;
}

// 整数分 → 元，保留两位小数；全程整数运算，避免浮点误差。
std::string cents_to_yuan(std::int64_t cents) {
  const bool negative = cents < 0;
  const std::uint64_t abs =
      negative ? static_cast<std::uint64_t>(-(cents + 1)) + 1 : static_cast<std::uint64_t>(cents);
  std::string fraction = std::to_string(abs % 100);
  if (fraction.size() < 2) fraction.insert(0, 2 - fraction.size(), '0');
  return (negative ? "-" : "") + std::to_string(abs / 100) + "." + fraction;
}

std::string column_name(std::size_t index) {
  std::string name;
  for (++index; index > 0; index = (index - 1) / 26) {
    name.insert(name.begin(), static_cast<char>('A' + (index - 1) % 26));
  }
  return name;
}

std::string sanitize_sheet_name(const std::string& name) {
  std::string out;
  for (const char ch : name) {
    if (ch == '[' || ch == ']' || ch == ':' || ch == '*' || ch == '?' || ch == '/' ||
        ch == '\\') {
      out.push_back(' ');
    } else {
      out.push_back(ch);
    }
  }
  if (out.empty()) out = "报表";
  if (out.size() > 31) {
    out.resize(31);
    while (!out.empty() && out.back() == ' ') out.pop_back();
  }
  return out;
}

std::string row_xml(std::size_t row_index, const std::vector<XlsxCell>& cells, bool header) {
  const std::string row_number = std::to_string(row_index + 1);
  std::string xml = "<row r=\"" + row_number + "\">";
  for (std::size_t c = 0; c < cells.size(); ++c) {
    const XlsxCell& cell = cells[c];
    const std::string ref = column_name(c) + row_number;
    if (cell.kind == XlsxCell::Kind::Text) {
      xml += "<c r=\"" + ref + "\"";
      if (header) xml += " s=\"1\"";
      xml += " t=\"inlineStr\"><is><t xml:space=\"preserve\">" + xml_escape(cell.value) +
             "</t></is></c>";
    } else if (cell.kind == XlsxCell::Kind::Integer) {
      xml += "<c r=\"" + ref + "\"><v>" + cell.value + "</v></c>";
    } else {
      xml += "<c r=\"" + ref + "\" s=\"2\"><v>" + cell.value + "</v></c>";
    }
  }
  xml += "</row>";
  return xml;
}

std::string worksheet_xml(const std::vector<std::vector<XlsxCell>>& rows,
                          const std::vector<bool>& header_flags) {
  std::string xml;
  xml +=
      "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
      "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
      "<sheetViews><sheetView workbookViewId=\"0\"/></sheetViews>"
      "<sheetFormatPr defaultRowHeight=\"15\"/><sheetData>";
  for (std::size_t r = 0; r < rows.size(); ++r) {
    xml += row_xml(r, rows[r], r < header_flags.size() && header_flags[r]);
  }
  xml += "</sheetData></worksheet>";
  return xml;
}

const char* const kSheetPrefix =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
    "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
    "<sheetViews><sheetView workbookViewId=\"0\"/></sheetViews>"
    "<sheetFormatPr defaultRowHeight=\"15\"/><sheetData>";
const char* const kSheetSuffix = "</sheetData></worksheet>";

std::string workbook_xml(const std::string& sheet_name) {
  return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
         "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
         "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
         "<sheets><sheet name=\"" +
         xml_escape(sheet_name) + "\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>";
}

std::string styles_xml() {
  return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
         "<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
         "<numFmts count=\"1\"><numFmt numFmtId=\"164\" formatCode=\"0.00\"/></numFmts>"
         "<fonts count=\"2\">"
         "<font><sz val=\"11\"/><name val=\"Calibri\"/></font>"
         "<font><b/><sz val=\"11\"/><name val=\"Calibri\"/></font>"
         "</fonts>"
         "<fills count=\"2\">"
         "<fill><patternFill patternType=\"none\"/></fill>"
         "<fill><patternFill patternType=\"gray125\"/></fill>"
         "</fills>"
         "<borders count=\"1\"><border/></borders>"
         "<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" "
         "borderId=\"0\"/></cellStyleXfs>"
         "<cellXfs count=\"3\">"
         "<xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\"/>"
         "<xf numFmtId=\"0\" fontId=\"1\" fillId=\"0\" borderId=\"0\" xfId=\"0\" "
         "applyFont=\"1\" applyAlignment=\"1\"><alignment horizontal=\"center\"/>"
         "</xf>"
         "<xf numFmtId=\"164\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\" "
         "applyNumberFormat=\"1\"/>"
         "</cellXfs>"
         "<cellStyles count=\"1\"><cellStyle name=\"Normal\" xfId=\"0\" "
         "builtinId=\"0\"/></cellStyles>"
         "<dxfs count=\"0\"/>"
         "<tableStyles count=\"0\" defaultTableStyle=\"TableStyleMedium2\" "
         "defaultPivotStyle=\"PivotStyleLight16\"/>"
         "</styleSheet>";
}

std::string content_types_xml() {
  return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
         "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
         "<Default Extension=\"rels\" "
         "ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
         "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
         "<Override PartName=\"/xl/workbook.xml\" "
         "ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet."
         "main+xml\"/>"
         "<Override PartName=\"/xl/worksheets/sheet1.xml\" "
         "ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+"
         "xml\"/>"
         "<Override PartName=\"/xl/styles.xml\" "
         "ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>"
         "</Types>";
}

std::string root_rels_xml() {
  return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
         "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
         "<Relationship Id=\"rId1\" "
         "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/"
         "officeDocument\" Target=\"xl/workbook.xml\"/>"
         "</Relationships>";
}

std::string workbook_rels_xml() {
  return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
         "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
         "<Relationship Id=\"rId1\" "
         "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" "
         "Target=\"worksheets/sheet1.xml\"/>"
         "<Relationship Id=\"rId2\" "
         "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" "
         "Target=\"styles.xml\"/>"
         "</Relationships>";
}

}  // namespace xiaotu::xlsx_detail
