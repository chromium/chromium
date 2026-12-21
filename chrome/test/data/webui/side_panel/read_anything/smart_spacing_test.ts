// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import type {SmartSpacingStats} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {getSmartSpacingStats, MAX_CHUNK_WORDS, ReadAnythingSmartSpacingParagraphOutcome} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertDeepEquals, assertEquals} from 'chrome-untrusted://webui-test/chai_assert.js';

// Returns text with `count` words.
function getText(count: number): string {
  return Array(count).fill('word').join(' ');
}

const LONG_TEXT = getText(MAX_CHUNK_WORDS + 1);

// Returns `count` sentences of 16 words each, so 4 or more make a long
// paragraph.
function getSentences(count: number): string[] {
  return Array(count).fill(`Word ${getText(15)}.`);
}

const {NO_STRONG_BREAK, SINGLE_SENTENCE, SPLIT, TOO_FEW_SENTENCES} =
    ReadAnythingSmartSpacingParagraphOutcome;

// Hidden text isn't counted, so the root is added to the page to check whether
// its text is visible.
function createRoot(html: string): HTMLElement {
  const root = document.createElement('div');
  root.setHTML(html);
  document.body.appendChild(root);
  return root;
}

function getBlockCounts(root: Element):
    Pick<SmartSpacingStats, 'longParagraphs'|'longNonParagraphBlocks'> {
  const {longParagraphs, longNonParagraphBlocks} = getSmartSpacingStats(root);
  return {longParagraphs, longNonParagraphBlocks};
}

