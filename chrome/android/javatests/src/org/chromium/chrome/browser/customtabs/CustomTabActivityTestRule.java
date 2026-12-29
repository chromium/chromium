// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import android.content.Intent;

import androidx.annotation.NonNull;

import org.hamcrest.Matchers;
import org.junit.Assert;

import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.test.ChromeActivityTestRule;

/**
 * Custom ActivityTestRule for all instrumentation tests that require a {@link CustomTabActivity}.
 */
public class CustomTabActivityTestRule extends ChromeActivityTestRule<CustomTabActivity> {
    protected static final long LONG_TIMEOUT_MS = 10L * 1000;
    private static int sCustomTabId;

    public CustomTabActivityTestRule() {
        super(CustomTabActivity.class);
    }

    public static void putCustomTabIdInIntent(Intent intent) {
        boolean hasCustomTabId = intent.hasExtra(CustomTabsTestUtils.EXTRA_CUSTOM_TAB_ID);
        // Intent already has a custom tab id assigned to it and we should reuse the same activity.
        // Test relying on sending the same intent relies on using the same activity.
        if (hasCustomTabId) return;

        intent.putExtra(CustomTabsTestUtils.EXTRA_CUSTOM_TAB_ID, sCustomTabId++);
    }

    @Override
    public CustomTabActivity launchActivity(@NonNull Intent intent) {
        putCustomTabIdInIntent(intent);
        return super.launchActivity(intent);
    }

    /**
     * Start a {@link CustomTabActivity} with given {@link Intent}, and wait till a tab is
     * initialized and the first frame is drawn.
     */
    public void startCustomTabActivityWithIntent(Intent intent) {
        startCustomTabActivityWithIntentNotWaitingForFirstFrame(intent);
        waitForFirstFrame();
        waitForTouchInputReady();
    }

    /** Waits until {@link CustomTabActivity} is ready to deliver touch input. */
    public void waitForTouchInputReady() {
        CriteriaHelper.pollUiThread(
                () -> {
                    CustomTabActivity activity = getActivity();
                    Criteria.checkThat(activity, Matchers.notNullValue());
                    Criteria.checkThat(
                            "CustomTabActivity is still blocking touch input.",
                            activity.canDeliverTouchInput(),
                            Matchers.is(true));
                },
                LONG_TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    /**
     * Start a {@link CustomTabActivity} with given {@link Intent}, and wait till a tab is
     * initialized.
     */
    public void startCustomTabActivityWithIntentNotWaitingForFirstFrame(Intent intent) {
        startActivityCompletely(intent);
        final Tab tab = getActivityTab();
        Assert.assertTrue(TabTestUtils.isCustomTab(tab));
    }
}
