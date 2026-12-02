// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://context-hub/record_replay/record_replay.js';

import {browserProxyFactory, PageHandlerRemote, SkillRecordingActionType} from 'chrome://context-hub/context_hub.mojom-webui.js';
import type {PageRemote, SkillRecordingSessionData} from 'chrome://context-hub/context_hub.mojom-webui.js';
import type {RecordReplayElement} from 'chrome://context-hub/record_replay/record_replay.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('RecordReplay', () => {
  let handler: TestMock<PageHandlerRemote>&PageHandlerRemote;
  let callbackRemote: PageRemote;
  let element: RecordReplayElement;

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

    element = document.createElement('record-replay');
    document.body.appendChild(element);
    await microtasksFinished();
  });

  function getControlButtons(): [CrButtonElement, CrButtonElement] {
    const buttons =
        element.shadowRoot.querySelectorAll<CrButtonElement>('.controls cr-button');
    assertEquals(2, buttons.length);
    return [buttons[0]!, buttons[1]!];
  }

  test('starts and stops recording via browser Mojo events', async () => {
    const [startBtn, stopBtn] = getControlButtons();
    assertFalse(startBtn.disabled);
    assertTrue(stopBtn.disabled);

    // Clicking Start calls the handler without optimistically flipping state.
    startBtn.click();
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('startSkillRecording'));
    assertFalse(startBtn.disabled);
    assertTrue(stopBtn.disabled);

    // Browser confirms recording started.
    callbackRemote.onSkillRecordingStarted();
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();
    assertTrue(startBtn.disabled);
    assertFalse(stopBtn.disabled);
    assertTrue(!!element.shadowRoot.querySelector('.recording-status'));

    // Interim and finalized transcripts appear while recording.
    callbackRemote.onTranscriptUpdate(
        'click submit', {microseconds: 100000n}, true);
    callbackRemote.onTranscriptUpdate(
        'partial interim', {microseconds: 200000n}, false);
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(
        2, element.shadowRoot.querySelectorAll('.transcript-item').length);

    // Clicking Stop sends the IPC without prematurely clearing recording state.
    stopBtn.click();
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('stopSkillRecording'));
    assertTrue(startBtn.disabled);
    assertFalse(stopBtn.disabled);

    // Browser delivers finalized session data on stop, dropping unfinalized
    // interim transcripts and rendering recorded actions.
    const sessionData: SkillRecordingSessionData = {
      actions: [{
        type: SkillRecordingActionType.kLeftClick,
        description: 'Clicked Submit',
        timestamp: {microseconds: 150000n},
        currentUrl: 'https://example.com/',
        screenshotDataUrl: null,
        isLoadingScreenshot: false,
      }],
      transcripts: [{
        text: 'click submit',
        timestamp: {microseconds: 100000n},
      }],
      compiledPromptPreview: 'preview',
    };
    callbackRemote.onSkillRecordingStopped(sessionData);
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    assertFalse(startBtn.disabled);
    assertTrue(stopBtn.disabled);
    const transcriptItems =
        element.shadowRoot.querySelectorAll('.transcript-item');
    assertEquals(1, transcriptItems.length);
    assertTrue(transcriptItems[0]!.textContent.includes('click submit'));
    const actionItems = element.shadowRoot.querySelectorAll('.action-item');
    assertEquals(1, actionItems.length);
    assertTrue(actionItems[0]!.textContent.includes('Clicked Submit'));
  });

  test('back-to-back stop and start transitions stay synchronized', async () => {
    const [startBtn, stopBtn] = getControlButtons();

    callbackRemote.onSkillRecordingStarted();
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();
    assertTrue(startBtn.disabled);

    // Stop followed immediately by a new Start in Mojo order leaves UI
    // recording the new session with previous artifacts cleared.
    callbackRemote.onSkillRecordingStopped({
      actions: [{
        type: SkillRecordingActionType.kLeftClick,
        description: 'Old Action',
        timestamp: {microseconds: 50000n},
        currentUrl: null,
        screenshotDataUrl: null,
        isLoadingScreenshot: false,
      }],
      transcripts: [],
      compiledPromptPreview: 'old preview',
    });
    callbackRemote.onSkillRecordingStarted();
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    assertTrue(startBtn.disabled);
    assertFalse(stopBtn.disabled);
    assertEquals(
        0, element.shadowRoot.querySelectorAll('.action-item').length);
    assertTrue(!!element.shadowRoot.querySelector('.recording-status'));
  });

  test('overwrites interim transcript until finalized', async () => {
    callbackRemote.onSkillRecordingStarted();
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    callbackRemote.onTranscriptUpdate('hel', {microseconds: 100000n}, false);
    callbackRemote.onTranscriptUpdate(
        'hello world', {microseconds: 150000n}, false);
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    let items = element.shadowRoot.querySelectorAll('.transcript-item');
    assertEquals(1, items.length);
    assertTrue(items[0]!.classList.contains('interim'));
    assertTrue(items[0]!.textContent.includes('hello world'));

    // Finalizing overwrites the interim entry, and the next update appends.
    callbackRemote.onTranscriptUpdate(
        'hello world!', {microseconds: 200000n}, true);
    callbackRemote.onTranscriptUpdate(
        'next step', {microseconds: 300000n}, false);
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    items = element.shadowRoot.querySelectorAll('.transcript-item');
    assertEquals(2, items.length);
    assertFalse(items[0]!.classList.contains('interim'));
    assertTrue(items[0]!.textContent.includes('hello world!'));
    assertTrue(items[1]!.classList.contains('interim'));
    assertTrue(items[1]!.textContent.includes('next step'));
  });

  test(
      'starting a new recording cancels in-flight skill generation',
      async () => {
        let resolveGenerate!: (result: {skillInstructions: string}) => void;
        handler.setResultFor(
            'generateSkillFromRecording',
            new Promise<{skillInstructions: string}>(resolve => {
              resolveGenerate = resolve;
            }));

        callbackRemote.onSkillRecordingStopped({
          actions: [{
            type: SkillRecordingActionType.kLeftClick,
            description: 'Clicked Submit',
            timestamp: {microseconds: 150000n},
            currentUrl: 'https://example.com/',
            screenshotDataUrl: null,
            isLoadingScreenshot: false,
          }],
          transcripts: [],
          compiledPromptPreview: 'preview',
        });
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        const generateBtn = element.shadowRoot.querySelector<CrButtonElement>(
            '.compiled-data cr-button')!;
        generateBtn.click();
        await microtasksFinished();
        assertTrue(generateBtn.disabled);

        // Starting a new recording invalidates the pending MES request.
        callbackRemote.onSkillRecordingStarted();
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        // Resolving the stale request must not surface a response or exit
        // recording state.
        resolveGenerate({skillInstructions: 'Stale Skill'});
        await microtasksFinished();

        const [startBtn, stopBtn] = getControlButtons();
        assertTrue(startBtn.disabled);
        assertFalse(stopBtn.disabled);
        assertEquals(null, element.shadowRoot.querySelector('.mes-response'));
      });
});
