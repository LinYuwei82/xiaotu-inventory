#include "document_routes_internal.h"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <string>

#include "xiaotu/document.h"
#include "xiaotu/context.h"
#include "xiaotu/csv.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/http_json.h"
#include "xiaotu/permissions.h"
#include "xiaotu/qty.h"
#include "xiaotu/services.h"
#include "xiaotu/xlsx.h"

namespace xiaotu {

using namespace document_route_detail;

void register_document_routes(httplib::Server& server, Services& services) {
  register_document_query_routes(server, services);
  register_document_command_routes(server, services);
  register_document_conversion_routes(server, services);
}

}  // namespace xiaotu
