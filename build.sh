#!/bin/sh
set -eu

PROJECT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
FW_DIR=${CFW_FRAMEWORK_DIR:-"$PROJECT_DIR/../cfw-e89-probe/framework-0.12.0"}
BUNDLED_CC="$PROJECT_DIR/../cfw-e89-probe/toolchain/root/usr/bin/sh4-linux-gnu-gcc-11"
APP_ID=e89-amber-display
VERSION=0.3.0

if [ -n "${CFW_APP_CC:-}" ]; then
  CC="$CFW_APP_CC"
elif [ -x "$BUNDLED_CC" ]; then
  CC="$BUNDLED_CC"
else
  CC="sh4-linux-gnu-gcc"
fi

case "$CC" in
  */usr/bin/*)
    tool_root=${CC%%/usr/bin/*}
    if [ -d "$tool_root/usr/lib/x86_64-linux-gnu" ]; then
      export LD_LIBRARY_PATH="$tool_root/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    fi
    ;;
esac

GEN_DIR="$PROJECT_DIR/build/generated"
OUT_DIR="$PROJECT_DIR/dist/plugins/$APP_ID"
mkdir -p "$PROJECT_DIR/build/sh4" "$GEN_DIR/cicfw" "$OUT_DIR"

python3 - "$FW_DIR" "$GEN_DIR/cicfw/lvgl_config.h" <<'PY'
import hashlib
import json
import sys
from pathlib import Path

fw = Path(sys.argv[1])
out = Path(sys.argv[2])
lock = json.loads((fw / "tools/lvgl.lock.json").read_text())
conf = (fw / "src/lvgl/lv_conf.h").read_bytes().replace(b"\r\n", b"\n")
contract = "cfw-lvgl8-1:" + hashlib.sha256(lock["commit"].encode() + conf).hexdigest()
out.write_text(
    "#ifndef CICFW_LVGL_CONFIG_H\n"
    "#define CICFW_LVGL_CONFIG_H\n"
    f'#define CICFW_LVGL_CONTRACT "{contract}"\n'
    "#endif\n",
    encoding="ascii",
)
print(contract)
PY

"$CC" \
  -m4 -ml -Wa,-isa=sh4 -std=gnu99 -Os -fPIC -ffreestanding \
  -fno-stack-protector -fno-asynchronous-unwind-tables \
  -ffunction-sections -fdata-sections -DSDATA_NO_THREADS \
  -Wall -Wextra -nostdinc -DLV_CONF_INCLUDE_SIMPLE \
  -isystem "$FW_DIR/sdk/include-app/libc" \
  -isystem "$("$CC" -print-file-name=include)" \
  -I"$GEN_DIR" \
  -I"$FW_DIR/include" \
  -I"$FW_DIR/out/deps" \
  -I"$FW_DIR/src/lvgl" \
  -I"$PROJECT_DIR" \
  -I"$PROJECT_DIR/vendor/sdata" \
  "$PROJECT_DIR/app.c" \
  "$PROJECT_DIR/vendor/sdata/moip_ro.c" \
  "$PROJECT_DIR/vendor/sdata/math_u32.c" \
  "$PROJECT_DIR/vendor/sdata/plat_qnx_sh4.c" \
  -nostdlib -shared -Wl,-soname,app.so \
  -Wl,--version-script,"$PROJECT_DIR/app.map" \
  -Wl,--hash-style=sysv -Wl,--gc-sections \
  -Wl,-z,norelro -Wl,-z,max-page-size=0x1000 \
  -Wl,-z,noseparate-code -Wl,--build-id=none -Wl,-s \
  -lgcc \
  -o "$PROJECT_DIR/build/sh4/app.so"

cp "$PROJECT_DIR/plugin.ini" "$OUT_DIR/plugin.ini"
cp "$PROJECT_DIR/build/sh4/app.so" "$OUT_DIR/app.so"

(
  cd "$OUT_DIR"
  printf '%s %s\n' "$APP_ID" "$VERSION"
  sha256sum app.so plugin.ini
) > "$OUT_DIR/build-info.txt"

python3 - "$PROJECT_DIR/dist" "$APP_ID" "$VERSION" <<'PY'
import sys
import zipfile
from pathlib import Path

dist = Path(sys.argv[1])
app_id = sys.argv[2]
version = sys.argv[3]
zip_path = dist / f"{app_id}-{version}-cfw.zip"
if zip_path.exists():
    zip_path.unlink()
with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
    for path in sorted((dist / "plugins").rglob("*")):
        if path.is_file():
            z.write(path, path.relative_to(dist).as_posix())
print(zip_path)
PY
