import os, oss2
ak, sk = os.environ["OSS_ACCESS_KEY_ID"], os.environ["OSS_ACCESS_KEY_SECRET"]
endpoint = f"https://oss-{os.environ.get('OSS_REGION', 'cn-shenzhen')}.aliyuncs.com"
bkt = oss2.Bucket(oss2.Auth(ak, sk), endpoint, os.environ.get('OSS_BUCKET', 'xiaotu-update-sz'))
v = os.environ["VERSION"]
keys = [
    f"xiaotu/xiaotu-{v}-win64-setup.exe",
    f"xiaotu/xiaotu-{v}-win64-portable.zip",
    f"xiaotu/xiaotu-shell-{v}-win64.exe",
    f"xiaotu/xiaotu-shell-{v}-win64-tree.zip",
]
for k in keys:
    if bkt.object_exists(k):
        bkt.delete_object(k)
        print(f"  delete {k}")
    else:
        print(f"  skip   {k}")
