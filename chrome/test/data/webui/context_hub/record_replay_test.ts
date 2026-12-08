// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://context-hub/record_replay/record_replay.js';

import {browserProxyFactory, PageHandlerRemote, SkillRecordingActionType} from 'chrome://context-hub/context_hub.mojom-webui.js';
import type {PageRemote, SkillRecordingAction, SkillRecordingSessionData, SkillRecordingState} from 'chrome://context-hub/context_hub.mojom-webui.js';
import type {RecordReplayElement} from 'chrome://context-hub/record_replay/record_replay.js';
import {applyActionUpdate, applyTranscriptUpdate, buildRecordingExportFilename, buildRecordingExportZip, formatTimestamp, getSafeScreenshotDataUrl, hasRecordedArtifacts, NO_MES_RESPONSE_TEXT, rehydrateRecordingState} from 'chrome://context-hub/record_replay/record_replay_utils.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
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

  test('ignores stray transcript updates when idle after rehydration',
       async () => {
         const [startBtn, stopBtn] = getControlButtons();
         assertFalse(startBtn.disabled);
         assertTrue(stopBtn.disabled);

         callbackRemote.onTranscriptUpdate(
             'stray update', {microseconds: 100000n}, true);
         await callbackRemote.$.flushForTesting();
         await microtasksFinished();

         assertFalse(startBtn.disabled);
         assertTrue(stopBtn.disabled);
         assertEquals(
             0, element.shadowRoot.querySelectorAll('.transcript-item').length);
       });

  test('rehydrates active recording and completed session on connect',
       async () => {
         element.remove();
         handler.setResultFor('getSkillRecordingState', Promise.resolve({
           state: {
             isRecording: true,
             actions: [],
             transcripts: [{
               text: 'rehydrated transcript',
               timestamp: {microseconds: 250000n},
             }],
             compiledPromptPreview: '',
           },
         }));
         element = document.createElement('record-replay');
         document.body.appendChild(element);
         await microtasksFinished();

         let [startBtn, stopBtn] = getControlButtons();
         assertTrue(startBtn.disabled);
         assertFalse(stopBtn.disabled);
         assertEquals(
             1, element.shadowRoot.querySelectorAll('.transcript-item').length);

         element.remove();
         handler.setResultFor('getSkillRecordingState', Promise.resolve({
           state: {
             isRecording: false,
             actions: [{
               type: SkillRecordingActionType.kLeftClick,
               description: 'Saved Action',
               timestamp: {microseconds: 500000n},
               currentUrl: 'https://example.com/',
               screenshotDataUrl: null,
               isLoadingScreenshot: false,
             }],
             transcripts: [],
             compiledPromptPreview: 'saved preview',
           },
         }));
         element = document.createElement('record-replay');
         document.body.appendChild(element);
         await microtasksFinished();

         [startBtn, stopBtn] = getControlButtons();
         assertFalse(startBtn.disabled);
         assertTrue(stopBtn.disabled);
         const actionItems =
             element.shadowRoot.querySelectorAll('.action-item');
         assertEquals(1, actionItems.length);
         assertTrue(actionItems[0]!.textContent.includes('Saved Action'));
       });

  test('disables Start Recording while compiling skill', async () => {
    const compileResolver =
        new PromiseResolver<{skillInstructions: string}>();
    handler.setResultFor(
        'generateSkillFromRecording', compileResolver.promise);

    callbackRemote.onSkillRecordingStarted();
    callbackRemote.onSkillRecordingStopped({
      actions: [{
        type: SkillRecordingActionType.kLeftClick,
        description: 'Click Save',
        timestamp: {microseconds: 100000n},
        currentUrl: null,
        screenshotDataUrl: null,
        isLoadingScreenshot: false,
      }],
      transcripts: [],
      compiledPromptPreview: 'preview',
    });
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    const [startBtn] = getControlButtons();
    const createBtn = element.shadowRoot.querySelector<CrButtonElement>(
        '.compiled-data cr-button');
    assertTrue(!!createBtn);
    assertFalse(startBtn.disabled);
    assertFalse(createBtn.disabled);

    createBtn.click();
    await microtasksFinished();
    assertTrue(startBtn.disabled);
    assertTrue(createBtn.disabled);

    compileResolver.resolve({skillInstructions: 'Step 1: Click Save'});
    await microtasksFinished();

    assertFalse(startBtn.disabled);
    assertFalse(createBtn.disabled);
    const mesResponse = element.shadowRoot.querySelector('.mes-response');
    assertTrue(!!mesResponse);
    assertEquals('Step 1: Click Save', mesResponse.textContent);
  });

  test('buffers transcript during rehydration off-DOM until settled',
       async () => {
         element.remove();
         const stateResolver =
             new PromiseResolver<{state: SkillRecordingState}>();
         handler.setResultFor('getSkillRecordingState', stateResolver.promise);
         element = document.createElement('record-replay');
         document.body.appendChild(element);
         await microtasksFinished();

         // Transcript arrives before getSkillRecordingState resolves.
         callbackRemote.onTranscriptUpdate(
             'buffered during rehydration', {microseconds: 100000n}, true);
         await callbackRemote.$.flushForTesting();
         await microtasksFinished();

         // Recording UI and buffered transcripts must stay off-DOM before
         // rehydration settles.
         const [startBtn, stopBtn] = getControlButtons();
         assertFalse(startBtn.disabled);
         assertTrue(stopBtn.disabled);
         assertFalse(!!element.shadowRoot.querySelector('.recording-status'));
         assertEquals(
             0, element.shadowRoot.querySelectorAll('.transcript-item').length);

         // If rehydration rejects, buffered transcripts are dropped and
         // controls remain idle.
         stateResolver.reject(new Error('IPC failed'));
         await microtasksFinished();
         assertFalse(startBtn.disabled);
         assertTrue(stopBtn.disabled);
         assertEquals(
             0, element.shadowRoot.querySelectorAll('.transcript-item').length);

         // When rehydration resolves with an active recording, buffered
         // transcripts are merged into the snapshot and rendered.
         element.remove();
         const activeResolver =
             new PromiseResolver<{state: SkillRecordingState}>();
         handler.setResultFor('getSkillRecordingState', activeResolver.promise);
         element = document.createElement('record-replay');
         document.body.appendChild(element);
         await microtasksFinished();

         callbackRemote.onTranscriptUpdate(
             'live buffered', {microseconds: 200000n}, true);
         await callbackRemote.$.flushForTesting();
         await microtasksFinished();
         assertEquals(
             0, element.shadowRoot.querySelectorAll('.transcript-item').length);

         activeResolver.resolve({
           state: {
             isRecording: true,
             actions: [],
             transcripts: [{
               text: 'snapshot item',
               timestamp: {microseconds: 100000n},
             }],
             compiledPromptPreview: '',
           },
         });
         await microtasksFinished();
         const [activeStartBtn, activeStopBtn] = getControlButtons();
         assertTrue(activeStartBtn.disabled);
         assertFalse(activeStopBtn.disabled);
         const items = element.shadowRoot.querySelectorAll('.transcript-item');
         assertEquals(2, items.length);
         assertTrue(items[0]!.textContent.includes('snapshot item'));
         assertTrue(items[1]!.textContent.includes('live buffered'));
       });

  test('exports recorded session as a zip download', async () => {
    assertEquals(null, element.shadowRoot.querySelector('#export-zip-button'));

    callbackRemote.onSkillRecordingStopped({
      actions: [{
        type: SkillRecordingActionType.kLeftClick,
        description: 'Clicked Submit',
        timestamp: {microseconds: 150000n},
        currentUrl: 'https://example.com/',
        screenshotDataUrl: 'data:image/jpeg;base64,/9j/4AAQ',
        isLoadingScreenshot: false,
      }],
      transcripts: [{
        text: 'click submit',
        timestamp: {microseconds: 100000n},
      }],
      compiledPromptPreview: 'compiled preview',
    });
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    const exportBtn =
        element.shadowRoot.querySelector<CrButtonElement>('#export-zip-button');
    assertTrue(!!exportBtn);

    let createdBlob: Blob|null = null;
    let revokedUrl: string|null = null;
    let clickedDownload: string|null = null;

    const origCreateObjectUrl = URL.createObjectURL;
    const origRevokeObjectUrl = URL.revokeObjectURL;
    const origAnchorClick = HTMLAnchorElement.prototype.click;

    URL.createObjectURL = (obj: Blob|MediaSource) => {
      createdBlob = obj as Blob;
      return 'blob:test-export';
    };
    URL.revokeObjectURL = (url: string) => {
      revokedUrl = url;
    };
    HTMLAnchorElement.prototype.click = function(this: HTMLAnchorElement) {
      clickedDownload = this.download;
    };

    try {
      exportBtn.click();
      await microtasksFinished();
    } finally {
      URL.createObjectURL = origCreateObjectUrl;
      URL.revokeObjectURL = origRevokeObjectUrl;
      HTMLAnchorElement.prototype.click = origAnchorClick;
    }

    assertTrue(createdBlob !== null);
    assertEquals('application/zip', (createdBlob as Blob).type);
    assertTrue((createdBlob as Blob).size > 0);
    assertEquals('blob:test-export', revokedUrl);
    assertTrue(clickedDownload !== null);
    assertTrue(
        /^rnr_\d{4}-\d{2}-\d{2}_\d{2}-\d{2}-\d{2}_example-com\.zip$/.test(
            clickedDownload as string));
  });
});

