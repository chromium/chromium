// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.pdf;

import android.net.Uri;
import android.view.View;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/** Interface for the PDF coordinator in the DFM. */
@NullMarked
public interface PdfCoordinatorInterface {
    /** Returns the intended view for PdfPage tab. */
    View getView();

    /** Returns the filepath of the pdf document. */
    @Nullable String getFilepath();

    /** Called after a pdf page has been removed from the view hierarchy. */
    void destroy();

    /** Reloads the pdf document. */
    void reload();

    /**
     * Returns whether the document has any changes at all, i.e. edits that have already been
     * applied to the file, edits that are still unsaved, or an active edit session. Used to decide
     * whether the original document can be reused (e.g. on reload or download).
     */
    boolean hasChanges();

    /**
     * Returns whether the document holds edits that have not been written to the file yet and would
     * be lost if the page were destroyed or frozen.
     *
     * <p>Unlike {@link #hasChanges()} this excludes edits that were already applied to the file.
     */
    boolean hasUnsavedChanges();

    /** Shows the reload confirmation dialog and runs onConfirm if confirmed. */
    void showReloadConfirmationDialog(Runnable onConfirm);

    /** Called after pdf download complete. */
    void onDownloadComplete(String pdfFilePath, String pdfFileName);

    /** Called when the pdf download fails. */
    void onDownloadFailed();

    /** Show pdf specific find in page UI. */
    boolean findInPage();

    /** Advances or reverses the active find-in-page match ({@code forward} = next). */
    boolean findNext(boolean forward);

    /** Retrieve uri of the pdf document. */
    @Nullable Uri getUri();

    /** Reset PDF load state so that the page can be reloaded/refreshed. */
    void resetLoadState();

    /** Discards all unsaved or applied changes. */
    void discardChanges();

    /** Returns whether the PDF document is currently loaded. */
    boolean isPdfLoaded();

    /** Returns whether the PDF document has a filepath ready to load once its view attaches. */
    boolean hasPendingLoad();

    /**
     * Updates the URL associated with the PDF page.
     *
     * @param url The new URL.
     */
    void onUrlChanged(String url);

    /** Build structured data including content uri and grant permission. */
    @Nullable String requestAssistContent(String filename, boolean isWorkProfile);

    /** Retrieve uri of the pdf document and grant permission to the target package. */
    @Nullable Uri getFileUri(boolean isWorkProfile, @Nullable String targetPackage);

    /**
     * Changes the zoom level of the PDF page.
     *
     * @param decrease Whether to decrease the zoom level.
     * @return True if the PDF page can be zoomed out, false otherwise.
     */
    boolean changeZoomLevel(boolean decrease);

    /**
     * Resets the zoom level of the PDF page to the default zoom level.
     *
     * @return True if the PDF page was zoomed to the default zoom level, false otherwise.
     */
    boolean resetZoomLevel();

    /** Observer for PDF coordinator events. */
    interface Observer {
        /** Called when the "has changes" state of the PDF changes. */
        void onHasChangesChanged();
    }

    /** Adds an observer. */
    void addObserver(Observer observer);

    /** Removes an observer. */
    void removeObserver(Observer observer);

    /** Print the pdf document. */
    void print();

    /**
     * Flushes unsaved draft edits before printing if needed.
     *
     * @param onReady Runnable to invoke once edits are saved and printing can proceed.
     * @return {@code true} if an asynchronous save is in progress and will invoke {@code onReady}
     *     upon completion, or {@code false} if printing can proceed immediately.
     */
    boolean onStartingPrint(Runnable onReady);

    /** Download the pdf document. */
    void download();

    /** Exits edit mode and applies any draft edits. */
    void exitEditMode();
}
