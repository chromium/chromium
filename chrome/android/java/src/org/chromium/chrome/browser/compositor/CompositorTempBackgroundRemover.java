// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import android.os.Handler;
import android.os.Looper;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerHost;
import org.chromium.chrome.browser.toolbar.ControlContainer;

import java.util.function.Supplier;

/**
 * Schedules removal of the temporary startup background on {@link CompositorView} once the first
 * composited frame is drawn, with a fallback timeout so the background is never stuck indefinitely.
 */
@NullMarked
final class CompositorTempBackgroundRemover {
    private static final long BACKGROUND_REMOVAL_TIMEOUT_MS = 2500;

    private final LayoutManagerHost mLayoutManagerHost;
    private final Supplier<CompositorView> mCompositorViewSupplier;
    private final Supplier<@Nullable ControlContainer> mControlContainerSupplier;

    private final Handler mHandler = new Handler(Looper.getMainLooper());

    /** Whether a temporary background removal is currently scheduled and not yet executed. */
    private boolean mIsPending;

    CompositorTempBackgroundRemover(
            LayoutManagerHost layoutManagerHost,
            Supplier<CompositorView> compositorViewSupplier,
            Supplier<@Nullable ControlContainer> controlContainerSupplier) {
        mLayoutManagerHost = layoutManagerHost;
        mCompositorViewSupplier = compositorViewSupplier;
        mControlContainerSupplier = controlContainerSupplier;
    }

    /** Cancels any pending temporary background removal and timeout callbacks. */
    void destroy() {
        mIsPending = false;
        mHandler.removeCallbacksAndMessages(null);
    }

    /**
     * Schedules removal of the temporary compositor background, unless a removal is already
     * pending.
     */
    void schedule() {
        if (mIsPending) return;

        mIsPending = true;

        // Request a render. The temporary background will be removed once we are confident that the
        // composited frame has been drawn. We'll also post a runnable to remove the background
        // after a timeout, if the requested render is still not yet effective.
        mLayoutManagerHost.requestRender(this::removeTempBackground);
        mHandler.postDelayed(
                () -> {
                    if (!mIsPending) {
                        // The background was already removed, so mark that we did not time
                        // out.
                        RecordHistogram.recordBooleanHistogram(
                                "Android.TabStrip.TempBackgroundTimedOut", false);
                        return;
                    }

                    // The background has not yet been removed, so mark that we timed out
                    // and remove the background now.
                    RecordHistogram.recordBooleanHistogram(
                            "Android.TabStrip.TempBackgroundTimedOut", true);
                    removeTempBackground();
                },
                BACKGROUND_REMOVAL_TIMEOUT_MS);
    }

    private void removeTempBackground() {
        // schedule() invokes this method from both the render callback and the fallback timeout;
        // ignore the second invocation once the first has already queued the removal.
        if (!mIsPending) return;

        mIsPending = false;
        mHandler.post(
                () -> {
                    mCompositorViewSupplier.get().setBackgroundResource(0);
                    ControlContainer controlContainer = mControlContainerSupplier.get();
                    if (controlContainer != null) {
                        controlContainer.setCompositorBackgroundInitialized();
                    }
                });
    }
}
