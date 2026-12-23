"""Train a tiny two-eye heatmap for cat and dog face crops and export Q9 weights."""

import argparse
import hashlib
import json
from pathlib import Path
import sys

import cv2
import numpy as np
import torch
from torch import nn
from torch.nn import functional as F

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'bird_cascade'))
from export import export
from model import block, conv, enable_qat, quantized_conv


ROOT = Path(__file__).resolve().parents[2]
GRID = 16
SIZE = 2 * GRID
WIDTH, HEIGHT = 384, 256
SEED = 72460
CHANNELS = 24
BLOCKS = 6
# FLW orders each eye's corners, top point, inner corner, and bottom point.
CAT_EYES = ((4, 5, 6, 7, 36, 37, 38), (8, 9, 10, 11, 39, 40, 41))
DOG_EYES = ((16, 18, 20, 22), (17, 19, 21, 23))


class EyeNet(nn.Module):
    def __init__(self):
        super().__init__()
        self.layers = nn.Sequential(conv(4, CHANNELS), *(block(CHANNELS, CHANNELS) for _ in range(BLOCKS)))
        self.points = nn.Conv2d(CHANNELS, 2, 1)
        self.qat = False
        nn.init.constant_(self.points.bias, -3.)

    def forward(self, pixels):
        output = self.layers(F.pixel_unshuffle(pixels, 2))
        return quantized_conv(output, self.points) if self.qat else self.points(output)


def annotation(path, species):
    data = json.loads(Path(path).read_text(encoding='utf-8'))
    expected = 48 if species == 'catflw' else 46
    raw = data.get('labels', data.get('landmarks'))
    if not isinstance(raw, list) or len(raw) != expected or any(not isinstance(point, list) or len(point) != 2 for point in raw):
        raise ValueError(f'{path}: expected {expected} two-dimensional landmarks')
    # DogFLW has a few empty strings for occluded points. Only the selected
    # eye groups must be present; an empty vertex elsewhere is irrelevant.
    points = np.full((expected, 2), np.nan, dtype=np.float32)
    for index, point in enumerate(raw):
        try:
            points[index] = [float(point[0]), float(point[1])]
        except (TypeError, ValueError):
            pass
    if points.shape != (expected, 2):
        raise ValueError(f'{path}: expected {expected} landmarks, found {points.shape}')
    indices = CAT_EYES if species == 'catflw' else DOG_EYES
    selected = points[list(indices[0] + indices[1])]
    if not np.isfinite(selected).all():
        raise ValueError(f'{path}: an eye landmark is missing')
    try:
        box = np.asarray([float(v) for v in data['bounding_boxes']], dtype=np.float32)
    except (TypeError, ValueError):
        box = np.empty(0, dtype=np.float32)
    if box.shape != (4,) or not np.isfinite(box).all() or box[2] <= box[0] or box[3] <= box[1]:
        raise ValueError(f'{path}: invalid bounding box {data.get("bounding_boxes")!r}')
    eyes = np.stack([points[list(group)].mean(axis=0) for group in indices])
    relative = (eyes - box[:2]) / (box[2:] - box[:2])
    if not ((relative > .05) & (relative < .95)).all():
        # DogFLW train contains a small set of stale boxes that do not match
        # the image or its landmarks. They cannot define a valid face crop.
        raise ValueError(f'{path}: eye centers are outside the annotated box: {relative.tolist()}')
    return box, eyes


