// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {AnnotationMode, PluginController, PluginControllerEventType, UserAction} from 'chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/pdf_viewer_wrapper.js';
import type {SaveMessage} from 'chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/pdf_viewer_wrapper.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {getNewTestBeforeUnloadProxy} from './test_before_unload_proxy.js';
import {setUpTestPdfViewerPrivateProxy} from './test_pdf_viewer_private_proxy.js';
import {createTextBox, getRequiredElement, getTextBox, setupMockMetricsPrivate, setupTestMockPluginForInk, startFinishModifiedInkStroke} from './test_util.js';

const viewer = document.body.querySelector('pdf-viewer')!;
const viewerToolbar = viewer.$.toolbar;
const controller = PluginController.getInstance();
const mockPlugin = setupTestMockPluginForInk();
// Set a reply for the save message that will bypass opening a file dialog
// and saving the data to disk.
mockPlugin.setReplyToSave(true);
const mockMetricsPrivate = setupMockMetricsPrivate();
const SaveRequestType = chrome.pdfViewerPrivate.SaveRequestType;
type SaveRequestType = chrome.pdfViewerPrivate.SaveRequestType;

// Disable beforeunload to avoid hanging after tests succeed.
getNewTestBeforeUnloadProxy();

function getDownloadControls() {
  return getRequiredElement(viewerToolbar, 'viewer-download-controls');
}

function getFirstSaveMessageName(): string {
  return loadTimeData.getBoolean('pdfGetSaveDataInBlocks') ?
      'getSuggestedFileName' :
      'save';
}

function getSaveRequestType(message: {
  saveRequestTypeForTesting?: SaveRequestType,
  saveRequestType?: SaveRequestType,
}): SaveRequestType {
  return loadTimeData.getBoolean('pdfGetSaveDataInBlocks') ?
      message.saveRequestTypeForTesting! :
      message.saveRequestType!;
}

// Test saving with annotations. The download control's action menu should be
// opened.
async function testSaveWithAnnotations() {
  const downloadControls = getDownloadControls();
  const actionMenu = downloadControls.$.menu;

  // The download menu should be shown.
  await eventToPromise('save-menu-shown-for-testing', downloadControls);
  chrome.test.assertTrue(
      mockPlugin.findMessage<SaveMessage>(getFirstSaveMessageName()) ===
      undefined);
  chrome.test.assertTrue(actionMenu.open);

  const onSaveInitiated = eventToPromise('save-initiated-for-testing', viewer);
  const onSaveCompleted = eventToPromise('save-completed-for-testing', viewer);

  // Click on "Edited".
  const buttons = actionMenu.querySelectorAll('button');
  chrome.test.assertEq(2, buttons.length);
  buttons[0]!.click();

  // A message should be sent to the plugin to save as annotated.
  await onSaveInitiated;
  const saveMessage =
      mockPlugin.findMessage<SaveMessage>(getFirstSaveMessageName());
  chrome.test.assertTrue(saveMessage !== undefined);
  chrome.test.assertEq(
      getSaveRequestType(saveMessage), SaveRequestType.ANNOTATION);
  chrome.test.assertFalse(actionMenu.open);

  await onSaveCompleted;
}

