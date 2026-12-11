// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {AnnotationMode} from './constants.js';
import {PdfViewerPrivateProxyImpl} from './pdf_viewer_private_proxy.js';

const EditPdfCujEvent = chrome.pdfViewerPrivate.EditPdfCujEvent;
type EditPdfCujEvent = chrome.pdfViewerPrivate.EditPdfCujEvent;
const SaveRequestType = chrome.pdfViewerPrivate.SaveRequestType;
type SaveRequestType = chrome.pdfViewerPrivate.SaveRequestType;

function isTrackedAnnotationMode(mode: AnnotationMode): boolean {
  return mode === AnnotationMode.DRAW || mode === AnnotationMode.TEXT;
}

/**
 * Tracks Ink2 PDF annotation lifecycle and dirty-state transitions for the
 * Edit PDF Critical User Journey (CUJ) and forwards flat events to the browser
 * process via `PdfViewerPrivateProxy`.
 */
export class EditPdfCujTracker {
  private hasUnsavedEdits_: boolean = false;
  // Keeps the CUJ session dirty while an annotation save (e.g. async Save to
  // Drive upload) is in flight so undoing edits mid-upload does not drop the
  // completion event.
  private hasInFlightDirtyAnnotationSave_: boolean = false;

  setHasUnsavedEdits(hasUnsavedEdits: boolean): void {
    const wasDirty = this.shouldReportDirty_();
    this.hasUnsavedEdits_ = hasUnsavedEdits;
    this.maybeReportDirtyStateChanged_(wasDirty);
  }

  onAnnotationModeChanged(oldMode: AnnotationMode, newMode: AnnotationMode):
      void {
    const wasTracked = isTrackedAnnotationMode(oldMode);
    const isTracked = isTrackedAnnotationMode(newMode);
    if (wasTracked === isTracked) {
      return;
    }
    if (wasTracked) {
      this.report_(EditPdfCujEvent.EXITED_ANNOTATION_MODE);
      return;
    }
    this.report_(
        newMode === AnnotationMode.DRAW ? EditPdfCujEvent.ENTERED_DRAW_MODE :
                                          EditPdfCujEvent.ENTERED_TEXT_MODE);
    if (this.shouldReportDirty_()) {
      this.report_(EditPdfCujEvent.MARKED_DIRTY);
    }
  }

  onSaveStarted(requestType: SaveRequestType): void {
    if (requestType === SaveRequestType.ANNOTATION && this.hasUnsavedEdits_) {
      this.hasInFlightDirtyAnnotationSave_ = true;
    }
  }

  onSaveFailedOrCancelled(requestType: SaveRequestType): void {
    if (requestType !== SaveRequestType.ANNOTATION) {
      return;
    }
    const wasDirty = this.shouldReportDirty_();
    this.hasInFlightDirtyAnnotationSave_ = false;
    this.maybeReportDirtyStateChanged_(wasDirty);
  }

  onSaveSucceeded(requestType: SaveRequestType): void {
    if (requestType === SaveRequestType.ANNOTATION) {
      const wasDirty = this.shouldReportDirty_();
      if (this.hasInFlightDirtyAnnotationSave_) {
        this.report_(EditPdfCujEvent.EDITED_SAVE_SUCCEEDED);
      }
      this.hasInFlightDirtyAnnotationSave_ = false;
      this.maybeReportDirtyStateChanged_(wasDirty);
      return;
    }
    // TODO(crbug.com/406290065): Remove once the Save Original button is
    // removed.
    if (requestType === SaveRequestType.ORIGINAL && this.hasUnsavedEdits_) {
      this.report_(EditPdfCujEvent.SAVE_ORIGINAL_CLICKED);
    }
  }

  private shouldReportDirty_(): boolean {
    return this.hasUnsavedEdits_ || this.hasInFlightDirtyAnnotationSave_;
  }

  private maybeReportDirtyStateChanged_(wasDirty: boolean): void {
    const isDirty = this.shouldReportDirty_();
    if (isDirty === wasDirty) {
      return;
    }
    this.report_(
        isDirty ? EditPdfCujEvent.MARKED_DIRTY : EditPdfCujEvent.MARKED_CLEAN);
  }

  private report_(event: EditPdfCujEvent): void {
    PdfViewerPrivateProxyImpl.getInstance().reportEditPdfCujEvent(event);
  }
}
