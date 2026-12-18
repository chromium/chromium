// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import type {CrIconButtonElement} from '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import type {AiFeedbackDialogElement, AiPlaybackHeaderElement, AppElement, ContentController, LanguageToastElement, LineFocusController, SpeechController, VoiceLanguageController, VoiceNotificationManager} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {AiFeedbackState, AiNegativeFeedbackReason, Colors, ContentType, HighlightGranularity, LetterSpacing, LineFocus, LineFocusMovement, LineFocusStyle, LineSpacing, ReadAloudSettingsChange, ReadAnythingAiPlaybackFeedbackDialogOutcome, ReadAnythingSettingsAction, ReadAnythingSettingsChange, ReadAnythingWebUiOwner, ToolbarEvent} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertArrayEquals, assertDeepEquals, assertEquals, assertFalse, assertLT, assertNotEquals, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {keyDownOn} from 'chrome-untrusted://webui-test/keyboard_mock_interactions.js';
import {eventToPromise, hasStyle, microtasksFinished, whenCheck} from 'chrome-untrusted://webui-test/test_util.js';

import type {AppTestFlags} from './common.js';
import {assertFontsEqual, createAndSetVoices, createSpeechSynthesisVoice, emitEvent, getLineFocusPadding, setContent, setupAppTestEnvironment, setupBasicSpeech, stubAnimationFrame} from './common.js';
import type {TestAudioBrowserProxy} from './test_audio_browser_proxy.js';
import type {TestContentBrowserProxy} from './test_content_browser_proxy.js';
import type {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';
import type {TestReadAloudModel} from './test_read_aloud_model.js';
import type {TestSpeechBrowserProxy} from './test_speech_browser_proxy.js';
import type {TestVisualBrowserProxy} from './test_visual_browser_proxy.js';

suite('AppReceivesToolbarChanges', () => {
  let app: AppElement;
  let audioBrowserProxy: TestAudioBrowserProxy;
  let contentBrowserProxy: TestContentBrowserProxy;
  let contentController: ContentController;
  let lineFocusController: LineFocusController;
  let metrics: TestMetricsBrowserProxy;
  let notificationManager: VoiceNotificationManager;
  let readAloudModel: TestReadAloudModel;
  let speech: TestSpeechBrowserProxy;
  let speechController: SpeechController;
  let visualBrowserProxy: TestVisualBrowserProxy;
  let voiceLanguageController: VoiceLanguageController;

  function containerLetterSpacing(): number {
    return +window.getComputedStyle(app.$.container)
                .getPropertyValue('--letter-spacing')
                .replace('em', '');
  }

  function containerLineSpacing(): number {
    return +window.getComputedStyle(app.$.container)
                .getPropertyValue('--line-height');
  }

  function containerFontSize(): number {
    return +window.getComputedStyle(app.$.container)
                .getPropertyValue('--font-size')
                .replace('em', '');
  }

  function containerFont(): string {
    return window.getComputedStyle(app.$.container)
        .getPropertyValue('font-family');
  }

  function emitFont(fontName: string): void {
    emitEvent(app, ToolbarEvent.FONT, {detail: {data: fontName}});
  }

  function emitFontSize(increase: boolean): void {
    emitEvent(app, ToolbarEvent.FONT_SIZE, {detail: {data: increase}});
  }

  function emitLineSpacing(spacingEnumValue: LineSpacing): void {
    emitEvent(
        app, ToolbarEvent.LINE_SPACING, {detail: {data: spacingEnumValue}});
  }

  function emitLetterSpacing(spacingEnumValue: LetterSpacing): void {
    emitEvent(
        app, ToolbarEvent.LETTER_SPACING, {detail: {data: spacingEnumValue}});
  }

  function emitColorTheme(colorEnumValue: Colors): void {
    emitEvent(app, ToolbarEvent.THEME, {detail: {data: colorEnumValue}});
  }

  function emitRate(rate: number): void {
    emitEvent(app, ToolbarEvent.RATE, {detail: {data: rate}});
  }

  function emitHighlight(granularity: HighlightGranularity): void {
    emitEvent(
        app, ToolbarEvent.HIGHLIGHT_CHANGE, {detail: {data: granularity}});
  }

  function emitPlayPause(): Promise<void> {
    emitEvent(app, ToolbarEvent.PLAY_PAUSE);
    return microtasksFinished();
  }

  async function setupApp(flags?: AppTestFlags): Promise<void> {
    const result = await setupAppTestEnvironment(flags);
    app = result.app;
    audioBrowserProxy = result.audioBrowserProxy;
    contentBrowserProxy = result.contentBrowserProxy;
    contentController = result.contentController;
    lineFocusController = result.lineFocusController;
    metrics = result.metrics;
    notificationManager = result.notificationManager;
    readAloudModel = result.readAloudModel;
    speech = result.speech;
    speechController = result.speechController;
    visualBrowserProxy = result.visualBrowserProxy;
    voiceLanguageController = result.voiceLanguageController;
  }

  setup(() => setupApp());

  test('on letter spacing change container letter spacing updated', () => {
    const letterSpacings = [
      LetterSpacing.kStandard,
      LetterSpacing.kWide,
      LetterSpacing.kVeryWide,
    ];
    for (const letterSpacing of letterSpacings) {
      emitLetterSpacing(letterSpacing);
      assertEquals(
          visualBrowserProxy.getLetterSpacingValue(letterSpacing),
          containerLetterSpacing());
    }
  });

  test('on line spacing change container line spacing updated', () => {
    const lineSpacings = [
      LineSpacing.kStandard,
      LineSpacing.kLoose,
      LineSpacing.kVeryLoose,
    ];
    for (const lineSpacing of lineSpacings) {
      emitLineSpacing(lineSpacing);
      assertEquals(
          visualBrowserProxy.getLineSpacingValue(lineSpacing),
          containerLineSpacing());
    }
  });

  test('on font size change container font size updated', () => {
    const startingSize = visualBrowserProxy.fontSize;
    emitFontSize(true);
    assertEquals(startingSize + 1, containerFontSize());

    emitFontSize(true);
    assertEquals(startingSize + 2, containerFontSize());

    emitFontSize(false);
    assertEquals(startingSize + 1, containerFontSize());
  });

  suite('on color theme change', () => {
    test('color theme updates container colors', () => {
      // Set background color css variables. In prod code this is done in a
      // parent element.
      app.style.setProperty(
          '--color-read-anything-background-dark', 'DarkSlateGray');
      app.style.setProperty(
          '--color-read-anything-background-light', 'LightGray');
      app.style.setProperty(
          '--color-read-anything-background-yellow', 'yellow');
      app.style.setProperty('--color-read-anything-background-blue', 'blue');
      app.style.setProperty(
          '--color-read-anything-background-high-contrast', 'HighContrast');
      app.style.setProperty(
          '--color-read-anything-background-low-contrast-light',
          'LowContrastLight');
      app.style.setProperty(
          '--color-read-anything-background-low-contrast-dark',
          'LowContrastDark');

      emitColorTheme(Colors.kDark);
      assertTrue(
          hasStyle(app.$.container, '--background-color', 'DarkSlateGray'));

      emitColorTheme(Colors.kLight);
      assertTrue(hasStyle(app.$.container, '--background-color', 'LightGray'));

      emitColorTheme(Colors.kYellow);
      assertTrue(hasStyle(app.$.container, '--background-color', 'yellow'));

      emitColorTheme(Colors.kBlue);
      assertTrue(hasStyle(app.$.container, '--background-color', 'blue'));

      emitColorTheme(Colors.kHighContrast);
      assertTrue(
          hasStyle(app.$.container, '--background-color', 'HighContrast'));

      emitColorTheme(Colors.kLowContrastLight);
      assertTrue(
          hasStyle(app.$.container, '--background-color', 'LowContrastLight'));

      emitColorTheme(Colors.kLowContrastDark);
      assertTrue(
          hasStyle(app.$.container, '--background-color', 'LowContrastDark'));
    });

    test('default theme uses default colors', () => {
      // Set background color css variables. In prod code this is done in a
      // parent element.
      app.style.setProperty('--color-sys-base-container-elevated', 'grey');
      emitColorTheme(Colors.kDefault);

      assertTrue(hasStyle(app.$.container, '--background-color', 'grey'));
    });
  });

  test('on font change font updates container font', () => {
    const font1 = 'Andika';
    emitFont(font1);
    assertFontsEqual(containerFont(), font1);

    const font2 = 'Comic Neue';
    emitFont(font2);
    assertFontsEqual(containerFont(), font2);
  });

  test(
      'connected callback adds line focus mouse listener in toolbar',
      async () => {
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
            {detail: {data: LineFocusMovement.CURSOR}});
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_STYLE,
            {detail: {data: LineFocusStyle.UNDERLINE}});
        await microtasksFinished();
        let mouseMoveInToolbar = false;
        let mouseMove = false;
        lineFocusController.onMouseMove = () => {
          mouseMove = true;
        };
        lineFocusController.onMouseMoveInToolbar = () => {
          mouseMoveInToolbar = true;
        };

        app.$.toolbar.dispatchEvent(new MouseEvent('mousemove', {clientY: 10}));

        assertTrue(mouseMoveInToolbar);
        assertFalse(mouseMove);
      });

  test('line focus shortcut updates padding', async () => {
    // Start with static line focus on.
    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
        {detail: {data: LineFocusMovement.STATIC}});
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.UNDERLINE}});
    await microtasksFinished();
    assertEquals(0, getLineFocusPadding(app));
    // Ensure there's content so that padding can be added.
    app.updateContent();
    await whenCheck(app.$.container, () => getLineFocusPadding(app) !== 0);
    assertLT(0, getLineFocusPadding(app));

    // Toggling off should remove padding.
    keyDownOn(app, 0, ['alt'], 'l');
    await microtasksFinished();
    assertEquals(0, getLineFocusPadding(app));

    // Toggling on should add padding.
    keyDownOn(app, 0, ['alt'], 'l');
    await microtasksFinished();
    assertLT(0, getLineFocusPadding(app));
  });

  test('line focus style change updates line focus', async () => {
    app.updateContent();
    await microtasksFinished();
    const lineFocus = app.$.lineFocus;
    assertTrue(!!lineFocus);

    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
    await microtasksFinished();

    const expectedData = LineFocusStyle.UNDERLINE;
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE, {detail: {data: expectedData}});
    await microtasksFinished();
    assertEquals('block', window.getComputedStyle(lineFocus).display);
    assertEquals(expectedData, lineFocusController.getCurrentLineFocusStyle());

    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: false}});
    await microtasksFinished();
    assertEquals('none', window.getComputedStyle(lineFocus).display);
    assertFalse(lineFocusController.isEnabled());
  });

  test('line focus style change updates padding', async () => {
    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
        {detail: {data: LineFocusMovement.STATIC}});
    // The app needs content so it has a non-zero height.
    app.updateContent();
    await microtasksFinished();

    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.UNDERLINE}});
    await whenCheck(
        app, () => window.getComputedStyle(app.$.container).paddingTop !== '');
    const padding =
        +window.getComputedStyle(app.$.container).paddingTop.replace('px', '');
    assertLT(0, padding);

    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: false}});
    await microtasksFinished();
    assertEquals('0px', window.getComputedStyle(app.$.container).paddingTop);
  });

  test('line focus movement change updates line focus', () => {
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
        {detail: {data: LineFocusMovement.CURSOR}});
    assertEquals(
        LineFocusMovement.CURSOR,
        lineFocusController.getCurrentLineFocusMovement());

    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
        {detail: {data: LineFocusMovement.STATIC}});
    assertEquals(
        LineFocusMovement.STATIC,
        lineFocusController.getCurrentLineFocusMovement());
  });

  test('line focus movement change updates padding', async () => {
    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.UNDERLINE}});
    // The app needs content so it has a non-zero height.
    app.updateContent();

    let expectedData = LineFocusMovement.CURSOR;
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_MOVEMENT, {detail: {data: expectedData}});
    await microtasksFinished();
    assertEquals('', app.$.container.style.paddingTop);

    expectedData = LineFocusMovement.STATIC;
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_MOVEMENT, {detail: {data: expectedData}});
    await microtasksFinished();
    const padding =
        +window.getComputedStyle(app.$.container).paddingTop.replace('px', '');
    assertLT(0, padding);
  });

  test('line focus classes update line focus padding', async () => {
    app.updateContent();
    await microtasksFinished();
    const lineFocus = app.$.lineFocus;
    assertTrue(!!lineFocus);

    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
    await microtasksFinished();

    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.UNDERLINE}});
    await microtasksFinished();
    assertTrue(lineFocus.classList.contains('line-mode'));
    assertEquals('8px', window.getComputedStyle(lineFocus).left);
    assertEquals('8px', window.getComputedStyle(lineFocus).right);

    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.SMALL_WINDOW}});
    await microtasksFinished();
    assertTrue(lineFocus.classList.contains('window-mode'));
    assertEquals('0px', window.getComputedStyle(lineFocus).left);
    assertEquals('0px', window.getComputedStyle(lineFocus).right);
  });

  test('immersive view updates line focus padding', async () => {
    app.isImmersiveMode = () => true;
    app.updateContent();
    await microtasksFinished();
    const lineFocus = app.$.lineFocus;
    assertTrue(!!lineFocus);

    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
    await microtasksFinished();

    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.UNDERLINE}});
    await microtasksFinished();
    assertTrue(lineFocus.classList.contains('line-mode'));
    assertEquals('8px', window.getComputedStyle(lineFocus).left);
    assertEquals('14px', window.getComputedStyle(lineFocus).right);

    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.SMALL_WINDOW}});
    await microtasksFinished();
    assertTrue(lineFocus.classList.contains('window-mode'));
    assertEquals('0px', window.getComputedStyle(lineFocus).left);
    assertEquals('0px', window.getComputedStyle(lineFocus).right);
  });

  test(
      'line focus movement change does nothing with line focus off',
      async () => {
        emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: false}});
        // The app needs content so it has a non-zero height.
        app.updateContent();

        let expectedData = LineFocusMovement.CURSOR;
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
            {detail: {data: expectedData}});
        await microtasksFinished();
        assertEquals('', app.$.container.style.paddingTop);

        expectedData = LineFocusMovement.STATIC;
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
            {detail: {data: expectedData}});
        await microtasksFinished();
        assertEquals('', app.$.container.style.paddingTop);
      });

  test('font size change updates line focus line height', async () => {
    app.updateContent();
    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.UNDERLINE}});
    await microtasksFinished();
    const startingHeight =
        app.$.lineFocus.style.getPropertyValue('--line-focus-height');

    visualBrowserProxy.fontSize = 3;
    emitFontSize(true);
    await microtasksFinished();

    const newHeight =
        app.$.lineFocus.style.getPropertyValue('--line-focus-height');
    assertEquals('8px', newHeight);
    assertNotEquals(startingHeight, newHeight);
  });

  test(
      'font size change does not change line focus window height', async () => {
        emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_STYLE,
            {detail: {data: LineFocusStyle.SMALL_WINDOW}});
        await microtasksFinished();
        const startingHeight =
            app.$.lineFocus.style.getPropertyValue('--line-focus-height');

        visualBrowserProxy.fontSize = 3;
        emitFontSize(true);
        await microtasksFinished();

        const newHeight =
            app.$.lineFocus.style.getPropertyValue('--line-focus-height');
        assertEquals(startingHeight, newHeight);
      });

  test('line focus is not shown on empty page', async () => {
    // Enable line focus and set style on an empty page.
    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.UNDERLINE}});
    await microtasksFinished();

    // Verify line focus element is hidden and line focus display style is
    // none.
    assertTrue(app.$.lineFocus.hasAttribute('hidden'));
    assertEquals('none', app.style.getPropertyValue('--line-focus-display'));
  });

  test(
      'toggling line focus on empty page does not set dark toolbar icon color',
      async () => {
        // Set line focus style to window mode while line focus is disabled.
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_STYLE,
            {detail: {data: LineFocusStyle.SMALL_WINDOW}});
        await microtasksFinished();

        // Enable line focus while page is empty.
        emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
        await microtasksFinished();

        assertNotEquals(
            'var(--color-read-anything-toolbar-icon-dark)',
            app.style.getPropertyValue('--toolbar-icon-color'));
      });

  test(
      'line focus style applied to toolbar icon color when content' +
          ' becomes available',
      async () => {
        // Enable line focus and set to window mode while page is empty.
        emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_STYLE,
            {detail: {data: LineFocusStyle.SMALL_WINDOW}});
        await microtasksFinished();

        assertNotEquals(
            'var(--color-read-anything-toolbar-icon-dark)',
            app.style.getPropertyValue('--toolbar-icon-color'));

        // Draw content on the page so content state becomes HAS_CONTENT.
        app.updateContent();
        await microtasksFinished();

        assertEquals(
            'var(--color-read-anything-toolbar-icon-dark)',
            app.style.getPropertyValue('--toolbar-icon-color'));
      });

  suite('on language toggle', () => {
    function emitLanguageToggle(lang: string) {
      emitEvent(app, ToolbarEvent.LANGUAGE_TOGGLE, {detail: {language: lang}});
    }

    test('enabled languages are added', () => {
      const firstLanguage = 'en-us';
      emitLanguageToggle(firstLanguage);
      assertTrue(voiceLanguageController.isLangEnabled(firstLanguage));
      assertTrue(audioBrowserProxy.getLanguagesEnabledInPref().includes(
          firstLanguage));

      const secondLanguage = 'fr';
      emitLanguageToggle(secondLanguage);
      assertTrue(voiceLanguageController.isLangEnabled(secondLanguage));
      assertTrue(audioBrowserProxy.getLanguagesEnabledInPref().includes(
          secondLanguage));
    });

    test('disabled languages are removed', () => {
      const firstLanguage = 'en-us';
      emitLanguageToggle(firstLanguage);
      assertTrue(voiceLanguageController.isLangEnabled(firstLanguage));
      assertTrue(audioBrowserProxy.getLanguagesEnabledInPref().includes(
          firstLanguage));

      emitLanguageToggle(firstLanguage);
      assertFalse(voiceLanguageController.isLangEnabled(firstLanguage));
      assertFalse(audioBrowserProxy.getLanguagesEnabledInPref().includes(
          firstLanguage));
    });

    test('language toggle is logged', async () => {
      emitLanguageToggle('en-us');
      assertEquals(
          ReadAloudSettingsChange.LANGUAGE_TOGGLE,
          await metrics.whenCalled('recordSpeechSettingsChange'));
    });
  });

  test('on speech rate change speech rate updated', async () => {
    setupBasicSpeech(speech);
    readAloudModel.setInitialized(true);
    const node = setContent('we mean no harm', readAloudModel);
    app.updateContent();
    app.$.container.appendChild(node);
    await emitPlayPause();

    emitRate(2);
    assertEquals(2, speech.getCallCount('speak'));

    emitRate(0.5);
    assertEquals(3, speech.getCallCount('speak'));

    emitRate(4);
    assertEquals(4, speech.getCallCount('speak'));

    const speechRates =
        speech.getArgs('speak').map(utterance => utterance.rate);

    // The 4x speech rate is capped on non-ChromeOS

    // <if expr="not is_chromeos">
    assertArrayEquals([1, 2, 0.5, 2], speechRates);
    // </if>

    // <if expr="is_chromeos">
    assertArrayEquals([1, 2, 0.5, 4], speechRates);
    // </if>
  });

  test('on voice selected, current voice updated and logged', async () => {
    const voice = createSpeechSynthesisVoice({lang: 'es-us', name: 'Poodle'});
    emitEvent(app, ToolbarEvent.VOICE, {detail: {selectedVoice: voice}});
    assertEquals(voice, voiceLanguageController.getCurrentVoice());
    assertEquals(
        ReadAloudSettingsChange.VOICE_NAME_CHANGE,
        await metrics.whenCalled('recordSpeechSettingsChange'));
  });

  test(
      'on candidate voice selected while playing, switches voice without' +
          ' logging settings change',
      async () => {
        visualBrowserProxy.readAnythingImprovedUiEnabled = true;
        setupBasicSpeech(speech);
        readAloudModel.setInitialized(true);
        const node = setContent('we mean no harm', readAloudModel);
        app.$.container.appendChild(node);
        const committedVoice =
            createSpeechSynthesisVoice({lang: 'en-us', name: 'Beagle'});
        const candidateVoice =
            createSpeechSynthesisVoice({lang: 'es-us', name: 'Poodle'});
        voiceLanguageController.setUserPreferredVoice(committedVoice);
        await emitPlayPause();
        metrics.reset();
        speech.reset();

        emitEvent(
            app, ToolbarEvent.CANDIDATE_VOICE, {detail: {candidateVoice}});
        await microtasksFinished();

        assertEquals(candidateVoice, speechController.getActiveVoice());
        assertEquals(committedVoice, voiceLanguageController.getCurrentVoice());
        assertEquals(1, speech.getCallCount('speak'));
        assertEquals(0, metrics.getCallCount('recordSpeechSettingsChange'));
      });

  test(
      'on candidate voice selected with improved UI disabled, does not' +
          ' switch voice',
      async () => {
        visualBrowserProxy.readAnythingImprovedUiEnabled = false;
        const committedVoice =
            createSpeechSynthesisVoice({lang: 'en-us', name: 'Beagle'});
        const candidateVoice =
            createSpeechSynthesisVoice({lang: 'es-us', name: 'Poodle'});
        voiceLanguageController.setUserPreferredVoice(committedVoice);

        emitEvent(
            app, ToolbarEvent.CANDIDATE_VOICE, {detail: {candidateVoice}});
        await microtasksFinished();

        assertEquals(committedVoice, speechController.getActiveVoice());
        assertEquals(committedVoice, voiceLanguageController.getCurrentVoice());
      });

  test(
      'on voice saved after candidate voice selected, logs change without' +
          ' restarting speech',
      async () => {
        visualBrowserProxy.readAnythingImprovedUiEnabled = true;
        setupBasicSpeech(speech);
        readAloudModel.setInitialized(true);
        const node = setContent('we mean no harm', readAloudModel);
        app.$.container.appendChild(node);
        const committedVoice =
            createSpeechSynthesisVoice({lang: 'en-us', name: 'Beagle'});
        const candidateVoice =
            createSpeechSynthesisVoice({lang: 'es-us', name: 'Poodle'});
        voiceLanguageController.setUserPreferredVoice(committedVoice);
        await emitPlayPause();
        emitEvent(
            app, ToolbarEvent.CANDIDATE_VOICE, {detail: {candidateVoice}});
        await microtasksFinished();
        metrics.reset();
        speech.reset();

        emitEvent(
            app, ToolbarEvent.VOICE, {detail: {selectedVoice: candidateVoice}});
        await microtasksFinished();

        assertEquals(candidateVoice, speechController.getActiveVoice());
        assertEquals(candidateVoice, voiceLanguageController.getCurrentVoice());
        assertEquals(0, speech.getCallCount('speak'));
        assertEquals(
            ReadAloudSettingsChange.VOICE_NAME_CHANGE,
            await metrics.whenCalled('recordSpeechSettingsChange'));
      });

  test(
      'on voice saved without net change, does not log settings change',
      async () => {
        visualBrowserProxy.readAnythingImprovedUiEnabled = true;
        const committedVoice =
            createSpeechSynthesisVoice({lang: 'en-us', name: 'Beagle'});
        const candidateVoice =
            createSpeechSynthesisVoice({lang: 'es-us', name: 'Poodle'});
        voiceLanguageController.setUserPreferredVoice(committedVoice);
        emitEvent(
            app, ToolbarEvent.CANDIDATE_VOICE, {detail: {candidateVoice}});
        emitEvent(
            app, ToolbarEvent.CANDIDATE_VOICE,
            {detail: {candidateVoice: committedVoice}});
        await microtasksFinished();
        metrics.reset();

        emitEvent(
            app, ToolbarEvent.VOICE, {detail: {selectedVoice: committedVoice}});
        await microtasksFinished();

        assertEquals(committedVoice, speechController.getActiveVoice());
        assertEquals(committedVoice, voiceLanguageController.getCurrentVoice());
        assertEquals(0, metrics.getCallCount('recordSpeechSettingsChange'));
      });

  test('on language selected, accent change is logged', async () => {
    emitEvent(
        app, ToolbarEvent.LANGUAGE_SELECTED, {detail: {language: 'en-us'}});
    assertEquals(
        ReadAloudSettingsChange.ACCENT_CHANGE,
        await metrics.whenCalled('recordSpeechSettingsChange'));
  });

  suite('play/pause', () => {
    setup(() => {
      readAloudModel.setInitialized(true);
      const node = setContent('We come in peace', readAloudModel);
      app.$.container.appendChild(node);
    });

    test('on first click starts speech', async () => {
      await emitPlayPause();
      assertTrue(speechController.isSpeechActive());
      assertTrue(speechController.isSpeechTreeInitialized());
      assertTrue(speechController.hasSpeechBeenTriggered());
    });

    test('on second click stops speech', async () => {
      await emitPlayPause();
      await emitPlayPause();

      assertFalse(speechController.isSpeechActive());
      assertTrue(speechController.isSpeechTreeInitialized());
      assertTrue(speechController.hasSpeechBeenTriggered());
    });

    test('voice change while playing restarts speech', async () => {
      setupBasicSpeech(speech);
      await emitPlayPause();
      createAndSetVoices(speech, [
        {lang: 'en', name: 'Google Sheldon'},
        {lang: 'en', name: 'Google Mary'},
      ]);
      speech.reset();

      emitEvent(
          app, ToolbarEvent.VOICE,
          {detail: {selectedVoice: speech.getVoices()[1]}});

      assertEquals(2, speech.getCallCount('cancel'));
      assertEquals(1, speech.getCallCount('speak'));
      assertEquals(0, speech.getCallCount('pause'));
    });

    test('not playable until speech engine loads', async () => {
      setupBasicSpeech(speech);
      contentController.setState(ContentType.HAS_CONTENT);
      await microtasksFinished();
      assertTrue(app.$.toolbar.isReadAloudPlayable);

      await emitPlayPause();
      assertFalse(app.$.toolbar.isReadAloudPlayable);

      speech.getArgs('speak')[0].onstart();
      await microtasksFinished();
      assertTrue(app.$.toolbar.isReadAloudPlayable);
    });

    suite('on keyboard k pressed', () => {
      let kPress: KeyboardEvent;
      let repeatedKPress: KeyboardEvent;

      setup(() => {
        kPress = new KeyboardEvent('keydown', {key: 'k'});
        repeatedKPress = new KeyboardEvent('keydown', {key: 'k', repeat: true});
      });

      test('first press plays', async () => {
        document.dispatchEvent(kPress);
        await microtasksFinished();

        assertTrue(speechController.isSpeechActive());
        assertEquals(0, metrics.getCallCount('recordSpeechStopSource'));
      });

      test('second press pauses', async () => {
        document.dispatchEvent(kPress);
        document.dispatchEvent(kPress);
        await microtasksFinished();

        assertFalse(speechController.isSpeechActive());
        assertEquals(
            audioBrowserProxy.keyboardShortcutStopSource,
            await metrics.whenCalled('recordSpeechStopSource'));
      });

      test('repeated press does not play', async () => {
        document.dispatchEvent(repeatedKPress);
        await microtasksFinished();

        assertFalse(speechController.isSpeechActive());
        assertEquals(0, metrics.getCallCount('recordSpeechStopSource'));
      });

      test('repeated press does not pause', async () => {
        document.dispatchEvent(kPress);
        document.dispatchEvent(repeatedKPress);
        await microtasksFinished();

        assertTrue(speechController.isSpeechActive());
        assertEquals(0, metrics.getCallCount('recordSpeechStopSource'));
      });

      test('other key presses do not play', async () => {
        const fPress = new KeyboardEvent('keydown', {key: 'f'});
        document.dispatchEvent(fPress);
        await microtasksFinished();

        assertFalse(speechController.isSpeechActive());
        assertEquals(0, metrics.getCallCount('recordSpeechStopSource'));
      });
    });
  });

  suite('with highlight granularity menu', () => {
    function highlightColor(): string {
      return window.getComputedStyle(app.$.container)
          .getPropertyValue('--current-highlight-bg-color');
    }

    setup(() => {
      app.updateContent();
    });

    test('new theme uses colored highlight with highlights on', () => {
      emitHighlight(HighlightGranularity.kWord);
      emitColorTheme(Colors.kBlue);
      assertNotEquals('transparent', highlightColor());
    });

    test('new theme uses transparent highlight with highlights off', () => {
      emitHighlight(HighlightGranularity.kOff);
      emitColorTheme(Colors.kYellow);
      assertEquals('transparent', highlightColor());
    });
  });

  suite('on granularity change', () => {
    setup(() => {
      setupBasicSpeech(speech);
      readAloudModel.setInitialized(true);
      const node = setContent('we mean no harm', readAloudModel);
      app.updateContent();
      app.$.container.appendChild(node);
      return emitPlayPause();
    });

    test('next highlights text', () => {
      emitEvent(app, ToolbarEvent.NEXT_GRANULARITY);
      const currentHighlight =
          app.$.container.querySelector('.current-read-highlight');
      assertTrue(!!currentHighlight!.textContent);
    });

    test('previous highlights text', () => {
      emitEvent(app, ToolbarEvent.PREVIOUS_GRANULARITY);
      const currentHighlight =
          app.$.container.querySelector('.current-read-highlight');
      assertTrue(!!currentHighlight!.textContent);
    });
  });

  test('onPinStateReceived updates toolbar isReadAnythingPinned', async () => {
    app.$.toolbar.isReadAnythingPinned = false;

    visualBrowserProxy.onPinStateReceived.callListeners(true);
    await microtasksFinished();
    assertTrue(app.$.toolbar.isReadAnythingPinned);

    visualBrowserProxy.onPinStateReceived.callListeners(false);
    await microtasksFinished();
    assertFalse(app.$.toolbar.isReadAnythingPinned);
  });

  test('onCanTranslateChanged updates toolbar canTranslate', async () => {
    assertFalse(app.$.toolbar.canTranslate);

    contentBrowserProxy.onCanTranslateChanged.callListeners(true);
    await microtasksFinished();
    assertTrue(app.$.toolbar.canTranslate);

    contentBrowserProxy.onCanTranslateChanged.callListeners(false);
    await microtasksFinished();
    assertFalse(app.$.toolbar.canTranslate);
  });

  test('opening settings requests canTranslate when flags enabled', () => {
    visualBrowserProxy.readAnythingImprovedUiEnabled = false;
    visualBrowserProxy.translationEnabled = true;
    emitEvent(app, ToolbarEvent.SETTINGS_OPENED);
    assertEquals(0, contentBrowserProxy.getCallCount('requestCanTranslate'));

    visualBrowserProxy.readAnythingImprovedUiEnabled = true;
    visualBrowserProxy.translationEnabled = false;
    emitEvent(app, ToolbarEvent.SETTINGS_OPENED);
    assertEquals(0, contentBrowserProxy.getCallCount('requestCanTranslate'));

    visualBrowserProxy.translationEnabled = true;
    emitEvent(app, ToolbarEvent.SETTINGS_OPENED);
    assertEquals(1, contentBrowserProxy.getCallCount('requestCanTranslate'));
  });

  test('connect requests canTranslate only when flags enabled', async () => {
    // Default setup() has both flags disabled.
    assertEquals(0, contentBrowserProxy.getCallCount('requestCanTranslate'));

    await setupApp({
      readAnythingImprovedUiEnabled: false,
      translationEnabled: true,
    });
    assertEquals(0, contentBrowserProxy.getCallCount('requestCanTranslate'));

    await setupApp({
      readAnythingImprovedUiEnabled: true,
      translationEnabled: false,
    });
    assertEquals(0, contentBrowserProxy.getCallCount('requestCanTranslate'));

    await setupApp({
      readAnythingImprovedUiEnabled: true,
      translationEnabled: true,
    });
    assertEquals(1, contentBrowserProxy.getCallCount('requestCanTranslate'));
  });

  test('languageChanged updates page language on toolbar', async () => {
    audioBrowserProxy.baseLanguageForSpeech = 'fr';

    audioBrowserProxy.languageChanged.callListeners();
    await microtasksFinished();

    assertEquals('fr', app.$.toolbar.pageLanguage);
  });

  test('restoreSettingsFromPrefs updates styles', async () => {
    visualBrowserProxy.letterSpacing = LetterSpacing.kWide;
    visualBrowserProxy.lineSpacing = LineSpacing.kVeryLoose;
    visualBrowserProxy.fontName = 'Serif';

    visualBrowserProxy.restoreSettingsFromPrefs.callListeners();
    await microtasksFinished();

    assertEquals(
        visualBrowserProxy.getLetterSpacingValue(LetterSpacing.kWide),
        containerLetterSpacing());
    assertEquals(
        visualBrowserProxy.getLineSpacingValue(LineSpacing.kVeryLoose),
        containerLineSpacing());
    assertFontsEqual(containerFont(), 'Serif');
  });

  test('restoreSettingsFromPrefs updates toolbar settings', async () => {
    visualBrowserProxy.letterSpacing = LetterSpacing.kWide;
    visualBrowserProxy.lineSpacing = LineSpacing.kVeryLoose;
    visualBrowserProxy.fontName = 'Serif';
    visualBrowserProxy.colorTheme = Colors.kDark;
    visualBrowserProxy.linksEnabled = false;
    visualBrowserProxy.imagesEnabled = false;
    audioBrowserProxy.speechRate = 1.5;
    audioBrowserProxy.highlightGranularity = HighlightGranularity.kWord;

    visualBrowserProxy.restoreSettingsFromPrefs.callListeners();
    await microtasksFinished();

    const toolbar = app.$.toolbar;
    assertEquals(LetterSpacing.kWide, toolbar.letterSpacing);
    assertEquals(LineSpacing.kVeryLoose, toolbar.lineSpacing);
    assertEquals('Serif', toolbar.font);
    assertEquals(Colors.kDark, toolbar.theme);
    assertFalse(toolbar.linksEnabled);
    assertFalse(toolbar.imagesEnabled);
    assertEquals(1.5, toolbar.speechRate);
    assertEquals(HighlightGranularity.kWord, toolbar.highlightGranularity);
  });

  test(
      'restoreSettingsFromPrefs updates line focus without propagating change',
      async () => {
        visualBrowserProxy.reset();
        visualBrowserProxy.lineFocusOn = true;
        visualBrowserProxy.lineFocusLastNonDisabledValue =
            LineFocus.kLineCursor;

        visualBrowserProxy.restoreSettingsFromPrefs.callListeners();
        await microtasksFinished();

        const toolbar = app.$.toolbar;
        assertTrue(toolbar.lineFocusEnabled);
        assertEquals(LineFocusStyle.UNDERLINE, toolbar.lineFocusStyle);
        assertEquals(LineFocusMovement.CURSOR, toolbar.lineFocusMovement);
        assertEquals(0, visualBrowserProxy.getCallCount('onLineFocusChanged'));
      });

  suite('on links toggle', () => {
    const linkId = 44;
    const textId = 45;
    const linkText = 'Try to keep it hidden';
    const url = 'www.mountainview.gov';

    setup(() => {
      contentBrowserProxy.rootId = linkId;
      contentBrowserProxy.htmlTagMap = {[linkId]: 'a'};
      contentBrowserProxy.textContentMap = {[textId]: linkText};
      contentBrowserProxy.childrenMap = {[linkId]: [textId]};
      contentBrowserProxy.urlMap = {[linkId]: url};
    });

    test('shows links when enabled', async () => {
      const expectedHtml = '<a href="' + url + '">' + linkText + '</a>';
      app.updateContent();
      await microtasksFinished();
      assertTrue(contentController.hasContent());

      // The toggle flips the pref, so start disabled.
      visualBrowserProxy.linksEnabled = false;
      emitEvent(app, ToolbarEvent.LINKS);
      await microtasksFinished();

      assertEquals(
          expectedHtml, app.$.container.innerHTML, app.$.container.innerHTML);
    });

    test('hides links when disabled', async () => {
      const expectedHtml =
          '<span data-link="' + url + '">' + linkText + '</span>';
      app.updateContent();
      await microtasksFinished();
      assertTrue(contentController.hasContent());

      visualBrowserProxy.linksEnabled = true;
      emitEvent(app, ToolbarEvent.LINKS);
      await microtasksFinished();

      assertEquals(
          expectedHtml, app.$.container.innerHTML, app.$.container.innerHTML);
    });

    test('toggles pref, logs, and updates toolbar', async () => {
      visualBrowserProxy.linksEnabled = true;
      emitEvent(app, ToolbarEvent.LINKS);
      await microtasksFinished();
      assertEquals(1, visualBrowserProxy.getCallCount('onLinksEnabledToggled'));
      assertEquals(
          ReadAnythingSettingsChange.LINKS_ENABLED_CHANGE,
          await metrics.whenCalled('recordTextSettingsChange'));
      assertFalse(app.$.toolbar.linksEnabled);

      emitEvent(app, ToolbarEvent.LINKS);
      await microtasksFinished();
      assertTrue(app.$.toolbar.linksEnabled);
    });
  });

  suite('on image toggle', () => {
    const altText = 'No man is worth the aggravation';
    const textNodeContent = 'Some text';

    setup(() => {
      contentBrowserProxy.rootId = 1;
      contentBrowserProxy.htmlTagMap = {1: 'div', 2: 'img'};
      contentBrowserProxy.altText = altText;
      contentBrowserProxy.childrenMap = {1: [2, 3]};
      contentBrowserProxy.textContentMap = {3: textNodeContent};
    });

    test('shows images when enabled', async () => {
      app.updateContent();
      await microtasksFinished();
      assertTrue(contentController.hasContent());

      // The toggle flips the pref, so start disabled.
      visualBrowserProxy.imagesEnabled = false;
      const expectedHtmlWithImage = '<div><canvas alt="' + altText +
          '" class="downloaded-image"></canvas>' + textNodeContent + '</div>';
      emitEvent(app, ToolbarEvent.IMAGES);
      await microtasksFinished();

      assertEquals(expectedHtmlWithImage, app.$.container.innerHTML);
    });

    test('hides images when disabled', async () => {
      const expectedHtml = '<div><canvas alt="' + altText +
          '" class="downloaded-image" style="display: none;"></canvas>' +
          textNodeContent + '</div>';
      app.updateContent();
      await microtasksFinished();
      assertTrue(contentController.hasContent());

      visualBrowserProxy.imagesEnabled = true;
      emitEvent(app, ToolbarEvent.IMAGES);
      await microtasksFinished();

      assertEquals(expectedHtml, app.$.container.innerHTML);
    });

    test('toggles pref, logs, and updates toolbar', async () => {
      visualBrowserProxy.imagesEnabled = true;
      emitEvent(app, ToolbarEvent.IMAGES);
      await microtasksFinished();
      assertEquals(
          1, visualBrowserProxy.getCallCount('onImagesEnabledToggled'));
      assertEquals(
          ReadAnythingSettingsChange.IMAGES_ENABLED_CHANGE,
          await metrics.whenCalled('recordTextSettingsChange'));
      assertFalse(app.$.toolbar.imagesEnabled);

      emitEvent(app, ToolbarEvent.IMAGES);
      await microtasksFinished();
      assertTrue(app.$.toolbar.imagesEnabled);
    });
  });

  suite('language toast', () => {
    let toast: LanguageToastElement;

    setup(() => {
      toast = app.$.languageToast;
    });

    test('shows error toasts', async () => {
      notificationManager.onNoEngineConnection();
      await microtasksFinished();
      assertTrue(toast.$.toast.open);
    });

    test('does not shows error toast with language menu open', async () => {
      emitEvent(app, ToolbarEvent.LANGUAGE_MENU_OPEN);

      notificationManager.onNoEngineConnection();
      await microtasksFinished();

      assertFalse(toast.$.toast.open);
    });

    test('shows error toast after language menu is closed', async () => {
      emitEvent(app, ToolbarEvent.LANGUAGE_MENU_OPEN);
      emitEvent(app, ToolbarEvent.LANGUAGE_MENU_CLOSE);

      notificationManager.onNoEngineConnection();
      await microtasksFinished();

      assertTrue(toast.$.toast.open);
    });
  });

  suite('settings events write prefs, log, and update toolbar', () => {
    test('theme', async () => {
      emitColorTheme(Colors.kDark);
      await microtasksFinished();

      assertEquals(
          Colors.kDark, await visualBrowserProxy.whenCalled('onThemeChange'));
      assertEquals(
          ReadAnythingSettingsChange.THEME_CHANGE,
          await metrics.whenCalled('recordTextSettingsChange'));
      assertEquals(Colors.kDark, app.$.toolbar.theme);
    });

    test('line spacing', async () => {
      emitLineSpacing(LineSpacing.kLoose);
      await microtasksFinished();

      assertEquals(
          LineSpacing.kLoose,
          await visualBrowserProxy.whenCalled('onLineSpacingChange'));
      assertEquals(
          ReadAnythingSettingsChange.LINE_HEIGHT_CHANGE,
          await metrics.whenCalled('recordTextSettingsChange'));
      assertEquals(LineSpacing.kLoose, app.$.toolbar.lineSpacing);
    });

    test('letter spacing', async () => {
      emitLetterSpacing(LetterSpacing.kWide);
      await microtasksFinished();

      assertEquals(
          LetterSpacing.kWide,
          await visualBrowserProxy.whenCalled('onLetterSpacingChange'));
      assertEquals(
          ReadAnythingSettingsChange.LETTER_SPACING_CHANGE,
          await metrics.whenCalled('recordTextSettingsChange'));
      assertEquals(LetterSpacing.kWide, app.$.toolbar.letterSpacing);
    });

    test('font', async () => {
      emitFont('Andika');
      await microtasksFinished();

      assertEquals(
          'Andika', await visualBrowserProxy.whenCalled('onFontChange'));
      assertEquals(
          ReadAnythingSettingsChange.FONT_CHANGE,
          await metrics.whenCalled('recordTextSettingsChange'));
      assertEquals('Andika', app.$.toolbar.font);
    });

    test('speech rate', async () => {
      emitRate(1.5);
      await microtasksFinished();

      assertEquals(
          1.5, await audioBrowserProxy.whenCalled('onSpeechRateChange'));
      assertEquals(
          ReadAloudSettingsChange.VOICE_SPEED_CHANGE,
          await metrics.whenCalled('recordSpeechSettingsChange'));
      // Voice speed is logged by its index in the rate menu.
      assertEquals(4, await metrics.whenCalled('recordVoiceSpeed'));
      assertEquals(1.5, app.$.toolbar.speechRate);

      emitRate(0.8);
      await microtasksFinished();
      assertEquals(0.8, app.$.toolbar.speechRate);
    });

    test('highlight granularity', async () => {
      emitHighlight(HighlightGranularity.kWord);
      await microtasksFinished();

      assertEquals(
          HighlightGranularity.kWord,
          await audioBrowserProxy.whenCalled('onHighlightGranularityChanged'));
      assertEquals(
          ReadAloudSettingsChange.HIGHLIGHT_CHANGE,
          await metrics.whenCalled('recordSpeechSettingsChange'));
      assertEquals(
          HighlightGranularity.kWord,
          await metrics.whenCalled('recordHighlightGranularity'));
      assertEquals(
          HighlightGranularity.kWord, app.$.toolbar.highlightGranularity);

      emitHighlight(HighlightGranularity.kOff);
      await microtasksFinished();
      assertEquals(
          HighlightGranularity.kOff, app.$.toolbar.highlightGranularity);
    });

    test('font size', async () => {
      const startingSize = visualBrowserProxy.fontSize;
      emitFontSize(true);
      await microtasksFinished();

      assertTrue(await visualBrowserProxy.whenCalled('onFontSizeChanged'));
      assertEquals(
          ReadAnythingSettingsChange.FONT_SIZE_CHANGE,
          await metrics.whenCalled('recordTextSettingsChange'));
      assertEquals(startingSize + 1, app.$.toolbar.fontSize);

      emitEvent(app, ToolbarEvent.FONT_SIZE_RESET);
      await microtasksFinished();

      assertEquals(1, visualBrowserProxy.getCallCount('onFontSizeReset'));
      assertEquals(2, metrics.getCallCount('recordTextSettingsChange'));
      assertEquals(startingSize, app.$.toolbar.fontSize);
    });

    test('line focus', async () => {
      emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
      emitEvent(
          app, ToolbarEvent.LINE_FOCUS_STYLE,
          {detail: {data: LineFocusStyle.UNDERLINE}});
      emitEvent(
          app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
          {detail: {data: LineFocusMovement.CURSOR}});
      await microtasksFinished();

      assertArrayEquals(
          [
            ReadAnythingSettingsChange.LINE_FOCUS_TOGGLE,
            ReadAnythingSettingsChange.LINE_FOCUS_STYLE_CHANGE,
            ReadAnythingSettingsChange.LINE_FOCUS_MOVEMENT_CHANGE,
          ],
          metrics.getArgs('recordTextSettingsChange'));
    });

    test('presentation', async () => {
      const immersiveOverlayOwner = ReadAnythingWebUiOwner.kImmersiveOverlay;
      emitEvent(
          app, ToolbarEvent.PRESENTATION_CHANGE,
          {detail: {data: immersiveOverlayOwner}});
      await microtasksFinished();

      assertEquals(1, visualBrowserProxy.getCallCount('togglePresentation'));
      assertEquals(immersiveOverlayOwner, app.$.toolbar.webUiOwner);

      // Selecting the current owner does nothing.
      emitEvent(
          app, ToolbarEvent.PRESENTATION_CHANGE,
          {detail: {data: immersiveOverlayOwner}});
      await microtasksFinished();

      assertEquals(1, visualBrowserProxy.getCallCount('togglePresentation'));
    });

    test('pin', () => {
      const pinRequests =
          visualBrowserProxy.getCallCount('sendPinStateRequest');
      emitEvent(app, ToolbarEvent.PIN);

      assertEquals(1, visualBrowserProxy.getCallCount('togglePinState'));
      assertEquals(
          pinRequests + 1,
          visualBrowserProxy.getCallCount('sendPinStateRequest'));
    });

    test('translation requested', async () => {
      visualBrowserProxy.translationEnabled = true;
      contentBrowserProxy.onCanTranslateChanged.callListeners(true);
      await microtasksFinished();
      emitEvent(app, ToolbarEvent.TRANSLATION_REQUESTED);

      assertEquals(
          1, visualBrowserProxy.getCallCount('onTranslationRequested'));
      assertEquals(
          ReadAnythingSettingsAction.TRANSLATE_ACTION,
          await metrics.whenCalled('recordSettingsAction'));
    });

    test(
        'translation requested ignored when canTranslate is false',
        async () => {
          visualBrowserProxy.translationEnabled = true;
          emitEvent(app, ToolbarEvent.TRANSLATION_REQUESTED);
          assertEquals(
              0, visualBrowserProxy.getCallCount('onTranslationRequested'));
          assertEquals(0, metrics.getCallCount('recordSettingsAction'));

          contentBrowserProxy.onCanTranslateChanged.callListeners(true);
          await microtasksFinished();
          contentBrowserProxy.onCanTranslateChanged.callListeners(false);
          await microtasksFinished();
          emitEvent(app, ToolbarEvent.TRANSLATION_REQUESTED);
          assertEquals(
              0, visualBrowserProxy.getCallCount('onTranslationRequested'));
          assertEquals(0, metrics.getCallCount('recordSettingsAction'));
        });

    test('translation requested ignored when flag disabled', async () => {
      visualBrowserProxy.translationEnabled = false;
      contentBrowserProxy.onCanTranslateChanged.callListeners(true);
      await microtasksFinished();
      emitEvent(app, ToolbarEvent.TRANSLATION_REQUESTED);

      assertEquals(
          0, visualBrowserProxy.getCallCount('onTranslationRequested'));
      assertEquals(0, metrics.getCallCount('recordSettingsAction'));
    });

    test('send feedback requested', () => {
      contentBrowserProxy.sendFeedbackEnabled = true;
      emitEvent(app, ToolbarEvent.SEND_FEEDBACK);

      assertEquals(1, contentBrowserProxy.getCallCount('onSendFeedback'));
    });

    test('send feedback ignored when flag disabled', () => {
      contentBrowserProxy.sendFeedbackEnabled = false;
      emitEvent(app, ToolbarEvent.SEND_FEEDBACK);

      assertEquals(0, contentBrowserProxy.getCallCount('onSendFeedback'));
    });
  });

  suite('ai playback header', () => {
    function getAiPlaybackHeader(): AiPlaybackHeaderElement|null {
      return app.shadowRoot.querySelector<AiPlaybackHeaderElement>(
          '#aiPlaybackHeader');
    }

    test('does not render and ignores toggle with flag disabled', async () => {
      assertFalse(!!getAiPlaybackHeader());

      emitEvent(app, ToolbarEvent.AI_PLAYBACK_TOGGLE);
      await microtasksFinished();
      assertFalse(app.$.toolbar.isAiPlaybackActive);
      assertEquals(
          0, audioBrowserProxy.getCallCount('onAiPlaybackStateChanged'));
    });

    suite('with flag enabled', () => {
      setup(async () => {
        await setupApp({experimentalPlaybackUiEnabled: true});
        stubAnimationFrame();
      });

      async function drawContent(): Promise<void> {
        // Unhide #containerParent before stubbed rAF runs
        // onRenderedTextBlocksAvailable_() so container innerText is visible.
        contentController.setState(ContentType.HAS_CONTENT);
        await microtasksFinished();
        app.updateContent();
      }

      async function drawContentAndEnableAiPlayback(): Promise<void> {
        await drawContent();
        emitEvent(app, ToolbarEvent.AI_PLAYBACK_TOGGLE);
        await microtasksFinished();
      }

      function getFeedbackButton(selector: '#thumbsUp'|'#thumbsDown'):
          CrIconButtonElement {
        const header = getAiPlaybackHeader();
        assertTrue(!!header);
        const button =
            header.shadowRoot.querySelector<CrIconButtonElement>(selector);
        assertTrue(!!button);
        return button;
      }

      function getFeedbackDialog(): AiFeedbackDialogElement|null {
        return app.shadowRoot.querySelector<AiFeedbackDialogElement>(
            'ai-feedback-dialog');
      }

      async function openFeedbackDialog(): Promise<AiFeedbackDialogElement> {
        const thumbsDown = getFeedbackButton('#thumbsDown');
        thumbsDown.focus();
        thumbsDown.click();
        await microtasksFinished();
        const dialog = getFeedbackDialog();
        assertTrue(!!dialog);
        return dialog;
      }

      test('shows header and recalculates line focus on toggle', async () => {
        await drawContent();

        let textLocationsChangeCount = 0;
        lineFocusController.onTextLocationsChange = () => {
          textLocationsChangeCount++;
        };

        emitEvent(app, ToolbarEvent.AI_PLAYBACK_TOGGLE);
        await microtasksFinished();

        const header = getAiPlaybackHeader();
        assertTrue(!!header);
        assertFalse(header.hidden);
        assertTrue(header.classList.contains('notranslate'));
        assertEquals('no', header.getAttribute('translate'));
        assertTrue(app.$.toolbar.isAiPlaybackActive);
        assertEquals(1, textLocationsChangeCount);
        assertTrue(
            await audioBrowserProxy.whenCalled('onAiPlaybackStateChanged'));
      });

      test(
          'hides header and recalculates line focus when toggled off',
          async () => {
            await drawContentAndEnableAiPlayback();
            audioBrowserProxy.resetResolver('onAiPlaybackStateChanged');
            let textLocationsChangeCount = 0;
            lineFocusController.onTextLocationsChange = () => {
              textLocationsChangeCount++;
            };

            emitEvent(app, ToolbarEvent.AI_PLAYBACK_TOGGLE);
            await microtasksFinished();

            const header = getAiPlaybackHeader();
            assertTrue(!!header);
            assertTrue(header.hidden);
            assertFalse(app.$.toolbar.isAiPlaybackActive);
            assertEquals(1, textLocationsChangeCount);
            assertFalse(
                await audioBrowserProxy.whenCalled('onAiPlaybackStateChanged'));
          });

      test('updates line focus scroll buffer when header toggles', async () => {
        app.style.height = '500px';
        await drawContent();
        emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_STYLE,
            {detail: {data: LineFocusStyle.UNDERLINE}});
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
            {detail: {data: LineFocusMovement.STATIC}});
        await microtasksFinished();

        const paddingBefore = getLineFocusPadding(app);
        emitEvent(app, ToolbarEvent.AI_PLAYBACK_TOGGLE);
        await microtasksFinished();

        assertEquals(
            Math.floor(app.$.containerScroller.offsetHeight / 2),
            getLineFocusPadding(app));
        assertLT(getLineFocusPadding(app), paddingBefore);
      });

      test(
          'aligns header with default text column and stays fixed on font ' +
              'changes',
          async () => {
            await drawContentAndEnableAiPlayback();
            const header = getAiPlaybackHeader();
            assertTrue(!!header);
            const title =
                header.shadowRoot.querySelector<HTMLElement>('#title');
            assertTrue(!!title);

            // Use a wide viewport and Reading Mode's default text styles
            // (Poppins, 2em) so both boxes hit max-width and center.
            app.style.width = '1400px';
            app.style.setProperty('--font-family', 'Poppins');
            app.style.setProperty('--font-size', '2em');
            await microtasksFinished();
            const defaultHeaderLeft =
                Math.round(header.getBoundingClientRect().left);
            assertEquals(
                Math.round(app.$.container.getBoundingClientRect().left),
                defaultHeaderLeft);

            emitFontSize(true);
            emitFont('Comic Neue');
            await microtasksFinished();

            assertEquals('14px', window.getComputedStyle(title).fontSize);
            assertEquals(
                defaultHeaderLeft,
                Math.round(header.getBoundingClientRect().left));
          });

      test('resets ai playback state on showLoading', async () => {
        await drawContentAndEnableAiPlayback();
        audioBrowserProxy.resetResolver('onAiPlaybackStateChanged');

        app.showLoading();
        await microtasksFinished();

        assertFalse(app.$.toolbar.isAiPlaybackActive);
        assertFalse(
            await audioBrowserProxy.whenCalled('onAiPlaybackStateChanged'));

        // Once the new page draws, the header stays hidden until toggled.
        await drawContent();
        await microtasksFinished();
        const header = getAiPlaybackHeader();
        assertTrue(!!header);
        assertTrue(header.hidden);
      });

      test('resets ai playback state on empty content', async () => {
        await drawContentAndEnableAiPlayback();
        audioBrowserProxy.resetResolver('onAiPlaybackStateChanged');

        contentController.setEmpty();
        await microtasksFinished();

        const header = getAiPlaybackHeader();
        assertTrue(!!header);
        assertFalse(app.$.toolbar.isAiPlaybackActive);
        assertTrue(header.hidden);
        assertFalse(
            await audioBrowserProxy.whenCalled('onAiPlaybackStateChanged'));
      });

      test('disables button and ignores toggle when empty', async () => {
        let textLocationsChanged = false;
        lineFocusController.onTextLocationsChange = () => {
          textLocationsChanged = true;
        };

        const toggleButton =
            app.$.toolbar.shadowRoot.querySelector<CrIconButtonElement>(
                '#ai-playback-toggle');
        assertTrue(!!toggleButton);
        assertTrue(toggleButton.disabled);

        emitEvent(app, ToolbarEvent.AI_PLAYBACK_TOGGLE);
        await microtasksFinished();

        const header = getAiPlaybackHeader();
        assertTrue(!!header);
        assertTrue(header.hidden);
        assertFalse(app.$.toolbar.isAiPlaybackActive);
        assertEquals(
            0, audioBrowserProxy.getCallCount('onAiPlaybackStateChanged'));
        assertFalse(textLocationsChanged);
      });

      test('hovering header does not move line focus', async () => {
        await drawContentAndEnableAiPlayback();
        const header = getAiPlaybackHeader();
        assertTrue(!!header);

        let lineFocusMouseMoveFired = false;
        let lineFocusToolbarMoveFired = false;
        lineFocusController.onMouseMove = () => {
          lineFocusMouseMoveFired = true;
        };
        lineFocusController.onMouseMoveInToolbar = () => {
          lineFocusToolbarMoveFired = true;
        };
        header.dispatchEvent(
            new MouseEvent('mousemove', {bubbles: true, clientY: 12}));
        assertFalse(lineFocusMouseMoveFired);
        assertFalse(lineFocusToolbarMoveFired);

        app.$.containerScroller.dispatchEvent(
            new MouseEvent('mousemove', {bubbles: true, clientY: 100}));
        assertTrue(lineFocusMouseMoveFired);
      });

      test(
          'thumbs up submits positive feedback, survives redraws, and resets ' +
              'on loading',
          async () => {
            await drawContentAndEnableAiPlayback();
            const header = getAiPlaybackHeader();
            assertTrue(!!header);
            const thumbsUp = getFeedbackButton('#thumbsUp');

            thumbsUp.click();
            await microtasksFinished();
            assertEquals(AiFeedbackState.THUMBS_UP, header.feedbackState);
            assertDeepEquals(
                [true, [], ''],
                await audioBrowserProxy.whenCalled('sendAiPlaybackFeedback'));

            // Same-page AXTree redraws preserve the THUMBS_UP latch.
            app.updateContent();
            await microtasksFinished();
            assertFalse(header.hidden);
            assertEquals(AiFeedbackState.THUMBS_UP, header.feedbackState);

            // Navigating to a new page (showLoading) resets AI Playback and
            // feedback state.
            app.showLoading();
            await microtasksFinished();
            assertTrue(header.hidden);
            assertFalse(app.$.toolbar.isAiPlaybackActive);
            assertEquals(AiFeedbackState.NONE, header.feedbackState);
          });

      test(
          'thumbs down opens dialog, submits negative feedback, and restores ' +
              'focus',
          async () => {
            await drawContentAndEnableAiPlayback();
            const header = getAiPlaybackHeader();
            assertTrue(!!header);
            const thumbsDown = getFeedbackButton('#thumbsDown');

            const dialog = await openFeedbackDialog();
            const checkbox = dialog.shadowRoot.querySelector<HTMLElement>(
                `cr-checkbox[data-reason="${
                    AiNegativeFeedbackReason.BAD_VOICE}"]`);
            assertTrue(!!checkbox);
            checkbox.click();
            await microtasksFinished();
            const submitButton =
                dialog.shadowRoot.querySelector<HTMLElement>('#submitButton');
            assertTrue(!!submitButton);
            submitButton.click();
            await microtasksFinished();
            assertFalse(!!getFeedbackDialog());
            assertEquals(AiFeedbackState.THUMBS_DOWN, header.feedbackState);
            assertEquals(thumbsDown, header.shadowRoot.activeElement);
            assertEquals(
                ReadAnythingAiPlaybackFeedbackDialogOutcome.SUBMITTED,
                await metrics.whenCalled('recordAiFeedbackDialogOutcome'));
            assertEquals(
                1, metrics.getCallCount('recordAiFeedbackDialogOutcome'));
            metrics.resetResolver('recordAiFeedbackDialogOutcome');
            assertDeepEquals(
                [false, [AiNegativeFeedbackReason.BAD_VOICE], ''],
                await audioBrowserProxy.whenCalled('sendAiPlaybackFeedback'));

            audioBrowserProxy.resetResolver('sendAiPlaybackFeedback');
            const reopenedDialog = await openFeedbackDialog();
            const cancelButton =
                reopenedDialog.shadowRoot.querySelector<HTMLElement>(
                    '#cancelButton');
            assertTrue(!!cancelButton);
            const whenCancelledClosed = eventToPromise('close', reopenedDialog);
            cancelButton.click();
            await whenCancelledClosed;
            await microtasksFinished();
            assertFalse(!!getFeedbackDialog());
            assertEquals(AiFeedbackState.THUMBS_DOWN, header.feedbackState);
            assertEquals(thumbsDown, header.shadowRoot.activeElement);
            assertEquals(
                ReadAnythingAiPlaybackFeedbackDialogOutcome.CANCELLED,
                await metrics.whenCalled('recordAiFeedbackDialogOutcome'));
            assertEquals(
                1, metrics.getCallCount('recordAiFeedbackDialogOutcome'));
            assertEquals(
                0, audioBrowserProxy.getCallCount('sendAiPlaybackFeedback'));
          });

      test('toggle off, loading, and hiding dismiss open dialog', async () => {
        await drawContentAndEnableAiPlayback();

        const firstDialog = await openFeedbackDialog();
        emitEvent(app, ToolbarEvent.AI_PLAYBACK_TOGGLE);
        await microtasksFinished();
        assertFalse(!!getFeedbackDialog());

        // A late close event from the detached dialog does not close a
        // newly opened dialog.
        emitEvent(app, ToolbarEvent.AI_PLAYBACK_TOGGLE);
        await microtasksFinished();
        const secondDialog = await openFeedbackDialog();
        firstDialog.fire('close');
        await microtasksFinished();
        assertEquals(secondDialog, getFeedbackDialog());

        app.showLoading();
        await microtasksFinished();
        assertFalse(!!getFeedbackDialog());

        await drawContentAndEnableAiPlayback();
        await openFeedbackDialog();
        visualBrowserProxy.onWebUiOwnerReceived.callListeners(
            ReadAnythingWebUiOwner.kController);
        await microtasksFinished();
        assertFalse(!!getFeedbackDialog());
        assertEquals(0, metrics.getCallCount('recordAiFeedbackDialogOutcome'));
      });
    });
  });
});
