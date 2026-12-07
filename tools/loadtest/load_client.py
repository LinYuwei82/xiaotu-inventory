"""HTTP client, metrics and workload operations for mixed_load."""

import http.client
import json
import threading
import time
from urllib.parse import urlsplit

from load_quantities import qty_scaled

ITEMS = 4
SEED_QTY = "2000.5"
ONE = 12500
SEQ_OPS = ["in", "out", "in", "out", "draft", "report", "list"]


class ApiError(RuntimeError):
    def __init__(self, status, code, message):
        super().__init__(f"{status} {code}: {message}")
        self.status = status
        self.code = code


class Client:
    """单线程使用的 HTTP 客户端，保留 Cookie 与 CSRF。"""

    def __init__(self, base, timeout=60):
        parts = urlsplit(base)
        self.host = parts.hostname
        self.port = parts.port or 80
        self.timeout = timeout
        self.conn = None
        self.cookies = {}
        self.csrf = None

    def _connect(self):
        if self.conn is None:
            self.conn = http.client.HTTPConnection(self.host, self.port, timeout=self.timeout)

    def close(self):
        if self.conn is not None:
            self.conn.close()
            self.conn = None

    def request(self, method, path, body=None):
        headers = {"Content-Type": "application/json"}
        if self.cookies:
            headers["Cookie"] = "; ".join(f"{key}={value}" for key, value in self.cookies.items())
        if self.csrf and method != "GET":
            headers["X-CSRF-Token"] = self.csrf
        payload = json.dumps(body) if body is not None else None
        try:
            self._connect()
            self.conn.request(method, path, body=payload, headers=headers)
            response = self.conn.getresponse()
            raw = response.read()
        except (http.client.HTTPException, OSError):
            # 连接被服务端回收时重试一次，避免把连接复用问题当成业务错误。
            self.close()
            self._connect()
            self.conn.request(method, path, body=payload, headers=headers)
            response = self.conn.getresponse()
            raw = response.read()
        connection_close = False
        for header, value in response.getheaders():
            if header.lower() == "set-cookie":
                pair = value.split(";", 1)[0]
                if "=" in pair:
                    name, cookie_value = pair.split("=", 1)
                    if cookie_value:
                        self.cookies[name.strip()] = cookie_value.strip()
                    else:
                        self.cookies.pop(name.strip(), None)
            elif header.lower() == "connection" and value.strip().lower() == "close":
                connection_close = True
        if connection_close:
            # 服务端关闭了 keep-alive，下次请求重新建连，避免在已关闭的套接字上重试。
            self.close()
        return response.status, raw

    def json(self, method, path, body=None):
        status, raw = self.request(method, path, body)
        text = raw.decode("utf-8", "replace")
        try:
            data = json.loads(text) if text else None
        except json.JSONDecodeError as error:
            raise ApiError(status, "BAD_JSON", f"{path} 返回非 JSON：{error}") from error
        if status >= 400:
            code = data.get("code", "HTTP_ERROR") if isinstance(data, dict) else "HTTP_ERROR"
            message = data.get("message", text[:200]) if isinstance(data, dict) else text[:200]
            raise ApiError(status, code, message)
        return data


class Collector:
    def __init__(self):
        self.lock = threading.Lock()
        self.latencies = {}
        self.errors = []
        self.created = []
        self.stock_delta = {}

    def record(self, category, elapsed_ms):
        with self.lock:
            self.latencies.setdefault(category, []).append(elapsed_ms)

    def record_error(self, category, message):
        with self.lock:
            self.errors.append((category, message))

    def record_doc(self, doc_type, item_id, delta):
        with self.lock:
            self.created.append((doc_type, item_id))
            self.stock_delta[item_id] = self.stock_delta.get(item_id, 0) + delta


def balance_by_item(client):
    """按商品汇总库存数量（跨仓库相加），用于核对压测前后变化。"""
    totals = {}
    for row in client.json("GET", "/api/reports/stock-balance"):
        item_id = row["item_id"]
        totals[item_id] = totals.get(item_id, 0) + qty_scaled(row["qty"])
    return totals



def login(client, username, password):
    data = client.json("POST", "/api/login", {"username": username, "password": password})
    client.csrf = data["csrf"]
    return data


def timed(collector, category, func):
    started = time.perf_counter()
    try:
        result = func()
        collector.record(category, (time.perf_counter() - started) * 1000)
        return result
    except ApiError as error:
        collector.record(category, (time.perf_counter() - started) * 1000)
        collector.record_error(category, str(error))
        return None
    except (OSError, http.client.HTTPException) as error:
        collector.record(category, (time.perf_counter() - started) * 1000)
        collector.record_error(category, f"连接错误: {error}")
        return None

