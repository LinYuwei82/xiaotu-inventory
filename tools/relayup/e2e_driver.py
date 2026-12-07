import hashlib
import http.client
import json
import os
import sys
import threading
import time
import urllib.parse

HOST = "127.0.0.1"
PORT = 18080
ROOT = os.environ.get("XIAOTU_E2E_ROOT", r"D:\xiaotu-relayup")
DATA = os.path.join(ROOT, "data")
OLD_BUILD = int(os.environ.get("XIAOTU_E2E_OLD_BUILD", "30"))
NEW_BUILD = int(os.environ.get("XIAOTU_E2E_NEW_BUILD", "31"))


def request(method, path, body=None, headers=None, timeout=30):
    conn = http.client.HTTPConnection(HOST, PORT, timeout=timeout)
    h = dict(headers or {})
    data = None
    if body is not None:
        data = json.dumps(body, ensure_ascii=False).encode("utf-8")
        h["Content-Type"] = "application/json; charset=utf-8"
    conn.request(method, path, body=data, headers=h)
    resp = conn.getresponse()
    raw = resp.read()
    result = (resp.status, dict(resp.getheaders()), raw)
    conn.close()
    return result


def login():
    status, headers, raw = request(
        "POST", "/api/login", {"username": "admin", "password": "testpass"})
    if status != 200:
        raise RuntimeError("login failed: %s %s" % (status, raw[:300]))
    body = json.loads(raw)
    if body.get("must_change_password"):
        raise RuntimeError("admin still requires password change; run --set-password twice")
    cookie = headers["Set-Cookie"].split(";")[0]
    return cookie, body["csrf"]


def auth_headers(cookie, csrf):
    return {"Cookie": cookie, "X-CSRF-Token": csrf}


def health():
    status, _, raw = request("GET", "/api/health", timeout=3)
    if status != 200:
        raise RuntimeError("health status %s" % status)
    return json.loads(raw)


def create_item(cookie, csrf, code, name):
    status, _, raw = request(
        "POST", "/api/items",
        {"code": code, "name": name, "unit": "件", "unit_id": 1},
        auth_headers(cookie, csrf))
    return status, raw


def find_item(cookie, code):
    path = "/api/items?q=" + urllib.parse.quote(code)
    status, _, raw = request("GET", path, headers={"Cookie": cookie})
    if status != 200:
        return None
    arr = json.loads(raw)
    for row in arr:
        if row.get("code") == code:
            return row
    return None