suite('RecordReplayUtils', () => {
  function makeAction(
      description: string, microseconds: bigint,
      isLoadingScreenshot: boolean = false): SkillRecordingAction {
    return {
      type: SkillRecordingActionType.kLeftClick,
      description,
      timestamp: {microseconds},
      currentUrl: null,
      screenshotDataUrl: null,
      isLoadingScreenshot,
    };
  }

  test('getSafeScreenshotDataUrl validates JPEG data URL prefix', () => {
    const valid = 'data:image/jpeg;base64,/9j/4AAQ';
    assertEquals(valid, getSafeScreenshotDataUrl(valid));
    assertEquals(null, getSafeScreenshotDataUrl(null));
    assertEquals(null, getSafeScreenshotDataUrl(undefined));
    assertEquals(null, getSafeScreenshotDataUrl('data:image/jpeg;base64,'));
    assertEquals(null, getSafeScreenshotDataUrl('https://example.com/a.jpg'));
    assertEquals(
        null, getSafeScreenshotDataUrl('data:image/svg+xml;base64,PHN2Zz4='));
  });

  test('formatTimestamp formats and clamps values', () => {
    assertEquals('N/A', formatTimestamp(null));
    assertEquals('00:00.000', formatTimestamp({microseconds: 0n}));
    assertEquals('00:00.000', formatTimestamp({microseconds: -500000n}));
    assertEquals('01:02.345', formatTimestamp({microseconds: 62345678n}));
  });

  test('applyActionUpdate inserts sorted, updates in place, and guards index',
       () => {
         const a0 = makeAction('First', 100000n);
         const a1 = makeAction('Second', 200000n);
         const a0Updated = makeAction('First updated', 100000n);

         let actions = applyActionUpdate([], 1, a1);
         actions = applyActionUpdate(actions, 0, a0);
         assertEquals(2, actions.length);
         assertEquals(0, actions[0]!.actionIndex);
         assertEquals(1, actions[1]!.actionIndex);

         actions = applyActionUpdate(actions, 0, a0Updated);
         assertEquals('First updated', actions[0]!.action.description);

         // Invalid indices are no-ops and return the original array reference.
         assertEquals(actions, applyActionUpdate(actions, -1, a0));
         assertEquals(actions, applyActionUpdate(actions, 1.5, a0));
       });

  test('applyTranscriptUpdate overwrites interim, trims text, and assigns stepIndex',
       () => {
         const actions = [
           {actionIndex: 0, action: makeAction('Step 0', 100000n)},
           {actionIndex: 1, action: makeAction('Step 1', 300000n)},
         ];
         let transcripts = applyTranscriptUpdate(
             [], actions, ' interim ', {microseconds: 200000n}, false);
         assertEquals(1, transcripts.length);
         assertEquals('interim', transcripts[0]!.text);
         assertEquals(0, transcripts[0]!.stepIndex);
         assertFalse(transcripts[0]!.isFinal);

         // Whitespace-only interim or final drops trailing interim.
         assertEquals(
             0,
             applyTranscriptUpdate(
                 transcripts, actions, '   ', {microseconds: 240000n}, false)
                 .length);
         const dropped = applyTranscriptUpdate(
             transcripts, actions, '   ', {microseconds: 250000n}, true);
         assertEquals(0, dropped.length);
         // Whitespace-only update with no trailing interim is a no-op
         // returning the original array reference.
         assertEquals(
             dropped,
             applyTranscriptUpdate(
                 dropped, actions, '  ', {microseconds: 260000n}, true));
         assertEquals(
             dropped,
             applyTranscriptUpdate(
                 dropped, actions, '  ', {microseconds: 265000n}, false));

         // Overwriting interim trims final text and preserves its stepIndex.
         transcripts = applyTranscriptUpdate(
             transcripts, actions, '  finalized  ', {microseconds: 350000n},
             true);
         assertEquals(1, transcripts.length);
         assertEquals(0, transcripts[0]!.stepIndex);
         assertTrue(transcripts[0]!.isFinal);
         assertEquals('finalized', transcripts[0]!.text);

         // Subsequent transcript gets the latest preceding action index.
         transcripts = applyTranscriptUpdate(
             transcripts, actions, 'next', {microseconds: 400000n}, true);
         assertEquals(2, transcripts.length);
         assertEquals(1, transcripts[1]!.stepIndex);
       });

  test('rehydrateRecordingState merges snapshots without duplicating', () => {
    const loadingAction = makeAction('Click', 100000n, true);
    const loadedAction = makeAction('Click', 100000n, false);
    const staleInterim = applyTranscriptUpdate(
        [], [], 'stale interim', {microseconds: 50000n}, false);
    const existingTranscripts = applyTranscriptUpdate(
        applyTranscriptUpdate(
            staleInterim, [], ' hello ', {microseconds: 100000n}, true),
        [], 'live interim', {microseconds: 200000n}, false);

    const active = rehydrateRecordingState(
        {
          isRecording: true,
          actions: [loadingAction],
          transcripts: [{text: 'hello', timestamp: {microseconds: 100000n}}],
          compiledPromptPreview: '',
        },
        [{actionIndex: 0, action: loadedAction}], existingTranscripts);
    assertEquals(1, active.liveActions.length);
    assertFalse(active.liveActions[0]!.action.isLoadingScreenshot);
    assertEquals(2, active.transcripts.length);
    assertEquals('hello', active.transcripts[0]!.text);
    assertEquals('live interim', active.transcripts[1]!.text);

    // Superseded interim (timestamp <= latest snapshot final) is skipped.
    const withSupersededInterim = rehydrateRecordingState(
        {
          isRecording: true,
          actions: [],
          transcripts: [{text: 'hello', timestamp: {microseconds: 100000n}}],
          compiledPromptPreview: '',
        },
        [], staleInterim);
    assertEquals(1, withSupersededInterim.transcripts.length);
    assertEquals('hello', withSupersededInterim.transcripts[0]!.text);

    // Stopped snapshot is authoritative: buffered actions/transcripts are not
    // merged in.
    const extraAction = makeAction('Extra', 200000n, false);
    const stopped = rehydrateRecordingState(
        {
          isRecording: false,
          actions: [loadedAction],
          transcripts: [{text: 'hello', timestamp: {microseconds: 100000n}}],
          compiledPromptPreview: 'preview',
        },
        [{actionIndex: 1, action: extraAction}], existingTranscripts);
    assertEquals(1, stopped.liveActions.length);
    assertEquals(1, stopped.transcripts.length);
    assertTrue(hasRecordedArtifacts(
        false,
        {
          actions: [],
          transcripts: [],
          compiledPromptPreview: '',
        },
        stopped.transcripts));
    assertFalse(hasRecordedArtifacts(
        true,
        {
          actions: [loadedAction],
          transcripts: [],
          compiledPromptPreview: '',
        },
        stopped.transcripts));
  });

  test(
      'buildRecordingExportZip packs data, prompt, response, and screenshots',
      () => {
        // Parse local file headers from an uncompressed (STORE) ZIP buffer.
        function parseStoredZip(bytes: Uint8Array): Map<string, Uint8Array> {
          const view =
              new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
          const decoder = new TextDecoder();
          const files = new Map<string, Uint8Array>();
          let offset = 0;
          while (offset + 4 <= bytes.length &&
                 view.getUint32(offset, true) === 0x04034b50) {
            const compression = view.getUint16(offset + 8, true);
            assertEquals(0, compression);
            const size = view.getUint32(offset + 18, true);
            const nameLen = view.getUint16(offset + 26, true);
            const extraLen = view.getUint16(offset + 28, true);
            const nameStart = offset + 30;
            const dataStart = nameStart + nameLen + extraLen;
            const name =
                decoder.decode(bytes.subarray(nameStart, nameStart + nameLen));
            files.set(name, bytes.subarray(dataStart, dataStart + size));
            offset = dataStart + size;
          }
          // Verify central directory and EOCD signatures follow local entries.
          assertEquals(0x02014b50, view.getUint32(offset, true));
          assertEquals(0x06054b50, view.getUint32(bytes.length - 22, true));
          assertEquals(files.size, view.getUint16(bytes.length - 12, true));
          return files;
        }

        const jpegBytes = new Uint8Array([0xFF, 0xD8, 0xFF, 0xE0]);
        const jpegBase64 = btoa(String.fromCharCode(...jpegBytes));
        const sessionData: SkillRecordingSessionData = {
          actions: [
            {
              type: SkillRecordingActionType.kLeftClick,
              description: 'Clicked Submit',
              timestamp: {microseconds: 150000n},
              currentUrl: 'https://example.com/',
              screenshotDataUrl: `data:image/jpeg;base64,${jpegBase64}`,
              isLoadingScreenshot: false,
            },
            {
              type: SkillRecordingActionType.kNavigation,
              description: 'Navigated',
              timestamp: {microseconds: 250000n},
              currentUrl: 'https://example.com/done',
              screenshotDataUrl: 'https://evil.example/not-a-data-url.jpg',
              isLoadingScreenshot: false,
            },
          ],
          transcripts: [{
            text: 'click submit',
            timestamp: {microseconds: 100000n},
          }],
          compiledPromptPreview: 'Step 1: Clicked Submit',
        };
        const transcripts = applyTranscriptUpdate(
            [], [], 'click submit', {microseconds: 100000n}, true);

        const zipBytes = buildRecordingExportZip(
            sessionData, transcripts, 'Generated skill instructions');
        const files = parseStoredZip(zipBytes);
        const decoder = new TextDecoder();

        assertEquals(4, files.size);
        assertTrue(files.has('data.json'));
        assertTrue(files.has('prompt.txt'));
        assertTrue(files.has('mes_response.txt'));
        assertTrue(files.has('action_1_screenshot.jpg'));
        assertFalse(files.has('action_2_screenshot.jpg'));

        const parsedJson = JSON.parse(decoder.decode(files.get('data.json')));
        assertEquals(
            '150000', parsedJson.sessionData.actions[0].timestamp.microseconds);
        assertEquals(
            'action_1_screenshot.jpg',
            parsedJson.sessionData.actions[0].screenshotFile);
        assertEquals(
            undefined, parsedJson.sessionData.actions[0].screenshotDataUrl);
        assertEquals(null, parsedJson.sessionData.actions[1].screenshotFile);
        assertEquals(
            undefined, parsedJson.sessionData.actions[1].screenshotDataUrl);
        assertEquals('Generated skill instructions', parsedJson.mesResponse);
        assertEquals(
            'Step 1: Clicked Submit', decoder.decode(files.get('prompt.txt')));
        assertEquals(
            'Generated skill instructions',
            decoder.decode(files.get('mes_response.txt')));
        assertEquals(
            Array.from(jpegBytes).join(','),
            Array.from(files.get('action_1_screenshot.jpg')!).join(','));

        // Without mesResponse, mes_response.txt is omitted.
        const withoutMes = buildRecordingExportZip(sessionData, transcripts);
        const filesWithoutMes = parseStoredZip(withoutMes);
        assertFalse(filesWithoutMes.has('mes_response.txt'));
        assertEquals(
            undefined,
            JSON.parse(decoder.decode(filesWithoutMes.get('data.json')))
                .mesResponse);

        // Sentinel NO_MES_RESPONSE_TEXT and whitespace-only strings are
        // omitted from both data.json and mes_response.txt.
        for (const ignoredMes of [NO_MES_RESPONSE_TEXT, '   \n\t  ']) {
          const withIgnoredMes =
              buildRecordingExportZip(sessionData, transcripts, ignoredMes);
          const filesWithIgnoredMes = parseStoredZip(withIgnoredMes);
          assertFalse(filesWithIgnoredMes.has('mes_response.txt'));
          assertEquals(
              undefined,
              JSON.parse(decoder.decode(filesWithIgnoredMes.get('data.json')))
                  .mesResponse);
        }
      });

  test(
      'buildRecordingExportFilename includes local date and title slug', () => {
        const fixedDate = new Date(2026, 11, 4, 14, 5, 9);
        const baseSession: SkillRecordingSessionData = {
          actions: [{
            type: SkillRecordingActionType.kLeftClick,
            description: 'Clicked Submit',
            timestamp: {microseconds: 150000n},
            currentUrl: 'https://www.example.com/checkout?id=1',
            screenshotDataUrl: null,
            isLoadingScreenshot: false,
          }],
          transcripts: [],
          compiledPromptPreview: '',
        };

        // Uses compiled skill heading when available.
        assertEquals(
            'rnr_2026-12-04_14-05-09_weekly-grocery-order.zip',
            buildRecordingExportFilename(
                baseSession, [], '# Weekly Grocery Order\nStep 1...',
                fixedDate));

        // Falls back to hostname (without www.) when not compiled.
        assertEquals(
            'rnr_2026-12-04_14-05-09_example-com.zip',
            buildRecordingExportFilename(baseSession, [], '', fixedDate));

        // Falls back to first final transcript for voice-only recordings.
        const voiceOnly: SkillRecordingSessionData = {
          actions: [],
          transcripts: [],
          compiledPromptPreview: '',
        };
        const transcripts = applyTranscriptUpdate(
            [], [], 'Book flight to NYC!', {microseconds: 100000n}, true);
        assertEquals(
            'rnr_2026-12-04_14-05-09_book-flight-to-nyc.zip',
            buildRecordingExportFilename(
                voiceOnly, transcripts, '', fixedDate));
      });
});