def records(cat_root, dog_root, seed=SEED):
    """Group-disjoint cat holdout and the official dog train/test partitions."""
    cat_root, dog_root = Path(cat_root), Path(dog_root)
    rows = []
    skipped = {'catflw': 0, 'dogflw_train': 0, 'dogflw_test': 0}
    cat_images = sorted((cat_root / 'images').glob('*.png'))
    by_group = {}
    for image in cat_images:
        group = image.stem.rsplit('_', 1)[0]
        by_group.setdefault(group, []).append(image)
    ranked = sorted(by_group, key=lambda group: hashlib.sha256(f'{seed}:{group}'.encode()).hexdigest())
    train_end = round(len(ranked) * .70)
    calib_end = round(len(ranked) * .85)
    cat_assignment = {}
    for index, group in enumerate(ranked):
        cat_assignment[group] = 'train' if index < train_end else 'calibration' if index < calib_end else 'test'
    for image in cat_images:
        row = dict(species='catflw', split=cat_assignment[image.stem.rsplit('_', 1)[0]],
                   group=image.stem.rsplit('_', 1)[0], image=image,
                   label=cat_root / 'labels' / (image.stem + '.json'))
        try:
            annotation(row['label'], row['species'])
        except (OSError, ValueError, KeyError):
            skipped['catflw'] += 1
            continue
        rows.append(row)
    dog_test = sorted((dog_root / 'test' / 'images').glob('*.png'))
    for image in sorted((dog_root / 'train' / 'images').glob('*.png')):
        row = dict(species='dogflw', split='train', group=image.stem.split('_')[0], image=image,
                   label=dog_root / 'train' / 'labels' / (image.stem + '.json'))
        try:
            annotation(row['label'], row['species'])
        except (OSError, ValueError, KeyError):
            skipped['dogflw_train'] += 1
            continue
        rows.append(row)
    test_index = 0
    for image in dog_test:
        row = dict(species='dogflw', split=('calibration', 'test')[test_index % 2],
                   group=image.stem.split('_')[0], image=image,
                   label=dog_root / 'test' / 'labels' / (image.stem + '.json'))
        try:
            annotation(row['label'], row['species'])
        except (OSError, ValueError, KeyError):
            skipped['dogflw_test'] += 1
            continue
        test_index += 1
        rows.append(row)
    return rows, len(ranked), skipped


