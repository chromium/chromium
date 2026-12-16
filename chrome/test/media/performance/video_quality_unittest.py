#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for video_quality.py."""

import os
import re
import shutil
import subprocess
import tempfile
import unittest
from unittest import mock

import video_quality


def _write_stats(directory, name, rows):
    with open(os.path.join(directory, name), 'w', encoding='utf-8') as f:
        for barcode, frames in rows:
            f.write(
                f'{barcode:05d}\t{len(frames)}\t'
                f'{",".join(str(i) for i in frames)}\t0\n'
            )


class AlignedFramePairsTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)

    def test_pairs_middle_capture_frame_with_reference_frame(self):
        # A 60fps capture of 30fps playback: two capture frames per barcode,
        # after 20 frames of the first frame held on screen.
        test_rows = [(2, list(range(0, 21)))]
        test_rows += [(b, [19 + 2 * b, 20 + 2 * b]) for b in range(3, 40)]
        _write_stats(self.dir, 'test_stats_file.txt', test_rows)
        _write_stats(
            self.dir, 'ref_stats_file.txt', [(b, [b - 2]) for b in range(2, 40)]
        )

        pairs = video_quality.aligned_frame_pairs(self.dir, samples=5)

        self.assertEqual(len(pairs), 5)
        # Edge barcodes, including the held first frame, are skipped.
        self.assertGreater(pairs[0][1], 2)
        for rec, ref in pairs:
            barcode = ref + 2
            self.assertEqual(rec, 20 + 2 * barcode)
        self.assertEqual(pairs, sorted(pairs))

    def test_skips_frozen_barcodes(self):
        test_rows = [(b, [2 * b, 2 * b + 1]) for b in range(0, 30)]
        test_rows[15] = (15, list(range(30, 60)))  # A freeze.
        _write_stats(self.dir, 'test_stats_file.txt', test_rows)
        _write_stats(
            self.dir, 'ref_stats_file.txt', [(b, [b]) for b in range(0, 30)]
        )

        pairs = video_quality.aligned_frame_pairs(self.dir, samples=100)

        self.assertNotIn(15, [ref for _, ref in pairs])
        self.assertEqual(len(pairs), 30 - 2 * 3 - 1)

    def test_no_common_barcodes_returns_empty(self):
        _write_stats(self.dir, 'test_stats_file.txt', [(1, [0, 1])])
        _write_stats(self.dir, 'ref_stats_file.txt', [(9, [0])])
        self.assertEqual(video_quality.aligned_frame_pairs(self.dir), [])

    def test_samples_span_the_whole_clip(self):
        # Between `samples` and 2 * `samples` usable barcodes, a whole-number
        # step of 1 would sample only the first part of the clip.
        _write_stats(
            self.dir,
            'test_stats_file.txt',
            [(b, [2 * b, 2 * b + 1]) for b in range(106)],
        )
        _write_stats(
            self.dir, 'ref_stats_file.txt', [(b, [b]) for b in range(106)]
        )

        refs = [
            ref for _, ref in video_quality.aligned_frame_pairs(self.dir, 60)
        ]

        self.assertEqual(len(refs), 60)
        self.assertEqual(len(set(refs)), 60)
        self.assertGreater(refs[-1], 95)


