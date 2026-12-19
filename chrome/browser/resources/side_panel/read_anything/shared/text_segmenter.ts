// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {AudioBrowserProxy} from '../read_aloud/audio_browser_proxy.js';
import {AudioBrowserProxyImpl} from '../read_aloud/audio_browser_proxy.js';

// Represents a textual sentence.
export interface Sentence {
  text: string;
  index: number;
}

// A word and where it starts in the segmented text.
export interface Word {
  text: string;
  index: number;
}

// When the text of several nodes is combined into one string to find
// sentences, startOffset is where this node's text begins in that string. For
// example, combining "Hello " and "world." gives the second node a startOffset
// of 6.
export interface OffsetByNode<T> {
  node: T;
  startOffset: number;
}

// Text combined from several nodes, and where each node's text starts in it.
export interface JoinedText<T> {
  text: string;
  nodeOffsets: Array<OffsetByNode<T>>;
}

// Opening punctuation that a sentence shouldn't end on if there's a sentence
// after it, so sentence breaks don't split between it and the text it opens.
const OPENING_PUNCTUATION_CHARACTERS_REGEX: RegExp = /[({<[]+$/;

// If the given text ends with opening punctuation.
export function textEndsWithOpeningPunctuation(text: string): RegExpMatchArray|
    null {
  return text.match(OPENING_PUNCTUATION_CHARACTERS_REGEX);
}

// Adjusts sentences where the rules for Intl.Segmenter don't quite match
// what is needed for Reading mode.
// e.g. Intl.Segmenter will segment "Hello(Goodbye)" into "Hello("
// and "goodbye)" but for read aloud (especially sentence highlighting), it
// makes more sense for the trailing parenthesis to be grouped later such
// that the sentences are "Hello" and "(goodbye)".
export function groupOpeningPunctuationWithNextSentence(
    initialSentences: Sentence[]): Sentence[] {
  const finalSentences: Sentence[] = [];

  for (let i = 0; i < initialSentences.length; i++) {
    const sentence = initialSentences[i];
    if (!sentence) {
      continue;
    }

    // If there's a sentence that ends with opening punctuation and there's
    // another sentence after it, group the opening punctuation with the
    // next sentence instead.
    const match = textEndsWithOpeningPunctuation(sentence.text);
    if (match) {
      const openingPunctuation = match[0];
      const openingPunctuationLength = openingPunctuation.length;
      sentence.text = sentence.text.slice(0, -openingPunctuationLength);
      if (i + 1 < initialSentences.length && initialSentences[i + 1]) {
        initialSentences[i + 1]!.text =
            `${openingPunctuation}${initialSentences[i + 1]!.text}`;
        initialSentences[i + 1]!.index -= openingPunctuationLength;
      }
    }
    finalSentences.push({text: sentence.text, index: sentence.index});
  }

  // TODO: crbug.com/440400392- Filter out "sentences" that are just
  // punctuation.
  return finalSentences;
}

// Intl.Segmenter tends to group superscripts, particularly citations, with the
// next sentence instead of the sentence they end. e.g.
// This is a fact.^[1] And this is another fact.
// is segmented as "This is a fact." and "[1] And this is another fact."
// Moves superscripts at the start of a sentence to the end of the previous
// sentence, using `isSuperscript` and `getText` to check each node in
// `joinedText`. Sentences that were only superscripts are removed. Updates the
// text of the given `sentences` in place.
export function groupSuperscriptsWithPreviousSentence<T>(
    sentences: Sentence[], joinedText: JoinedText<T>,
    isSuperscript: (node: T) => boolean,
    getText: (node: T) => string): Sentence[] {
  const {text, nodeOffsets} = joinedText;
  const result: Sentence[] = [];
  // The first node that doesn't end before the previous sentence, so searches
  // for the nodes in a sentence don't start from the beginning each time.
  let nodeIndex = 0;
  // The previous sentence, which may still grow to include superscripts from
  // the start of the current sentence.
  let previousSentence: Sentence|null = null;

  for (const sentence of sentences) {
    let currentSentence: Sentence|null = sentence;
    if (previousSentence) {
      // Skip nodes that end before the previous sentence starts.
      while (nodeIndex < nodeOffsets.length) {
        const offsetByNode = nodeOffsets[nodeIndex];
        if (!offsetByNode ||
            offsetByNode.startOffset + getText(offsetByNode.node).length >
                previousSentence.index) {
          break;
        }
        nodeIndex++;
      }
      currentSentence = mergeLeadingSuperscripts(
          currentSentence, previousSentence, text, nodeOffsets, nodeIndex,
          isSuperscript, getText);
      result.push(previousSentence);
    }
    previousSentence = currentSentence;
  }
  if (previousSentence) {
    result.push(previousSentence);
  }
  return result;
}

// Moves superscripts at the start of `currentSentence` into
// `previousSentence`, repeating until the current sentence no longer starts
// with one. Returns the rest of the current sentence, or null if it was only
// superscripts.
function mergeLeadingSuperscripts<T>(
    currentSentence: Sentence, previousSentence: Sentence, text: string,
    nodeOffsets: Array<OffsetByNode<T>>, startNodeIndex: number,
    isSuperscript: (node: T) => boolean,
    getText: (node: T) => string): Sentence|null {
  let remainingSentence: Sentence|null = currentSentence;
  while (remainingSentence) {
    const nodes: Array<OffsetByNode<T>> = findNodesForSentence(
        remainingSentence, nodeOffsets, startNodeIndex, getText);
    // Stop if the sentence doesn't start with a superscript.
    const firstNode = nodes[0];
    if (!firstNode || !isSuperscript(firstNode.node)) {
      break;
    }

    const nextSentence: Sentence|null = moveSuperscriptsToPrecedingSentence(
        nodes, text, remainingSentence, previousSentence, isSuperscript,
        getText);
    // If the sentence didn't change, the superscripts couldn't be moved.
    if (nextSentence === remainingSentence) {
      break;
    }
    remainingSentence = nextSentence;
  }
  return remainingSentence;
}

// Moves the first superscript in `nodes`, which start `currentSentence`, to
// the end of `previousSentence`. Returns the rest of `currentSentence`, the
// same `currentSentence` if nothing was moved, or null if it was only the
// superscript.
// TODO(crbug.com/594475287): Rename to
// moveFirstSuperscriptToPreviousSentence(), since this only moves one
// superscript.
function moveSuperscriptsToPrecedingSentence<T>(
    nodes: Array<OffsetByNode<T>>, text: string, currentSentence: Sentence,
    previousSentence: Sentence, isSuperscript: (node: T) => boolean,
    getText: (node: T) => string): Sentence|null {
  // Find the first superscript node that has non-empty text.
  let superscriptText = '';
  for (const {node} of nodes) {
    if (!isSuperscript(node)) {
      break;
    }
    superscriptText = getText(node).trim();
    if (superscriptText) {
      break;
    }
  }

  if (!superscriptText) {
    return currentSentence;
  }

  let superscriptStartIndex: number =
      currentSentence.text.indexOf(superscriptText);
  if (superscriptStartIndex === -1 ||
      currentSentence.text.substring(0, superscriptStartIndex).trim() !== '') {
    const superscriptIndexInBothSentences: number =
        (previousSentence.text + currentSentence.text).indexOf(superscriptText);
    if (superscriptIndexInBothSentences <= 0) {
      // This isn't a sentence that starts with a superscript, or there's
      // text before the superscript that shouldn't be merged with the current
      // block of superscript text.
      return currentSentence;
    }
    superscriptStartIndex =
        superscriptIndexInBothSentences - previousSentence.text.length;
  }

  // The sentence starts with a superscript. Merge it with the previous
  // sentence.
  const superscriptEndIndex = superscriptStartIndex + superscriptText.length;
  if (superscriptEndIndex <= 0) {
    return currentSentence;
  }

  // Update the previous sentence to contain the superscript.
  const endOfSuperscriptInSentenceIndex =
      currentSentence.index + superscriptEndIndex;
  previousSentence.text =
      text.substring(previousSentence.index, endOfSuperscriptInSentenceIndex);

  const remainder = currentSentence.text.substring(superscriptEndIndex);
  if (remainder.trim().length > 0) {
    return {
      text: remainder,
      index: currentSentence.index + superscriptEndIndex,
    };
  }
  return null;
}

// Returns the nodes that overlap `sentence`. Nodes before `startNodeIndex` must
// end before the sentence starts.
function findNodesForSentence<T>(
    sentence: Sentence, nodeOffsets: Array<OffsetByNode<T>>,
    startNodeIndex: number,
    getText: (node: T) => string): Array<OffsetByNode<T>> {
  const sentenceStart = sentence.index;
  const sentenceEnd = sentence.index + sentence.text.length;
  const nodes: Array<OffsetByNode<T>> = [];
  for (let i = startNodeIndex; i < nodeOffsets.length; i++) {
    const offsetByNode = nodeOffsets[i];
    if (!offsetByNode) {
      break;
    }
    const nodeEndOffset =
        offsetByNode.startOffset + getText(offsetByNode.node).length;
    if (offsetByNode.startOffset >= sentenceEnd) {
      break;
    }
    if (nodeEndOffset <= sentenceStart) {
      continue;
    }
    nodes.push(offsetByNode);
  }
  return nodes;
}

// Wrapper class for Intl.Segmenter that manages Intl.Segmenter instances to
// be used to segment text.
export class TextSegmenter {
  private audioBrowserProxy_: AudioBrowserProxy =
      AudioBrowserProxyImpl.getInstance();
  private wordSegmenter_: Intl.Segmenter =
      new Intl.Segmenter(undefined, {granularity: 'word'});
  private sentenceSegmenter_: Intl.Segmenter =
      new Intl.Segmenter(undefined, {granularity: 'sentence'});

  constructor() {
    // If no language code has been provided, Intl.Segmenter will use the system
    // default language.
    this.updateLanguage();
    this.audioBrowserProxy_.languageChanged.addListener(
        this.updateLanguage.bind(this));
  }

  updateLanguage() {
    const lang = this.audioBrowserProxy_.getBaseLanguageForSpeech();
    // The try-catch is needed because Intl.Segmenter throws an error if the
    // language code is not well-formed.
    try {
      this.wordSegmenter_ = new Intl.Segmenter(lang, {granularity: 'word'});
      this.sentenceSegmenter_ =
          new Intl.Segmenter(lang, {granularity: 'sentence'});
    } catch {
      this.wordSegmenter_ =
          new Intl.Segmenter(undefined, {granularity: 'word'});
      this.sentenceSegmenter_ =
          new Intl.Segmenter(undefined, {granularity: 'sentence'});
    }
  }

  // Returns the words in `text` and where each one starts, without spaces or
  // punctuation.
  getWords(text: string): Word[] {
    return Array.from(this.wordSegmenter_.segment(text))
        .filter(segment => segment.isWordLike)
        .map(segment => ({text: segment.segment, index: segment.index}));
  }

  getWordCount(text: string): number {
    return this.getWords(text).length;
  }


  // Returns the end index of the first word in the given segment of text.
  // If there are no words, returns 0.
  getNextWordEnd(text: string): number {
    try {
      const segments = this.wordSegmenter_.segment(text);
      for (const segment of segments) {
        if (segment.isWordLike) {
          return segment.index + segment.segment.length;
        }
      }
    } catch (e) {
      // Intl.Segmenter may throw an error for invalid locales.
    }
    return 0;
  }

  // Returns the start index of the last word in the given segment of text.
  // If there are no words, returns 0.
  getLastWordStart(text: string): number {
    try {
      const segments = Array.from(this.wordSegmenter_.segment(text));
      for (let i = segments.length - 1; i >= 0; i--) {
        if (segments[i]?.isWordLike) {
          return segments[i]!.index;
        }
      }
    } catch (e) {
      // Intl.Segmenter may throw an error for invalid locales.
    }
    return 0;
  }

  // Returns the sentences in the given text as split by Intl.Segmenter. See
  // groupOpeningPunctuationWithNextSentence() for an adjustment on top.
  getSentences(text: string): Sentence[] {
    return Array.from(
        this.sentenceSegmenter_.segment(text),
        segment => ({text: segment.segment, index: segment.index}));
  }

  // Returns the end index of the first sentence in the given segment of text.
  // If there are no sentences, returns the length of the input text.
  getSentenceEnd(inputText: string): number {
    try {
      const segments = Array.from(this.sentenceSegmenter_.segment(inputText));
      if (segments.length > 1) {
        // The starting index of the second sentence, i.e. the end index of the
        // first sentence.
        return segments[1]!.index;
      }
      return inputText.length;
    } catch (e) {
      // Intl.Segmenter may throw an error for invalid locales.
      return inputText.length;
    }
  }

  static getInstance(): TextSegmenter {
    return instance || (instance = new TextSegmenter());
  }

  static setInstance(obj: TextSegmenter) {
    instance = obj;
  }
}

let instance: TextSegmenter|null = null;
