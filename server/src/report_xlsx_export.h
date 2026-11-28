#pragma once

#include <httplib.h>

#include <memory>
#include <string>

#include "xiaotu/xlsx.h"

namespace xiaotu {

class ExportLease;

namespace report_common {

bool xlsx_requested(const httplib::Request& req);

void xlsx_preamble(XlsxSheet& sheet, const std::string& title, const std::string& scope);

void xlsx_preamble(XlsxStreamWriter& sheet, const std::string& title, const std::string& scope);

void send_xlsx(httplib::Response& res, const std::string& filename, const std::string& body,
               std::shared_ptr<ExportLease> lease = nullptr);

// 把已生成的 xlsx 临时文件按块写给客户端，响应结束后删掉临时文件。
void send_xlsx_file(httplib::Response& res, const std::string& filename,
                    const std::string& path, std::shared_ptr<ExportLease> lease = nullptr);

}  // namespace report_common
}  // namespace xiaotu
