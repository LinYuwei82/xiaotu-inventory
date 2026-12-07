import os, oss2
ak, sk = os.environ["OSS_ACCESS_KEY_ID"], os.environ["OSS_ACCESS_KEY_SECRET"]
endpoint = f"https://oss-{os.environ.get('OSS_REGION', 'cn-shenzhen')}.aliyuncs.com"
bkt = oss2.Bucket(oss2.Auth(ak, sk), endpoint, os.environ.get('OSS_BUCKET', 'xiaotu-update-sz'))
jobs = [
    ("UPLOAD_SETUP", "xiaotu/xiaotu-{v}-win64-setup.exe",
     "application/octet-stream", "public, max-age=31536000, immutable"),
    ("UPLOAD_ZIP", "xiaotu/xiaotu-{v}-win64-portable.zip",
     "application/zip", "public, max-age=31536000, immutable"),
    ("UPLOAD_MANIFEST", "xiaotu/updates/{ch}/manifest.json",
     "application/json", "no-cache, max-age=60"),
    ("UPLOAD_SHELL", "xiaotu/xiaotu-shell-{v}-win64.exe",
     "application/octet-stream", "public, max-age=31536000, immutable"),
    ("UPLOAD_SHELL_TREE", "xiaotu/xiaotu-shell-{v}-win64-tree.zip",
     "application/zip", "public, max-age=31536000, immutable"),
    ("UPLOAD_SHELL_RELAYUP_MANIFEST", "xiaotu/updates/{ch}/shell-relayup/manifest.json",
     "application/json", "no-cache, max-age=60"),
    ("UPLOAD_SHELL_TREE_RELAYUP_MANIFEST", "xiaotu/updates/{ch}/shell-relayup-tree/manifest.json",
     "application/json", "no-cache, max-age=60"),
    ("UPLOAD_SHELL_MANIFEST", "xiaotu/updates/{ch}/shell/manifest.json",
     "application/json", "no-cache, max-age=60"),
]
for env_key, key_tpl, ct, cc in jobs:
    key = key_tpl.format(v=os.environ["VERSION"], ch=os.environ["CHANNEL"])
    with open(os.environ[env_key], "rb") as f:
        bkt.put_object(key, f, headers={"Cache-Control": cc, "Content-Type": ct})
    print(f"  OK {key}")
notes = os.environ.get("UPLOAD_NOTES_PATH")
if notes:
    key = os.environ["UPLOAD_NOTES_KEY"]
    bkt.put_object_from_file(key, notes, headers={
        "Cache-Control": "public, max-age=3600",
        "Content-Type": "text/html; charset=utf-8"})
    print(f"  OK {key}")
