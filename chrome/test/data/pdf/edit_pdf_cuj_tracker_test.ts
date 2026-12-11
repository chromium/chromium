// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {AnnotationMode, EditPdfCujTracker, PdfViewerPrivateProxyImpl} from 'chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai/pdf_viewer_wrapper.js';

import {TestPdfViewerPrivateProxy} from './test_pdf_viewer_private_proxy.js';
import {assertCujEvents} from './test_util.js';

const EditPdfCujEvent = chrome.pdfViewerPrivate.EditPdfCujEvent;
const SaveRequestType = chrome.pdfViewerPrivate.SaveRequestType;

suite('EditPdfCujTracker', function() {
  let privateProxy: TestPdfViewerPrivateProxy;
  let tracker: EditPdfCujTracker;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    privateProxy = new TestPdfViewerPrivateProxy();
    PdfViewerPrivateProxyImpl.setInstance(privateProxy);
    tracker = new EditPdfCujTracker();
  });

  test('DrawAndTextModeTransitions', function() {
    tracker.onAnnotationModeChanged(AnnotationMode.OFF, AnnotationMode.DRAW);
    assertCujEvents(privateProxy, [EditPdfCujEvent.ENTERED_DRAW_MODE]);

    tracker.onAnnotationModeChanged(AnnotationMode.DRAW, AnnotationMode.TEXT);
    assertCujEvents(privateProxy, []);

    tracker.onAnnotationModeChanged(AnnotationMode.TEXT, AnnotationMode.DRAW);
    assertCujEvents(privateProxy, []);

    tracker.onAnnotationModeChanged(AnnotationMode.DRAW, AnnotationMode.OFF);
    assertCujEvents(privateProxy, [EditPdfCujEvent.EXITED_ANNOTATION_MODE]);
  });

  test('OffAndSignatureTransitionsEmitNoEvents', function() {
    tracker.onAnnotationModeChanged(
        AnnotationMode.OFF, AnnotationMode.SIGNATURE);
    assertCujEvents(privateProxy, []);

    tracker.onAnnotationModeChanged(
        AnnotationMode.SIGNATURE, AnnotationMode.OFF);
    assertCujEvents(privateProxy, []);
  });

  test('TextToSignatureExitsAndSignatureToOffIsNoOp', function() {
    tracker.onAnnotationModeChanged(AnnotationMode.OFF, AnnotationMode.TEXT);
    assertCujEvents(privateProxy, [EditPdfCujEvent.ENTERED_TEXT_MODE]);

    tracker.onAnnotationModeChanged(
        AnnotationMode.TEXT, AnnotationMode.SIGNATURE);
    assertCujEvents(privateProxy, [EditPdfCujEvent.EXITED_ANNOTATION_MODE]);

    tracker.onAnnotationModeChanged(
        AnnotationMode.SIGNATURE, AnnotationMode.OFF);
    assertCujEvents(privateProxy, []);
  });

  test('DrawToSignatureToDrawExitsAndReEnters', function() {
    tracker.onAnnotationModeChanged(AnnotationMode.OFF, AnnotationMode.DRAW);
    assertCujEvents(privateProxy, [EditPdfCujEvent.ENTERED_DRAW_MODE]);

    tracker.onAnnotationModeChanged(
        AnnotationMode.DRAW, AnnotationMode.SIGNATURE);
    assertCujEvents(privateProxy, [EditPdfCujEvent.EXITED_ANNOTATION_MODE]);

    tracker.onAnnotationModeChanged(
        AnnotationMode.SIGNATURE, AnnotationMode.DRAW);
    assertCujEvents(privateProxy, [EditPdfCujEvent.ENTERED_DRAW_MODE]);
  });

  test('DirtyStateDeduplication', function() {
    tracker.setHasUnsavedEdits(true);
    assertCujEvents(privateProxy, [EditPdfCujEvent.MARKED_DIRTY]);

    tracker.setHasUnsavedEdits(true);
    assertCujEvents(privateProxy, []);

    tracker.setHasUnsavedEdits(false);
    assertCujEvents(privateProxy, [EditPdfCujEvent.MARKED_CLEAN]);

    tracker.setHasUnsavedEdits(false);
    assertCujEvents(privateProxy, []);
  });

  test('ReEntryWhileDirtyEmitsMarkedDirty', function() {
    tracker.setHasUnsavedEdits(true);
    assertCujEvents(privateProxy, [EditPdfCujEvent.MARKED_DIRTY]);

    tracker.onAnnotationModeChanged(AnnotationMode.OFF, AnnotationMode.DRAW);
    assertCujEvents(
        privateProxy,
        [EditPdfCujEvent.ENTERED_DRAW_MODE, EditPdfCujEvent.MARKED_DIRTY]);
  });

  test('CleanSavesEmitNoEvents', function() {
    tracker.onSaveStarted(SaveRequestType.ANNOTATION);
    assertCujEvents(privateProxy, []);

    tracker.onSaveSucceeded(SaveRequestType.ANNOTATION);
    assertCujEvents(privateProxy, []);

    tracker.onSaveStarted(SaveRequestType.ORIGINAL);
    assertCujEvents(privateProxy, []);

    tracker.onSaveSucceeded(SaveRequestType.ORIGINAL);
    assertCujEvents(privateProxy, []);
  });

  test('CleanAnnotationSaveWithMidUploadEditDoesNotEmitSaved', function() {
    tracker.onSaveStarted(SaveRequestType.ANNOTATION);
    assertCujEvents(privateProxy, []);

    tracker.setHasUnsavedEdits(true);
    assertCujEvents(privateProxy, [EditPdfCujEvent.MARKED_DIRTY]);

    tracker.onSaveSucceeded(SaveRequestType.ANNOTATION);
    assertCujEvents(privateProxy, []);
  });

  test('DirtyAnnotationSave', function() {
    tracker.setHasUnsavedEdits(true);
    assertCujEvents(privateProxy, [EditPdfCujEvent.MARKED_DIRTY]);

    tracker.onSaveStarted(SaveRequestType.ANNOTATION);
    assertCujEvents(privateProxy, []);

    tracker.onSaveSucceeded(SaveRequestType.ANNOTATION);
    assertCujEvents(privateProxy, [EditPdfCujEvent.EDITED_SAVE_SUCCEEDED]);

    tracker.setHasUnsavedEdits(false);
    assertCujEvents(privateProxy, [EditPdfCujEvent.MARKED_CLEAN]);
  });

  test('DirtyOriginalSaveDoesNotLatchInFlight', function() {
    tracker.setHasUnsavedEdits(true);
    assertCujEvents(privateProxy, [EditPdfCujEvent.MARKED_DIRTY]);

    tracker.onSaveStarted(SaveRequestType.ORIGINAL);
    assertCujEvents(privateProxy, []);

    tracker.onSaveSucceeded(SaveRequestType.ORIGINAL);
    assertCujEvents(privateProxy, [EditPdfCujEvent.SAVE_ORIGINAL_CLICKED]);

    tracker.setHasUnsavedEdits(false);
    assertCujEvents(privateProxy, [EditPdfCujEvent.MARKED_CLEAN]);
  });

  test('InFlightAnnotationSaveSucceedsAfterMidUploadUndo', function() {
    tracker.setHasUnsavedEdits(true);
    assertCujEvents(privateProxy, [EditPdfCujEvent.MARKED_DIRTY]);

    tracker.onSaveStarted(SaveRequestType.ANNOTATION);
    assertCujEvents(privateProxy, []);

    tracker.setHasUnsavedEdits(false);
    assertCujEvents(privateProxy, []);

    tracker.onSaveSucceeded(SaveRequestType.ANNOTATION);
    assertCujEvents(
        privateProxy,
        [EditPdfCujEvent.EDITED_SAVE_SUCCEEDED, EditPdfCujEvent.MARKED_CLEAN]);
  });

  test('InFlightAnnotationSaveFailsAfterMidUploadUndo', function() {
    tracker.setHasUnsavedEdits(true);
    assertCujEvents(privateProxy, [EditPdfCujEvent.MARKED_DIRTY]);

    tracker.onSaveStarted(SaveRequestType.ANNOTATION);
    assertCujEvents(privateProxy, []);

    tracker.setHasUnsavedEdits(false);
    assertCujEvents(privateProxy, []);

    tracker.onSaveFailedOrCancelled(SaveRequestType.ANNOTATION);
    assertCujEvents(privateProxy, [EditPdfCujEvent.MARKED_CLEAN]);
  });
});
