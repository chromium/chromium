// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {AnnotationMode, Ink2Manager, PdfViewerPrivateProxyImpl, PluginController, UserAction} from 'chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/pdf_viewer_wrapper.js';
import type {InkTextBoxElement} from 'chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/pdf_viewer_wrapper.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {isMac} from 'chrome://resources/js/platform.js';
import {keyDownOn} from 'chrome://webui-test/keyboard_mock_interactions.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestPdfViewerPrivateProxy} from './test_pdf_viewer_private_proxy.js';
import {assertCheckboxMenuButton, assertCujEvents, createTextBox, enterFullscreenWithUserGesture, finishInkStroke, getRequiredElement, getTextBox, openToolbarMenu, setupMockMetricsPrivate, setupTestMockPluginForInk, startFinishModifiedInkStroke, startInkStroke} from './test_util.js';

const viewer = document.body.querySelector('pdf-viewer')!;
const viewerToolbar = viewer.$.toolbar;
const controller = PluginController.getInstance();
const mockPlugin = setupTestMockPluginForInk();
const mockMetricsPrivate = setupMockMetricsPrivate();
const privateProxy = new TestPdfViewerPrivateProxy();
PdfViewerPrivateProxyImpl.setInstance(privateProxy);
const EditPdfCujEvent = chrome.pdfViewerPrivate.EditPdfCujEvent;

const MODE_BUTTON_SELECTORS = new Map<AnnotationMode, string>([
  [AnnotationMode.DRAW, '#annotate'],
  [AnnotationMode.TEXT, '#text-annotate'],
  [AnnotationMode.SIGNATURE, '#signature'],
]);

function sendUndoShortcutKey(target: Element) {
  keyDownOn(target, 0, isMac ? 'meta' : 'ctrl', 'z');
}

function sendRedoShortcutKey(target: Element) {
  if (isMac) {
    keyDownOn(target, 0, ['meta', 'shift'], 'z');
  } else {
    keyDownOn(target, 0, 'ctrl', 'y');
  }
}

// Utils to add extra wait for Mac13 tests.
async function createTextBoxAndWaitForStateChange(textBox: HTMLElement) {
  const whenStateChanged = eventToPromise('state-changed', textBox);
  createTextBox();
  await whenStateChanged;
  await microtasksFinished();
}

async function commitAnnotationAndWaitForStateChange(
    textBox: InkTextBoxElement) {
  const whenStateChanged = eventToPromise('state-changed', textBox);
  textBox.commitTextAnnotation();
  await whenStateChanged;
  await microtasksFinished();
}

function assertAnnotationMode(expectedMode: AnnotationMode) {
  chrome.test.assertEq(expectedMode, viewerToolbar.annotationMode);
  for (const [mode, selector] of MODE_BUTTON_SELECTORS) {
    const button = viewerToolbar.shadowRoot.querySelector(selector);
    // Feature-gated mode buttons (#text-annotate and #signature) are omitted
    // from the DOM when disabled.
    // TODO(crbug.com/410859904): Remove this check once text annotations and
    // signatures launch.
    if (!button) {
      if (selector === '#text-annotate') {
        chrome.test.assertFalse(
            loadTimeData.getBoolean('pdfTextAnnotationsEnabled'));
      } else {
        chrome.test.assertEq('#signature', selector);
        chrome.test.assertFalse(
            loadTimeData.getBoolean('pdfSignaturesEnabled'));
      }
      chrome.test.assertNe(mode, expectedMode);
      continue;
    }
    const active = expectedMode === mode;
    chrome.test.assertEq(active, button.classList.contains('active'));
    chrome.test.assertEq(
        active.toString(), button.getAttribute('aria-pressed'));
  }
}

