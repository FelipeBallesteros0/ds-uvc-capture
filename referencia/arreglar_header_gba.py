#!/usr/bin/env python3
"""Mini-gbafix: escribe logo de Nintendo, título y checksum de header en una
ROM GBA cruda (salida de objcopy con gba_crt0). No toca los bytes 0-3 (branch
de entrada del crt0). El logo se toma de una ROM válida (test_gba.gba)."""
import sys

rom_path, logo_donor, titulo = sys.argv[1], sys.argv[2], sys.argv[3]

with open(logo_donor, 'rb') as f:
    donor = f.read(0xC0)
logo = donor[0x04:0xA0]  # 156 bytes de logo

with open(rom_path, 'rb') as f:
    rom = bytearray(f.read())

rom[0x04:0xA0] = logo
title = titulo.encode('ascii')[:12].ljust(12, b'\x00')
rom[0xA0:0xAC] = title
rom[0xAC:0xB0] = b'TEST'          # game code
rom[0xB0:0xB2] = b'01'            # maker code
rom[0xB2] = 0x96                  # fixed value
rom[0xB3:0xBD] = bytes(10)        # unit/device/reserved/version en cero
chk = 0
for i in range(0xA0, 0xBD):
    chk += rom[i]
rom[0xBD] = (-(chk + 0x19)) & 0xFF

with open(rom_path, 'wb') as f:
    f.write(rom)
print(f"header OK: titulo={titulo} checksum=0x{rom[0xBD]:02X} tam={len(rom)}")
