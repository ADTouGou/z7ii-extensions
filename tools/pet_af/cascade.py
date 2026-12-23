"""Cascade-aware pet data preparation and inference: body proposal -> head ROI -> eye crop.

The deployed chain keeps one normalized 384x256 frame:
  body detector -> one zoomed/re-warped 384x256 ROI -> head detector -> eye crop.
Training the head on the same kind of ROI, and the eyes on realistic head
proposals, closes the train/inference gap of independently trained models.
"""
from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import sys

import cv2
import numpy as np
import torch

# Import the pet eye module before pet_data inserts bird_cascade at sys.path[0].
sys.path.insert(0, str(Path(__file__).resolve().parent))
import train_eye as eye_ops
from pet_data import HEIGHT, WIDTH, features, render
from model import Detector
from train import top_box


ROI_MARGIN = .08


def load_detector(path, device='cuda'):
    model = Detector(False).eval()
    model.load_state_dict(torch.load(path, map_location='cpu', weights_only=True))
    return model.to(device, memory_format=torch.channels_last)


@torch.inference_mode()
def detect(model, pixels, batch_size=256, device='cuda'):
    """Return the strongest box and logit in normalized 384x256 frame coordinates."""
    boxes, scores = [], []
    for first in range(0, len(pixels), batch_size):
        x = torch.as_tensor(np.array(pixels[first:first + batch_size]), device=device)
        prediction = model(x.float().div_(512).contiguous(memory_format=torch.channels_last))
        box, score = top_box(prediction)
        boxes.append(box.float().cpu().numpy())
        scores.append(score.float().cpu().numpy())
    if not boxes:
        return np.empty((0, 4), np.float32), np.empty((0,), np.float32)
    return np.concatenate(boxes), np.concatenate(scores)


def crop_box(box, margin=ROI_MARGIN, width=WIDTH, height=HEIGHT):
    """Expand a proposal slightly and return integer frame pixels for a safe slice."""
    x0, y0, x1, y1 = (float(v) for v in box)
    dx, dy = max(1., x1 - x0), max(1., y1 - y0)
    out = [max(0, int(np.floor(x0 - margin * dx))), max(0, int(np.floor(y0 - margin * dy))),
           min(width, int(np.ceil(x1 + margin * dx))), min(height, int(np.ceil(y1 + margin * dy)))]
    if out[2] - out[0] < 2:
        out[0], out[2] = max(0, min(width - 2, out[0])), min(width, max(2, out[0] + 2))
    if out[3] - out[1] < 2:
        out[1], out[3] = max(0, min(height - 2, out[1])), min(height, max(2, out[1] + 2))
    return np.asarray(out, np.float32)


def frame_to_roi(boxes, roi):
    sx, sy = WIDTH / (roi[2] - roi[0]), HEIGHT / (roi[3] - roi[1])
    return (np.asarray(boxes, np.float32) - np.asarray(roi, np.float32)[[0, 1, 0, 1]]) * [sx, sy, sx, sy]


def roi_to_frame(boxes, roi):
    boxes, roi = np.asarray(boxes, np.float32), np.asarray(roi, np.float32)
    if boxes.ndim == 1 and roi.ndim == 1:
        sx, sy = (roi[2] - roi[0]) / WIDTH, (roi[3] - roi[1]) / HEIGHT
        return boxes * [sx, sy, sx, sy] + roi[[0, 1, 0, 1]]
    if boxes.ndim == 2 and roi.ndim == 1:
        sx, sy = (roi[2] - roi[0]) / WIDTH, (roi[3] - roi[1]) / HEIGHT
        return boxes * [sx, sy, sx, sy] + roi[[0, 1, 0, 1]]
    if boxes.ndim != 2 or roi.ndim != 2 or len(boxes) != len(roi):
        raise ValueError(f'incompatible boxes {boxes.shape} and rois {roi.shape}')
    scale = np.column_stack(((roi[:, 2] - roi[:, 0]) / WIDTH, (roi[:, 3] - roi[:, 1]) / HEIGHT,
                             (roi[:, 2] - roi[:, 0]) / WIDTH, (roi[:, 3] - roi[:, 1]) / HEIGHT))
    return boxes * scale + roi[:, [0, 1, 0, 1]]


