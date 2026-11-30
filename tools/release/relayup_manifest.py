#!/usr/bin/env python3
"""生成 relayup v2 清单（原始字节 Ed25519 detached 签名）。

与 manifest_v2.py 的区别：旧清单签名的是“去 signature 后规范化 JSON”的字节；
relayup 验签的是 manifest.json 的**原始字节**，签名放在 manifest.json.sig。

用法：
  relayup_manifest.py generate --version 1.0.33 --build 29 --channel stable \
      --artifact dist/xiaotu-server-1.0.33-win64.exe \
      --artifact-url https://dl.xiaotu.online/xiaotu/xiaotu-server-1.0.33-win64.exe \
      --key ~/.config/xiaotu-updates/update_signing_2026.pem \
      --pub ~/.config/xiaotu-updates/update_signing_2026.pub.pem \
      --out-dir dist/relayup

  relayup_manifest.py verify --manifest dist/relayup/manifest.json \
      --signature dist/relayup/manifest.json.sig \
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


def write_manifest(path: Path, body: dict) -> bytes:
    # 固定格式，保证签名字节与线上文件完全一致；不要再用其他 json.dumps 设置重写。
    data = (json.dumps(body, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return data


def cmd_generate(args: argparse.Namespace) -> int:
    artifact = Path(args.artifact)
    if not artifact.is_file():
        die(f"产物不存在：{artifact}")
    if not args.artifact_url.startswith("https://"):
        die(f"--artifact-url 必须是 https 绝对地址：{args.artifact_url}")

    body = {
        "version": args.version,
        "build": int(args.build),
        "channel": args.channel,
        "signature_url": args.signature_url,
        "artifact": {
            "url": args.artifact_url,
            "sha256": sha256_file(artifact),
            "size": artifact.stat().st_size,
            "archive": bool(args.archive),
        },
    }
    if args.archive:
        body["artifact"]["expanded_size"] = archive_expanded_size(artifact)
    out_dir = Path(args.out_dir)
    manifest_path = out_dir / "manifest.json"
    signature_path = out_dir / "manifest.json.sig"
    data = write_manifest(manifest_path, body)

    seed = manifest_v2.load_private_seed(Path(args.key))
    signature = manifest_v2.ed25519_sign(seed, data)
    signature_path.write_text(base64.b64encode(signature).decode("ascii") + "\n",
                              encoding="ascii")

    if args.pub:
        pub = manifest_v2.load_public_bytes(Path(args.pub))
        if not manifest_v2.ed25519_verify(pub, data, signature):
            die("本地验签失败")
    print(f"[relayup-manifest] manifest={manifest_path}")
    print(f"[relayup-manifest] signature={signature_path}")
    print(f"[relayup-manifest] artifact sha256={body['artifact']['sha256']} "
          f"size={body['artifact']['size']}")
    return 0


def cmd_verify(args: argparse.Namespace) -> int:
    manifest = Path(args.manifest).read_bytes()
    signature = base64.b64decode(Path(args.signature).read_text(encoding="ascii").strip())
    pub = manifest_v2.load_public_bytes(Path(args.pub))
    if not manifest_v2.ed25519_verify(pub, manifest, signature):
        die("清单签名验证失败")
    body = json.loads(manifest)
    artifact_meta = body.get("artifact") or {}
    if args.artifact:
        expected = artifact_meta.get("sha256")
        actual = sha256_file(Path(args.artifact))
        if expected != actual:
            die(f"产物哈希不一致：manifest={expected} actual={actual}")
        if args.archive:
            if not artifact_meta.get("archive"):
                die("清单未标记为整树归档")
            expanded = artifact_meta.get("expanded_size")
            actual_expanded = archive_expanded_size(Path(args.artifact))
            if expanded != actual_expanded:
                die(f"expanded_size 不一致：manifest={expanded} actual={actual_expanded}")
    print("[relayup-manifest] signature ok")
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
    gen.add_argument("--signature-url", default="manifest.json.sig")
    gen.add_argument("--key", required=True)
    gen.add_argument("--pub", default="")
    gen.add_argument("--out-dir", required=True)
    gen.set_defaults(func=cmd_generate)

    ver = sub.add_parser("verify")
    ver.add_argument("--manifest", required=True)
    ver.add_argument("--signature", required=True)
    ver.add_argument("--pub", required=True)
    ver.add_argument("--artifact", default="")
    ver.add_argument("--archive", action="store_true",
                     help="额外校验 archive 标记与 expanded_size")
    ver.set_defaults(func=cmd_verify)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