chrome.test.runTests([
  // Test that clicking the annotation button toggles annotation mode.
  async function testAnnotationButton() {
    assertAnnotationMode(AnnotationMode.OFF);
    privateProxy.reset();

    const annotateButton = getRequiredElement(viewerToolbar, '#annotate');
    annotateButton.click();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.DRAW);
    assertCujEvents(privateProxy, [EditPdfCujEvent.ENTERED_DRAW_MODE]);

    annotateButton.click();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.OFF);
    assertCujEvents(privateProxy, [EditPdfCujEvent.EXITED_ANNOTATION_MODE]);
    chrome.test.succeed();
  },
  // Test that clicking the text annotation button toggles text annotation mode.
  async function testTextAnnotationButton() {
    // No button if feature param is not enabled.
    loadTimeData.overrideValues({'pdfTextAnnotationsEnabled': false});
    viewerToolbar.strings = Object.assign({}, viewerToolbar.strings);
    await microtasksFinished();
    chrome.test.assertFalse(
        !!viewerToolbar.shadowRoot.querySelector('#text-annotate'));

    // Set the feature param in loadTimeData and trigger Lit binding.
    loadTimeData.overrideValues({'pdfTextAnnotationsEnabled': true});
    viewerToolbar.strings = Object.assign({}, viewerToolbar.strings);
    await microtasksFinished();

    // Button should now exist. Clicking the text annotation button enables
    // text annotation mode.
    assertAnnotationMode(AnnotationMode.OFF);
    const textButton = getRequiredElement(viewerToolbar, '#text-annotate');
    textButton.click();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.TEXT);

    // Clicking the draw annotation button while text is enabled switches to
    // draw mode.
    const annotateButton = getRequiredElement(viewerToolbar, '#annotate');
    annotateButton.click();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.DRAW);

    // Clicking text annotation button while drawing is enabled switches to
    // text mode.
    textButton.click();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.TEXT);

    // Clicking the text button while in text mode exits annotation mode.
    textButton.click();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.OFF);
    chrome.test.succeed();
  },
  // Test that clicking the signature button toggles signature mode.
  async function testSignatureButton() {
    // No button if feature param is not enabled.
    loadTimeData.overrideValues({'pdfSignaturesEnabled': false});
    viewerToolbar.strings = Object.assign({}, viewerToolbar.strings);
    await microtasksFinished();
    chrome.test.assertFalse(
        !!viewerToolbar.shadowRoot.querySelector('#signature'));

    // Set the feature params in loadTimeData and trigger Lit binding.
    loadTimeData.overrideValues({
      'pdfSignaturesEnabled': true,
      'pdfTextAnnotationsEnabled': true,
    });
    viewerToolbar.strings = Object.assign({}, viewerToolbar.strings);
    await microtasksFinished();

    // Button should now exist. Clicking the signature button enables
    // signature mode.
    assertAnnotationMode(AnnotationMode.OFF);
    const signatureButton = getRequiredElement(viewerToolbar, '#signature');
    signatureButton.click();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.SIGNATURE);

    // Clicking the draw annotation button while signature is enabled switches
    // to draw mode.
    const annotateButton = getRequiredElement(viewerToolbar, '#annotate');
    annotateButton.click();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.DRAW);

    // Clicking signature button while drawing is enabled switches to
    // signature mode.
    signatureButton.click();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.SIGNATURE);

    // Clicking the text annotation button while signature is enabled switches
    // to text mode.
    const textButton = getRequiredElement(viewerToolbar, '#text-annotate');
    textButton.click();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.TEXT);

    // Clicking signature button while in text mode switches back to
    // signature mode.
    signatureButton.click();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.SIGNATURE);

    // Clicking the signature button while in signature mode exits annotation
    // mode.
    signatureButton.click();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.OFF);
    chrome.test.succeed();
  },
  // Test that toggling annotation mode does not affect displaying annotations.
  async function testTogglingAnnotationModeDoesNotAffectDisplayAnnotations() {
    // The menu needs to be open to check for visible menu elements.
    await openToolbarMenu(viewerToolbar);

    // Start the test with annotation mode disabled and annotations displayed.
    assertAnnotationMode(AnnotationMode.OFF);
    const showAnnotationsButton =
        getRequiredElement(viewerToolbar, '#show-annotations-button');
    assertCheckboxMenuButton(viewerToolbar, showAnnotationsButton, true);

    // Enabling and disabling annotation mode shouldn't affect displaying
    // annotations.
    viewerToolbar.setAnnotationMode(AnnotationMode.DRAW);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.DRAW);
    assertCheckboxMenuButton(viewerToolbar, showAnnotationsButton, true);
    viewerToolbar.setAnnotationMode(AnnotationMode.OFF);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.OFF);
    assertCheckboxMenuButton(viewerToolbar, showAnnotationsButton, true);

    // Hide annotations.
    showAnnotationsButton.click();
    await microtasksFinished();

    // Clicking the button closes the menu, so re-open it.
    await openToolbarMenu(viewerToolbar);

    assertCheckboxMenuButton(viewerToolbar, showAnnotationsButton, false);

    // Enabling and disabling annotation mode shouldn't affect displaying
    // annotations.
    viewerToolbar.setAnnotationMode(AnnotationMode.DRAW);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.DRAW);
    assertCheckboxMenuButton(viewerToolbar, showAnnotationsButton, false);
    viewerToolbar.setAnnotationMode(AnnotationMode.OFF);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.OFF);
    assertCheckboxMenuButton(viewerToolbar, showAnnotationsButton, false);
    chrome.test.succeed();
  },
  // Test that toggling annotation mode sends a message to the PDF content.
  async function testToggleAnnotationModeSendsMessage() {
    assertAnnotationMode(AnnotationMode.OFF);

    viewerToolbar.setAnnotationMode(AnnotationMode.DRAW);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.DRAW);

    let enableMessage =
        mockPlugin.findMessage<{type: string, mode: AnnotationMode}>(
            'setAnnotationMode');
    chrome.test.assertTrue(enableMessage !== undefined);
    chrome.test.assertEq(enableMessage.mode, AnnotationMode.DRAW);

    mockPlugin.clearMessages();

    viewerToolbar.setAnnotationMode(AnnotationMode.TEXT);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.TEXT);

    enableMessage =
        mockPlugin.findMessage<{type: string, mode: AnnotationMode}>(
            'setAnnotationMode');
    chrome.test.assertTrue(enableMessage !== undefined);
    chrome.test.assertEq(enableMessage.mode, AnnotationMode.TEXT);

    mockPlugin.clearMessages();

    viewerToolbar.setAnnotationMode(AnnotationMode.OFF);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.OFF);

    const disableMessage =
        mockPlugin.findMessage<{type: string, mode: AnnotationMode}>(
            'setAnnotationMode');
    chrome.test.assertTrue(disableMessage !== undefined);
    chrome.test.assertEq(disableMessage.mode, AnnotationMode.OFF);
    chrome.test.succeed();
  },
  // Test that entering presentation mode exits annotation mode, and exiting
  // presentation mode re-enters annotation mode.
  async function testPresentationModeExitsAnnotationMode() {
    // First, check that there's no interaction with toggling presentation mode
    // when annotation mode is disabled.
    assertAnnotationMode(AnnotationMode.OFF);

    await enterFullscreenWithUserGesture();
    assertAnnotationMode(AnnotationMode.OFF);

    document.exitFullscreen();
    await eventToPromise('fullscreenchange', viewer.$.scroller);
    assertAnnotationMode(AnnotationMode.OFF);

    // Now, check the interaction of toggling presentation mode when annotation
    // mode is enabled.
    viewerToolbar.setAnnotationMode(AnnotationMode.DRAW);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.DRAW);

    // Entering presentation mode should disable annotation mode.
    privateProxy.reset();
    await enterFullscreenWithUserGesture();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.OFF);

    // Exiting presentation mode should re-enable annotation mode.
    document.exitFullscreen();
    await eventToPromise('fullscreenchange', viewer.$.scroller);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.DRAW);
    assertCujEvents(privateProxy, []);

    chrome.test.succeed();
  },
  async function testPresentationModeExitsTextAnnotationMode() {
    // Check toggling presentation mode when text annotation mode is enabled.
    viewerToolbar.setAnnotationMode(AnnotationMode.TEXT);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.TEXT);

    // Entering presentation mode should disable text annotation mode.
    await enterFullscreenWithUserGesture();
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.OFF);

    // Exiting presentation mode should re-enable text annotation mode.
    document.exitFullscreen();
    await eventToPromise('fullscreenchange', viewer.$.scroller);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.TEXT);

    // Re-enable draw mode for subsequent tests.
    viewerToolbar.setAnnotationMode(AnnotationMode.DRAW);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.DRAW);

    chrome.test.succeed();
  },
  // Test the behavior of the undo and redo buttons.
  async function testUndoRedo() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    const undoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#undo');
    const redoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#redo');

    // The buttons should be disabled when there aren't any strokes.
    chrome.test.assertTrue(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);

    // Perform a stroke that did not modify anything. The undo/redo state should
    // not change.
    startInkStroke(controller);
    finishInkStroke(controller, false);
    await microtasksFinished();

    chrome.test.assertTrue(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);

    // Draw a stroke. The undo button should be enabled.
    startFinishModifiedInkStroke(controller);
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);

    // Undo the stroke. The redo button should be enabled.
    undoButton.click();
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    chrome.test.assertTrue(undoButton.disabled);
    chrome.test.assertFalse(redoButton.disabled);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Perform a stroke that did not modify anything. The undo/redo state should
    // not change.
    startInkStroke(controller);
    finishInkStroke(controller, false);
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    chrome.test.assertTrue(undoButton.disabled);
    chrome.test.assertFalse(redoButton.disabled);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Redo the stroke. The undo button should be enabled.
    mockPlugin.clearMessages();
    redoButton.click();
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') !== undefined);
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 1);

    // After redo, draw a stroke and undo it after. The undo button and redo
    // button should both be enabled.
    mockPlugin.clearMessages();
    startFinishModifiedInkStroke(controller);
    undoButton.click();
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertFalse(redoButton.disabled);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 2);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 1);

    // Draw another stroke, overriding the stroke that could've been redone. The
    // undo button should be enabled.
    startFinishModifiedInkStroke(controller);
    await microtasksFinished();

    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);

    Ink2Manager.getInstance().resetStackForTesting();
    chrome.test.succeed();
  },
  // Test that the undo and redo buttons are disabled when a text form field is
  // focused.
  async function testUndoRedoButtonsDisabledOnFormFieldFocus() {
    mockPlugin.clearMessages();

    assertAnnotationMode(AnnotationMode.DRAW);

    // Exit annotation mode, since form fields can only be focused outside of
    // annotation mode.
    viewerToolbar.setAnnotationMode(AnnotationMode.OFF);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.OFF);

    const undoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#undo');
    const redoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#redo');

    // Draw two strokes and undo, so that both undo and redo buttons are
    // enabled.
    startFinishModifiedInkStroke(controller);
    startFinishModifiedInkStroke(controller);
    await microtasksFinished();

    undoButton.click();
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertFalse(redoButton.disabled);

    mockPlugin.clearMessages();

    // Simulate focusing on a text form field. Both buttons should be disabled.
    mockPlugin.dispatchEvent(new MessageEvent(
        'message', {data: {type: 'formFocusChange', focused: 'text'}}));
    await microtasksFinished();

    chrome.test.assertTrue(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);

    // Simulate focusing on a non-text form field. Both buttons should be
    // enabled.
    mockPlugin.dispatchEvent(new MessageEvent(
        'message', {data: {type: 'formFocusChange', focused: 'non-text'}}));
    await microtasksFinished();

    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertFalse(redoButton.disabled);

    // Simulate removing focus from the form. Both buttons should be enabled.
    mockPlugin.dispatchEvent(new MessageEvent(
        'message', {data: {type: 'formFocusChange', focused: 'none'}}));
    await microtasksFinished();

    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertFalse(redoButton.disabled);

    Ink2Manager.getInstance().resetStackForTesting();
    chrome.test.succeed();
  },
  async function testUndoRedoTextAnnotation() {
    // Set the feature param in loadTimeData and trigger Lit binding.
    loadTimeData.overrideValues({'pdfTextAnnotationsEnabled': true});
    viewerToolbar.strings = Object.assign({}, viewerToolbar.strings);
    await microtasksFinished();

    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    // Enter draw mode to draw a stroke.
    viewerToolbar.setAnnotationMode(AnnotationMode.DRAW);
    await microtasksFinished();

    const undoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#undo');
    const redoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#redo');

    // The buttons should be disabled when there aren't any changes.
    chrome.test.assertTrue(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);

    // Draw a stroke. The undo button should be enabled.
    startFinishModifiedInkStroke(controller);
    await microtasksFinished();
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);

    // Button still enabled after changing to text annotation mode.
    viewerToolbar.setAnnotationMode(AnnotationMode.TEXT);
    await microtasksFinished();
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);

    // Create a textbox. The undo button should now be disabled.
    const textBox = getTextBox(viewer);
    chrome.test.assertTrue(!!textBox);
    chrome.test.assertFalse(isVisible(textBox));
    await createTextBoxAndWaitForStateChange(textBox);
    chrome.test.assertTrue(isVisible(textBox));
    chrome.test.assertTrue(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);

    // Simulate closing the textbox with no changes. Now the undo button is
    // enabled again.
    await commitAnnotationAndWaitForStateChange(textBox);
    chrome.test.assertFalse(isVisible(textBox));
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);

    // Undo the stroke. The redo button should be enabled.
    undoButton.click();
    await microtasksFinished();
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    chrome.test.assertTrue(undoButton.disabled);
    chrome.test.assertFalse(redoButton.disabled);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Add a textbox. The redo button is disabled.
    mockPlugin.clearMessages();
    await createTextBoxAndWaitForStateChange(textBox);
    chrome.test.assertTrue(isVisible(textBox));
    chrome.test.assertTrue(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);

    // Make a change to the textbox before closing. Now the undo button
    // should be enabled, since there is a new text annotation change. Redo
    // is disabled since the new text annotation overrides the stroke that
    // could have been redone.
    const whenStateChanged = eventToPromise('state-changed', textBox);
    textBox.$.textbox.value = 'Hello';
    textBox.$.textbox.dispatchEvent(new CustomEvent('input'));
    // Wait for textbox state edited.
    await whenStateChanged;
    await microtasksFinished();
    await commitAnnotationAndWaitForStateChange(textBox);
    chrome.test.assertFalse(isVisible(textBox));
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);

    // Reset state for later tests.
    Ink2Manager.getInstance().resetStackForTesting();
    viewerToolbar.setAnnotationMode(AnnotationMode.OFF);
    await microtasksFinished();
    chrome.test.succeed();
  },
  // Test that the undo and redo buttons are active but do nothing when a stroke
  // is in progress.
  async function testUndoRedoButtonsAreNoopsWhenStrokeInProgress() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    const undoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#undo');
    const redoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#redo');

    // The buttons should be disabled when there aren't any strokes.
    chrome.test.assertTrue(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);

    // Draw 2 strokes and undo one. The undo/redo buttons should be enabled.
    startFinishModifiedInkStroke(controller);
    startFinishModifiedInkStroke(controller);
    await microtasksFinished();
    undoButton.click();
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertFalse(redoButton.disabled);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Start drawing another stroke, but do not finish it yet.
    mockPlugin.clearMessages();
    startInkStroke(controller);
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertFalse(redoButton.disabled);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Try to undo, which should do nothing even though the button is enabled.
    mockPlugin.clearMessages();
    undoButton.click();
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertFalse(redoButton.disabled);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Try to redo, which should do nothing even though the button is enabled.
    mockPlugin.clearMessages();
    redoButton.click();
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertFalse(redoButton.disabled);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Finish the stroke. Redo button is no longer enabled.
    mockPlugin.clearMessages();
    finishInkStroke(controller, true);
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Make sure undo works. Then both buttons are enabled.
    mockPlugin.clearMessages();
    undoButton.click();
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertFalse(redoButton.disabled);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 2);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Make sure redo works. Then redo button is disabled again.
    mockPlugin.clearMessages();
    redoButton.click();
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') !== undefined);
    chrome.test.assertFalse(undoButton.disabled);
    chrome.test.assertTrue(redoButton.disabled);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 2);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 1);

    Ink2Manager.getInstance().resetStackForTesting();
    chrome.test.succeed();
  },
  // Test the behavior of the undo redo keyboard shortcuts.
  async function testUndoRedoKeyboardShortcuts() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    assertAnnotationMode(AnnotationMode.OFF);

    // Enable annotation mode.
    viewerToolbar.setAnnotationMode(AnnotationMode.DRAW);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.DRAW);

    startFinishModifiedInkStroke(controller);

    sendUndoShortcutKey(viewerToolbar);

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    mockPlugin.clearMessages();

    sendRedoShortcutKey(viewerToolbar);

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') !== undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 1);

    if (!isMac) {
      sendUndoShortcutKey(viewerToolbar);
      mockPlugin.clearMessages();

      keyDownOn(viewerToolbar, 0, ['ctrl', 'shift'], 'z');
      chrome.test.assertTrue(
          mockPlugin.findMessage('annotationRedo') !== undefined);
      mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 2);
      mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 2);

      sendUndoShortcutKey(viewerToolbar);
      mockPlugin.clearMessages();

      keyDownOn(viewerToolbar, 0, ['ctrl', 'shift'], 'Z');
      chrome.test.assertTrue(
          mockPlugin.findMessage('annotationRedo') !== undefined);
      mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 3);
      mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 3);
    }

    Ink2Manager.getInstance().resetStackForTesting();
    chrome.test.succeed();
  },
  // Test that the undo and redo keyboard shortcuts are disabled when a text
  // form field is focused.
  async function testUndoRedoShortcutsDisabledOnFormFieldFocus() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    assertAnnotationMode(AnnotationMode.DRAW);

    // Draw two strokes and undo, so that both undo and redo buttons are
    // enabled.
    startFinishModifiedInkStroke(controller);
    startFinishModifiedInkStroke(controller);
    await microtasksFinished();

    getRequiredElement<HTMLButtonElement>(viewerToolbar, '#undo').click();

    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);

    // Exit annotation mode, since form fields can only be focused outside of
    // annotation mode.
    viewerToolbar.setAnnotationMode(AnnotationMode.OFF);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.OFF);

    mockPlugin.clearMessages();

    // Simulate focusing on a text form field. Both shortcuts should be
    // disabled.
    mockPlugin.dispatchEvent(new MessageEvent(
        'message', {data: {type: 'formFocusChange', focused: 'text'}}));
    await microtasksFinished();

    sendUndoShortcutKey(viewerToolbar);
    sendRedoShortcutKey(viewerToolbar);

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Simulate focusing on a non-text form field. Both shortcuts should be
    // enabled.
    mockPlugin.dispatchEvent(new MessageEvent(
        'message', {data: {type: 'formFocusChange', focused: 'non-text'}}));
    await microtasksFinished();

    sendUndoShortcutKey(viewerToolbar);
    sendRedoShortcutKey(viewerToolbar);

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') !== undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 2);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 1);

    mockPlugin.clearMessages();

    // Simulate removing focus from the form. Both shortcuts should be enabled.
    mockPlugin.dispatchEvent(new MessageEvent(
        'message', {data: {type: 'formFocusChange', focused: 'none'}}));
    await microtasksFinished();

    sendUndoShortcutKey(viewerToolbar);
    sendRedoShortcutKey(viewerToolbar);

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') !== undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 3);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 2);

    Ink2Manager.getInstance().resetStackForTesting();
    chrome.test.succeed();
  },
  // Test the behavior of the undo redo keyboard shortcuts in text annotation
  // mode.
  async function testUndoRedoKeyboardShortcutsTextAnnotation() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    assertAnnotationMode(AnnotationMode.OFF);

    // Enable text annotation mode.
    viewerToolbar.setAnnotationMode(AnnotationMode.TEXT);
    await microtasksFinished();
    assertAnnotationMode(AnnotationMode.TEXT);

    // Simulate committing an edited text annotation.
    startFinishModifiedInkStroke(controller);

    sendUndoShortcutKey(viewerToolbar);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);
    mockPlugin.clearMessages();

    sendRedoShortcutKey(viewerToolbar);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') !== undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 1);
    mockPlugin.clearMessages();

    // Shortcuts don't work when there is an active text box (instead, they
    // are handled by the native <textarea> element).
    const textBox = getTextBox(viewer);
    chrome.test.assertTrue(!!textBox);
    await createTextBoxAndWaitForStateChange(textBox);
    sendUndoShortcutKey(viewerToolbar);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 1);
    mockPlugin.clearMessages();

    // Close textbox. Undo works again.
    await commitAnnotationAndWaitForStateChange(textBox);
    sendUndoShortcutKey(viewerToolbar);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 2);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 1);
    mockPlugin.clearMessages();

    // Redo also doesn't work with a textbox open.
    await createTextBoxAndWaitForStateChange(textBox);
    sendRedoShortcutKey(viewerToolbar);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 2);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 1);
    mockPlugin.clearMessages();

    // Close textbox. Redo works again.
    await commitAnnotationAndWaitForStateChange(textBox);
    sendRedoShortcutKey(viewerToolbar);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') !== undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 2);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 2);
    mockPlugin.clearMessages();

    Ink2Manager.getInstance().resetStackForTesting();
    chrome.test.succeed();
  },
  // Test that the undo and redo keyboard shortcuts do nothing when a stroke is
  // in progress.
  async function testUndoRedoKeyboardShortcutsAreNoopsWhenStrokeInProgress() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    // Draw 2 strokes and undo one. The undo/redo buttons should be enabled.
    startFinishModifiedInkStroke(controller);
    startFinishModifiedInkStroke(controller);
    await microtasksFinished();
    sendUndoShortcutKey(viewerToolbar);

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Start drawing another stroke, but do not finish it yet.
    mockPlugin.clearMessages();
    startInkStroke(controller);
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Try to undo, which should do nothing.
    mockPlugin.clearMessages();
    sendUndoShortcutKey(viewerToolbar);

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Try to redo, which should do nothing.
    mockPlugin.clearMessages();
    sendRedoShortcutKey(viewerToolbar);

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Finish the stroke. Redo is no longer possible.
    mockPlugin.clearMessages();
    finishInkStroke(controller, true);
    await microtasksFinished();

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 1);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Make sure undo works.
    mockPlugin.clearMessages();
    sendUndoShortcutKey(viewerToolbar);

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') !== undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') === undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 2);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 0);

    // Make sure redo works.
    mockPlugin.clearMessages();
    sendRedoShortcutKey(viewerToolbar);

    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationUndo') === undefined);
    chrome.test.assertTrue(
        mockPlugin.findMessage('annotationRedo') !== undefined);
    mockMetricsPrivate.assertCount(UserAction.UNDO_INK2, 2);
    mockMetricsPrivate.assertCount(UserAction.REDO_INK2, 1);

    Ink2Manager.getInstance().resetStackForTesting();
    chrome.test.succeed();
  },

  // Test that announcements are read by screen readers when undoing and redoing
  // annotations via buttons or keyboard shortcuts.
  async function testUndoRedoAnnouncements() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    const undoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#undo');
    const redoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#redo');

    // Draw a stroke.
    startFinishModifiedInkStroke(controller);
    await microtasksFinished();

    // Undo via button click.
    let whenAnnounced = eventToPromise<CustomEvent<{messages: string[]}>>(
        'cr-a11y-announcer-messages-sent', document.body);
    undoButton.click();
    let event = await whenAnnounced;
    chrome.test.assertTrue(event.detail.messages.includes(
        loadTimeData.getString('ink2AnnotationUndone')));

    // Redo via button click.
    whenAnnounced = eventToPromise<CustomEvent<{messages: string[]}>>(
        'cr-a11y-announcer-messages-sent', document.body);
    redoButton.click();
    event = await whenAnnounced;
    chrome.test.assertTrue(event.detail.messages.includes(
        loadTimeData.getString('ink2AnnotationRedone')));

    // Undo via shortcut key.
    whenAnnounced = eventToPromise<CustomEvent<{messages: string[]}>>(
        'cr-a11y-announcer-messages-sent', document.body);
    sendUndoShortcutKey(viewerToolbar);
    event = await whenAnnounced;
    chrome.test.assertTrue(event.detail.messages.includes(
        loadTimeData.getString('ink2AnnotationUndone')));

    // Redo via shortcut key.
    whenAnnounced = eventToPromise<CustomEvent<{messages: string[]}>>(
        'cr-a11y-announcer-messages-sent', document.body);
    sendRedoShortcutKey(viewerToolbar);
    event = await whenAnnounced;
    chrome.test.assertTrue(event.detail.messages.includes(
        loadTimeData.getString('ink2AnnotationRedone')));

    Ink2Manager.getInstance().resetStackForTesting();
    chrome.test.succeed();
  },
]);