def warp_roi(frame, proposal):
    """Expand the body proposal and resize the cropped grayscale frame to 384x256."""
    roi = crop_box(proposal)
    x0, y0, x1, y1 = roi.astype(int)
    crop = cv2.resize(frame[y0:y1, x0:x1], (WIDTH, HEIGHT), interpolation=cv2.INTER_LINEAR)
    return crop, roi


def flw_frame(row):
    """Normalized full frame plus mapped face box and two eye centers."""
    image = eye_ops.decode_gray(row['image'])
    h, w = image.shape
    scale = min(WIDTH / w, HEIGHT / h)
    dw, dh = round(w * scale), round(h * scale)
    left, top = (WIDTH - dw) // 2, (HEIGHT - dh) // 2
    resized = cv2.resize(image, (dw, dh), interpolation=cv2.INTER_AREA)
    frame = cv2.copyMakeBorder(resized, top, HEIGHT - dh - top, left, WIDTH - dw - left,
                               cv2.BORDER_REPLICATE)
    box, eyes = eye_ops.annotation(row['label'], row['species'])
    box = box * [dw / w, dh / h, dw / w, dh / h] + [left, top, left, top]
    eyes = eyes * [dw / w, dh / h] + [left, top]
    return frame, box.astype(np.float32), eyes.astype(np.float32)


def oxford_rows(root, target='head'):
    """Same stable split as pet_data.oxford_pet, usable with render()."""
    for split, source, species, path, boxes in __import__('pet_data').oxford_pet(Path(root), target):
        yield dict(split=split, source=source, species=species, file=str(path.relative_to(root)), row=(split, source, species, path, boxes))


def coco_negatives(root, head_cache):
    """Reuse exactly the background frames selected for the original head model."""
    for split in ('train', 'val', 'test'):
        path = Path(head_cache) / f'{split}.json'
        if not path.exists():
            continue
        for meta in json.loads(path.read_bytes()):
            if meta['source'] != 'coco' or meta['species'] != 'none':
                continue
            image_path = Path(root) / meta['file']
            yield dict(split=split, source='coco', species='none', file=meta['file'],
                       row=(split, 'coco', 'none', image_path, []))


