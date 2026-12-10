#!/usr/bin/env python3
"""tests/cmos_crc_test.py: the PS/2's CMOS check, a CRC-16, on the host and in the kernel.

Job: IBM's PS/2 Model 30-286 checks its configuration in CMOS memory with a CRC-16 (CRC-16/CCITT-FALSE: polynomial
1021h, starting at FFFFh, bits from the top, no final XOR) of the bytes 10h-31h, kept at 32h (high byte) and 33h
(low byte); docs/HARDWARE.md, "Real-time clock and CMOS memory". This test has two parts:
  with no arguments   the CRC written here in Python must give the known values: the catalogue's check value of
                      CRC-16/CCITT-FALSE (29B1h for "123456789"), BB49h for a configuration read from the PS/2 in
                      86Box, and 0 over 10h-33h once the CRC is in place (how the BIOS checks it).
  --qemu Q --image I  boot I, whose kernel was assembled with PERDIA_PS2_CMOS (the PS/2's layout on any machine),
                      run "cmos fix", and check that the CRC the kernel wrote into 32h-33h (kernel/drivers/cmos.inc,
                      lib/crc.inc) is the CRC of the configuration "cmos fix" writes on the 2 MB machine it boots (BOOT_MEMORY_MB,
                      the extended memory in 17h-18h and 30h-31h), worked out here, and that /bin/cmos finds it valid.

Usage: cmos_crc_test.py [--qemu qemu-system-i386 --image build/perdia_ps2cmos.img]
"""

import argparse
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
CRC_INIT = 0xFFFF
CRC_POLY = 0x1021
CRC_FIRST, CRC_LAST = 0x10, 0x31            # the bytes the CRC covers
SUM_FIRST, SUM_LAST, SUM_AT = 0x10, 0x2D, 0x2E  # the AT's sum, kept at 2Eh-2Fh (inside the CRC's bytes)
# Bytes 10h-31h of a configuration the PS/2 Model 30-286's BIOS accepts (86Box 6.0), and the CRC kept with them.
PS2_VECTOR = bytes.fromhex("40 09 90 00 03 80 02 80 05" + " 00" * 21 + " 01 da 80 05")
PS2_VECTOR_CRC = 0xBB49


def crc16_ccitt(data, crc=CRC_INIT):
    """CRC-16/CCITT-FALSE of data, a bit at a time, as lib/crc.inc works it out."""
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = (crc << 1) ^ CRC_POLY if crc & 0x8000 else crc << 1
            crc &= 0xFFFF
    return crc


def fixed_configuration(ext_kb=0, fpu=True):
    """Bytes 10h-31h as "cmos fix" (user/bin/cmos.asm) leaves them on QEMU's machine, whose BIOS leaves the bytes it
    does not write at 0, with the AT's sum the kernel adds."""
    cmos = bytearray(0x40)
    cmos[0x10] = 0x40                       # A: 1.44 MB, no B:
    cmos[0x11] = 0x09                       # the PS/2's hard disk type
    cmos[0x12] = 0x90                       # C: type 9
    cmos[0x14] = 0x03 if fpu else 0x01      # one floppy drive, VGA, the coprocessor
    cmos[0x15:0x17] = (640).to_bytes(2, "little")
    cmos[0x17:0x19] = ext_kb.to_bytes(2, "little")
    cmos[0x30:0x32] = ext_kb.to_bytes(2, "little")
    cmos[SUM_AT:SUM_AT + 2] = sum(cmos[SUM_FIRST:SUM_LAST + 1]).to_bytes(2, "big")
    return bytes(cmos[CRC_FIRST:CRC_LAST + 1])


def unit():
    checks = [
        ("check value", crc16_ccitt(b"123456789"), 0x29B1),
        ("PS/2 configuration", crc16_ccitt(PS2_VECTOR), PS2_VECTOR_CRC),
        ("over 10h-33h", crc16_ccitt(PS2_VECTOR + PS2_VECTOR_CRC.to_bytes(2, "big")), 0),
    ]
    failed = 0
    for name, got, want in checks:
        print(f"{name}: {got:04X}h (want {want:04X}h)")
        failed += got != want
    return 1 if failed else 0


BOOT_MEMORY_MB = 2                       # the machine booted: the PS/2's 2 MB, as every test (1024 KB above 1 MB)


def boot(qemu, image):
    crc = crc16_ccitt(fixed_configuration(ext_kb=(BOOT_MEMORY_MB - 1) * 1024))
    line = f"  32h  PS/2 CRC           {crc:04X}h  valid on a PS/2"
    print(f"expecting: {line}", flush=True)
    command = [sys.executable, str(HERE / "boot_test.py"), "--qemu", qemu, "--image", image,
               "--memory", str(BOOT_MEMORY_MB), "--expect", "$ ", "--send", "cmos fix\\r", "--expect", "cmos: configuration written",
               "--expect", "2Eh  checksum           ", "--expect", "  valid\\r\\n",
               "--expect", line, "--expect", "$ "]
    return subprocess.run(command).returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--qemu")
    parser.add_argument("--image")
    args = parser.parse_args()
    if args.qemu and args.image:
        return boot(args.qemu, args.image)
    return unit()


if __name__ == "__main__":
    sys.exit(main())
