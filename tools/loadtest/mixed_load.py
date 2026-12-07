#!/usr/bin/env python3
"""小兔进销存并发压测：登录 + 单据保存/审核 + 报表查询混合负载。

只依赖 Python 标准库，直接对着已经启动的网络版服务跑：

    XIAOTU_PASSWORD='admin 口令' python3 tools/loadtest/mixed_load.py \
        --base http://127.0.0.1:8080 --users 16 --duration 20

脚本会：
  1. 用管理员建好压测用的商品、供应商、客户与 N 个 operator 账号（幂等，重复跑会复用）；
  2. 给每个商品入一笔大库存，保证出库单不会因为缺货失败；
  3. N 个线程各自登录，按固定权重交替执行：采购入库、销售出库、草稿+审核、报表、单据列表；
  4. 统计每类请求的 p50/p90/p99/max 与错误率；
  5. 校验单据号唯一、库存余额与流水一致、库存数量与「初始 + 入 - 出」吻合。

带上 --db <app.db> 才会做第 5 步的数据库核对（需要能只读打开数据库）。

退出码：0 = 全部通过；1 = 有错误或核对不通过。
"""

import argparse
import json
import os
import sqlite3
import sys
import threading
import time
from datetime import date

from load_client import Client, Collector, balance_by_item, login
from load_quantities import qty_scaled, qty_text
from mixed_load_workload import ensure_master_data, ensure_users, worker


def pick_percentile(ordered, ratio):
    return ordered[min(len(ordered) - 1, int(round((len(ordered) - 1) * ratio)))]


def percentiles(values):
    if not values:
        return 0.0, 0.0, 0.0, 0.0
    ordered = sorted(values)
    return (
        pick_percentile(ordered, 0.5),
        pick_percentile(ordered, 0.9),
        pick_percentile(ordered, 0.99),
        ordered[-1],
    )


def verify_api_stock(client, baseline, item_ids, delta):
    print("\n=== 库存核对（接口） ===")
    failures = []
    actual = balance_by_item(client)
    for item_id in item_ids:
        expected = baseline.get(item_id, 0) + delta.get(item_id, 0)
        got = actual.get(item_id, 0)
        print(f"商品 {item_id}: 期望 {qty_text(expected)}，实际 {qty_text(got)}")
        if got != expected:
            failures.append(f"商品 {item_id} 库存数量不符（期望 {qty_text(expected)}，实际 {qty_text(got)}）")
    return failures


def verify_database(path, warehouse_id, item_ids, baseline, delta):
    print("\n=== 数据库核对 ===")
    conn = sqlite3.connect(path, timeout=10)
    failures = []
    try:
        duplicate = conn.execute(
            "SELECT COUNT(*) FROM (SELECT doc_no FROM doc_header GROUP BY doc_no HAVING COUNT(*) > 1)"
        ).fetchone()[0]
        print(f"单据号重复: {duplicate}")
        if duplicate:
            failures.append("存在重复单据号")

        mismatch = conn.execute(
            "SELECT COUNT(*) FROM stock_balance b WHERE b.qty <> ("
            " SELECT COALESCE(SUM(qty), 0) FROM stock_ledger l"
            " WHERE l.warehouse_id = b.warehouse_id AND l.item_id = b.item_id)"
        ).fetchone()[0]
        print(f"库存余额与流水不一致的行数: {mismatch}")
        if mismatch:
            failures.append("库存余额与流水不一致")

        today = date.today().isoformat()
        for prefix, doc_type in (("CGRK", "PUR_IN"), ("XSCK", "SAL_OUT")):
            period = today.replace("-", "")
            row = conn.execute(
                "SELECT next_val FROM doc_seq WHERE doc_type = ? AND period_key = ?",
                (prefix, period),
            ).fetchone()
            docs = conn.execute(
                "SELECT COUNT(*) FROM doc_header WHERE doc_type = ? AND doc_date = ?",
                (doc_type, today),
            ).fetchone()[0]
            # doc_seq.next_val 记录的是已分配出去的最大序号，不是「下一个」。
            allocated = row[0] if row else 0
            print(f"{doc_type} 取号: 已分配 {allocated}，实际单据 {docs}")
            if allocated != docs:
                failures.append(f"{doc_type} 取号数量与单据数量不一致")

        for item_id in item_ids:
            actual = conn.execute(
                "SELECT qty FROM stock_balance WHERE warehouse_id = ? AND item_id = ?",
                (warehouse_id, item_id),
            ).fetchone()
            actual_qty = actual[0] if actual else 0
            expected = baseline.get(item_id, 0) + delta.get(item_id, 0)
            print(f"商品 {item_id}: 期望 {qty_text(expected)}，实际 {qty_text(actual_qty)}")
            if actual_qty != expected:
                failures.append(
                    f"商品 {item_id} 库存数量不符（期望 {qty_text(expected)}，实际 {qty_text(actual_qty)}）"
                )
    finally:
        conn.close()
    return failures


