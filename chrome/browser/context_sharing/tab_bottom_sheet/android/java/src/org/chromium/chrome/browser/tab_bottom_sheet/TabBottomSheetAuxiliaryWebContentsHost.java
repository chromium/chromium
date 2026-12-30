// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_bottom_sheet;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetUtils.isActivityFinishingOrDestroyed;

import android.content.Context;
import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.components.thinwebview.ThinWebView;
import org.chromium.components.thinwebview.ThinWebViewAttachParams;
import org.chromium.components.thinwebview.ThinWebViewConstraints;
import org.chromium.components.thinwebview.ThinWebViewFactory;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.selection.ActionModeCallbackHelper;
import org.chromium.content_public.browser.selection.SelectionPopupController;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.WindowAndroid;

/**
 * Default {@link AuxiliaryWebContentsHost} backed by a lazily created {@link ThinWebView}. Shares
 * {@link ViewAndroidDelegate} and {@link WindowAndroid.KeyboardShortcutsDelegate} setup with
 * {@link TabBottomSheetWebUi}.
 */
@NullMarked
class TabBottomSheetAuxiliaryWebContentsHost implements AuxiliaryWebContentsHost {
    private final Context mContext;
    private final WindowAndroid mWindowAndroid;
    private final @ColorInt int mBackgroundColor;
    private @Nullable ThinWebView mThinWebView;
    private @Nullable WebContents mWebContents;
    private @Nullable ContentView mContentView;
    private boolean mIsDestroyed;

    TabBottomSheetAuxiliaryWebContentsHost(
            Context context, WindowAndroid windowAndroid, @ColorInt int backgroundColor) {
        mContext = context;
        mWindowAndroid = windowAndroid;
        mBackgroundColor = backgroundColor;
    }

    @Override
    public void setWebContents(@Nullable WebContents webContents) {
        if (mIsDestroyed || mWebContents == webContents) {
            return;
        }
        releaseCurrentWebContents();
        mWebContents = webContents;
        if (mWebContents == null
                || mWebContents.isDestroyed()
                || isActivityFinishingOrDestroyed(mWindowAndroid)) {
            mWebContents = null;
            destroyThinWebView();
            return;
        }
        ContentView contentView = createContentView(mContext, mWebContents);
        mContentView = contentView;
        TabBottomSheetWebUi.attachViewAndroidDelegate(
                mWebContents, contentView, mWindowAndroid);
        if (mThinWebView == null) {
            ThinWebViewConstraints constraints = new ThinWebViewConstraints();
            constraints.backgroundColor = mBackgroundColor;
            mThinWebView =
                    ThinWebViewFactory.create(
                            mContext,
                            constraints,
                            assumeNonNull(mWindowAndroid.getIntentRequestTracker()),
                            /* enablePermissionRequests= */ false);
        }
        mThinWebView.attachWebContents(
                mWebContents,
                contentView,
                new ThinWebViewAttachParams.Builder()
                        .setSupportTheming(true)
                        .setEnableBrowserAutofill(false)
                        .build());
        disableActionModeSelectionMenu(mWebContents);
        TabBottomSheetWebUi.forwardKeyboardShortcutsDelegate(mContext, mWebContents);
    }

    @VisibleForTesting
    ContentView createContentView(Context context, WebContents webContents) {
        return ContentView.createContentView(context, webContents);
    }

    @VisibleForTesting
    void disableActionModeSelectionMenu(WebContents webContents) {
        SelectionPopupController.fromWebContents(webContents)
                .setActionModeCallback(ActionModeCallbackHelper.EMPTY_CALLBACK);
    }

    @Override
    public @Nullable View getView() {
        return mThinWebView != null ? mThinWebView.getView() : null;
    }

    @Override
    public @Nullable WebContents getWebContents() {
        return mWebContents;
    }

    @Override
    public void destroy() {
        mIsDestroyed = true;
        releaseCurrentWebContents();
        destroyThinWebView();
    }

    private void releaseCurrentWebContents() {
        TabBottomSheetWebUi.releaseWebContentsWindow(mWebContents, mContentView);
        mWebContents = null;
        mContentView = null;
    }

    private void destroyThinWebView() {
        if (mThinWebView != null) {
            mThinWebView.destroy();
            mThinWebView = null;
        }
    }
}
