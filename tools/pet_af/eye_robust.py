"""Fine-tune the pet eye model on eye crops from imperfect cascade head boxes.

The original eye cache centers every crop on the ground-truth head box. At
inference the crop comes from the predicted head. This tool keeps the original
examples and adds (a) crops from the actual tuned body -> head cascade and
(b) deterministic scale/shift perturbations of the annotated anchor.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import sys

import numpy as np

# Import pet eye first; cascade also handles the bird_cascade sys.path collision.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import train_eye as eye_ops
import cascade
from pet_data import features


def sample_anchor(frame, eyes, anchor):
    """Return the same 32x32 camera feature crop schema as train_eye.sample."""
    cx, cy, side = (int(v) for v in anchor)
    xs, ys = eye_ops.axis(cx, side, eye_ops.WIDTH), eye_ops.axis(cy, side, eye_ops.HEIGHT)
    crop = frame[np.ix_(ys, xs)]
    gx, gy = xs[1::2].astype(np.float32), ys[1::2].astype(np.float32)
    sigma = max(1.25, side * .04)
    target = np.stack([
        np.exp(-((gx[None, :] - eye[0]) ** 2 + (gy[:, None] - eye[1]) ** 2) / (2 * sigma * sigma))
        for eye in eyes]).astype(np.float32)
    return dict(raw=crop, target=target, grid_x=gx.astype(np.int16), grid_y=gy.astype(np.int16),
                eyes=np.asarray(eyes, np.float32), anchor=np.asarray((cx, cy, side), np.int16))


def box_anchor(box):
    x0, y0, x1, y1 = (float(v) for v in box)
    cx, cy = int(round((x0 + x1) * .5)), int(round((y0 + y1) * .5))
    side = int(np.clip(round(max(x1 - x0, y1 - y0)), 20, 240))
    return cx, cy, side


def append_variant(store, meta, sample, variant, box, source, group, name):
    for key in ('raw', 'target', 'grid_x', 'grid_y', 'eyes', 'anchor'):
        store[key].append(sample[key])
    meta['box'].append(np.asarray(box, np.float32))
    meta['variant'].append(variant)
    meta['source'].append(source)
    meta['group'].append(group)
    meta['name'].append(name)


def prepare(dataset, baseline_cache, output, body_model_path, head_model_path,
            synthetic=2, batch=256, seed=72500):
    dataset, baseline_cache, output = Path(dataset), Path(baseline_cache), Path(output)
    output.mkdir(parents=True, exist_ok=True)
    base = eye_ops.load(baseline_cache / 'train.npz')
    rows, _, _ = eye_ops.records(dataset / 'flw/CatFLW', dataset / 'flw/DogFLW')
    selected = [r for r in rows if r['split'] == 'train']
    assert [r['image'].name for r in selected] == base['name'].tolist()
    print('original train examples', len(selected), 'synthetic jitter per example', synthetic, flush=True)
    import cv2
    cv2.setNumThreads(1)
    rng = np.random.default_rng(seed)
    body = cascade.load_detector(body_model_path)
    head = cascade.load_detector(head_model_path)
    store = {key: [] for key in ('raw', 'target', 'grid_x', 'grid_y', 'eyes', 'anchor')}
    meta = {key: [] for key in ('box', 'variant', 'source', 'group', 'name')}
    # Keep every original GT-anchored training example unchanged.
    for i in range(len(selected)):
        for key in store:
            store[key].append(base[key][i])
        meta['box'].append(base['box'][i]); meta['variant'].append('original')
        meta['source'].append(base['source'][i]); meta['group'].append(base['group'][i]); meta['name'].append(base['name'][i])
    counts = {'original': len(selected), 'predicted_head': 0, 'jitter': 0}
    for first in range(0, len(selected), batch):
        chunk = selected[first:first + batch]
        frames, base_info = [], []
        for row in chunk:
            frame, box, eyes = cascade.flw_frame(row)
            frames.append(frame)
            base_info.append((box, eyes, row))
        full = np.stack([features(frame, 8) for frame in frames])
        body_box, _ = cascade.detect(body, full, device='cuda')
        rois, roi_boxes = [], []
        for frame, proposal in zip(frames, body_box):
            crop, bounds = cascade.warp_roi(frame, proposal)
            rois.append(features(crop, 8)); roi_boxes.append(bounds)
        head_box, _ = cascade.detect(head, np.stack(rois), device='cuda')
        for frame, roib, hbox, (box, eyes, row) in zip(frames, roi_boxes, head_box, base_info):
            mapped = cascade.roi_to_frame(hbox[None], roib)[0]
            cx, cy, side = box_anchor(mapped)
            pred_sample = sample_anchor(frame, eyes, (cx, cy, side))
            append_variant(store, meta, pred_sample, 'predicted_head', mapped, row['species'], row['group'], row['image'].name)
            counts['predicted_head'] += 1
            gt_cx, gt_cy, gt_side = box_anchor(box)
            for _ in range(synthetic):
                # Joint center drift + scale mismatch mimics the observed spread
                # between the head heatmap and the annotated face/ear bounds.
                new_side = int(np.clip(round(gt_side * float(np.exp(rng.normal(0, .20)))), 20, 240))
                new_cx = int(round(gt_cx + rng.normal(0, .10 * gt_side)))
                new_cy = int(round(gt_cy + rng.normal(0, .08 * gt_side)))
                j = sample_anchor(frame, eyes, (new_cx, new_cy, new_side))
                append_variant(store, meta, j, 'jitter', box, row['species'], row['group'], row['image'].name)
                counts['jitter'] += 1
        if (first // batch + 1) % 4 == 0 or first + batch >= len(selected):
            print('processed', min(first + batch, len(selected)), counts, flush=True)
    packed = {}
    for key, values in store.items():
        packed[key] = np.stack(values).astype(base[key].dtype)
    for key in ('source', 'group', 'name', 'variant'):
        packed[key] = np.asarray(meta[key])
    packed['box'] = np.stack(meta['box']).astype(np.float32)
    np.savez(output / 'train.npz', **packed)
    for split in ('calibration', 'test'):
        data = eye_ops.load(baseline_cache / f'{split}.npz')
        np.savez(output / f'{split}.npz', **data)
    report = dict(seed=seed, counts=counts, source=baseline_cache.as_posix(),
                  body_model=Path(body_model_path).as_posix(), head_model=Path(head_model_path).as_posix(),
                  note='Original GT anchors plus tuned body->head proposals and deterministic jitter; calibration/test unchanged.')
    (output / 'dataset.json').write_text(json.dumps(report, indent=2) + '\n', encoding='ascii')
    print(json.dumps(report, indent=2), flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='action', required=True)
    prep = sub.add_parser('prepare')
    prep.add_argument('dataset', type=Path)
    prep.add_argument('baseline_cache', type=Path)
    prep.add_argument('output', type=Path)
    prep.add_argument('body_model', type=Path)
    prep.add_argument('head_model', type=Path)
    prep.add_argument('--synthetic', type=int, default=2)
    prep.add_argument('--batch', type=int, default=256)
    args = parser.parse_args()
    prepare(args.dataset.resolve(), args.baseline_cache.resolve(), args.output.resolve(),
            args.body_model.resolve(), args.head_model.resolve(), args.synthetic, args.batch)