def parse_args():
    parser = argparse.ArgumentParser(description="小兔进销存并发压测")
    parser.add_argument("--base", default="http://127.0.0.1:8080")
    parser.add_argument("--admin-user", default="admin")
    parser.add_argument("--admin-password", default=os.environ.get("XIAOTU_PASSWORD", ""))
    parser.add_argument("--users", type=int, default=12, help="并发用户数（10–30）")
    parser.add_argument("--duration", type=float, default=20.0, help="混合负载持续秒数")
    parser.add_argument("--password", default="LoadPassw0rd!", help="压测账号口令")
    parser.add_argument("--db", help="app.db 路径，提供后做数据库核对")
    args = parser.parse_args()

    if not args.admin_password:
        parser.error("缺少管理员口令：用 --admin-password 或环境变量 XIAOTU_PASSWORD")
    if not 1 <= args.users <= 64:
        parser.error("--users 应在 1–64 之间")
    return args


def prepare_load(args, collector):
    admin = Client(args.base)
    login(admin, args.admin_user, args.admin_password)
    warehouse_id, item_ids, supplier_id, customer_id, baseline = ensure_master_data(admin, collector)
    args.usernames = ensure_users(admin, args.users, args.password)
    admin.close()
    return warehouse_id, item_ids, supplier_id, customer_id, baseline


def run_load(args, collector, warehouse_id, item_ids, supplier_id, customer_id):
    deadline_holder = {"deadline": float("inf")}
    login_barrier = threading.Barrier(args.users + 1)
    go = threading.Event()
    threads = [
        threading.Thread(
            target=worker,
            args=(
                index,
                args,
                collector,
                deadline_holder,
                login_barrier,
                go,
                warehouse_id,
                item_ids,
                supplier_id,
                customer_id,
            ),
            daemon=True,
        )
        for index in range(args.users)
    ]
    for thread in threads:
        thread.start()
    # 等所有线程登录完成，再统一开始计时窗口。
    login_barrier.wait()
    deadline_holder["deadline"] = time.time() + args.duration
    started = time.time()
    go.set()
    for thread in threads:
        thread.join()
    return time.time() - started


def latency_rows(collector):
    rows = []
    total = 0
    for category in sorted(collector.latencies):
        values = collector.latencies[category]
        count = len(values)
        total += count
        p50, p90, p99, worst = percentiles(values)
        rows.append((category, count, p50, p90, p99, worst))
    return rows, total


def print_latency_report(args, elapsed, collector, rows, total):
    print("\n=== 压测结果 ===")
    print(f"并发用户: {args.users}  时长: {elapsed:.1f}s  总请求: {total}  吞吐: {total / elapsed:.1f} req/s")
    print(f"{'类别':<18}{'次数':>8}{'p50(ms)':>10}{'p90(ms)':>10}{'p99(ms)':>10}{'max(ms)':>10}")
    for category, count, p50, p90, p99, worst in rows:
        print(f"{category:<18}{count:>8}{p50:>10.1f}{p90:>10.1f}{p99:>10.1f}{worst:>10.1f}")

    print(f"\n错误总数: {len(collector.errors)}")
    for category, message in collector.errors[:20]:
        print(f"  [{category}] {message}")
    if len(collector.errors) > 20:
        print(f"  ... 其余 {len(collector.errors) - 20} 条省略")


def verify_results(args, collector, warehouse_id, item_ids, baseline):
    failures = []
    if collector.errors:
        failures.append("存在请求错误")

    print(f"\n成功审核单据: {len(collector.created)}")

    checker = Client(args.base)
    login(checker, args.admin_user, args.admin_password)
    failures.extend(verify_api_stock(checker, baseline, item_ids, collector.stock_delta))
    checker.close()
    if args.db:
        failures.extend(
            verify_database(args.db, warehouse_id, item_ids, baseline, collector.stock_delta)
        )
    else:
        print("未提供 --db，跳过单据号与库存流水的数据库核对")
    return failures


def print_verdict(failures):
    if failures:
        print("\n结论: 未通过")
        for item in failures:
            print(f"  - {item}")
        return 1
    print("\n结论: 通过（无请求错误，单据号与库存核对一致）")
    return 0


def main():
    args = parse_args()
    collector = Collector()
    warehouse_id, item_ids, supplier_id, customer_id, baseline = prepare_load(args, collector)
    elapsed = run_load(
        args, collector, warehouse_id, item_ids, supplier_id, customer_id
    )
    rows, total = latency_rows(collector)
    print_latency_report(args, elapsed, collector, rows, total)
    failures = verify_results(args, collector, warehouse_id, item_ids, baseline)
    return print_verdict(failures)


if __name__ == "__main__":
    sys.exit(main())
