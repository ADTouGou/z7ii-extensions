"""Check the exported two-eye replay against PyTorch and, optionally, Cortex-A7."""

import argparse
import ctypes
import json
from pathlib import Path
import struct
import sys

import numpy as np
import torch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
sys.path.insert(1, str(ROOT / 'tools' / 'pet_af'))
sys.path.insert(2, str(ROOT / 'tools' / 'bird_cascade'))

from train_eye import GRID, EyeNet, load
from model import enable_qat


def expected_maps(output, cache, samples):
    raw = np.ascontiguousarray(load(cache / 'test.npz')['raw'][:samples])
    net = EyeNet()
    net.load_state_dict(torch.load(output / 'pet_eye.pt', weights_only=True, map_location='cpu'))
    enable_qat(net)
    with torch.no_grad():
        net.eval()
        maps = net((torch.from_numpy(raw).float()[:, None] - 128) / 128).numpy()
    # The quantized provider already returns grid values; the Q9 replay stores
    # them in HWC order because the module's final convolution is interleaved.
    values = np.clip(np.rint(maps * 512), -32768, 32767).astype(np.int16)
    return raw, np.ascontiguousarray(values.transpose(0, 2, 3, 1)).reshape(samples, -1)


def compare(got, expected):
    difference = got.astype(np.int32) - expected.astype(np.int32)
    got_cells = got.reshape(len(got), -1, got.shape[-1]).argmax(axis=1)
    expected_cells = expected.reshape(len(expected), -1, expected.shape[-1]).argmax(axis=1)
    return {'values': int(difference.size), 'exact_values': int((difference == 0).sum()),
            'max_abs_difference_q9': int(np.abs(difference).max()),
            'rmse_q9': float(np.sqrt(np.mean(difference.astype(np.float64) ** 2))),
            'argmax_agreement': int((got_cells == expected_cells).sum()),
            'argmax_total': int(got_cells.size)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('cache', type=Path)
    parser.add_argument('--samples', type=int, default=12)
    parser.add_argument('--arm', action='store_true', help='also run the Cortex-A7 module in Unicorn')
    args = parser.parse_args()
    output, cache = args.output.resolve(), args.cache.resolve()
    raw, expected = expected_maps(output, cache, args.samples)
    expected = expected.reshape(len(raw), GRID, GRID, 2)
    report = {'samples': len(raw), 'output': str(output)}

    library = ctypes.CDLL(str(output / 'eye_replay.dll'))
    replay = library.pet_eye_replay
    replay.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    host = np.empty((len(raw), GRID, GRID, 2), dtype=np.int16)
    for index in range(len(raw)):
        replay(raw[index].ctypes.data, host[index].ctypes.data)
    report['host_vs_qat'] = compare(host, expected)
    # PyTorch fake-quantization and the C integer kernels round folded
    # accumulators differently. At Q9 one output LSB is 1/512 logit; require
    # the maps to stay within 8 LSB and both eye argmax cells to agree.
    assert report['host_vs_qat']['max_abs_difference_q9'] <= 8, report
    assert report['host_vs_qat']['argmax_agreement'] == report['host_vs_qat']['argmax_total'], report

    if args.arm:
        from unicorn import UC_ARCH_ARM, UC_MODE_THUMB, Uc
        from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP
        from module import build

        packed, info = build(ROOT / 'tools' / 'pet_af' / 'eye_replay.c', slave=True,
                             include_dirs=(ROOT / 'extensions' / 'plugins' / 'bird_af', output))
        base, io, result, stop = 0x100000, 0x400000, 0x418000, 0x480000
        image = bytearray(packed[64:64 + info['image_bytes']])
        for offset in info['relocations']:
            value, = struct.unpack_from('<I', image, offset)
            struct.pack_into('<I', image, offset, base + value)
        cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        cpu.mem_map(base, (info['image_bytes'] + info['bss_bytes'] + 4095) & ~4095)
        cpu.mem_write(base, bytes(image))
        cpu.mem_map(io, 0x90000)
        arm = np.empty_like(host)
        for index in range(len(raw)):
            cpu.mem_write(io, raw[index].tobytes())
            for register, value in ((UC_ARM_REG_R0, io), (UC_ARM_REG_R1, result),
                                    (UC_ARM_REG_SP, stop - 16), (UC_ARM_REG_LR, stop + 1)):
                cpu.reg_write(register, value)
            cpu.emu_start(base + info['entry_offset'] + 1, stop, count=50_000_000)
            assert cpu.reg_read(UC_ARM_REG_PC) == stop, f'ARM replay did not return on frame {index}'
            arm[index] = np.frombuffer(cpu.mem_read(result, arm[index].nbytes), dtype=np.int16).reshape(GRID, GRID, 2)
        report['arm_vs_host'] = compare(arm, host)
        assert report['arm_vs_host']['exact_values'] == report['arm_vs_host']['values'], report

    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
