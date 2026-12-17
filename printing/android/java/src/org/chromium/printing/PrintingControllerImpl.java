// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.printing;

import android.app.Activity;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UnownedUserDataKey;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;

/**
 * Controls the interactions with Android framework related to printing.
 *
 * <p>This class is scoped to a {@link WindowAndroid} via {@link UnownedUserDataKey}. It manages the
 * printing dialog and interactions with the native side.
 *
 * <p>Key characteristics:
 *
 * <ul>
 *   <li><b>Per-Window:</b> Each browser window (WindowAndroid) has its own instance of this
 *       controller.
 *   <li><b>Lifecycle:</b> Instances are created on demand when first accessed. Because they
 *       register as an {@link WindowAndroid.ActivityStateObserver}, they are kept alive strongly by
 *       the {@link WindowAndroid} until it is destroyed. Upon destruction, they are detached from
 *       the host and cleaned up.
 *   <li><b>Busy State:</b> Tracks whether a print job is currently active for this window to
 *       prevent re-entrancy or concurrent conflicting print jobs within the same window.
 *   <li><b>Thread Safety:</b> Designed to be used on the UI thread.
 * </ul>
 *
 * <p>Usage:
 *
 * <pre>
 * PrintingController controller = PrintingControllerImpl.getInstance(window);
 * if (controller != null && !controller.isBusy()) {
 *     controller.startPrint(...);
 * }
 * </pre>
 */
@NullMarked
public class PrintingControllerImpl
        implements PrintingController, WindowAndroid.ActivityStateObserver {
    private static final UnownedUserDataKey<PrintingControllerImpl> KEY =
            new UnownedUserDataKey<PrintingControllerImpl>(
                    PrintingControllerImpl::onDetachedFromHost);

    private final WindowAndroid mWindowAndroid;
    private @Nullable PrintSession mCurrentSession;

    /**
     * Sets a test instance for a specific window.
     *
     * @param window The window to attach the test instance to.
     * @param instance The test instance.
     */
    public static void setPrintingControllerForTesting(
            WindowAndroid window, PrintingControllerImpl instance) {
        UnownedUserDataHost host = window.getUnownedUserDataHost();
        KEY.attachToHost(host, instance);
        ResettersForTesting.register(() -> KEY.detachFromHost(host));
    }

    /**
     * Retrieves the {@link PrintingController} associated with the given {@link WindowAndroid}. If
     * no instance exists, one is created and attached.
     *
     * @param window The window to get the controller for.
     * @return The controller instance.
     */
    public static PrintingController getInstance(WindowAndroid window) {
        ThreadUtils.assertOnUiThread();
        UnownedUserDataHost host = window.getUnownedUserDataHost();
        PrintingControllerImpl controller = KEY.retrieveDataFromHost(host);
        if (controller == null) {
            controller = new PrintingControllerImpl(window);
            KEY.attachToHost(host, controller);
        }
        return controller;
    }

    @VisibleForTesting
    protected PrintingControllerImpl(WindowAndroid window) {
        mWindowAndroid = window;
        mWindowAndroid.addActivityStateObserver(this);
    }

    public void onDetachedFromHost(UnownedUserDataHost host) {
        mWindowAndroid.removeActivityStateObserver(this);
        destroyCurrentSession();
        if (sOnDetachCallbackForTesting != null) sOnDetachCallbackForTesting.run();
    }

    private static @Nullable Runnable sOnDetachCallbackForTesting;

    /**
     * Sets a callback to be invoked when {@link #onDetachedFromHost(UnownedUserDataHost)} is
     * called.
     *
     * @param callback The callback to run.
     */
    public static void setOnDetachCallbackForTesting(Runnable callback) {
        sOnDetachCallbackForTesting = callback;
        ResettersForTesting.register(() -> sOnDetachCallbackForTesting = null);
    }

    @Override
    public void onActivityDestroyed() {
        // If the activity is destroyed, ensure we clean up any pending print jobs to avoid leaks or
        // crashes.
        destroyCurrentSession();
    }

    @Override
    public boolean isBusy() {
        return mCurrentSession != null && mCurrentSession.isBusy();
    }

    @VisibleForTesting
    public @Nullable Printable getPrintable() {
        return mCurrentSession != null ? mCurrentSession.getPrintable() : null;
    }

    public boolean hasCurrentSessionForTesting() {
        return mCurrentSession != null;
    }

    @Override
    public boolean startPrint(final Printable printable) {
        return startPrint(printable, /* renderProcessId= */ -1, /* renderFrameId= */ -1);
    }

    @Override
    public boolean startPrint(final Printable printable, int renderProcessId, int renderFrameId) {
        if (isBusy()) return false;
        Activity activity = mWindowAndroid.getActivity().get();
        if (activity == null || activity.isFinishing() || activity.isDestroyed()) return false;
        return startPrint(
                printable, new PrintManagerDelegateImpl(activity), renderProcessId, renderFrameId);
    }

    @Override
    public boolean startPrint(final Printable printable, PrintManagerDelegate printManager) {
        return startPrint(
                printable, printManager, /* renderProcessId= */ -1, /* renderFrameId= */ -1);
    }

    @Override
    public boolean startPrint(
            final Printable printable,
            PrintManagerDelegate printManager,
            int renderProcessId,
            int renderFrameId) {
        if (isBusy()) return false;
        destroyCurrentSession();
        mCurrentSession =
                new PrintSession(
                        printable,
                        printManager,
                        renderProcessId,
                        renderFrameId,
                        this::onSessionDestroyed);
        if (!mCurrentSession.start(mWindowAndroid)) {
            destroyCurrentSession();
            return false;
        }
        return true;
    }

    private void onSessionDestroyed(PrintSession session) {
        if (mCurrentSession == session) {
            mCurrentSession = null;
        }
    }

    private void destroyCurrentSession() {
        PrintSession session = mCurrentSession;
        mCurrentSession = null;
        if (session != null) {
            session.destroy();
        }
    }

    @Override
    public void pdfWritingDone(int pageCount) {
        if (mCurrentSession != null) {
            mCurrentSession.pdfWritingDone(pageCount);
        }
    }
}
