// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.features.partialcustomtab;

import static org.chromium.build.NullUtil.assertNonNull;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.customtabs.content.TabObserverRegistrar;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.content_public.browser.ImeAdapter;
import org.chromium.content_public.browser.WebContents;

/**
 * {@link TabObserverRegistrar.CustomTabTabObserver} monitoring {@link WebContents} updates to set
 * {@link PartialCustomTabInputMethodWrapper}. This lets the tab detect the event of soft keyboard
 * showing up.
 */
@NullMarked
public class PartialCustomTabTabObserver extends TabObserverRegistrar.CustomTabTabObserver {
    private final Callback<Runnable> mShowSoftInputCallback;
    private @Nullable PartialCustomTabInputMethodWrapper mImmWrapper;
    private @Nullable Tab mCurrentTab;

    /**
     * @param showSoftInputCallback Callback to invoke when {@link #onShowSoftInput}
     *        is triggered.
     */
    public PartialCustomTabTabObserver(Callback<Runnable> showSoftInputCallback) {
        mShowSoftInputCallback = showSoftInputCallback;
    }

    @Override
    public void onUrlUpdated(Tab tab) {
        if (mImmWrapper == null) {
            mImmWrapper =
                    new PartialCustomTabInputMethodWrapper(
                            tab.getContext(),
                            tab.getWindowAndroidChecked(),
                            mShowSoftInputCallback);
        }
        if (mCurrentTab != tab) {
            updateImmWrapper(tab);
            mCurrentTab = tab;
        }
    }

    // Suppress NullAway since |mImmWrapper| might be null, but it's unclear what to do in this case
    // and it wouldn't immediately crash.
    @SuppressWarnings("NullAway")
    private void updateImmWrapper(Tab tab) {
        WebContents webContents = tab.getWebContents();
        // WebContents can be null or already destroyed when this is invoked.
        if (webContents == null || webContents.isDestroyed()) return;

        ImeAdapter imeAdapter = assertNonNull(ImeAdapter.fromWebContents(webContents));

        // Gracefully handle a null adapter in non-debug builds.
        if (imeAdapter == null) return;

        imeAdapter.setInputMethodManagerWrapper(mImmWrapper);
    }
}
