# PoC step: patch Raceinfo::GetLapCount's default (li r3,3 -> li r3,2) in StaticR.rel (NTSC-U).
# Usage: python patch.py <StaticR.rel in> <out>
import sys, hashlib
OFF = 0x22C00  # REL file offset == guest 0x8052EB60 - load 0x8050BF60
b = bytearray(open(sys.argv[1], 'rb').read())
assert b[OFF:OFF+4] == bytes.fromhex('38600003'), b[OFF:OFF+4].hex()
b[OFF+3] = 0x02
open(sys.argv[2], 'wb').write(b)
print('patched', hex(OFF), b[OFF:OFF+4].hex(), 'sha256', hashlib.sha256(b).hexdigest())
