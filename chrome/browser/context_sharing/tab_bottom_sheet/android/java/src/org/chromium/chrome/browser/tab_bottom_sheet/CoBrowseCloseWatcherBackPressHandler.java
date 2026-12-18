// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_bottom_sheet;

import org.chromium.base.Callback;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ui.side_panel.SidePanelContent;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;

/**
 * Routes Android back to an active CloseWatcher in the WebContents of one {@link CoBrowseViews}. It
 * only intercepts back while its container says the WebContents is active (shown in the bottom
 * sheet, or focused in the side panel), so it doesn't take back presses from other UI.
 */
@NullMarked
class CoBrowseCloseWatcherBackPressHandler
        implements SidePanelContent.BackPressDelegate, Destroyable {
    private final SettableNonNullObservableSupplier<Boolean> mBackPressChangedSupplier =
            ObservableSuppliers.createNonNull(false);
    private final NullableObservableSupplier<WebContents> mWebContentsSupplier;
    private final Callback<@Nullable WebContents> mOnWebContentsChanged =
            (unused) -> onBackPressStateChanged();

    private boolean mIsActive;
    private boolean mIsDestroyed;

    /**
     * @param webContentsSupplier Supplies the WebContents shown in the co-browse views.
     */
    CoBrowseCloseWatcherBackPressHandler(
            NullableObservableSupplier<WebContents> webContentsSupplier) {
        mWebContentsSupplier = webContentsSupplier;
        mWebContentsSupplier.addSyncObserver(mOnWebContentsChanged);
    }

    /** Sends back to the active CloseWatcher, and returns whether there was one. */
    @Override
    public boolean onBackPressed() {
        RenderFrameHost focusedFrame = getFocusedFrameIfCloseWatcherActive();
        if (focusedFrame == null) {
            // Resync the supplier in case the CloseWatcher went away without a status update.
            onBackPressStateChanged();
            return false;
        }
        focusedFrame.signalCloseWatcherIfActive();
        return true;
    }

    /** Returns whether back should go to an active CloseWatcher. */
    @Override
    public NonNullObservableSupplier<Boolean> getBackPressStateSupplier() {
        return mBackPressChangedSupplier;
    }

    @Override
    public void destroy() {
        mIsDestroyed = true;
        mIsActive = false;
        mWebContentsSupplier.removeObserver(mOnWebContentsChanged);
        mBackPressChangedSupplier.set(false);
    }

    /**
     * Sets whether the WebContents is active in its container: shown for the bottom sheet, or
     * focused for the side panel, where the tab next to it is also shown.
     */
    void setActive(boolean isActive) {
        mIsActive = isActive;
        onBackPressStateChanged();
    }

    /** Called when whether the WebContents intercepts close signals may have changed. */
    void didChangeCloseSignalInterceptStatus() {
        onBackPressStateChanged();
    }

    private void onBackPressStateChanged() {
        mBackPressChangedSupplier.set(getFocusedFrameIfCloseWatcherActive() != null);
    }

    private @Nullable RenderFrameHost getFocusedFrameIfCloseWatcherActive() {
        if (mIsDestroyed || !mIsActive) return null;
        WebContents webContents = mWebContentsSupplier.get();
        if (webContents == null || webContents.isDestroyed()) return null;
        // For a WebContents that hosts an inner WebContents (e.g. a <webview> guest), this returns
        // the focused frame of the inner WebContents if it has focus.
        // TODO(crbug.com/593217169): Focus moving between the outer and inner WebContents doesn't
        // notify the inner WebContents' content::CloseListenerManager, so this can be stale until
        // the next update.
        RenderFrameHost focusedFrame = webContents.getFocusedFrame();
        if (focusedFrame == null || !focusedFrame.isCloseWatcherActive()) return null;
        return focusedFrame;
    }
}
