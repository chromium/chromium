// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Inputs for splitting a sequence of items (e.g. sentences for smart spacing)
// into chunks with selectChunkStarts(). Callers should merge items that must
// stay together before calling selectChunkStarts().
export interface ChunkSelectorOptions {
  // Score for each gap between item i and item i + 1. Higher scores are
  // preferred places to start a new chunk.
  boundaryScores: readonly number[];

  // Size of each item (e.g. word count of each sentence), summed to compare
  // chunks against maxChunkSize. Must have length boundaryScores.length + 1
  // (N items have N - 1 gaps between them).
  itemSizes: readonly number[];

  // Stopping threshold (in itemSizes): chunks above this size keep splitting.
  maxChunkSize: number;

  // Minimum allowed items per chunk (e.g. set to 2 to avoid single-sentence
  // chunks).
  minItemsPerChunk: number;

  // Minimum score a gap needs to start a new chunk. Chunks stay unsplit if no
  // valid gap meets this score.
  minBoundaryScore: number;
}

// Chooses high-scoring gaps to split a sequence of items until each chunk fits
// maxChunkSize, settling score ties toward balanced chunk sizes. Skips chunks
// with only one valid gap so splits always reflect a choice between scores.
// Returns the indices of the items that start each new chunk, in order (e.g.
// [3, 6] starts new chunks at item 3 and item 6), or [] if none are chosen.
export function selectChunkStarts(options: ChunkSelectorOptions): number[] {
  const {itemSizes, maxChunkSize} = options;
  if (!hasValidInputs(options)) {
    return [];
  }

  // Chunks still waiting to be checked for splitting, as [start, end) ranges.
  const spans: Array<[number, number]> = [[0, itemSizes.length]];
  const chunkStarts: number[] = [];

  while (spans.length > 0) {
    const span = spans.pop();
    if (!span) {
      break;
    }
    const [start, end] = span;
    // Stop splitting once a chunk is within maxChunkSize.
    if (getRangeSize(itemSizes, start, end) <= maxChunkSize) {
      continue;
    }

    // Leave the chunk unsplit if there aren't at least two valid gaps to choose
    // between, or if the highest-scoring gap falls below minBoundaryScore.
    const bestGap = findBestGap(start, end, options);
    if (bestGap === null) {
      continue;
    }

    // Gap i sits between item i and item i + 1, so the new chunk starts at
    // bestGap + 1. Queue both halves in case either is still too large.
    const splitIndex = bestGap + 1;
    chunkStarts.push(splitIndex);
    spans.push([splitIndex, end], [start, splitIndex]);
  }

  // Splits are discovered by highest score rather than left-to-right, so sort
  // them in ascending order before returning.
  chunkStarts.sort((a, b) => a - b);
  return chunkStarts;
}

// Whether `itemCount` items have more than one place to split while keeping at
// least `minItemsPerChunk` items in each chunk. selectChunkStarts() leaves
// chunks without a choice unsplit, so splits always reflect a choice between
// scores.
export function hasMultipleSplitPoints(
    itemCount: number, minItemsPerChunk: number): boolean {
  return itemCount > 2 * minItemsPerChunk;
}

function hasValidInputs(options: ChunkSelectorOptions): boolean {
  const {
    boundaryScores,
    itemSizes,
    maxChunkSize,
    minItemsPerChunk,
    minBoundaryScore,
  } = options;
  // Non-integer or < 1 values would produce invalid indices or infinite loops.
  if (!Number.isInteger(minItemsPerChunk) || minItemsPerChunk < 1) {
    return false;
  }
  if (Number.isNaN(maxChunkSize) || maxChunkSize < 0 ||
      Number.isNaN(minBoundaryScore)) {
    return false;
  }
  if (itemSizes.length <= 1 || itemSizes.length !== boundaryScores.length + 1) {
    return false;
  }
  return !boundaryScores.some(Number.isNaN) &&
      itemSizes.every(size => Number.isFinite(size) && size >= 0);
}

// Returns the combined size of the items in the [start, end) range.
function getRangeSize(
    itemSizes: readonly number[], start: number, end: number): number {
  let total = 0;
  for (let i = start; i < end; i++) {
    total += itemSizes[i]!;
  }
  return total;
}

// Returns the size difference between the two halves if the [start, end) range
// were split at `gap`. Smaller values mean more evenly sized chunks.
function getSplitImbalance(
    itemSizes: readonly number[], start: number, end: number,
    gap: number): number {
  const split = gap + 1;
  const leftSize = getRangeSize(itemSizes, start, split);
  const rightSize = getRangeSize(itemSizes, split, end);
  return Math.abs(leftSize - rightSize);
}

// Finds the highest-scoring valid gap in [start, end) that meets
// minBoundaryScore and keeps at least minItemsPerChunk items on each side,
// settling score ties toward more balanced chunk sizes. Returns null if fewer
// than two gaps are valid or none meet minBoundaryScore.
function findBestGap(
    start: number, end: number, options: ChunkSelectorOptions): number|null {
  const {boundaryScores, itemSizes, minItemsPerChunk, minBoundaryScore} =
      options;
  if (!hasMultipleSplitPoints(end - start, minItemsPerChunk)) {
    return null;
  }

  const firstGap = start + minItemsPerChunk - 1;
  const lastGap = end - minItemsPerChunk - 1;
  let bestGap: number|null = null;
  let bestScore = -Infinity;
  let bestImbalance = Infinity;

  for (let gap = firstGap; gap <= lastGap; gap++) {
    const score = boundaryScores[gap];
    if (score === undefined || score < minBoundaryScore) {
      continue;
    }
    if (bestGap === null || score > bestScore) {
      bestScore = score;
      bestGap = gap;
      bestImbalance = getSplitImbalance(itemSizes, start, end, gap);
    } else if (score === bestScore) {
      const imbalance = getSplitImbalance(itemSizes, start, end, gap);
      // Only settle exact score ties toward the size midpoint, keeping the
      // earlier gap on a size tie so results stay deterministic.
      if (imbalance < bestImbalance) {
        bestGap = gap;
        bestImbalance = imbalance;
      }
    }
  }

  return bestGap;
}
