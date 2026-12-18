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

const {SINGLE_SENTENCE, TOO_FEW_SENTENCES} =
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
        [SINGLE_SENTENCE, TOO_FEW_SENTENCES, TOO_FEW_SENTENCES],
        getSmartSpacingStats(root).longParagraphOutcomes);
  });

  test('keeps citations with the sentence before them', () => {
    // Intl.Segmenter starts a new sentence at "[Note]" in both, but only the
    // one that isn't a superscript is a real sentence.
    const sentences = getSentences(4).join(' ');
    const root = createRoot(
        `<p>${sentences} <sup>[Note]</sup></p>` +
        `<p>${sentences} [Note]</p>`);

    // Paragraphs with more than 4 sentences have no outcome yet.
    const stats = getSmartSpacingStats(root);
    assertEquals(2, stats.longParagraphs);
    assertDeepEquals([TOO_FEW_SENTENCES], stats.longParagraphOutcomes);
  });

  test('does not change the content', () => {
    const html = `<p>${LONG_TEXT}</p><blockquote>${LONG_TEXT}</blockquote>`;
    const root = createRoot(html);

    getSmartSpacingStats(root);

    assertEquals(html, root.innerHTML);
  });
});
