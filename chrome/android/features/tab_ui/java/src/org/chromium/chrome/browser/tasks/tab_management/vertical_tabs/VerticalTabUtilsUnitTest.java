// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management.vertical_tabs;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.Context;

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
import org.chromium.base.FeatureOverrides;
import org.chromium.base.shared_preferences.SharedPreferenceObserver;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.preferences.ProfilePreferenceKeys;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils.ExpandOnHoverToggleEntryPoint;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils.LayoutSwitchEntryPoint;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils.LayoutToggleSourceAndDirection;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils.WindowWidthBoundary;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.DeviceInput;

/** Unit tests for {@link VerticalTabUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class VerticalTabUtilsUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    private final TestProfile mProfile = TestProfile.createRegular();

    @Mock private Context mMockContext;

    private final PrefService mPrefService = createPrefService();
    private Context mContext;

    @Before
    public void setUp() {
        mContext = ApplicationProvider.getApplicationContext();
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
    }

    private static PrefService createPrefService() {
        PrefService prefs = PrefService.createForTesting();
        // The registered default.
        prefs.setBoolean(Pref.VERTICAL_TABS_EXPAND_ON_HOVER_ENABLED, true);
        return prefs;
    }

    @After
    public void tearDown() {
        DeviceInfo.resetIsDesktopForTesting();
        VerticalTabUtils.resetSharedPrefsForTesting();
    }

    @Test
    public void testVerticalTabRailCollapsedPreference() {
        assertFalse(VerticalTabUtils.isRailCollapsed(mProfile));

        VerticalTabUtils.setRailCollapsed(mProfile, true);
        assertTrue(VerticalTabUtils.isRailCollapsed(mProfile));

        VerticalTabUtils.setRailCollapsed(mProfile, false);
        assertFalse(VerticalTabUtils.isRailCollapsed(mProfile));
    }

    @Test
    public void testUserResizedWidthPreference() {
        assertEquals(0, VerticalTabUtils.getUserResizedWidthDp(mProfile));

        VerticalTabUtils.setUserResizedWidthDp(mProfile, 300);
        assertEquals(300, VerticalTabUtils.getUserResizedWidthDp(mProfile));
    }

    @Test
    public void testUserResizedWidthPreference_ClearedByNonPositiveWidth() {
        VerticalTabUtils.setUserResizedWidthDp(mProfile, 300);
        assertEquals(300, VerticalTabUtils.getUserResizedWidthDp(mProfile));

        VerticalTabUtils.setUserResizedWidthDp(mProfile, 0);
        assertEquals(0, VerticalTabUtils.getUserResizedWidthDp(mProfile));

        VerticalTabUtils.setUserResizedWidthDp(mProfile, 300);
        VerticalTabUtils.setUserResizedWidthDp(mProfile, -1);
        assertEquals(0, VerticalTabUtils.getUserResizedWidthDp(mProfile));
    }

    @Test
    public void testRailCollapsedAndWidth_IsolatedAcrossProfilesAndSharedWithIncognito() {
        TestProfile otherProfile = TestProfile.createRegular("Profile 1");
        UserPrefs.setPrefServiceForTesting(otherProfile, createPrefService());
        TestProfile incognitoProfile = TestProfile.createIncognito(mProfile);

        VerticalTabUtils.setRailCollapsed(mProfile, true);
        VerticalTabUtils.setUserResizedWidthDp(mProfile, 280);

        assertTrue(VerticalTabUtils.isRailCollapsed(incognitoProfile));
        assertEquals(280, VerticalTabUtils.getUserResizedWidthDp(incognitoProfile));
        assertFalse(VerticalTabUtils.isRailCollapsed(otherProfile));
        assertEquals(0, VerticalTabUtils.getUserResizedWidthDp(otherProfile));
    }

    @Test
    public void testIsManualResizeEnabled() {
        FeatureOverrides.newBuilder()
                .param(ChromeFeatureList.ANDROID_VERTICAL_TABS, "manual_resize", false)
                .apply();
        assertFalse(VerticalTabUtils.isManualResizeEnabled());

        FeatureOverrides.newBuilder()
                .param(ChromeFeatureList.ANDROID_VERTICAL_TABS, "manual_resize", true)
                .apply();
        assertTrue(VerticalTabUtils.isManualResizeEnabled());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testIsVerticalTabsEligible_FeatureDisabled() {
        FeatureOverrides.disable(ChromeFeatureList.ANDROID_VERTICAL_TABS);
        assertFalse(VerticalTabUtils.isVerticalTabsEligible(mContext));
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testIsVerticalTabsEligible_NotTablet() {
        FeatureOverrides.enable(ChromeFeatureList.ANDROID_VERTICAL_TABS);
        assertFalse(VerticalTabUtils.isVerticalTabsEligible(mContext));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testIsVerticalTabsEligible_Eligible() {
        FeatureOverrides.enable(ChromeFeatureList.ANDROID_VERTICAL_TABS);
        assertTrue(VerticalTabUtils.isVerticalTabsEligible(mContext));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testIsVerticalTabsEligible_NullContext() {
        FeatureOverrides.enable(ChromeFeatureList.ANDROID_VERTICAL_TABS);
        assertFalse(VerticalTabUtils.isVerticalTabsEligible(null));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testIsVerticalTabsEnabled_FalseWhenNotEligible() {
        FeatureOverrides.disable(ChromeFeatureList.ANDROID_VERTICAL_TABS);
        VerticalTabUtils.setVerticalTabsEnabled(mContext, true);
        assertFalse(VerticalTabUtils.isVerticalTabsEnabled(mContext));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testIsVerticalTabsEnabled_NullContext() {
        FeatureOverrides.enable(ChromeFeatureList.ANDROID_VERTICAL_TABS);
        VerticalTabUtils.setVerticalTabsEnabled(mContext, true);
        assertFalse(VerticalTabUtils.isVerticalTabsEnabled(null));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testIsVerticalTabsEnabled_FalseWhenPreferenceDisabled() {
        FeatureOverrides.enable(ChromeFeatureList.ANDROID_VERTICAL_TABS);
        VerticalTabUtils.setVerticalTabsEnabled(mContext, false);
        assertFalse(VerticalTabUtils.isVerticalTabsEnabled(mContext));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testIsVerticalTabsEnabled_Enabled() {
        FeatureOverrides.enable(ChromeFeatureList.ANDROID_VERTICAL_TABS);
        VerticalTabUtils.setVerticalTabsEnabled(mContext, true);
        assertTrue(VerticalTabUtils.isVerticalTabsEnabled(mContext));
    }

    @Test
    public void testIsExpandOnHoverEnabled_RespectsUserSetting() {
        setDeviceForExpandOnHover(/* isDesktop= */ true, /* hasPrecisionPointer= */ true);
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS, "expand_on_hover", true);

        VerticalTabUtils.setExpandOnHoverEnabled(
                mProfile, false, ExpandOnHoverToggleEntryPoint.SETTINGS);
        assertFalse(VerticalTabUtils.isExpandOnHoverEnabled(mProfile));
        assertTrue(VerticalTabUtils.isExpandOnHoverFeatureEnabled());

        VerticalTabUtils.setExpandOnHoverEnabled(
                mProfile, true, ExpandOnHoverToggleEntryPoint.SETTINGS);
        assertTrue(VerticalTabUtils.isExpandOnHoverEnabled(mProfile));
    }

    @Test
    public void testIsExpandOnHoverEnabled_PerProfile() {
        setDeviceForExpandOnHover(/* isDesktop= */ true, /* hasPrecisionPointer= */ true);
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS, "expand_on_hover", true);
        TestProfile secondProfile = TestProfile.createRegular("Profile 1");
        TestProfile incognitoProfile = TestProfile.createIncognito(mProfile);
        UserPrefs.setPrefServiceForTesting(secondProfile, createPrefService());

        VerticalTabUtils.setExpandOnHoverEnabled(
                mProfile, false, ExpandOnHoverToggleEntryPoint.SETTINGS);
        assertFalse(VerticalTabUtils.isExpandOnHoverEnabled(mProfile));
        assertTrue(VerticalTabUtils.isExpandOnHoverEnabled(secondProfile));

        // Off-the-record profiles read and write the setting of their original profile.
        assertFalse(VerticalTabUtils.isExpandOnHoverEnabled(incognitoProfile));
        VerticalTabUtils.setExpandOnHoverEnabled(
                incognitoProfile, true, ExpandOnHoverToggleEntryPoint.SETTINGS);
        assertTrue(VerticalTabUtils.isExpandOnHoverEnabled(mProfile));
        assertTrue(mPrefService.getBoolean(Pref.VERTICAL_TABS_EXPAND_ON_HOVER_ENABLED));
    }

    @Test
    public void testIsExpandOnHoverEnabled_FalseWhenFeatureDisabled() {
        setDeviceForExpandOnHover(/* isDesktop= */ true, /* hasPrecisionPointer= */ true);
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS, "expand_on_hover", false);
        VerticalTabUtils.setExpandOnHoverEnabled(
                mProfile, true, ExpandOnHoverToggleEntryPoint.SETTINGS);
        assertFalse(VerticalTabUtils.isExpandOnHoverEnabled(mProfile));
    }

    @Test
    public void testIsExpandOnHoverEnabled_FalseWithoutPrecisionPointer() {
        setDeviceForExpandOnHover(/* isDesktop= */ true, /* hasPrecisionPointer= */ false);
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS, "expand_on_hover", true);
        VerticalTabUtils.setExpandOnHoverEnabled(
                mProfile, true, ExpandOnHoverToggleEntryPoint.SETTINGS);
        assertFalse(VerticalTabUtils.isExpandOnHoverFeatureEnabled());
        assertFalse(VerticalTabUtils.isExpandOnHoverEnabled(mProfile));
    }

    @Test
    public void testIsExpandOnHoverEnabled_FalseOnTablet() {
        // Some tablets report built-in input devices as mice, so a precision pointer isn't enough.
        setDeviceForExpandOnHover(/* isDesktop= */ false, /* hasPrecisionPointer= */ true);
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS, "expand_on_hover", true);
        VerticalTabUtils.setExpandOnHoverEnabled(
                mProfile, true, ExpandOnHoverToggleEntryPoint.SETTINGS);
        assertFalse(VerticalTabUtils.isExpandOnHoverFeatureEnabled());
        assertFalse(VerticalTabUtils.isExpandOnHoverEnabled(mProfile));
    }

    private static void setDeviceForExpandOnHover(boolean isDesktop, boolean hasPrecisionPointer) {
        DeviceInfo.setIsDesktopForTesting(isDesktop);
        DeviceInput.setSupportsPrecisionPointerForTesting(hasPrecisionPointer);
    }

    @Test
    public void testSetExpandOnHoverEnabled_RecordsHistogram() {
        assertExpandOnHoverToggleHistogram(
                ExpandOnHoverToggleEntryPoint.SETTINGS, /* enabled= */ true);
        assertExpandOnHoverToggleHistogram(
                ExpandOnHoverToggleEntryPoint.TAB_STRIP_CONTEXT_MENU, /* enabled= */ true);
        assertExpandOnHoverToggleHistogram(
                ExpandOnHoverToggleEntryPoint.COLLAPSE_BUTTON_CONTEXT_MENU, /* enabled= */ true);
        assertExpandOnHoverToggleHistogram(
                ExpandOnHoverToggleEntryPoint.SETTINGS, /* enabled= */ false);
        assertExpandOnHoverToggleHistogram(
                ExpandOnHoverToggleEntryPoint.TAB_STRIP_CONTEXT_MENU, /* enabled= */ false);
        assertExpandOnHoverToggleHistogram(
                ExpandOnHoverToggleEntryPoint.COLLAPSE_BUTTON_CONTEXT_MENU, /* enabled= */ false);
    }

    private void assertExpandOnHoverToggleHistogram(
            @ExpandOnHoverToggleEntryPoint int entryPoint, boolean enabled) {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                enabled
                                        ? "Android.VerticalTabs.ExpandOnHoverToggle.Enable"
                                        : "Android.VerticalTabs.ExpandOnHoverToggle.Disable",
                                entryPoint)
                        .expectNoRecords(
                                enabled
                                        ? "Android.VerticalTabs.ExpandOnHoverToggle.Disable"
                                        : "Android.VerticalTabs.ExpandOnHoverToggle.Enable")
                        .build();
        VerticalTabUtils.setExpandOnHoverEnabled(mProfile, enabled, entryPoint);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordLayoutToggle_Enable_AppMenu() {
        assertLayoutToggleHistogram(
                LayoutSwitchEntryPoint.APP_MENU,
                /* isEnabling= */ true,
                LayoutToggleSourceAndDirection.ENABLE_APP_MENU);
    }

    @Test
    public void testRecordLayoutToggle_Enable_TabContextMenu() {
        assertLayoutToggleHistogram(
                LayoutSwitchEntryPoint.TAB_CONTEXT_MENU,
                /* isEnabling= */ true,
                LayoutToggleSourceAndDirection.ENABLE_TAB_CONTEXT_MENU);
    }

    @Test
    public void testRecordLayoutToggle_Enable_TabStripContextMenu() {
        assertLayoutToggleHistogram(
                LayoutSwitchEntryPoint.TAB_STRIP_CONTEXT_MENU,
                /* isEnabling= */ true,
                LayoutToggleSourceAndDirection.ENABLE_TAB_STRIP_CONTEXT_MENU);
    }

    @Test
    public void testRecordLayoutToggle_Enable_Settings() {
        assertLayoutToggleHistogram(
                LayoutSwitchEntryPoint.SETTINGS,
                /* isEnabling= */ true,
                LayoutToggleSourceAndDirection.ENABLE_SETTINGS);
    }

    @Test
    public void testRecordLayoutToggle_Disable_AppMenu() {
        assertLayoutToggleHistogram(
                LayoutSwitchEntryPoint.APP_MENU,
                /* isEnabling= */ false,
                LayoutToggleSourceAndDirection.DISABLE_APP_MENU);
    }

    @Test
    public void testRecordLayoutToggle_Disable_TabContextMenu() {
        assertLayoutToggleHistogram(
                LayoutSwitchEntryPoint.TAB_CONTEXT_MENU,
                /* isEnabling= */ false,
                LayoutToggleSourceAndDirection.DISABLE_TAB_CONTEXT_MENU);
    }

    @Test
    public void testRecordLayoutToggle_Disable_TabStripContextMenu() {
        assertLayoutToggleHistogram(
                LayoutSwitchEntryPoint.TAB_STRIP_CONTEXT_MENU,
                /* isEnabling= */ false,
                LayoutToggleSourceAndDirection.DISABLE_TAB_STRIP_CONTEXT_MENU);
    }

    @Test
    public void testRecordLayoutToggle_Disable_Settings() {
        assertLayoutToggleHistogram(
                LayoutSwitchEntryPoint.SETTINGS,
                /* isEnabling= */ false,
                LayoutToggleSourceAndDirection.DISABLE_SETTINGS);
    }

    @Test
    public void testRecordLayoutToggle_NullResources_DoesNotCrash() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.VerticalTabs.LayoutToggleSourceAndDirection",
                                LayoutToggleSourceAndDirection.ENABLE_APP_MENU)
                        .expectNoRecords("Android.VerticalTabs.WindowWidthBoundaryOnToggle.Enable")
                        .build();

        VerticalTabUtils.recordLayoutToggle(
                mMockContext, LayoutSwitchEntryPoint.APP_MENU, /* isEnabling= */ true);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordLayoutToggle_NullContext() {
        assertThrows(
                AssertionError.class,
                () ->
                        VerticalTabUtils.recordLayoutToggle(
                                null, LayoutSwitchEntryPoint.APP_MENU, /* isEnabling= */ true));
    }

    @Test
    public void testRecordTabCountOnToggle_Enable() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.VerticalTabs.TabCountOnToggle.Enable", 7)
                        .expectNoRecords("Android.VerticalTabs.TabCountOnToggle.Disable")
                        .build();

        VerticalTabUtils.recordTabCountOnToggle(/* tabCount= */ 7, /* isEnabling= */ true);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordTabCountOnToggle_Disable() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.VerticalTabs.TabCountOnToggle.Disable", 12)
                        .expectNoRecords("Android.VerticalTabs.TabCountOnToggle.Enable")
                        .build();

        VerticalTabUtils.recordTabCountOnToggle(/* tabCount= */ 12, /* isEnabling= */ false);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordTabCountOnToggle_Overflow() {
        // Counts of 100 or more land in the overflow bucket. The test recorder stores raw samples
        // without bucketing, so this only checks that large counts are recorded without crashing.
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.TabCountOnToggle.Enable", 250);

        VerticalTabUtils.recordTabCountOnToggle(/* tabCount= */ 250, /* isEnabling= */ true);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordTabGroupCountOnToggle_Enable() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.VerticalTabs.TabGroupCountOnToggle.Enable", 3)
                        .expectNoRecords("Android.VerticalTabs.TabGroupCountOnToggle.Disable")
                        .build();

        VerticalTabUtils.recordTabGroupCountOnToggle(
                /* tabGroupCount= */ 3, /* isEnabling= */ true);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordTabGroupCountOnToggle_Disable() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.VerticalTabs.TabGroupCountOnToggle.Disable", 0)
                        .expectNoRecords("Android.VerticalTabs.TabGroupCountOnToggle.Enable")
                        .build();

        VerticalTabUtils.recordTabGroupCountOnToggle(
                /* tabGroupCount= */ 0, /* isEnabling= */ false);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordTabGroupCountOnToggle_Overflow() {
        // Counts of 50 or more land in the overflow bucket. The test recorder stores raw samples
        // without bucketing, so this only checks that large counts are recorded without crashing.
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.TabGroupCountOnToggle.Enable", 75);

        VerticalTabUtils.recordTabGroupCountOnToggle(
                /* tabGroupCount= */ 75, /* isEnabling= */ true);

        histogramWatcher.assertExpected();
    }

    private void assertLayoutToggleHistogram(
            @LayoutSwitchEntryPoint int entryPoint,
            boolean isEnabling,
            @LayoutToggleSourceAndDirection int expectedEnumVal) {
        String expectedHistogram =
                isEnabling
                        ? "Android.VerticalTabs.WindowWidthBoundaryOnToggle.Enable"
                        : "Android.VerticalTabs.WindowWidthBoundaryOnToggle.Disable";
        int widthDp = mContext.getResources().getConfiguration().screenWidthDp;
        @WindowWidthBoundary
        int expectedBoundary = VerticalTabUtils.getWindowWidthBoundary(widthDp);
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.VerticalTabs.LayoutToggleSourceAndDirection",
                                expectedEnumVal)
                        .expectIntRecord(expectedHistogram, expectedBoundary)
                        .build();

        VerticalTabUtils.recordLayoutToggle(mContext, entryPoint, isEnabling);

        histogramWatcher.assertExpected();
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testIsVerticalTabsEnabled_DefaultFalseWhenEligible() {
        FeatureOverrides.enable(ChromeFeatureList.ANDROID_VERTICAL_TABS);
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS,
                VerticalTabUtils.ENABLE_BY_DEFAULT_PARAM,
                false);

        // Preference is not set, should default to false.
        assertFalse(VerticalTabUtils.isVerticalTabsEnabled(mContext));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testIsVerticalTabsEnabled_DefaultTrueWhenEligible() {
        FeatureOverrides.enable(ChromeFeatureList.ANDROID_VERTICAL_TABS);
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS,
                VerticalTabUtils.ENABLE_BY_DEFAULT_PARAM,
                true);

        // Preference is not set, should default to true when eligible.
        assertTrue(VerticalTabUtils.isVerticalTabsEnabled(mContext));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testIsVerticalTabsEnabled_RespectsPrefOverDefault() {
        FeatureOverrides.enable(ChromeFeatureList.ANDROID_VERTICAL_TABS);
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS,
                VerticalTabUtils.ENABLE_BY_DEFAULT_PARAM,
                true);

        // Explicitly set preference to false.
        VerticalTabUtils.setVerticalTabsEnabled(mContext, false);

        // Should respect preference (false) over default (true).
        assertFalse(VerticalTabUtils.isVerticalTabsEnabled(mContext));

        // Explicitly set preference to true.
        VerticalTabUtils.setVerticalTabsEnabled(mContext, true);

        // Should respect preference (true).
        assertTrue(VerticalTabUtils.isVerticalTabsEnabled(mContext));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testIsTablet_TrueOnTabletNonDesktop() {
        DeviceInfo.setIsDesktopForTesting(false);
        assertTrue(VerticalTabUtils.isTablet(mContext));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testIsTablet_FalseOnDesktop() {
        DeviceInfo.setIsDesktopForTesting(true);
        assertFalse(VerticalTabUtils.isTablet(mContext));
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testIsTablet_FalseOnPhone() {
        DeviceInfo.setIsDesktopForTesting(false);
        assertFalse(VerticalTabUtils.isTablet(mContext));
    }

    @Test
    public void testIsTablet_NullContext() {
        assertThrows(AssertionError.class, () -> VerticalTabUtils.isTablet(null));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testShouldShowNewBadgeForVerticalTabs_NullContext() {
        FeatureOverrides.enable(ChromeFeatureList.ANDROID_VERTICAL_TABS);
        DeviceInfo.setIsDesktopForTesting(false);
        assertFalse(VerticalTabUtils.shouldShowNewBadgeForVerticalTabs(null, null));
    }

    @Test
    public void testGetWindowWidthBoundary() {
        // < 488dp (412 + 76): NOT_SHOWABLE
        assertEquals(
                WindowWidthBoundary.NOT_SHOWABLE, VerticalTabUtils.getWindowWidthBoundary(487));

        // [488dp, 504dp): FORCED_COLLAPSED
        assertEquals(
                WindowWidthBoundary.FORCED_COLLAPSED, VerticalTabUtils.getWindowWidthBoundary(488));
        assertEquals(
                WindowWidthBoundary.FORCED_COLLAPSED, VerticalTabUtils.getWindowWidthBoundary(503));

        // [504dp, 726dp): DYNAMIC_EXPANDABLE
        assertEquals(
                WindowWidthBoundary.DYNAMIC_EXPANDABLE,
                VerticalTabUtils.getWindowWidthBoundary(504));
        assertEquals(
                WindowWidthBoundary.DYNAMIC_EXPANDABLE,
                VerticalTabUtils.getWindowWidthBoundary(725));

        // >= 726dp: FULLY_EXPANDABLE
        assertEquals(
                WindowWidthBoundary.FULLY_EXPANDABLE, VerticalTabUtils.getWindowWidthBoundary(726));
        assertEquals(
                WindowWidthBoundary.FULLY_EXPANDABLE,
                VerticalTabUtils.getWindowWidthBoundary(1000));
    }

    @Test
    public void testGetWindowWidthBoundary_CustomAvailableWidth() {
        // Available width < 76dp -> NOT_SHOWABLE regardless of window width
        assertEquals(
                WindowWidthBoundary.NOT_SHOWABLE,
                VerticalTabUtils.getWindowWidthBoundary(
                        /* windowWidthDp= */ 800, /* availableWidthDp= */ 75));

        // Available width between 76dp and 91dp in wide window -> FORCED_COLLAPSED
        assertEquals(
                WindowWidthBoundary.FORCED_COLLAPSED,
                VerticalTabUtils.getWindowWidthBoundary(
                        /* windowWidthDp= */ 800, /* availableWidthDp= */ 76));
        assertEquals(
                WindowWidthBoundary.FORCED_COLLAPSED,
                VerticalTabUtils.getWindowWidthBoundary(
                        /* windowWidthDp= */ 800, /* availableWidthDp= */ 91));

        // Available width >= 92dp restricts wide window to dynamic expandable
        assertEquals(
                WindowWidthBoundary.DYNAMIC_EXPANDABLE,
                VerticalTabUtils.getWindowWidthBoundary(
                        /* windowWidthDp= */ 800, /* availableWidthDp= */ 92));
        assertEquals(
                WindowWidthBoundary.DYNAMIC_EXPANDABLE,
                VerticalTabUtils.getWindowWidthBoundary(
                        /* windowWidthDp= */ 800, /* availableWidthDp= */ 150));

        // Available width >= 240dp and window is wide -> FULLY_EXPANDABLE
        assertEquals(
                WindowWidthBoundary.FULLY_EXPANDABLE,
                VerticalTabUtils.getWindowWidthBoundary(
                        /* windowWidthDp= */ 800, /* availableWidthDp= */ 300));
    }

    private static class TokenActivity extends Activity implements ProfileTokenProvider {
        private final ProfileToken mToken;

        TokenActivity(Context base, String profileDir) {
            attachBaseContext(base);
            mToken = ProfileToken.newBuilder().setRelativePath(profileDir).build();
        }

        @Override
        public ProfileToken getProfileToken() {
            return mToken;
        }
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testVerticalTabsEnabled_PerProfile() {
        FeatureOverrides.enable(ChromeFeatureList.ANDROID_VERTICAL_TABS);
        FeatureOverrides.enable(ChromeFeatureList.ANDROID_MULTIPROFILE);
        Profile defaultProfile = TestProfile.createRegular();
        Profile secondProfile = TestProfile.createRegular("Profile 1");
        TokenActivity defaultActivity = new TokenActivity(mContext, "Default");
        TokenActivity secondActivity = new TokenActivity(mContext, "Profile 1");
        int[] secondChanges = {0};
        SharedPreferenceObserver secondObserver =
                VerticalTabUtils.observeVerticalTabsEnabled(
                        secondProfile, () -> secondChanges[0]++);
        try {
            VerticalTabUtils.setVerticalTabsEnabled(defaultProfile, true);
            assertTrue(VerticalTabUtils.isVerticalTabsEnabled(defaultActivity));
            assertFalse(VerticalTabUtils.isVerticalTabsEnabled(secondActivity));
            assertEquals(0, secondChanges[0]);

            VerticalTabUtils.setVerticalTabsEnabled(secondProfile, true);
            assertTrue(VerticalTabUtils.isVerticalTabsEnabled(secondActivity));
            assertEquals(1, secondChanges[0]);
        } finally {
            secondObserver.destroy();
            ProfileSharedPreferences.get(secondProfile)
                    .removeKey(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED);
        }
    }
}