def axis(center, side, extent):
    left = int(np.clip(center - side // 2, 0, extent - side))
    return left + ((2 * np.arange(SIZE) + 1) * side >> 6)


def decode_gray(path):
    image = cv2.imdecode(np.fromfile(path, dtype=np.uint8), cv2.IMREAD_GRAYSCALE)
    if image is None:
        raise ValueError(f'cannot decode {path}')
    return image


def sample(row):
    image = decode_gray(row['image'])
    h, w = image.shape
    scale = min(WIDTH / w, HEIGHT / h)
    dw, dh = round(w * scale), round(h * scale)
    left, top = (WIDTH - dw) // 2, (HEIGHT - dh) // 2
    resized = cv2.resize(image, (dw, dh), interpolation=cv2.INTER_AREA)
    frame = cv2.copyMakeBorder(resized, top, HEIGHT - dh - top, left, WIDTH - dw - left,
                               cv2.BORDER_REPLICATE)
    box, eyes = annotation(row['label'], row['species'])
    box = box * [dw / w, dh / h, dw / w, dh / h] + [left, top, left, top]
    eyes = eyes * [dw / w, dh / h] + [left, top]
    cx = int(round(float(box[0] + box[2]) * .5))
    cy = int(round(float(box[1] + box[3]) * .5))
    side = int(np.clip(round(float(max(box[2] - box[0], box[3] - box[1]))), 20, 240))
    xs, ys = axis(cx, side, WIDTH), axis(cy, side, HEIGHT)
    crop = frame[np.ix_(ys, xs)]
    gx, gy = xs[1::2].astype(np.float32), ys[1::2].astype(np.float32)
    sigma = max(1.25, side * .04)
    target = np.stack([
        np.exp(-((gx[None, :] - eye[0]) ** 2 + (gy[:, None] - eye[1]) ** 2) / (2 * sigma * sigma))
        for eye in eyes]).astype(np.float32)
    return crop, target, gx, gy, eyes, (cx, cy, side), box


def prepare(cat_root, dog_root, output, limit=None):
    rows, cat_groups, skipped = records(cat_root, dog_root)
    output.mkdir(parents=True, exist_ok=True)
    cv2.setNumThreads(1)
    stats = {'cat_groups': cat_groups, 'seed': SEED, 'splits': {}, 'sources': {}, 'excluded_invalid_annotations': skipped}
    for split in ('train', 'calibration', 'test'):
        chosen = [row for row in rows if row['split'] == split]
        if limit:
            chosen = chosen[:limit]
        arrays = []
        for index, row in enumerate(chosen):
            try:
                crop, target, gx, gy, eyes, anchor, box = sample(row)
            except Exception as error:
                raise RuntimeError(f'{row["species"]} {row["image"]}: {error}') from error
            arrays.append((crop, target, gx, gy, eyes, anchor, box, row['species'], row['group'], row['image'].name))
            if (index + 1) % 500 == 0:
                print(split, index + 1, len(chosen), flush=True)
        names = ('raw', 'target', 'grid_x', 'grid_y', 'eyes', 'anchor', 'box', 'source', 'group', 'name')
        packed = dict(zip(names, zip(*arrays, strict=True)))
        np.savez(output / f'{split}.npz', raw=np.stack(packed['raw']),
                 target=np.stack(packed['target']).astype(np.float32),
                 grid_x=np.stack(packed['grid_x']).astype(np.int16),
                 grid_y=np.stack(packed['grid_y']).astype(np.int16),
                 eyes=np.stack(packed['eyes']).astype(np.float32),
                 anchor=np.asarray(packed['anchor'], dtype=np.int16),
                 box=np.stack(packed['box']).astype(np.float32),
                 source=np.asarray(packed['source']), group=np.asarray(packed['group']),
                 name=np.asarray(packed['name']))
        stats['splits'][split] = len(chosen)
        stats['sources'][split] = {source: sum(row['species'] == source for row in chosen)
                                   for source in sorted({row['species'] for row in chosen})}
        print(split, len(chosen), stats['sources'][split], flush=True)
    (output / 'dataset.json').write_text(json.dumps(stats, indent=2) + '\n', encoding='ascii')


def load(path):
    with np.load(path) as rows:
        return {key: rows[key] for key in rows.files}


def logits(net, raw, device, batch=128):
    chunks = []
    with torch.no_grad():
        net.eval()
        for first in range(0, len(raw), batch):
            x = (torch.from_numpy(raw[first:first + batch]).to(device).float() - 128) / 128
            chunks.append(net(x[:, None]).cpu())
    return torch.cat(chunks).numpy()


def predictions(data, maps):
    n = len(maps)
    indices = maps.reshape(n, 2, -1).argmax(axis=2)
    row, col = np.divmod(indices, GRID)
    batch = np.arange(n)[:, None]
    points = np.stack((data['grid_x'][batch, col], data['grid_y'][batch, row]), axis=-1).astype(np.float32)
    scores = np.take_along_axis(maps.reshape(n, 2, -1), indices[..., None], axis=2)[..., 0]
    return points, scores


def summary(errors):
    return {'eyes': int(errors.size), 'mean_error_px': float(errors.mean()),
            'median_error_px': float(np.median(errors)), 'p90_error_px': float(np.quantile(errors, .9)),
            'p95_error_px': float(np.quantile(errors, .95)),
            'within_2px_pct': float(100 * (errors <= 2).mean()),
            'within_3px_pct': float(100 * (errors <= 3).mean()),
            'within_5px_pct': float(100 * (errors <= 5).mean())}


def measure(data, points):
    truth = data['eyes']
    error = np.linalg.norm(points - truth, axis=-1)
    center = data['anchor'][:, None, :2].astype(np.float32)
    baseline = np.linalg.norm(center - truth, axis=-1)
    result = {'all': summary(error)}
    status = {}
    for source in sorted(set(data['source'].tolist())):
        mask = data['source'] == source
        result[source] = summary(error[mask])
        status[source] = {'baseline_anchor_center': summary(baseline[mask]),
                          'mean_error_reduction_pct': float(100 * (1 - error[mask].mean() / baseline[mask].mean())),
                          'frames_anchor_center_is_closer': int((baseline[mask] < error[mask]).sum()),
                          'frames_both_eyes_within_5px': int(((error[mask] <= 5).all(axis=1)).sum()),
                          'frames': int(mask.sum())}
    result['baseline_comparison'] = status
    return result


def fit(output, epochs, qat_epochs, initial=None, batch_size=128, threads=1, pause_ms=0, gpu_memory_fraction=None):
    torch.manual_seed(SEED)
    torch.set_num_threads(threads)
    device = torch.device('cuda' if torch.cuda.is_available() else 'cpu')
    if device.type == 'cuda' and gpu_memory_fraction is not None:
        torch.cuda.set_per_process_memory_fraction(gpu_memory_fraction, device.index or 0)
    net = EyeNet().to(device)
    if initial is not None:
        net.load_state_dict(torch.load(initial, weights_only=True, map_location=device))
    train, calibration = load(output / 'train.npz'), load(output / 'calibration.npz')
    raw = torch.from_numpy(train['raw']).to(device)
    target = torch.from_numpy(train['target']).to(device)
    optimizer = torch.optim.AdamW(net.parameters(), lr=.004)
    scheduler = torch.optim.lr_scheduler.CosineAnnealingLR(optimizer, max(1, epochs))
    best = (float('inf'), -1, None)
    history = []
    for epoch in range(epochs + qat_epochs):
        quantized = epoch >= epochs
        if quantized and epoch == epochs:
            # Select the exported checkpoint in the QAT phase only. Starting
            # QAT from the best float weights avoids retaining a float
            # checkpoint that was never fine-tuned for the exported network.
            net.load_state_dict(torch.load(output / 'pet_eye.pt', weights_only=True, map_location=device))
            torch.save({key: value.detach().cpu().contiguous() for key, value in net.state_dict().items()},
                       output / 'pet_eye_float.pt')
            enable_qat(net)
            optimizer = torch.optim.AdamW(net.parameters(), lr=.0006)
            scheduler = torch.optim.lr_scheduler.CosineAnnealingLR(optimizer, max(1, qat_epochs))
            best = (float('inf'), -1, None)
        net.train(not quantized)
        losses = []
        order = torch.randperm(len(raw), device=device)
        for idx in order.split(batch_size):
            x = (raw[idx].float()[:, None] - 128) / 128
            y = target[idx]
            if torch.rand(1).item() < .5:
                x = torch.flip(x, (-1,))
                y = torch.flip(y, (-1,)).flip(1)
            x = x * torch.empty(len(idx), 1, 1, 1, device=device).uniform_(.7, 1.3)
            x += torch.empty(len(idx), 1, 1, 1, device=device).uniform_(-.2, .2)
            if quantized:
                x = (x * 128).round().clamp(-128, 127) / 128
            pred = net(x.clamp(-1, 1))
            loss = F.binary_cross_entropy_with_logits(pred, y, weight=1 + 14 * y)
            optimizer.zero_grad(set_to_none=True)
            loss.backward()
            optimizer.step()
            losses.append(float(loss.detach()))
            if pause_ms:
                if device.type == 'cuda':
                    torch.cuda.synchronize(device)
                import time
                time.sleep(pause_ms / 1000)
        scheduler.step()
        maps = logits(net, calibration['raw'], device)
        points, _ = predictions(calibration, maps)
        score = measure(calibration, points)
        mean = score['all']['mean_error_px']
        record = {'epoch': epoch + 1, 'phase': 'qat' if quantized else 'float',
                  'loss': float(np.mean(losses)), 'calibration_mean_error_px': mean,
                  'calibration_median_error_px': score['all']['median_error_px']}
        history.append(record)
        print(record, flush=True)
        if mean < best[0]:
            best = (mean, epoch + 1, record)
            torch.save({key: value.detach().cpu().contiguous() for key, value in net.state_dict().items()},
                       output / 'pet_eye.pt')
    (output / 'training.json').write_text(json.dumps(history, indent=2) + '\n', encoding='ascii')
    net.load_state_dict(torch.load(output / 'pet_eye.pt', weights_only=True, map_location=device))
    if not net.qat:
        enable_qat(net)
    net.cpu().eval()
    payload = bytearray()
    with (output / 'pet_eye_weights.h').open('w', encoding='ascii', newline='\n') as stream:
        stream.write('/* SPDX-License-Identifier: MIT */\n/* Generated by tools/pet_af/train_eye.py. */\n')
        stream.write('#ifndef Z72_PET_EYE_WEIGHTS_H\n#define Z72_PET_EYE_WEIGHTS_H\n')
        info = export(net, stream, 'body', payload, prefix='pet_eye', positions=[GRID * GRID] * (2 * BLOCKS + 2))
        stream.write('#endif\n')
    (output / 'pet_eye-q16.bin').write_bytes(payload)
    info.update(eyes=['left_image_eye', 'right_image_eye'], input_width=SIZE, input_height=SIZE,
                output_width=GRID, output_height=GRID, channels=2, payload_bytes=len(payload),
                payload_sha256=hashlib.sha256(payload).hexdigest(), best_epoch=best[1],
                seed=SEED, calibration_only_checkpoint_selection=True, feature_channels=CHANNELS, blocks=BLOCKS)
    (output / 'network.json').write_text(json.dumps(info, indent=2) + '\n', encoding='ascii')
    def evaluate(split):
        data = load(output / f'{split}.npz')
        pts, scores = predictions(data, logits(net, data['raw'], device='cpu'))
        result = measure(data, pts)
        result['confidence_logit_q9'] = {'per_eye_p10': np.quantile(scores, .1, axis=0).tolist(),
                                         'per_eye_median': np.median(scores, axis=0).tolist()}
        return result
    report = {'checkpoint': best[2], 'calibration': evaluate('calibration'), 'test': evaluate('test'),
              'error_units': 'pixels in the normalized 384x256 grayscale camera frame',
              'selection_metric': 'mean calibration eye-center error (QAT exported network)',
              'output_selection': 'argmax cell center of each eye heatmap, no confidence gate'}
    (output / 'metrics.json').write_text(json.dumps(report, indent=2) + '\n', encoding='ascii')
    print(json.dumps({'checkpoint': best[2], 'calibration_all': report['calibration']['all'],
                      'test_all': report['test']['all']}, indent=2), flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='action', required=True)
    prep = sub.add_parser('prepare')
    prep.add_argument('cat_root', type=Path)
    prep.add_argument('dog_root', type=Path)
    prep.add_argument('output', type=Path)
    prep.add_argument('--limit', type=int, help='Optional per-split cap for smoke tests')
    training = sub.add_parser('fit')
    training.add_argument('output', type=Path)
    training.add_argument('--epochs', type=int, default=24)
    training.add_argument('--qat-epochs', type=int, default=4)
    training.add_argument('--initial', type=Path)
    training.add_argument('--batch-size', type=int, default=128)
    training.add_argument('--threads', type=int, default=1)
    training.add_argument('--pause-ms', type=int, default=0)
    training.add_argument('--gpu-memory-fraction', type=float)
    args = parser.parse_args()
    if args.action == 'prepare':
        prepare(args.cat_root.resolve(), args.dog_root.resolve(), args.output.resolve(), args.limit)
    else:
        fit(args.output.resolve(), args.epochs, args.qat_epochs, args.initial, args.batch_size,
            args.threads, args.pause_ms, args.gpu_memory_fraction)
