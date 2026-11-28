#!/bin/bash
# End-to-End-Tests der echten Firmware im ESP32-Emulator (QEMU), mit simulierter
# Klappe. Braucht nur Docker und python3. Aufruf im Projektordner:
#
#   bash test/qemu/run_qemu_tests.sh
#
# Baut den Emulator-Testbau (build_qemu/, beruehrt die eigene sdkconfig nicht),
# startet ihn dreimal (frischer Flash, Einstellungen aus 1.4.1-1.6.0, aus 1.4.0)
# und prueft jeweils ueber die HTTP-Schnittstelle.
set -e
cd "$(dirname "$0")/../.."
IMG=espressif/idf:v6.0.2
NAME=rigobert-qemu-test
PORT=18080

docker run --rm -v "$PWD":/project -w /project $IMG bash -lc '
  set -e
  ARGS="-B build_qemu -DSDKCONFIG=build_qemu/sdkconfig"
  idf.py $ARGS "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;test/qemu/sdkconfig.qemu" set-target esp32 >/dev/null
  idf.py $ARGS "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;test/qemu/sdkconfig.qemu" build >/dev/null
  python test/qemu/make_nvs_images.py'

run() {
    local test=$1 nvs=$2
    echo "=================== $test ==================="
    docker rm -f $NAME >/dev/null 2>&1 || true
    docker run --rm -v "$PWD":/project -w /project $IMG bash test/qemu/start_qemu.sh prepare $nvs
    # ohne "fresh": ein "docker restart" (= Stromausfall) behaelt den Flash-Inhalt
    docker run -d -t --name $NAME -p $PORT:8080 -v "$PWD":/project -w /project $IMG \
        bash test/qemu/start_qemu.sh >/dev/null
    local rc=0
    RIGOBERT_URL=http://localhost:$PORT RIGOBERT_QEMU_CONTAINER=$NAME \
        python3 -u test/qemu/e2e_test.py $test || rc=$?
    if [ $rc -ne 0 ]; then
        echo "--- serielle Ausgabe (Ende) ---"
        docker logs $NAME 2>&1 | tail -60
    fi
    docker rm -f $NAME >/dev/null
    return $rc
}

run main
run migration-v2 build_qemu/nvs_v2.bin
run migration-v1 build_qemu/nvs_v1.bin
echo "Alle Emulator-Tests bestanden."
