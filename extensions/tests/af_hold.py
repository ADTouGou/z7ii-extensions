# SPDX-License-Identifier: MIT
"""Replay real f2 and g2 ARM handlers with Unicorn 2 and simulated services.

Run python -B extensions/tests/af_hold.py with the module build tools on PATH.
This test needs neither a firmware image nor a camera or a memory card.
"""
from pathlib import Path
import struct
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_THUMB
from unicorn.arm_const import (UC_CPU_ARM_CORTEX_A15, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP)

MODULE, STOP, PACKET = 0x20000000, 0x30010000, 0x30011000
SELECTOR, MENU = 0xb25519b8, 0xb1824f0c
PROPS = ((0x56b, 0x56c, 0x58a, 0x58b), (0xc29, 0xc2a, 0xc3b, 0xc3c))
MOVIE_SETTERS = (0x10599d64, 0x10599d6e, 0x10599d78, 0x10599d92,
                 0x10599dac, 0x10599dc6, 0x10599de0, 0x10599dfa)
KEYS = ((4, 0x4000), (44, 0x4000), (4, 0x200000), (44, 0x8000), (24, 0x2000),
        (24, 2), (24, 0x08000000), (24, 0x4000), (4, 32), (4, 16), (4, 64), (4, 128), (24, 1))


