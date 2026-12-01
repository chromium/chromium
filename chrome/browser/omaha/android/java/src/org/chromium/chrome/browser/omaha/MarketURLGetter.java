// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omaha;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * Grabs the URL that points to the Android Market page for Chrome.
 * This incurs I/O, so don't use it from the main thread.
 */
@NullMarked
public class MarketURLGetter {

    private static final class LazyHolder {
        private static final MarketURLGetter INSTANCE = new MarketURLGetter();
    }

    static String getMarketUrl() {
        assert !ThreadUtils.runningOnUiThread();
        MarketURLGetter instance =
                sInstanceForTests == null ? LazyHolder.INSTANCE : sInstanceForTests;
        return instance.getMarketUrlInternal();
    }

    static void setInstanceForTests(MarketURLGetter getter) {
        sInstanceForTests = getter;
        ResettersForTesting.register(() -> sInstanceForTests = null);
    }

    private static @Nullable MarketURLGetter sInstanceForTests;

    protected MarketURLGetter() {}

    /** Returns the Play Store URL that points to Chrome. */
    protected String getMarketUrlInternal() {
        assert !ThreadUtils.runningOnUiThread();
        SharedPreferencesManager prefs = OmahaPrefUtils.getSharedPreferences();
        return prefs.readString(OmahaPrefUtils.PREF_MARKET_URL, "");
    }
}