chrome.test.runTests([
  // Tests that while in annotation mode, on a PDF without any edits, clicking
  // the download button will save the PDF as original.
  async function testSaveOriginal() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    viewerToolbar.setAnnotationMode(AnnotationMode.DRAW);
    await microtasksFinished();
    chrome.test.assertEq(AnnotationMode.DRAW, viewerToolbar.annotationMode);

    const downloadControls = getDownloadControls();
    const downloadButton = downloadControls.$.save;
    const actionMenu = downloadControls.$.menu;
    chrome.test.assertFalse(actionMenu.open);

    const onSaveInitiated =
        eventToPromise('save-initiated-for-testing', viewer);
    const onSaveCompleted =
        eventToPromise('save-completed-for-testing', viewer);
    downloadButton.click();

    // A message should be sent to the plugin to save as original.
    await onSaveInitiated;
    const saveMessage =
        mockPlugin.findMessage<SaveMessage>(getFirstSaveMessageName());
    chrome.test.assertTrue(saveMessage !== undefined);
    chrome.test.assertEq(
        getSaveRequestType(saveMessage), SaveRequestType.ORIGINAL);
    chrome.test.assertFalse(actionMenu.open);
    chrome.test.assertEq(AnnotationMode.DRAW, viewerToolbar.annotationMode);

    await onSaveCompleted;
    mockMetricsPrivate.assertCount(UserAction.SAVE_ORIGINAL_ONLY, 1);
    chrome.test.succeed();
  },

  // Tests that while in annotation mode, after adding an ink stroke, clicking
  // the download button will prompt the download menu.
  async function testSaveMenuWithStroke() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    const downloadControls = getDownloadControls();
    const actionMenu = downloadControls.$.menu;

    chrome.test.assertFalse(actionMenu.open);

    startFinishModifiedInkStroke(controller);
    await microtasksFinished();
    downloadControls.$.save.click();

    await testSaveWithAnnotations();
    mockMetricsPrivate.assertCount(UserAction.SAVE_WITH_INK2_ANNOTATION, 1);
    chrome.test.succeed();
  },

  // Tests that while in annotation mode, clicking the "Original" save button
  // saves the original PDF.
  async function testSaveOriginalWithStroke() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    const downloadControls = getDownloadControls();
    const actionMenu = downloadControls.$.menu;

    chrome.test.assertFalse(actionMenu.open);

    downloadControls.$.save.click();

    // The download menu should be shown.
    await eventToPromise('save-menu-shown-for-testing', downloadControls);
    chrome.test.assertTrue(
        mockPlugin.findMessage<SaveMessage>(getFirstSaveMessageName()) ===
        undefined);
    chrome.test.assertTrue(actionMenu.open);

    const onSaveInitiated =
        eventToPromise('save-initiated-for-testing', viewer);
    const onSaveCompleted =
        eventToPromise('save-completed-for-testing', viewer);
    // Click on "Original".
    const buttons = actionMenu.querySelectorAll('button');
    chrome.test.assertEq(2, buttons.length);
    buttons[1]!.click();

    // A message should be sent to the plugin to save as annotated.
    await onSaveInitiated;
    const saveMessage =
        mockPlugin.findMessage<SaveMessage>(getFirstSaveMessageName());
    chrome.test.assertTrue(saveMessage !== undefined);
    chrome.test.assertEq(
        getSaveRequestType(saveMessage), SaveRequestType.ORIGINAL);
    chrome.test.assertFalse(actionMenu.open);

    await onSaveCompleted;
    mockMetricsPrivate.assertCount(UserAction.SAVE_ORIGINAL, 1);
    chrome.test.succeed();
  },

  // Tests that while outside of annotation mode, on a PDF with an ink stroke,
  // clicking the download button will prompt the download menu.
  async function testSaveMenuWithStrokeExitAnnotationMode() {
    chrome.test.assertEq(AnnotationMode.DRAW, viewerToolbar.annotationMode);

    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    viewerToolbar.setAnnotationMode(AnnotationMode.OFF);
    await microtasksFinished();
    chrome.test.assertEq(AnnotationMode.OFF, viewerToolbar.annotationMode);

    const downloadControls = getDownloadControls();
    downloadControls.$.menu.close();
    downloadControls.$.save.click();

    await testSaveWithAnnotations();
    mockMetricsPrivate.assertCount(UserAction.SAVE_WITH_INK2_ANNOTATION, 1);
    chrome.test.succeed();
  },

  // An undo operation will remove the only ink stroke from the PDF. Tests that
  // while in annotation mode, after an undo operation, clicking the download
  // button will save the PDF as original.
  async function testSaveOriginalAfterUndo() {
    chrome.test.assertEq(AnnotationMode.OFF, viewerToolbar.annotationMode);

    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    viewerToolbar.setAnnotationMode(AnnotationMode.DRAW);
    await microtasksFinished();
    chrome.test.assertEq(AnnotationMode.DRAW, viewerToolbar.annotationMode);

    const undoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#undo');
    chrome.test.assertFalse(undoButton.disabled);

    const downloadControls = getDownloadControls();
    const downloadButton = downloadControls.$.save;
    const actionMenu = downloadControls.$.menu;
    actionMenu.close();

    undoButton.click();
    await microtasksFinished();

    // After undo, there aren't any ink strokes on the PDF, and the button will
    // be disabled.
    chrome.test.assertTrue(undoButton.disabled);

    const onSaveInitiated =
        eventToPromise('save-initiated-for-testing', viewer);
    const onSaveCompleted =
        eventToPromise('save-completed-for-testing', viewer);
    downloadButton.click();

    // A message should be sent to the plugin to save as original.
    await onSaveInitiated;
    const saveMessage =
        mockPlugin.findMessage<SaveMessage>(getFirstSaveMessageName());
    chrome.test.assertTrue(saveMessage !== undefined);
    chrome.test.assertEq(
        getSaveRequestType(saveMessage), SaveRequestType.ORIGINAL);
    chrome.test.assertFalse(actionMenu.open);

    await onSaveCompleted;
    mockMetricsPrivate.assertCount(UserAction.SAVE_ORIGINAL_ONLY, 1);
    chrome.test.succeed();
  },

  // A redo operation will add the ink stroke back to the PDF. Tests that while
  // in annotation mode, after a redo operation, clicking the download button
  // will prompt the download menu.
  async function testSaveMenuAfterRedo() {
    mockPlugin.clearMessages();

    const redoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#redo');
    chrome.test.assertFalse(redoButton.disabled);

    const downloadControls = getDownloadControls();
    const downloadButton = downloadControls.$.save;
    const actionMenu = downloadControls.$.menu;

    redoButton.click();
    await microtasksFinished();
    downloadButton.click();

    // The download menu should be shown.
    await eventToPromise('save-menu-shown-for-testing', downloadControls);
    chrome.test.assertTrue(
        mockPlugin.findMessage<SaveMessage>(getFirstSaveMessageName()) ===
        undefined);
    chrome.test.assertTrue(actionMenu.open);
    chrome.test.succeed();
  },

  // Tests that while in annotation mode, after undoing all edits on the PDF,
  // clicking the download button will save the PDF as original.
  async function testSaveOriginalAfterFullUndo() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    // Add another ink stroke. There should now be two ink strokes on the PDF.
    startFinishModifiedInkStroke(controller);
    await microtasksFinished();

    const undoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#undo');
    chrome.test.assertFalse(undoButton.disabled);

    // Undo both ink strokes.
    undoButton.click();
    undoButton.click();
    await microtasksFinished();

    // There shouldn't be any ink strokes on the PDF.
    chrome.test.assertTrue(undoButton.disabled);

    const downloadControls = getDownloadControls();
    const downloadButton = downloadControls.$.save;
    const actionMenu = downloadControls.$.menu;
    actionMenu.close();

    const onSaveInitiated =
        eventToPromise('save-initiated-for-testing', viewer);
    const onSaveCompleted =
        eventToPromise('save-completed-for-testing', viewer);
    downloadButton.click();

    // A message should be sent to the plugin to save as original.
    await onSaveInitiated;
    const saveMessage =
        mockPlugin.findMessage<SaveMessage>(getFirstSaveMessageName());
    chrome.test.assertTrue(saveMessage !== undefined);
    chrome.test.assertEq(
        getSaveRequestType(saveMessage), SaveRequestType.ORIGINAL);
    chrome.test.assertFalse(actionMenu.open);

    await onSaveCompleted;
    mockMetricsPrivate.assertCount(UserAction.SAVE_ORIGINAL_ONLY, 1);
    chrome.test.succeed();
  },

  // Tests that while in text annotation mode, on a PDF without any edits,
  // clicking the download button will save the PDF as original, even if
  // a textbox is open.
  async function testSaveOriginalInTextMode() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();
    loadTimeData.overrideValues({'pdfTextAnnotationsEnabled': true});
    viewerToolbar.strings = Object.assign({}, viewerToolbar.strings);
    await microtasksFinished();

    viewerToolbar.setAnnotationMode(AnnotationMode.TEXT);
    await microtasksFinished();
    chrome.test.assertEq(AnnotationMode.TEXT, viewerToolbar.annotationMode);
    createTextBox();
    await microtasksFinished();
    const textbox = getTextBox(viewer);
    chrome.test.assertTrue(!!textbox);
    chrome.test.assertTrue(isVisible(textbox));

    const downloadControls = getDownloadControls();
    const downloadButton = downloadControls.$.save;
    const actionMenu = downloadControls.$.menu;
    chrome.test.assertFalse(actionMenu.open);

    const onSaveInitiated =
        eventToPromise('save-initiated-for-testing', viewer);
    const onSaveCompleted =
        eventToPromise('save-completed-for-testing', viewer);
    downloadButton.click();

    // A message should be sent to the plugin to save as original.
    await onSaveInitiated;
    const saveMessage =
        mockPlugin.findMessage<SaveMessage>(getFirstSaveMessageName());
    chrome.test.assertTrue(saveMessage !== undefined);
    chrome.test.assertEq(
        getSaveRequestType(saveMessage), SaveRequestType.ORIGINAL);
    chrome.test.assertFalse(actionMenu.open);
    chrome.test.assertEq(AnnotationMode.TEXT, viewerToolbar.annotationMode);
    mockMetricsPrivate.assertCount(UserAction.SAVE_ORIGINAL_ONLY, 1);

    // Textbox should be hidden.
    chrome.test.assertFalse(isVisible(textbox));

    await onSaveCompleted;
    chrome.test.succeed();
  },

  // Tests that while in text annotation mode, after editing an annotation,
  // clicking the download button will prompt the download menu.
  async function testSaveMenuWithTextBoxOpen() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    const downloadControls = getDownloadControls();
    const actionMenu = downloadControls.$.menu;

    chrome.test.assertFalse(actionMenu.open);

    createTextBox();
    await microtasksFinished();
    const textbox = getTextBox(viewer);
    chrome.test.assertTrue(!!textbox);
    chrome.test.assertTrue(isVisible(textbox));
    textbox.$.textbox.value = 'Hello';
    textbox.$.textbox.dispatchEvent(new CustomEvent('input'));
    await microtasksFinished();

    downloadControls.$.save.click();

    await testSaveWithAnnotations();
    // Textbox is closed and annotation is committed.
    chrome.test.assertFalse(isVisible(textbox));
    // The finishTextAnnotation message should have been sent before save.
    const saveIndex = mockPlugin.messages.findIndex(
        message => message.type === getFirstSaveMessageName());
    const setTextIndex = mockPlugin.messages.findIndex(
        message => message.type === 'finishTextAnnotation');
    chrome.test.assertFalse(setTextIndex === -1);
    chrome.test.assertTrue(setTextIndex < saveIndex);
    mockMetricsPrivate.assertCount(UserAction.SAVE_WITH_INK2_ANNOTATION, 1);
    chrome.test.succeed();
  },

  // Tests that while in text annotation mode, after undoing all edits on the
  // PDF, clicking the download button will save the PDF as original.
  async function testSaveOriginalAfterFullUndoText() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    // Add another annotation. There should now be 2 text annotations on the
    // PDF.
    PluginController.getInstance().getEventTarget().dispatchEvent(
        new CustomEvent(PluginControllerEventType.FINISH_INK_STROKE));
    await microtasksFinished();

    const undoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#undo');
    chrome.test.assertFalse(undoButton.disabled);

    // Undo both text annotations.
    undoButton.click();
    undoButton.click();
    await microtasksFinished();

    // There shouldn't be any ink strokes or text annotations on the PDF.
    chrome.test.assertTrue(undoButton.disabled);

    const downloadControls = getDownloadControls();
    const downloadButton = downloadControls.$.save;
    const actionMenu = downloadControls.$.menu;
    actionMenu.close();

    const onSaveInitiated =
        eventToPromise('save-initiated-for-testing', viewer);
    const onSaveCompleted =
        eventToPromise('save-completed-for-testing', viewer);
    downloadButton.click();

    // A message should be sent to the plugin to save as original.
    await onSaveInitiated;
    const saveMessage =
        mockPlugin.findMessage<SaveMessage>(getFirstSaveMessageName());
    chrome.test.assertTrue(saveMessage !== undefined);
    chrome.test.assertEq(
        getSaveRequestType(saveMessage), SaveRequestType.ORIGINAL);
    chrome.test.assertFalse(actionMenu.open);

    await onSaveCompleted;
    mockMetricsPrivate.assertCount(UserAction.SAVE_ORIGINAL_ONLY, 1);
    chrome.test.succeed();
  },

  // A redo operation will add the text annotation back to the PDF. Tests that
  // while in annotation mode, after a redo operation, clicking the download
  // button will prompt the download menu.
  async function testSaveMenuAfterRedoText() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();
    const redoButton =
        getRequiredElement<HTMLButtonElement>(viewerToolbar, '#redo');
    chrome.test.assertFalse(redoButton.disabled);

    const downloadControls = getDownloadControls();
    const downloadButton = downloadControls.$.save;

    redoButton.click();
    await microtasksFinished();
    mockMetricsPrivate.assertCount(UserAction.SAVE_WITH_INK2_ANNOTATION, 0);

    downloadButton.click();
    await testSaveWithAnnotations();
    mockMetricsPrivate.assertCount(UserAction.SAVE_WITH_INK2_ANNOTATION, 1);

    // The test should be able to successfully exit, as PDF Viewer should have
    // turned off the beforeunload dialog after the successful save.
    chrome.test.succeed();
  },

  async function testSaveWithTextBoxOpen() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    // Enable text annotations.
    loadTimeData.overrideValues({'pdfTextAnnotationsEnabled': true});
    viewerToolbar.strings = Object.assign({}, viewerToolbar.strings);
    await microtasksFinished();

    // Switch to TEXT mode.
    viewerToolbar.setAnnotationMode(AnnotationMode.TEXT);
    await microtasksFinished();

    // Create a textbox.
    createTextBox();
    await microtasksFinished();
    const textbox = getTextBox(viewer)!;
    chrome.test.assertTrue(!!textbox);

    // Edit the textbox.
    textbox.$.textbox.value = 'Save me';
    textbox.$.textbox.dispatchEvent(new CustomEvent('input'));
    await microtasksFinished();

    const downloadControls = getDownloadControls();
    const actionMenu = downloadControls.$.menu;

    // Trigger save menu.
    downloadControls.$.save.click();
    await eventToPromise('save-menu-shown-for-testing', downloadControls);
    chrome.test.assertTrue(actionMenu.open);

    const onSaveInitiated =
        eventToPromise('save-initiated-for-testing', viewer);
    const onSaveCompleted =
        eventToPromise('save-completed-for-testing', viewer);

    // Click on "Edited".
    const buttons = actionMenu.querySelectorAll('button');
    chrome.test.assertEq(2, buttons.length);
    buttons[0]!.click();

    await onSaveInitiated;
    chrome.test.assertFalse(actionMenu.open);

    // The finishTextAnnotation message should have been sent before save.
    const saveMessageName = getFirstSaveMessageName();
    const setTextIndex = mockPlugin.messages.findIndex(
        message => message.type === 'finishTextAnnotation');
    const saveIndex = mockPlugin.messages.findIndex(
        message => message.type === saveMessageName);

    chrome.test.assertNe(-1, saveIndex);
    chrome.test.assertNe(-1, setTextIndex);
    chrome.test.assertTrue(setTextIndex < saveIndex);

    // Textbox is closed and annotation is committed.
    chrome.test.assertFalse(isVisible(textbox));

    await onSaveCompleted;
    chrome.test.succeed();
  },

  // Tests that when both fillable form edits and Ink2 annotations are present,
  // saving records `UserAction.SAVE_WITH_INK2_ANNOTATION` and does not record
  // `UserAction.SAVE_EDITED`.
  // Note: `setIsEditing` cannot be unset, so tests expecting no form edits must
  // run before this test.
  async function testSaveWithFormEditsAndStroke() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    viewerToolbar.setAnnotationMode(AnnotationMode.DRAW);
    await microtasksFinished();
    chrome.test.assertEq(AnnotationMode.DRAW, viewerToolbar.annotationMode);

    // Simulate editing a fillable PDF form field and adding an Ink2 stroke.
    controller.getEventTarget().dispatchEvent(new CustomEvent(
        PluginControllerEventType.PLUGIN_MESSAGE,
        {detail: {type: 'setIsEditing'}}));
    startFinishModifiedInkStroke(controller);
    await microtasksFinished();

    const downloadControls = getDownloadControls();
    chrome.test.assertTrue(downloadControls.hasEdits);
    chrome.test.assertTrue(downloadControls.hasInk2Edits);
    chrome.test.assertFalse(downloadControls.$.menu.open);

    downloadControls.$.save.click();

    await testSaveWithAnnotations();
    mockMetricsPrivate.assertCount(UserAction.SAVE, 1);
    mockMetricsPrivate.assertCount(UserAction.SAVE_FIRST, 1);
    mockMetricsPrivate.assertCount(UserAction.SAVE_WITH_INK2_ANNOTATION, 1);
    mockMetricsPrivate.assertCount(
        UserAction.SAVE_WITH_INK2_ANNOTATION_FIRST, 1);
    // TODO(crbug.com/591255098): Record form edits in `PDF.Actions` when saving
    // with both form edits and Ink2 annotations.
    mockMetricsPrivate.assertCount(UserAction.SAVE_EDITED, 0);
    mockMetricsPrivate.assertCount(UserAction.SAVE_EDITED_FIRST, 0);
    chrome.test.succeed();
  },

  // <if expr="enable_pdf_save_to_drive">
  async function testSaveToDriveWithTextBoxOpen() {
    mockPlugin.clearMessages();
    mockMetricsPrivate.reset();

    // Enable save to drive and text annotations.
    loadTimeData.overrideValues({
      'pdfSaveToDrive': true,
      'pdfTextAnnotationsEnabled': true,
    });
    viewerToolbar.strings = Object.assign({}, viewerToolbar.strings);
    await microtasksFinished();

    const privateProxy = setUpTestPdfViewerPrivateProxy(viewer);

    // Switch to TEXT mode.
    viewerToolbar.setAnnotationMode(AnnotationMode.TEXT);
    await microtasksFinished();

    // Create a textbox.
    createTextBox();
    await microtasksFinished();
    const textbox = getTextBox(viewer)!;
    chrome.test.assertTrue(!!textbox);
    chrome.test.assertTrue(isVisible(textbox));

    // Edit the textbox.
    textbox.$.textbox.value = 'Drive';
    textbox.$.textbox.dispatchEvent(new CustomEvent('input'));
    await microtasksFinished();

    const controls =
        getRequiredElement(viewerToolbar, 'viewer-save-to-drive-controls');
    const actionMenu = controls.$.menu;

    // Click Save to Drive and the menu should open.
    controls.$.save.click();
    await eventToPromise('save-menu-shown-for-testing', controls);
    chrome.test.assertTrue(actionMenu.open);

    // Click on "Edited".
    const buttons = actionMenu.querySelectorAll('button');
    chrome.test.assertEq(2, buttons.length);
    buttons[0]!.click();

    // Wait for saveToDrive to be called on privateProxy.
    await privateProxy.whenCalled('saveToDrive');
    chrome.test.assertEq(false, actionMenu.open);

    // The finishTextAnnotation message should have been sent.
    const setTextIndex = mockPlugin.messages.findIndex(
        message => message.type === 'finishTextAnnotation');
    chrome.test.assertNe(-1, setTextIndex);

    // Textbox is closed and annotation is committed.
    chrome.test.assertFalse(isVisible(textbox));

    chrome.test.succeed();
  },
  // </if>
]);
