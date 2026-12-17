// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import android.content.Intent;

import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.ui.base.ActivityWindowAndroid;

import java.util.ArrayList;
import java.util.List;

/**
 * Lightweight {@link ChromeTabbedActivity} subclass for Robolectric tests that need to configure
 * getters or record {@link #onNewIntent} without running full activity/native initialization.
 *
 * <p>Instantiate via {@code Robolectric.buildActivity(TestChromeTabbedActivity.class).get()}.
 */
@NullMarked
public class TestChromeTabbedActivity extends ChromeTabbedActivity {
    private final List<Intent> mNewIntents = new ArrayList<>();

    private int mTaskId;
    private int mTaskIdCallCount;
    private int mWindowId;
    private boolean mIsIncognitoWindow;
    private @SupportedProfileType int mSupportedProfileType = SupportedProfileType.UNSET;
    private @Nullable TabModelSelector mTabModelSelector;
    private @Nullable Boolean mTabModelsInitialized;
    private @Nullable ActivityWindowAndroid mWindowAndroid;
    private @Nullable OneshotSupplier<ProfileProvider> mProfileProviderSupplier;

    public void setTaskId(int taskId) {
        mTaskId = taskId;
    }

    public int getTaskIdCallCount() {
        return mTaskIdCallCount;
    }

    public void resetTaskIdCallCount() {
        mTaskIdCallCount = 0;
    }

    public void setWindowId(int windowId) {
        mWindowId = windowId;
    }

    public void setIsIncognitoWindow(boolean isIncognitoWindow) {
        mIsIncognitoWindow = isIncognitoWindow;
    }

    public void setSupportedProfileType(@SupportedProfileType int supportedProfileType) {
        mSupportedProfileType = supportedProfileType;
    }

    public void setTabModelSelector(@Nullable TabModelSelector tabModelSelector) {
        mTabModelSelector = tabModelSelector;
    }

    /** Overrides {@link #areTabModelsInitialized()}; {@code null} defers to the real value. */
    public void setTabModelsInitialized(@Nullable Boolean tabModelsInitialized) {
        mTabModelsInitialized = tabModelsInitialized;
    }

    public void setWindowAndroid(@Nullable ActivityWindowAndroid windowAndroid) {
        mWindowAndroid = windowAndroid;
    }

    public void setProfileProviderSupplier(
            @Nullable OneshotSupplier<ProfileProvider> profileProviderSupplier) {
        mProfileProviderSupplier = profileProviderSupplier;
    }

    public List<Intent> getNewIntents() {
        return mNewIntents;
    }

    public @Nullable Intent getLastNewIntent() {
        return mNewIntents.isEmpty() ? null : mNewIntents.get(mNewIntents.size() - 1);
    }

    @Override
    public int getTaskId() {
        mTaskIdCallCount++;
        return mTaskId;
    }

    @Override
    public int getWindowId() {
        return mWindowId;
    }

    @Override
    public boolean isIncognitoWindow() {
        return mIsIncognitoWindow || mSupportedProfileType == SupportedProfileType.OFF_THE_RECORD;
    }

    @Override
    public @SupportedProfileType int getSupportedProfileType() {
        return mSupportedProfileType;
    }

    @Override
    public boolean areTabModelsInitialized() {
        return mTabModelsInitialized != null
                ? mTabModelsInitialized
                : super.areTabModelsInitialized();
    }

    @Override
    public TabModelSelector getTabModelSelector() {
        return mTabModelSelector != null ? mTabModelSelector : super.getTabModelSelector();
    }

    @Override
    public @Nullable ActivityWindowAndroid getWindowAndroid() {
        return mWindowAndroid;
    }

    @Override
    public OneshotSupplier<ProfileProvider> getProfileProviderSupplier() {
        return mProfileProviderSupplier != null
                ? mProfileProviderSupplier
                : super.getProfileProviderSupplier();
    }

    @Override
    @SuppressWarnings("MissingSuperCall")
    public void onNewIntent(Intent newIntent, Intent oldIntent) {
        mNewIntents.add(newIntent);
    }
}
