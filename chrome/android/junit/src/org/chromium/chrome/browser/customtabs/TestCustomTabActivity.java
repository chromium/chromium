// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.customtabs.features.WebappInsetsConsumer;

/**
 * Lightweight {@link CustomTabActivity} subclass for Robolectric tests that need to configure
 * getters without running full activity/native initialization.
 *
 * <p>Instantiate via {@code Robolectric.buildActivity(TestCustomTabActivity.class).get()}.
 */
@NullMarked
public class TestCustomTabActivity extends CustomTabActivity {
    private @Nullable BrowserServicesIntentDataProvider mIntentDataProvider;
    private @Nullable WebappInsetsConsumer mWebappInsetsConsumer;
    private boolean mIsInAppMode;
    private boolean mIsInTwaMode;
    private int mFinishAndRemoveTaskCount;

    public void setIntentDataProvider(
            @Nullable BrowserServicesIntentDataProvider intentDataProvider) {
        mIntentDataProvider = intentDataProvider;
    }

    public void setWebappInsetsConsumer(@Nullable WebappInsetsConsumer webappInsetsConsumer) {
        mWebappInsetsConsumer = webappInsetsConsumer;
    }

    public void setIsInAppMode(boolean isInAppMode) {
        mIsInAppMode = isInAppMode;
    }

    public void setIsInTwaMode(boolean isInTwaMode) {
        mIsInTwaMode = isInTwaMode;
    }

    public int getFinishAndRemoveTaskCount() {
        return mFinishAndRemoveTaskCount;
    }

    @Override
    public @Nullable BrowserServicesIntentDataProvider getIntentDataProvider() {
        return mIntentDataProvider;
    }

    @Override
    public @Nullable WebappInsetsConsumer getWebappInsetsConsumer() {
        return mWebappInsetsConsumer;
    }

    @Override
    public boolean isInAppMode() {
        return mIsInAppMode;
    }

    @Override
    public boolean isInTwaMode() {
        return mIsInTwaMode;
    }

    @Override
    public void finishAndRemoveTask() {
        mFinishAndRemoveTaskCount++;
        super.finishAndRemoveTask();
    }
}