def slow_upload(code, cookie, csrf, seconds=8, chunks=8):
    body = json.dumps(
        {"code": code, "name": "drain-probe", "unit": "件", "unit_id": 1},
        ensure_ascii=False).encode("utf-8")
    sock = __import__("socket").create_connection((HOST, PORT), timeout=30)
    head = (
        "POST /api/items HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "Cookie: %s\r\n"
        "X-CSRF-Token: %s\r\n"
        "Content-Type: application/json; charset=utf-8\r\n"
        "Content-Length: %d\r\n"
        "Connection: close\r\n\r\n"
    ) % (HOST, PORT, cookie, csrf, len(body))
    sock.sendall(head.encode("ascii"))
    step = max(1, len(body) // chunks)
    sent = 0
    while sent < len(body):
        piece = body[sent:sent + step]
        sock.sendall(piece)
        sent += len(piece)
        time.sleep(seconds / chunks)
    data = b""
    while True:
        chunk = sock.recv(4096)
        if not chunk:
            break
        data += chunk
    sock.close()
    return data.decode("utf-8", "replace")


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def read_timeline():
    path = os.path.join(DATA, "update-timeline.jsonl")
    if not os.path.exists(path):
        return []
    rows = []
    with open(path, "r", encoding="utf-8", errors="replace") as handle:
        for line in handle:
            line = line.strip()
            if line:
                try:
                    rows.append(json.loads(line))
                except Exception:
                    rows.append({"raw": line})
    return rows


def list_dir(path):
    if not os.path.isdir(path):
        return []
    return sorted(
        [{"name": n, "size": os.path.getsize(os.path.join(path, n))}
         for n in os.listdir(path)],
        key=lambda row: row["name"])


def write_result(result):
    out = os.path.join(ROOT, "logs", "driver-%s.json" % result["mode"])
    with open(out, "w", encoding="utf-8") as handle:
        json.dump(result, handle, ensure_ascii=False, indent=2)
    print(json.dumps(result, ensure_ascii=False, indent=2))


def run_slow_upload(code, cookie, csrf, result):
    try:
        result["response"] = slow_upload(code, cookie, csrf)
        result["finished_at"] = time.strftime("%Y-%m-%dT%H:%M:%S")
    except Exception as error:
        result["error"] = repr(error)


def start_slow_upload(code, cookie, csrf):
    slow_result = {}
    thread = threading.Thread(
        target=run_slow_upload,
        args=(code, cookie, csrf, slow_result),
        daemon=True)
    thread.start()
    time.sleep(1.0)
    return thread, slow_result


def parse_install_response(raw):
    try:
        return json.loads(raw)
    except Exception:
        return raw.decode("utf-8", "replace")


def wait_for_rollback(deadline):
    # 失败链路的停机窗口可能短于轮询间隔，不能依赖“先看到不可用”。
    # 以时间线里的 rollback_restored 为准，再等旧版本 build 恢复。
    rollback_deadline = min(deadline, time.time() + 90)
    while time.time() < rollback_deadline:
        if any(row.get("event") == "rollback_restored" for row in read_timeline()):
            return True
        time.sleep(0.5)
    return False


def wait_for_build(want, deadline):
    saw_down = False
    final_health = None
    while time.time() < deadline:
        try:
            current = health()
            if current.get("build") == want:
                final_health = current
                break
        except Exception:
            saw_down = True
        time.sleep(0.4)
    return saw_down, final_health


def record_items_after(result, code, slow_code):
    time.sleep(1.0)
    try:
        cookie2, _ = login()
        result["item_after"] = find_item(cookie2, code)
        result["slow_item_after"] = find_item(cookie2, slow_code)
    except Exception as error:
        result["item_after_error"] = repr(error)


def read_log_tail():
    logs = os.path.join(DATA, "logs")
    if not os.path.isdir(logs):
        return {}
    files = sorted(
        [name for name in os.listdir(logs) if name.endswith(".log")],
        key=lambda name: os.path.getmtime(os.path.join(logs, name)))
    if not files:
        return {}
    last = os.path.join(logs, files[-1])
    with open(last, "r", encoding="utf-8", errors="replace") as handle:
        return {"file": files[-1], "lines": handle.read().splitlines()[-120:]}


def record_executable_hashes(result, mode):
    result["app_exe_sha256"] = sha256(os.path.join(ROOT, "app", "xiaotu-server.exe"))
    result["new_exe_sha256"] = sha256(os.path.join(
        ROOT, "builds", f"new-{NEW_BUILD}", "xiaotu-server.exe"))
    result["old_exe_sha256"] = sha256(os.path.join(
        ROOT, "builds", f"old-{OLD_BUILD}", "xiaotu-server.exe"))
    expected = result["old_exe_sha256"] if mode == "failure" else result["new_exe_sha256"]
    result["expected_exe_sha256"] = expected
    result["app_hash_matches_expected"] = result["app_exe_sha256"] == expected


def collect_final_evidence(result, mode, code, slow_code):
    record_items_after(result, code, slow_code)
    result["intent_exists"] = os.path.exists(os.path.join(DATA, "update-intent.json"))
    result["timeline"] = read_timeline()
    result["backups"] = list_dir(os.path.join(DATA, "backups"))
    result["data_files"] = list_dir(DATA)
    record_executable_hashes(result, mode)
    result["log_tail"] = read_log_tail()


def main():
    mode = sys.argv[1]
    code = sys.argv[2]
    slow_code = code + "-SLOW"
    result = {"mode": mode, "code": code, "started_at": time.strftime("%Y-%m-%dT%H:%M:%S")}
    cookie, csrf = login()
    result["before"] = health()
    status, raw = create_item(cookie, csrf, code, "更新前业务数据")
    result["create_item_status"] = status
    result["created_item"] = find_item(cookie, code)

    thread, slow_result = start_slow_upload(slow_code, cookie, csrf)
    started = time.time()
    install_status, _, install_raw = request(
        "POST", "/api/update/install", {"confirm": True},
        auth_headers(cookie, csrf), timeout=180)
    result["install_status"] = install_status
    result["install_elapsed_ms"] = int((time.time() - started) * 1000)
    result["install_response"] = parse_install_response(install_raw)
    thread.join(timeout=30)
    result["slow_upload"] = slow_result
    if install_status != 200:
        result["fatal"] = "install request did not succeed"
        result["timeline"] = read_timeline()
        result["backups"] = list_dir(os.path.join(DATA, "backups"))
        write_result(result)
        return

    want = OLD_BUILD if mode == "failure" else NEW_BUILD
    deadline = time.time() + 180
    rollback_seen = wait_for_rollback(deadline) if mode == "failure" else False
    saw_down, final_health = wait_for_build(want, deadline)
    result["saw_downtime"] = saw_down
    result["timeline_rollback_seen"] = rollback_seen
    result["after"] = final_health
    result["restart_elapsed_ms"] = int((time.time() - started) * 1000)

    collect_final_evidence(result, mode, code, slow_code)
    write_result(result)


if __name__ == "__main__":
    main()
