// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.customtabs.features.toolbar.CustomTabHistoryIphController;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.appmenu.AppMenuCoordinator;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler;

import java.util.function.Supplier;

/** Unit tests for {@link CustomTabAppMenuHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabAppMenuHelperUnitTest {
    private static final String PACKAGE_NAME = "org.foo.bar";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BrowserServicesIntentDataProvider mIntentDataProvider;
    @Mock private Supplier<Profile> mProfileSupplier;
    @Mock private AppMenuCoordinator mAppMenuCoordinator;
    @Mock private AppMenuHandler mAppMenuHandler;
    private Activity mActivity;
    private final ActivityTabProvider mActivityTabProvider = new ActivityTabProvider();

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        // Testing conditions other than version-specific/flag-controlled ones.
        CustomTabAppMenuHelper.setAppHistoryEnabledForTesting(true);
    }

    private CustomTabHistoryIphController maybeCreateHistoryIphController() {
        return CustomTabAppMenuHelper.maybeCreateHistoryIphController(
                mAppMenuCoordinator,
                mActivity,
                mActivityTabProvider,
                mProfileSupplier,
                mIntentDataProvider);
    }

    @Test
    public void createIph() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.FIRST_RUN_FLOW_COMPLETE, true);
        when(mAppMenuCoordinator.getAppMenuHandler()).thenReturn(mAppMenuHandler);
        assertNull(maybeCreateHistoryIphController());

        when(mIntentDataProvider.getClientPackageNameIdentitySharing()).thenReturn(PACKAGE_NAME);
        assertNotNull(maybeCreateHistoryIphController());
    }

    @Test
    public void showHistoryItem() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.FIRST_RUN_FLOW_COMPLETE, false);
        assertFalse(
                "CCT History menu not hidden! package-name: false first-run: false",
                CustomTabAppMenuHelper.showHistoryItem(false, CustomTabsUiType.DEFAULT));
        assertFalse(
                "CCT History menu not hidden! package-name: true first-run: false",
                CustomTabAppMenuHelper.showHistoryItem(true, CustomTabsUiType.DEFAULT));

        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.FIRST_RUN_FLOW_COMPLETE, true);
        assertTrue(
                "CCT History menu hidden! package-name: true first-run: true",
                CustomTabAppMenuHelper.showHistoryItem(true, CustomTabsUiType.DEFAULT));
        assertFalse(
                "AuthTab history menu not hidden! package-name: true first-run: true",
                CustomTabAppMenuHelper.showHistoryItem(true, CustomTabsUiType.AUTH_TAB));
        assertFalse(
                "TWA history menu not hidden! package-name: true first-run: true",
                CustomTabAppMenuHelper.showHistoryItem(
                        true, CustomTabsUiType.TRUSTED_WEB_ACTIVITY));
    }
}
