// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
import {ContentPositionSource, HighlightGranularity, MAX_SPEECH_LENGTH, ReadAloudHighlighter, ReadAloudNode, ReadAloudSettingsChange} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import type {NodeStore, Segment, SpeechController, VoiceLanguageController, WordBoundaries} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertDeepEquals, assertEquals, assertFalse, assertGE, assertGT, assertNotEquals, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {MockTimer} from 'chrome-untrusted://webui-test/mock_timer.js';

import {assertHtml, createSpeechErrorEvent, createSpeechSynthesisVoice, createWordBoundaryEvent, getSpokenText, onPlayPauseToggle, playWithMockTimer, setContent, setupTestEnvironment} from './common.js';
import type {TestAudioBrowserProxy} from './test_audio_browser_proxy.js';
import type {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';
import type {TestReadAloudModel} from './test_read_aloud_model.js';
import type {TestSpeechBrowserProxy} from './test_speech_browser_proxy.js';
import type {TestVisualBrowserProxy} from './test_visual_browser_proxy.js';

suite('SpeechController', () => {
  let audioBrowserProxy: TestAudioBrowserProxy;
  let speech: TestSpeechBrowserProxy;
  let visualBrowserProxy: TestVisualBrowserProxy;
  let speechController: SpeechController;
  let isSpeechActiveChanged: boolean;
  let isAudioCurrentlyPlayingChanged: boolean;
  let onPreviewVoicePlaying: boolean;
  let onEngineStateChange: boolean;
  let onPlayingFromPosition: boolean;
  let metrics: TestMetricsBrowserProxy;
  let wordBoundaries: WordBoundaries;
  let nodeStore: NodeStore;
  let highlighter: ReadAloudHighlighter;
  let voiceLanguageController: VoiceLanguageController;
  let readAloudModel: TestReadAloudModel;

  function togglePlayPause(text: string): HTMLElement {
    return onPlayPauseToggle(text, readAloudModel);
  }

  function addWordBoundaryListener(
      onWordBoundary: (segments: Segment[]) => void) {
    speechController.addListener({
      onWordBoundary,
      onIsSpeechActiveChange() {},
      onIsAudioCurrentlyPlayingChange() {},
      onEngineStateChange() {},
      onPreviewVoicePlaying() {},
      onPlayingFromSelection() {},
    });
  }

  // Starts speech and makes the model return a highlight for the first word.
  function playWithWordHighlight(text: string) {
    togglePlayPause(text);
    const node = readAloudModel.getCurrentTextSegments()[0]!.node;
    const highlights: Segment[] = [{node, start: 0, length: 3}];
    readAloudModel.setHighlightForCurrentSegmentIndex(highlights);
    readAloudModel.resetResolver('getHighlightForCurrentSegmentIndex');
    return {spoken: speech.getArgs('speak')[0], highlights};
  }

  setup(() => {
    const result = setupTestEnvironment();
    audioBrowserProxy = result.audioBrowserProxy;
    speech = result.speech;
    visualBrowserProxy = result.visualBrowserProxy;
    metrics = result.metrics;
    readAloudModel = result.readAloudModel;
    voiceLanguageController = result.voiceLanguageController;
    nodeStore = result.nodeStore;
    wordBoundaries = result.wordBoundaries;
    highlighter = result.highlighter;
    speechController = result.speechController;

    readAloudModel.setInitialized(true);
    speech.setVoices(
        [createSpeechSynthesisVoice({lang: 'en', name: 'Google Alpaca'})]);
    voiceLanguageController.setUserPreferredVoice(
        createSpeechSynthesisVoice({lang: 'en', name: 'Google Alpaca'}));

    isSpeechActiveChanged = false;
    isAudioCurrentlyPlayingChanged = false;
    onPreviewVoicePlaying = false;
    onEngineStateChange = false;
    onPlayingFromPosition = false;
    const speechListener = {
      onIsSpeechActiveChange() {
        isSpeechActiveChanged = true;
      },

      onIsAudioCurrentlyPlayingChange() {
        isAudioCurrentlyPlayingChanged = true;
      },

      onEngineStateChange() {
        onEngineStateChange = true;
      },

      onPreviewVoicePlaying() {
        onPreviewVoicePlaying = true;
      },

      onPlayingFromSelection() {
        onPlayingFromPosition = true;
      },

      onWordBoundary() {},
    };
    speechController.addListener(speechListener);
    speech.reset();
    audioBrowserProxy.reset();
  });

  test('isPausedFromButton', () => {
    assertFalse(speechController.isPausedFromButton());

    togglePlayPause('No matter how many times');
    togglePlayPause('No matter how many times');

    assertTrue(speechController.isPausedFromButton());
  });

  test('pause source is not updated if already paused', () => {
    assertFalse(speechController.isPausedFromButton());

    togglePlayPause('No matter how many times');
    togglePlayPause('No matter how many times');
    assertTrue(speechController.isPausedFromButton());

    speechController.previewVoice(null);
    assertTrue(speechController.isPausedFromButton());
  });

  test('isTemporaryPause', () => {
    assertFalse(speechController.isTemporaryPause());

    togglePlayPause('No matter how many times');
    togglePlayPause('No matter how many times');
    assertFalse(speechController.isTemporaryPause());

    togglePlayPause('No matter how many times');
    speechController.previewVoice(null);
    assertTrue(speechController.isTemporaryPause());
  });

  test('previewVoice stops speech', () => {
    togglePlayPause('Grew up in the French court');

    speechController.previewVoice(null);

    assertFalse(onPreviewVoicePlaying);
    assertFalse(speechController.isSpeechActive());
    assertFalse(speechController.isAudioCurrentlyPlaying());
    assertFalse(speechController.isPausedFromButton());
    assertTrue(speechController.isTemporaryPause());
  });

  test('previewVoice plays preview with voice', () => {
    const voice = createSpeechSynthesisVoice({lang: 'yue', name: 'August'});
    speechController.previewVoice(voice);
    assertEquals(1, speech.getCallCount('speak'));
  });

  test('previewVoice sets preview voice playing', async () => {
    const voice = createSpeechSynthesisVoice({lang: 'yue', name: 'November'});

    speechController.previewVoice(voice);
    assertFalse(onPreviewVoicePlaying);

    const spoken = await speech.whenCalled('speak');
    spoken.onstart(new SpeechSynthesisEvent('type', {utterance: spoken}));
    assertTrue(onPreviewVoicePlaying);
    assertEquals(voice, speechController.getPreviewVoicePlaying());

    onPreviewVoicePlaying = false;
    spoken.onend();
    assertTrue(onPreviewVoicePlaying);
    assertFalse(!!speechController.getPreviewVoicePlaying());
  });

  test('previewVoice start sets engine loaded', async () => {
    const voice = createSpeechSynthesisVoice({lang: 'ko', name: 'December'});

    speechController.previewVoice(voice);
    const spoken = await speech.whenCalled('speak');
    assertTrue(onEngineStateChange);
    assertFalse(speechController.isEngineLoaded());

    onEngineStateChange = false;
    assertTrue(!!spoken.onstart, 'onstart');
    spoken.onstart(new SpeechSynthesisEvent('type', {utterance: spoken}));
    assertTrue(onEngineStateChange);
    assertTrue(speechController.isEngineLoaded());
  });

  test('onSpeechSettingsChange cancels and resumes speech if playing', () => {
    const text = 'In all the time I\'ve been by your side';
    setContent(text, readAloudModel);
    togglePlayPause(text);
    speech.reset();
    audioBrowserProxy.reset();

    speechController.onSpeechSettingsChange();

    assertTrue(isSpeechActiveChanged);
    assertFalse(speechController.isPausedFromButton());
    assertTrue(speechController.isTemporaryPause());
    assertEquals(0, speech.getCallCount('pause'));
    assertEquals(2, speech.getCallCount('cancel'));
    assertEquals(1, speech.getCallCount('speak'));
    assertEquals(0, metrics.getCallCount('recordSpeechPlaybackLengthLegacy'));
  });

  test('onSpeechSettingsChange does not resume speech if not playing', () => {
    speechController.setHasSpeechBeenTriggered(true);
    setContent('I\'ve never lost control', readAloudModel);

    speechController.onSpeechSettingsChange();

    assertFalse(isSpeechActiveChanged);
    assertFalse(speechController.isSpeechActive());
    assertFalse(speechController.isAudioCurrentlyPlaying());
    assertFalse(speechController.isPausedFromButton());
    assertFalse(speechController.isTemporaryPause());
    assertEquals(0, speech.getCallCount('pause'));
    assertEquals(1, speech.getCallCount('cancel'));
    assertEquals(0, speech.getCallCount('speak'));
    assertEquals(0, metrics.getCallCount('recordSpeechPlaybackLengthLegacy'));
  });

  test('onPlayPauseToggle updates state', () => {
    togglePlayPause('Listen up, let me tell you a story');

    assertTrue(isSpeechActiveChanged);
    assertTrue(speechController.isSpeechActive());
    assertTrue(speechController.hasSpeechBeenTriggered());
    assertFalse(speechController.isSpeechBeingRepositioned());
    assertEquals(1, metrics.getCallCount('recordNewPageWithSpeech'));
  });

  test('onPlayPauseToggle waits for engine load', async () => {
    const text = 'Sorry not sorry bout what I said';
    setContent(text, readAloudModel);

    togglePlayPause(text);
    const spoken = await speech.whenCalled('speak');
    assertTrue(onEngineStateChange);
    assertFalse(isAudioCurrentlyPlayingChanged);
    assertFalse(speechController.isEngineLoaded());
    assertFalse(speechController.isAudioCurrentlyPlaying());

    onEngineStateChange = false;
    assertTrue(!!spoken.onstart, 'onstart');
    spoken.onstart(new SpeechSynthesisEvent('type', {utterance: spoken}));
    assertTrue(onEngineStateChange);
    assertTrue(isAudioCurrentlyPlayingChanged);
    assertTrue(speechController.isEngineLoaded());
    assertTrue(speechController.isAudioCurrentlyPlaying());
  });

  test('onPlayPauseToggle uses current language and speech rate', async () => {
    const rate = 1.5;
    const lang = 'hi';
    const text = 'I\'m just tryna have some fun';
    audioBrowserProxy.speechRate = rate;
    audioBrowserProxy.baseLanguageForSpeech = lang;
    setContent(text, readAloudModel);

    togglePlayPause(text);

    const spoken = await speech.whenCalled('speak');
    assertEquals(rate, spoken.rate);
    assertEquals(lang, spoken.lang);
  });

  test('onPlayPauseToggle pauses with button click', () => {
    togglePlayPause('A story that you think');
    speech.reset();
    audioBrowserProxy.reset();
    togglePlayPause('A story that you think');

    assertTrue(isSpeechActiveChanged);
    assertFalse(speechController.isSpeechActive());
    assertFalse(speechController.isAudioCurrentlyPlaying());
    assertTrue(speechController.isPausedFromButton());
    assertFalse(speechController.isTemporaryPause());
    assertEquals(1, speech.getCallCount('pause'));
    assertEquals(0, speech.getCallCount('cancel'));
  });

  test('onPlayPauseToggle logs play session on pause', () => {
    togglePlayPause('You\'ve heard before.');
    togglePlayPause('You\'ve heard before.');

    assertEquals(1, metrics.getCallCount('recordSpeechPlaybackLengthLegacy'));
  });

  test(
      'onPlayPauseToggle resume with no word boundaries resumes speech', () => {
        togglePlayPause('We know you know our names');
        togglePlayPause('We know you know our names');
        speech.reset();
        audioBrowserProxy.reset();

        togglePlayPause('We know you know our names');

        assertEquals(1, speech.getCallCount('resume'));
        assertEquals(0, speech.getCallCount('cancel'));
      });

  test('word boundary received updates words heard', async () => {
    const textContent = 'You\'re all I can think of';
    setContent(textContent, readAloudModel);
    togglePlayPause(textContent);
    const spoken = speech.getArgs('speak')[0];

    spoken.onboundary(createWordBoundaryEvent(spoken, 0, 6));
    assertEquals(1, await metrics.whenCalled('updateWordsHeard'));

    metrics.reset();
    spoken.onboundary(createWordBoundaryEvent(spoken, 7, 3));
    assertEquals(2, await metrics.whenCalled('updateWordsHeard'));
  });

  test('words heard not updated for whitespace', async () => {
    const textContent = 'Every drop I drink up';
    setContent(textContent, readAloudModel);
    togglePlayPause(textContent);
    const spoken = speech.getArgs('speak')[0];

    spoken.onboundary(createWordBoundaryEvent(spoken, 0, 5));
    spoken.onboundary(createWordBoundaryEvent(spoken, 5, 1));

    assertEquals(1, await metrics.whenCalled('updateWordsHeard'));
  });

  test('words heard reset on clear', async () => {
    const textContent = 'You\'re my soda pop';
    setContent(textContent, readAloudModel);
    togglePlayPause(textContent);
    const spoken = speech.getArgs('speak')[0];

    spoken.onboundary(createWordBoundaryEvent(spoken, 0, 6));
    assertEquals(1, await metrics.whenCalled('updateWordsHeard'));
    metrics.reset();
    spoken.onboundary(createWordBoundaryEvent(spoken, 7, 3));
    assertEquals(2, await metrics.whenCalled('updateWordsHeard'));

    metrics.reset();
    speechController.clearReadAloudState();
    spoken.onboundary(createWordBoundaryEvent(spoken, 9, 4));
    assertEquals(1, await metrics.whenCalled('updateWordsHeard'));
  });

  test(
      'sentence end with word boundaries, does not count sentence',
      async () => {
        const textContent = 'My little soda pop';
        setContent(textContent, readAloudModel);
        togglePlayPause(textContent);
        const spoken = speech.getArgs('speak')[0];

        spoken.onboundary(createWordBoundaryEvent(spoken, 0, 2));
        assertEquals(1, await metrics.whenCalled('updateWordsHeard'));

        spoken.onend();
        assertEquals(1, await metrics.whenCalled('updateWordsHeard'));
      });

  test('sentence end with no word boundaries, counts sentence', async () => {
    const textContent = 'Cool me down, you\'re so hot';
    setContent(textContent, readAloudModel);
    togglePlayPause(textContent);
    const spoken = speech.getArgs('speak')[0];

    spoken.onend();

    assertEquals(6, await metrics.whenCalled('updateWordsHeard'));
  });

  suite('very long text', () => {
    const longSentences =
        'A kingdom of isolation, and it looks like I am the queen and the ' +
        'wind is howling like this swirling storm inside, Couldn\'t keep it ' +
        'in, heaven knows I tried, but don\'t let them in, don\'t let them ' +
        'see, be the good girl you always have to be, and conceal, don\'t ' +
        'feel, don\'t let them know.' +
        'Well, now they know, let it go, let it go, can\'t hold it back ' +
        'anymore, let it go, let it go, turn away and slam the ' +
        'door- I don\'t care what they\'re going to say, let the storm rage ' +
        'on- the cold never bothered me anyway- it\'s funny how some ' +
        'distance makes everything seem small and the fears that once ' +
        'controlled me can\'t get to me at all- it\'s time to see what I can ' +
        'do to test the limits and break through- no right no wrong no rules ' +
        'for me- I\'m free- let it go let it go I am one with the wind and ' +
        'sky let it go let it go you\'ll never see me cry- here I stand and ' +
        'here I stay- let the storm rage on';

    setup(() => {
      setContent(longSentences, readAloudModel);
    });

    test('uses max speech length', () => {
      const expectedNumSegments =
          Math.ceil(longSentences.length / MAX_SPEECH_LENGTH);

      togglePlayPause(longSentences);

      assertGT(expectedNumSegments, 0);
      for (let i = 0; i < expectedNumSegments; i++) {
        assertGE(MAX_SPEECH_LENGTH, getSpokenText(speech, i).length);
        speech.getArgs('speak')[i].onend();
      }
    });

    test('on text-too-long error smaller text segment plays', () => {
      voiceLanguageController.setUserPreferredVoice(createSpeechSynthesisVoice(
          {lang: 'en', name: 'Google Dinosaur', localService: true}));
      togglePlayPause(longSentences);
      assertEquals(longSentences, getSpokenText(speech));
      const utterance = speech.getArgs('speak')[0];
      speech.reset();
      audioBrowserProxy.reset();

      utterance.onerror(createSpeechErrorEvent(utterance, 'text-too-long'));

      assertTrue(onEngineStateChange);
      assertEquals(1, metrics.getCallCount('recordSpeechError'));
      const spoken1 = speech.getArgs('speak')[0];
      const spokenTextLength = getSpokenText(speech).length;
      assertGT(MAX_SPEECH_LENGTH, spokenTextLength);
      // When this segment is finished, we should speak the remaining text.
      speech.reset();
      audioBrowserProxy.reset();
      spoken1.onend();
      assertEquals(
          longSentences.length - spokenTextLength,
          getSpokenText(speech).length);
    });

    test('with local voice speaks full text', () => {
      voiceLanguageController.setUserPreferredVoice(createSpeechSynthesisVoice(
          {lang: 'en', name: 'Google Raccoon', localService: true}));

      togglePlayPause(longSentences);

      assertEquals(longSentences, getSpokenText(speech));
    });

    test('splits on last comma before max speech length', () => {
      const lastComma =
          longSentences.substring(0, MAX_SPEECH_LENGTH).lastIndexOf(', ');
      assertGT(lastComma, 0);

      togglePlayPause(longSentences);

      assertEquals(
          longSentences.substring(0, lastComma), getSpokenText(speech));
      assertEquals(0, readAloudModel.getCallCount('getAccessibleText'));
    });

    test('without early comma uses accessible text from model', () => {
      const text = 'my power flurries through the air into the ground- my ' +
          'soul is spiraling in frozen fractals all around and one thought ' +
          'crystallizes like an icy blast I\'m never going back- the past is ' +
          'in the past- let it go, let it go';
      assertGT(text.indexOf(', '), MAX_SPEECH_LENGTH);

      togglePlayPause(text);

      assertEquals(1, readAloudModel.getCallCount('getAccessibleText'));
      assertGE(MAX_SPEECH_LENGTH, getSpokenText(speech).length);
    });
  });

  test('stops speech on language-unavailable', async () => {
    const textContent = 'I\'m done cuz all this time';
    const pageLanguage = 'es';
    setContent(textContent, readAloudModel);
    assertNotEquals(audioBrowserProxy.defaultLanguageForSpeech, pageLanguage);
    const voice = createSpeechSynthesisVoice({lang: 'en', name: 'Google Og'});
    speech.setVoices([voice]);
    voiceLanguageController.setUserPreferredVoice(voice);
    audioBrowserProxy.baseLanguageForSpeech = pageLanguage;
    voiceLanguageController.onPageLanguageChanged();

    togglePlayPause(textContent);
    assertEquals(1, speech.getCallCount('speak'));
    const utterance = speech.getArgs('speak')[0];
    speech.reset();
    audioBrowserProxy.reset();

    utterance.onerror(
        createSpeechErrorEvent(utterance, 'language-unavailable'));

    assertTrue(onEngineStateChange);
    assertEquals(1, metrics.getCallCount('recordSpeechError'));
    assertEquals(1, speech.getCallCount('cancel'));
    assertEquals(0, speech.getCallCount('pause'));
    assertEquals(0, speech.getCallCount('speak'));
    assertEquals(
        audioBrowserProxy.getEngineErrorStopSource(),
        await metrics.whenCalled('recordSpeechStopSource'));
  });

  test('stops speech on voice-unavailable', async () => {
    const textContent = 'I\'ve been just one word';
    const pageLanguage = 'es';
    setContent(textContent, readAloudModel);
    assertNotEquals(audioBrowserProxy.defaultLanguageForSpeech, pageLanguage);
    const voice = createSpeechSynthesisVoice({lang: 'en', name: 'Google Og'});
    speech.setVoices([voice]);
    voiceLanguageController.setUserPreferredVoice(voice);
    audioBrowserProxy.baseLanguageForSpeech = pageLanguage;
    voiceLanguageController.onPageLanguageChanged();

    togglePlayPause(textContent);
    assertEquals(1, speech.getCallCount('speak'));
    const utterance = speech.getArgs('speak')[0];
    speech.reset();
    audioBrowserProxy.reset();

    utterance.onerror(createSpeechErrorEvent(utterance, 'voice-unavailable'));

    assertTrue(onEngineStateChange);
    assertEquals(1, metrics.getCallCount('recordSpeechError'));
    assertEquals(1, speech.getCallCount('cancel'));
    assertEquals(0, speech.getCallCount('pause'));
    assertEquals(0, speech.getCallCount('speak'));
    assertEquals(
        audioBrowserProxy.getEngineErrorStopSource(),
        await metrics.whenCalled('recordSpeechStopSource'));
  });

  test('invalid argument updates speech rate', () => {
    const textContent = 'In a stupid rhyme';
    const pageLanguage = 'es';
    setContent(textContent, readAloudModel);
    assertNotEquals(audioBrowserProxy.defaultLanguageForSpeech, pageLanguage);
    const voice = createSpeechSynthesisVoice({lang: 'en', name: 'Google Og'});
    speech.setVoices([voice]);
    voiceLanguageController.setUserPreferredVoice(voice);
    audioBrowserProxy.speechRate = 4;
    audioBrowserProxy.baseLanguageForSpeech = pageLanguage;
    voiceLanguageController.onPageLanguageChanged();

    togglePlayPause(textContent);
    assertEquals(1, speech.getCallCount('speak'));
    const utterance = speech.getArgs('speak')[0];
    speech.reset();
    audioBrowserProxy.reset();

    utterance.onerror(createSpeechErrorEvent(utterance, 'invalid-argument'));

    assertTrue(onEngineStateChange);
    assertEquals(1, audioBrowserProxy.speechRate);
    assertEquals(2, speech.getCallCount('cancel'));
    assertEquals(0, speech.getCallCount('pause'));
    assertEquals(1, speech.getCallCount('speak'));
    assertEquals(1, metrics.getCallCount('recordSpeechError'));
    assertEquals(0, metrics.getCallCount('recordSpeechStopSource'));
  });

  test('speech interrupt while repositioning keeps playing speech', () => {
    const textContent = 'So I picked up a pen and a microphone';
    const pageLanguage = 'es';
    setContent(textContent, readAloudModel);
    assertNotEquals(audioBrowserProxy.defaultLanguageForSpeech, pageLanguage);
    const voice = createSpeechSynthesisVoice({lang: 'en', name: 'Google Og'});
    speech.setVoices([voice]);
    voiceLanguageController.setUserPreferredVoice(voice);
    audioBrowserProxy.speechRate = 4;
    audioBrowserProxy.baseLanguageForSpeech = pageLanguage;
    voiceLanguageController.onPageLanguageChanged();

    togglePlayPause(textContent);
    assertEquals(1, speech.getCallCount('speak'));
    const utterance = speech.getArgs('speak')[0];
    utterance.onstart(new SpeechSynthesisEvent('type', {utterance: utterance}));
    speechController.onNextGranularityClick();
    speech.reset();
    audioBrowserProxy.reset();

    utterance.onerror(createSpeechErrorEvent(utterance, 'interrupted'));

    assertTrue(onEngineStateChange);
    assertTrue(speechController.isAudioCurrentlyPlaying());
    assertTrue(speechController.isSpeechActive());
    assertTrue(speechController.isSpeechBeingRepositioned());
    assertEquals(0, speech.getCallCount('cancel'));
    assertEquals(0, speech.getCallCount('pause'));
    assertEquals(0, metrics.getCallCount('recordSpeechError'));
  });

  test('speech interrupt stops speech', async () => {
    const textContent = 'History\'s about to get overthrown';
    const pageLanguage = 'es';
    setContent(textContent, readAloudModel);
    assertNotEquals(audioBrowserProxy.defaultLanguageForSpeech, pageLanguage);
    const voice = createSpeechSynthesisVoice({lang: 'en', name: 'Google Og'});
    speech.setVoices([voice]);
    voiceLanguageController.setUserPreferredVoice(voice);
    audioBrowserProxy.speechRate = 4;
    audioBrowserProxy.baseLanguageForSpeech = pageLanguage;
    voiceLanguageController.onPageLanguageChanged();

    togglePlayPause(textContent);
    assertEquals(1, speech.getCallCount('speak'));
    const utterance = speech.getArgs('speak')[0];
    speech.reset();
    audioBrowserProxy.reset();
    utterance.onstart(new SpeechSynthesisEvent('type', {utterance: utterance}));

    utterance.onerror(createSpeechErrorEvent(utterance, 'interrupted'));

    assertTrue(onEngineStateChange);
    assertFalse(speechController.isPausedFromButton());
    assertFalse(speechController.isTemporaryPause());
    assertFalse(speechController.isAudioCurrentlyPlaying());
    assertFalse(speechController.isSpeechActive());
    assertFalse(speechController.isSpeechBeingRepositioned());
    // We should not cancel again as the interrupt error can only happen with a
    // call to cancel.
    assertEquals(0, speech.getCallCount('cancel'));
    assertEquals(0, metrics.getCallCount('recordSpeechError'));
    assertEquals(
        audioBrowserProxy.getEngineInterruptStopSource(),
        await metrics.whenCalled('recordSpeechStopSource'));
  });

  test('engine timeout logged when stalled', async () => {
    const mockTimer = new MockTimer();
    mockTimer.install();

    const textContent = 'Wait for it, wait for it';
    setContent(textContent, readAloudModel);

    togglePlayPause(textContent);
    await speech.whenCalled('speak');

    // The engine is in LOADING state initially before onstart is fired.
    assertEquals(0, metrics.getCallCount('recordSpeechError'));

    // Fast-forward 10s to trigger the first stall timeout.
    mockTimer.tick(10000);
    // <if expr="is_chromeos">
    assertEquals(0, metrics.getCallCount('recordSpeechError'));
    // </if>
    // <if expr="not is_chromeos">
    assertEquals(1, metrics.getCallCount('recordSpeechError'));
    assertEquals(9, metrics.getArgs('recordSpeechError')[0]);
    // </if>

    // Fast-forward another 5s (15s total) to trigger recovery stall timeout.
    mockTimer.tick(5000);
    // <if expr="is_chromeos">
    assertEquals(0, metrics.getCallCount('recordSpeechError'));
    // </if>
    // <if expr="not is_chromeos">
    assertEquals(2, metrics.getCallCount('recordSpeechError'));
    assertEquals(10, metrics.getArgs('recordSpeechError')[1]);
    // </if>
    mockTimer.uninstall();
  });

  test('engine timeout cleared on success', async () => {
    const mockTimer = new MockTimer();
    mockTimer.install();

    const textContent = 'Successful speech utterance';
    setContent(textContent, readAloudModel);

    togglePlayPause(textContent);
    const spoken = await speech.whenCalled('speak');

    // Simulate a successful start which clears the timeouts.
    spoken.onstart(new SpeechSynthesisEvent('type', {utterance: spoken}));

    // Fast-forward 15s; no errors should be logged as timeouts were cleared.
    mockTimer.tick(15000);
    assertEquals(0, metrics.getCallCount('recordSpeechError'));
    mockTimer.uninstall();
  });


  test('speech finished clears state', async () => {
    const text = 'New phone who dis?';
    setContent(text, readAloudModel);

    togglePlayPause(text);

    const spoken = await speech.whenCalled('speak');
    assertEquals(text, spoken.text);

    speech.reset();
    audioBrowserProxy.reset();
    isSpeechActiveChanged = false;
    readAloudModel.setCurrentTextSegments([]);
    spoken.onend();

    assertTrue(isSpeechActiveChanged);
    assertEquals(1, readAloudModel.getCallCount('resetSpeechToBeginning'));
    assertFalse(speechController.isSpeechActive());
    assertFalse(speechController.isPausedFromButton());
    assertFalse(speechController.isTemporaryPause());
    assertEquals(1, metrics.getCallCount('recordSpeechPlaybackLengthLegacy'));
    assertEquals(
        audioBrowserProxy.getContentFinishedStopSource(),
        await metrics.whenCalled('recordSpeechStopSource'));
  });

  test(
      'resume after audio ends but before speech onend restarts speech',
      async () => {
        const text = 'You caught me unaware, now my fate is tied with yours.';
        setContent(text, readAloudModel);

        // Simulate reaching the end of speech as soon as moveSpeechForward is
        // called.
        readAloudModel.moveSpeechForward = () => {
          readAloudModel.setCurrentTextSegments([]);
        };

        readAloudModel.resetSpeechToBeginning = () => {
          setContent(text, readAloudModel);
        };

        // Start playing speech.
        const element = togglePlayPause(text);
        let spoken = await speech.whenCalled('speak');
        spoken.onstart(new SpeechSynthesisEvent('start', {utterance: spoken}));

        // Fire a word boundary event at the very end.
        spoken.onboundary(createWordBoundaryEvent(spoken, text.length - 1, 1));
        assertTrue(wordBoundaries.hasBoundaries());
        speech.reset();
        audioBrowserProxy.reset();

        // Pause speech.
        speechController.onPlayPauseToggle(element);
        assertFalse(speechController.isSpeechActive());
        assertEquals(1, speech.getCallCount('pause'));
        speech.reset();
        audioBrowserProxy.reset();

        // Resume speech. This should cause speech to restart from the
        // beginning of the utterance.
        speechController.onPlayPauseToggle(element);

        // Speech should restart from the beginning.
        spoken = await speech.whenCalled('speak');
        assertEquals(text, spoken.text);
        assertTrue(speechController.isSpeechActive());
      });

  test(
      'onend ignored when speech is paused and resume speaks next segment',
      async () => {
        const text = 'First sentence. Second sentence.';
        setContent(text, readAloudModel);

        // Start playing speech.
        const element = togglePlayPause(text);
        const spoken = await speech.whenCalled('speak');
        spoken.onstart(new SpeechSynthesisEvent('start', {utterance: spoken}));

        // Pause speech.
        speechController.onPlayPauseToggle(element);
        assertFalse(speechController.isSpeechActive());
        speech.reset();
        audioBrowserProxy.reset();

        // Simulate an asynchronous onend event arriving after pause.
        spoken.onend();

        // No new utterance should be queued or spoken immediately.
        assertEquals(0, speech.getCallCount('speak'));
        assertEquals(1, readAloudModel.getCallCount('moveSpeechForward'));

        // Resuming speech after onend should speak the next segment instead
        // of calling resume() on a finished utterance.
        speechController.onPlayPauseToggle(element);
        assertEquals(0, speech.getCallCount('resume'));
        await speech.whenCalled('speak');
        assertTrue(speechController.isSpeechActive());
      });

  test('onNextGranularityClick propagates change', () => {
    speechController.onNextGranularityClick();
    assertEquals(1, readAloudModel.getCallCount('moveSpeechForward'));
  });

  test('onNextGranularityClick highlights when speech is playing', () => {
    const text = 'Where\'s the party? Can you take me there?';
    togglePlayPause(text);
    assertTrue(highlighter.hasCurrentGranularity());

    speechController.onNextGranularityClick();
    assertEquals(1, readAloudModel.getCallCount('moveSpeechForward'));
    assertTrue(highlighter.hasCurrentGranularity());
  });

  test('onPreviousGranularityClick propagates change', () => {
    speechController.onPreviousGranularityClick();
    assertEquals(1, readAloudModel.getCallCount('moveSpeechBackwards'));
  });

  test('onPreviousGranularityClick highlights when speech is playing', () => {
    const text = 'When the partys over. Can you find another party somewhere?';
    togglePlayPause(text);
    assertTrue(highlighter.hasCurrentGranularity());

    speechController.onPreviousGranularityClick();
    assertEquals(1, readAloudModel.getCallCount('moveSpeechBackwards'));
    assertTrue(highlighter.hasCurrentGranularity());
  });

  test(
      'onHighlightGranularityChange draws highlight after speech has been triggered',
      () => {
        const granularity = HighlightGranularity.kWord;
        setContent('no more melon cake', readAloudModel);
        assertFalse(highlighter.hasCurrentGranularity());

        speechController.onHighlightGranularityChange(granularity);
        assertFalse(highlighter.hasCurrentGranularity());

        speechController.setHasSpeechBeenTriggered(true);
        speechController.onHighlightGranularityChange(granularity);
        assertTrue(highlighter.hasCurrentGranularity());
      });

  test('onHighlightGranularityChange prefetches phrases when used', () => {
    audioBrowserProxy.isPhraseHighlightingEnabledFlag = true;
    audioBrowserProxy.baseLanguageForSpeech = 'en';
    audioBrowserProxy.highlightGranularity = HighlightGranularity.kPhrase;
    wordBoundaries.updateBoundary(0);

    speechController.onHighlightGranularityChange(HighlightGranularity.kPhrase);

    assertEquals(1, readAloudModel.getCallCount('prefetchPhraseBoundaries'));
  });

  test('onHighlightGranularityChange does not prefetch for words', () => {
    audioBrowserProxy.isPhraseHighlightingEnabledFlag = true;
    audioBrowserProxy.baseLanguageForSpeech = 'en';
    audioBrowserProxy.highlightGranularity = HighlightGranularity.kWord;
    wordBoundaries.updateBoundary(0);

    speechController.onHighlightGranularityChange(HighlightGranularity.kWord);

    assertEquals(0, readAloudModel.getCallCount('prefetchPhraseBoundaries'));
  });

  test('playing speech prefetches phrases when used', () => {
    audioBrowserProxy.isPhraseHighlightingEnabledFlag = true;
    audioBrowserProxy.baseLanguageForSpeech = 'en';
    audioBrowserProxy.highlightGranularity = HighlightGranularity.kPhrase;
    wordBoundaries.updateBoundary(0);

    togglePlayPause('Prefetch the phrases');

    assertEquals(1, readAloudModel.getCallCount('prefetchPhraseBoundaries'));
  });

  test('playing speech does not prefetch for non-English speech', () => {
    audioBrowserProxy.isPhraseHighlightingEnabledFlag = true;
    audioBrowserProxy.baseLanguageForSpeech = 'fr';
    audioBrowserProxy.highlightGranularity = HighlightGranularity.kPhrase;
    wordBoundaries.updateBoundary(0);

    togglePlayPause('Bonjour tout le monde');

    assertEquals(0, readAloudModel.getCallCount('prefetchPhraseBoundaries'));
  });

  test('onLockScreen while paused does nothing', () => {
    speechController.onLockScreen();

    assertEquals(0, speech.getCallCount('pause'));
    assertEquals(0, speech.getCallCount('cancel'));
    assertEquals(0, speech.getCallCount('speak'));
  });

  test('onLockScreen while playing cancels speech', () => {
    togglePlayPause('Oui, oui bonjour');
    speech.reset();
    audioBrowserProxy.reset();

    speechController.onLockScreen();

    assertEquals(1, speech.getCallCount('cancel'));
    assertEquals(0, speech.getCallCount('pause'));
    assertEquals(0, speech.getCallCount('speak'));
  });

  test('onReadingModeWillHide while playing cancels speech', () => {
    togglePlayPause('Sleepy jack the fire drill');
    speech.reset();
    audioBrowserProxy.reset();
    assertTrue(speechController.isSpeechActive());

    speechController.onReadingModeWillClose();

    assertEquals(1, speech.getCallCount('cancel'));
    assertEquals(0, speech.getCallCount('pause'));
    assertEquals(0, speech.getCallCount('speak'));
  });

  test('onReadingModeWillHide while paused cancels speech', () => {
    speechController.onReadingModeWillClose();

    assertEquals(1, speech.getCallCount('cancel'));
    assertEquals(0, speech.getCallCount('pause'));
    assertEquals(0, speech.getCallCount('speak'));
  });

  test('onVoiceSelected sets current voice', () => {
    const voice1 = createSpeechSynthesisVoice({lang: 'pt-pt', name: 'Donkey'});
    const voice2 = createSpeechSynthesisVoice({lang: 'pt-br', name: 'Corgi'});
    voiceLanguageController.setUserPreferredVoice(voice1);
    audioBrowserProxy.resetResolver('onVoiceChange');

    speechController.onVoiceSelected(voice2);

    assertEquals(voice2, voiceLanguageController.getCurrentVoice());
    assertDeepEquals(
        [[voice2.name, voice2.lang]],
        audioBrowserProxy.getArgs('onVoiceChange'));
  });

  test('onVoiceSelected resets word boundaries on different locale', () => {
    const voice1 = createSpeechSynthesisVoice({lang: 'pt-pt', name: 'Tabby'});
    const voice2 = createSpeechSynthesisVoice({lang: 'pt-PT', name: 'Cheetah'});
    const voice3 = createSpeechSynthesisVoice({lang: 'pt-br', name: 'Leopard'});
    voiceLanguageController.setUserPreferredVoice(voice1);
    wordBoundaries.updateBoundary(10);

    speechController.onVoiceSelected(voice2);
    assertTrue(wordBoundaries.hasBoundaries());

    speechController.onVoiceSelected(voice3);
    assertFalse(wordBoundaries.hasBoundaries());
  });

  test('onVoiceSelected logs voice language change', () => {
    const voice1 = createSpeechSynthesisVoice({lang: 'en-US', name: 'Voice 1'});
    const voice2 = createSpeechSynthesisVoice({lang: 'en-UK', name: 'Voice 2'});
    const voice3 = createSpeechSynthesisVoice({lang: 'fr-FR', name: 'Voice 3'});

    voiceLanguageController.setUserPreferredVoice(voice1);
    metrics.reset();

    // Different locale, same base language should log
    speechController.onVoiceSelected(voice2);
    assertEquals(1, metrics.getCallCount('recordVoiceLanguageChange'));
    metrics.reset();

    // Different language should log
    speechController.onVoiceSelected(voice3);
    assertEquals(1, metrics.getCallCount('recordVoiceLanguageChange'));
    metrics.reset();

    // Same voice should not log
    speechController.onVoiceSelected(voice3);
    assertEquals(0, metrics.getCallCount('recordVoiceLanguageChange'));
  });

  suite('candidate voice selection', () => {
    const committedVoice =
        createSpeechSynthesisVoice({lang: 'en-US', name: 'Voice 1'});

    setup(() => {
      visualBrowserProxy.readAnythingImprovedUiEnabled = true;
      voiceLanguageController.setUserPreferredVoice(committedVoice);
      speechController.onVoiceMenuOpen();
    });

    test(
        'onCandidateVoiceSelected with improved UI disabled does nothing',
        () => {
          visualBrowserProxy.readAnythingImprovedUiEnabled = false;
          const candidateVoice =
              createSpeechSynthesisVoice({lang: 'en-US', name: 'Voice 2'});

          speechController.onCandidateVoiceSelected(candidateVoice);

          assertEquals(committedVoice, speechController.getActiveVoice());
          assertEquals(
              committedVoice, voiceLanguageController.getCurrentVoice());
        });

    test(
        'onCandidateVoiceSelected updates active voice without saving prefs',
        () => {
          const candidateVoice =
              createSpeechSynthesisVoice({lang: 'en-US', name: 'Voice 2'});
          audioBrowserProxy.resetResolver('onVoiceChange');

          speechController.onCandidateVoiceSelected(candidateVoice);

          assertEquals(0, audioBrowserProxy.getCallCount('onVoiceChange'));
          assertEquals(candidateVoice, speechController.getActiveVoice());
          assertEquals(
              committedVoice, voiceLanguageController.getCurrentVoice());
        });

    test(
        'onCandidateVoiceSelected preserves word boundaries on same locale',
        () => {
          const sameLocaleVoice =
              createSpeechSynthesisVoice({lang: 'en-US', name: 'Voice 2'});
          togglePlayPause('Preserving word boundaries on same locale.');
          speechController.onVoiceMenuOpen();
          wordBoundaries.updateBoundary(10);

          speechController.onCandidateVoiceSelected(sameLocaleVoice);

          assertTrue(wordBoundaries.hasBoundaries());
        });

    test(
        'onCandidateVoiceSelected while playing resets word boundaries on' +
            ' different locale',
        () => {
          const diffLocaleVoice =
              createSpeechSynthesisVoice({lang: 'es-US', name: 'Voice 3'});
          togglePlayPause('Resetting word boundaries on different locale.');
          speechController.onVoiceMenuOpen();
          wordBoundaries.updateBoundary(10);

          speechController.onCandidateVoiceSelected(diffLocaleVoice);

          assertFalse(wordBoundaries.hasBoundaries());
          assertEquals(0, wordBoundaries.state.speechUtteranceStartIndex);
        });

    test(
        'onCandidateVoiceSelected while paused preserves word boundaries',
        () => {
          const diffLocaleVoice =
              createSpeechSynthesisVoice({lang: 'es-US', name: 'Voice 3'});
          wordBoundaries.updateBoundary(10);

          speechController.onCandidateVoiceSelected(diffLocaleVoice);

          assertTrue(wordBoundaries.hasBoundaries());
        });

    test(
        'onVoiceSelected while paused after candidate selection resets word' +
            ' boundaries on different locale',
        () => {
          const diffLocaleVoice =
              createSpeechSynthesisVoice({lang: 'es-US', name: 'Voice 3'});
          wordBoundaries.updateBoundary(10);
          speechController.onCandidateVoiceSelected(diffLocaleVoice);

          speechController.onVoiceSelected(diffLocaleVoice);

          assertFalse(wordBoundaries.hasBoundaries());
        });

    test(
        'onVoiceSelected after candidate selection logs change against' +
            ' initial voice without restarting speech',
        () => {
          const candidateVoice =
              createSpeechSynthesisVoice({lang: 'fr-FR', name: 'Voice 2'});
          togglePlayPause('Committing active candidate voice.');
          speechController.onVoiceMenuOpen();
          speechController.onCandidateVoiceSelected(candidateVoice);
          wordBoundaries.updateBoundary(5);
          metrics.reset();
          speech.reset();
          audioBrowserProxy.resetResolver('onVoiceChange');
          voiceLanguageController.addListener({
            onEnabledLangsChange() {},
            onAvailableVoicesChange() {},
            onCurrentVoiceChange() {
              speechController.onSpeechSettingsChange();
            },
          });

          speechController.onVoiceSelected(candidateVoice);

          assertEquals(
              ReadAloudSettingsChange.VOICE_NAME_CHANGE,
              metrics.getArgs('recordSpeechSettingsChange')[0]);
          assertEquals(1, metrics.getCallCount('recordVoiceLanguageChange'));
          assertDeepEquals(
              [[candidateVoice.name, candidateVoice.lang]],
              audioBrowserProxy.getArgs('onVoiceChange'));
          assertTrue(wordBoundaries.hasBoundaries());
          assertEquals(0, speech.getCallCount('speak'));
          assertEquals(candidateVoice, speechController.getActiveVoice());
          assertEquals(
              candidateVoice, voiceLanguageController.getCurrentVoice());
        });

    test(
        'onVoiceSelected returns early without logging when voice matches' +
            ' initial voice',
        () => {
          const candidateVoice =
              createSpeechSynthesisVoice({lang: 'fr-FR', name: 'Voice 2'});
          speechController.onCandidateVoiceSelected(candidateVoice);
          speechController.onCandidateVoiceSelected(committedVoice);
          metrics.reset();
          audioBrowserProxy.resetResolver('onVoiceChange');

          speechController.onVoiceSelected(committedVoice);

          assertEquals(0, audioBrowserProxy.getCallCount('onVoiceChange'));
          assertEquals(0, metrics.getCallCount('recordSpeechSettingsChange'));
          assertEquals(0, metrics.getCallCount('recordVoiceLanguageChange'));
        });

    test(
        'picking candidate voice after preview stopped active speech resumes' +
            ' speech',
        () => {
          const previewVoice =
              createSpeechSynthesisVoice({lang: 'en-US', name: 'Voice 2'});
          const candidateVoice =
              createSpeechSynthesisVoice({lang: 'en-US', name: 'Voice 3'});
          togglePlayPause('Resuming speech after preview stopped playback.');
          speechController.onVoiceMenuOpen();
          speechController.previewVoice(previewVoice);
          assertFalse(speechController.isSpeechActive());
          speechController.previewVoice(null);
          speech.reset();

          speechController.onCandidateVoiceSelected(candidateVoice);

          assertTrue(speechController.isSpeechActive());
          assertEquals(1, speech.getCallCount('speak'));
          assertEquals(candidateVoice, speechController.getActiveVoice());
          assertEquals(
              committedVoice, voiceLanguageController.getCurrentVoice());
        });

    test('onVoiceMenuClose without saving reverts to initial voice', () => {
      const candidateVoice =
          createSpeechSynthesisVoice({lang: 'es-US', name: 'Voice 2'});
      togglePlayPause('Reverting candidate voice on cancel.');
      speechController.onVoiceMenuOpen();
      speechController.onCandidateVoiceSelected(candidateVoice);
      wordBoundaries.updateBoundary(4);
      speech.reset();

      speechController.onVoiceMenuClose();

      assertEquals(committedVoice, speechController.getActiveVoice());
      assertEquals(committedVoice, voiceLanguageController.getCurrentVoice());
      assertEquals(1, speech.getCallCount('speak'));
      assertFalse(wordBoundaries.hasBoundaries());
      assertEquals(0, wordBoundaries.state.speechUtteranceStartIndex);
    });

    test(
        'onVoiceMenuClose reverts to initial voice even after' +
            ' clearReadAloudState',
        () => {
          const candidateVoice =
              createSpeechSynthesisVoice({lang: 'es-US', name: 'Voice 2'});
          togglePlayPause('Speech finishes while menu is open.');
          speechController.onVoiceMenuOpen();
          speechController.onCandidateVoiceSelected(candidateVoice);
          speechController.clearReadAloudState();

          speechController.onVoiceMenuClose();

          assertEquals(committedVoice, speechController.getActiveVoice());
          assertEquals(
              committedVoice, voiceLanguageController.getCurrentVoice());
        });

    test(
        'onVoiceMenuClose preserves background voice change made while dialog' +
            ' was open',
        () => {
          const candidateVoice =
              createSpeechSynthesisVoice({lang: 'es-US', name: 'Voice 2'});
          const downloadedVoice =
              createSpeechSynthesisVoice({lang: 'en-GB', name: 'Voice GB'});
          speechController.onCandidateVoiceSelected(candidateVoice);
          voiceLanguageController.setUserPreferredVoice(downloadedVoice);

          speechController.onVoiceMenuClose();

          assertEquals(downloadedVoice, speechController.getActiveVoice());
          assertEquals(
              downloadedVoice, voiceLanguageController.getCurrentVoice());
        });

    test(
        'onSpeechSettingsChange does not resume speech after lock screen with' +
            ' candidate selected',
        () => {
          const candidateVoice =
              createSpeechSynthesisVoice({lang: 'en-US', name: 'Voice 2'});
          togglePlayPause('Reading before screen lock.');
          speechController.onVoiceMenuOpen();
          speechController.onCandidateVoiceSelected(candidateVoice);
          speechController.onLockScreen();
          assertFalse(speechController.isSpeechActive());
          speech.reset();

          speechController.onSpeechSettingsChange();

          assertFalse(speechController.isSpeechActive());
          assertEquals(0, speech.getCallCount('speak'));
        });

    test('espeak candidate voice falls back to sentence highlighting', () => {
      audioBrowserProxy.highlightGranularity = HighlightGranularity.kWord;
      const text = 'Testing espeak candidate voice.';
      const sentence = document.createElement('p');
      sentence.appendChild(document.createTextNode(text));
      nodeStore.setDomNode(sentence, 10);
      const node = ReadAloudNode.create(sentence);
      readAloudModel.setCurrentTextSegments(
          [{node, start: 0, length: text.length}]);
      readAloudModel.setCurrentTextContent(text);
      readAloudModel.setHighlightForCurrentSegmentIndex(
          [{node, start: 0, length: 7}]);
      speechController.onPlayPauseToggle(sentence);
      speechController.onVoiceMenuOpen();
      const spoken = speech.getArgs('speak')[0];
      spoken.onboundary(createWordBoundaryEvent(spoken, 0, 7));
      assertHtml(
          '<span class="current-read-highlight">Testing</span>' +
              ' espeak candidate voice.',
          10);

      const espeakCandidate =
          createSpeechSynthesisVoice({lang: 'en-US', name: 'Kristi eSpeak'});
      speechController.onCandidateVoiceSelected(espeakCandidate);

      assertHtml(
          '<span class="current-read-highlight">' + text + '</span>', 10);
    });
  });

  test('new utterance starts before old interruption error', async () => {
    const text = 'I\'m kind of freaking out and not in the best way. ' +
        'More like a heart beating out my chest cause I\'m stressed way.';
    const element = document.createElement('div');
    element.textContent = text;
    setContent(text, readAloudModel);
    speechController.onPlayPauseToggle(element);

    // Get the first utterance.
    const utterance1 = await speech.whenCalled('speak');
    speech.reset();
    audioBrowserProxy.reset();

    // Simulate start of first utterance.
    utterance1.onstart(
        new SpeechSynthesisEvent('start', {utterance: utterance1}));
    assertTrue(speechController.isSpeechActive());

    // Trigger next granularity. This should cancel utterance1 and speak
    // utterance2.
    speechController.onNextGranularityClick();
    assertEquals(1, speech.getCallCount('cancel'));

    // Fire onstart for utterance2 BEFORE onerror for
    // utterance1. This simulates a possible race condition possible in
    // production.
    const utterance2 = await speech.whenCalled('speak');
    utterance2.onstart(
        new SpeechSynthesisEvent('start', {utterance: utterance2}));
    assertFalse(speechController.isSpeechBeingRepositioned());

    // Fire interrupted error for utterance1.
    utterance1.onerror(createSpeechErrorEvent(utterance1, 'interrupted'));

    // Verify speech is still active.
    assertTrue(speechController.isSpeechActive());
    assertTrue(speechController.isAudioCurrentlyPlaying());
  });

  test('interruption error ignored when activeUtterance is null', async () => {
    const text = 'Stale utterance interruption test.';
    const element = togglePlayPause(text);
    const utterance = await speech.whenCalled('speak');

    speechController.onPlayPauseToggle(element);
    assertTrue(speechController.isPausedFromButton());
    speech.reset();
    audioBrowserProxy.reset();
    metrics.reset();

    // Simulate a late interrupted callback arriving after activeUtterance was
    // cleared on stop.
    utterance.onstart(
        new SpeechSynthesisEvent('start', {utterance: utterance}));
    utterance.onerror(createSpeechErrorEvent(utterance, 'interrupted'));

    assertTrue(speechController.isPausedFromButton());
    assertEquals(0, metrics.getCallCount('recordSpeechStopSource'));
  });

  test('playFromContentPosition logs selection metric', () => {
    const text = 'This is a selection.';
    setContent(text, readAloudModel);
    const node = nodeStore.getDomNode(2)!;  // setContent uses id 2
    speechController.onSelectionChange(
        {node, offset: 0, source: ContentPositionSource.SELECTION});
    const element = document.createElement('p');
    element.textContent = text;

    playWithMockTimer(() => speechController.onPlayPauseToggle(element));

    assertEquals(1, metrics.getCallCount('incrementMetricCount'));
    assertEquals(
        'Accessibility.ReadAnything.ReadAloudPlayFromSelectionSessionCount',
        metrics.getArgs('incrementMetricCount')[0]);
  });

  test('playFromContentPosition logs line focus metric', () => {
    const text = 'Lost for kind words to say.';
    const element = document.createElement('p');
    const id = 2;
    const node = document.createTextNode(text);
    nodeStore.setDomNode(node, id);
    const segments: Segment[] =
        [{node: ReadAloudNode.create(node), start: 0, length: text.length}];
    readAloudModel.setCurrentTextSegments(segments);
    readAloudModel.setCurrentTextContent(text);
    element.appendChild(node);
    document.body.appendChild(element);
    const range = document.createRange();
    range.selectNode(node);
    const rect = range.getClientRects().item(0);
    assertTrue(!!rect);
    const position = document.caretPositionFromPoint(rect.left, rect.top);
    speechController.onLineFocusChange(position);

    playWithMockTimer(() => speechController.onPlayPauseToggle(element));

    assertEquals(1, metrics.getCallCount('incrementMetricCount'));
    assertEquals(
        'Accessibility.ReadAnything.ReadAloudPlayFromLineFocusSessionCount',
        metrics.getArgs('incrementMetricCount')[0]);
  });

  test('playFromContentPosition with line focus reads from there', async () => {
    const text = 'Lost for kind words to say.';
    const element = document.createElement('p');
    const id = 2;
    const node = document.createTextNode(text);
    nodeStore.setDomNode(node, id);
    const segments: Segment[] =
        [{node: ReadAloudNode.create(node), start: 0, length: text.length}];
    readAloudModel.setCurrentTextSegments(segments);
    readAloudModel.setCurrentTextContent(text);
    element.appendChild(node);
    document.body.appendChild(element);
    const range = document.createRange();
    range.selectNode(node);
    const rect = range.getClientRects().item(0);
    assertTrue(!!rect);
    const position = document.caretPositionFromPoint(rect.left, rect.top);
    speechController.onLineFocusChange(position);

    speechController.onPlayPauseToggle(element);
    await speech.whenCalled('speak');

    assertTrue(onPlayingFromPosition);
  });

  test('collapsed selection keeps line focus position', async () => {
    const text = 'Lost for kind words to say.';
    const element = document.createElement('p');
    const id = 2;
    const node = document.createTextNode(text);
    nodeStore.setDomNode(node, id);
    const segments: Segment[] =
        [{node: ReadAloudNode.create(node), start: 0, length: text.length}];
    readAloudModel.setCurrentTextSegments(segments);
    readAloudModel.setCurrentTextContent(text);
    element.appendChild(node);
    document.body.appendChild(element);
    const range = document.createRange();
    range.selectNode(node);
    const rect = range.getClientRects().item(0);
    assertTrue(!!rect);
    speechController.onLineFocusChange(
        document.caretPositionFromPoint(rect.left, rect.top));

    speechController.onSelectionChange(null);
    speechController.onPlayPauseToggle(element);
    await speech.whenCalled('speak');

    assertTrue(onPlayingFromPosition);
  });

  test('clearing line focus keeps selection position', async () => {
    const text = 'Keep my selection.';
    setContent(text, readAloudModel);
    const node = nodeStore.getDomNode(2)!;
    speechController.onSelectionChange(
        {node, offset: 0, source: ContentPositionSource.SELECTION});
    const element = document.createElement('p');
    element.textContent = text;

    speechController.onLineFocusChange(null);
    speechController.onPlayPauseToggle(element);
    await speech.whenCalled('speak');

    assertTrue(onPlayingFromPosition);
  });

  test(
      'playFromContentPosition starts from beginning when line focus off',
      async () => {
        const text = 'Nobody understands.';
        const element = document.createElement('p');
        const id = 2;
        const node = document.createTextNode(text);
        nodeStore.setDomNode(node, id);
        const segments: Segment[] = [
          {node: ReadAloudNode.create(node), start: 0, length: text.length},
        ];
        readAloudModel.setCurrentTextSegments(segments);
        readAloudModel.setCurrentTextContent(text);
        element.appendChild(node);
        document.body.appendChild(element);
        const range = document.createRange();
        range.selectNode(node);
        const rect = range.getClientRects().item(0);
        assertTrue(!!rect);
        const position = document.caretPositionFromPoint(rect.left, rect.top);

        speechController.onLineFocusChange(position);
        speechController.onLineFocusChange(null);

        speechController.onPlayPauseToggle(element);
        await speech.whenCalled('speak');

        assertFalse(onPlayingFromPosition);
      });

  test('playFromContentPosition clears currentContentPosition', async () => {
    const text = 'Clearing position test.';
    setContent(text, readAloudModel);
    const node = nodeStore.getDomNode(2)!;
    speechController.onSelectionChange(
        {node, offset: 0, source: ContentPositionSource.SELECTION});
    const element = document.createElement('p');
    element.textContent = text;

    speechController.onPlayPauseToggle(element);
    await speech.whenCalled('speak');
    assertTrue(onPlayingFromPosition);

    // Pause
    speechController.onPlayPauseToggle(element);
    onPlayingFromPosition = false;
    speech.reset();
    audioBrowserProxy.reset();

    // Resume
    speechController.onPlayPauseToggle(element);
    await speech.whenCalled('resume');
    assertFalse(onPlayingFromPosition);
  });

  test(
      'playFromContentPosition after line focus change when paused reads from new position',
      async () => {
        const text1 = 'First line. ';
        const text2 = 'Second line after scroll. ';
        const text3 = 'Third line.';
        const node1 = document.createTextNode(text1);
        const node2 = document.createTextNode(text2);
        const node3 = document.createTextNode(text3);
        nodeStore.setDomNode(node1, 1);
        nodeStore.setDomNode(node2, 2);
        nodeStore.setDomNode(node3, 3);

        const segment1 = {
          node: ReadAloudNode.create(node1),
          start: 0,
          length: text1.length,
        };
        const segment2 = {
          node: ReadAloudNode.create(node2),
          start: 0,
          length: text2.length,
        };
        const segment3 = {
          node: ReadAloudNode.create(node3),
          start: 0,
          length: text3.length,
        };

        const allSegments = [[segment1], [segment2], [segment3]];
        const allContent = [text1, text2, text3];
        let currentSegmentIndex = 0;

        readAloudModel.resetSpeechToBeginning = () => {
          readAloudModel.methodCalled('resetSpeechToBeginning');
          currentSegmentIndex = 0;
          readAloudModel.setCurrentTextSegments(
              allSegments[currentSegmentIndex]!);
          readAloudModel.setCurrentTextContent(
              allContent[currentSegmentIndex]!);
        };

        readAloudModel.moveSpeechForward = () => {
          readAloudModel.methodCalled('moveSpeechForward');
          if (currentSegmentIndex < allSegments.length - 1) {
            currentSegmentIndex++;
            readAloudModel.setCurrentTextSegments(
                allSegments[currentSegmentIndex]!);
            readAloudModel.setCurrentTextContent(
                allContent[currentSegmentIndex]!);
          }
        };

        readAloudModel.setCurrentTextSegments(
            allSegments[currentSegmentIndex]!);
        readAloudModel.setCurrentTextContent(allContent[currentSegmentIndex]!);

        const element = document.createElement('p');
        element.appendChild(node1);
        element.appendChild(node2);
        element.appendChild(node3);
        document.body.appendChild(element);

        speechController.setHasSpeechBeenTriggered(true);

        const range = document.createRange();
        range.selectNode(node2);
        const rect = range.getClientRects().item(0);
        assertTrue(!!rect);
        const position = document.caretPositionFromPoint(rect.left, rect.top);

        let nextGranularityCalls = 0;
        highlighter.onWillMoveToNextGranularity = () => {
          nextGranularityCalls++;
        };

        speechController.onLineFocusChange(position);
        speechController.onPlayPauseToggle(element);
        await speech.whenCalled('speak');

        // We expect it to have called moveSpeechForward to reach node2
        assertEquals(1, readAloudModel.getCallCount('moveSpeechForward'));
        // We verify that it bypassed adding previous highlights for performance
        assertEquals(0, nextGranularityCalls);
        assertTrue(onPlayingFromPosition);
      });

  test(
      'playFromContentPosition with invalid node plays from next node',
      async () => {
        const text = 'This text does not have the target node.';
        setContent(text, readAloudModel);

        const element = document.createElement('p');

        // Create an image node (invalid for read aloud)
        const invalidNode = document.createElement('img');
        element.appendChild(invalidNode);

        const readAloudNode = ReadAloudNode.create(invalidNode);
        assertTrue(!!readAloudNode);

        // Create a text node that comes after the image
        const node = document.createTextNode(text);
        element.appendChild(node);
        document.body.appendChild(element);

        const id = 2;
        nodeStore.setDomNode(node, id);
        const segments: Segment[] = [
          {node: ReadAloudNode.create(node), start: 0, length: text.length},
        ];
        readAloudModel.setCurrentTextSegments(segments);

        // Instead of giving up, it should find the text segment because it
        // follows the invalid image node in the DOM.
        speechController.onSelectionChange({
          node: invalidNode,
          offset: 0,
          source: ContentPositionSource.SELECTION,
        });

        // Trigger play.
        speechController.onPlayPauseToggle(element);

        await speech.whenCalled('speak');
        assertTrue(onPlayingFromPosition);
      });

  test(
      'playFromContentPosition skips disconnected segment marked following',
      () => {
        const markerText = '1.';
        const targetText = 'After the list.';
        const markerNode = document.createTextNode(markerText);
        const targetNode = document.createTextNode(targetText);
        const container = document.createElement('p');
        container.appendChild(targetNode);
        document.body.appendChild(container);
        nodeStore.setDomNode(targetNode, 2);
        // compareDocumentPosition() sets FOLLOWING arbitrarily for disconnected
        // nodes, so force it here to keep the test deterministic.
        targetNode.compareDocumentPosition = () => {
          return Node.DOCUMENT_POSITION_DISCONNECTED |
              Node.DOCUMENT_POSITION_IMPLEMENTATION_SPECIFIC |
              Node.DOCUMENT_POSITION_FOLLOWING;
        };

        const allSegments: Segment[][] = [
          [{
            node: ReadAloudNode.create(markerNode),
            start: 0,
            length: markerText.length,
          }],
          [{
            node: ReadAloudNode.create(targetNode),
            start: 0,
            length: targetText.length,
          }],
        ];
        const allContent = [markerText, targetText];
        let index = 0;
        readAloudModel.resetSpeechToBeginning = () => {
          readAloudModel.methodCalled('resetSpeechToBeginning');
          index = 0;
          readAloudModel.setCurrentTextSegments(allSegments[index]!);
          readAloudModel.setCurrentTextContent(allContent[index]!);
        };
        readAloudModel.moveSpeechForward = () => {
          readAloudModel.methodCalled('moveSpeechForward');
          index++;
          readAloudModel.setCurrentTextSegments(allSegments[index] ?? []);
          readAloudModel.setCurrentTextContent(allContent[index] ?? '');
        };

        speechController.onSelectionChange({
          node: targetNode,
          offset: 0,
          source: ContentPositionSource.SELECTION,
        });
        playWithMockTimer(() => speechController.onPlayPauseToggle(container));

        assertEquals(1, readAloudModel.getCallCount('moveSpeechForward'));
        assertEquals(targetText, getSpokenText(speech));
      });

  test('clearReadAloudState clears currentContentPosition', async () => {
    const text = 'Clearing state test.';
    setContent(text, readAloudModel);
    const node = nodeStore.getDomNode(2)!;
    speechController.onSelectionChange(
        {node, offset: 0, source: ContentPositionSource.SELECTION});
    const element = document.createElement('p');
    element.textContent = text;

    speechController.clearReadAloudState();
    speechController.onPlayPauseToggle(element);
    await speech.whenCalled('speak');

    assertFalse(onPlayingFromPosition);
  });

  test(
      'highlightAndPlayMessage highlights before notifying word boundary',
      async () => {
        const text = 'Testing highlight order with line focus.';
        setContent(text, readAloudModel);
        const element = document.createElement('p');
        element.textContent = text;

        const events: string[] = [];
        const highlighter = ReadAloudHighlighter.getInstance();
        const originalHighlight = highlighter.highlightCurrentGranularity;
        highlighter.highlightCurrentGranularity = (...args) => {
          events.push('highlight');
          return originalHighlight.apply(highlighter, args);
        };
        addWordBoundaryListener(() => events.push('word_boundary'));

        speechController.onPlayPauseToggle(element);
        await speech.whenCalled('speak');

        assertEquals('highlight', events[0]);
        assertEquals('word_boundary', events[1]);

        highlighter.highlightCurrentGranularity = originalHighlight;
      });

  test('word boundary highlights before notifying listeners', () => {
    audioBrowserProxy.highlightGranularity = HighlightGranularity.kWord;
    const {spoken} = playWithWordHighlight('Highlight then notify');
    const events: string[] = [];
    const highlighter = ReadAloudHighlighter.getInstance();
    const originalHighlight = highlighter.highlightCurrentGranularity;
    highlighter.highlightCurrentGranularity = (...args) => {
      events.push('highlight');
      return originalHighlight.apply(highlighter, args);
    };
    addWordBoundaryListener(() => events.push('word_boundary'));

    spoken.onboundary(createWordBoundaryEvent(spoken, 0, 9));
    highlighter.highlightCurrentGranularity = originalHighlight;

    assertDeepEquals(['highlight', 'word_boundary'], events);
  });

  test('word boundary reuses word highlight segments for listeners', () => {
    audioBrowserProxy.highlightGranularity = HighlightGranularity.kWord;
    const {spoken, highlights} =
        playWithWordHighlight('One lookup per word boundary');
    let notified: Segment[] = [];
    addWordBoundaryListener(segments => {
      notified = segments;
    });

    spoken.onboundary(createWordBoundaryEvent(spoken, 0, 3));

    assertEquals(
        1, readAloudModel.getCallCount('getHighlightForCurrentSegmentIndex'));
    assertEquals(highlights, notified);
  });

  test(
      'word boundary with phrase highlighting notifies listeners with words',
      () => {
        audioBrowserProxy.isPhraseHighlightingEnabledFlag = true;
        audioBrowserProxy.baseLanguageForSpeech = 'en';
        audioBrowserProxy.highlightGranularity = HighlightGranularity.kPhrase;
        const {spoken} = playWithWordHighlight('Phrases are not words');

        spoken.onboundary(createWordBoundaryEvent(spoken, 0, 7));

        // [index, highlightPhrases] for the phrase highlight, then for the
        // listeners' word lookup.
        assertDeepEquals(
            [[0, true], [0, false]],
            readAloudModel.getArgs('getHighlightForCurrentSegmentIndex'));
      });

  test(
      'word boundary with sentence highlighting looks up word segments', () => {
        audioBrowserProxy.highlightGranularity = HighlightGranularity.kSentence;
        const {spoken, highlights} =
            playWithWordHighlight('Sentences still notify');
        let notified: Segment[] = [];
        addWordBoundaryListener(segments => {
          notified = segments;
        });

        spoken.onboundary(createWordBoundaryEvent(spoken, 0, 9));

        assertDeepEquals(
            [[0, false]],
            readAloudModel.getArgs('getHighlightForCurrentSegmentIndex'));
        assertEquals(highlights, notified);
      });

  test('onLockScreen callback triggers onLockScreen', () => {
    togglePlayPause('Oui, oui bonjour');
    speech.reset();
    audioBrowserProxy.reset();

    audioBrowserProxy.onLockScreen.callListeners();

    assertEquals(1, speech.getCallCount('cancel'));
  });

  test('readingModeWillClose callback triggers onReadingModeWillClose', () => {
    togglePlayPause('Sleepy jack the fire drill');
    speech.reset();
    audioBrowserProxy.reset();
    assertTrue(speechController.isSpeechActive());

    audioBrowserProxy.readingModeWillClose.callListeners();

    assertEquals(1, speech.getCallCount('cancel'));
  });

  test('onTabMuteStateChange callback triggers onTabMuteStateChange', () => {
    speechController.onTabMuteStateChange(false);
    audioBrowserProxy.onTabMuteStateChange.callListeners(true);
    speech.reset();
    audioBrowserProxy.onTabMuteStateChange.callListeners(false);
  });

  suite('speech playback session per page logging', () => {
    let originalDateNow: () => number;
    let fakeTime: number;

    const baseUma = 'Accessibility.ReadAnything.SpeechPlaybackSession.PerPage';

    function getPerPageCallCount(): number {
      const calls = metrics.getArgs('recordSpeechPlaybackLength');
      return calls.filter(call => call[0] === baseUma).length;
    }

    function getLastPerPageDuration(): number|undefined {
      const calls = metrics.getArgs('recordSpeechPlaybackLength');
      const perPageCalls = calls.filter(call => call[0] === baseUma);
      return perPageCalls.length > 0 ?
          perPageCalls[perPageCalls.length - 1][1] :
          undefined;
    }

    setup(() => {
      originalDateNow = Date.now;
      fakeTime = 1000;
      Date.now = () => fakeTime;
    });

    teardown(() => {
      Date.now = originalDateNow;
    });

    test(
        'resetForNewContent logs cumulative playback across multiple play/pause episodes',
        () => {
          // Episode 1: play for 500ms and pause.
          togglePlayPause('First sentence to read aloud.');
          fakeTime += 500;
          togglePlayPause('First sentence to read aloud.');

          // Episode 2: resume for 300ms and pause.
          fakeTime += 100;
          togglePlayPause('First sentence to read aloud.');
          fakeTime += 300;
          togglePlayPause('First sentence to read aloud.');

          // Per-page metric is not logged yet while still on the page.
          assertEquals(0, getPerPageCallCount());

          // User navigates away / new content is loaded.
          speechController.resetForNewContent();

          // Cumulative playback duration (500 + 300 = 800ms) should be logged.
          assertEquals(1, getPerPageCallCount());
          assertEquals(800, getLastPerPageDuration());

          // Calling resetForNewContent again without new playback should not
          // re-log.
          speechController.resetForNewContent();
          assertEquals(1, getPerPageCallCount());
        });

    test(
        'resetForNewContent does not log when savedSpeechPlayingState is set',
        () => {
          togglePlayPause('Style change test.');
          fakeTime += 250;
          togglePlayPause('Style change test.');

          // Save state as happens during visual/style settings changes.
          speechController.saveReadAloudState();
          speechController.resetForNewContent();

          // Should not log per-page metric for an in-page redraw.
          assertEquals(0, getPerPageCallCount());
        });

    test('onReadingModeWillClose logs cumulative playback duration', () => {
      togglePlayPause('Closing reading mode test.');
      fakeTime += 350;
      togglePlayPause('Closing reading mode test.');

      assertEquals(0, getPerPageCallCount());

      speechController.onReadingModeWillClose();

      assertEquals(1, getPerPageCallCount());
      assertEquals(350, getLastPerPageDuration());
    });

    test('does not log per-page metric when speech was never played', () => {
      speechController.resetForNewContent();
      speechController.onReadingModeWillClose();

      assertEquals(0, getPerPageCallCount());
    });
  });
});