class MeasureTest(unittest.TestCase):
    TRUE_BOX = (1432, 806, 12, 312)

    def setUp(self):
        self.calls = []
        self.motion = '1432:806:12:312'
        self.capture_size = '2560x1600'
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)
        _write_stats(
            self.dir,
            'test_stats_file.txt',
            [(b, [2 * b, 2 * b + 1]) for b in range(20)],
        )
        _write_stats(
            self.dir, 'ref_stats_file.txt', [(b, [b]) for b in range(20)]
        )

    def _match_score(self, graph):
        w, h, x, y = (
            int(v) for v in re.search(r'crop=([\d:]+)', graph)[1].split(':')
        )
        miss = sum(abs(a - b) for a, b in zip((w, h, x, y), self.TRUE_BOX))
        return 40.0 - 0.1 * miss

    def _fake_ffmpeg(self, argv, **kwargs):
        del kwargs
        self.calls.append(argv)
        args = ' '.join(argv)
        stderr = ''
        if 'cropdetect' in args:
            stderr = f'crop=2560:1600:0:0\ncrop={self.motion}\n'
        elif '-lavfi' in argv and 'ssim' in args:
            stderr = (
                '[Parsed_psnr_5] PSNR y:33.1 u:40.2 v:41.0 average:32.508117 '
                'min:28.1 max:36.2\n'
                '[Parsed_ssim_6] SSIM Y:0.93 U:0.95 V:0.95 All:0.938401 '
                '(11.9)\n'
            )
        elif '-lavfi' in argv:
            graph = argv[argv.index('-lavfi') + 1]
            stderr = f'PSNR y:1 average:{self._match_score(graph):.3f}\n'
        elif argv[-1] == '-':
            size = self.capture_size if 'rec_' in args else '1920x1080'
            stderr = f'Stream #0:0: Video: png, rgb24, {size}, 25 fps\n'
        return subprocess.CompletedProcess(argv, 0, '', stderr)

    def _measure(self):
        with mock.patch('subprocess.run', side_effect=self._fake_ffmpeg):
            return video_quality.measure('rec.mp4', 'ref.mp4', self.dir)

    def test_uses_motion_box_with_reference_shape(self):
        result = self._measure()

        self.assertEqual(
            result,
            {
                'psnr': 32.508117,
                'ssim': 0.938401,
                'frames': 14,
                'crop': '1432:806:12:312',
            },
        )
        compare = next(c for c in self.calls if 'ssim' in ' '.join(c))
        graph = compare[compare.index('-lavfi') + 1]
        self.assertIn('crop=1432:806:12:312', graph)
        self.assertIn('scale=1920:1080', graph)

    def test_searches_position_when_motion_box_is_too_tall(self):
        # A flickering page under the video makes the motion box too tall.
        self.motion = '1432:1100:12:300'
        self.assertEqual(self._measure()['crop'], '1432:806:12:312')

    def test_tunes_edges_by_a_pixel(self):
        self.motion = '1430:806:13:311'
        self.assertEqual(self._measure()['crop'], '1432:806:12:312')

    def test_start_box_is_shrunk_to_fit_a_short_capture(self):
        # A wide motion box on a capture shorter than the video would need
        # at the reference aspect must not reach ffmpeg out of bounds.
        self.TRUE_BOX = (1420, 798, 0, 0)
        self.motion = '2400:300:20:100'
        self.capture_size = '2560x800'

        crop = self._measure()['crop']

        w, h, x, y = (int(v) for v in crop.split(':'))
        self.assertLessEqual(y + h, 800)
        self.assertLessEqual(x + w, 2560)
        for call in self.calls:
            graph = ' '.join(call)
            for box in re.findall(r'crop=(\d+):(\d+):(\d+):(\d+)', graph):
                bw, bh, bx, by = (int(v) for v in box)
                self.assertLessEqual(by + bh, 800, graph)

    def test_selects_paired_frames_in_one_pass_per_video(self):
        self._measure()
        selects = [
            c
            for c in self.calls
            if any(a.startswith('select=eq') for a in c)
            and c[c.index('-i') + 1].endswith('.mp4')
        ]
        self.assertEqual(
            [c[c.index('-i') + 1] for c in selects], ['rec.mp4', 'ref.mp4']
        )
        rec_select = next(a for a in selects[0] if a.startswith('select='))
        self.assertIn('eq(n\\,7)', rec_select)

    def test_ffmpeg_failure_raises(self):
        def fail(argv, **kwargs):
            del kwargs
            return subprocess.CompletedProcess(argv, 1, '', 'boom')

        with mock.patch('subprocess.run', side_effect=fail):
            with self.assertRaisesRegex(RuntimeError, 'boom'):
                video_quality.measure('rec.mp4', 'ref.mp4', self.dir)

    def test_missing_stats_returns_none(self):
        empty = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, empty)
        _write_stats(empty, 'test_stats_file.txt', [])
        _write_stats(empty, 'ref_stats_file.txt', [])
        with self.assertLogs(level='WARNING'):
            self.assertIsNone(
                video_quality.measure('rec.mp4', 'ref.mp4', empty)
            )


if __name__ == '__main__':
    unittest.main()
