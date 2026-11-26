#!/bin/bash
# Ghidra 重装脚本（条件触发：农场再异常时执行）
# 用途：用本地保留的 ghidra.zip + unzip（保留 POSIX 执行位）重解压，
#       替换 Python zipfile 解压丢执行位的旧树，然后重跑农场+vmlinux。
# 用法：bash /work/tools_re/reinstall_ghidra.sh [--no-farm]
set -e
ZIP=/work/tools_re/ghidra.zip
URL_FILE=/work/tools_re/gh_url.txt
GH=/work/tools_re/ghidra_install
JDK25=$(ls -d /work/tools_re/jdk25/jdk-25* 2>/dev/null | head -1 || true)
if [ -z "$JDK25" ]; then
  # 迁移后不再打包 JDK：退回容器内 openjdk-21。
  JDK25=$(dirname "$(dirname "$(readlink -f "$(command -v java)")")")
fi

echo "[1/4] zip 来源检查"
if [ ! -f "$ZIP" ]; then
  echo "本地 zip 缺失，重新下载..."
  URL=$(cat "$URL_FILE" 2>/dev/null || true)
  if [ -z "$URL" ]; then
    # 从 GitHub API 解析 latest release
    URL=$(/opt/venv/bin/python - <<'PY'
import json, urllib.request
req = urllib.request.Request(
    "https://api.github.com/repos/NationalSecurityAgency/ghidra/releases/latest",
    headers={"User-Agent": "Mozilla/5.0"})
rel = json.load(urllib.request.urlopen(req, timeout=60))
for a in rel["assets"]:
    if a["name"].endswith(".zip") and "PUBLIC" in a["name"]:
        print(a["browser_download_url"]); break
PY
)
    echo "$URL" > "$URL_FILE"
  fi
  echo "downloading $URL"
  curl -L -A "Mozilla/5.0" -o "$ZIP" "$URL"
else
  echo "使用本地 $ZIP ($(du -h "$ZIP" | cut -f1))"
fi

echo "[2/4] zip CRC 完整性测试"
unzip -t -qq "$ZIP" > /dev/null && echo "zip OK" || { echo "zip 损坏，删除后请重跑本脚本重新下载"; rm -f "$ZIP"; exit 1; }

echo "[3/4] 重解压（unzip 保留执行位）"
rm -rf "$GH"
mkdir -p "$GH"
unzip -q "$ZIP" -d "$GH"

DEC=$(find "$GH" -name decompile -path '*linux_x86_64*' | head -1)
AH=$(find "$GH" -name analyzeHeadless -path '*support*' | head -1)
echo "decompile: $(ls -la "$DEC" | awk '{print $1}')"
echo "analyzeHeadless: $(ls -la "$AH" | awk '{print $1}')"
[ -x "$DEC" ] && [ -x "$AH" ] || { echo "执行位仍缺失（异常）"; exit 1; }
"$AH" 2>&1 | head -2 || true

if [ "${1:-}" = "--no-farm" ]; then
  echo "[4/4] 跳过农场（--no-farm）"; exit 0
fi
echo "[4/4] 重跑农场+vmlinux"
export JAVA_HOME="$JDK25"
bash /work/tools_re/ghidra_farm.sh > /work/output/decompiled/farm_reinstall.log 2>&1
echo "FARM_EXIT=$?"
"$AH" /work/tools_re/ghidra_projects Vmlinux -import /work/output/rea/vmlinux_with_symbols.elf \
  -scriptPath /work/tools_re/ghidra_scripts -postScript ExportDecomp.java \
  /work/output/decompiled/vmlinux -deleteProject > /work/output/decompiled/vmlinux.log 2>&1
echo "VMLINUX_EXIT=$?"
echo "REINSTALL_ALL_DONE"
