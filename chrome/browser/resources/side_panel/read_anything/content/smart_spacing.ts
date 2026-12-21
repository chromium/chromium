// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {isSuperscript} from '../shared/dom_queries.js';
import {ReadAnythingSmartSpacingParagraphOutcome} from '../shared/metrics_browser_proxy.js';
import {groupOpeningPunctuationWithNextSentence, groupSuperscriptsWithPreviousSentence, TextSegmenter} from '../shared/text_segmenter.js';
import type {JoinedText, Word} from '../shared/text_segmenter.js';
import {getReadingModeTextNodes} from '../shared/tree_traversal.js';

import {hasMultipleSplitPoints, selectChunkStarts} from './chunk_selector.js';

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

// Minimum boundary score needed to split a long paragraph there. Lower scores
// mean the sentences on either side share too many topic words. Logged metrics
// will be used to tune it (crbug.com/594475287).
// LINT.IfChange(MinBreakScore)
const MIN_BREAK_SCORE = 0.6;
// LINT.ThenChange(//tools/metrics/histograms/metadata/accessibility/histograms.xml:SmartSpacingBreakScore)

// Each boundary score compares up to this many sentences on either side of the
// boundary.
const COMPARISON_WINDOW_SENTENCES = 3;

// Boundary scores that differ by less than this count as the same, since they
// can differ only by floating-point rounding.
const SCORE_TOLERANCE = 1e-9;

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
  // What happened to each long paragraph.
  longParagraphOutcomes: ReadAnythingSmartSpacingParagraphOutcome[];
  // Long paragraphs with enough sentences to score the boundaries between them.
  scoredParagraphs: number;
  // Scored paragraphs where every boundary scored the same, so the scores can't
  // show where the topic changes. Usually every score is 1 because no topic
  // words repeat, but it also counts the rare paragraph where every score is 0
  // because each side of every boundary has the same mix of topic words.
  noSignalParagraphs: number;
  // The score of each break chosen, from 0 to 1.
  breakScores: number[];
  // The chunks of every long paragraph after splitting. A long paragraph that
  // isn't split is one chunk.
  chunks: ChunkSizes;
  // Chunks still over MAX_CHUNK_WORDS after splitting.
  oversizedChunks: number;
}

// The number of words and sentences in each chunk, in the same order.
export interface ChunkSizes {
  wordCounts: number[];
  sentenceCounts: number[];
}

// A paragraph's text and its lowercase words.
interface ParagraphWords {
  blockText: JoinedText<Node>;
  words: Word[];
}

// Returns how smart spacing applies to the content under `root`, without
// changing it.
export function getSmartSpacingStats(root: Element): SmartSpacingStats {
  const stats: SmartSpacingStats = {
    longParagraphs: 0,
    longNonParagraphBlocks: 0,
    longParagraphOutcomes: [],
    scoredParagraphs: 0,
    noSignalParagraphs: 0,
    breakScores: [],
    chunks: {wordCounts: [], sentenceCounts: []},
    oversizedChunks: 0,
  };
  const segmenter = TextSegmenter.getInstance();
  const paragraphs: ParagraphWords[] = [];
  for (const [block, blockText] of getBlockTexts(root)) {
    if (block instanceof HTMLParagraphElement) {
      paragraphs.push({blockText, words: getLowercaseWords(blockText)});
    } else if (segmenter.getWordCount(blockText.text) > MAX_CHUNK_WORDS) {
      stats.longNonParagraphBlocks++;
    }
  }

  // Word weights compare every paragraph on the page, including short ones.
  const wordWeights =
      getWordWeights(paragraphs.map(({words}) => words.map(word => word.text)));
  for (const {blockText, words} of paragraphs) {
    if (words.length <= MAX_CHUNK_WORDS) {
      continue;
    }
    stats.longParagraphs++;
    const sentenceWords =
        groupWordsBySentence(words, getSentenceStarts(blockText));
    const sentenceSizes = sentenceWords.map(sentence => sentence.length);
    if (sentenceWords.length === 1) {
      stats.longParagraphOutcomes.push(
          ReadAnythingSmartSpacingParagraphOutcome.SINGLE_SENTENCE);
      addChunks(stats.chunks, sentenceSizes, /*chunkStarts=*/[]);
      continue;
    }
    if (!hasMultipleSplitPoints(sentenceWords.length, MIN_CHUNK_SENTENCES)) {
      stats.longParagraphOutcomes.push(
          ReadAnythingSmartSpacingParagraphOutcome.TOO_FEW_SENTENCES);
      addChunks(stats.chunks, sentenceSizes, /*chunkStarts=*/[]);
      continue;
    }

    const scores = getBoundaryScores(sentenceWords, wordWeights);
    stats.scoredParagraphs++;
    // Equal scores give no reason to break at one boundary over another.
    const firstScore = scores[0] ?? 0;
    if (scores.every(score => Math.abs(score - firstScore) < SCORE_TOLERANCE)) {
      stats.noSignalParagraphs++;
    }

    const chunkStarts = selectChunkStarts({
      boundaryScores: scores,
      itemSizes: sentenceSizes,
      maxChunkSize: MAX_CHUNK_WORDS,
      minItemsPerChunk: MIN_CHUNK_SENTENCES,
      minBoundaryScore: MIN_BREAK_SCORE,
    });
    // A chunk starting at sentence i follows boundary i - 1.
    for (const chunkStart of chunkStarts) {
      stats.breakScores.push(scores[chunkStart - 1]!);
    }
    stats.longParagraphOutcomes.push(
        chunkStarts.length > 0 ?
            ReadAnythingSmartSpacingParagraphOutcome.SPLIT :
            ReadAnythingSmartSpacingParagraphOutcome.NO_STRONG_BREAK);
    addChunks(stats.chunks, sentenceSizes, chunkStarts);
  }
  stats.oversizedChunks =
      stats.chunks.wordCounts.filter(count => count > MAX_CHUNK_WORDS).length;
  return stats;
}

