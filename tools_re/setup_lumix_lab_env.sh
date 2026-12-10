#!/usr/bin/env bash
# LUMIX Lab Android APK 逆向分析环境一键搭建脚本
#
# 目录布局（全部大体积/专有产物均在 gitignore 目录下，零污染仓库）：
#   tools_re/jadx/                 — JADX 反编译工具链 (自动下载最新 release)
#   output/lumix_lab/              — 工作目录（已被 .gitignore 的 output/ 忽略）
#     ├── Panasonic_LUMIX_Lab_3.1.0.apk   — APK 原件（保留在 /work/output 下防 /tmp 清理）
#     ├── jadx_src/                       — 完整反编译 Java 源码 + 解码后的 AndroidManifest / res
#     │   ├── sources/
#     │   └── resources/
#     ├── unpacked/                       — 原始 DEX + JNI 原生库 (libllc.so 等)
#     └── native/                         — libllc.so 符号表、字符串、ARMv7 反汇编索引
#
# 用法：
#   bash /work/tools_re/setup_lumix_lab_env.sh [--apk /path/to/app.apk] [--force] [--jadx-only]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
JADX_DIR="$ROOT/tools_re/jadx"
JADX_BIN="$JADX_DIR/bin/jadx"
JADX_ZIP="$ROOT/tools_re/jadx.zip"
LAB_DIR="$ROOT/output/lumix_lab"
DEFAULT_APK="$LAB_DIR/Panasonic_LUMIX_Lab_3.1.0.apk"
TMP_APK="/tmp/Panasonic_LUMIX_Lab_3.1.0.apk"

APK_SRC=""
FORCE=0
JADX_ONLY=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    --apk)       APK_SRC="$2"; shift 2 ;;
    --force)     FORCE=1; shift ;;
    --jadx-only) JADX_ONLY=1; shift ;;
    -h|--help)
      sed -n '2,20p' "$0"
      exit 0
      ;;
    *) echo "Unknown arg: $1" >&2; exit 2 ;;
  esac
done

mkdir -p "$ROOT/tools_re" "$LAB_DIR"

echo "[1/4] 检查 Java 与 JADX 工具链"
if ! command -v java >/dev/null 2>&1; then
  echo "ERROR: java not found in PATH" >&2
  exit 1
fi
java -version 2>&1 | head -n 1

if [[ ! -x "$JADX_BIN" || "$FORCE" -eq 1 ]]; then
  if [[ ! -f "$JADX_ZIP" || "$FORCE" -eq 1 ]]; then
    URL=$(python3 - <<'PY'
import json, urllib.request
req = urllib.request.Request(
    "https://api.github.com/repos/skylot/jadx/releases/latest",
    headers={"User-Agent": "Mozilla/5.0"},
)
rel = json.load(urllib.request.urlopen(req, timeout=30))
for a in rel["assets"]:
    name = a["name"]
    if name.startswith("jadx-") and name.endswith(".zip") and "gui" not in name:
        print(a["browser_download_url"])
        break
PY
)
    echo "  下载 JADX: $URL"
    curl -fL -A "Mozilla/5.0" -o "$JADX_ZIP" "$URL"
  fi
  unzip -t -qq "$JADX_ZIP"
  rm -rf "$JADX_DIR"
  mkdir -p "$JADX_DIR"
  unzip -q "$JADX_ZIP" -d "$JADX_DIR"
  chmod +x "$JADX_BIN" "$JADX_DIR/bin/jadx-gui" 2>/dev/null || true
fi
echo "  JADX ready: $("$JADX_BIN" --version 2>&1 | head -n 1) ($JADX_BIN)"

if [[ "$JADX_ONLY" -eq 1 ]]; then
  echo "DONE (--jadx-only)"
  exit 0
fi

