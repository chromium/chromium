// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.pdf;

import android.net.Uri;
import android.os.ParcelFileDescriptor;

import androidx.pdf.view.PdfView;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.io.File;

/** Interface to handle actions from the PDF viewer. */
@NullMarked
public interface PdfActionsDelegate {
    /**
     * Called when a link in the PDF is clicked.
     *
     * @param uri The uri of the link that was clicked.
     */
    void onLinkClicked(Uri uri);

    /**
     * Called when the PDF document is successfully loaded.
     *
     * @param pageCount The total page count.
     */
    void onDocumentLoaded(int pageCount);

    /**
     * Called when the PDF page is changed.
     *
     * @param pageIndex The 0-based index of the current page.
     * @param zoomLevel The current zoom level.
     */
    void onViewportChanged(int pageIndex, float zoomLevel);

    /**
     * Loads the PdfSelectionCoordinator.
     *
     * @param pdfView The PdfView to use for the coordinator.
     */
    void loadPdfSelectionCoordinator(PdfView pdfView);

    /** Called when the PDF document fails to load. */
    void onDocumentLoadFailed();

    /** Called when the edit mode changes. */
    void onEditModeChanged(boolean editMode);

    /** Enters edit mode. */
    void enterEditMode();

    /** Returns whether the bottom-right PDF toolbox view should be shown. */
    boolean shouldShowToolBoxView();

    /** Returns the URI of the PDF document. */
    @Nullable Uri getUri();

    /**
     * Show pdf specific find in page UI.
     *
     * @return whether the pdf specific find in page UI is shown.
     */
    boolean findInPage();

    /** Returns whether the current PDF is loaded in Incognito mode. */
    boolean isIncognito();

    /** Called when edits are successfully applied to the PDF. */
    void onEditsApplied();

    /**
     * Called when edits are saved.
     *
     * @param tempFile The temporary file containing the saved PDF content (null in Incognito).
     * @param pfd The ParcelFileDescriptor containing the saved PDF content in memory (null in
     *     non-Incognito).
     * @param saveGeneration The save generation the edits were applied for. Callbacks carrying a
     *     generation older than {@link #getSaveGeneration()} are stale and must be dropped.
     * @param onDone The callback to execute when the update has completed.
     */
    void onPdfEditsSaved(
            @Nullable File tempFile,
            @Nullable ParcelFileDescriptor pfd,
            int saveGeneration,
            Runnable onDone);

    /**
     * Called when saving edits to a file failed.
     *
     * @param saveGeneration The save generation the failed save was started for. Stale callbacks
     *     are dropped.
     */
    void onPdfEditsSaveFailed(int saveGeneration);

    /**
     * Returns the current save generation counter, incremented whenever an in-flight save is
     * invalidated.
     */
    default int getSaveGeneration() {
        return 0;
    }
}
