#!/bin/bash
# Startet den Emulator-Testbau in QEMU (im Docker-Image espressif/idf:v6.0.2).
# Aufruf im Projektordner, z. B.:
#   docker run --rm -it -p 18080:8080 -v "$PWD":/project -w /project espressif/idf:v6.0.2 \
#       bash test/qemu/start_qemu.sh fresh
# Danach ist die Weboberflaeche der simulierten Klappe unter http://localhost:18080/ erreichbar.
#
#   fresh          Flash-Abbild neu anlegen und starten
#   prepare        Flash-Abbild nur neu anlegen (nicht starten)
#   (nichts)       vorhandenes Abbild weiterverwenden - wie beim Aus- und
#                  Wiedereinschalten der echten Klappe
#   <nvs.bin>      optional nach fresh/prepare: NVS-Abbild (z. B. Einstellungen
#                  einer alten Firmware), wird an Adresse 0x9000 gelegt
set -e
. $IDF_PATH/export.sh >/dev/null 2>&1 || true
B=build_qemu
ARGS=(-B $B -DSDKCONFIG=$B/sdkconfig "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;test/qemu/sdkconfig.qemu")
if [ ! -f $B/huehnerklappe.bin ]; then
    idf.py "${ARGS[@]}" set-target esp32
    idf.py "${ARGS[@]}" build
fi

if [ "$1" = "fresh" ] || [ "$1" = "prepare" ] || [ ! -f $B/qemu_test_flash.bin ]; then
    ( cd $B && python -m esptool --chip esp32 merge-bin --output qemu_test_flash.bin --pad-to-size 4MB @flash_args >/dev/null )
    if [ -n "$2" ]; then
        python - "$2" <<'PY'
import sys
img = bytearray(open("build_qemu/qemu_test_flash.bin", "rb").read())
nvs = open(sys.argv[1], "rb").read()
assert len(nvs) == 0x6000, "NVS-Abbild muss 0x6000 Byte gross sein"
img[0x9000:0x9000 + len(nvs)] = nvs
open("build_qemu/qemu_test_flash.bin", "wb").write(img)
print("NVS-Abbild eingespielt:", sys.argv[1])
PY
    fi
    python - <<'PY'
import os, sys
sys.path.insert(0, os.path.join(os.environ["IDF_PATH"], "tools"))
from idf_py_actions.qemu_ext import QEMU_TARGETS
open("build_qemu/qemu_efuse.bin", "wb").write(QEMU_TARGETS["esp32"].default_efuse)
PY
fi

[ "$1" = "prepare" ] && exit 0

# QEMU direkt starten (exec), damit "docker restart" es sauber beendet - so
# laesst sich ein Stromausfall mit erhaltenem Flash-Inhalt nachstellen.
exec qemu-system-xtensa -M esp32 -m 4M -nographic -serial mon:stdio \
    -drive file=$B/qemu_test_flash.bin,if=mtd,format=raw \
    -drive file=$B/qemu_efuse.bin,if=none,format=raw,id=efuse \
    -global driver=nvram.esp32.efuse,property=drive,value=efuse \
    -nic user,model=open_eth,hostfwd=tcp::8080-:80
