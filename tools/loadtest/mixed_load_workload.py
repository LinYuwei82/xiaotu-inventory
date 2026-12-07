"""Data preparation and request mix for mixed_load."""

import time

from load_client import Client, ONE, SEQ_OPS, SEED_QTY, balance_by_item, login, timed

ITEMS = 4


def ensure_master_data(admin, collector):
    warehouses = admin.json("GET", "/api/warehouses")
    active = [row for row in warehouses if row.get("status")]
    if not active:
        raise SystemExit("没有可用仓库，无法压测")
    warehouse_id = active[0]["id"]

    items = {row["code"]: row["id"] for row in admin.json("GET", "/api/items")}
    for index in range(1, ITEMS + 1):
        code = f"LOAD-ITEM-{index}"
        if code not in items:
            created = admin.json(
                "POST",
                "/api/items",
                {"code": code, "name": f"压测商品 {index}", "unit_id": 7, "unit": "千克"},
            )
            items[code] = created["id"]

    suppliers = {row["code"]: row["id"] for row in admin.json("GET", "/api/suppliers")}
    if "LOAD-SUP" not in suppliers:
        suppliers["LOAD-SUP"] = admin.json(
            "POST", "/api/suppliers", {"code": "LOAD-SUP", "name": "压测供应商"}
        )["id"]

    customers = {row["code"]: row["id"] for row in admin.json("GET", "/api/customers")}
    if "LOAD-CUS" not in customers:
        customers["LOAD-CUS"] = admin.json(
            "POST", "/api/customers", {"code": "LOAD-CUS", "name": "压测客户"}
        )["id"]

    item_ids = [items[f"LOAD-ITEM-{index}"] for index in range(1, ITEMS + 1)]
    # 每个商品先入一大笔库存，压测期间的销售出库不会因为缺货失败。
    for item_id in item_ids:
        admin.json(
            "POST",
            "/api/documents",
            {
                "doc_type": "PUR_IN",
                "warehouse_id": warehouse_id,
                "partner_id": suppliers["LOAD-SUP"],
                "lines": [{"item_id": item_id, "qty": SEED_QTY, "price_cents": 100}],
            },
        )
    baseline = balance_by_item(admin)
    print(f"准备完成：仓库 {warehouse_id}，商品 {item_ids}，每项入库 {SEED_QTY}")
    return warehouse_id, item_ids, suppliers["LOAD-SUP"], customers["LOAD-CUS"], baseline


def ensure_users(admin, count, password):
    existing = {row["username"] for row in admin.json("GET", "/api/users")}
    names = []
    for index in range(1, count + 1):
        username = f"load{index:02d}"
        names.append(username)
        if username in existing:
            continue
        admin.json(
            "POST",
            "/api/users",
            {
                "username": username,
                "display_name": f"压测 {index:02d}",
                "role": "operator",
                "password": password,
            },
        )
    print(f"压测账号：{names}")
    return names


def worker(index, args, collector, deadline_holder, login_barrier, go,
           warehouse_id, item_ids, supplier_id, customer_id):
    client = Client(args.base)
    timed(collector, "login", lambda: login(client, args.usernames[index], args.password))
    # 所有账号登录完成后再一起开跑，避免登录风暴混进单据/报表的稳态延迟。
    login_barrier.wait()
    go.wait()

    counter = 0
    seq = SEQ_OPS[index % len(SEQ_OPS):] + SEQ_OPS[:index % len(SEQ_OPS)]
    while time.time() < deadline_holder["deadline"]:
        op = seq[counter % len(seq)]
        item_id = item_ids[(counter + index) % len(item_ids)]
        counter += 1
        run_operation(
            op, client, collector, warehouse_id, item_id, supplier_id, customer_id
        )
        time.sleep(0.005)
    client.close()


def _document(doc_type, warehouse_id, partner_id, item_id, price_cents,
              save_as_draft=False):
    body = {
        "doc_type": doc_type,
        "warehouse_id": warehouse_id,
        "partner_id": partner_id,
    }
    if save_as_draft:
        body["save_as_draft"] = True
    body["lines"] = [{"item_id": item_id, "qty": "1.25", "price_cents": price_cents}]
    return body


def _approve_in(client, collector, warehouse_id, item_id, supplier_id):
    result = timed(
        collector,
        "doc_approve_in",
        lambda: client.json(
            "POST",
            "/api/documents",
            _document("PUR_IN", warehouse_id, supplier_id, item_id, 100),
        ),
    )
    if result:
        collector.record_doc("PUR_IN", item_id, ONE)


def _approve_out(client, collector, warehouse_id, item_id, customer_id):
    result = timed(
        collector,
        "doc_approve_out",
        lambda: client.json(
            "POST",
            "/api/documents",
            _document("SAL_OUT", warehouse_id, customer_id, item_id, 150),
        ),
    )
    if result:
        collector.record_doc("SAL_OUT", item_id, -ONE)


def _approve_draft(client, collector, warehouse_id, item_id, supplier_id):
    draft = timed(
        collector,
        "doc_draft",
        lambda: client.json(
            "POST",
            "/api/documents",
            _document("PUR_IN", warehouse_id, supplier_id, item_id, 100, True),
        ),
    )
    if draft:
        approved = timed(
            collector,
            "doc_approve",
            lambda: client.json("POST", f"/api/documents/{draft['id']}/approve"),
        )
        if approved is not None:
            collector.record_doc("PUR_IN", item_id, ONE)


def run_operation(op, client, collector, warehouse_id, item_id, supplier_id, customer_id):
    if op == "in":
        _approve_in(client, collector, warehouse_id, item_id, supplier_id)
    elif op == "out":
        _approve_out(client, collector, warehouse_id, item_id, customer_id)
    elif op == "draft":
        _approve_draft(client, collector, warehouse_id, item_id, supplier_id)
    elif op == "report":
        timed(collector, "report", lambda: client.json("GET", "/api/reports/stock-balance"))
    else:
        timed(
            collector,
            "doc_list",
            lambda: client.json("GET", "/api/documents?doc_type=PUR_IN"),
        )
