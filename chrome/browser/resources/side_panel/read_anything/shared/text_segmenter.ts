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

  // Returns the sentences in the given text as split by Intl.Segmenter, without
  // any read aloud specific adjustments.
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
