// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.offscreen_rendering;

import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.content_public.browser.WebContents;

/**
 * Tab-scoped wrapper around {@link OffscreenRenderingManager.Hold} that automatically closes the
 * hold when the {@link Tab} starts closing or is destroyed.
 */
@NullMarked
public final class TabOffscreenRenderingHold implements AutoCloseable {
    private @Nullable Tab mTab;
    private OffscreenRenderingManager.@Nullable Hold mHold;
    private @Nullable TabObserver mObserver;
    private @Nullable Runnable mOnClosed;

    /**
     * Acquires an offscreen rendering hold for {@code tab} and observes tab closure/destruction.
     * Callers that discard the returned {@link AutoCloseable} handle rely on the attached {@link
     * TabObserver} to close the hold when {@code tab} closes or is destroyed.
     *
     * @param tab The {@link Tab} to render offscreen.
     * @param width The desired viewport width in pixels, or {@code <= 0} for display default.
     * @param height The desired viewport height in pixels, or {@code <= 0} for display default.
     * @param caller The feature acquiring the hold, used for UMA attribution.
     * @param onClosed Optional callback invoked once when {@link #close()} runs (on explicit close,
     *     tab close, or tab destroy), not when {@link OffscreenRenderingManager} revokes the
     *     underlying hold while the tab stays open.
     * @return A new {@link TabOffscreenRenderingHold}, or {@code null} if {@code tab} is closing or
     *     destroyed, has no live {@link WebContents}, or acquiring the underlying hold failed.
     */
    public static @Nullable TabOffscreenRenderingHold acquire(
            Tab tab,
            int width,
            int height,
            @OffscreenRenderingCaller int caller,
            @Nullable Runnable onClosed) {
        ThreadUtils.assertOnUiThread();
        if (tab.isDestroyed() || tab.isClosing()) {
            return null;
        }
        WebContents webContents = tab.getWebContents();
        if (webContents == null || webContents.isDestroyed()) {
            return null;
        }
        OffscreenRenderingManager.Hold hold =
                OffscreenRenderingManager.getInstance().acquire(webContents, width, height, caller);
        if (hold == null) {
            return null;
        }
        if (tab.isDestroyed() || tab.isClosing()) {
            hold.close();
            return null;
        }
        return new TabOffscreenRenderingHold(tab, hold, onClosed);
    }

    private TabOffscreenRenderingHold(
            Tab tab, OffscreenRenderingManager.Hold hold, @Nullable Runnable onClosed) {
        mTab = tab;
        mHold = hold;
        mOnClosed = onClosed;
        mObserver =
                new TabObserver() {
                    @Override
                    public void onClosingStateChanged(Tab observedTab, boolean closing) {
                        if (closing) {
                            close();
                        }
                    }

                    @Override
                    public void onDestroyed(Tab observedTab) {
                        close();
                    }
                };
        tab.addObserver(mObserver);
    }

    /** Returns true while this hold has not been closed and the underlying hold is still active. */
    public boolean isActive() {
        ThreadUtils.assertOnUiThread();
        return mHold != null && mHold.isActive();
    }

    /** Removes the tab observer, closes the underlying hold, and invokes {@code onClosed} once. */
    @Override
    public void close() {
        ThreadUtils.assertOnUiThread();
        Tab tab = mTab;
        OffscreenRenderingManager.Hold hold = mHold;
        TabObserver observer = mObserver;
        Runnable onClosed = mOnClosed;
        mTab = null;
        mHold = null;
        mObserver = null;
        mOnClosed = null;

        if (tab != null && observer != null) {
            tab.removeObserver(observer);
        }
        if (hold != null) {
            hold.close();
        }
        if (onClosed != null) {
            onClosed.run();
        }
    }
}
