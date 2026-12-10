// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.renderer_host;

import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.content_public.browser.LoadUrlParams;

import java.util.function.LongSupplier;

/** Provides a way to attach chrome-specific navigation ui data from java. */
@NullMarked
public class ChromeNavigationUiData implements LongSupplier {
    private @Nullable Long mBookmarkId;
    private @Nullable Long mTwaLaunchToken;
    private boolean mForceNoHttpsUpgrade;
    private @Nullable @ChromeNavigationInitiator Integer mNavigationInitiator;

    private ChromeNavigationUiData() {}

    /**
     * Safely extracts or initializes the ChromeNavigationUiData payload attached to LoadUrlParams.
     */
    public static ChromeNavigationUiData getOrCreate(LoadUrlParams params) {
        LongSupplier existing = params.getNavigationUIDataSupplier();
        if (existing instanceof ChromeNavigationUiData chromeNavData) {
            return chromeNavData;
        }
        assert existing == null
                : "LoadUrlParams already has a different NavigationUIData supplier set!";
        var newData = new ChromeNavigationUiData();
        params.setNavigationUIDataSupplier(newData);
        return newData;
    }

    /** Set the bookmark id on this navigation. */
    public ChromeNavigationUiData setBookmarkId(long bookmarkId) {
        mBookmarkId = bookmarkId;
        return this;
    }

    /** Set the TWA launch token on this navigation. */
    public ChromeNavigationUiData setTwaLaunchToken(long twaLaunchToken) {
        mTwaLaunchToken = twaLaunchToken;
        return this;
    }

    /**
     * Set whether HTTPS upgrades should be skipped on this navigation in non-strict modes (e.g.
     * explicit http://).
     */
    public ChromeNavigationUiData setForceNoHttpsUpgrade(boolean forceNoHttpsUpgrade) {
        mForceNoHttpsUpgrade = forceNoHttpsUpgrade;
        return this;
    }

    public boolean getForceNoHttpsUpgradeForTesting() {
        return mForceNoHttpsUpgrade;
    }

    /** Set the navigation initiator on this navigation. May only be called once. */
    public ChromeNavigationUiData setNavigationInitiator(
            @ChromeNavigationInitiator int navigationInitiator) {
        assert mNavigationInitiator == null : "Navigation initiator is already set.";
        mNavigationInitiator = navigationInitiator;
        return this;
    }

    /** Returns the navigation initiator on this navigation, if set. */
    public @Nullable @ChromeNavigationInitiator Integer getNavigationInitiatorForTesting() {
        return mNavigationInitiator;
    }

    @Override
    public long getAsLong() {
        return ChromeNavigationUiDataJni.get()
                .create(mBookmarkId, mTwaLaunchToken, mForceNoHttpsUpgrade, mNavigationInitiator);
    }

    @NativeMethods
    interface Natives {
        long create(
                @JniType("std::optional<int64_t>") @Nullable Long bookmarkId,
                @JniType("std::optional<int64_t>") @Nullable Long twaLaunchToken,
                boolean forceNoHttpsUpgrade,
                @JniType("std::optional<int32_t>") @Nullable @ChromeNavigationInitiator
                        Integer navigationInitiator);
    }
}
