#include "masterdata_routes_internal.h"

namespace xiaotu {

void register_item_list_route(httplib::Server& server, Services& services);

void register_item_routes(httplib::Server& server, Services& services) {
  register_item_list_route(server, services);
}

}  // namespace xiaotu
