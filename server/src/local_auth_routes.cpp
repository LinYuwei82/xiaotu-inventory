#include <httplib.h>
#include <nlohmann/json.hpp>

#include <string>

#include "local_auth_common.h"
#include "xiaotu/audit.h"
#include "xiaotu/context.h"
#include "xiaotu/http_guard.h"
#include "xiaotu/http_json.h"
#include "xiaotu/http_server.h"
#include "xiaotu/http_util.h"
#include "xiaotu/services.h"

namespace xiaotu {

void HttpServer::register_local_auth_routes() {
  register_local_password_setup_routes();
  register_local_remember_exchange_route();
  register_local_remember_setting_routes();
  register_local_remember_clear_route();
}

}  // namespace xiaotu
