# SPDX-License-Identifier: MIT
"""Run with Unicorn 2, the module toolchain and a local C 1.70 firmware file.

python -B extensions/tests/portrait_i_menu.py Z7_2_0170.bin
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

MODULE, STOP = 0x20000000, 0x30010000
APP, ROOTS, MENU, STATE = 0xb1821b18, 0xb202f728, 0xb1821a08, 0xb1821964
OUTPUT, MODE, TARGET = 0xb181d3a4, 0xb25519b8, 0xb1808bec
MESSAGE, RECT, TOUCH = 0xb3000000, 0xb3000040, 0xb3000080
LANDSCAPE, LEFT, RIGHT, INVERTED = 4, 1, 2, 3


def replay(firmware, packed, info, *, movie):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A15)
    for address, size in [(BASE, (len(firmware)+4095) & ~4095), (MODULE, 12 << 20),
                          (0xb1800000, 32 << 20), (0x30000000, 0x20000)]:
        cpu.mem_map(address, size)
    cpu.mem_write(BASE, firmware)
    src, dst, size = struct.unpack_from('<III', firmware, 0xc018)
    cpu.mem_write(dst, firmware[src-BASE:src-BASE+size])
    cpu.mem_write(MODULE, packed[64:64+info['image_bytes']])

    def read(address, size=4):
        return int.from_bytes(cpu.mem_read(address, size), 'little')

    def write(address, value, size=4):
        cpu.mem_write(address, value.to_bytes(size, 'little'))

    def symbol(name):
        return MODULE + info['symbols'][name] if isinstance(name, str) else name

    def call(name, arg=0):
        cpu.reg_write(UC_ARM_REG_R0, arg)
        cpu.reg_write(UC_ARM_REG_SP, STOP-16)
        cpu.reg_write(UC_ARM_REG_LR, STOP+1)
        cpu.emu_start(symbol(name) | 1, STOP, count=100000)
        assert cpu.reg_read(UC_ARM_REG_PC) == STOP
        return cpu.reg_read(UC_ARM_REG_R0)

    for offset in info['relocations']:
        write(MODULE+offset, MODULE+read(MODULE+offset))

    wakes, clears, paints, taps, rebuilds = [], [], [], [], []
    movie_events, directions = [], []
    stock_nav = read(0x123be178) & ~1
    now, busy, blocked, enabled = 1000, 0, 0, 1
    frame_callback = None

    def service(cpu, address, size, _):
        nonlocal frame_callback
        arg = cpu.reg_read(UC_ARM_REG_R0)
        result = 0
        if address == symbol('og_i_event') & ~1:
            assert movie and arg == 2
            movie_events.append(read(STATE, 2))
            return  # Run the registered movie handler around the native event.
        if address == stock_nav:
            directions.append(arg)
        elif address == symbol('cloud_i_notify') & ~1:
            assert not movie
        elif address == 0x104bd99e:
            assert arg == 0x1b
        elif address == 0x10634088:
            assert cpu.reg_read(UC_ARM_REG_R1) == 0x80
            wakes.append(now)
        elif address == 0x1062e59c:
            result = now
        elif address == 0x106355a0:
            result = busy
        elif address == 0x1061dd6c:
            assert arg == 0x2c
            result = blocked
        elif address == symbol('rotation_enabled') & ~1:
            result = enabled
        elif address == symbol('z72_photo_af_count') & ~1:
            result = 11  # Include the registered photo AF event handler.
        elif address == symbol('z72_inline_call_install') & ~1:
            # Use the actual live frame hook. Menu scrolling also has a
            # file-local frame_ready symbol in the linked module.
            assert read(arg) == 0x103e1dea
            frame_callback = cpu.reg_read(UC_ARM_REG_R1)
            result = 1
        elif address == symbol('z72_photo_af_i_prepare') & ~1:
            result = 1
        elif address == 0x105c0a18 and read(STATE+0x20):
            # The native event-2 controller calls its own update. Supply
            # its first synchronous graphics request instead of hardware.
            assert read(STATE+0x24) == 1
            rebuilds.append(read(STATE, 2))
            cpu.reg_write(UC_ARM_REG_R0, MESSAGE)
            cpu.reg_write(UC_ARM_REG_PC, symbol('portrait_draw'))
            return
        elif address == 0x105a95f2:
            clears.append(struct.unpack('<4I', cpu.mem_read(arg, 16)))
        elif address == 0x1054ba98:
            paints.append(struct.unpack('<4I', cpu.mem_read(read(arg+20), 16)))
        elif address == 0x1053d634:
            taps.append(struct.unpack('<hh', cpu.mem_read(arg+0x12, 4)))
        cpu.reg_write(UC_ARM_REG_R0, result)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    # Stub sibling features, the event queue, widget allocation and rasterization.
    for name in [stock_nav, 'og_i_event', 'cloud_i_notify', 'mf_observe_frame',
                 'waveform_observe_frame', 'screenshots_frame',
                 'rotation_enabled', 'z72_inline_call_install', 'z72_photo_af_count',
                 'z72_photo_af_i_prepare', 0x104d756e, 0x104bd99e, 0x10634030,
                 0x10634088, 0x1062e59c, 0x106355a0, 0x1061dd6c, 0x10631500, 0x104a9824,
                 0x105c13cc, 0x105c0a18, 0x105c180e, 0x106355ea, 0x105c111c, 0x10613a3c,
                 0x1060d03e, 0x1052833c, 0x105c07a2, 0x105c0d68, 0x1055257e, 0x1058b30a,
                 0x105c1bda, 0x105218ba, 0x105a95f2, 0x1054ba98, 0x105a8b16, 0x1053d634,
                 0x1060263a, 0x1063c7d4]:
        address = symbol(name) & ~1
        cpu.hook_add(UC_HOOK_CODE, service, None, address, address)

    write(ROOTS, 0xb1821b1c)
    write(ROOTS+12, MENU)
    write(ROOTS+16, MENU)
    write(MENU, 0x1053cf67)
    assert call('portrait_input_ready') and call('z72_i_menu_prepare')
    call('portrait_input_install')
    call('z72_i_menu_publish')
    root = 0x3100 if movie else 0
    write(MODE, int(movie))
    write(APP, 3, 1)
    write(STATE, root)
    write(STATE+4, 0xb3001000)
    write(OUTPUT, 1)
    write(0xb181b484, 1)
    write(0xb180854c, 0, 1)
    write(TARGET, 2, 1)
    write(0xb1807f08, 1)  # Select the firmware's byte-valued orientation source.
    sensor = 0xb1cf7a08
    write(sensor, 0, 1)
    cpu.mem_write(MESSAGE, struct.pack('<7I', 0, 0, 0, 0x105a8b17, 0x42010013, RECT, 0))
    backdrop = struct.pack('<4I', 0, 54, 720, 146)
    cpu.mem_write(RECT, backdrop)
    assert not call('portrait_draw', MESSAGE)  # Stock 6x2 grid.
    call(read(MENU+12))
    assert frame_callback
    assert call('menu_orientation') == LANDSCAPE

    def turn(orientation):
        nonlocal now
        now += 200
        write(sensor, orientation % 4, 1)
        scene = read(STATE, 2)
        previous = call('menu_orientation')
        count = len(wakes)
        call(frame_callback)
        call(frame_callback)
        assert len(wakes) == count+1 and call('menu_orientation') == previous
        count = len(rebuilds)
        call(0x104e63be)  # GuiMnu dispatch to the active app's update slot.
        assert len(rebuilds) == count+1 and call('menu_orientation') == orientation
        assert rebuilds[-1] == read(STATE, 2) == scene
        assert clears.pop() == (0, 0, 720, 480)
        now += 200
        call(frame_callback)
        call(0x104e63be)
        assert wakes[-1] == now-200 and len(rebuilds) == count+1

    if movie:
        # A simultaneous frame-size refresh wins this GUI pass. The next
        # frame must still deliver the pending turn without a second refresh.
        write(sensor, LEFT, 1)
        call(frame_callback)
        call('z72_movie_i_refresh_root')
        assert wakes == [now, now]
        call(0x104e63be)
        assert rebuilds == [root] and not clears and call('menu_orientation') == LANDSCAPE

    for direction in (LEFT, RIGHT):
        turn(direction)
        assert paints.pop() == (61 if direction == LEFT else 440, 0, 219, 480)
        # Paint all twelve tiles and tap the centre of each resulting rectangle.
        write(TOUCH+9, 1, 1)
        for cell in range(12):
            cpu.mem_write(RECT, struct.pack('<4I', 120*(cell % 6)+4, 131-73*(cell // 6), 112, 65))
            assert call('portrait_draw', MESSAGE)
            left, bottom, width, height = paints.pop()
            row, col = divmod(cell, 4)
            expected = (211-73*row, 364-120*col) if direction == LEFT else (444+73*row, 4+120*col)
            assert (left, bottom) == expected and (width, height) == (65, 112)
            x, y = left+32, 480-bottom-56
            if direction == RIGHT:
                y -= 1
            cpu.mem_write(TOUCH+0x12, struct.pack('<hh', round(x*1024/720), round(y*682/480)))
            call(read(0xb181da00), TOUCH)
            tx, ty = taps.pop()
            assert (round(tx*720/1024), round(ty*480/682)) == (60+120*(cell % 6), 316+73*(cell // 6))
        cpu.mem_write(RECT, backdrop)
        write(0xb203250c, 12)
        write(0xb1824568, 3)
        call(read(0xb18241e4), 1 if direction == LEFT else 0)
        assert read(0xb2032510) == 4  # Right wraps to the next portrait row.

    turn(INVERTED)
    assert paints.pop() == (0, 280, 720, 146)
    turn(LANDSCAPE)
    assert not paints and not clears
    write(APP, 4, 1)
    write(STATE, root | 2, 2)
    turn(LEFT)  # Command dial
    assert paints.pop() == (61, 0, 219, 480)
    if movie:
        write(STATE, 0x3301, 2)  # Frame size/frame rate
        write(0xb20327b4, 0x3f, 1)
        write(0xb1824270+0x70, 0xb2bc6e3c)
    else:
        write(STATE, 0x1601, 2)  # AF-area mode
    # Rotate a settings tile, then send its centre and all four directions
    # through the installed touch and navigation callbacks.
    cpu.mem_write(RECT, struct.pack('<4I', 120, 360, 120, 60))
    turn(RIGHT)
    assert paints.pop() == (295, 80, 60, 80)
    cpu.mem_write(TOUCH+0x12, struct.pack('<hh', round(325*1024/720), round(359*682/480)))
    call(read(0xb181da00), TOUCH)
    tx, ty = taps.pop()
    assert (round(tx*720/1024), round(ty*480/682)) == (181, 90)
    for key in range(4):
        call(read(0xb18241e4), key)
    assert directions == [2, 3, 1, 0]
    if not movie:
        assert call('z72_photo_i_setting_direction', 0) == 2
    cpu.mem_write(RECT, backdrop)
    write(STATE, root, 2)
    write(sensor, 1, 1)
    count = len(rebuilds)
    for address, value in [(OUTPUT, 4), (MODE, 2), (0xb181dabc, 1), (0xb1828174, 1),
                           (STATE+0x30, 1), (STATE+4, 0), (sensor, 4), (APP, 0)]:
        old = read(address)
        write(address, value)
        call(frame_callback)
        call(read(MENU+0x1c))
        assert len(rebuilds) == count and wakes[-1] != now
        write(address, old)
    for busy, blocked, enabled in [(1, 0, 1), (0, 1, 1), (0, 0, 0)]:
        call(0x104e63be)
        assert len(rebuilds) == count and not clears
    busy, blocked, enabled = 0, 0, 1
    # The user turns back before the GUI receives the notification.
    call(frame_callback)
    assert wakes[-1] == now
    write(sensor, RIGHT, 1)
    call(0x104e63be)
    assert len(rebuilds) == count and not clears
    write(sensor, LEFT, 1)
    # A rebuild that never reaches the LCD must not change input mapping.
    write(TARGET, 1, 1)
    call(0x104e63be)
    write(TARGET, 2, 1)
    assert len(rebuilds) == count+1 and not clears
    assert call('portrait_draw', MESSAGE) and call('menu_orientation') == RIGHT
    assert paints.pop() == (440, 0, 219, 480)
    # The native EVF pass and early LCD switch retain the previous layout.
    write(OUTPUT, 4)
    write(0xb181b484, 4)
    write(0xb181da91, 2, 1)
    write(0xb180854c, 1, 1)
    assert not call('portrait_draw', MESSAGE)
    write(OUTPUT, 1)
    call(0x104e63be)
    assert call('menu_orientation') == RIGHT and not clears
    write(0xb181b484, 1)
    write(0xb181da91, 0, 1)
    write(0xb180854c, 0, 1)
    turn(LEFT)
    # Reopen during an indeterminate reading with portrait live info.
    call('reset_menu_layout')
    call('z72_lcd_publish_orientation', RIGHT)
    write(sensor, 4, 1)
    assert call('portrait_draw', MESSAGE) and call('menu_orientation') == RIGHT
    if movie:
        assert movie_events == rebuilds
    print('PASS', 'movie' if movie else 'photo',
          'i-menu rotation, LCD redraw, touch, navigation, dial, picker and display guards')


if __name__ == '__main__':
    firmware = extract_master(Path(sys.argv[1]).read_bytes())
    module, info = build_modules.build()
    for movie in (True, False):
        replay(firmware, module, info, movie=movie)
