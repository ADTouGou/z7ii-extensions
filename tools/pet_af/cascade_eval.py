"""Evaluate the pet cascade on FLW calibration/test with sealed labels untouched.

Compares the previous full-frame chain with the retrained body -> ROI head -> eye
chain. Also stores per-frame predictions for error analysis and overlay images.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import sys

import numpy as np
import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import train_eye as eye_ops
import cascade
from eye_robust import sample_anchor, box_anchor
from train import best_iou, top1_ap
from pet_data import features


def load_eye(path, device):
    net = eye_ops.EyeNet()
    net.load_state_dict(torch.load(path, map_location='cpu', weights_only=True))
    return net.to(device).eval()


def gate_from_validation(score, overlap, positive, budget=.05):
    order = np.argsort(-score, kind='stable')
    hits = ((overlap >= .5) & positive)[order].cumsum()
    false = (~positive[order]).cumsum()
    last = np.flatnonzero(np.r_[np.diff(score[order]) != 0, True])
    if (~positive).any():
        last = last[false[last] <= budget * (~positive).sum()]
    if not len(last):
        return float(score.max()) + 1
    f1 = 2 * hits[last] / (last + 1 + positive.sum())
    return float(score[order[last[f1.argmax()]]])


def validation_detector(model, cache):
    x = np.load(cache / 'val-x.npy', mmap_mode='r')
    y = np.load(cache / 'val-y.npy', mmap_mode='r')
    boxes, scores = cascade.detect(model, x)
    overlap = best_iou(torch.from_numpy(boxes), torch.from_numpy(np.array(y))).numpy()
    positive = ((y[:, :, 2:] - y[:, :, :2]) > 0).all(-1).any(-1)
    gate = gate_from_validation(scores, overlap, positive)
    accepted = scores >= gate
    return dict(gate_logit=gate, positives=int(positive.sum()), negatives=int((~positive).sum()),
                accepted=int(accepted.sum()), correct_accepted=int((accepted & positive & (overlap >= .5)).sum()),
                positive_recall_at_gate=float((accepted & positive & (overlap >= .5)).sum() / positive.sum()),
                negative_fpr_at_gate=float((accepted & ~positive).sum() / (~positive).sum()),
                top1_ap50=top1_ap(scores, overlap >= .5, int(positive.sum())),
                mean_best_iou=float(overlap.mean()))


def eye_summary(error, accepted=None):
    if accepted is not None:
        error = error[accepted]
    result = eye_ops.summary(error.ravel())
    result['frames'] = int(len(error))
    result['frames_both_eyes_within_5px'] = int((error <= 5).all(axis=1).sum()) if len(error) else 0
    result['frames_both_eyes_within_5px_pct'] = float(100 * (error <= 5).all(axis=1).mean()) if len(error) else None
    result['per_eye_mean_error_px'] = error.mean(axis=0).tolist() if len(error) else []
    return result


def run_prior(dataset, split, body, head, eye, body_gate, head_gate, device, batch=256):
    """Old standalone full-frame body/head/eye closure, for an honest baseline."""
    rows, _, _ = eye_ops.records(dataset / 'flw/CatFLW', dataset / 'flw/DogFLW')
    rows = [r for r in rows if r['split'] == split]
    frames, truth, face = [], [], []
    for r in rows:
        frame, box, eyes = cascade.flw_frame(r)
        frames.append(frame); truth.append(eyes); face.append(box)
    truth, face = np.asarray(truth, np.float32), np.asarray(face, np.float32)
    full = np.stack([features(f, 8) for f in frames])
    bbox, bscore = cascade.detect(body, full, device=device, batch_size=batch)
    hbox, hscore = cascade.detect(head, full, device=device, batch_size=batch)
    raw, grids = [], []
    for frame, eyes, box in zip(frames, truth, hbox):
        cx, cy, side = box_anchor(box)
        s = sample_anchor(frame, eyes, (cx, cy, side))
        raw.append(s['raw']); grids.append((s['grid_x'], s['grid_y']))
    data = {'raw': np.stack(raw), 'grid_x': np.stack([g[0] for g in grids]),
            'grid_y': np.stack([g[1] for g in grids]), 'eyes': truth}
    maps = eye_ops.logits(eye, data['raw'], device)
    pts, eye_scores = eye_ops.predictions(data, maps)
    error = np.linalg.norm(pts - truth, axis=-1)
    body_iou = best_iou(torch.from_numpy(bbox), torch.from_numpy(face[:, None])).numpy()
    head_iou = best_iou(torch.from_numpy(hbox), torch.from_numpy(face[:, None])).numpy()
    accepted = (bscore >= body_gate) & (hscore >= head_gate)
    return dict(frames=len(rows), body_gate=body_gate, head_gate=head_gate,
                body_accepted=int((bscore >= body_gate).sum()), head_accepted=int((hscore >= head_gate).sum()),
                accepted=int(accepted.sum()),
                body_top1_ap50_faceproxy=top1_ap(bscore, body_iou >= .5, len(rows)),
                head_top1_ap50_faceproxy=top1_ap(hscore, head_iou >= .5, len(rows)),
                body_faceproxy_recall_iou50=float((body_iou >= .5).mean()),
                head_faceproxy_recall_iou50=float((head_iou >= .5).mean()),
                eye_all=eye_summary(error), eye_accepted=eye_summary(error, accepted),
                predictions=dict(body_boxes=bbox, body_scores=bscore, head_boxes=hbox, head_scores=hscore,
                                 anchors=np.asarray([box_anchor(b) for b in hbox], np.int16), eye_points=pts, errors=error, accepted=accepted))


def run_cascade(dataset, split, body, head, eye_models, device, batch=256):
    rows, _, _ = eye_ops.records(dataset / 'flw/CatFLW', dataset / 'flw/DogFLW')
    rows = [r for r in rows if r['split'] == split]
    frames, truth, face, names, species = [], [], [], [], []
    for r in rows:
        frame, box, eyes = cascade.flw_frame(r)
        frames.append(frame); truth.append(eyes); face.append(box); names.append(r['image'].name); species.append(r['species'])
    truth, face = np.asarray(truth, np.float32), np.asarray(face, np.float32)
    full = np.stack([features(f, 8) for f in frames])
    bbox, bscore = cascade.detect(body, full, device=device, batch_size=batch)
    rois, roi_bounds = [], []
    for frame, proposal in zip(frames, bbox):
        crop, bounds = cascade.warp_roi(frame, proposal)
        rois.append(features(crop, 8)); roi_bounds.append(bounds)
    roi_bounds = np.asarray(roi_bounds, np.float32)
    hroi, hscore = cascade.detect(head, np.stack(rois), device=device, batch_size=batch)
    hbox = cascade.roi_to_frame(hroi, roi_bounds)
    raw, grids, anchors = [], [], []
    for frame, eyes, box in zip(frames, truth, hbox):
        cx, cy, side = box_anchor(box)
        anchors.append((cx, cy, side))
        s = sample_anchor(frame, eyes, (cx, cy, side))
        raw.append(s['raw']); grids.append((s['grid_x'], s['grid_y']))
    raw = np.stack(raw)
    data = {'raw': raw, 'grid_x': np.stack([g[0] for g in grids]),
            'grid_y': np.stack([g[1] for g in grids]), 'eyes': truth}
    eye_points, eye_errors, eye_logits = {}, {}, {}
    for name, net in eye_models.items():
        maps = eye_ops.logits(net, raw, device)
        pts, logits = eye_ops.predictions(data, maps)
        eye_points[name], eye_logits[name] = pts, logits
        eye_errors[name] = np.linalg.norm(pts - truth, axis=-1)
    body_iou = best_iou(torch.from_numpy(bbox), torch.from_numpy(face[:, None])).numpy()
    head_iou = best_iou(torch.from_numpy(hbox), torch.from_numpy(face[:, None])).numpy()
    return dict(frames=len(rows), body_ap50_faceproxy=top1_ap(bscore, body_iou >= .5, len(rows)),
                head_ap50_faceproxy=top1_ap(hscore, head_iou >= .5, len(rows)),
                body_recall_iou50=float((body_iou >= .5).mean()), head_recall_iou50=float((head_iou >= .5).mean()),
                body_mean_best_iou=float(body_iou.mean()), head_mean_best_iou=float(head_iou.mean()),
                eye_all={name: eye_summary(err) for name, err in eye_errors.items()},
                predictions=dict(names=np.asarray(names), species=np.asarray(species), truth=truth, face=face,
                                 body_boxes=bbox, body_scores=bscore, roi_boxes=roi_bounds,
                                 head_boxes_roi=hroi, head_boxes=hbox, head_scores=hscore,
                                 anchors=np.asarray(anchors, np.int16), eye_points=eye_points,
                                 eye_errors=eye_errors, eye_logits=eye_logits, raw=raw))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dataset', type=Path)
    parser.add_argument('work', type=Path)
    parser.add_argument('--old-body', type=Path, required=True)
    parser.add_argument('--old-head', type=Path, required=True)
    parser.add_argument('--old-eye', type=Path, required=True)
    parser.add_argument('--body', type=Path, required=True)
    parser.add_argument('--head', type=Path, required=True)
    parser.add_argument('--eye', action='append', default=[], help='name=path; baseline and tuned eyes for ablation')
    args = parser.parse_args()
    device = 'cuda'
    torch.set_num_threads(16)
    cv = __import__('cv2')
    cv.setNumThreads(1)
    dataset, work = args.dataset.resolve(), args.work.resolve()
    work.mkdir(parents=True, exist_ok=True)
    old_body, new_body = cascade.load_detector(args.old_body), cascade.load_detector(args.body)
    old_head, new_head = cascade.load_detector(args.old_head), cascade.load_detector(args.head)
    old_eye = load_eye(args.old_eye, device)
    eyes = {'old_eye': old_eye}
    for item in args.eye:
        name, path = item.split('=', 1)
        eyes[name] = load_eye(Path(path), device)
    report = {'body_validation': validation_detector(new_body, work.parents[1] / 'pet-af-body-v1/cache'),
              'head_validation': validation_detector(new_head, work.parent / 'head-cache'),
              'thresholds': {'old_body_metrics_gate_q9': json.loads(Path(args.old_body).with_name('metrics.json').read_bytes())['gate_q9'],
                             'old_head_metrics_gate_q9': json.loads(Path(args.old_head).with_name('metrics.json').read_bytes())['gate_q9']}}
    old_body_gate = report['thresholds']['old_body_metrics_gate_q9']
    old_head_gate = report['thresholds']['old_head_metrics_gate_q9']
    new_body_gate = report['body_validation']['gate_logit']
    new_head_gate = report['head_validation']['gate_logit']
    for split in ('calibration', 'test'):
        prior = run_prior(dataset, split, old_body, old_head, old_eye, old_body_gate, old_head_gate, device)
        pred_prior = prior.pop('predictions')
        np.savez_compressed(work / f'{split}-prior.npz', **pred_prior)
        cascade_result = run_cascade(dataset, split, new_body, new_head, eyes, device)
        pred = cascade_result.pop('predictions')
        np.savez_compressed(work / f'{split}-cascade.npz', **pred)
        accepted = (pred['body_scores'] >= new_body_gate) & (pred['head_scores'] >= new_head_gate)
        cascade_result.update(new_body_gate=new_body_gate, new_head_gate=new_head_gate,
                              body_accepted=int((pred['body_scores'] >= new_body_gate).sum()),
                              head_accepted=int((pred['head_scores'] >= new_head_gate).sum()),
                              accepted=int(accepted.sum()), acceptance_rate=float(accepted.mean()),
                              eye_gated={name: eye_summary(err, accepted) for name, err in pred['eye_errors'].items()})
        # Bootstrap paired difference on the same accepted frames for the final eyes.
        if 'tuned_eye' in pred['eye_errors']:
            a, b = pred['eye_errors']['old_eye'][accepted].ravel(), pred['eye_errors']['tuned_eye'][accepted].ravel()
            rng = np.random.default_rng(72)
            boots = []
            for _ in range(500):
                idx = rng.integers(0, len(a), len(a))
                boots.append(float(np.mean(a[idx] - b[idx])))
            cascade_result['old_minus_tuned_eye_mean_px_bootstrap95'] = np.quantile(boots, [.025, .975]).tolist()
        report[split] = {'prior_fullframe': prior, 'new_cascade': cascade_result}
        print(split, 'prior', prior['eye_all']['mean_error_px'], 'new accepted', cascade_result['accepted'],
              'new old-eye-on-roi', cascade_result['eye_gated']['old_eye']['mean_error_px'],
              'new tuned-eye', cascade_result['eye_gated'].get('tuned_eye', {}).get('mean_error_px'), flush=True)
    (work / 'evaluation.json').write_text(json.dumps(report, indent=2) + '\n', encoding='ascii')


if __name__ == '__main__':
    main()
