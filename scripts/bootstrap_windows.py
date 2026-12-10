# 新机器 Windows 依赖引导：下载 OpenCV / OpenVINO / 模型文件并解压就位。
# 前置：Windows 10+，Python 3（含标准库），curl.exe（系统自带）。
# 用法: python scripts/bootstrap_windows.py
import hashlib
import json
import os
import subprocess
import sys
import zipfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DL = os.path.join(HERE, "third_party", "downloads")


def curl(url, out, retries=3, progress=True):
    # -# 进度条；小文件用静默模式避免刷屏
    flag = "-#" if progress else "-sS"
    for i in range(retries):
        if i:
            print(f"  重试（第 {i+1} 次）...")
        rc = subprocess.run(["curl.exe", flag, "-kL", "--retry", "2",
            "--retry-all-errors", "--connect-timeout", "20",
            url, "-o", out]).returncode
        if rc == 0 and os.path.exists(out) and os.path.getsize(out) > 0:
            return
    sys.exit(f"下载失败: {url}")


def probe_size(url):
    """HEAD 请求返回可读的文件大小，失败返回 None。"""
    try:
        r = subprocess.run(["curl.exe", "-skI", "--connect-timeout", "15", url],
            capture_output=True, text=True)
        for line in r.stdout.splitlines():
            if line.lower().startswith("content-length:"):
                n = int(line.split(":", 1)[1].strip())
                if n > 1024 * 1024:
                    return f"{n / 1024 / 1024:.0f}MB"
                return f"{n / 1024:.0f}KB"
    except Exception:
        pass
    return None


def extract_sfx(exe, out_dir):
    print("解压 OpenCV...")
    os.makedirs(out_dir, exist_ok=True)
    subprocess.run([exe, "-o" + out_dir, "-y"], check=True)


def extract_zip(zip_path, out_dir):
    print("解压:", os.path.basename(zip_path))
    with zipfile.ZipFile(zip_path) as z:
        z.extractall(out_dir)


def sha384(path):
    h = hashlib.sha384()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def openvino_candidates():
    # 从官方桶清单定位 Windows 包。清单路径带桶根名（/production），
    # 实际下载地址不含它。稳定版优先，其余兜底。
    tmp = os.path.join(DL, "filetree.json")
    curl("https://storage.openvinotoolkit.org/filetree.json", tmp,
        progress=False)
    tree = json.load(open(tmp, encoding="utf-8"))
    paths = []

    def walk(node, path):
        p = path + "/" + node["name"]
        if node["type"] == "file":
            name = node["name"]
            if (name.startswith("openvino_toolkit_windows_")
                    and not name.endswith(".sha256")):
                paths.append(p)
        else:
            for c in node.get("children", []):
                walk(c, p)
    walk(tree, "")
    stable = [p for p in paths if "_2026.2.0." in p and ".dev" not in p]
    pool = sorted(stable) + sorted(p for p in paths if p not in stable)
    if not pool:
        sys.exit("桶清单中未找到 OpenVINO Windows 包")
    return ["https://storage.openvinotoolkit.org"
        + p.replace("/production/", "/", 1) for p in pool]


def valid_zip(path):
    try:
        with zipfile.ZipFile(path):
            return True
    except zipfile.BadZipFile:
        return False


os.makedirs(DL, exist_ok=True)

# --- OpenCV（官方 SFX 自解压包）---
opencv_exe = os.path.join(DL, "opencv-4.10.0-windows.exe")
if not os.path.exists(opencv_exe) or os.path.getsize(opencv_exe) < 150_000_000:
    size = probe_size("https://github.com/opencv/opencv/releases/download/"
        "4.10.0/opencv-4.10.0-windows.exe")
    print(f"下载 OpenCV 4.10.0（{size or '大小未知'}），进度条在下方：")
    curl("https://github.com/opencv/opencv/releases/download/4.10.0/"
        "opencv-4.10.0-windows.exe", opencv_exe)

# --- OpenVINO（官方桶，按清单定位；逐个候选尝试直到得到有效 zip）---
openvino_zip = os.path.join(DL, "openvino_win.zip")
need_ov = not os.path.exists(openvino_zip) or \
    os.path.getsize(openvino_zip) < 150_000_000 or \
    not valid_zip(openvino_zip)
if need_ov:
    print("定位 OpenVINO Windows 包...")
    for candidate in openvino_candidates():
        size = probe_size(candidate)
        print(f"下载 OpenVINO（{size or '大小未知'}），进度条在下方：")
        curl(candidate, openvino_zip)
        if os.path.getsize(openvino_zip) >= 150_000_000 \
                and valid_zip(openvino_zip):
            break
        print(f"  无效（{os.path.getsize(openvino_zip)} 字节），尝试下一候选")
    else:
        sys.exit("所有候选地址均未得到有效包")

# --- 解压 ---
if not os.path.exists(os.path.join(HERE, "third_party", "opencv", "opencv",
    "build", "OpenCVConfig.cmake")):
    extract_sfx(opencv_exe, os.path.join(HERE, "third_party", "opencv"))

ov_root = os.path.join(HERE, "third_party", "openvino")
ov_cmake = []
for root, dirs, files in os.walk(ov_root):
    if os.path.basename(root) == "cmake" and "OpenVINOConfig.cmake" in files:
        ov_cmake.append(root)
if not ov_cmake:
    extract_zip(openvino_zip, ov_root)

# --- 模型文件（sha384 校验）---
models = {
    "face-detection-retail-0004.xml":
        "a7f8d1d41998503c4f3cdd8c12275f04f1736e5142127edcb4c76c3e17188499390574095a5b2a9dd78d3d0f77d02034",
    "face-detection-retail-0004.bin":
        "394185d3e42c34d7f9d43229ec8f5755c07e19fd6469d23883e71707fdd8eb66d90cbd62248db90ff3ba1c94adac599b",
    "landmarks-regression-retail-0009.xml":
        "393eda465df2a886f7edd932e2f1cd6930ae91f85708f91b4cd60e411acfb86e9de9e083907901208e9e8af639846572",
    "landmarks-regression-retail-0009.bin":
        "0e6e830387f56783de313e0f7022b7808fd2e9e0b28b411a65608e2c1df0bcf939c65fb699fc51868df30232d6308515",
    "face-reidentification-retail-0095.xml":
        "689fb39e94bbd0d22cfeeb9292d0b91ac753424a7ee2c0555070e4038a00bfcaad473b47303012b9a393027dbad0dbce",
    "face-reidentification-retail-0095.bin":
        "6d51703e854509dafdab9dfc6b932136d301d95be6d52c9c23b5a4f5de1ffec80e8d38b87e0e9556ad36f0dded1588ed",
}
model_dir = os.path.join(HERE, "models")
os.makedirs(model_dir, exist_ok=True)
base = "https://storage.openvinotoolkit.org/repositories/open_model_zoo" \
    "/2023.0/models_bin/1"
for name, expected in models.items():
    target = os.path.join(model_dir, name)
    if os.path.exists(target) and sha384(target) == expected:
        continue
    print("下载模型:", name)
    curl(f"{base}/{name.rsplit('.', 1)[0]}/FP16/{name}", target, progress=False)
    actual = sha384(target)
    if actual != expected:
        sys.exit(f"模型校验失败: {name}")
    print("  校验通过")

print("\n依赖就绪。接下来:")
print("  powershell -ExecutionPolicy Bypass -File run_local.ps1")
