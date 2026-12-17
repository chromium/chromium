// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.printing;

import org.chromium.build.annotations.NullMarked;

/**
 * This interface describes a class which is responsible of talking to the printing backend.
 *
 * <p>Such class communicates with a {@link PrintingContext}, which in turn talks to the native
 * side.
 *
 * <p>Implementations are typically scoped to a specific {@link org.chromium.ui.base.WindowAndroid}
 * to allow concurrent printing operations in different windows.
 */
@NullMarked
public interface PrintingController {
    /**
     * @return If the controller is busy.
     */
    boolean isBusy();

    /**
     * Initiates printing for {@code printable} using this controller's window and default print
     * manager, with no explicit target frame.
     *
     * @return True if printing started, false if the controller was busy, the Activity is
     *     unavailable, or starting failed.
     */
    boolean startPrint(Printable printable);

    /**
     * Initiates printing for a specific frame of {@code printable} using this controller's window
     * and default print manager.
     *
     * @param renderProcessId Process ID of the frame to print, or -1 if unspecified.
     * @param renderFrameId Routing ID of the frame to print, or -1 if unspecified.
     * @return True if printing started, false if the controller was busy, the Activity is
     *     unavailable, or starting failed.
     */
    boolean startPrint(Printable printable, int renderProcessId, int renderFrameId);

    /**
     * Initiates printing for {@code printable} with an explicit {@link PrintManagerDelegate} and no
     * target frame.
     *
     * @return True if printing started, false if the controller was busy or starting failed.
     */
    boolean startPrint(Printable printable, PrintManagerDelegate printManager);

    /**
     * Initiates printing for a specific frame of {@code printable}.
     *
     * @param renderProcessId Process ID of the frame to print, or -1 if unspecified.
     * @param renderFrameId Routing ID of the frame to print, or -1 if unspecified.
     * @return True if printing started, false if the controller was busy or starting failed.
     */
    boolean startPrint(
            Printable printable,
            PrintManagerDelegate printManager,
            int renderProcessId,
            int renderFrameId);

    /**
     * This method is called by the native side to signal PDF writing process is completed.
     *
     * @param pageCount How many pages native side wrote to PDF file descriptor. Non-positive value
     *     indicates native side writing failed.
     */
    void pdfWritingDone(int pageCount);
}
