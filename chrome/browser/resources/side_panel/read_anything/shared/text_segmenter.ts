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

  getWordCount(text: string): number {
    return Array.from(this.wordSegmenter_.segment(text))
        .filter(segment => segment.isWordLike)
        .length;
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
