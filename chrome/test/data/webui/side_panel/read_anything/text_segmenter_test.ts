// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import {groupOpeningPunctuationWithNextSentence, textEndsWithOpeningPunctuation, TextSegmenter} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertDeepEquals, assertEquals, assertNull} from 'chrome-untrusted://webui-test/chai_assert.js';

import {setupTestEnvironment} from './common.js';
import type {TestAudioBrowserProxy} from './test_audio_browser_proxy.js';

suite('TextSegmenter', () => {
  let audioBrowserProxy: TestAudioBrowserProxy;

  setup(() => {
    audioBrowserProxy = setupTestEnvironment().audioBrowserProxy;
  });

  test('textEndsWithOpeningPunctuation', () => {
    assertNull(textEndsWithOpeningPunctuation(' '));
    assertNull(textEndsWithOpeningPunctuation('how()'));
    assertEquals('[', textEndsWithOpeningPunctuation('[')![0]);
    assertEquals('[', textEndsWithOpeningPunctuation('hello[')![0]);
    assertEquals('{', textEndsWithOpeningPunctuation('goodbye{')![0]);
    assertEquals('<', textEndsWithOpeningPunctuation('where?<')![0]);
    assertEquals('(', textEndsWithOpeningPunctuation('why(')![0]);
    assertEquals('((', textEndsWithOpeningPunctuation('when((')![0]);
  });

  test(
      'groupOpeningPunctuationWithNextSentence moves opening punctuation',
      () => {
        assertDeepEquals(
            [
              {text: 'Hello', index: 0},
              {text: '(Goodbye)', index: 5},
            ],
            groupOpeningPunctuationWithNextSentence([
              {text: 'Hello(', index: 0},
              {text: 'Goodbye)', index: 6},
            ]));

        assertDeepEquals(
            [
              {text: 'First. ', index: 0},
              {text: '[[Second]]', index: 7},
              {text: ' Third.', index: 17},
            ],
            groupOpeningPunctuationWithNextSentence([
              {text: 'First. [[', index: 0},
              {text: 'Second]]', index: 9},
              {text: ' Third.', index: 17},
            ]));
      });

  test(
      'groupOpeningPunctuationWithNextSentence leaves other sentences as-is',
      () => {
        assertDeepEquals(
            [
              {text: 'First sentence. ', index: 0},
              {text: 'Second sentence.', index: 16},
            ],
            groupOpeningPunctuationWithNextSentence([
              {text: 'First sentence. ', index: 0},
              {text: 'Second sentence.', index: 16},
            ]));

        // Trailing opening punctuation on the last sentence has no next
        // sentence to attach to and is stripped.
        assertDeepEquals(
            [{text: 'Trailing', index: 0}],
            groupOpeningPunctuationWithNextSentence([
              {text: 'Trailing(', index: 0},
            ]));
      });

  test('getWordCount returns expected word count', () => {
    const segmenter = TextSegmenter.getInstance();
    assertEquals(0, segmenter.getWordCount(''));
    assertEquals(0, segmenter.getWordCount(' '));
    assertEquals(0, segmenter.getWordCount('.'));
    assertEquals(0, segmenter.getWordCount(', .'));
    assertEquals(4, segmenter.getWordCount(', heels, nails, blade , mascara'));
    assertEquals(5, segmenter.getWordCount('ready for my napalm era'));
    assertEquals(8, segmenter.getWordCount('do-re-mi-fa-so-la-ti-do'));
    assertEquals(5, segmenter.getWordCount('Nothing but the truth now'));
    assertEquals(
        8, segmenter.getWordCount('Nothing but the\nproof of\n what I am'));
    assertEquals(1, segmenter.getWordCount('TheworstofwhatIcamefrom'));
    assertEquals(
        4,
        segmenter.getWordCount(
            'patterns           I\'m ashamed\n\n\n\n\n\n   of'));
  });

  // The purpose of this test is intended to verify that
  // textSegmenter.updateLanguage is being used correctly, rather than
  // testing the lower level segmentation rules.
  test('updateLanguage', () => {
    // In Greek, ';' is interpreted as a question mark.
    const text = 'Πού είσαι; Είμαι στο σπίτι.';
    const textSegmenter = TextSegmenter.getInstance();

    audioBrowserProxy.baseLanguageForSpeech = 'en-us';
    textSegmenter.updateLanguage();
    assertEquals(1, textSegmenter.getSentences(text).length);

    audioBrowserProxy.baseLanguageForSpeech = 'el';
    textSegmenter.updateLanguage();
    assertEquals(2, textSegmenter.getSentences(text).length);

    audioBrowserProxy.baseLanguageForSpeech = 'fr-fr';
    textSegmenter.updateLanguage();
    assertEquals(1, textSegmenter.getSentences(text).length);
  });

  test('languageChanged event triggers updateLanguage', () => {
    // In Greek, ';' is interpreted as a question mark.
    const text = 'Πού είσαι; Είμαι στο σπίτι.';
    const textSegmenter = TextSegmenter.getInstance();

    audioBrowserProxy.baseLanguageForSpeech = 'en-us';
    audioBrowserProxy.languageChanged.callListeners();
    assertEquals(1, textSegmenter.getSentences(text).length);

    audioBrowserProxy.baseLanguageForSpeech = 'el';
    audioBrowserProxy.languageChanged.callListeners();
    assertEquals(2, textSegmenter.getSentences(text).length);

    audioBrowserProxy.baseLanguageForSpeech = 'fr-fr';
    audioBrowserProxy.languageChanged.callListeners();
    assertEquals(1, textSegmenter.getSentences(text).length);
  });

  test('getSentences', () => {
    const textSegmenter = TextSegmenter.getInstance();

    const sentence1 = 'I don\'t think you\'re ready for the takedown. ';
    const sentence2 =
        'Break you into peices in the world of pain \'cause you\'re all ' +
        'the same. ';
    const sentence3 = 'Yeah, it\'s a takedown.';
    const text = sentence1 + sentence2 + sentence3;
    const sentences = textSegmenter.getSentences(text);

    assertEquals(3, sentences.length);
    assertEquals(sentence1, sentences[0]!.text);
    assertEquals(0, sentences[0]!.index);

    assertEquals(sentence2, sentences[1]!.text);
    assertEquals(sentence1.length, sentences[1]!.index);

    assertEquals(sentence3, sentences[2]!.text);
    assertEquals(sentence1.length + sentence2.length, sentences[2]!.index);
  });

  test('getSentences in scriptio continua language', () => {
    const textSegmenter = TextSegmenter.getInstance();
    audioBrowserProxy.baseLanguageForSpeech = 'jp';
    textSegmenter.updateLanguage();

    const sentence1 = '市場に行ってフルーツをたくさん買ったよ？';
    const sentence2 = 'すごく美味しいよ。';
    const text = sentence1 + sentence2;
    const sentences = textSegmenter.getSentences(text);

    assertEquals(2, sentences.length);
    assertEquals(sentence1, sentences[0]!.text);
    assertEquals(0, sentences[0]!.index);

    assertEquals(sentence2, sentences[1]!.text);
    assertEquals(sentence1.length, sentences[1]!.index);
  });

  test('getNextWordEnd', () => {
    const textSegmenter = TextSegmenter.getInstance();
    const word1 = 'onomatopoeia';
    const word2 = 'party';
    const text = word1 + ' ' + word2;
    const endIndex = textSegmenter.getNextWordEnd(text);
    assertEquals(word1.length, endIndex);
    assertEquals(word1, text.slice(0, endIndex));
  });

  test('getNextWordEnd only one word', () => {
    const textSegmenter = TextSegmenter.getInstance();
    const text = 'happiness';
    const endIndex = textSegmenter.getNextWordEnd(text);
    assertEquals(text.length, endIndex);
    assertEquals(text, text.slice(0, endIndex));
  });

  test('getNextWordEnd with text beginning with non-words', () => {
    const textSegmenter = TextSegmenter.getInstance();
    const nonWordText = '... \ ? ';
    const word = 'axolotl';
    const text = nonWordText + word;
    const endIndex = textSegmenter.getNextWordEnd(text);
    assertEquals(text.length, endIndex);
    assertEquals(text, text.slice(0, endIndex));
  });

  test('getSentenceEnd', () => {
    const textSegmenter = TextSegmenter.getInstance();
    const sentence1 = 'First sentence. ';
    const sentence2 = 'Second sentence. ';
    const sentence3 = 'Third sentence.';
    const text = sentence1 + sentence2 + sentence3;
    const endIndex = textSegmenter.getSentenceEnd(text);
    assertEquals(sentence1.length, endIndex);
    assertEquals(sentence1, text.slice(0, endIndex));
  });

  test('getSentenceEnd only one sentence', () => {
    const textSegmenter = TextSegmenter.getInstance();
    const text = 'Only one sentence.';
    const endIndex = textSegmenter.getSentenceEnd(text);
    assertEquals(text.length, endIndex);
    assertEquals(text, text.slice(0, endIndex));
  });

  test('getSentenceEnd empty string', () => {
    const textSegmenter = TextSegmenter.getInstance();
    assertEquals(0, textSegmenter.getSentenceEnd(''));
  });

  test('getSentenceEnd without ending punctuation', () => {
    const textSegmenter = TextSegmenter.getInstance();
    const text = 'just some words without punctuation';
    assertEquals(text.length, textSegmenter.getSentenceEnd(text));
  });

  test('getSentenceEnd with newline', () => {
    const textSegmenter = TextSegmenter.getInstance();
    const line1 = 'First line\n';
    const line2 = 'Second line';
    const text = line1 + line2;
    const endIndex = textSegmenter.getSentenceEnd(text);
    assertEquals(line1.length, endIndex);
    assertEquals(line1, text.slice(0, endIndex));
  });

  test('getLastWordStart', () => {
    const textSegmenter = TextSegmenter.getInstance();
    const text = 'Hello there wor';
    assertEquals(text.indexOf('wor'), textSegmenter.getLastWordStart(text));
  });

  test('getLastWordStart with trailing punctuation and whitespace', () => {
    const textSegmenter = TextSegmenter.getInstance();
    const text = 'Hello there world. ';
    assertEquals(text.indexOf('world'), textSegmenter.getLastWordStart(text));
  });

  test('getLastWordStart without words', () => {
    const textSegmenter = TextSegmenter.getInstance();
    assertEquals(0, textSegmenter.getLastWordStart(''));
    assertEquals(0, textSegmenter.getLastWordStart('... !'));
  });
});
