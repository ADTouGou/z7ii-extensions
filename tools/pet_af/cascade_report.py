"""Summarize the cascade evaluation and choose confidence gates on calibration.

The deployed eye heatmaps already expose two peak logits.  A frame is accepted
for a proposed autofocus update only if the mean of those two logits is above
a threshold.  Thresholds below are fixed by a coverage budget on FLW
calibration; test is reported once at those frozen thresholds.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import sys

import cv2
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import train_eye as eye_ops
import cascade


BUDGETS = (.10, .20, .30, .50, .75, 1.)


def eye_stats(error, accepted):
    chosen = error[accepted]
    out = eye_ops.summary(chosen.ravel()) if len(chosen) else {}
    frame_max = chosen.max(axis=1)
    out.update(frames=int(len(chosen)), coverage=float(accepted.mean()))
    for tolerance in (2, 3, 5, 10):
        out[f'frames_both_within_{tolerance}px'] = int((frame_max <= tolerance).sum())
        out[f'frames_both_within_{tolerance}px_pct'] = (
            float(100 * (frame_max <= tolerance).mean()) if len(chosen) else None)
    return out


def operating_points(work):
    calibration = np.load(work / 'calibration-cascade.npz', allow_pickle=True)
    test = np.load(work / 'test-cascade.npz', allow_pickle=True)
    score = {name: z['eye_logits'].item()['tuned_eye'].mean(axis=1)
             for name, z in [('calibration', calibration), ('test', test)]}
    error = {name: z['eye_errors'].item()['tuned_eye']
             for name, z in [('calibration', calibration), ('test', test)]}
    result = {'confidence': 'mean of the two tuned-eye heatmap peak logits (Q9)',
              'threshold_selection': 'k=ceil(budget*n); threshold=kth largest calibration score',
              'operating_points': []}
    for budget in BUDGETS:
        k = max(1, int(np.ceil(budget * len(score['calibration']))))
        threshold = float(np.sort(score['calibration'])[::-1][k - 1])
        entry = {'calibration_budget': budget, 'threshold_logit': threshold}
        for name in ('calibration', 'test'):
            accepted = score[name] >= threshold
            entry[name] = eye_stats(error[name], accepted)
        result['operating_points'].append(entry)
    return result


def examples(work, dataset, output, budget=.30, scale=2):
    """Draw three confident successes and three confident failures from test."""
    z = np.load(work / 'test-cascade.npz', allow_pickle=True)
    points = json.loads((work / 'operating_points.json').read_bytes())
    threshold = next(p['threshold_logit'] for p in points['operating_points']
                     if p['calibration_budget'] == budget)
    scores = z['eye_logits'].item()['tuned_eye'].mean(axis=1)
    errors = z['eye_errors'].item()['tuned_eye']
    accepted = np.flatnonzero(scores >= threshold)
    good = accepted[np.argsort(errors[accepted].mean(axis=1))[:3]]
    bad = accepted[np.argsort(-errors[accepted].mean(axis=1))[:3]]
    rows, _, _ = eye_ops.records(dataset / 'flw/CatFLW', dataset / 'flw/DogFLW')
    rows = [row for row in rows if row['split'] == 'test']
    w, h = 384 * scale, 256 * scale
    tiles = []
    for group, indices in [('high-confidence success', good), ('high-confidence failure', bad)]:
        for index in indices:
            frame, _, _ = cascade.flw_frame(rows[index])
            image = cv2.resize(cv2.cvtColor(frame, cv2.COLOR_GRAY2BGR), (w, h), interpolation=cv2.INTER_LINEAR)
            sx, sy = w / cascade.WIDTH, h / cascade.HEIGHT
            def box(b):
                a = np.asarray(b, np.float32) * [sx, sy, sx, sy]
                return tuple(np.rint(a).astype(int))
            cv2.rectangle(image, box(z['body_boxes'][index]), (255, 120, 0), 2, cv2.LINE_AA)
            cv2.rectangle(image, box(z['head_boxes'][index]), (0, 190, 255), 2, cv2.LINE_AA)
            for truth, pred, color in zip(z['truth'][index], z['eye_points'].item()['tuned_eye'][index],
                                          [(0, 255, 0), (0, 255, 0)]):
                cv2.drawMarker(image, tuple(np.rint(truth * [sx, sy]).astype(int)), color,
                               cv2.MARKER_CROSS, 22, 2, cv2.LINE_AA)
                cv2.drawMarker(image, tuple(np.rint(pred * [sx, sy]).astype(int)), (255, 0, 255),
                               cv2.MARKER_TILTED_CROSS, 22, 2, cv2.LINE_AA)
            error = errors[index]
            cv2.rectangle(image, (0, 0), (w, 46), (24, 24, 24), -1)
            label = f"{group} | {z['species'][index]} | eye error {error[0]:.1f} / {error[1]:.1f} px | score {scores[index]:.2f}"
            cv2.putText(image, label, (12, 30), cv2.FONT_HERSHEY_SIMPLEX, .65, (235, 235, 235), 2, cv2.LINE_AA)
            tiles.append(image)
    canvas = np.full((2 * h + 104, 3 * w + 40, 3), 24, np.uint8)
    for i, tile in enumerate(tiles):
        row, col = divmod(i, 3)
        canvas[72 + row * h:72 + (row + 1) * h, 8 + col * (w + 12):8 + col * (w + 12) + w] = tile
    cv2.putText(canvas, 'Tuned pet cascade on FLW test: blue=body proposal, orange=ROI head, green +=truth, magenta x=prediction',
                (18, 30), cv2.FONT_HERSHEY_SIMPLEX, .90, (240, 240, 240), 2, cv2.LINE_AA)
    cv2.putText(canvas, f'Accepted by mean-eye-logit threshold {threshold:.4f} (top {budget:.0%} calibration budget); all examples are high-confidence holdout frames.',
                (18, 58), cv2.FONT_HERSHEY_SIMPLEX, .66, (190, 200, 205), 1, cv2.LINE_AA)
    cv2.imencode('.png', canvas)[1].tofile(str(output))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('work', type=Path)
    parser.add_argument('--dataset', type=Path)
    args = parser.parse_args()
    work = args.work.resolve()
    report = operating_points(work)
    (work / 'operating_points.json').write_text(json.dumps(report, indent=2) + '\n', encoding='ascii')
    for point in report['operating_points']:
        c, t = point['calibration'], point['test']
        print(f"budget {point['calibration_budget']:.0%} threshold {point['threshold_logit']:.4f} "
              f"cal {c['frames']} mean {c['mean_error_px']:.2f} | test {t['frames']} "
              f"({t['coverage']:.1%}) mean {t['mean_error_px']:.2f} median {t['median_error_px']:.2f} "
              f"both<=5px {t['frames_both_within_5px_pct']:.1f}%")
    if args.dataset:
        examples(work, args.dataset.resolve(), work / 'test_examples.png')


if __name__ == '__main__':
    main()
