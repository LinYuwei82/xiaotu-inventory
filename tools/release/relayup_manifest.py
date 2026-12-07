#!/usr/bin/env python3
"""生成 relayup v3 统一信封（manifest.json 即签名信封，无 detached .sig）。

v3 起 feed 里的 manifest.json 是信封本体：
  {"relayup":1,"payload_b64":"<清单原始字节的规范 base64>",
   "signature_b64":"<Ed25519 签名的规范 base64>","key_id":"可选"}
签名覆盖 payload 原始字节；信封内 base64 必须规范（decode→re-encode 一致）。
清单 payload 根上不得出现 signature / signature_url / key_id。
需要按密钥绑定时显式传 --key-id；缺省不声明 = 验签接受任一可信公钥。

用法：
  relayup_manifest.py generate --version 1.0.33 --build 29 --channel stable \
      --artifact dist/xiaotu-server-1.0.33-win64.exe \
      --artifact-url https://dl.xiaotu.online/xiaotu/xiaotu-server-1.0.33-win64.exe \
      --key ~/.config/xiaotu-updates/update_signing_2026.pem \
      --pub ~/.config/xiaotu-updates/update_signing_2026.pub.pem \
      --out-dir dist/relayup

  relayup_manifest.py verify --manifest dist/relayup/manifest.json \
      --pub ~/.config/xiaotu-updates/update_signing_2026.pub.pem \
      --artifact dist/xiaotu-server-1.0.33-win64.exe
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import json
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import manifest_v2  # noqa: E402

ENVELOPE_VERSION = 1


def die(message: str) -> None:
    print(f"[relayup-manifest] {message}", file=sys.stderr)
    raise SystemExit(1)


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def archive_expanded_size(path: Path) -> int:
    """整树归档解压后的总字节数；relayup 用它在下载前做体积上限预检。"""
    try:
        with zipfile.ZipFile(path) as archive:
            return sum(info.file_size for info in archive.infolist()
                       if not info.is_dir())
    except zipfile.BadZipFile:
        die(f"--archive 只支持 zip 归档：{path}")


def dump_json_newline(body: dict) -> bytes:
    # 固定格式，保证签名字节与落盘文件完全一致；不要再用其他 json.dumps 设置重写。
    return (json.dumps(body, ensure_ascii=False, indent=2) + "\n").encode("utf-8")


def canonical_b64(data: bytes) -> str:
    return base64.b64encode(data).decode("ascii")


def decode_canonical_b64(text: str, what: str) -> bytes:
    stripped = "".join(text.split())
    try:
        raw = base64.b64decode(stripped, validate=True)
    except Exception:
        die(f"{what} 不是合法 base64")
    if canonical_b64(raw) != stripped:
        die(f"{what} 不是规范 base64（decode→re-encode 不一致）")
    return raw


def build_envelope(payload: bytes, signature: bytes, key_id: str) -> bytes:
    body = {
        "relayup": ENVELOPE_VERSION,
        "payload_b64": canonical_b64(payload),
        "signature_b64": canonical_b64(signature),
    }
    if key_id:
        body["key_id"] = key_id
    return dump_json_newline(body)


def cmd_generate(args: argparse.Namespace) -> int:
    artifact = Path(args.artifact)
    if not artifact.is_file():
        die(f"产物不存在：{artifact}")
    if not args.artifact_url.startswith("https://"):
        die(f"--artifact-url 必须是 https 绝对地址：{args.artifact_url}")

    payload = {
        "version": args.version,
        "build": int(args.build),
        "channel": args.channel,
        "artifact": {
            "url": args.artifact_url,
            "sha256": sha256_file(artifact),
            "size": artifact.stat().st_size,
            "archive": bool(args.archive),
        },
    }
    if args.archive:
        payload["artifact"]["expanded_size"] = archive_expanded_size(artifact)
    payload_bytes = dump_json_newline(payload)

    seed = manifest_v2.load_private_seed(Path(args.key))
    signature = manifest_v2.ed25519_sign(seed, payload_bytes)
    envelope = build_envelope(payload_bytes, signature, args.key_id)

    out_dir = Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    manifest_path = out_dir / "manifest.json"
    payload_path = out_dir / "manifest.payload.json"
    manifest_path.write_bytes(envelope)
    payload_path.write_bytes(payload_bytes)

    if args.pub:
        pub = manifest_v2.load_public_bytes(Path(args.pub))
        if not manifest_v2.ed25519_verify(pub, payload_bytes, signature):
            die("本地验签失败")
    print(f"[relayup-manifest] envelope={manifest_path}")
    print(f"[relayup-manifest] payload={payload_path}")
    print(f"[relayup-manifest] artifact sha256={payload['artifact']['sha256']} "
          f"size={payload['artifact']['size']}")
    return 0


def _decode_envelope(envelope: object) -> tuple[bytes, bytes]:
    if not isinstance(envelope, dict) or "relayup" not in envelope:
        die("不是 v3 统一信封（缺少 relayup 字段，feed 应发布 seal 信封而非裸清单）")
    if envelope["relayup"] != ENVELOPE_VERSION:
        die(f"信封版本不匹配：{envelope['relayup']}")
    if "signature" in envelope or "signature_url" in envelope:
        die("信封根上不得出现 signature/signature_url（v2 拼写已废弃）")
    payload = decode_canonical_b64(envelope.get("payload_b64", ""), "payload_b64")
    signature = decode_canonical_b64(envelope.get("signature_b64", ""), "signature_b64")
    if len(signature) != 64:
        die(f"签名长度应为 64 字节，实际 {len(signature)}")
    return payload, signature


def _decode_payload(payload: bytes) -> dict:
    body = json.loads(payload)
    for legacy in ("signature", "signature_url", "key_id"):
        if legacy in body:
            die(f"payload 根上不得出现 {legacy}")
    return body


def _verify_archive(args: argparse.Namespace, artifact_meta: dict) -> None:
    if not artifact_meta.get("archive"):
        die("清单未标记为整树归档")
    expanded = artifact_meta.get("expanded_size")
    actual_expanded = archive_expanded_size(Path(args.artifact))
    if expanded != actual_expanded:
        die(f"expanded_size 不一致：manifest={expanded} actual={actual_expanded}")


def _verify_artifact(args: argparse.Namespace, artifact_meta: dict) -> None:
    if not args.artifact:
        return
    expected = artifact_meta.get("sha256")
    actual = sha256_file(Path(args.artifact))
    if expected != actual:
        die(f"产物哈希不一致：manifest={expected} actual={actual}")
    if args.archive:
        _verify_archive(args, artifact_meta)


def cmd_verify(args: argparse.Namespace) -> int:
    envelope = json.loads(Path(args.manifest).read_bytes())
    payload, signature = _decode_envelope(envelope)

    pub = manifest_v2.load_public_bytes(Path(args.pub))
    if not manifest_v2.ed25519_verify(pub, payload, signature):
        die("清单签名验证失败")
    body = _decode_payload(payload)
    artifact_meta = body.get("artifact") or {}
    _verify_artifact(args, artifact_meta)
    declared = envelope.get("key_id")
    print(f"[relayup-manifest] envelope ok（key_id={declared or '未声明'}）")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)

    gen = sub.add_parser("generate")
    gen.add_argument("--version", required=True)
    gen.add_argument("--build", required=True, type=int)
    gen.add_argument("--channel", default="stable")
    gen.add_argument("--artifact", required=True)
    gen.add_argument("--artifact-url", required=True)
    gen.add_argument("--archive", action="store_true",
                     help="整树归档（zip），生成 archive=true 与 expanded_size")
    gen.add_argument("--key-id", default="",
                     help="仅在需要按密钥绑定时声明进信封；缺省不声明")
    gen.add_argument("--key", required=True)
    gen.add_argument("--pub", default="")
    gen.add_argument("--out-dir", required=True)
    gen.set_defaults(func=cmd_generate)

    ver = sub.add_parser("verify")
    ver.add_argument("--manifest", required=True, help="v3 信封 manifest.json")
    ver.add_argument("--pub", required=True)
    ver.add_argument("--artifact", default="")
    ver.add_argument("--archive", action="store_true",
                     help="额外校验 archive 标记与 expanded_size")
    ver.set_defaults(func=cmd_verify)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