// Adds the word and sentence count of each chunk of a paragraph to `chunks`,
// given each sentence's word count and the sentences that start new chunks.
function addChunks(
    chunks: ChunkSizes, sentenceSizes: number[], chunkStarts: number[]) {
  const chunkEnds = [...chunkStarts, sentenceSizes.length];
  let chunkStart = 0;
  for (const chunkEnd of chunkEnds) {
    const wordCount = sentenceSizes.slice(chunkStart, chunkEnd)
                          .reduce((total, size) => total + size, 0);
    chunks.wordCounts.push(wordCount);
    chunks.sentenceCounts.push(chunkEnd - chunkStart);
    chunkStart = chunkEnd;
  }
}

// Returns a weight for each word on the page, given each paragraph's lowercase
// words. Uses residual IDF (Church & Gale, 1995): a word scattered across the
// page, like "the", is in about as many paragraphs as its count would predict
// if words were placed at random, so it weighs about 0. A topic word clusters
// in fewer paragraphs than that, and weighs more the more it clusters. A word
// that appears once weighs 0 too, since it can't link two sentences. The
// prediction accounts for paragraph length, so short paragraphs like captions
// that lack "the" don't make it look clustered.
function getWordWeights(paragraphWords: string[][]): Map<string, number> {
  const counts = new Map<string, number>();
  const paragraphCounts = new Map<string, number>();
  let totalWords = 0;
  for (const words of paragraphWords) {
    totalWords += words.length;
    for (const word of words) {
      counts.set(word, (counts.get(word) ?? 0) + 1);
    }
    for (const word of new Set(words)) {
      paragraphCounts.set(word, (paragraphCounts.get(word) ?? 0) + 1);
    }
  }

  const lengthGroups = getLengthGroups(paragraphWords);
  const weights = new Map<string, number>();
  for (const [word, count] of counts) {
    if (count < 2) {
      weights.set(word, 0);
      continue;
    }
    const actualParagraphs = paragraphCounts.get(word) ?? 0;
    // A paragraph of `length` words contains a randomly placed word that makes
    // up count / totalWords of the page with probability
    // 1 - e^(-count * length / totalWords).
    let expectedParagraphs = 0;
    for (const {paragraphs, length} of lengthGroups) {
      expectedParagraphs +=
          paragraphs * (1 - Math.exp(-count * length / totalWords));
    }
    weights.set(
        word, Math.max(0, Math.log(expectedParagraphs / actualParagraphs)));
  }
  return weights;
}

