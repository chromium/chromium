// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {TextSegmenter} from '../shared/text_segmenter.js';
import {getReadingModeTextNodes} from '../shared/tree_traversal.js';

// Smart spacing splits paragraphs with more words than this. Logged metrics
// will be used to tune it (crbug.com/594475287). If this changes, also update
// the SmartSpacing histogram summary in histograms.xml.
export const MAX_CHUNK_WORDS = 60;

// Elements whose text is counted as one block. Smart spacing will only split
// <p> elements at first, and counts the other long blocks to see whether it
// should split those too. If this changes, also update the
// LongNonParagraphBlockCount summary in histograms.xml.
// TODO(crbug.com/594475287): Count text in <div> elements too. A <div>'s text
// can be broken up by headings and other blocks inside it, so adding it all up
// would make it look longer than it is.
const BLOCK_SELECTOR = 'p, li, blockquote';

// How smart spacing applies to a page, which ReadAnythingLogger logs as UMA
// histograms.
export interface SmartSpacingStats {
  // <p> elements over MAX_CHUNK_WORDS, which smart spacing splits.
  longParagraphs: number;
  // Other BLOCK_SELECTOR elements over MAX_CHUNK_WORDS, counting only the text
  // that isn't inside a nested block such as a <p>.
  longNonParagraphBlocks: number;
}

// Returns how smart spacing applies to the content under `root`, without
// changing it.
export function getSmartSpacingStats(root: Element): SmartSpacingStats {
  const stats: SmartSpacingStats = {
    longParagraphs: 0,
    longNonParagraphBlocks: 0,
  };
  const segmenter = TextSegmenter.getInstance();
  for (const [block, text] of getBlockTexts(root)) {
    if (segmenter.getWordCount(text) <= MAX_CHUNK_WORDS) {
      continue;
    }
    if (block instanceof HTMLParagraphElement) {
      stats.longParagraphs++;
    } else {
      stats.longNonParagraphBlocks++;
    }
  }
  return stats;
}

// Returns the visible text of each BLOCK_SELECTOR element under `root`,
// including `root` itself. Text in nested blocks only counts toward the
// innermost one, so a block that only wraps <p> elements has no text.
function getBlockTexts(root: Element): Map<Element, string> {
  const texts = new Map<Element, string>();
  // List markers added by getReadingModeTextNodes() have no parent, so they
  // aren't counted.
  for (const node of getReadingModeTextNodes(root)) {
    const block = node.parentElement?.closest(BLOCK_SELECTOR);
    if (!block || !root.contains(block)) {
      continue;
    }
    const blockTextSoFar = texts.get(block) ?? '';
    const nodeText = node.textContent ?? '';
    texts.set(block, blockTextSoFar + nodeText);
  }
  return texts;
}
