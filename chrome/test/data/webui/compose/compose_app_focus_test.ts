// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/compose/app.js';

import type {ComposeAppElement} from 'chrome/browser/resources/compose/app.js';
import {ComposeApiProxyImpl} from 'chrome/browser/resources/compose/compose_api_proxy.js';
import {StyleModifier} from 'chrome/common/compose/compose.mojom-webui.js';
import {assertEquals} from 'chrome/test/data/webui/chai_assert.js';
import {TestComposeApiProxy} from 'chrome/test/data/webui/compose/test_compose_api_proxy.js';
import {microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import {ComposeStatus} from 'components/compose/core/browser/compose_enums.mojom-webui.js';

suite('ComposeApp', function() {
  let testProxy: TestComposeApiProxy;

  async function createApp(): Promise<ComposeAppElement> {
    const app = document.createElement('compose-app');
    document.body.appendChild(app);

    await testProxy.whenCalled('requestInitialState');
    await microtasksFinished();
    return app;
  }

  setup(() => {
    testProxy = new TestComposeApiProxy();
    ComposeApiProxyImpl.setInstance(testProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  function mockResponse(triggeredFromModifier: boolean = false): Promise<void> {
    testProxy.remote.responseReceived({
      status: ComposeStatus.kOk,
      result: 'some response',
      undoAvailable: false,
      redoAvailable: false,
      providedByUser: false,
      onDeviceEvaluationUsed: false,
      triggeredFromModifier,
    });
    return testProxy.remote.$.flushForTesting();
  }

  test('RefocusesInputOnInvalidate', async () => {
    const app = await createApp();
    app.$.textarea.value = 'short';
    await microtasksFinished();
    app.$.submitButton.focus();
    app.$.submitButton.click();
    await microtasksFinished();
    assertEquals(app.$.textarea, app.shadowRoot.activeElement);
  });

  test('FocusesEditInput', async () => {
    testProxy.setOpenMetadata({}, {
      webuiState: JSON.stringify({
        input: 'some input',
        isEditingSubmittedInput: true,
      }),
    });
    const app = await createApp();
    assertEquals(app.$.editTextarea, app.shadowRoot.activeElement);
  });

  test('FocusesEditInputAfterSubmitInput', async () => {
    const app = await createApp();
    app.$.textarea.value = 'test value one';
    await microtasksFinished();
    app.$.submitButton.click();

    await testProxy.whenCalled('compose');
    await mockResponse();
    // One wait for the app to update state and call focus, one more wait for
    // the textarea to focus the edit button.
    await microtasksFinished();
    await microtasksFinished();
    assertEquals(app.$.textarea, app.shadowRoot.activeElement);
  });

  test('FocusesModifierMenuAfterRewrite', async () => {
    const app = await createApp();
    app.$.textarea.value = 'test value';
    app.$.submitButton.click();
    await mockResponse();

    app.$.modifierMenu.value = `${StyleModifier.kCasual}`;
    app.$.modifierMenu.dispatchEvent(new CustomEvent('change'));

    await testProxy.whenCalled('rewrite');
    await mockResponse(true);

    assertEquals(app.$.modifierMenu, app.shadowRoot.activeElement);
  });

  test('FocusesUndoOrRedoButtonAfterUndoClick', async () => {
    // Set up initial state to show undo/redo buttons and mock up a previous
    // state.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testProxy.setOpenMetadata({}, {
      hasPendingRequest: false,
      response: {
        status: ComposeStatus.kOk,
        undoAvailable: true,
        redoAvailable: true,
        providedByUser: false,
        result: 'here is a result',
        onDeviceEvaluationUsed: false,
        triggeredFromModifier: false,
      },
    });
    const appWithUndo = document.createElement('compose-app');
    document.body.appendChild(appWithUndo);
    await testProxy.whenCalled('requestInitialState');

    // If undo is enabled after the undo action, the undo button keeps focus.
    testProxy.setUndoResponseWithUndoAndRedo(true, false);
    appWithUndo.$.undoButton.click();
    await testProxy.whenCalled('undo');
    await microtasksFinished();
    assertEquals(
        appWithUndo.$.undoButton, appWithUndo.shadowRoot.activeElement);

    // If undo is disabled after the undo action, the redo button gains
    // focus.
    testProxy.setUndoResponseWithUndoAndRedo(false, true);
    appWithUndo.$.undoButton.click();
    await testProxy.whenCalled('undo');
    await microtasksFinished();
    assertEquals(
        appWithUndo.$.redoButton, appWithUndo.shadowRoot.activeElement);
  });

  test('FocusesUndoOrRedoButtonAfterRedoClick', async () => {
    // Set up initial state to show undo/redo buttons and mock up a previous
    // state.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testProxy.setOpenMetadata({}, {
      hasPendingRequest: false,
      response: {
        status: ComposeStatus.kOk,
        undoAvailable: true,
        redoAvailable: true,
        providedByUser: false,
        result: 'here is a result',
        onDeviceEvaluationUsed: false,
        triggeredFromModifier: false,
      },
    });
    const appWithRedo = document.createElement('compose-app');
    document.body.appendChild(appWithRedo);
    await testProxy.whenCalled('requestInitialState');

    // If redo is enabled after the redo action, the redo button keeps focus.
    testProxy.setRedoResponseWithUndoAndRedo(false, true);
    appWithRedo.$.redoButton.click();
    await testProxy.whenCalled('redo');
    await microtasksFinished();
    assertEquals(
        appWithRedo.$.redoButton, appWithRedo.shadowRoot.activeElement);

    // If redo is disabled after the redo action, the undo button gains focus.
    testProxy.setRedoResponseWithUndoAndRedo(true, false);
    appWithRedo.$.redoButton.click();
    await testProxy.whenCalled('redo');
    await microtasksFinished();
    assertEquals(
        appWithRedo.$.undoButton, appWithRedo.shadowRoot.activeElement);
  });
});