suite('SmartSpacing', () => {
  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  test('counts paragraphs over the word limit', () => {
    const root = createRoot(
        `<p>${LONG_TEXT}</p>` +
        `<p>${getText(MAX_CHUNK_WORDS)}</p>` +
        `<p>${LONG_TEXT}</p>` +
        '<p>Short.</p>');

    assertDeepEquals(
        {longParagraphs: 2, longNonParagraphBlocks: 0}, getBlockCounts(root));
  });

  test('counts words in inline elements toward the paragraph', () => {
    const half = getText(MAX_CHUNK_WORDS / 2);
    const root = createRoot(
        `<p>${half} <b>bold</b> <a href="#">${half}</a></p>` +
        `<p>${half} <sup>[1]</sup></p>`);

    assertDeepEquals(
        {longParagraphs: 1, longNonParagraphBlocks: 0}, getBlockCounts(root));
  });

  test('counts long li and blockquote elements', () => {
    const root = createRoot(
        `<ul><li>${LONG_TEXT}</li><li>Short.</li></ul>` +
        `<blockquote>${LONG_TEXT}</blockquote>` +
        `<blockquote>${getText(MAX_CHUNK_WORDS)}</blockquote>`);

    assertDeepEquals(
        {longParagraphs: 0, longNonParagraphBlocks: 2}, getBlockCounts(root));
  });

  test('ignores text in divs', () => {
    assertDeepEquals(
        {longParagraphs: 0, longNonParagraphBlocks: 0},
        getBlockCounts(createRoot(`<div>${LONG_TEXT}</div>`)));
    assertDeepEquals(
        {longParagraphs: 0, longNonParagraphBlocks: 0},
        getBlockCounts(createRoot(LONG_TEXT)));
  });

  test('counts text in nested blocks only toward the innermost block', () => {
    const half = getText(MAX_CHUNK_WORDS / 2);
    const root = createRoot(
        // A <blockquote> that only wraps paragraphs has no text of its own.
        `<blockquote><p>${LONG_TEXT}</p><p>${LONG_TEXT}</p></blockquote>` +
        // Neither part of this <li> is long on its own.
        `<ul><li>${half}<p>${half}</p></li></ul>` +
        // A long <blockquote> around a short paragraph.
        `<blockquote>${LONG_TEXT}<p>Short.</p></blockquote>`);

    assertDeepEquals(
        {longParagraphs: 2, longNonParagraphBlocks: 1}, getBlockCounts(root));
  });

  test('counts text held directly by the root', () => {
    const paragraph = document.createElement('p');
    paragraph.textContent = LONG_TEXT;
    document.body.appendChild(paragraph);
    assertDeepEquals(
        {longParagraphs: 1, longNonParagraphBlocks: 0},
        getBlockCounts(paragraph));
  });

  test('ignores hidden text', () => {
    const root =
        createRoot(`<p>${LONG_TEXT}</p><blockquote>${LONG_TEXT}</blockquote>`);
    for (const block of root.querySelectorAll<HTMLElement>('p, blockquote')) {
      block.style.display = 'none';
    }

    assertDeepEquals(
        {longParagraphs: 0, longNonParagraphBlocks: 0}, getBlockCounts(root));
  });

  test('ignores ordered list markers', () => {
    // The "1. " marker read aloud adds would push this <li> over the limit.
    const root = createRoot(`<ol><li>${getText(MAX_CHUNK_WORDS)}</li></ol>`);

    assertDeepEquals(
        {longParagraphs: 0, longNonParagraphBlocks: 0}, getBlockCounts(root));
  });

  test('ignores blocks above the root', () => {
    const root = document.createElement('span');
    root.textContent = LONG_TEXT;
    createRoot('<blockquote></blockquote>')
        .firstElementChild!.appendChild(root);

    assertDeepEquals(
        {longParagraphs: 0, longNonParagraphBlocks: 0}, getBlockCounts(root));
  });

  test('checks whether long paragraphs have enough sentences to split', () => {
    const root = createRoot(
        `<p>${LONG_TEXT}</p>` +
        `<p>Word ${getText(30)}. Word ${getText(30)}.</p>` +
        `<p>${getSentences(4).join(' ')}</p>` +
        `<p>${getSentences(5).join(' ')}</p>` +
        // Short paragraphs have no outcome.
        `<p>${getSentences(1).join(' ')}</p>`);

    assertDeepEquals(
        [SINGLE_SENTENCE, TOO_FEW_SENTENCES, TOO_FEW_SENTENCES, SPLIT],
        getSmartSpacingStats(root).longParagraphOutcomes);
  });

  test('keeps citations with the sentence before them', () => {
    // Intl.Segmenter starts a new sentence at "[Note]" in both, but only the
    // one that isn't a superscript is a real sentence.
    const sentences = getSentences(4).join(' ');
    const root = createRoot(
        `<p>${sentences} <sup>[Note]</sup></p>` +
        `<p>${sentences} [Note]</p>`);

    assertDeepEquals(
        [TOO_FEW_SENTENCES, SPLIT],
        getSmartSpacingStats(root).longParagraphOutcomes);
  });

  suite('scoring', () => {
    // 11 words each, so 6 of them make a long paragraph.
    const DOLPHINS =
        'Dolphins hunt small fish in large pods along the warm coast.';
    const VOLCANOES =
        'Volcanoes erupt hot lava and ash over the steep mountain slopes.';
    const CALVES =
        'Dolphins swim with young calves in pods near the warm coast.';
    // Short paragraphs that spread "the" across the page, so it isn't treated
    // as a topic word.
    const FILLER = '<p>The weather was nice.</p>'.repeat(3);

    // Returns an 11-word sentence whose words aren't used anywhere else, except
    // for `first` and `last` if given.
    function getUniqueSentence(
        id: number,
        {first, last}: {first?: string, last?: string} = {}): string {
      const words = Array.from({length: 9}, (_, word) => `s${id}w${word}`);
      return `${first ?? `S${id}`} ${words.join(' ')} ${last ?? `e${id}`}.`;
    }

    test('splits where the topic changes', () => {
      const root = createRoot(
          `<p>${Array(3).fill(DOLPHINS).join(' ')} ` +
          `${Array(3).fill(VOLCANOES).join(' ')}</p>${FILLER}`);

      const stats = getSmartSpacingStats(root);
      assertDeepEquals([SPLIT], stats.longParagraphOutcomes);
      assertDeepEquals([1], stats.breakScores);
      assertEquals(1, stats.scoredParagraphs);
      assertEquals(0, stats.noSignalParagraphs);
    });

    test('ignores words spread across the page', () => {
      // "the" is in every sentence, but it's also spread across the page, so it
      // weighs 0 and every boundary scores the same.
      const sentences = Array.from(
          {length: 6}, (_, id) => getUniqueSentence(id, {last: 'the'}));
      const root = createRoot(`<p>${sentences.join(' ')}</p>${FILLER}`);

      const stats = getSmartSpacingStats(root);
      assertEquals(1, stats.scoredParagraphs);
      assertEquals(1, stats.noSignalParagraphs);
    });

    test('matches words regardless of capitalization', () => {
      // Every word is used once except "pods" and "Pods". They only weigh
      // anything, and give the boundaries different scores, if they're
      // treated as the same word.
      const sentences =
          Array.from({length: 6}, (_, id) => getUniqueSentence(id));
      sentences[0] = getUniqueSentence(0, {last: 'pods'});
      sentences[3] = getUniqueSentence(3, {first: 'Pods'});
      const root = createRoot(`<p>${sentences.join(' ')}</p>${FILLER}`);

      const stats = getSmartSpacingStats(root);
      assertEquals(1, stats.scoredParagraphs);
      assertEquals(0, stats.noSignalParagraphs);
    });

    test('only compares 3 sentences on each side of a boundary', () => {
      // "pods" is only shared by the first and last sentences, which are never
      // within 3 sentences of the same boundary, so every boundary scores the
      // same.
      const sentences =
          Array.from({length: 8}, (_, id) => getUniqueSentence(id));
      sentences[0] = getUniqueSentence(0, {last: 'pods'});
      sentences[7] = getUniqueSentence(7, {last: 'pods'});
      const root = createRoot(`<p>${sentences.join(' ')}</p>${FILLER}`);

      const stats = getSmartSpacingStats(root);
      assertEquals(1, stats.scoredParagraphs);
      assertEquals(1, stats.noSignalParagraphs);
    });

    test('leaves a paragraph on one topic unsplit', () => {
      const root = createRoot(
          `<p>${Array(3).fill(`${DOLPHINS} ${CALVES}`).join(' ')}</p>` +
          FILLER);

      const stats = getSmartSpacingStats(root);
      assertDeepEquals([NO_STRONG_BREAK], stats.longParagraphOutcomes);
      assertDeepEquals([], stats.breakScores);
      assertEquals(0, stats.noSignalParagraphs);
    });

    test('splits evenly by size when every boundary scores the same', () => {
      // On a 1-paragraph page every word weighs 0, so every boundary scores 1,
      // even where the topic changes, and the tie is settled toward the middle.
      const root = createRoot(
          `<p>${Array(3).fill(DOLPHINS).join(' ')} ` +
          `${Array(3).fill(VOLCANOES).join(' ')}</p>`);

      const stats = getSmartSpacingStats(root);
      assertDeepEquals([SPLIT], stats.longParagraphOutcomes);
      assertDeepEquals([1], stats.breakScores);
      assertEquals(1, stats.scoredParagraphs);
      assertEquals(1, stats.noSignalParagraphs);
    });

    test('counts the words and sentences in each chunk', () => {
      const root = createRoot(
          // A long paragraph that can't be split is one oversized chunk.
          `<p>${LONG_TEXT}</p>` +
          `<p>${Array(3).fill(DOLPHINS).join(' ')} ` +
          `${Array(3).fill(VOLCANOES).join(' ')}</p>${FILLER}`);

      const stats = getSmartSpacingStats(root);
      assertDeepEquals([SINGLE_SENTENCE, SPLIT], stats.longParagraphOutcomes);
      assertDeepEquals([61, 33, 33], stats.chunks.wordCounts);
      assertDeepEquals([1, 3, 3], stats.chunks.sentenceCounts);
      assertEquals(1, stats.oversizedChunks);
    });

    test('logs a score for each break', () => {
      // 12 sentences of 16 words need 3 breaks to fit the word limit.
      const root = createRoot(`<p>${getSentences(12).join(' ')}</p>`);

      const stats = getSmartSpacingStats(root);
      assertDeepEquals([SPLIT], stats.longParagraphOutcomes);
      assertDeepEquals([1, 1, 1], stats.breakScores);
    });
  });

  test('does not change the content', () => {
    const html = `<p>${LONG_TEXT}</p><blockquote>${LONG_TEXT}</blockquote>`;
    const root = createRoot(html);

    getSmartSpacingStats(root);

    assertEquals(html, root.innerHTML);
  });
});
