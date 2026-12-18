// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {isSuperscript} from '../shared/dom_queries.js';
import {ReadAnythingSmartSpacingParagraphOutcome} from '../shared/metrics_browser_proxy.js';
import {groupOpeningPunctuationWithNextSentence, groupSuperscriptsWithPreviousSentence, TextSegmenter} from '../shared/text_segmenter.js';
import type {JoinedText} from '../shared/text_segmenter.js';
import {getReadingModeTextNodes} from '../shared/tree_traversal.js';

import {hasMultipleSplitPoints} from './chunk_selector.js';

// Smart spacing splits paragraphs with more words than this. Logged metrics
// will be used to tune it (crbug.com/594475287). If this changes, also update
// the SmartSpacing histogram summary in histograms.xml.
export const MAX_CHUNK_WORDS = 60;

// The proposed minimum number of sentences in each chunk, so a single sentence
// isn't left on its own. Logged metrics will show whether this leaves too many
// long paragraphs unsplit (crbug.com/594475287).
// LINT.IfChange(MinChunkSentences)
const MIN_CHUNK_SENTENCES = 2;
// LINT.ThenChange(//tools/metrics/histograms/metadata/accessibility/histograms.xml:SmartSpacingLongParagraphOutcome,
// //tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingSmartSpacingParagraphOutcome)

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
  // What happened to each long paragraph that couldn't be split between
  // sentences.
  longParagraphOutcomes: ReadAnythingSmartSpacingParagraphOutcome[];
}

// Returns how smart spacing applies to the content under `root`, without
// changing it.
export function getSmartSpacingStats(root: Element): SmartSpacingStats {
  const stats: SmartSpacingStats = {
    longParagraphs: 0,
    longNonParagraphBlocks: 0,
    longParagraphOutcomes: [],
  };
  const segmenter = TextSegmenter.getInstance();
  for (const [block, blockText] of getBlockTexts(root)) {
    if (segmenter.getWordCount(blockText.text) <= MAX_CHUNK_WORDS) {
      continue;
    }
    if (!(block instanceof HTMLParagraphElement)) {
      stats.longNonParagraphBlocks++;
      continue;
    }
    stats.longParagraphs++;
    const sentenceCount = getSentenceStarts(blockText).length;
    if (sentenceCount === 1) {
      stats.longParagraphOutcomes.push(
          ReadAnythingSmartSpacingParagraphOutcome.SINGLE_SENTENCE);
    } else if (!hasMultipleSplitPoints(sentenceCount, MIN_CHUNK_SENTENCES)) {
      stats.longParagraphOutcomes.push(
          ReadAnythingSmartSpacingParagraphOutcome.TOO_FEW_SENTENCES);
    }
    // TODO(crbug.com/594475287): Log whether paragraphs with enough sentences
    // are split once smart spacing chooses breaks.
  }
  return stats;
}

// Returns the visible text of each BLOCK_SELECTOR element under `root`,
// including `root` itself. Text in nested blocks only counts toward the
// innermost one, so a block that only wraps <p> elements has no text.
function getBlockTexts(root: Element): Map<Element, JoinedText<Node>> {
  const texts = new Map<Element, JoinedText<Node>>();
  // List markers added by getReadingModeTextNodes() have no parent, so they
  // aren't counted.
  for (const node of getReadingModeTextNodes(root)) {
    const block = node.parentElement?.closest(BLOCK_SELECTOR);
    if (!block || !root.contains(block)) {
      continue;
    }
    const blockText = texts.get(block) ?? {text: '', nodeOffsets: []};
    blockText.nodeOffsets.push({node, startOffset: blockText.text.length});
    blockText.text += node.textContent ?? '';
    texts.set(block, blockText);
  }
  return texts;
}

// Returns where each sentence starts in a block's text, keeping citations with
// the sentence before them.
function getSentenceStarts(blockText: JoinedText<Node>): number[] {
  const sentences = groupSuperscriptsWithPreviousSentence(
      groupOpeningPunctuationWithNextSentence(
          TextSegmenter.getInstance().getSentences(blockText.text)),
      blockText, isSuperscript, node => node.textContent ?? '');
  return sentences.map(sentence => sentence.index);
}
