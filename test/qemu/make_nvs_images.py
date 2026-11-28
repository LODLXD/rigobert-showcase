#!/usr/bin/env python3
"""Erzeugt NVS-Abbilder mit Einstellungen alter Firmware-Versionen fuer den
Emulator-Test der Umrechnung (im ESP-IDF-Docker-Image ausfuehren):

  build_qemu/nvs_v2.bin  Format 2 (Firmware 1.4.1 - 1.6.0, einzelne Keys)
  build_qemu/nvs_v1.bin  Format 1 (Firmware 1.3/1.4.0, ein Struct-Blob)

Beide beschreiben dieselbe Klappe: Zeitplan aktiv, Standort 52.52/13.405,
Versatz -10/+35 Min., Drehrichtung "umkehren" an, Motor bestromt (kein Standby).
"""
import os
import struct
import subprocess
import sys

OUT = "build_qemu"
GEN = os.path.join(os.environ["IDF_PATH"], "components", "nvs_flash", "nvs_partition_generator", "nvs_partition_gen.py")

V2 = """key,type,encoding,value
huehnerklappe,namespace,,
cfg_ver,data,u8,2
enabled,data,u8,1
lat_e6,data,i32,52520000
lon_e6,data,i32,13405000
open_off,data,i32,-10
close_off,data,i32,35
cruise_sps,data,i32,450
ramp_ms,data,i32,80
max_steps,data,u32,12000
invert,data,u8,1
standby,data,u8,0
soft_land,data,u8,1
"""

# Layout des alten Structs auf dem ESP32 (48 Byte, double 8-Byte-ausgerichtet)
blob = struct.pack("<B7xddiiiIBB6x", 1, 52.52, 13.405, -10, 35, 6, 20000, 1, 0)
assert len(blob) == 48
V1 = f"""key,type,encoding,value
huehnerklappe,namespace,,
schedule,data,hex2bin,{blob.hex()}
"""


def make(name, csv):
    os.makedirs(OUT, exist_ok=True)
    path_csv = os.path.join(OUT, name + ".csv")
    with open(path_csv, "w") as f:
        f.write(csv)
    subprocess.check_call([sys.executable, GEN, "generate", path_csv, os.path.join(OUT, name + ".bin"), "0x6000"],
                          stdout=subprocess.DEVNULL)
    print("erzeugt:", os.path.join(OUT, name + ".bin"))


make("nvs_v2", V2)
make("nvs_v1", V1)
