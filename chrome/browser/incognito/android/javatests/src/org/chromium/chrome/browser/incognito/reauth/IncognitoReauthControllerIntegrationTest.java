// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.incognito.reauth;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabLayout;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.List;

/** Integration tests for {@link IncognitoReauthControllerImpl}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
@Batch(Batch.PER_CLASS)
public class IncognitoReauthControllerIntegrationTest {
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private WebPageStation mInitialPage;
    private ChromeTabbedActivity mActivity;
    private Profile mRegularProfile;
    private IncognitoReauthControllerImpl mIncognitoReauthController;

    @BeforeClass
    public static void setUpClass() {
        IncognitoReauthManager.setIsIncognitoReauthFeatureAvailableForTesting(true);
    }

    @Before
    public void setUp() {
        IncognitoReauthSettingUtils.setIsDeviceScreenLockEnabledForTesting(true);
        mInitialPage = mActivityTestRule.startOnBlankPage();
        mActivity = mActivityTestRule.getActivity();
        mRegularProfile = mActivityTestRule.getProfile(/* incognito= */ false);
        mIncognitoReauthController =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                (IncognitoReauthControllerImpl)
                                        mActivity
                                                .getRootUiCoordinatorForTesting()
                                                .getIncognitoReauthControllerSupplier()
                                                .get());
        assertNotNull(mIncognitoReauthController);
    }

    @After
    public void tearDown() {
        // Cleanup: dismiss any showing re-auth screen, disable lock pref, and restore regular
        // model selection for batching.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mIncognitoReauthController != null
                            && mIncognitoReauthController.isReauthPageShowing()) {
                        mIncognitoReauthController
                                .getIncognitoReauthCallbackForTesting()
                                .onIncognitoReauthSuccess();
                    }
                    if (mRegularProfile != null) {
                        UserPrefs.get(mRegularProfile)
                                .setBoolean(Pref.INCOGNITO_REAUTHENTICATION_FOR_ANDROID, false);
                    }
                    if (mActivity != null) {
                        mActivity.getTabModelSelector().selectModel(/* incognito= */ false);
                    }
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SPLIT_VIEW)
    public void testSplitViewVisibility_IncognitoReauthHidesAndShowsBothPanes() {
        // Arrange: create a foreground Incognito Split View (incognitoTab0, incognitoTab1).
        TabModelSelector selector = mActivity.getTabModelSelector();
        TabModel incognitoModel = selector.getModel(/* incognito= */ true);
        IncognitoNewTabPageStation incognitoPage0 = mInitialPage.openNewIncognitoTabFast();
        Tab incognitoTab0 = incognitoPage0.getTab();
        IncognitoNewTabPageStation incognitoPage1 = incognitoPage0.openNewIncognitoTabFast();
        Tab incognitoTab1 = incognitoPage1.getTab();
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                incognitoModel.createSplit(
                                        List.of(incognitoTab0, incognitoTab1),
                                        new SplitTabVisualData(
                                                SplitTabLayout.SIDE_BY_SIDE,
                                                /* splitRatio= */ 0.5f)));
        assertNotNull(splitTabId);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        incognitoModel.setIndex(
                                incognitoModel.indexOf(incognitoTab0), TabSelectionType.FROM_USER));
        assertFalse(ThreadUtils.runOnUiThreadBlocking(incognitoTab0::isHidden));
        assertFalse(ThreadUtils.runOnUiThreadBlocking(incognitoTab1::isHidden));
        assertEquals(
                List.of(incognitoTab0, incognitoTab1),
                ThreadUtils.runOnUiThreadBlocking(
                        () -> selector.getForegroundTabsSupplier().get()));

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        UserPrefs.get(mRegularProfile)
                                .setBoolean(Pref.INCOGNITO_REAUTHENTICATION_FOR_ANDROID, true));

        // Act & Assert 1: triggering full-screen Incognito re-auth hides both panes.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mIncognitoReauthController.onTaskVisibilityChanged(
                            mActivity.getTaskId(), false);
                    mIncognitoReauthController.onStartWithNative();
                    assertTrue(mIncognitoReauthController.isReauthPageShowing());
                });
        assertTrue(ThreadUtils.runOnUiThreadBlocking(incognitoTab0::isHidden));
        assertTrue(ThreadUtils.runOnUiThreadBlocking(incognitoTab1::isHidden));

        // Act & Assert 2: completing Incognito re-auth shows both panes.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mIncognitoReauthController
                            .getIncognitoReauthCallbackForTesting()
                            .onIncognitoReauthSuccess();
                    assertFalse(mIncognitoReauthController.isReauthPageShowing());
                });
        assertFalse(ThreadUtils.runOnUiThreadBlocking(incognitoTab0::isHidden));
        assertFalse(ThreadUtils.runOnUiThreadBlocking(incognitoTab1::isHidden));
        assertEquals(
                List.of(incognitoTab0, incognitoTab1),
                ThreadUtils.runOnUiThreadBlocking(
                        () -> selector.getForegroundTabsSupplier().get()));
    }
}
