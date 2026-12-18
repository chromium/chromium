// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.os.Build;
import android.view.ContextThemeWrapper;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.DeviceInfo;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.TimeUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationTestHelper;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.R;
import org.chromium.chrome.browser.ntp_customization.policy.NtpCustomizationPolicyManager;
import org.chromium.chrome.browser.ntp_customization.theme.NtpCustomizationPromoManager.SnackBarState;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.url_constants.UrlOverrideUtils;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgeStateProvider;
import org.chromium.url.JUnitTestGURLs;

import java.time.Duration;

/** Unit tests for {@link NtpCustomizationPromoManager} */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = Build.VERSION_CODES.R)
@DisableFeatures(ChromeFeatureList.USE_WEB_UI_NTP_ANDROID)
public class NtpCustomizationPromoManagerUnitTest {
    private static final int NTP_OPENED_COUNT_FOR_BOTTOM_SHEET = 2;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Tab mTab;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private Profile mProfile;
    private final PrefService mPrefService = PrefService.createForTesting();
    private Context mContext;

    private EdgeToEdgeStateProvider mEdgeToEdgeStateProvider;
    private NtpCustomizationPromoManager mManager;

    @Before
    public void setUp() {
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mTab.getProfile()).thenReturn(mProfile);
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        NtpCustomizationPolicyManager policyManager = mock(NtpCustomizationPolicyManager.class);
        NtpCustomizationPolicyManager.setInstanceForTesting(policyManager);
        when(policyManager.isNtpCustomBackgroundEnabled()).thenReturn(true);
        when(policyManager.getPolicyThemeColor()).thenReturn(null);
        NtpCustomizationPromoManager.setEnableForTesting(true);
        mManager = NtpCustomizationPromoManager.getForProfile(mProfile);

