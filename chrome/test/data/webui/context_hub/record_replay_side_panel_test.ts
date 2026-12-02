// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://context-hub/record_replay/record_replay_side_panel.js';

import {browserProxyFactory, PageHandlerRemote, SkillRecordingActionType} from 'chrome://context-hub/context_hub.mojom-webui.js';
import type {PageRemote, SkillRecordingAction, SkillRecordingSessionData, SkillRecordingState} from 'chrome://context-hub/context_hub.mojom-webui.js';
import type {RecordReplaySidePanelElement} from 'chrome://context-hub/record_replay/record_replay_side_panel.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('RecordReplaySidePanel', () => {
  let handler: TestMock<PageHandlerRemote>&PageHandlerRemote;
  let callbackRemote: PageRemote;
  let element: RecordReplaySidePanelElement;

  function makeAction(
      description: string, microseconds: bigint,
      screenshotDataUrl: string|null = null,
      isLoadingScreenshot: boolean = false): SkillRecordingAction {
    return {
      type: SkillRecordingActionType.kLeftClick,
      description,
      timestamp: {microseconds},
      currentUrl: 'https://example.com/',
      screenshotDataUrl,
      isLoadingScreenshot,
    };
  }

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({kRecordReplay: true});
    handler = TestMock.fromClass(PageHandlerRemote);
    handler.setResultFor('getSkillRecordingState', Promise.resolve({
      state: {
        isRecording: false,
        actions: [],
        transcripts: [],
        compiledPromptPreview: '',
      },
    }));
    const {instance, remote} = browserProxyFactory.createForTest(handler);
    callbackRemote = remote;
    browserProxyFactory.setInstance(instance);

    element = document.createElement('record-replay-side-panel');
    document.body.appendChild(element);
    await microtasksFinished();
  });

  test('renders nothing when kRecordReplay is disabled', async () => {
    element.remove();
    handler.reset();
    loadTimeData.overrideValues({kRecordReplay: false});
    element = document.createElement('record-replay-side-panel');
    document.body.appendChild(element);
    await microtasksFinished();

    assertNull(element.shadowRoot.querySelector('#side-panel-container'));
    assertEquals(0, handler.getCallCount('getSkillRecordingState'));
  });

  test('handles start, stop, toggle, and close controls', async () => {
    const startBtn =
        element.shadowRoot.querySelector<HTMLButtonElement>('#start-recording');
    const toggleBtn =
        element.shadowRoot.querySelector<HTMLButtonElement>('#record-toggle');
    const closeBtn = element.shadowRoot.querySelector<HTMLButtonElement>(
        '#close-side-panel');
    assertTrue(!!startBtn);
    assertTrue(!!toggleBtn);
    assertTrue(!!closeBtn);
    assertFalse(startBtn.disabled);
    assertNull(element.shadowRoot.querySelector('#stop-recording'));

    startBtn.click();
    assertEquals(1, handler.getCallCount('startSkillRecording'));

    toggleBtn.click();
    assertEquals(2, handler.getCallCount('startSkillRecording'));

    closeBtn.click();
    assertEquals(1, handler.getCallCount('closeRecordReplaySidePanel'));

    callbackRemote.onSkillRecordingStarted();
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    assertTrue(startBtn.disabled);
    assertTrue(toggleBtn.classList.contains('is-live'));
    const stopBtn =
        element.shadowRoot.querySelector<HTMLButtonElement>('#stop-recording');
    assertTrue(!!stopBtn);

    stopBtn.click();
    assertEquals(1, handler.getCallCount('stopSkillRecording'));

    toggleBtn.click();
    assertEquals(2, handler.getCallCount('stopSkillRecording'));
  });

  test('streams actions and pre-step/step transcripts', async () => {
    callbackRemote.onSkillRecordingStarted();
    callbackRemote.onTranscriptUpdate(
        'before first click', {microseconds: 50000n}, true);
    callbackRemote.onSkillRecordingActionUpdated(
        0, makeAction('Click Login', 100000n, null, false));
    callbackRemote.onTranscriptUpdate(
        'logging in now', {microseconds: 150000n}, true);
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    assertNull(element.shadowRoot.querySelector('.rl-empty'));
    const transcripts = element.shadowRoot.querySelectorAll('.rl-transcript');
    assertEquals(2, transcripts.length);
    assertTrue(transcripts[0]!.textContent.includes('before first click'));
    assertTrue(transcripts[1]!.textContent.includes('logging in now'));
  });

  test('shows loading shimmer and filters non-JPEG screenshots', async () => {
    callbackRemote.onSkillRecordingStarted();
    callbackRemote.onSkillRecordingActionUpdated(
        0, makeAction('Click Login', 100000n, null, true));
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    // Step 0 shows a loading shimmer while screenshot is loading.
    assertTrue(!!element.shadowRoot.querySelector('.rl-snap.is-loading'));

    // Non-JPEG data URLs are ignored.
    callbackRemote.onSkillRecordingActionUpdated(
        0,
        makeAction(
            'Click Login', 100000n,
            'data:image/svg+xml;base64,PHN2Zz4=', false));
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();
    assertNull(element.shadowRoot.querySelector('.rl-snap img'));
    assertNull(element.shadowRoot.querySelector('.rl-step-btn'));

    // Valid JPEG data URL renders screenshot and collapsible toggle button.
    const jpegUrl = 'data:image/jpeg;base64,/9j/4AAQSkZJRg==';
    callbackRemote.onSkillRecordingActionUpdated(
        0, makeAction('Click Login', 100000n, jpegUrl, false));
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    const img =
        element.shadowRoot.querySelector<HTMLImageElement>('.rl-snap img');
    assertTrue(!!img);
    assertEquals(jpegUrl, img.getAttribute('src'));
  });

  test(
      'collapses and expands individual step screenshots and worklog',
      async () => {
        const jpegUrl = 'data:image/jpeg;base64,/9j/4AAQSkZJRg==';
        callbackRemote.onSkillRecordingStarted();
        callbackRemote.onSkillRecordingActionUpdated(
            0, makeAction('Click Login', 100000n, jpegUrl, false));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        // Clicking the step button collapses and re-expands the screenshot
        // while keeping the container mounted for the CSS collapse transition.
        const stepBtn =
            element.shadowRoot.querySelector<HTMLButtonElement>('.rl-step-btn');
        const shot = element.shadowRoot.querySelector('.rl-shot');
        assertTrue(!!stepBtn);
        assertTrue(!!shot);
        assertEquals('true', stepBtn.getAttribute('aria-expanded'));
        assertFalse(shot.hasAttribute('inert'));
        stepBtn.click();
        await microtasksFinished();
        assertEquals('false', stepBtn.getAttribute('aria-expanded'));
        assertTrue(shot.hasAttribute('inert'));

        stepBtn.click();
        await microtasksFinished();
        assertEquals('true', stepBtn.getAttribute('aria-expanded'));
        assertFalse(shot.hasAttribute('inert'));
        assertTrue(!!element.shadowRoot.querySelector('.rl-snap img'));

        // Clicking worklog toggle collapses the entire step list.
        const worklogToggle =
            element.shadowRoot.querySelector<HTMLButtonElement>('.wl-toggle');
        const stepsWrap = element.shadowRoot.querySelector('.wl-steps-wrap');
        assertTrue(!!worklogToggle);
        assertTrue(!!stepsWrap);
        assertTrue(stepsWrap.classList.contains('is-expanded'));
        worklogToggle.click();
        await microtasksFinished();
        assertFalse(stepsWrap.classList.contains('is-expanded'));
        assertTrue(stepsWrap.hasAttribute('inert'));
      });

  test('finalizes session and updates header label on stop', async () => {
    const jpegUrl = 'data:image/jpeg;base64,/9j/4AAQSkZJRg==';
    callbackRemote.onSkillRecordingStarted();
    const sessionData: SkillRecordingSessionData = {
      actions: [makeAction('Click Login', 100000n, jpegUrl, false)],
      transcripts:
          [{text: 'logging in now', timestamp: {microseconds: 150000n}}],
      compiledPromptPreview: 'preview',
    };
    callbackRemote.onSkillRecordingStopped(sessionData);
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    assertNull(element.shadowRoot.querySelector('#stop-recording'));
    const worklogToggle =
        element.shadowRoot.querySelector<HTMLButtonElement>('.wl-toggle');
    assertTrue(!!worklogToggle);
    assertTrue(worklogToggle.textContent.includes('Observed 1 step'));
  });

  test('ignores stray updates when idle after rehydration', async () => {
    callbackRemote.onSkillRecordingActionUpdated(
        0, makeAction('Stray Action', 100000n));
    callbackRemote.onTranscriptUpdate(
        'stray transcript', {microseconds: 150000n}, true);
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    assertNull(element.shadowRoot.querySelector('#stop-recording'));
    assertTrue(!!element.shadowRoot.querySelector('.rl-empty'));
    assertEquals(0, element.shadowRoot.querySelectorAll('.rl-step').length);
  });

  test('rehydrates active and completed sessions on connect', async () => {
    element.remove();
    handler.setResultFor('getSkillRecordingState', Promise.resolve({
      state: {
        isRecording: true,
        actions: [makeAction('Active Step', 100000n)],
        transcripts:
            [{text: 'active voice', timestamp: {microseconds: 150000n}}],
        compiledPromptPreview: '',
      },
    }));
    element = document.createElement('record-replay-side-panel');
    document.body.appendChild(element);
    await microtasksFinished();

    assertTrue(!!element.shadowRoot.querySelector('#stop-recording'));
    assertEquals(1, element.shadowRoot.querySelectorAll('.rl-step').length);

    element.remove();
    handler.setResultFor('getSkillRecordingState', Promise.resolve({
      state: {
        isRecording: false,
        actions: [
          makeAction('Step 1', 100000n),
          makeAction('Step 2', 200000n),
        ],
        transcripts: [],
        compiledPromptPreview: 'preview',
      },
    }));
    element = document.createElement('record-replay-side-panel');
    document.body.appendChild(element);
    await microtasksFinished();

    assertNull(element.shadowRoot.querySelector('#stop-recording'));
    assertEquals(2, element.shadowRoot.querySelectorAll('.rl-step').length);
    const worklogToggle =
        element.shadowRoot.querySelector<HTMLButtonElement>('.wl-toggle');
    assertTrue(!!worklogToggle);
    assertTrue(worklogToggle.textContent.includes('Observed 2 steps'));
    assertTrue(!!element.shadowRoot.querySelector('.skill-card'));
  });

  test(
      'shows skill creation card, toggles prompt preview, and compiles skill',
      async () => {
        // Not shown when idle with no artifacts.
        assertNull(element.shadowRoot.querySelector('.skill-card'));

        callbackRemote.onSkillRecordingStarted();
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertNull(element.shadowRoot.querySelector('.skill-card'));

        // Stopping with recorded actions reveals the skill creation card.
        callbackRemote.onSkillRecordingStopped({
          actions: [makeAction('Click Save', 100000n)],
          transcripts: [],
          compiledPromptPreview: 'Step 1: Click Save',
        });
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        assertTrue(!!element.shadowRoot.querySelector('.skill-card'));
        const togglePromptBtn =
            element.shadowRoot.querySelector<HTMLButtonElement>(
                '#toggle-compiled-prompt');
        assertTrue(!!togglePromptBtn);
        assertEquals('false', togglePromptBtn.getAttribute('aria-expanded'));
        assertNull(element.shadowRoot.querySelector('.sp-compiled-prompt'));

        togglePromptBtn.click();
        await microtasksFinished();
        assertEquals('true', togglePromptBtn.getAttribute('aria-expanded'));
        const promptTextarea =
            element.shadowRoot.querySelector<HTMLTextAreaElement>(
                '.sp-compiled-prompt');
        assertTrue(!!promptTextarea);
        assertEquals('Step 1: Click Save', promptTextarea.value);

        togglePromptBtn.click();
        await microtasksFinished();
        assertEquals('false', togglePromptBtn.getAttribute('aria-expanded'));
        assertNull(element.shadowRoot.querySelector('.sp-compiled-prompt'));

        // Creating a skill disables recording controls while in flight.
        const compileResolver =
            new PromiseResolver<{skillInstructions: string}>();
        handler.setResultFor(
            'generateSkillFromRecording', compileResolver.promise);

        const startBtn = element.shadowRoot.querySelector<HTMLButtonElement>(
            '#start-recording');
        const toggleBtn = element.shadowRoot.querySelector<HTMLButtonElement>(
            '#record-toggle');
        const createBtn = element.shadowRoot.querySelector<HTMLButtonElement>(
            '#create-skill');
        assertTrue(!!startBtn);
        assertTrue(!!toggleBtn);
        assertTrue(!!createBtn);

        createBtn.click();
        await microtasksFinished();
        assertEquals(1, handler.getCallCount('generateSkillFromRecording'));
        assertTrue(createBtn.disabled);
        assertTrue(startBtn.disabled);
        assertTrue(toggleBtn.disabled);
        assertTrue(createBtn.textContent.includes('Compiling Skill...'));

        compileResolver.resolve({skillInstructions: 'Compiled instructions'});
        await microtasksFinished();

        assertFalse(createBtn.disabled);
        assertFalse(startBtn.disabled);
        assertFalse(toggleBtn.disabled);
        const mesResponse = element.shadowRoot.querySelector('.mes-response');
        assertTrue(!!mesResponse);
        assertEquals('Compiled instructions', mesResponse.textContent);
      });

  test('shows MES fallback on empty response or error', async () => {
    callbackRemote.onSkillRecordingStopped({
      actions: [makeAction('Click Save', 100000n)],
      transcripts: [],
      compiledPromptPreview: 'preview',
    });
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    const createBtn =
        element.shadowRoot.querySelector<HTMLButtonElement>('#create-skill');
    assertTrue(!!createBtn);

    handler.setResultFor(
        'generateSkillFromRecording', Promise.resolve({skillInstructions: ''}));
    createBtn.click();
    await microtasksFinished();

    let mesResponse = element.shadowRoot.querySelector('.mes-response');
    assertTrue(!!mesResponse);
    assertEquals('No response returned from MES.', mesResponse.textContent);

    handler.setResultFor(
        'generateSkillFromRecording', Promise.reject(new Error('MES error')));
    createBtn.click();
    await microtasksFinished();

    mesResponse = element.shadowRoot.querySelector('.mes-response');
    assertTrue(!!mesResponse);
    assertEquals('No response returned from MES.', mesResponse.textContent);
  });

  test('starting new recording cancels in-flight compilation', async () => {
    const compileResolver = new PromiseResolver<{skillInstructions: string}>();
    handler.setResultFor('generateSkillFromRecording', compileResolver.promise);

    callbackRemote.onSkillRecordingStopped({
      actions: [makeAction('Click Save', 100000n)],
      transcripts: [],
      compiledPromptPreview: 'preview',
    });
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    const createBtn =
        element.shadowRoot.querySelector<HTMLButtonElement>('#create-skill');
    const toggleBtn =
        element.shadowRoot.querySelector<HTMLButtonElement>('#record-toggle');
    assertTrue(!!createBtn);
    assertTrue(!!toggleBtn);
    createBtn.click();
    await microtasksFinished();
    assertTrue(createBtn.disabled);

    // Starting a new recording resets compilation state and hides the card.
    callbackRemote.onSkillRecordingStarted();
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();
    assertNull(element.shadowRoot.querySelector('.skill-card'));
    assertFalse(toggleBtn.disabled);

    // Finish the new recording so `.skill-card` is mounted again before
    // resolving the stale compilation promise, verifying the stale-reply guard.
    callbackRemote.onSkillRecordingStopped({
      actions: [makeAction('Click Next', 200000n)],
      transcripts: [],
      compiledPromptPreview: 'new preview',
    });
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();
    assertTrue(!!element.shadowRoot.querySelector('.skill-card'));

    // Resolving the stale compilation promise has no effect.
    compileResolver.resolve({skillInstructions: 'Stale instructions'});
    await microtasksFinished();
    assertTrue(!!element.shadowRoot.querySelector('.skill-card'));
    assertNull(element.shadowRoot.querySelector('.mes-response'));
  });

  test(
      'shows voice-only header label when only transcripts were recorded',
      async () => {
        callbackRemote.onSkillRecordingStarted();
        callbackRemote.onSkillRecordingStopped({
          actions: [],
          transcripts:
              [{text: 'summarize this page', timestamp: {microseconds: 100n}}],
          compiledPromptPreview: 'preview',
        });
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        const worklogToggle =
            element.shadowRoot.querySelector<HTMLButtonElement>('.wl-toggle');
        assertTrue(!!worklogToggle);
        assertTrue(
            worklogToggle.textContent.includes('Observed voice instructions'));
      });

  test(
      'buffers live updates while rehydrating without flashing DOM',
      async () => {
        element.remove();
        const idleResolver =
            new PromiseResolver<{state: SkillRecordingState}>();
        handler.setResultFor('getSkillRecordingState', idleResolver.promise);
        element = document.createElement('record-replay-side-panel');
        document.body.appendChild(element);
        await microtasksFinished();

        callbackRemote.onSkillRecordingActionUpdated(
            0, makeAction('Buffered Action', 200000n));
        callbackRemote.onTranscriptUpdate(
            'buffered voice', {microseconds: 250000n}, true);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        // Buffered updates must not flash in DOM before rehydration resolves.
        assertEquals(0, element.shadowRoot.querySelectorAll('.rl-step').length);
        assertEquals(
            0, element.shadowRoot.querySelectorAll('.rl-transcript').length);

        // Resolving idle discards buffered events.
        idleResolver.resolve({
          state: {
            isRecording: false,
            actions: [],
            transcripts: [],
            compiledPromptPreview: '',
          },
        });
        await microtasksFinished();
        assertEquals(0, element.shadowRoot.querySelectorAll('.rl-step').length);
        assertEquals(
            0, element.shadowRoot.querySelectorAll('.rl-transcript').length);

        // When rehydration resolves active, buffered events are merged.
        element.remove();
        const activeResolver =
            new PromiseResolver<{state: SkillRecordingState}>();
        handler.setResultFor('getSkillRecordingState', activeResolver.promise);
        element = document.createElement('record-replay-side-panel');
        document.body.appendChild(element);
        await microtasksFinished();

        callbackRemote.onSkillRecordingActionUpdated(
            1, makeAction('Live Action', 200000n));
        callbackRemote.onTranscriptUpdate(
            'live voice', {microseconds: 250000n}, true);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(0, element.shadowRoot.querySelectorAll('.rl-step').length);

        activeResolver.resolve({
          state: {
            isRecording: true,
            actions: [makeAction('Snapshot Action', 100000n)],
            transcripts:
                [{text: 'snapshot voice', timestamp: {microseconds: 150000n}}],
            compiledPromptPreview: '',
          },
        });
        await microtasksFinished();

        assertTrue(!!element.shadowRoot.querySelector('#stop-recording'));
        assertEquals(2, element.shadowRoot.querySelectorAll('.rl-step').length);
        const transcripts =
            element.shadowRoot.querySelectorAll('.rl-transcript');
        assertEquals(2, transcripts.length);
        assertTrue(transcripts[0]!.textContent.includes('snapshot voice'));
        assertTrue(transcripts[1]!.textContent.includes('live voice'));
      });
});
