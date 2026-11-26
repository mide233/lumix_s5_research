#!/bin/bash
# Ghidra headless farm for S5 full RE (P0-P5). Sequential; validation-gated.
set -u
if [ -z "${JAVA_HOME:-}" ]; then
  JAVA_HOME=$(ls -d /work/tools_re/jdk25/jdk-25* 2>/dev/null | head -1 || true)
  if [ -z "$JAVA_HOME" ]; then
    JAVA_HOME=$(dirname "$(dirname "$(readlink -f "$(command -v java)")")")
  fi
fi
export JAVA_HOME
export PATH="$JAVA_HOME/bin:$PATH"
AH=$(find /work/tools_re/ghidra_install -maxdepth 3 -name analyzeHeadless -type f 2>/dev/null | head -1 || true)
if [ -z "$AH" ]; then
  echo "Ghidra not found under /work/tools_re/ghidra_install; run .devcontainer/scripts/provision-re-tools.sh --ghidra" >&2
  exit 1
fi
PROJDIR=/work/tools_re/ghidra_projects
PROJ=Farm
SDIR=/work/tools_re/ghidra_scripts
DECROOT=/work/output/decompiled
R1=/work/output/decrypted_extracted/rootfs1
R2=/work/output/decrypted_extracted/rootfs2/usr/pvc/bin
D=/work/output/decrypted
mkdir -p "$PROJDIR" "$DECROOT"

run_elf() { # name file
  local name=$1 file=$2 out="$DECROOT/$1"
  echo "=== [farm] ELF $name ==="
  "$AH" "$PROJDIR" "$PROJ" -import "$file" -scriptPath "$SDIR" -postScript ExportDecomp.java "$out" -deleteProject > "$out.log" 2>&1
  tail -2 "$out.log"
}

run_raw() { # name file base
  local name=$1 file=$2 base=$3 out="$DECROOT/$1"
  echo "=== [farm] RAW $name base=$base ==="
  "$AH" "$PROJDIR" "$PROJ" -import "$file" -processor ARM:LE:32:v7 -loader BinaryLoader -loader-baseAddr "$base" -scriptPath "$SDIR" -postScript ExportDecomp.java "$out" -deleteProject > "$out.log" 2>&1
  tail -2 "$out.log"
}

# --- Phase 1: validation + Panasonic ELF daemons ---
run_elf psm "$R2/psm"
if [ ! -s "$DECROOT/psm/_index.csv" ] || [ "$(grep -c ',0x' "$DECROOT/psm/_index.csv" 2>/dev/null)" -lt 10 ]; then
  echo "VALIDATION_FAILED: psm index missing/empty"; cat "$DECROOT/psm.log" | tail -20; exit 1
fi
run_elf cam_fcgi "$R1/etc/www/cam.fcgi"
for b in lvdp dlna ptpip nwa net linuxutil link; do
  run_elf "$b" "$R2/$b"
done

# --- Phase 2: boot chain (raw ARM) ---
run_raw loader1 "$D/loader1.bin" 0x0
if [ ! -s "$DECROOT/loader1/_index.csv" ]; then
  echo "RAW_IMPORT_FAILED: check processor/loader ids"; cat "$DECROOT/loader1.log" | tail -20; exit 1
fi
run_raw loader2 "$D/loader2.bin" 0x0
run_raw loader3 "$D/loader3.bin" 0x80000000
run_raw zboot "$D/zboot.bin" 0x80120000
echo "PHASE12_DONE"

# --- Phase 3: program 16MB (import+analyze only; keep project for targeted decompiles) ---
"$AH" "$PROJDIR" "$PROJ" -import "$D/program.bin" -processor ARM:LE:32:v7 -loader BinaryLoader -loader-baseAddr 0x06280000 > "$DECROOT/program_import.log" 2>&1
tail -5 "$DECROOT/program_import.log"
echo "FARM_DONE"