        mEdgeToEdgeStateProvider = NtpCustomizationTestHelper.setupEdgeToEdge(mWindowAndroid);
    }

    @After
    public void tearDown() {
        NtpCustomizationPromoManager.resetForTesting();
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        mEdgeToEdgeStateProvider.detach();
    }

    @Test
    public void testGetForProfile_perProfileState() {
        Profile otherProfile = mock(Profile.class);
        when(otherProfile.getOriginalProfile()).thenReturn(otherProfile);
        Profile otrProfile = mock(Profile.class);
        when(otrProfile.isOffTheRecord()).thenReturn(true);
        when(otrProfile.getOriginalProfile()).thenReturn(mProfile);

        NtpCustomizationPromoManager otherManager =
                NtpCustomizationPromoManager.getForProfile(otherProfile);
        assertNotSame(mManager, otherManager);
        // Off-the-record profiles share their original profile's instance.
        assertSame(mManager, NtpCustomizationPromoManager.getForProfile(otrProfile));

        mManager.maybeUpdateShowThemeTipSnackbarState(SnackBarState.PROMO_OPEN, /* taskId= */ 1);
        assertEquals(SnackBarState.PROMO_OPEN, mManager.getStateForTesting());
        assertEquals(SnackBarState.NOT_SET, otherManager.getStateForTesting());
    }

    @Test
    public void testCanTriggerCustomizationBottomSheet() {
        mFakeTimeTestRule.advanceMillis(Duration.ofDays(10).toMillis());
        assertTrue(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ false));

        NtpCustomizationConfigManager configManager = mock(NtpCustomizationConfigManager.class);
        NtpCustomizationConfigManager.setInstanceForTesting(configManager);
        when(configManager.getBackgroundType()).thenReturn(NtpBackgroundType.CHROME_COLOR);
        mManager.setNtpOpenedCountForTesting(NTP_OPENED_COUNT_FOR_BOTTOM_SHEET);

        // Case 1: Background type is not DEFAULT.
        assertFalse(
                mManager.canTriggerCustomizationBottomSheet(mWindowAndroid, /* isLff= */ false));

        // Case 2: Background type is DEFAULT, but only one NTP has been opened.
        when(configManager.getBackgroundType()).thenReturn(NtpBackgroundType.DEFAULT);
        mManager.setNtpOpenedCountForTesting(1);
        assertFalse(
                mManager.canTriggerCustomizationBottomSheet(mWindowAndroid, /* isLff= */ false));

        // Case 3: Background type is DEFAULT, two NTPs have been opened, and not shown before.
        mManager.setNtpOpenedCountForTesting(NTP_OPENED_COUNT_FOR_BOTTOM_SHEET);
        assertTrue(mManager.canTriggerCustomizationBottomSheet(mWindowAndroid, /* isLff= */ false));

        // Case 4: Background type is DEFAULT, two NTPs have been opened, but already shown.
        NtpCustomizationUtils.setThemeTipBottomSheetShownTimestamp(mProfile, 100);
        assertFalse(
                mManager.canTriggerCustomizationBottomSheet(mWindowAndroid, /* isLff= */ false));

        NtpCustomizationUtils.resetThemeTipBottomSheetShownTimestampForTesting(mProfile);

        // Case 5: Within cool down period (last applied 6 days ago).
        long sixDaysAgo = TimeUtils.currentTimeMillis() - Duration.ofDays(6).toMillis();
        NtpCustomizationUtils.setLastApplyThemeTimestampToSharedPreference(sixDaysAgo);
        assertFalse(
                mManager.canTriggerCustomizationBottomSheet(mWindowAndroid, /* isLff= */ false));

        // Case 6: Outside cool down period (last applied 8 days ago).
        long eightDaysAgo = TimeUtils.currentTimeMillis() - Duration.ofDays(8).toMillis();
        NtpCustomizationUtils.setLastApplyThemeTimestampToSharedPreference(eightDaysAgo);

        assertEquals(
                eightDaysAgo,
                NtpCustomizationUtils.getLastApplyThemeTimestampFromSharedPreference());
        assertTrue(mManager.canTriggerCustomizationBottomSheet(mWindowAndroid, /* isLff= */ false));

        // Reset for other tests.
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_DEBUG
                    + ":force_show_tip_bottom_sheet/true")
    public void testCanTriggerCustomizationBottomSheet_forceShow() {
        NtpCustomizationConfigManager configManager = mock(NtpCustomizationConfigManager.class);
        NtpCustomizationConfigManager.setInstanceForTesting(configManager);
        when(configManager.getBackgroundType()).thenReturn(NtpBackgroundType.DEFAULT);

        // The bottom sheet is forced even though no NTP has been opened before and it has already
        // been shown.
        NtpCustomizationUtils.setThemeTipBottomSheetShownTimestamp(mProfile, 100);
        assertTrue(mManager.canTriggerCustomizationBottomSheet(mWindowAndroid, /* isLff= */ false));
    }

    @Test
    public void testIncrementNtpOpenedCount() {
        NtpCustomizationConfigManager configManager = mock(NtpCustomizationConfigManager.class);
        NtpCustomizationConfigManager.setInstanceForTesting(configManager);
        when(configManager.getBackgroundType()).thenReturn(NtpBackgroundType.DEFAULT);
        Profile otherProfile = mock(Profile.class);
        when(otherProfile.getOriginalProfile()).thenReturn(otherProfile);

        // The bottom sheet isn't triggered on the first NTP.
        mManager.incrementNtpOpenedCount();
        assertFalse(
                mManager.canTriggerCustomizationBottomSheet(mWindowAndroid, /* isLff= */ false));

        // NTPs opened in another profile don't count towards this profile.
        NtpCustomizationPromoManager otherManager =
                NtpCustomizationPromoManager.getForProfile(otherProfile);
        otherManager.incrementNtpOpenedCount();
        otherManager.incrementNtpOpenedCount();
        assertFalse(
                mManager.canTriggerCustomizationBottomSheet(mWindowAndroid, /* isLff= */ false));

        mManager.incrementNtpOpenedCount();
        assertTrue(mManager.canTriggerCustomizationBottomSheet(mWindowAndroid, /* isLff= */ false));
    }

    @Test
    public void testCanShowCustomizationIph() {
        when(mTab.isIncognitoBranded()).thenReturn(false);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);

        // Case 1: Bottom sheet not shown yet -> should not show IPH.
        assertFalse(mManager.canShowCustomizationIph(mTab, mWindowAndroid, /* isLff= */ false));

        // Case 2: Bottom sheet shown, but within cool down period (e.g., 6 days ago).
        long sixDaysAgo = TimeUtils.currentTimeMillis() - Duration.ofDays(6).toMillis();
        NtpCustomizationUtils.setThemeTipBottomSheetShownTimestamp(mProfile, sixDaysAgo);
        assertFalse(mManager.canShowCustomizationIph(mTab, mWindowAndroid, /* isLff= */ false));

        // Case 3: Bottom sheet shown outside cool down period and all other conditions met.
        setThemeTipBottomSheetShownOutsideCoolDown();
        assertTrue(mManager.canShowCustomizationIph(mTab, mWindowAndroid, /* isLff= */ false));

        // Case 4: Incognito.
        when(mTab.isIncognitoBranded()).thenReturn(true);
        assertFalse(mManager.canShowCustomizationIph(mTab, mWindowAndroid, /* isLff= */ false));

        when(mTab.isIncognitoBranded()).thenReturn(false);

        // Case 5: Not NTP.
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.URL_1);
        assertFalse(mManager.canShowCustomizationIph(mTab, mWindowAndroid, /* isLff= */ false));

        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);

        // Case 6: Background type is not DEFAULT.
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.IMAGE_FROM_DISK);
        assertFalse(mManager.canShowCustomizationIph(mTab, mWindowAndroid, /* isLff= */ false));
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(NtpBackgroundType.DEFAULT);

        // Case 7: Customization not enabled (e.g. EdgeToEdge disabled).
        mEdgeToEdgeStateProvider.releaseSetDecorFitsSystemWindowToken(0);
        assertFalse(mManager.canShowCustomizationIph(mTab, mWindowAndroid, /* isLff= */ false));
    }

    @Test
    public void testMaybeUpdateShowThemeTipSnackbarState_transitions() {
        int taskId = 123;

        // Initial state
        assertEquals(SnackBarState.NOT_SET, mManager.getStateForTesting());

        // NOT_SET -> PROMO_OPEN
        mManager.maybeUpdateShowThemeTipSnackbarState(SnackBarState.PROMO_OPEN, taskId);
        assertEquals(SnackBarState.PROMO_OPEN, mManager.getStateForTesting());

        // PROMO_OPEN -> PENDING_ON_RECREATE
        mManager.maybeUpdateShowThemeTipSnackbarState(SnackBarState.PENDING_ON_RECREATE, taskId);
        assertEquals(SnackBarState.PENDING_ON_RECREATE, mManager.getStateForTesting());
        assertEquals(taskId, mManager.getTaskIdForRecreateForTesting());
    }

    @Test
    public void testMaybeUpdateShowThemeTipSnackbarState_shownNoForceShow() {
        int taskId = 123;
        mManager.setStateForTesting(SnackBarState.SHOWN);

        // Try to transition to PROMO_OPEN when SHOWN and forceShow is false
        ChromeFeatureList.sNewTabPageCustomizationThemeDebugForceShowTipBottomSheet.setForTesting(
                false);
        mManager.maybeUpdateShowThemeTipSnackbarState(SnackBarState.PROMO_OPEN, taskId);
        assertEquals(SnackBarState.SHOWN, mManager.getStateForTesting());
    }

    @Test
    public void testMaybeUpdateShowThemeTipSnackbarState_shownWithForceShow() {
        int taskId = 123;
        mManager.setStateForTesting(SnackBarState.SHOWN);

        // Try to transition to PROMO_OPEN when SHOWN and forceShow is true
        ChromeFeatureList.sNewTabPageCustomizationThemeDebugForceShowTipBottomSheet.setForTesting(
                true);
        mManager.maybeUpdateShowThemeTipSnackbarState(SnackBarState.PROMO_OPEN, taskId);
        assertEquals(SnackBarState.PROMO_OPEN, mManager.getStateForTesting());

        ChromeFeatureList.sNewTabPageCustomizationThemeDebugForceShowTipBottomSheet.setForTesting(
                false);
    }

    @Test
    public void testMaybeUpdateShowThemeTipSnackbarState_promoOpenFailsIfNotNotSet() {
        int taskId = 123;
        mManager.setStateForTesting(SnackBarState.PENDING_ON_RECREATE);

        // Try to transition to PROMO_OPEN when state is PENDING_ON_RECREATE and forceShow is false
        ChromeFeatureList.sNewTabPageCustomizationThemeDebugForceShowTipBottomSheet.setForTesting(
                false);
        mManager.maybeUpdateShowThemeTipSnackbarState(SnackBarState.PROMO_OPEN, taskId);
        assertEquals(SnackBarState.PENDING_ON_RECREATE, mManager.getStateForTesting());
    }

    @Test
    public void testMaybeUpdateShowThemeTipSnackbarState_pendingOnRecreateFailsIfNotPromoOpen() {
        int taskId = 123;
        mManager.setStateForTesting(SnackBarState.NOT_SET);

        // Try to transition to PENDING_ON_RECREATE when state is NOT_SET
        mManager.maybeUpdateShowThemeTipSnackbarState(SnackBarState.PENDING_ON_RECREATE, taskId);
        assertEquals(SnackBarState.NOT_SET, mManager.getStateForTesting());
    }

    @Test
    public void testMaybeShowHomepageCustomizationSnackbarOnRecreate_success() {
        int taskId = 123;
        mManager.setStateForTesting(SnackBarState.PENDING_ON_RECREATE);
        mManager.setTaskIdForRecreateForTesting(taskId);

        clearInvocations(mSnackbarManager);
        mManager.maybeShowHomepageCustomizationSnackbarOnRecreate(
                mContext, mSnackbarManager, taskId);

        verify(mSnackbarManager).showSnackbar(any(Snackbar.class));
        assertEquals(SnackBarState.SHOWN, mManager.getStateForTesting());
        assertTrue(NtpCustomizationUtils.isThemeSnackbarShown(mProfile));
    }

    @Test
    public void testMaybeShowHomepageCustomizationSnackbarOnRecreate_wrongTaskId() {
        int taskId = 123;
        int wrongTaskId = 456;
        mManager.setStateForTesting(SnackBarState.PENDING_ON_RECREATE);
        mManager.setTaskIdForRecreateForTesting(taskId);

        mManager.maybeShowHomepageCustomizationSnackbarOnRecreate(
                mContext, mSnackbarManager, wrongTaskId);

        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
        assertEquals(SnackBarState.PENDING_ON_RECREATE, mManager.getStateForTesting());
    }

    @Test
    public void testMaybeShowHomepageCustomizationSnackbarOnRecreate_wrongState() {
        int taskId = 123;
        mManager.setStateForTesting(SnackBarState.PROMO_OPEN);

        mManager.maybeShowHomepageCustomizationSnackbarOnRecreate(
                mContext, mSnackbarManager, taskId);

        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
        assertEquals(SnackBarState.PROMO_OPEN, mManager.getStateForTesting());
    }

    @Test
    public void testMaybeShowHomepageCustomizationSnackbarOnDismiss_success() {
        mManager.setStateForTesting(SnackBarState.PROMO_OPEN);

        mManager.maybeShowHomepageCustomizationSnackbarOnDismiss(mContext, mSnackbarManager);

        verify(mSnackbarManager).showSnackbar(any(Snackbar.class));
        assertEquals(SnackBarState.SHOWN, mManager.getStateForTesting());
        assertTrue(NtpCustomizationUtils.isThemeSnackbarShown(mProfile));
    }

    @Test
    public void testMaybeShowHomepageCustomizationSnackbarOnDismiss_wrongState() {
        mManager.setStateForTesting(SnackBarState.NOT_SET);

        mManager.maybeShowHomepageCustomizationSnackbarOnDismiss(mContext, mSnackbarManager);

        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
        assertEquals(SnackBarState.NOT_SET, mManager.getStateForTesting());
    }

    @Test
    public void testMaybeUpdateShowThemeTipSnackbarState_alreadyShownInPrefs() {
        int taskId = 123;

        // Set preference to true (already shown)
        NtpCustomizationUtils.setThemeSnackbarShown(mProfile, true);

        // Try to transition to PROMO_OPEN
        mManager.maybeUpdateShowThemeTipSnackbarState(SnackBarState.PROMO_OPEN, taskId);

        // State should remain NOT_SET because it was already shown
        assertEquals(SnackBarState.NOT_SET, mManager.getStateForTesting());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.USE_WEB_UI_NTP_ANDROID})
    public void testNtpThemeDisabled_whenWebUiNtpOverrideEnabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        assertTrue(UrlOverrideUtils.isWebUiNtpOverrideEnabled());
        assertFalse(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ false));
        assertFalse(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ true));

        // isNtpThemeEditableByUser returning false disables the clank theme entry points:
        // 1. Hides the theme tip bottom sheet.
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(NtpBackgroundType.DEFAULT);
        NtpCustomizationConfigManager configManager = mock(NtpCustomizationConfigManager.class);
        NtpCustomizationConfigManager.setInstanceForTesting(configManager);
        when(configManager.getBackgroundType()).thenReturn(NtpBackgroundType.DEFAULT);
        mManager.setNtpOpenedCountForTesting(NTP_OPENED_COUNT_FOR_BOTTOM_SHEET);
        assertFalse(mManager.canTriggerCustomizationBottomSheet(mWindowAndroid, /* isLff= */ true));

        // 2. Hides the NTP theme IPH.
        when(mTab.isIncognitoBranded()).thenReturn(false);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        assertFalse(mManager.canShowCustomizationIph(mTab, mWindowAndroid, /* isLff= */ true));

        // 3. Hides the NTP theme magic stack.
        assertFalse(
                NtpCustomizationPromoManager.canTriggerCustomizationPromo(
                        mWindowAndroid, /* isLff= */ true));

        NtpCustomizationConfigManager.setInstanceForTesting(null);
    }

    @Test
    @Features.DisableFeatures(ChromeFeatureList.USE_WEB_UI_NTP_ANDROID)
    public void testNtpThemeEnabled_whenWebUiNtpOverrideDisabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        assertFalse(UrlOverrideUtils.isWebUiNtpOverrideEnabled());
        assertTrue(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ false));
        assertTrue(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ true));

        // Verifies that when isNtpThemeEditableByUser returns true and all other conditions
        // are satisfied, canTriggerCustomizationBottomSheet returns true
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(NtpBackgroundType.DEFAULT);
        NtpCustomizationConfigManager configManager = mock(NtpCustomizationConfigManager.class);
        NtpCustomizationConfigManager.setInstanceForTesting(configManager);
        when(configManager.getBackgroundType()).thenReturn(NtpBackgroundType.DEFAULT);
        mManager.setNtpOpenedCountForTesting(NTP_OPENED_COUNT_FOR_BOTTOM_SHEET);
        assertTrue(mManager.canTriggerCustomizationBottomSheet(mWindowAndroid, /* isLff= */ true));

        // Verifies that when isNtpThemeEditableByUser returns true and all other conditions
        // are satisfied, canShowCustomizationIph returns true
        setThemeTipBottomSheetShownOutsideCoolDown();
        when(mTab.isIncognitoBranded()).thenReturn(false);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        assertTrue(mManager.canShowCustomizationIph(mTab, mWindowAndroid, /* isLff= */ true));

        assertTrue(
                NtpCustomizationPromoManager.canTriggerCustomizationPromo(
                        mWindowAndroid, /* isLff= */ true));
    }

    @Test
    @CommandLineFlags.Add(ChromeSwitches.DISABLE_NTP_THEME_PROMO_BOTTOM_SHEET_FOR_TESTING)
    public void testCanTriggerCustomizationBottomSheet_disableNtpThemePromoSwitchEnabled() {
        testCanTriggerCustomizationBottomSheet_disableNtpThemePromoSwitchImpl(
                /* expectedCanTrigger= */ false);
    }

    @Test
    public void testCanTriggerCustomizationBottomSheet_disableNtpThemePromoSwitchDisabled() {
        testCanTriggerCustomizationBottomSheet_disableNtpThemePromoSwitchImpl(
                /* expectedCanTrigger= */ true);
    }

    @Test
    @CommandLineFlags.Add(ChromeSwitches.NO_FIRST_RUN)
    public void testCanTriggerCustomizationBottomSheet_noFirstRunSwitchEnabled() {
        testCanTriggerCustomizationBottomSheet_disableNtpThemePromoSwitchImpl(
                /* expectedCanTrigger= */ false);
    }

    private void testCanTriggerCustomizationBottomSheet_disableNtpThemePromoSwitchImpl(
            boolean expectedCanTrigger) {
        mFakeTimeTestRule.advanceMillis(Duration.ofDays(10).toMillis());
        NtpCustomizationConfigManager configManager = mock(NtpCustomizationConfigManager.class);
        NtpCustomizationConfigManager.setInstanceForTesting(configManager);
        when(configManager.getBackgroundType()).thenReturn(NtpBackgroundType.DEFAULT);
        mManager.setNtpOpenedCountForTesting(NTP_OPENED_COUNT_FOR_BOTTOM_SHEET);

        assertEquals(
                expectedCanTrigger,
                mManager.canTriggerCustomizationBottomSheet(mWindowAndroid, /* isLff= */ false));

        NtpCustomizationConfigManager.setInstanceForTesting(null);
    }

    private void setThemeTipBottomSheetShownOutsideCoolDown() {
        NtpCustomizationUtils.setThemeTipBottomSheetShownTimestamp(
                mProfile, TimeUtils.currentTimeMillis() - Duration.ofDays(8).toMillis());
    }
}
