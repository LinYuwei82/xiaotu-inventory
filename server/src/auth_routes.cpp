#include <httplib.h>
#include <nlohmann/json.hpp>

#include <string>

#include "local_auth_common.h"
#include "xiaotu/audit.h"
#include "xiaotu/context.h"
#include "xiaotu/error.h"
#include "xiaotu/http_json.h"
#include "xiaotu/http_server.h"
#include "xiaotu/http_util.h"
#include "xiaotu/permissions.h"
#include "xiaotu/services.h"

namespace xiaotu {

void HttpServer::register_auth_routes() {
  register_me_route();
  register_bootstrap_session_route();
  register_login_route();
  register_password_change_route();
  register_logout_route();
}

}  // namespace xiaotu