echo "[2/4] 定位并归档 LUMIX Lab APK"
if [[ -n "$APK_SRC" ]]; then
  if [[ ! -f "$APK_SRC" ]]; then
    echo "ERROR: APK not found: $APK_SRC" >&2
    exit 1
  fi
  TARGET_APK="$LAB_DIR/$(basename "$APK_SRC")"
  if [[ "$(readlink -f "$APK_SRC")" != "$(readlink -f "$TARGET_APK" 2>/dev/null || true)" ]]; then
    cp -f "$APK_SRC" "$TARGET_APK"
  fi
elif [[ -f "$DEFAULT_APK" ]]; then
  TARGET_APK="$DEFAULT_APK"
elif [[ -f "$TMP_APK" ]]; then
  echo "  从 $TMP_APK 导入到 $DEFAULT_APK"
  cp -f "$TMP_APK" "$DEFAULT_APK"
  TARGET_APK="$DEFAULT_APK"
else
  echo "ERROR: 未找到 APK。请通过 --apk <path> 指定或放置到 $DEFAULT_APK" >&2
  exit 1
fi

SHA256=$(sha256sum "$TARGET_APK" | awk '{print $1}')
echo "  APK: $TARGET_APK ($(du -h "$TARGET_APK" | cut -f1), sha256=${SHA256:0:16}...)"
printf "%s  %s\n" "$SHA256" "$(basename "$TARGET_APK")" > "$LAB_DIR/apk.sha256"

echo "[3/4] 解包 DEX / Native libllc.so 与导出原生符号"
UNPACK_DIR="$LAB_DIR/unpacked"
NATIVE_DIR="$LAB_DIR/native"
if [[ ! -d "$UNPACK_DIR" || "$FORCE" -eq 1 ]]; then
  rm -rf "$UNPACK_DIR" "$NATIVE_DIR"
  mkdir -p "$UNPACK_DIR" "$NATIVE_DIR"
  unzip -q -o "$TARGET_APK" 'classes*.dex' 'lib/armeabi-v7a/libllc.so' 'lib/arm64-v8a/libllc.so' 'AndroidManifest.xml' -d "$UNPACK_DIR" || true
  for abi in armeabi-v7a arm64-v8a; do
    SO="$UNPACK_DIR/lib/$abi/libllc.so"
    if [[ -f "$SO" ]]; then
      readelf -Ws "$SO" > "$NATIVE_DIR/libllc_${abi}_syms.txt" 2>&1 || true
      strings -t x -n 4 "$SO" > "$NATIVE_DIR/libllc_${abi}_strings.txt" 2>&1 || true
    fi
  done
  if [[ -f "$UNPACK_DIR/lib/armeabi-v7a/libllc.so" ]] && command -v arm-none-eabi-objdump >/dev/null 2>&1; then
    arm-none-eabi-objdump -d "$UNPACK_DIR/lib/armeabi-v7a/libllc.so" > "$NATIVE_DIR/libllc_armv7_disasm.s" 2>/dev/null || true
  fi
fi
echo "  unpacked & native indices ready under $NATIVE_DIR"

echo "[4/4] 使用 JADX 反编译 APK（保留原始类名以对齐既有注释）"
JADX_OUT="$LAB_DIR/jadx_src"
if [[ ! -d "$JADX_OUT/sources" || "$FORCE" -eq 1 ]]; then
  rm -rf "$JADX_OUT"
  mkdir -p "$JADX_OUT"
  # 保留原始 ProGuard/R8 类名（不加 --deobf），与 Luminol 注释中的 H5/j.java、M1.java、C2538k2.java 等 1:1 对齐
  "$JADX_BIN" -j "$(nproc)" -d "$JADX_OUT" --show-bad-code "$TARGET_APK" \
    > "$LAB_DIR/jadx.log" 2>&1 || true
fi

JAVA_CNT=$(find "$JADX_OUT/sources" -name '*.java' 2>/dev/null | wc -l)
RES_CNT=$(find "$JADX_OUT/resources" -type f 2>/dev/null | wc -l)
echo "  JADX output: $JADX_OUT ($JAVA_CNT .java files, $RES_CNT resource files)"
echo "  Log:         $LAB_DIR/jadx.log"
echo "SETUP_LUMIX_LAB_ENV_DONE"
