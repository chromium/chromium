// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import {loadTimeData} from '//resources/js/load_time_data.js';
import type {ReadAnythingLogger} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {HighlightGranularity, LinkStatus, MAX_CHUNK_WORDS, ReadAloudSettingsChange, ReadAnythingMathMlDistillationStatus, ReadAnythingSettingsAction, ReadAnythingSettingsChange, ReadAnythingSmartSpacingParagraphOutcome, ReadAnythingVoiceType, ReadAnythingWebUiOwner, SpeechControls, TimeFrom} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertDeepEquals, assertEquals, assertGT, assertLE, assertNotEquals, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';

import {createSpeechSynthesisVoice, setupTestEnvironment, stubIdleCallback} from './common.js';
import type {TestAudioBrowserProxy} from './test_audio_browser_proxy.js';
import type {TestContentBrowserProxy} from './test_content_browser_proxy.js';
import type {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';
import type {TestVisualBrowserProxy} from './test_visual_browser_proxy.js';

suite('Logger', () => {
  const defaultSpeechStartTime = 0;

  let logger: ReadAnythingLogger;
  let metrics: TestMetricsBrowserProxy;
  let visualBrowserProxy: TestVisualBrowserProxy;
  let audioBrowserProxy: TestAudioBrowserProxy;
  let contentBrowserProxy: TestContentBrowserProxy;

  async function assertTimeMetricIsCalled(
      from: TimeFrom, expectedMetric: string) {
    metrics.reset();
    logger.logTimeFrom(from, 100, 175);
    assertEquals(expectedMetric, (await metrics.whenCalled('recordTime'))[0]);
  }

  setup(() => {
    const result = setupTestEnvironment();
    metrics = result.metrics;
    visualBrowserProxy = result.visualBrowserProxy;
    audioBrowserProxy = result.audioBrowserProxy;
    contentBrowserProxy = result.contentBrowserProxy;
    logger = result.logger;
  });

  test('speech controls', async () => {
    logger.logSpeechControlClick(SpeechControls.NEXT);
    assertEquals(
        'Accessibility.ReadAnything.ReadAloudNextButtonSessionCount',
        await metrics.whenCalled('incrementMetricCount'));
    metrics.reset();

    logger.logSpeechControlClick(SpeechControls.PLAY);
    assertEquals(
        'Accessibility.ReadAnything.ReadAloudPlaySessionCount',
        await metrics.whenCalled('incrementMetricCount'));
    metrics.reset();

    logger.logSpeechControlClick(SpeechControls.PLAY_FROM_SELECTION);
    assertEquals(
        'Accessibility.ReadAnything.ReadAloudPlayFromSelectionSessionCount',
        await metrics.whenCalled('incrementMetricCount'));
    metrics.reset();

    logger.logSpeechControlClick(SpeechControls.PLAY_FROM_LINE_FOCUS);
    assertEquals(
        'Accessibility.ReadAnything.ReadAloudPlayFromLineFocusSessionCount',
        await metrics.whenCalled('incrementMetricCount'));
  });

  test('with speech logs speech played', () => {
    logger.logNewPage(true);
    logger.logNewPage(true);

    assertEquals(0, metrics.getCallCount('recordNewPage'));
    assertEquals(2, metrics.getCallCount('recordNewPageWithSpeech'));
  });

  test('without speech logs simple new page', () => {
    logger.logNewPage(false);
    logger.logNewPage(false);

    assertEquals(2, metrics.getCallCount('recordNewPage'));
    assertEquals(0, metrics.getCallCount('recordNewPageWithSpeech'));
  });

  test('highlight granularity change', () => {
    logger.logHighlightGranularity(HighlightGranularity.kOn);
    logger.logHighlightGranularity(HighlightGranularity.kSentence);

    assertEquals(2, metrics.getCallCount('recordHighlightGranularity'));
  });

  test('logVoiceLanguageChange', () => {
    const voice1 = createSpeechSynthesisVoice({lang: 'en-US'});
    const voice2 = createSpeechSynthesisVoice({lang: 'en-UK'});
    const voice3 = createSpeechSynthesisVoice({lang: 'fr-FR'});

    // Same language should not log
    logger.logVoiceLanguageChange(voice1, voice1);
    assertEquals(0, metrics.getCallCount('recordVoiceLanguageChange'));

    // Different locale, same base language should log (e.g. en-US to en-UK)
    logger.logVoiceLanguageChange(voice1, voice2);
    assertEquals(1, metrics.getCallCount('recordVoiceLanguageChange'));
    metrics.reset();

    // Different language should log
    logger.logVoiceLanguageChange(voice1, voice3);
    assertEquals(1, metrics.getCallCount('recordVoiceLanguageChange'));
    metrics.reset();

    // Null voices should not log
    logger.logVoiceLanguageChange(null, voice1);
    logger.logVoiceLanguageChange(voice1, null);
    logger.logVoiceLanguageChange(null, null);
    assertEquals(0, metrics.getCallCount('recordVoiceLanguageChange'));
  });

  test('text settings', async () => {
    logger.logTextSettingsChange(ReadAnythingSettingsChange.FONT_SIZE_CHANGE);
    assertEquals(
        ReadAnythingSettingsChange.FONT_SIZE_CHANGE,
        await metrics.whenCalled('recordTextSettingsChange'));
    assertEquals(0, metrics.getCallCount('recordSpeechSettingsChange'));
    metrics.reset();

    logger.logTextSettingsChange(
        ReadAnythingSettingsChange.LINKS_ENABLED_CHANGE);
    assertEquals(
        ReadAnythingSettingsChange.LINKS_ENABLED_CHANGE,
        await metrics.whenCalled('recordTextSettingsChange'));
    assertEquals(0, metrics.getCallCount('recordSpeechSettingsChange'));
  });

  test('settings actions', async () => {
    logger.logSettingsAction(ReadAnythingSettingsAction.TRANSLATE_ACTION);
    assertEquals(
        ReadAnythingSettingsAction.TRANSLATE_ACTION,
        await metrics.whenCalled('recordSettingsAction'));
    metrics.reset();

    logger.logSettingsAction(ReadAnythingSettingsAction.SEND_FEEDBACK_ACTION);
    assertEquals(
        ReadAnythingSettingsAction.SEND_FEEDBACK_ACTION,
        await metrics.whenCalled('recordSettingsAction'));
  });

  test('speech settings', async () => {
    logger.logSpeechSettingsChange(ReadAloudSettingsChange.VOICE_NAME_CHANGE);
    assertEquals(
        ReadAloudSettingsChange.VOICE_NAME_CHANGE,
        await metrics.whenCalled('recordSpeechSettingsChange'));
    assertEquals(0, metrics.getCallCount('recordTextSettingsChange'));
    metrics.reset();

    logger.logSpeechSettingsChange(ReadAloudSettingsChange.HIGHLIGHT_CHANGE);
    assertEquals(
        ReadAloudSettingsChange.HIGHLIGHT_CHANGE,
        await metrics.whenCalled('recordSpeechSettingsChange'));
    assertEquals(0, metrics.getCallCount('recordTextSettingsChange'));
  });

  test('speech stop source', async () => {
    const source = 123;
    logger.logSpeechStopSource(source);
    assertEquals(source, await metrics.whenCalled('recordSpeechStopSource'));
  });

  test('empty state', () => {
    logger.logEmptyState();
    assertEquals(1, metrics.getCallCount('recordEmptyState'));
  });

  test('when hidden does not log new page', () => {
    visualBrowserProxy.setIsShown.callListeners(false);
    logger.logNewPage(false);
    logger.logNewPage(true);

    assertEquals(0, metrics.getCallCount('recordNewPage'));
    assertEquals(0, metrics.getCallCount('recordNewPageWithSpeech'));

    visualBrowserProxy.setIsShown.callListeners(true);
    logger.logNewPage(false);
    logger.logNewPage(true);

    assertEquals(1, metrics.getCallCount('recordNewPage'));
    assertEquals(1, metrics.getCallCount('recordNewPageWithSpeech'));
  });

  test('when hidden does not log empty state', () => {
    visualBrowserProxy.setIsShown.callListeners(false);
    logger.logEmptyState();

    assertEquals(0, metrics.getCallCount('recordEmptyState'));

    visualBrowserProxy.setIsShown.callListeners(true);
    logger.logEmptyState();

    assertEquals(1, metrics.getCallCount('recordEmptyState'));
  });

  test('line focus session is recorded', () => {
    logger.logLineFocusSession();
    assertEquals(1, metrics.getCallCount('recordLineFocusSession'));
  });

  test('line focus toggled', () => {
    logger.logLineFocusToggled(true);
    logger.logLineFocusToggled(false);
    assertEquals(2, metrics.getCallCount('recordLineFocusToggled'));
  });

  test('logVoiceSpeed', () => {
    logger.logVoiceSpeed(1);
    logger.logVoiceSpeed(2);
    logger.logVoiceSpeed(5);
    logger.logVoiceSpeed(1);
    logger.logVoiceSpeed(0);

    assertEquals(5, metrics.getCallCount('recordVoiceSpeed'));
  });

  test('logSpeechPlaySession with natural voice', async () => {
    logger.logSpeechPlaySession(
        defaultSpeechStartTime,
        createSpeechSynthesisVoice({name: 'Grumpy (Natural)'}));

    assertEquals(
        ReadAnythingVoiceType.NATURAL,
        await metrics.whenCalled('recordVoiceType'));
  });

  test('logSpeechPlaySession with espeak voice', async () => {
    logger.logSpeechPlaySession(
        defaultSpeechStartTime,
        createSpeechSynthesisVoice({name: 'eSpeak Happy'}));

    assertEquals(
        ReadAnythingVoiceType.ESPEAK,
        await metrics.whenCalled('recordVoiceType'));
  });

  // <if expr="is_chromeos">
  test('logSpeechPlaySession with other voice on ChromeOS', async () => {
    logger.logSpeechPlaySession(
        defaultSpeechStartTime, createSpeechSynthesisVoice({name: 'Sleepy'}));

    assertEquals(
        ReadAnythingVoiceType.CHROMEOS,
        await metrics.whenCalled('recordVoiceType'));
  });
  // </if>

  // <if expr="not is_chromeos">
  test('logSpeechPlaySession with other voice on Desktop', async () => {
    logger.logSpeechPlaySession(
        defaultSpeechStartTime, createSpeechSynthesisVoice({name: 'Dopey'}));

    assertEquals(
        ReadAnythingVoiceType.SYSTEM,
        await metrics.whenCalled('recordVoiceType'));
  });
  // </if>

  test('logSpeechPlaySession supported locale', async () => {
    const lang = 'pt-BR';
    logger.logSpeechPlaySession(
        defaultSpeechStartTime, createSpeechSynthesisVoice({lang}));
    assertEquals(lang, await metrics.whenCalled('recordLanguage'));
  });

  test('logSpeechPlaySession supported lang', async () => {
    const lang = 'it';
    logger.logSpeechPlaySession(
        defaultSpeechStartTime, createSpeechSynthesisVoice({lang}));
    assertEquals(lang, await metrics.whenCalled('recordLanguage'));
  });

  test(
      'logSpeechPlaySession unsupported locale with supported base lang',
      async () => {
        const lang = 'id-id';
        logger.logSpeechPlaySession(
            defaultSpeechStartTime, createSpeechSynthesisVoice({lang}));
        assertEquals('id', await metrics.whenCalled('recordLanguage'));
      });

  test(
      'logSpeechPlaySession supported locale with same base lang', async () => {
        const lang = 'fr-fr';
        logger.logSpeechPlaySession(
            defaultSpeechStartTime, createSpeechSynthesisVoice({lang}));
        assertEquals('fr', await metrics.whenCalled('recordLanguage'));
      });

  test('logSpeechPlaySession records time since start', async () => {
    const expectedTime = 100;
    const startTime = Date.now() - expectedTime;

    logger.logSpeechPlaySession(startTime, null);

    // The playback length should be at least the time since the start and less
    // than the starting time (i.e. we should be recording length of time, not
    // timestamp).
    const recordedTime =
        await metrics.whenCalled('recordSpeechPlaybackLengthLegacy');
    assertLE(expectedTime, recordedTime);
    assertGT(startTime, recordedTime);
  });

  test(
      'logSpeechPlaySession records time with page type and view mode',
      async () => {
        const startTime = Date.now();

        visualBrowserProxy.pdf = false;
        visualBrowserProxy.webUiOwner =
            ReadAnythingWebUiOwner.kImmersiveOverlay;
        logger.logSpeechPlaySession(startTime, null);
        let args = await metrics.whenCalled('recordSpeechPlaybackLength');
        assertEquals(
            'Accessibility.ReadAnything.SpeechPlaybackSession.WebPageInFullPage',
            args[0]);

        metrics.reset();
        visualBrowserProxy.webUiOwner = ReadAnythingWebUiOwner.kSidePanel;
        logger.logSpeechPlaySession(startTime, null);
        args = await metrics.whenCalled('recordSpeechPlaybackLength');
        assertEquals(
            'Accessibility.ReadAnything.SpeechPlaybackSession.WebPageInSidePanel',
            args[0]);

        metrics.reset();
        visualBrowserProxy.pdf = true;
        logger.logSpeechPlaySession(startTime, null);
        args = await metrics.whenCalled('recordSpeechPlaybackLength');
        assertEquals(
            'Accessibility.ReadAnything.SpeechPlaybackSession.PdfInSidePanel',
            args[0]);

        metrics.reset();
        visualBrowserProxy.webUiOwner =
            ReadAnythingWebUiOwner.kImmersiveOverlay;
        logger.logSpeechPlaySession(startTime, null);
        args = await metrics.whenCalled('recordSpeechPlaybackLength');
        assertEquals(
            'Accessibility.ReadAnything.SpeechPlaybackSession.PdfInFullPage',
            args[0]);
      });

  test('logSpeechPlaySession does not record with invalid page type', () => {
    const startTime = Date.now();
    visualBrowserProxy.pdf = false;
    visualBrowserProxy.webUiOwner = null;

    logger.logSpeechPlaySession(startTime, null);

    assertEquals(0, metrics.getCallCount('recordSpeechPlaybackLength'));
  });

  test('logSpeechPlaybackSessionPerPage records time', async () => {
    const playbackTime = 12345;
    logger.logSpeechPlaybackSessionPerPage(playbackTime);
    const args = await metrics.whenCalled('recordSpeechPlaybackLength');
    assertEquals(
        'Accessibility.ReadAnything.SpeechPlaybackSession.PerPage', args[0]);
    assertEquals(playbackTime, args[1]);
  });

  test(
      'logSpeechPlaybackSessionPerPage does not record when time is zero or negative',
      () => {
        logger.logSpeechPlaybackSessionPerPage(0);
        assertEquals(0, metrics.getCallCount('recordSpeechPlaybackLength'));

        logger.logSpeechPlaybackSessionPerPage(-100);
        assertEquals(0, metrics.getCallCount('recordSpeechPlaybackLength'));
      });

    test('logTimeFrom uses correct uma name', () => {
    assertTimeMetricIsCalled(
        TimeFrom.APP,
        'Accessibility.ReadAnything.TimeFromAppStartedToConstructor');
    assertTimeMetricIsCalled(
        TimeFrom.TOOLBAR,
        'Accessibility.ReadAnything.TimeFromToolbarStartedToConstructor');
  });

  test('logTimeFrom logs time difference', async () => {
    const startTime = 50;
    const endTime = 125;
    const expectedTime = endTime - startTime;

    logger.logTimeFrom(TimeFrom.APP, startTime, endTime);

    assertEquals(expectedTime, (await metrics.whenCalled('recordTime'))[1]);
  });

  test('logLinkStatusCount', async () => {
    logger.logLinkStatusCount(LinkStatus.NO_HREF, 10);
    logger.logLinkStatusCount(LinkStatus.NO_MATCH, 20);
    logger.logLinkStatusCount(LinkStatus.TOO_MANY_MATCHES, 30);
    logger.logLinkStatusCount(LinkStatus.SUCCESS, 40);

    assertEquals(4, metrics.getCallCount('recordCount'));
    assertEquals(
        'Accessibility.ReadAnything.Readability.PageLinksNoHrefCount',
        (await metrics.whenCalled('recordCount'))[0]);
  });

  suite('logDistilledPageStructure', () => {
    let container: HTMLElement;

    setup(() => {
      container = document.createElement('div');
      metrics.reset();
    });

    test('when hidden does not log', () => {
      visualBrowserProxy.setIsShown.callListeners(false);
      container.appendChild(document.createElement('h1'));
      container.appendChild(document.createElement('p'));
      logger.logDistilledPageStructure(container);
      assertEquals(0, metrics.getCallCount('recordCount'));
      assertEquals(0, metrics.getCallCount('recordBoolean'));
    });

    suite('smart spacing', () => {
      const LONG_PARAGRAPH_COUNT =
          'Accessibility.ReadAnything.SmartSpacing.LongParagraphCount';
      const LONG_NON_PARAGRAPH_BLOCK_COUNT =
          'Accessibility.ReadAnything.SmartSpacing.LongNonParagraphBlockCount';
      const longText = Array(MAX_CHUNK_WORDS + 1).fill('word').join(' ');

      // Returns the counts logged for `umaName`.
      function getCounts(
          umaName: string,
          method: 'recordCount'|'recordMediumCount'|'recordSmallCount' =
              'recordCount'): number[] {
        return metrics.getArgs(method)
            .filter(([name]) => name === umaName)
            .map(([, count]) => count);
      }

      // Waits for idle callbacks requested before this one to run.
      function waitForIdle(): Promise<void> {
        return new Promise(resolve => requestIdleCallback(() => resolve()));
      }

      setup(() => {
        loadTimeData.overrideValues({smartSpacingMetricsEnabled: true});
        stubIdleCallback();
        container.setHTML(
            `<p>${longText}</p><p>${longText}</p>` +
            `<blockquote>${longText}</blockquote><p>Short.</p>`);
        // Hidden text isn't counted, so add the content to the page.
        document.body.appendChild(container);
      });

      test('logs long block counts when idle', async () => {
        logger.logDistilledPageStructure(container);
        assertDeepEquals([], getCounts(LONG_PARAGRAPH_COUNT));

        await waitForIdle();

        assertDeepEquals([2], getCounts(LONG_PARAGRAPH_COUNT));
        assertDeepEquals([1], getCounts(LONG_NON_PARAGRAPH_BLOCK_COUNT));
      });

      test('logs the outcome of each long paragraph', async () => {
        logger.logDistilledPageStructure(container);
        await waitForIdle();

        // Each long paragraph is a single sentence.
        assertDeepEquals(
            [
              ReadAnythingSmartSpacingParagraphOutcome.SINGLE_SENTENCE,
              ReadAnythingSmartSpacingParagraphOutcome.SINGLE_SENTENCE,
            ],
            metrics.getArgs('recordSmartSpacingParagraphOutcome'));
      });

      test('does not log the percent without scored paragraphs', async () => {
        logger.logDistilledPageStructure(container);
        await waitForIdle();

        assertDeepEquals([], metrics.getArgs('recordPercentage'));
      });

      test('logs break scores and no-signal paragraphs', async () => {
        // On a 1-paragraph page every boundary scores 1, so it splits evenly.
        const sentence = `Word ${longText}.`;
        container.setHTML(`<p>${Array(6).fill(sentence).join(' ')}</p>`);
        logger.logDistilledPageStructure(container);
        await waitForIdle();

        assertDeepEquals(
            [
              ['Accessibility.ReadAnything.SmartSpacing.BreakScore', 100],
              [
                'Accessibility.ReadAnything.SmartSpacing.' +
                    'NoSignalParagraphPercent',
                100,
              ],
            ],
            metrics.getArgs('recordPercentage'));
      });

      test('logs break and chunk counts', async () => {
        // On a 1-paragraph page every boundary scores 1, so it splits evenly
        // into two chunks that are still over the word limit.
        const sentence = `Word ${longText}.`;
        container.setHTML(`<p>${Array(6).fill(sentence).join(' ')}</p>`);
        logger.logDistilledPageStructure(container);
        await waitForIdle();

        const umaPrefix = 'Accessibility.ReadAnything.SmartSpacing.';
        assertDeepEquals(
            [1], getCounts(`${umaPrefix}BreakCount`, 'recordMediumCount'));
        assertDeepEquals(
            [2],
            getCounts(`${umaPrefix}OversizedChunkCount`, 'recordMediumCount'));
        assertDeepEquals(
            [186, 186],
            getCounts(`${umaPrefix}ChunkWordCount`, 'recordMediumCount'));
        assertDeepEquals(
            [3, 3],
            getCounts(`${umaPrefix}ChunkSentenceCount`, 'recordSmallCount'));
      });

      test('logs once shown', async () => {
        visualBrowserProxy.setIsShown.callListeners(false);
        logger.logDistilledPageStructure(container);
        await waitForIdle();
        assertDeepEquals([], getCounts(LONG_PARAGRAPH_COUNT));

        visualBrowserProxy.setIsShown.callListeners(true);
        await waitForIdle();

        assertDeepEquals([2], getCounts(LONG_PARAGRAPH_COUNT));
        assertDeepEquals([1], getCounts(LONG_NON_PARAGRAPH_BLOCK_COUNT));
      });

      test('logs only the latest content', async () => {
        const newContainer = document.createElement('div');
        newContainer.setHTML(`<p>${longText}</p>`);
        document.body.appendChild(newContainer);

        logger.logDistilledPageStructure(container);
        logger.logDistilledPageStructure(newContainer);
        await waitForIdle();

        assertDeepEquals([1], getCounts(LONG_PARAGRAPH_COUNT));
        assertDeepEquals([0], getCounts(LONG_NON_PARAGRAPH_BLOCK_COUNT));
      });

      test('does not log when the kill switch is off', async () => {
        loadTimeData.overrideValues({smartSpacingMetricsEnabled: false});
        logger.logDistilledPageStructure(container);
        await waitForIdle();

        assertDeepEquals([], getCounts(LONG_PARAGRAPH_COUNT));
        assertDeepEquals([], getCounts(LONG_NON_PARAGRAPH_BLOCK_COUNT));
      });

      test('does not log content that was redrawn', async () => {
        logger.logDistilledPageStructure(container);
        container.remove();
        await waitForIdle();

        assertDeepEquals([], getCounts(LONG_PARAGRAPH_COUNT));
        assertDeepEquals([], getCounts(LONG_NON_PARAGRAPH_BLOCK_COUNT));
      });

      test('does not log content that was hidden', async () => {
        // Like the loading screen, hide a parent but keep the content attached.
        const parent = document.createElement('div');
        document.body.appendChild(parent);
        parent.appendChild(container);
        logger.logDistilledPageStructure(container);
        parent.hidden = true;
        await waitForIdle();

        assertDeepEquals([], getCounts(LONG_PARAGRAPH_COUNT));
        assertDeepEquals([], getCounts(LONG_NON_PARAGRAPH_BLOCK_COUNT));
        assertDeepEquals(
            [], metrics.getArgs('recordSmartSpacingParagraphOutcome'));
      });

      test('drops pending metrics when new content is hidden', async () => {
        logger.logDistilledPageStructure(container);
        visualBrowserProxy.setIsShown.callListeners(false);
        logger.logDistilledPageStructure(container);
        await waitForIdle();

        assertDeepEquals([], getCounts(LONG_PARAGRAPH_COUNT));
      });
    });

    test('single h1 excluded from top two calculation', () => {
      // 1 h1, 2 h2s, 0 h3s, 5 h4s, 2 paragraphs
      container.appendChild(document.createElement('h1'));
      for (let i = 0; i < 2; i++) {
        container.appendChild(document.createElement('h2'));
      }
      for (let i = 0; i < 5; i++) {
        container.appendChild(document.createElement('h4'));
      }
      for (let i = 0; i < 2; i++) {
        container.appendChild(document.createElement('p'));
      }
      logger.logDistilledPageStructure(container);

      // TotalHeaderCount: 1 + 2 + 5 = 8
      // UniqueHeaderTags: h1, h2, h4 = 3
      // NumberParagraphs: 2
      // HeadingToParagraphRatio: (8 / 2) * 100 = 400
      // TopTwoHeadersCount (excluding h1): h2 (2) + h4 (5) = 7
      // TopTwoHeadersHaveMinimumTwoItems: h2 has 2, h4 has 5 -> true
      // TopTwoHeadingRatio: (2 / 5) * 100 = 40
      // MathML.PresentOnPage: false (logged for every page)

      assertEquals(6, metrics.getCallCount('recordCount'));
      assertEquals(2, metrics.getCallCount('recordBoolean'));

      const countCalls = metrics.getArgs('recordCount');
      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.TotalHeaderCount',
          countCalls[0][0]);
      assertEquals(8, countCalls[0][1]);

      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.UniqueHeaderTags',
          countCalls[1][0]);
      assertEquals(3, countCalls[1][1]);

      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.NumberParagraphs',
          countCalls[2][0]);
      assertEquals(2, countCalls[2][1]);

      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.HeadingToParagraphRatio',
          countCalls[3][0]);
      assertEquals(400, countCalls[3][1]);

      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.TopTwoHeadersCount',
          countCalls[4][0]);
      assertEquals(7, countCalls[4][1]);

      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.TopTwoHeadingRatio',
          countCalls[5][0]);
      assertEquals(40, countCalls[5][1]);

      const booleanCalls = metrics.getArgs('recordBoolean');
      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.TopTwoHeadersHaveMinimumTwoItems',
          booleanCalls[0][0]);
      assertEquals(true, booleanCalls[0][1]);
    });

    test('multiple h1s included in top two calculation', () => {
      // 5 h1s, 5 h2s, 20 h3s, 1 h4, 10 paragraphs
      for (let i = 0; i < 5; i++) {
        container.appendChild(document.createElement('h1'));
        container.appendChild(document.createElement('h2'));
      }
      for (let i = 0; i < 20; i++) {
        container.appendChild(document.createElement('h3'));
      }
      container.appendChild(document.createElement('h4'));
      for (let i = 0; i < 10; i++) {
        container.appendChild(document.createElement('p'));
      }
      logger.logDistilledPageStructure(container);

      // TotalHeaderCount: 5 + 5 + 20 + 1 = 31
      // UniqueHeaderTags: h1, h2, h3, h4 = 4
      // NumberParagraphs: 10
      // HeadingToParagraphRatio: Math.round((31 / 10) * 100) = 310
      // TopTwoHeadersCount (h1 and h2): 5 + 5 = 10
      // TopTwoHeadersHaveMinimumTwoItems: h1 has 5, h2 has 5 -> true
      // TopTwoHeadingRatio: (5 / 5) * 100 = 100
      // MathML.PresentOnPage: false (logged for every page)

      assertEquals(6, metrics.getCallCount('recordCount'));
      assertEquals(2, metrics.getCallCount('recordBoolean'));

      const countCalls = metrics.getArgs('recordCount');
      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.TotalHeaderCount',
          countCalls[0][0]);
      assertEquals(31, countCalls[0][1]);

      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.UniqueHeaderTags',
          countCalls[1][0]);
      assertEquals(4, countCalls[1][1]);

      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.NumberParagraphs',
          countCalls[2][0]);
      assertEquals(10, countCalls[2][1]);

      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.HeadingToParagraphRatio',
          countCalls[3][0]);
      assertEquals(310, countCalls[3][1]);

      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.TopTwoHeadersCount',
          countCalls[4][0]);
      assertEquals(10, countCalls[4][1]);

      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.TopTwoHeadingRatio',
          countCalls[5][0]);
      assertEquals(100, countCalls[5][1]);

      const booleanCalls = metrics.getArgs('recordBoolean');
      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.TopTwoHeadersHaveMinimumTwoItems',
          booleanCalls[0][0]);
      assertEquals(true, booleanCalls[0][1]);
    });

    test('zero paragraphs and single header type', () => {
      // 1 h1, 5 h2s, 0 paragraphs
      container.appendChild(document.createElement('h1'));
      for (let i = 0; i < 5; i++) {
        container.appendChild(document.createElement('h2'));
      }
      logger.logDistilledPageStructure(container);

      // TotalHeaderCount: 6
      // UniqueHeaderTags: 2
      // NumberParagraphs: 0
      // HeadingToParagraphRatio: not logged (0 paragraphs)
      // TopTwoHeadersCount (excluding h1): h2 (5), no second header -> 5
      // TopTwoHeadersHaveMinimumTwoItems: no second header -> false
      // TopTwoHeadingRatio: not logged (no second header)
      // MathML.PresentOnPage: false (logged for every page)

      assertEquals(4, metrics.getCallCount('recordCount'));
      assertEquals(2, metrics.getCallCount('recordBoolean'));

      const countCalls = metrics.getArgs('recordCount');
      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.TotalHeaderCount',
          countCalls[0][0]);
      assertEquals(6, countCalls[0][1]);

      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.UniqueHeaderTags',
          countCalls[1][0]);
      assertEquals(2, countCalls[1][1]);

      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.NumberParagraphs',
          countCalls[2][0]);
      assertEquals(0, countCalls[2][1]);

      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.TopTwoHeadersCount',
          countCalls[3][0]);
      assertEquals(5, countCalls[3][1]);

      const booleanCalls = metrics.getArgs('recordBoolean');
      assertEquals(
          'Accessibility.ReadAnything.DistilledPageStructure.TopTwoHeadersHaveMinimumTwoItems',
          booleanCalls[0][0]);
      assertEquals(false, booleanCalls[0][1]);
    });

    test('logs pdf structure for pdfs', () => {
      visualBrowserProxy.pdf = true;
      for (let i = 0; i < 5; i++) {
        container.appendChild(document.createElement('h1'));
        container.appendChild(document.createElement('h2'));
      }
      container.appendChild(document.createElement('h3'));
      for (let i = 0; i < 30; i++) {
        container.appendChild(document.createElement('p'));
      }

      logger.logDistilledPageStructure(container);

      assertNotEquals(0, metrics.getCallCount('recordCount'));
      const countCalls = metrics.getArgs('recordCount');
      const h1Metric = countCalls.find(
          args => args[0] === 'Accessibility.ReadAnything.Pdf.Headings.H1');
      assertTrue(!!h1Metric);
      assertEquals(5, h1Metric[1]);

      const h2Metric = countCalls.find(
          args => args[0] === 'Accessibility.ReadAnything.Pdf.Headings.H2');
      assertTrue(!!h2Metric);
      assertEquals(5, h2Metric[1]);

      const h3Metric = countCalls.find(
          args => args[0] === 'Accessibility.ReadAnything.Pdf.Headings.H3');
      assertTrue(!!h3Metric);
      assertEquals(1, h3Metric[1]);

      const h4Metric = countCalls.find(
          args => args[0] === 'Accessibility.ReadAnything.Pdf.Headings.H4');
      assertTrue(!!h4Metric);
      assertEquals(0, h4Metric[1]);

      const h5Metric = countCalls.find(
          args => args[0] === 'Accessibility.ReadAnything.Pdf.Headings.H5');
      assertTrue(!!h5Metric);
      assertEquals(0, h5Metric[1]);

      const h6Metric = countCalls.find(
          args => args[0] === 'Accessibility.ReadAnything.Pdf.Headings.H6');
      assertTrue(!!h6Metric);
      assertEquals(0, h6Metric[1]);

      const pMetric = countCalls.find(
          args =>
              args[0] === 'Accessibility.ReadAnything.Pdf.NumberParagraphs');
      assertTrue(!!pMetric);
      assertEquals(30, pMetric[1]);

      const ratioMetric = countCalls.find(args => {
        return args[0] ===
            'Accessibility.ReadAnything.Pdf.HeadingToParagraphRatio';
      });
      assertTrue(!!ratioMetric);
      assertNotEquals(0, ratioMetric[1]);
    });
  });
  test('logDistilledPageStructure logs key points correctly', () => {
    // Setup wordCountContainer
    const container = document.createElement('div');

    // Add h1 which should be ignored
    const h1 = document.createElement('h1');
    h1.textContent = 'Summary of the article';
    container.appendChild(h1);

    // Test baseLanguageForSpeech is checked
    audioBrowserProxy.baseLanguageForSpeech = 'en-US';
    logger.logDistilledPageStructure(container);

    const booleanMetrics1 = metrics.getArgs('recordBoolean');
    const inReadingModeMetric1 = booleanMetrics1.find((args: [
                                                        string, boolean
                                                      ]) => {
      return args[0] ===
          'Accessibility.ReadAnything.PageStructure.EnglishKeyPointsInReadingMode';
    });
    assertTrue(!!inReadingModeMetric1);
    assertEquals(false, inReadingModeMetric1[1]);

    metrics.reset();

    // Add h2 which should trigger true
    const h2 = document.createElement('h2');
    h2.textContent = 'The Bottom Line';
    container.appendChild(h2);

    visualBrowserProxy.originalPageMetrics = {
      hasMathML: false,
      maybeHasKeyPoints: true,
    };

    logger.logDistilledPageStructure(container);

    // Verify true because of 'the bottom line'
    const booleanMetrics2 = metrics.getArgs('recordBoolean');
    const inReadingModeMetric2 = booleanMetrics2.find((args: [
                                                        string, boolean
                                                      ]) => {
      return args[0] ===
          'Accessibility.ReadAnything.PageStructure.EnglishKeyPointsInReadingMode';
    });
    assertTrue(!!inReadingModeMetric2);
    assertEquals(true, inReadingModeMetric2[1]);

    // Verify OnPage is also logged
    const onPageMetric = booleanMetrics2.find((args: [string, boolean]) => {
      return args[0] ===
          'Accessibility.ReadAnything.PageStructure.EnglishKeyPointsOnPage';
    });
    assertTrue(!!onPageMetric);
    assertEquals(true, onPageMetric[1]);
  });

  suite('logDistilledPageStructure MathML metrics', () => {
    let container: HTMLElement;

    setup(() => {
      container = document.createElement('div');
      // Attach to the document, as the distilled content is in production, so
      // that checkVisibility() can account for hidden ancestors.
      document.body.appendChild(container);
      // Unless a test overrides it, the original page contains MathML.
      visualBrowserProxy.originalPageMetrics.hasMathML = true;
      metrics.reset();
    });

    function getPresentOnPageMetric(): boolean|undefined {
      const booleanCalls = metrics.getArgs('recordBoolean');
      const presentCall = booleanCalls.find(
          (args: [string, boolean]) =>
              args[0] === 'Accessibility.ReadAnything.MathML.PresentOnPage');
      return presentCall ? presentCall[1] : undefined;
    }

    // Logs the structure of `container` and asserts that MathML was reported
    // as present and that `expected` was the only distillation status logged.
    function logAndAssertStatus(
        expected: ReadAnythingMathMlDistillationStatus) {
      logger.logDistilledPageStructure(container);

      assertEquals(true, getPresentOnPageMetric());
      assertEquals(1, metrics.getCallCount('recordMathMlDistillationStatus'));
      assertEquals(
          expected, metrics.getArgs('recordMathMlDistillationStatus')[0]);
    }

    function setDistilledByReadability() {
      contentBrowserProxy.activeDistillationMethod =
          contentBrowserProxy.distillationTypeReadability;
    }

    test('page without MathML logs false and no distillation status', () => {
      visualBrowserProxy.originalPageMetrics.hasMathML = false;

      logger.logDistilledPageStructure(container);

      assertEquals(false, getPresentOnPageMetric());
      assertEquals(0, metrics.getCallCount('recordMathMlDistillationStatus'));
    });

    test('ONLY_MATHML logged when distilled page has only mathml', () => {
      container.appendChild(document.createElement('math'));

      logAndAssertStatus(ReadAnythingMathMlDistillationStatus.ONLY_MATHML);
    });

    test(
        'MIXED_MATHML_AND_FALLBACK logged when distilled page has both', () => {
          container.appendChild(document.createElement('math'));
          const img = document.createElement('img');
          img.className = 'mwe-math-fallback-image-inline';
          container.appendChild(img);

          logAndAssertStatus(
              ReadAnythingMathMlDistillationStatus.MIXED_MATHML_AND_FALLBACK);
        });

    test(
        'ONLY_FALLBACK logged when distilled page has math image with math class',
        () => {
          const img = document.createElement('img');
          img.className = 'mwe-math-element';
          container.appendChild(img);

          logAndAssertStatus(
              ReadAnythingMathMlDistillationStatus.ONLY_FALLBACK);
        });

    test(
        'ONLY_FALLBACK logged when distilled page has math image with LaTeX alt',
        () => {
          const img = document.createElement('img');
          img.alt = '{\\displaystyle \\sqrt{x^2+y^2}}';
          container.appendChild(img);

          logAndAssertStatus(
              ReadAnythingMathMlDistillationStatus.ONLY_FALLBACK);
        });

    test(
        'ONLY_FALLBACK logged when distilled page has KaTeX container with content',
        () => {
          const span = document.createElement('span');
          span.className = 'katex';
          span.textContent = 'x = 1';
          container.appendChild(span);

          logAndAssertStatus(
              ReadAnythingMathMlDistillationStatus.ONLY_FALLBACK);
        });

    test(
        'ONLY_FALLBACK logged when distilled page has MathJax container with SVG',
        () => {
          const mathjax = document.createElement('mjx-container');
          const svg =
              document.createElementNS('http://www.w3.org/2000/svg', 'svg');
          mathjax.appendChild(svg);
          container.appendChild(mathjax);

          logAndAssertStatus(
              ReadAnythingMathMlDistillationStatus.ONLY_FALLBACK);
        });

    test(
        'ONLY_FALLBACK logged when distilled page has mw:Extension/math element',
        () => {
          const span = document.createElement('span');
          span.setAttribute('typeof', 'mw:Extension/math');
          span.textContent = 'E = mc^2';
          container.appendChild(span);

          logAndAssertStatus(
              ReadAnythingMathMlDistillationStatus.ONLY_FALLBACK);
        });

    test('non-math image and empty container do not count as math', () => {
      setDistilledByReadability();

      const img = document.createElement('img');
      img.alt = 'A beautiful sunset in the mountains';
      img.className = 'header-photo';
      container.appendChild(img);

      const emptyKatex = document.createElement('span');
      emptyKatex.className = 'katex';
      container.appendChild(emptyKatex);

      logAndAssertStatus(
          ReadAnythingMathMlDistillationStatus.NOT_DISTILLED_READABILITY);
    });

    test(
        'NOT_DISTILLED status matches distillation method when math is absent',
        () => {
          const p = document.createElement('p');
          p.textContent = 'Just regular text with no math elements.';
          container.appendChild(p);

          setDistilledByReadability();
          logAndAssertStatus(
              ReadAnythingMathMlDistillationStatus.NOT_DISTILLED_READABILITY);

          metrics.reset();
          contentBrowserProxy.activeDistillationMethod =
              contentBrowserProxy.distillationTypeScreen2x;
          logAndAssertStatus(
              ReadAnythingMathMlDistillationStatus.NOT_DISTILLED_SCREEN2X);
        });

    test('hidden MathML elements do not count as distilled', () => {
      setDistilledByReadability();
      const displayNoneMath = document.createElement('math');
      displayNoneMath.style.display = 'none';
      container.appendChild(displayNoneMath);

      const hiddenAttributeMath = document.createElement('math');
      hiddenAttributeMath.hidden = true;
      container.appendChild(hiddenAttributeMath);

      logAndAssertStatus(
          ReadAnythingMathMlDistillationStatus.NOT_DISTILLED_READABILITY);
    });

    test('hidden math fallbacks do not count as distilled', () => {
      setDistilledByReadability();
      const displayNoneImg = document.createElement('img');
      displayNoneImg.className = 'mwe-math-fallback-image-inline';
      displayNoneImg.style.display = 'none';
      container.appendChild(displayNoneImg);

      const hiddenAttributeImg = document.createElement('img');
      hiddenAttributeImg.className = 'mwe-math-fallback-image-inline';
      hiddenAttributeImg.hidden = true;
      container.appendChild(hiddenAttributeImg);

      // A math container whose only child is hidden.
      const span = document.createElement('span');
      span.setAttribute('typeof', 'mw:Extension/math');
      const latexImg = document.createElement('img');
      latexImg.alt = '{\\displaystyle \\mathbb{R}^n}';
      latexImg.style.display = 'none';
      span.appendChild(latexImg);
      container.appendChild(span);

      logAndAssertStatus(
          ReadAnythingMathMlDistillationStatus.NOT_DISTILLED_READABILITY);
    });

    test(
        'visible MathML among hidden MathML and fallback logs ONLY_MATHML',
        () => {
          const hiddenMath = document.createElement('math');
          hiddenMath.style.display = 'none';
          container.appendChild(hiddenMath);

          const visibleMath = document.createElement('math');
          container.appendChild(visibleMath);

          const hiddenImg = document.createElement('img');
          hiddenImg.className = 'mwe-math-fallback-image-inline';
          hiddenImg.style.display = 'none';
          container.appendChild(hiddenImg);

          logAndAssertStatus(ReadAnythingMathMlDistillationStatus.ONLY_MATHML);
        });

    test(
        'visible fallback among hidden MathML and fallback logs ONLY_FALLBACK',
        () => {
          const hiddenMath = document.createElement('math');
          hiddenMath.style.display = 'none';
          container.appendChild(hiddenMath);

          const hiddenImg = document.createElement('img');
          hiddenImg.className = 'mwe-math-fallback-image-inline';
          hiddenImg.style.display = 'none';
          container.appendChild(hiddenImg);

          const visibleImg = document.createElement('img');
          visibleImg.className = 'mwe-math-fallback-image-inline';
          container.appendChild(visibleImg);

          logAndAssertStatus(
              ReadAnythingMathMlDistillationStatus.ONLY_FALLBACK);
        });

    test(
        'realistic Wikipedia formula with hidden MathML and hidden fallback image logs NOT_DISTILLED_READABILITY',
        () => {
          setDistilledByReadability();

          // Simulates Wikipedia's <span typeof="mw:Extension/math"> wrapping
          // visually-hidden MathML and an <img> that is hidden when images are
          // toggled off in Reading Mode.
          const span = document.createElement('span');
          span.setAttribute('typeof', 'mw:Extension/math');

          const mathWrapper = document.createElement('span');
          mathWrapper.className = 'mwe-math-mathml-inline';
          mathWrapper.style.display = 'none';
          mathWrapper.appendChild(document.createElement('math'));
          span.appendChild(mathWrapper);

          const img = document.createElement('img');
          img.className = 'mwe-math-fallback-image-inline';
          img.style.display = 'none';
          span.appendChild(img);

          container.appendChild(span);

          logAndAssertStatus(
              ReadAnythingMathMlDistillationStatus.NOT_DISTILLED_READABILITY);
        });
  });
});
