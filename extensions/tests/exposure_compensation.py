# SPDX-License-Identifier: MIT
"""Replay the C 1.70 photo exposure widgets with Unicorn 2 and the ARM module.

Run python -B extensions/tests/exposure_compensation.py Z7_2_0170.bin with the
module build tools on PATH. The supplied firmware is read only.
"""
from pathlib import Path
import struct
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB
from unicorn.arm_const import (UC_CPU_ARM_CORTEX_A15, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP)

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from extensions import build_modules
from tools.build import BASE, extract_master
from tools.build_slave import thumb_branch

MODULE, STOP, SNAPSHOT = 0x20000000, 0x30010000, 0xb202be70
EV, METER = 14, 31
TEXT = 0xb3100000


def replay(firmware):
    packed, info = build_modules.build()
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A15)
    for start, size in [(BASE, (len(firmware)+4095) & ~4095), (MODULE, 12 << 20),
                        (0xb1800000, 32 << 20), (0x30000000, 0x20000)]:
        cpu.mem_map(start, size)
    cpu.mem_write(BASE, firmware)
    src, dst, size = struct.unpack_from('<III', firmware, 0xc018)
    cpu.mem_write(dst, firmware[src-BASE:src-BASE+size])  # Initialized widget data
    cpu.mem_write(MODULE, packed[64:64+info['image_bytes']])

    def read(address, size=4):
        return int.from_bytes(cpu.mem_read(address, size), 'little')

    def write(address, value, size=4):
        cpu.mem_write(address, value.to_bytes(size, 'little'))

    def symbol(name):
        return MODULE + info['symbols'][name]

    def call(address):
        cpu.reg_write(UC_ARM_REG_SP, STOP - 16)
        cpu.reg_write(UC_ARM_REG_LR, STOP + 1)
        cpu.emu_start(address | 1, STOP, count=250000)
        assert cpu.reg_read(UC_ARM_REG_PC) == STOP

    for offset in info['relocations']:
        write(MODULE + offset, MODULE + read(MODULE + offset))

    def service(cpu, address, size, _):
        arg = cpu.reg_read(UC_ARM_REG_R0)
        result = 0
        if address == symbol('z72_inline_call_install') & ~1:
            # Every display hook needs its own unused eight-byte branch island.
            site, original, following, island = struct.unpack('<4I', cpu.mem_read(arg, 16))
            assert read(site) == original and read(site+4) == following and not read(island, 8)
            branch, = struct.unpack('<I', thumb_branch(site, island))
            write(site, branch | 0x40000000)  # BL
            write(island, 0xf000f8df)  # LDR.W PC, [PC]
            write(island+4, cpu.reg_read(UC_ARM_REG_R1))
            result = 1
        elif address in (0x10522ec8, 0x105232ae) and arg in (EV, METER):
            return  # Run stock layout and painting for these two widgets only.
        elif address == 0x1063c7d4 and arg == 0x12d2:
            result = reduced
        elif address == 0x1055213a:
            result = 0x3b16 if output == 4 else 0x3b15  # Active photo page property
        elif address == symbol('extension_settings_load_record') & ~1:
            words = cpu.reg_read(UC_ARM_REG_R1)
            write(words, 0x0f if groups is None else 0x1f)  # Native or custom DISP
            if groups is not None:
                write(words+4, groups)  # Display 1 on both outputs
            result = 5
        elif address == 0x1055dc58:
            result = 1  # Meter update enabled
        cpu.reg_write(UC_ARM_REG_R0, result)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    # Stub camera flags, property reads and graphics allocation. Stop before rasterization.
    for address in [symbol('z72_inline_call_install') & ~1, 0x10522ec8, 0x105232ae,
                    symbol('extension_settings_load_record') & ~1,
                    symbol('extension_settings_select') & ~1, 0x1055213a, 0x106355a0,
                    0x1063c7d4, 0x1055dc58, 0x1061dd6c, 0x1061f628, 0x104e6402,
                    0x1063c826, 0x1073a404]:
        cpu.hook_add(UC_HOOK_CODE, service, None, address, address)

    write(0xb202f728, 0xb1821b1c)  # Live app
    write(0xb202ce20, 0xb3000100)
    write(0xb202ce08, 0xb202ce28)
    write(0xb20287b8, TEXT)
    objects = {EV: [], METER: []}
    for widget in objects:
        descriptor = read(0x1094aa24 + widget*4)
        for layer in range(read(descriptor + 0x28, 1)):
            obj = 0xb3001000 + (widget*64 + layer)*0x140
            objects[widget].append(obj)
            write(read(descriptor + 0x2c) + layer*48 + 0x24, obj)
            write(obj + 0x48, 0xb202ce28)
            write(obj + 0x2c, 1)
    outline, icon, text = objects[EV]

    def icon_visible():
        # Only the LCD draws the extra outline. A visible type 6 node is a clear.
        return bool(read(icon+0x28)) and read(icon+4, 2) == 4 and read(icon+8) == 0x129b

    def frame(index, meter, op=0, dial=0, step=0):
        for offset, value in [(0x3a, index), (0x35, meter), (0x39, 37), (0, op),
                              (0x14c, dial & 255), (0xd8, step)]:
            write(SNAPSHOT + offset, value, 1)
        call(0x10558058)  # Icon and adjustment value
        call(0x1055528e)  # Meter
        call(0x1052329c)  # Clear and layout
        call(0x105232bc)  # Submit dirty widgets
        call(0x10554dda)  # Reset dirty bits and advance the previous snapshot
        cpu.mem_write(SNAPSHOT + 0x384, bytes(cpu.mem_read(SNAPSHOT, 0x384)))
        bars = any(read(obj+0x28) and read(obj+4, 2) != 6 for obj in objects[METER])
        label = None
        if read(text+0x28) and read(text+4, 2) == 2:
            label = bytes(cpu.mem_read(TEXT, 8)).split(b'\0')[0].decode('ascii')
        return label, bars

    for output, reduced, x, y in [(1, 0, 548, 138), (4, 0, 892, 868), (4, 1, 892, 782)]:
        write(0xb181d3a4, output)
        write(0xb181b484, output)
        write(0xb181da91, output >> 1, 1)
        write(0xb180854c, output >> 2, 1)
        groups = None
        call(symbol('disp_load_settings'))
        call(symbol('focal_before_live'))
        call(symbol('disp_before_live'))
        call(symbol('focal_after_live'))
        call(0x10554cf8)  # Invalidate the previous snapshot on a display change
        for index in range(41):
            # Nikon interleaves thirds and halves around index 20 (zero).
            unit, part = divmod(abs(index-20), 4)
            sign = '-' if index < 20 else '+' if index > 20 else ''
            expected = f"{sign}{unit}.{'0357'[part]}Ev"
            assert frame(index, 2 if index != 20 else 0) == (expected, False)
            assert icon_visible()
            assert read(icon+16) == read(outline+16) == x | (y << 16)
            assert read(text+16, 2) == read(icon+20, 2) + 4
        for step, increment in enumerate((2, 3)):  # Pending dial value in sixths
            for dial in range(-30, 31, increment):
                expected = f'{dial/6:+.1f}Ev' if dial else '0.0Ev'
                assert frame(19, 1, 2, dial, step) == (expected, False)
        assert frame(17, 1) == ('-0.7Ev', True)  # Manual meter
        assert frame(21, 3) == ('+0.3Ev', True)  # Bracketing
        assert frame(17, 2, 5) == ('-0.7Ev', False)  # ISO button
        # Return the dial to zero, release the button and leave it at rest.
        assert frame(21, 2, 2, 0) == ('0.0Ev', False)
        for _ in range(2):
            assert frame(20, 0) == ('0.0Ev', False)
            assert icon_visible()
        assert frame(20, 1) == ('0.0Ev', True)  # Manual scale stays independent

        # Movie standby and recording keep the native scale and no Ev suffix.
        for movie in (1, 0):
            write(0xb25519b8, movie)
            write(SNAPSHOT+0x40, movie, 1)
            for state in range(4 if movie else 1):
                write(SNAPSHOT+0x1a7, state, 1)
                call(0x10554cf8)
                assert frame(20, 0)[0] == (None if movie else '0.0Ev')
                assert icon_visible() == (not movie)
                assert frame(21, 2) == ((None, True) if movie else ('+0.3Ev', False))

        # The icon belongs to Basic. Legacy ISO alone enables Basic, while
        # the former Other information bit now only enables Detailed.
        for groups, visible in [(0x0f, True), (0xf0, False), (0xff, True),
                                (0, False), (0x04, True), (0x40, False)]:
            call(symbol('disp_load_settings'))
            for op in (0, 5, 0):
                write(SNAPSHOT, op, 1)
                call(symbol('disp_before_live'))
                expected = ('+0.3Ev', False) if visible else (None, True)
                assert frame(21, 2, op) == expected, (output, reduced, groups, op)
                assert frame(20, 0, op) == ('0.0Ev' if visible else None, False)
                assert icon_visible() == visible
    print('PASS LCD and both EVF layouts, native and custom DISP, zero, movie handoff, metering and bracketing')


if __name__ == '__main__':
    replay(extract_master(Path(sys.argv[1]).read_bytes()))