def prepare_head_cache(dataset, cache, body_model, output, workers=16, limit=None):
    """Render body-proposed ROIs and their face boxes into a Detector cache."""
    dataset, cache, output = Path(dataset), Path(cache), Path(output)
    model = load_detector(body_model)
    output.mkdir(parents=True, exist_ok=True)
    cv2.setNumThreads(1)
    rows = list(oxford_rows(dataset))
    flw, _, _ = eye_ops.records(dataset / 'flw/CatFLW', dataset / 'flw/DogFLW')
    print('source rows: oxford', len(rows), 'flw', len(flw), 'coco negatives', sum(1 for _ in coco_negatives(dataset, cache)), flush=True)
    samples = []
    # Positive faces: Oxford train/val/test and FLW train/calibration/test.
    # COCO val/test remain negatives; FLW calibration stays out of gradient training.
    for group, wanted in [('oxford_pet', {'train', 'val', 'test'}), ('flw', {'train', 'calibration', 'test'})]:
        selected = [r for r in rows if r['split'] in wanted] if group == 'oxford_pet' else [r for r in flw if r['split'] in wanted]
        if limit:
            selected = selected[:limit]
        raw = np.empty((len(selected), 5, HEIGHT // 8, WIDTH // 8), dtype=np.int16)
        meta = []

        def render_one(item):
            index, r = item
            if group == 'oxford_pet':
                frame, targets = render(r['row'])
                target = targets[0] if len(targets) else None
            else:
                frame, target, _ = flw_frame(r)
            return index, frame, target, r

        with ThreadPoolExecutor(max_workers=workers) as pool:
            for index, frame, target, r in pool.map(render_one, enumerate(selected)):
                raw[index] = features(frame, 8)
                meta.append(dict(source=group, species=r['species'], file=r['file'] if group == 'oxford_pet' else str(Path(r['image']).relative_to(dataset)),
                                 split=r['split'], frame=frame, target=target))
        boxes, scores = detect(model, raw, device='cuda')
        for i, m in enumerate(meta):
            frame, target = m.pop('frame'), m.pop('target')
            if target is None:
                continue
            roi_crop, roi = warp_roi(frame, boxes[i])
            mapped = frame_to_roi(np.asarray(target, np.float32).reshape(-1, 4), roi)
            clipped = mapped.copy()
            clipped[:, 0::2] = clipped[:, 0::2].clip(0, WIDTH)
            clipped[:, 1::2] = clipped[:, 1::2].clip(0, HEIGHT)
            before_area = (mapped[:, 2] - mapped[:, 0]) * (mapped[:, 3] - mapped[:, 1])
            after_area = (clipped[:, 2] - clipped[:, 0]) * (clipped[:, 3] - clipped[:, 1])
            if not (after_area > 0).all() or (after_area / np.maximum(before_area, 1e-6)).min() < .55:
                continue
            m.update(roi=[float(v) for v in roi], body_score=float(scores[i]), target_frame=[float(v) for v in np.asarray(target).reshape(-1, 4)[0]])
            samples.append((m['split'], features(roi_crop, 8), clipped[0], m))
        print(group, 'kept', sum(m['source'] == group for _, _, _, m in samples), 'from', len(selected), flush=True)

    negatives = list(coco_negatives(dataset, cache))
    for index, neg in enumerate(negatives):
        frame, _ = render(neg['row'])
        feat = features(frame, 8)[None]
        box, score = detect(model, feat, batch_size=1, device='cuda')
        roi_crop, roi = warp_roi(frame, box[0])
        neg['roi'] = [float(v) for v in roi]
        neg['body_score'] = float(score[0])
        samples.append((neg['split'], features(roi_crop, 8), np.zeros(4, np.float32), neg))
    print('roi samples', len(samples), flush=True)
    stats = dict(target='head-roi', dataset=dataset.as_posix(), body_model=Path(body_model).as_posix(),
                 roi_margin=ROI_MARGIN, roi_width=WIDTH, roi_height=HEIGHT, splits={}, sources={})
    for split in ('train', 'val', 'test'):
        chosen = [s for s in samples if s[0] == split]
        np.save(output / f'{split}-x.npy', np.stack([s[1] for s in chosen]).astype(np.int16))
        np.save(output / f'{split}-y.npy', np.stack([s[2] for s in chosen])[:, None].astype(np.float32))
        (output / f'{split}.json').write_text(json.dumps([s[3] for s in chosen], ensure_ascii=False, default=str), encoding='utf-8')
        stats['splits'][split] = len(chosen)
        stats['sources'][split] = {source: sum(s[3]['source'] == source for s in chosen) for source in sorted({s[3]['source'] for s in chosen})}
        print(split, stats['splits'][split], stats['sources'][split], flush=True)
    (output / 'dataset.json').write_text(json.dumps(stats, indent=2) + '\n', encoding='ascii')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='action', required=True)
    head = sub.add_parser('head-cache')
    head.add_argument('dataset', type=Path)
    head.add_argument('body_cache', type=Path)
    head.add_argument('body_model', type=Path)
    head.add_argument('output', type=Path)
    head.add_argument('--workers', type=int, default=16)
    head.add_argument('--limit', type=int)
    args = parser.parse_args()
    if args.action == 'head-cache':
        prepare_head_cache(args.dataset.resolve(), args.body_cache.resolve(), args.body_model.resolve(), args.output.resolve(), args.workers, args.limit)