// Returns a score for each boundary between sentences, given each sentence's
// lowercase words and the page's word weights. A boundary scores higher, up to
// 1, when the sentences on either side share fewer heavily weighted words,
// since that suggests a change of topic.
function getBoundaryScores(
    sentenceWords: string[][], wordWeights: Map<string, number>): number[] {
  const scores: number[] = [];
  for (let next = 1; next < sentenceWords.length; next++) {
    const before = getWeightsInRange(
        sentenceWords, wordWeights,
        Math.max(0, next - COMPARISON_WINDOW_SENTENCES), next);
    const after = getWeightsInRange(
        sentenceWords, wordWeights, next,
        Math.min(sentenceWords.length, next + COMPARISON_WINDOW_SENTENCES));
    scores.push(1 - getCosineSimilarity(before, after));
  }
  return scores;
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

// Returns the words in a block's text, lowercased so that capitalized and
// lowercase uses of a word match.
function getLowercaseWords(blockText: JoinedText<Node>): Word[] {
  // Lowercase each word rather than the text, since lowercasing can change the
  // length of some characters and throw off the word indices.
  return TextSegmenter.getInstance()
      .getWords(blockText.text)
      .map(word => ({text: word.text.toLowerCase(), index: word.index}));
}

// Returns each sentence's words, as one inner array per sentence, by comparing
// each word's index in the paragraph's text to the index where each sentence
// starts. For example, in "Hi there. Bye.", words at indices 0, 3, and 10 with
// sentence starts [0, 10] give [["hi", "there"], ["bye"]].
function groupWordsBySentence(
    words: Word[], sentenceStarts: number[]): string[][] {
  const sentenceWords: string[][] = sentenceStarts.map(() => []);
  let sentence = 0;
  for (const word of words) {
    // Move on to the next sentence once a word starts at or after it.
    while (sentence + 1 < sentenceStarts.length &&
           (sentenceStarts[sentence + 1] ?? Infinity) <= word.index) {
      sentence++;
    }
    sentenceWords[sentence]?.push(word.text);
  }
  return sentenceWords;
}

// Speeds up getWordWeights(), which would otherwise loop over every paragraph
// for every word on the page. Groups paragraphs whose lengths are within about
// sqrt(2) of each other, so there are only about 20 groups for paragraphs of
// up to 1000 words, however long the page is. Each group's paragraph count and
// average length predict nearly the same paragraph counts in one step.
function getLengthGroups(paragraphWords: string[][]):
    Array<{paragraphs: number, length: number}> {
  const groups = new Map<number, {paragraphs: number, totalLength: number}>();
  for (const {length} of paragraphWords) {
    if (length === 0) {
      continue;
    }
    const key = Math.round(Math.log2(length) * 2);
    const group = groups.get(key) ?? {paragraphs: 0, totalLength: 0};
    group.paragraphs++;
    group.totalLength += length;
    groups.set(key, group);
  }
  return Array.from(
      groups.values(),
      ({paragraphs, totalLength}) =>
          ({paragraphs, length: totalLength / paragraphs}));
}

// Returns each word in sentences [start, end) with its weight times the number
// of times it appears.
function getWeightsInRange(
    sentenceWords: string[][], wordWeights: Map<string, number>, start: number,
    end: number): Map<string, number> {
  const weights = new Map<string, number>();
  for (const words of sentenceWords.slice(start, end)) {
    for (const word of words) {
      weights.set(
          word, (weights.get(word) ?? 0) + (wordWeights.get(word) ?? 0));
    }
  }
  return weights;
}

// Returns the cosine similarity of two weighted word sets, from 0 (no shared
// weighted words) to 1 (the same words in the same proportions):
//   similarity = sum(a[w] * b[w] for each word w) / (|a| * |b|)
// where |a| is the norm of a (see getNorm()). It compares the mix of words
// rather than how many there are, so longer sentences don't look more similar
// just because they have more words.
function getCosineSimilarity(
    a: Map<string, number>, b: Map<string, number>): number {
  let dotProduct = 0;
  for (const [word, weight] of a) {
    dotProduct += weight * (b.get(word) ?? 0);
  }
  const normProduct = getNorm(a.values()) * getNorm(b.values());
  return normProduct === 0 ? 0 : dotProduct / normProduct;
}

// Returns the length of a vector: the square root of the sum of its squared
// values.
function getNorm(values: Iterable<number>): number {
  let sum = 0;
  for (const value of values) {
    sum += value * value;
  }
  return Math.sqrt(sum);
}