def replay(packed, info):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A15)
    for start, size in ((0x10000000, 32 << 20), (MODULE, 48 << 20), (0xb1800000, 32 << 20),
                        (0x30000000, 0x20000)):
        cpu.mem_map(start, size)

    def read(addr):
        return int.from_bytes(cpu.mem_read(addr, 4), 'little')

    def write(addr, value):
        cpu.mem_write(addr, value.to_bytes(4, 'little'))

    def symbol(name):
        return MODULE + info['symbols'][name]

    cpu.mem_write(MODULE, packed[64:64+info['image_bytes']])
    for offset in info['relocations']:
        write(MODULE+offset, MODULE+read(MODULE+offset))

    def call(entry, *args):
        addr = symbol(entry) if isinstance(entry, str) else entry
        cpu.reg_write(UC_ARM_REG_SP, STOP-16)
        cpu.reg_write(UC_ARM_REG_LR, STOP+1)
        for i, value in enumerate(args):
            cpu.reg_write(UC_ARM_REG_R0+i, value)
        cpu.emu_start(addr | 1, STOP, count=200000)
        assert cpu.reg_read(UC_ARM_REG_PC) == STOP, (entry, hex(cpu.reg_read(UC_ARM_REG_PC)))
        return cpu.reg_read(UC_ARM_REG_R0)

    props = {0x56b: 2, 0xc29: 4, 0x56c: 1, 0xc2a: 1, 0x58a: 2, 0xc3b: 2, 0x58b: 1, 0xc3c: 1}
    busy = False
    denied, blocked = set(), set()
    saves, writes = [], []
    success = {symbol(n) & ~1 for n in ('z72_raw_input_install', 'z72_inline_call_install',
                                         'wide_geometry_transfer_small', 'bird_af_prepare',
                                         'z72_subject_af_prepare', 'z72_usb_af_prepare')}
    storage = {symbol(n) & ~1 for n in ('extension_settings_save', 'extension_settings_save_record')}
    geometry = {symbol(n) & ~1 for n in ('wide_geometry_set', 'wide_geometry_clear',
                                          'wide_geometry_cancel_focus_transfer', 'wide_display_update')}

    def service(cpu, addr, size, data):
        arg, value = cpu.reg_read(UC_ARM_REG_R0), cpu.reg_read(UC_ARM_REG_R1)
        result = int(addr in success)
        if addr == 0x1063c7d4:
            result = props.get(arg, 0)
        elif addr == 0x1063c7e0:
            writes.append((arg, value))
            if arg not in denied:
                props[arg] = value
        elif addr in MOVIE_SETTERS:
            row = MOVIE_SETTERS.index(addr)
            props[0xc2a] = (1, 3, 4, 4, 4, 6, 6, 6)[row]
            if row >= 2:
                props[0xc3b if row < 5 else 0xc3c] = (row-2) % 3
            writes.append(('movie', row))
        elif addr == 0x106355a0:
            result = int(busy)
        elif addr == 0x10580590:
            result = int(arg in blocked)
        elif addr == 0x10360fac:
            cpu.mem_write(arg, bytes(cpu.mem_read(value, cpu.reg_read(UC_ARM_REG_R2))))
            result = arg
        elif addr in storage:
            saves.append((arg, value))
            result = 1
        cpu.reg_write(UC_ARM_REG_R0, result)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    services = {0x1063c7d4, 0x1063c7e0, 0x106355a0, 0x10580590, 0x10360fac, 0x10553eec,
                0x1052336a, 0x10554cf8, 0x106332fe}
    for address in services.union(success, storage, geometry, MOVIE_SETTERS):
        cpu.hook_add(UC_HOOK_CODE, service, None, address, address)

    def switch(bank):
        write(SELECTOR, bank)
        props[0x168c] = bank

    switch(0)
    write(0xb202f728, 0xb1821b1c)
    write(0xb181d3a4, 1)
    for row in range(10):
        write(0x11824624+28*row, 0x200+row)
    detectors = ('bird_af', 'aircraft_af', 'vehicle_af', 'usb_af')
    for i, feature in enumerate(('custom_wide_af', 'subject_tracking', 'dynamic_area_af', *detectors)):
        descriptor = symbol('z72_'+feature)
        call(read(read(descriptor+76)+16), 0x900+i*16, 0xd00+i*16)
    for feature in detectors:
        assert call(read(symbol('z72_'+feature)))
    call(read(symbol('z72_dynamic_area_af')+4))
    # Register the module's real area and action tables. No OEM menu data
    # is mapped, so preparation intentionally stops before publishing UI.
    call('z72_photo_af_prepare')
    call('z72_f2_extend', PACKET+512)
    call('z72_f2_prepare', PACKET+256)
    assert call('z72_photo_af_count') >= 23
    photo_update = read(symbol('z72_af_area_shortcut')+52)
    movie_update = read(symbol('z72_movie_af')+52)
    held = set()

    def send(*buttons, frame=True):
        nonlocal held
        down = set(buttons)
        packet = [0]*24
        for key in held | down:
            offset, mask = KEYS[key]
            for i, bit in enumerate((key in down, key in held, key in down ^ held,
                                     key in down-held, key in held-down)):
                if bit:
                    packet[offset//4+i] |= mask
        cpu.mem_write(PACKET, struct.pack('<24I', *packet))
        held = down
        movie = props[0x168c] == 1
        before = len(writes), len(saves)
        call('map_input' if movie else 'af_shortcut_input', PACKET)
        assert before == (len(writes), len(saves))
        if frame:
            call(movie_update if movie else photo_update)

    def state():
        bank = props[0x168c]
        return (call('z72_photo_af_selected_target'), call('wide_af_live_scale'),
                *(props[p] for p in PROPS[bank]))

    def current():
        return call('z72_photo_af_current')

    def hud():
        # v0.48 tracks the actual area and the live subject separately from
        # the native backing row. Exercise the real HUD selector, not drawing.
        call('z72_photo_af_hud_before')
        return read(symbol('selected_badge'))

    original = state()
    send(0)
    send()
    assert state() == original
    for button in range(len(KEYS)):
        assert call('af_shortcut_save', button, 9)
        before = len(saves)
        send(button)
        assert current() == 9, button
        count = len(writes)
        send(button)
        assert len(writes) == count
        send()
        assert state() == original and len(saves) == before
    print('PASS all 13 f2 buttons, no repeat, release restores both subject rows')

    shared = [2, *range(4, 13), *range(14, 22)]
    f2_pairs = 0
    for mode in (1, 2):
        props[0x56b] = mode
        choices = shared + ([1] if mode == 1 else [3, 13, 22, 23])
        for source in choices:
            assert call('z72_photo_af_select', 0, source)
            for target in choices:
                assert call('af_shortcut_save', 0, target)
                before = state(), len(saves)
                send(0)
                assert current() == target, (source, target, state())
                send()
                assert (state(), len(saves)) == before and current() == source, (source, target, state())
                f2_pairs += 1
    assert call('z72_photo_af_select_subject', 0, 4, 2)
    assert call('af_shortcut_save', 0, 4)
    before = state(), len(saves)
    send(0)
    assert state()[:2] == (0, 0) and props[0x56c] == 3
    send()
    assert (state(), len(saves)) == before
    # Cycling detection to Off leaves Wide S on the extension's geometry.
    # A shortcut may select ordinary Wide S (same ID) or a different area.
    call('z72_photo_af_cycle_subject', 1)
    assert state()[0] == 4 and props[0x56c] == 4 and props[0x58a] == 0
    for target in (7, 4):
        assert call('af_shortcut_save', 0, target)
        before = state(), len(saves)
        send(0)
        assert current() == target and state()[:2] == (0, 0)
        send()
        assert (state(), len(saves)) == before
    print('PASS Wide S geometry after cycling subject detection to Off')
    assert call('z72_photo_af_select', 0, 11)
    call('z72_photo_af_cycle_subject', 1 << 2)
    assert props[0x58a] == 2 and call('wide_subject', 0) == 1
    send(0)
    send()
    assert current() == 11 and props[0x58a] == 2 and call('wide_subject', 0) == 1
    print(f'PASS {f2_pairs} f2 pairs, C1/C2, Wide S, Tracking, Birds, Aircraft, Vehicles, USB, Dynamic M/L, no temporary CFG saves')

    # A C1 subject selected with the cycle shortcut is a live override. It
    # must reappear on the HUD after release, even across crop changes.
    assert hud() == 0x302
    assert call('af_shortcut_save', 0, 14)
    send(0)
    assert hud() == 0x203
    send()
    assert hud() == 0x302
    assert call('z72_photo_af_subject_mask', 3) and not call('z72_photo_af_subject_mask', 0)
    assert call('af_shortcut_save', 0, 12)
    wide_update = read(symbol('z72_custom_wide_af')+52)
    write(symbol('live_source'), 8256 | (5504 << 16))
    for crop in (1, 2, 0):
        write(symbol('active_area'), 7+crop if crop else 0)
        call(wide_update)
        assert call('tele_zoom_crop') == crop
        before = state(), len(saves)
        assert before[0][1] >> 16 & 3 == crop
        send(0)
        assert current() == 12 and hud() == 0x402
        assert call('wide_af_live_scale') >> 16 & 3 == crop
        send()
        assert hud() == 0x302 and (state(), len(saves)) == before
    write(symbol('live_source'), 0)
    print('PASS photo HUD C1/C2, bird badge and 1.4x/2x/uncropped preset handoffs')

    assert call('z72_photo_af_select', 0, 2)
    assert call('af_shortcut_save', 0, 7) and call('af_shortcut_save', 1, 10)
    props[0x1145] = 1  # An OEM Fn1 assignment supersedes the saved extension.
    send(0)
    send()
    assert current() == 2
    props[0x1145] = 0
    for remaining, expected in ((0, 7), (1, 10)):
        send(0)
        send(0, 1)
        assert current() == 10
        send(remaining)
        assert current() == expected
        send()
        assert current() == 2
    # A newly loaded U preset can happen to use the same area as the
    # temporary one. Do not restore a setting from the previous preset.
    for mode in (7, 8, 9):
        send(0)
        assert current() == 7
        props[0] = mode
        send()
        assert current() == 7
        assert call('z72_photo_af_select', 0, 2)
    props[0] = 0
    write(0xb181d3a4, 4)
    cpu.mem_write(0xb181da91, b'\x02')
    send(0)
    assert current() == 7 and hud() == 0x202
    send()
    assert current() == 2 and hud() == 0
    write(0xb181d3a4, 1)
    cpu.mem_write(0xb181da91, b'\0')
    print('PASS U1/U2/U3 selection changes, EVF hold and release')
    busy = True
    count = len(writes)
    send(0)
    assert current() == 2 and len(writes) == count
    send()
    assert current() == 2 and len(writes) == count
    busy = False
    call(photo_update)
    assert current() == 2 and len(writes) == count
    send(0)
    busy = True
    send()
    assert current() == 7
    busy = False
    call(photo_update)
    assert current() == 2
    send(0)
    blocked.add(0x44)
    send()
    assert current() == 7
    blocked.clear()
    call(photo_update)
    assert current() == 2
    send(0)
    cpu.mem_write(MENU, b'\1')
    send()
    cpu.mem_write(MENU, b'\0')
    call(photo_update)
    assert current() == 2
    send(0)
    assert call('z72_photo_af_select', 0, 8)
    send()
    assert current() == 8
    # Explicitly choosing exactly the temporary area is also a user edit.
    send(0)
    assert call('z72_photo_af_select', 0, 7)
    send()
    assert current() == 7
    assert call('z72_photo_af_select', 0, 8)
    assert call('af_shortcut_save', 0, 1)
    send(0)
    send()
    assert current() == 8
    props[0x56b] = 1
    blocked.add(0x45)
    send(0)
    send()
    assert current() == 8
    blocked.clear()
    send(0)
    assert current() == 1
    send()
    assert current() == 8
    print('PASS overlapping buttons, busy GUI, menu exit, manual override and native AF restrictions')

    assert call('af_shortcut_save', 0, 6)
    props[0x58a] = 2
    before = state()
    denied.add(0x58a)
    send(0)
    send()
    assert state() == before
    denied.clear()
    send(0)
    denied.add(0x56c)
    send()
    denied.clear()
    call(photo_update)
    assert state() == before
    assert call('af_shortcut_save', 1, 0) and call('af_cycle_save', 1, (1 << 1) | (1 << 7))
    send(1)
    send(1)
    send()
    assert current() == 2
    send(1)
    send()
    assert current() == 8
    assert call('af_shortcut_save', 2, 0) and call('af_subject_cycle_save', 2, 6)
    send(2)
    send()
    assert current() == 9
    send(2)
    send()
    assert current() == 10
    assert call('z72_photo_af_select', 0, 8)
    send(0)
    switch(1)
    movie = state()
    call(photo_update)
    send()
    assert state() == movie
    switch(0)
    call(photo_update)
    assert current() == 8
    print('PASS partial write rollback, restore retry, permanent cycle, independent photo/movie properties')

    assert call('af_shortcut_save', 0, 11)
    send(0)
    assert current() == 11
    switch(1)
    call(photo_update)
    call(read(symbol('z72_custom_wide_af')+52))  # Suspend photo C1 in the other bank.
    send()
    switch(0)
    call(photo_update)
    assert current() == 8
    send(0)
    cpu.mem_write(PACKET, bytes(96))
    held.clear()
    call(read(symbol('z72_af_area_shortcut')+20), PACKET)  # Only raw input sees the release.
    call(photo_update)
    assert current() == 8
    assert call('z72_photo_af_select', 0, 1)
    assert call('af_shortcut_save', 0, 6)
    send(0)
    props[0x56b] = 2  # The original Pinpoint is no longer legal.
    send()
    assert current() == 6 and props[0x56b] == 2
    send(1)
    send()
    assert current() == 8
    print('PASS suspended C1, raw-only release, and focus change invalidating Pinpoint')

    switch(1)
    call(movie_update)
    assert not call('g2_save', 4, 0x1000)
    movie_buttons = [key for key in range(len(KEYS)) if key != 4]
    g2_pairs = 0
    for mode in (1, 2, 4):
        props[0xc29] = mode
        for index, source in enumerate(shared + ([] if mode == 1 else [13])):
            button = movie_buttons[index % len(movie_buttons)]
            assert call('z72_photo_af_select', 1, source)
            for row in range(10):
                assert call('g2_save', button, 0x1000+row)
                before = state(), len(saves)
                send(button)
                assert props[0xc2a] == (1, 3, 4, 4, 4, 6, 6, 6, 4, 4)[row]
                assert state()[0] == (11+row-8 if row >= 8 else 0)
                if 2 <= row < 8:
                    assert props[0xc3b if row < 5 else 0xc3c] == (row-2) % 3
                send()
                assert (state(), len(saves)) == before
                g2_pairs += 1
    assert call('z72_photo_af_select', 1, 2)
    assert call('g2_save', 0, 0x2300)
    send(0)
    send()
    assert state()[0] == 11
    assert call('g2_save', 0, 0x1000)
    send(0)
    assert props[0xc2a] == 1
    send()
    assert state()[0] == 11
    assert call('z72_photo_af_select', 1, 14)
    assert call('g2_save', 0, 0x1003)
    before = state(), len(saves)
    assert hud() == 0x203
    send(0)
    assert state()[0] == 0 and props[0xc3b] == 1
    assert hud() == 0x201
    send()
    assert hud() == 0x203 and (state(), len(saves)) == before
    print(f'PASS {g2_pairs} g2 pairs, 12 buttons, 10 fixed rows, reserved REC, movie C1 and permanent cycle')


if __name__ == '__main__':
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    from extensions import build_modules
    replay(*build_modules.build())
