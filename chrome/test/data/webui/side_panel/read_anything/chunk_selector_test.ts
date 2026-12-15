// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ChunkSelectorOptions} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {selectChunkStarts} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertDeepEquals} from 'chrome-untrusted://webui-test/chai_assert.js';

const DEFAULT_OPTIONS = {
  minItemsPerChunk: 1,
  minBoundaryScore: -Infinity,
};

suite('ChunkSelector', () => {
  test('returns empty for trivial inputs', () => {
    const emptyOptions: ChunkSelectorOptions = {
      ...DEFAULT_OPTIONS,
      boundaryScores: [],
      itemSizes: [],
      maxChunkSize: 10,
    };
    assertDeepEquals([], selectChunkStarts(emptyOptions));

    assertDeepEquals([], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [],
                       itemSizes: [50],
                       maxChunkSize: 10,
                     }));

    assertDeepEquals([], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [10, 10],
                       itemSizes: [3, 4, 3],
                       maxChunkSize: 10,
                     }));
  });

  test('highest score wins even when off-center', () => {
    // Gap 0 is off-center (5 vs 15), while gap 1 is dead center (10 vs 10),
    // yet gap 0 has a slightly higher score and must win.
    assertDeepEquals([1], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [0.2, 0.1, 0.1],
                       itemSizes: [5, 5, 5, 5],
                       maxChunkSize: 15,
                     }));
  });

  test('recurses on both halves until each fits maxChunkSize', () => {
    assertDeepEquals([3, 6], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [1, 1, 5, 1, 1, 5, 1, 1],
                       itemSizes: [1, 1, 1, 1, 1, 1, 1, 1, 1],
                       maxChunkSize: 3,
                     }));

    // Off-center high score splits first at 3, then both [0..2] and [3..7]
    // split further.
    assertDeepEquals([1, 3, 5, 7], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [4, 1, 10, 1, 5, 2, 4],
                       itemSizes: [2, 2, 2, 2, 2, 2, 2, 2],
                       maxChunkSize: 4,
                     }));
  });

  test('returns chunk start indices in numeric ascending order', () => {
    // Gap 9 (chunk start 10) scores highest and is found before gap 1 (chunk
    // start 2); numeric sorting keeps 2 before 10.
    assertDeepEquals([2, 10], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [1, 5, 1, 1, 1, 1, 1, 1, 1, 10, 1],
                       itemSizes: [1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1],
                       maxChunkSize: 8,
                       minItemsPerChunk: 2,
                     }));
  });

  test('tiebreak balances by itemSizes and settles size ties earlier', () => {
    // Gap 2 splits [1, 1, 8] (size 10) vs [10] (size 10), beating item-count
    // midpoint gap 1 ([1, 1] vs [8, 10]).
    assertDeepEquals([3], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [5, 5, 5],
                       itemSizes: [1, 1, 8, 10],
                       maxChunkSize: 15,
                     }));

    // Both gaps have equal imbalance (|3 - 7| === |7 - 3| === 4), so the
    // earlier gap wins; the remaining two-item span has only one gap and stops.
    assertDeepEquals([1], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [5, 5],
                       itemSizes: [3, 4, 3],
                       maxChunkSize: 5,
                     }));

    // Exact 0 imbalance at both gaps picks the earlier gap and stops.
    assertDeepEquals([1], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [5, 5],
                       itemSizes: [5, 0, 5],
                       maxChunkSize: 5,
                     }));

    // Gap 0 (score 1) has imbalance 16, gap 1 (score 5) has imbalance 0, and
    // gap 2 (score 5) has imbalance 4; gap 1 must win once it resets
    // bestImbalance.
    assertDeepEquals([2], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [1, 5, 5],
                       itemSizes: [2, 8, 2, 8],
                       maxChunkSize: 15,
                     }));
  });

  test(
      'minItemsPerChunk prevents small chunks even with higher edge scores',
      () => {
        // Edge gaps score 100 but would leave single-item chunks; gap 2 wins
        // between the two valid gaps (1 and 2).
        assertDeepEquals([3], selectChunkStarts({
                           ...DEFAULT_OPTIONS,
                           boundaryScores: [100, 1, 5, 100],
                           itemSizes: [2, 2, 2, 2, 2],
                           maxChunkSize: 6,
                           minItemsPerChunk: 2,
                         }));

        // Fewer than 2 * minItemsPerChunk cannot split.
        assertDeepEquals([], selectChunkStarts({
                           ...DEFAULT_OPTIONS,
                           boundaryScores: [100, 100],
                           itemSizes: [10, 10, 10],
                           maxChunkSize: 5,
                           minItemsPerChunk: 2,
                         }));

        // Stops recursing once child spans have fewer than
        // 2 * minItemsPerChunk.
        assertDeepEquals([2], selectChunkStarts({
                           ...DEFAULT_OPTIONS,
                           boundaryScores: [100, 5, 1, 100],
                           itemSizes: [4, 4, 4, 4, 4],
                           maxChunkSize: 5,
                           minItemsPerChunk: 2,
                         }));

        // Six equal items split once at the midpoint and stop because both
        // three-item halves are below 2 * minItemsPerChunk.
        assertDeepEquals([3], selectChunkStarts({
                           ...DEFAULT_OPTIONS,
                           boundaryScores: [5, 5, 5, 5, 5],
                           itemSizes: [2, 2, 2, 2, 2, 2],
                           maxChunkSize: 3,
                           minItemsPerChunk: 2,
                         }));
      });

  test('minBoundaryScore skips oversized spans lacking a strong gap', () => {
    assertDeepEquals([], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [4, 3],
                       itemSizes: [10, 10, 10],
                       maxChunkSize: 15,
                       minBoundaryScore: 5,
                     }));

    // A score equal to minBoundaryScore still splits; the remaining oversized
    // right span has valid gaps scoring 4 and 3 (< 5) so it stays unsplit.
    assertDeepEquals([1], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [5, 4, 3],
                       itemSizes: [10, 10, 10, 10],
                       maxChunkSize: 15,
                       minBoundaryScore: 5,
                     }));

    // High scores on ineligible edge gaps do not bypass minBoundaryScore.
    assertDeepEquals([], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [100, 4, 3, 100],
                       itemSizes: [10, 10, 10, 10, 10],
                       maxChunkSize: 15,
                       minItemsPerChunk: 2,
                       minBoundaryScore: 5,
                     }));

    // Zero minBoundaryScore is treated as active, not unset.
    assertDeepEquals([], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [-1, -2],
                       itemSizes: [5, 5, 5],
                       maxChunkSize: 10,
                       minBoundaryScore: 0,
                     }));
  });

  test('handles zero-size items and negative scores', () => {
    assertDeepEquals([], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [-5, -2],
                       itemSizes: [0, 0, 0],
                       maxChunkSize: 0,
                     }));

    assertDeepEquals([2], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [-5, -2],
                       itemSizes: [0, 10, 0],
                       maxChunkSize: 5,
                       minBoundaryScore: -3,
                     }));

    assertDeepEquals([], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [-5, -2],
                       itemSizes: [0, 10, 0],
                       maxChunkSize: 5,
                       minBoundaryScore: -1,
                     }));
  });

  test('skips chunks with only one valid gap', () => {
    // Two items with minItemsPerChunk 1 have only one gap.
    assertDeepEquals([], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [5],
                       itemSizes: [10, 10],
                       maxChunkSize: 15,
                       minItemsPerChunk: 1,
                     }));

    // Four items with minItemsPerChunk 2 have only the middle gap valid.
    assertDeepEquals([], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [1, 5, 1],
                       itemSizes: [10, 10, 10, 10],
                       maxChunkSize: 15,
                       minItemsPerChunk: 2,
                     }));

    // Eight items split at the best gap, then the four-item halves, which
    // have only one valid gap each, are left as they are.
    assertDeepEquals([4], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [1, 1, 1, 5, 1, 1, 1],
                       itemSizes: [10, 10, 10, 10, 10, 10, 10, 10],
                       maxChunkSize: 15,
                       minItemsPerChunk: 2,
                     }));
  });

  test('returns empty on invalid inputs', () => {
    assertDeepEquals([], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [1],
                       itemSizes: [],
                       maxChunkSize: 10,
                     }));

    assertDeepEquals([], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [1, 2],
                       itemSizes: [5, 5],
                       maxChunkSize: 10,
                     }));

    assertDeepEquals([], selectChunkStarts({
                       ...DEFAULT_OPTIONS,
                       boundaryScores: [1],
                       itemSizes: [5, 5, 5],
                       maxChunkSize: 10,
                     }));

    const validOptions: ChunkSelectorOptions = {
      ...DEFAULT_OPTIONS,
      boundaryScores: [5, 5],
      itemSizes: [5, 5, 5],
      maxChunkSize: 10,
    };
    assertDeepEquals(
        [], selectChunkStarts({...validOptions, minItemsPerChunk: 0}));
    assertDeepEquals(
        [], selectChunkStarts({...validOptions, minItemsPerChunk: -1}));
    assertDeepEquals(
        [], selectChunkStarts({...validOptions, minItemsPerChunk: 1.5}));
    assertDeepEquals(
        [], selectChunkStarts({...validOptions, minItemsPerChunk: NaN}));
    assertDeepEquals([], selectChunkStarts({
                       ...validOptions,
                       boundaryScores: [NaN, 10],
                       maxChunkSize: 8,
                       minBoundaryScore: 5,
                     }));
    assertDeepEquals(
        [], selectChunkStarts({...validOptions, itemSizes: [5, NaN, 5]}));
    assertDeepEquals([], selectChunkStarts({
                       ...validOptions,
                       itemSizes: [Infinity, 5, Infinity],
                     }));
    assertDeepEquals(
        [], selectChunkStarts({...validOptions, itemSizes: [10, -1, 10]}));
    assertDeepEquals(
        [], selectChunkStarts({...validOptions, maxChunkSize: NaN}));
    assertDeepEquals(
        [], selectChunkStarts({...validOptions, maxChunkSize: -1}));
    assertDeepEquals(
        [], selectChunkStarts({...validOptions, minBoundaryScore: NaN}));
  });
});
