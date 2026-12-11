// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks.bar;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.base.test.util.HistogramWatcher.newBuilder;

import android.app.Activity;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Spy;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarClickModifier;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarSettingChangeOrigin;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarShownReason;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarVisibilityStateOnStartUpReason;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.test.OverrideContextWrapperTestRule;
import org.chromium.components.bookmarks.BookmarkBarVisibilityState;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.ui.base.TestActivity;
import org.chromium.url.JUnitTestGURLs;

/** Unit tests for {@link BookmarkBarUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkBarUtilsTest {

    @Rule
    public final ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Rule
    public OverrideContextWrapperTestRule mOverrideContextRule =
            new OverrideContextWrapperTestRule();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Spy private PrefService mPrefService = PrefService.createForTesting();
    @Mock private Profile mProfile;
    @Mock private Tab mTab;
    @Mock private UserPrefsJni mUserPrefsJni;
    private Activity mActivity;

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mUserPrefsJni.get(mProfile)).thenReturn(mPrefService);

        UserPrefsJni.setInstanceForTesting(mUserPrefsJni);
    }

    @After
    public void tearDown() {
        UserPrefsJni.setInstanceForTesting(null);
        mOverrideContextRule.setIsDesktop(false);
    }

    private void clearDevicePrefs() {
        mPrefService.clearPref(Pref.BOOKMARK_BAR_DEVICE_SHOW_BOOKMARK_BAR);
        mPrefService.clearPref(Pref.BOOKMARK_BAR_DEVICE_VISIBILITY_STATE);
    }

    private void setBooleanPref(
            boolean isManaged,
            boolean managedPolicyValue,
            boolean hasRecommendation,
            boolean isFollowing,
            boolean currentUserPref) {
        doReturn(isManaged ? managedPolicyValue : currentUserPref)
                .when(mPrefService)
                .getBoolean(Pref.SHOW_BOOKMARK_BAR);
        doReturn(isManaged).when(mPrefService).isManagedPreference(Pref.SHOW_BOOKMARK_BAR);
        doReturn(hasRecommendation).when(mPrefService).hasRecommendation(Pref.SHOW_BOOKMARK_BAR);
        doReturn(isFollowing).when(mPrefService).isFollowingRecommendation(Pref.SHOW_BOOKMARK_BAR);
    }

    private void setIntegerPref(
            boolean isManaged,
            int managedPolicyValue,
            boolean hasRecommendation,
            boolean isFollowing,
            int currentUserPref) {
        doReturn(isManaged ? managedPolicyValue : currentUserPref)
                .when(mPrefService)
                .getInteger(Pref.BOOKMARK_BAR_VISIBILITY_STATE);
        doReturn(isManaged)
                .when(mPrefService)
                .isManagedPreference(Pref.BOOKMARK_BAR_VISIBILITY_STATE);
        doReturn(hasRecommendation)
                .when(mPrefService)
                .hasRecommendation(Pref.BOOKMARK_BAR_VISIBILITY_STATE);
        doReturn(isFollowing)
                .when(mPrefService)
                .isFollowingRecommendation(Pref.BOOKMARK_BAR_VISIBILITY_STATE);
    }

    private void setUserPrefShowBookmarksBar(boolean show) {
        setBooleanPref(
                /* isManaged= */ false,
                /* managedPolicyValue= */ false,
                /* hasRecommendation= */ false,
                /* isFollowing= */ false,
                /* currentUserPref= */ show);
    }

    private void setUserPrefState(@BookmarkBarVisibilityState int state) {
        setIntegerPref(
                /* isManaged= */ false,
                /* managedPolicyValue= */ BookmarkBarVisibilityState.ALWAYS_HIDE,
                /* hasRecommendation= */ false,
                /* isFollowing= */ false,
                /* currentUserPref= */ state);
    }

    private HistogramWatcher buildVisibilityStateToggledWatcher(
            @BookmarkBarSettingChangeOrigin int origin, @BookmarkBarVisibilityState int state) {
        String expectedToggledHistogram =
                switch (origin) {
                    case BookmarkBarSettingChangeOrigin.KEYBOARD_SHORTCUT ->
                            BookmarkBarUtils.TOGGLED_KEYBOARD;
                    case BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS ->
                            BookmarkBarUtils.TOGGLED_APPEARANCE_SETTINGS;
                    case BookmarkBarSettingChangeOrigin.BOOKMARK_BAR_CONTEXT_MENU ->
                            BookmarkBarUtils.TOGGLED_CONTEXT_MENU;
                    case BookmarkBarSettingChangeOrigin.APP_MENU ->
                            BookmarkBarUtils.TOGGLED_APP_MENU;
                    default -> throw new IllegalArgumentException("Unexpected origin: " + origin);
                };
        HistogramWatcher.Builder builder =
                newBuilder()
                        .expectIntRecord(BookmarkBarUtils.VISIBILITY_STATE_CHANGE_ORIGIN, origin)
                        .expectIntRecord(expectedToggledHistogram, state);
        for (String histogram :
                new String[] {
                    BookmarkBarUtils.TOGGLED_KEYBOARD,
                    BookmarkBarUtils.TOGGLED_APPEARANCE_SETTINGS,
                    BookmarkBarUtils.TOGGLED_CONTEXT_MENU,
                    BookmarkBarUtils.TOGGLED_APP_MENU
                }) {
            if (!histogram.equals(expectedToggledHistogram)) {
                builder.expectNoRecords(histogram);
            }
        }
        return builder.build();
    }

    // ---------------------------------------------------------------------------------------------
    // Group 1: V1 (Boolean) - UserPrefs
    // ---------------------------------------------------------------------------------------------

    @Test
    public void testShowBookmarkBar_UserPrefs_Set() {
        mOverrideContextRule.setIsDesktop(true);
        BookmarkBarUtils.setUserPrefsShowBookmarksBar(mProfile, true, false);
        verify(mPrefService).setBoolean(Pref.SHOW_BOOKMARK_BAR, true);
    }

    @Test
    public void testShowBookmarkBar_UserPrefs_isEnabled_Default() {
        mOverrideContextRule.setIsDesktop(true);
        setUserPrefShowBookmarksBar(/* show= */ false);
        assertFalse(BookmarkBarUtils.isUserPrefsShowBookmarksBarEnabled(mProfile));
    }

    @Test
    public void testShowBookmarkBar_UserPrefs_isEnabled_WithUserChoice() {
        mOverrideContextRule.setIsDesktop(true);
        setUserPrefShowBookmarksBar(/* show= */ true);
        assertTrue(BookmarkBarUtils.isUserPrefsShowBookmarksBarEnabled(mProfile));
    }

    @Test
    public void testShowBookmarkBar_UserPrefs_isEnabled_Policy_Mandatory() {
        mOverrideContextRule.setIsDesktop(true);
        setBooleanPref(
                /* isManaged= */ true,
                /* managedPolicyValue= */ true,
                /* hasRecommendation= */ false,
                /* isFollowing= */ false,
                /* currentUserPref= */ false);
        assertTrue(BookmarkBarUtils.isUserPrefsShowBookmarksBarEnabled(mProfile));
    }

    @Test
    public void testShowBookmarkBar_UserPrefs_isEnabled_Policy_Recommended() {
        mOverrideContextRule.setIsDesktop(true);
        setBooleanPref(
                /* isManaged= */ false,
                /* managedPolicyValue= */ false,
                /* hasRecommendation= */ true,
                /* isFollowing= */ true,
                /* currentUserPref= */ true);
        assertTrue(BookmarkBarUtils.isUserPrefsShowBookmarksBarEnabled(mProfile));
    }

    @Test
    public void testShowBookmarkBar_UserPrefs_isEnabled_Policy_Recommended_Overridden() {
        mOverrideContextRule.setIsDesktop(true);
        setBooleanPref(
                /* isManaged= */ false,
                /* managedPolicyValue= */ false,
                /* hasRecommendation= */ true,
                /* isFollowing= */ false,
                /* currentUserPref= */ false);
        assertFalse(BookmarkBarUtils.isUserPrefsShowBookmarksBarEnabled(mProfile));
    }

    // ---------------------------------------------------------------------------------------------
    // Group 1: V1 (Boolean) - DevicePrefs
    // ---------------------------------------------------------------------------------------------

    @Test
    public void testShowBookmarkBar_DevicePrefs_isEnabled_Default() {
        mOverrideContextRule.setIsDesktop(false);
        clearDevicePrefs();
        setUserPrefShowBookmarksBar(/* show= */ false);
        assertFalse(BookmarkBarUtils.isDevicePrefShowBookmarksBarEnabled(mProfile));
    }

    @Test
    public void testShowBookmarkBar_DevicePrefs_isEnabled_WithUserChoice() {
        mOverrideContextRule.setIsDesktop(false);
        clearDevicePrefs();
        BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                mProfile, /* enabled= */ true, /* fromKeyboardShortcut= */ false);
        setUserPrefShowBookmarksBar(/* show= */ false);

        // UserPrefs fallback isn't used when device pref is set, so should be |true|.
        assertTrue(BookmarkBarUtils.isDevicePrefShowBookmarksBarEnabled(mProfile));
    }

    @Test
    public void testShowBookmarkBar_DevicePrefs_isEnabled_Policy_Mandatory() {
        mOverrideContextRule.setIsDesktop(false);
        clearDevicePrefs();
        setBooleanPref(
                /* isManaged= */ true,
                /* managedPolicyValue= */ true,
                /* hasRecommendation= */ false,
                /* isFollowing= */ false,
                /* currentUserPref= */ false);
        assertTrue(BookmarkBarUtils.isDevicePrefShowBookmarksBarEnabled(mProfile));
    }

    @Test
    public void testShowBookmarkBar_DevicePrefs_isEnabled_Policy_Recommended() {
        mOverrideContextRule.setIsDesktop(false);
        clearDevicePrefs();
        setBooleanPref(
                /* isManaged= */ false,
                /* managedPolicyValue= */ false,
                /* hasRecommendation= */ true,
                /* isFollowing= */ true,
                /* currentUserPref= */ true);
        assertTrue(
                "Recommended defaults should pass through when device pref absent.",
                BookmarkBarUtils.isDevicePrefShowBookmarksBarEnabled(mProfile));
    }

    @Test
    public void
            testShowBookmarkBar_DevicePrefs_isEnabled_Policy_Recommended_OverriddenByUserPrefs() {
        mOverrideContextRule.setIsDesktop(false);
        clearDevicePrefs();
        // If a recommendation exists, but UserPref diverged, and device pref is absent, we deduce
        // original policy recommendation and follow that (NOT the set UserPref).
        setBooleanPref(
                /* isManaged= */ false,
                /* managedPolicyValue= */ false,
                /* hasRecommendation= */ true,
                /* isFollowing= */ false,
                /* currentUserPref= */ false); // Policy recommendation was overridden to |false|.
        // Although a Desktop UserPref was chosen to override the recommended policy, we still give
        // users an option to override the policy separately on tablets, so here should be |true|.
        assertTrue(BookmarkBarUtils.isDevicePrefShowBookmarksBarEnabled(mProfile));
    }

    @Test
    public void
            testShowBookmarkBar_DevicePrefs_isEnabled_Policy_Recommended_OverriddenByDevicePrefs() {
        mOverrideContextRule.setIsDesktop(false);
        BookmarkBarUtils.setDevicePrefShowBookmarksBar(mProfile, false, false);
        setBooleanPref(
                /* isManaged= */ false,
                /* managedPolicyValue= */ false,
                /* hasRecommendation= */ true,
                /* isFollowing= */ true,
                /* currentUserPref= */ true); // Policy recommendation being followed as |true|.
        // A device pref choice overrides the policy recommendation.
        assertFalse(BookmarkBarUtils.isDevicePrefShowBookmarksBarEnabled(mProfile));
    }

    // ---------------------------------------------------------------------------------------------
    // Group 2: V2 (Tri-State Integers) - UserPrefs
    // ---------------------------------------------------------------------------------------------

    @Test
    public void testBookmarkBarVisibilityState_UserPrefs_Set() {
        mOverrideContextRule.setIsDesktop(true);
        BookmarkBarUtils.setUserPrefsBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        verify(mPrefService)
                .setInteger(
                        Pref.BOOKMARK_BAR_VISIBILITY_STATE,
                        BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP);
    }

    @Test
    public void testBookmarkBarVisibilityState_UserPrefs_isEnabled_Default() {
        mOverrideContextRule.setIsDesktop(true);
        setUserPrefState(BookmarkBarVisibilityState.ALWAYS_HIDE);
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarUtils.getUserPrefsBookmarkBarVisibilityState(mProfile));
    }

    @Test
    public void testBookmarkBarVisibilityState_UserPrefs_isEnabled_WithUserChoice() {
        mOverrideContextRule.setIsDesktop(true);
        setUserPrefState(BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP);
        assertEquals(
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarUtils.getUserPrefsBookmarkBarVisibilityState(mProfile));
    }

    @Test
    public void testBookmarkBarVisibilityState_UserPrefs_isEnabled_Policy_Mandatory() {
        mOverrideContextRule.setIsDesktop(true);
        setIntegerPref(
                /* isManaged= */ true,
                /* managedPolicyValue= */ BookmarkBarVisibilityState.ALWAYS_SHOW,
                /* hasRecommendation= */ false,
                /* isFollowing= */ false,
                /* currentUserPref= */ BookmarkBarVisibilityState.ALWAYS_HIDE);
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarUtils.getUserPrefsBookmarkBarVisibilityState(mProfile));
    }

    @Test
    public void testBookmarkBarVisibilityState_UserPrefs_isEnabled_Policy_Recommended() {
        mOverrideContextRule.setIsDesktop(true);
        setIntegerPref(
                /* isManaged= */ false,
                /* managedPolicyValue= */ BookmarkBarVisibilityState.ALWAYS_HIDE,
                /* hasRecommendation= */ true,
                /* isFollowing= */ true,
                /* currentUserPref= */ BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP);
        assertEquals(
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarUtils.getUserPrefsBookmarkBarVisibilityState(mProfile));
    }

    @Test
    public void testBookmarkBarVisibilityState_UserPrefs_isEnabled_Policy_Recommended_Overridden() {
        mOverrideContextRule.setIsDesktop(true);
        setIntegerPref(
                /* isManaged= */ false,
                /* managedPolicyValue= */ BookmarkBarVisibilityState.ALWAYS_HIDE,
                /* hasRecommendation= */ true,
                /* isFollowing= */ false,
                /* currentUserPref= */ BookmarkBarVisibilityState.ALWAYS_HIDE);
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarUtils.getUserPrefsBookmarkBarVisibilityState(mProfile));
    }

    // ---------------------------------------------------------------------------------------------
    // Group 2: V2 (Tri-State Integers) - DevicePrefs
    // ---------------------------------------------------------------------------------------------

    @Test
    public void testBookmarkBarVisibilityState_DevicePrefs_isEnabled_Default() {
        mOverrideContextRule.setIsDesktop(false);
        clearDevicePrefs();
        setUserPrefState(BookmarkBarVisibilityState.ALWAYS_HIDE);
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));
    }

    @Test
    public void testBookmarkBarVisibilityState_DevicePrefs_isEnabled_WithUserChoice() {
        mOverrideContextRule.setIsDesktop(false);
        clearDevicePrefs();
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        setUserPrefState(BookmarkBarVisibilityState.ALWAYS_HIDE);
        assertEquals(
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));
    }

    @Test
    public void testBookmarkBarVisibilityState_DevicePrefs_isEnabled_Policy_Mandatory() {
        mOverrideContextRule.setIsDesktop(false);
        clearDevicePrefs();
        setIntegerPref(
                /* isManaged= */ true,
                /* managedPolicyValue= */ BookmarkBarVisibilityState.ALWAYS_SHOW,
                /* hasRecommendation= */ false,
                /* isFollowing= */ false,
                /* currentUserPref= */ BookmarkBarVisibilityState.ALWAYS_HIDE);
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));
    }

    @Test
    public void testBookmarkBarVisibilityState_DevicePrefs_isEnabled_Policy_Recommended() {
        mOverrideContextRule.setIsDesktop(false);
        clearDevicePrefs();
        setIntegerPref(
                /* isManaged= */ false,
                /* managedPolicyValue= */ BookmarkBarVisibilityState.ALWAYS_HIDE,
                /* hasRecommendation= */ true,
                /* isFollowing= */ true,
                /* currentUserPref= */ BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP);
        assertEquals(
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));
    }

    @Test
    public void
            testBookmarkBarVisibilityState_DevicePrefs_isEnabled_Policy_Recommended_OverriddenByUserPrefs() {
        mOverrideContextRule.setIsDesktop(false);
        clearDevicePrefs();
        // User overrides recommended policy to |ALWAYS_HIDE| in UserPrefs, but no device pref is
        // set, so we derive original policy recommendation and use that.
        setIntegerPref(
                /* isManaged= */ false,
                /* managedPolicyValue= */ BookmarkBarVisibilityState.ALWAYS_HIDE,
                /* hasRecommendation= */ true,
                /* isFollowing= */ false,
                /* currentUserPref= */ BookmarkBarVisibilityState.ALWAYS_HIDE);
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));
    }

    @Test
    public void
            testBookmarkBarVisibilityState_DevicePrefs_isEnabled_Policy_Recommended_OverriddenByDevicePrefs() {
        mOverrideContextRule.setIsDesktop(false);
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        setIntegerPref(
                /* isManaged= */ false,
                /* managedPolicyValue= */ BookmarkBarVisibilityState.ALWAYS_HIDE,
                /* hasRecommendation= */ true,
                /* isFollowing= */ false,
                /* currentUserPref= */ BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP);
        // The user has override the policy recommendation locally and in UserPrefs, and we will
        // follow the local override for device prefs.
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));
    }

    @Test
    public void testBookmarkBarVisibilityState_DevicePrefs_MigratesLegacyEnabledToAlwaysShow() {
        mOverrideContextRule.setIsDesktop(/* isDesktop= */ false);
        clearDevicePrefs();
        BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                mProfile, /* enabled= */ true, /* fromKeyboardShortcut= */ false);

        assertTrue(BookmarkBarUtils.hasUserSetDevicePrefBookmarkBarVisibilityState(mProfile));
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));
        assertTrue(BookmarkBarUtils.hasUserSetDevicePrefShowBookmarksBar(mProfile));
    }

    @Test
    public void testBookmarkBarVisibilityState_DevicePrefs_MigratesLegacyDisabledToAlwaysHide() {
        mOverrideContextRule.setIsDesktop(/* isDesktop= */ false);
        clearDevicePrefs();
        BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                mProfile, /* enabled= */ false, /* fromKeyboardShortcut= */ false);

        assertTrue(BookmarkBarUtils.hasUserSetDevicePrefBookmarkBarVisibilityState(mProfile));
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));
    }

    @Test
    public void testBookmarkBarVisibilityState_DevicePrefs_DoesNotOverwriteExistingV2Pref() {
        mOverrideContextRule.setIsDesktop(/* isDesktop= */ false);
        clearDevicePrefs();
        BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                mProfile, /* enabled= */ true, /* fromKeyboardShortcut= */ false);
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);

        assertEquals(
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));
    }

    @Test
    public void testDevicePrefs_notSharedBetweenProfiles() {
        Profile otherProfile = mock(Profile.class);
        when(otherProfile.getOriginalProfile()).thenReturn(otherProfile);
        when(mUserPrefsJni.get(otherProfile)).thenReturn(PrefService.createForTesting());

        BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                mProfile, true, /* fromKeyboardShortcut= */ false);
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);

        assertTrue(BookmarkBarUtils.hasUserSetDevicePrefShowBookmarksBar(mProfile));
        assertTrue(BookmarkBarUtils.hasUserSetDevicePrefBookmarkBarVisibilityState(mProfile));
        assertFalse(BookmarkBarUtils.hasUserSetDevicePrefShowBookmarksBar(otherProfile));
        assertFalse(BookmarkBarUtils.hasUserSetDevicePrefBookmarkBarVisibilityState(otherProfile));
    }

    // ---------------------------------------------------------------------------------------------
    // Baseline Tests (null Profile, compatibility checks, histograms, etc.)
    // ---------------------------------------------------------------------------------------------

    @Test
    public void testIsBookmarkBarManagedByPolicy() {
        assertFalse(
                "Should be false for null profile.",
                BookmarkBarUtils.isUserPrefsShowBookmarkBarManagedByPolicy(null));
        assertFalse(
                "Should be false for null profile (v2).",
                BookmarkBarUtils.isUserPrefsBookmarkBarVisibilityStateManagedByPolicy(null));

        doReturn(true).when(mPrefService).isManagedPreference(Pref.SHOW_BOOKMARK_BAR);
        assertTrue(BookmarkBarUtils.isUserPrefsShowBookmarkBarManagedByPolicy(mProfile));
        doReturn(false).when(mPrefService).isManagedPreference(Pref.SHOW_BOOKMARK_BAR);
        assertFalse(BookmarkBarUtils.isUserPrefsShowBookmarkBarManagedByPolicy(mProfile));

        doReturn(true).when(mPrefService).isManagedPreference(Pref.BOOKMARK_BAR_VISIBILITY_STATE);
        assertTrue(BookmarkBarUtils.isUserPrefsBookmarkBarVisibilityStateManagedByPolicy(mProfile));
        doReturn(false).when(mPrefService).isManagedPreference(Pref.BOOKMARK_BAR_VISIBILITY_STATE);
        assertFalse(
                BookmarkBarUtils.isUserPrefsBookmarkBarVisibilityStateManagedByPolicy(mProfile));
    }

    @Test
    public void testIsBookmarkBarRecommended() {
        assertFalse(
                "Should be false for null profile.",
                BookmarkBarUtils.isUserPrefsShowBookmarkBarRecommended(null));
        assertFalse(
                "Should be false for null profile (v2).",
                BookmarkBarUtils.isUserPrefsBookmarkBarVisibilityStateRecommended(null));

        doReturn(true).when(mPrefService).hasRecommendation(Pref.SHOW_BOOKMARK_BAR);
        assertTrue(BookmarkBarUtils.isUserPrefsShowBookmarkBarRecommended(mProfile));
        doReturn(false).when(mPrefService).hasRecommendation(Pref.SHOW_BOOKMARK_BAR);
        assertFalse(BookmarkBarUtils.isUserPrefsShowBookmarkBarRecommended(mProfile));

        doReturn(true).when(mPrefService).hasRecommendation(Pref.BOOKMARK_BAR_VISIBILITY_STATE);
        assertTrue(BookmarkBarUtils.isUserPrefsBookmarkBarVisibilityStateRecommended(mProfile));
        doReturn(false).when(mPrefService).hasRecommendation(Pref.BOOKMARK_BAR_VISIBILITY_STATE);
        assertFalse(BookmarkBarUtils.isUserPrefsBookmarkBarVisibilityStateRecommended(mProfile));
    }

    @Test
    public void testIsActivityStateBookmarkBarCompatible() {
        // Case: Below "w412dp" threshold w/ incompatible device.
        RuntimeEnvironment.setQualifiers("w411dp");
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(false);
        assertFalse(BookmarkBarUtils.isActivityStateBookmarkBarCompatible(mActivity));

        // Case: Below "w412dp" threshold w/ compatible device.
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);
        assertFalse(BookmarkBarUtils.isActivityStateBookmarkBarCompatible(mActivity));

        // Case: At "w412dp" threshold w/ incompatible device.
        RuntimeEnvironment.setQualifiers("w412dp");
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(false);
        assertFalse(BookmarkBarUtils.isActivityStateBookmarkBarCompatible(mActivity));

        // Case: At "w412dp" threshold w/ compatible device.
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);
        assertTrue(BookmarkBarUtils.isActivityStateBookmarkBarCompatible(mActivity));
    }

    @Test
    @Config(qualifiers = "sw599dp")
    public void testIsDeviceBookmarkBarCompatibleOnPhone() {
        assertFalse(BookmarkBarUtils.isDeviceBookmarkBarCompatible(mActivity));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testIsDeviceBookmarkBarCompatibleOnTablet() {
        assertTrue(BookmarkBarUtils.isDeviceBookmarkBarCompatible(mActivity));
    }

    // ---------------------------------------------------------------------------------------------
    // Group 1: V1 (Boolean) - Top-level visibility getter/setter, UserPrefs/DevicePrefs.
    // ---------------------------------------------------------------------------------------------

    @Test
    public void testIsBookmarkBarVisible_Desktop() {
        mOverrideContextRule.setIsDesktop(true);

        // Case: feature disallowed and setting disabled.
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(false);
        BookmarkBarUtils.setSettingEnabledForTesting(false);
        assertFalse(BookmarkBarUtils.isBookmarkBarVisible(mActivity, mProfile, false));

        // Case: feature disallowed and setting enabled.
        BookmarkBarUtils.setSettingEnabledForTesting(true);
        assertFalse(BookmarkBarUtils.isBookmarkBarVisible(mActivity, mProfile, false));

        // Case: feature allowed and setting disabled.
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);
        BookmarkBarUtils.setSettingEnabledForTesting(false);
        assertFalse(BookmarkBarUtils.isBookmarkBarVisible(mActivity, mProfile, false));

        // Case feature allowed and setting enabled.
        BookmarkBarUtils.setSettingEnabledForTesting(true);
        assertTrue(BookmarkBarUtils.isBookmarkBarVisible(mActivity, mProfile, false));
    }

    @Test
    public void testIsBookmarkBarVisible_Tablet() {
        mOverrideContextRule.setIsDesktop(false);

        // Case: feature disallowed.
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(false);
        assertFalse(BookmarkBarUtils.isBookmarkBarVisible(mActivity, mProfile, false));

        // Case: feature allowed no device pref (default is false).
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);
        assertFalse(BookmarkBarUtils.isBookmarkBarVisible(mActivity, mProfile, false));

        // Case: feature allowed explicit device pref
        BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                mProfile, true, /* fromKeyboardShortcut= */ false);
        assertTrue(BookmarkBarUtils.isBookmarkBarVisible(mActivity, mProfile, false));
    }

    @Test
    public void testIsBookmarkBarVisible_XR() {
        mOverrideContextRule.setIsDesktop(false);
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);
        BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                mProfile, /* enabled= */ true, /* fromKeyboardShortcut= */ false);

        // Case: XR full space mode is enabled.
        assertFalse(
                BookmarkBarUtils.isBookmarkBarVisible(
                        mActivity, mProfile, /* isXrFullSpaceMode= */ true));

        // Case: XR full space mode is disabled.
        assertTrue(
                BookmarkBarUtils.isBookmarkBarVisible(
                        mActivity, mProfile, /* isXrFullSpaceMode= */ false));
    }

    @Test
    public void testMetrics_SetUserPrefsShowBookmarksBar() {
        mOverrideContextRule.setIsDesktop(true);

        var histogramWatcher =
                newBuilder()
                        .expectBooleanRecordTimes(
                                BookmarkBarUtils.TOGGLED_BY_KEYBOARD_SHORTCUT, true, 1)
                        .expectNoRecords(BookmarkBarUtils.TOGGLED_IN_SETTINGS)
                        .build();

        BookmarkBarUtils.setUserPrefsShowBookmarksBar(
                mProfile, true, /* fromKeyboardShortcut= */ true);

        histogramWatcher.assertExpected();
        verify(mPrefService).setBoolean(Pref.SHOW_BOOKMARK_BAR, true);

        var histogramWatcher2 =
                newBuilder()
                        .expectBooleanRecordTimes(BookmarkBarUtils.TOGGLED_IN_SETTINGS, false, 1)
                        .expectNoRecords(BookmarkBarUtils.TOGGLED_BY_KEYBOARD_SHORTCUT)
                        .build();

        BookmarkBarUtils.setUserPrefsShowBookmarksBar(
                mProfile, false, /* fromKeyboardShortcut= */ false);

        histogramWatcher2.assertExpected();
        verify(mPrefService).setBoolean(Pref.SHOW_BOOKMARK_BAR, false);
    }

    @Test
    public void testMetrics_SetDevicePrefShowBookmarksBar() {
        mOverrideContextRule.setIsDesktop(false);

        var histogramWatcher =
                newBuilder()
                        .expectBooleanRecordTimes(
                                BookmarkBarUtils.TOGGLED_BY_KEYBOARD_SHORTCUT, true, 1)
                        .expectNoRecords(BookmarkBarUtils.TOGGLED_IN_SETTINGS)
                        .build();

        BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                mProfile, true, /* fromKeyboardShortcut= */ true);

        histogramWatcher.assertExpected();
        assertTrue(BookmarkBarUtils.isDevicePrefShowBookmarksBarEnabled(mProfile));

        var histogramWatcher2 =
                newBuilder()
                        .expectBooleanRecordTimes(BookmarkBarUtils.TOGGLED_IN_SETTINGS, false, 1)
                        .expectNoRecords(BookmarkBarUtils.TOGGLED_BY_KEYBOARD_SHORTCUT)
                        .build();

        BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                mProfile, false, /* fromKeyboardShortcut= */ false);

        histogramWatcher2.assertExpected();
        assertFalse(BookmarkBarUtils.isDevicePrefShowBookmarksBarEnabled(mProfile));
    }

    @Test
    public void testMetrics_RecordStartUpMetrics_Desktop() {
        mOverrideContextRule.setIsDesktop(true);
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);

        // Case 1: user pref is enabled
        setUserPrefShowBookmarksBar(true);
        var watcher1 =
                newBuilder()
                        .expectBooleanRecordTimes(
                                BookmarkBarUtils.BOOKMARK_BAR_SHOWN_ON_START_UP, true, 1)
                        .expectIntRecord(
                                BookmarkBarUtils.BOOKMARK_BAR_SHOWN_ON_START_UP_REASON,
                                BookmarkBarShownReason.ENABLED_BY_USER_PREF)
                        .build();
        BookmarkBarUtils.recordStartUpMetrics(mActivity, mProfile, false);
        watcher1.assertExpected();

        // Case 2: user pref is disabled
        setUserPrefShowBookmarksBar(false);
        var watcher2 =
                newBuilder()
                        .expectBooleanRecordTimes(
                                BookmarkBarUtils.BOOKMARK_BAR_SHOWN_ON_START_UP, false, 1)
                        .expectIntRecord(
                                BookmarkBarUtils.BOOKMARK_BAR_SHOWN_ON_START_UP_REASON,
                                BookmarkBarShownReason.DISABLED_BY_USER_PREF)
                        .build();
        BookmarkBarUtils.recordStartUpMetrics(mActivity, mProfile, false);
        watcher2.assertExpected();
    }

    @Test
    public void testMetrics_RecordStartUpMetrics_Tablet() {
        mOverrideContextRule.setIsDesktop(false);
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);

        // Case 1: explicit device pref enabled
        BookmarkBarUtils.setDevicePrefShowBookmarksBar(mProfile, true, false);
        var watcher1 =
                newBuilder()
                        .expectBooleanRecordTimes(
                                BookmarkBarUtils.BOOKMARK_BAR_SHOWN_ON_START_UP, true, 1)
                        .expectIntRecord(
                                BookmarkBarUtils.BOOKMARK_BAR_SHOWN_ON_START_UP_REASON,
                                BookmarkBarShownReason.ENABLED_BY_DEVICE_PREF)
                        .build();
        BookmarkBarUtils.recordStartUpMetrics(mActivity, mProfile, false);
        watcher1.assertExpected();

        // Case 2: explicit device pref disabled
        BookmarkBarUtils.setDevicePrefShowBookmarksBar(mProfile, false, false);
        var watcher2 =
                newBuilder()
                        .expectBooleanRecordTimes(
                                BookmarkBarUtils.BOOKMARK_BAR_SHOWN_ON_START_UP, false, 1)
                        .expectIntRecord(
                                BookmarkBarUtils.BOOKMARK_BAR_SHOWN_ON_START_UP_REASON,
                                BookmarkBarShownReason.DISABLED_BY_DEVICE_PREF)
                        .build();
        BookmarkBarUtils.recordStartUpMetrics(mActivity, mProfile, false);
        watcher2.assertExpected();

        // Case 3: default (no explicit user setting)
        clearDevicePrefs();
        var watcher3 =
                newBuilder()
                        .expectNoRecords(BookmarkBarUtils.BOOKMARK_BAR_SHOWN_ON_START_UP)
                        .expectIntRecord(
                                BookmarkBarUtils.BOOKMARK_BAR_SHOWN_ON_START_UP_REASON,
                                BookmarkBarShownReason.DISABLED_BY_FEATURE_PARAM)
                        .build();
        BookmarkBarUtils.recordStartUpMetrics(mActivity, mProfile, false);
        watcher3.assertExpected();
    }

    // ---------------------------------------------------------------------------------------------
    // Group 2: V2 (Tri-State Integers) - Top-level visibility getter/setter, UserPrefs/DevicePrefs.
    // ---------------------------------------------------------------------------------------------

    @Test
    @Features.EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testGetBookmarkBarVisibilityState_Desktop() {
        mOverrideContextRule.setIsDesktop(true);

        // Cases for feature disallowed.
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(false);

        setUserPrefState(BookmarkBarVisibilityState.ALWAYS_SHOW);
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarUtils.getBookmarkBarVisibilityState(mActivity, mProfile, false));

        setUserPrefState(BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP);
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarUtils.getBookmarkBarVisibilityState(mActivity, mProfile, false));

        setUserPrefState(BookmarkBarVisibilityState.ALWAYS_HIDE);
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarUtils.getBookmarkBarVisibilityState(mActivity, mProfile, false));

        // Cases for feature allowed.
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);

        setUserPrefState(BookmarkBarVisibilityState.ALWAYS_SHOW);
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarUtils.getBookmarkBarVisibilityState(mActivity, mProfile, false));

        setUserPrefState(BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP);
        assertEquals(
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarUtils.getBookmarkBarVisibilityState(mActivity, mProfile, false));

        setUserPrefState(BookmarkBarVisibilityState.ALWAYS_HIDE);
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarUtils.getBookmarkBarVisibilityState(mActivity, mProfile, false));
    }

    @Test
    @Features.EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testGetBookmarkBarVisibilityState_Tablet() {
        mOverrideContextRule.setIsDesktop(false);

        // Case: feature disallowed.
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(false);
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarUtils.getBookmarkBarVisibilityState(mActivity, mProfile, false));

        // Case: feature allowed no device pref (default is always hide).
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarUtils.getBookmarkBarVisibilityState(mActivity, mProfile, false));

        // Case: feature allowed explicit device pref
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        assertEquals(
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarUtils.getBookmarkBarVisibilityState(mActivity, mProfile, false));
    }

    @Test
    @Features.EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testGetBookmarkBarVisibilityState_XR() {
        mOverrideContextRule.setIsDesktop(false);
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);
        BookmarkBarUtils.setBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);

        // Case: XR full space mode is enabled.
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarUtils.getBookmarkBarVisibilityState(mActivity, mProfile, true));

        // Case: XR full space mode is disabled.
        assertEquals(
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarUtils.getBookmarkBarVisibilityState(mActivity, mProfile, false));
    }

    @Test
    @Features.EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testMetrics_SetUserPrefsBookmarkBarVisibilityState() {
        mOverrideContextRule.setIsDesktop(true);

        // 1. KEYBOARD_SHORTCUT -> ALWAYS_SHOW
        var watcher1 =
                buildVisibilityStateToggledWatcher(
                        BookmarkBarSettingChangeOrigin.KEYBOARD_SHORTCUT,
                        BookmarkBarVisibilityState.ALWAYS_SHOW);
        BookmarkBarUtils.setUserPrefsBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarSettingChangeOrigin.KEYBOARD_SHORTCUT);
        watcher1.assertExpected();
        verify(mPrefService)
                .setInteger(
                        Pref.BOOKMARK_BAR_VISIBILITY_STATE, BookmarkBarVisibilityState.ALWAYS_SHOW);

        // 2. APPEARANCE_SETTINGS -> ONLY_SHOW_ON_NTP
        var watcher2 =
                buildVisibilityStateToggledWatcher(
                        BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS,
                        BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP);
        BookmarkBarUtils.setUserPrefsBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        watcher2.assertExpected();
        verify(mPrefService)
                .setInteger(
                        Pref.BOOKMARK_BAR_VISIBILITY_STATE,
                        BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP);

        // 3. BOOKMARK_BAR_CONTEXT_MENU -> ALWAYS_HIDE
        var watcher3 =
                buildVisibilityStateToggledWatcher(
                        BookmarkBarSettingChangeOrigin.BOOKMARK_BAR_CONTEXT_MENU,
                        BookmarkBarVisibilityState.ALWAYS_HIDE);
        BookmarkBarUtils.setUserPrefsBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarSettingChangeOrigin.BOOKMARK_BAR_CONTEXT_MENU);
        watcher3.assertExpected();
        verify(mPrefService)
                .setInteger(
                        Pref.BOOKMARK_BAR_VISIBILITY_STATE, BookmarkBarVisibilityState.ALWAYS_HIDE);

        // 4. APP_MENU -> ALWAYS_SHOW
        var watcher4 =
                buildVisibilityStateToggledWatcher(
                        BookmarkBarSettingChangeOrigin.APP_MENU,
                        BookmarkBarVisibilityState.ALWAYS_SHOW);
        BookmarkBarUtils.setUserPrefsBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarSettingChangeOrigin.APP_MENU);
        watcher4.assertExpected();
    }

    @Test
    @Features.EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testMetrics_SetDevicePrefBookmarkBarVisibilityState() {
        mOverrideContextRule.setIsDesktop(false);

        // 1. KEYBOARD_SHORTCUT -> ALWAYS_SHOW
        var watcher1 =
                buildVisibilityStateToggledWatcher(
                        BookmarkBarSettingChangeOrigin.KEYBOARD_SHORTCUT,
                        BookmarkBarVisibilityState.ALWAYS_SHOW);
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarSettingChangeOrigin.KEYBOARD_SHORTCUT);
        watcher1.assertExpected();
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));

        // 2. APPEARANCE_SETTINGS -> ONLY_SHOW_ON_NTP
        var watcher2 =
                buildVisibilityStateToggledWatcher(
                        BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS,
                        BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP);
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        watcher2.assertExpected();
        assertEquals(
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));

        // 3. BOOKMARK_BAR_CONTEXT_MENU -> ALWAYS_HIDE
        var watcher3 =
                buildVisibilityStateToggledWatcher(
                        BookmarkBarSettingChangeOrigin.BOOKMARK_BAR_CONTEXT_MENU,
                        BookmarkBarVisibilityState.ALWAYS_HIDE);
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarSettingChangeOrigin.BOOKMARK_BAR_CONTEXT_MENU);
        watcher3.assertExpected();
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));

        // 4. APP_MENU -> ALWAYS_SHOW
        var watcher4 =
                buildVisibilityStateToggledWatcher(
                        BookmarkBarSettingChangeOrigin.APP_MENU,
                        BookmarkBarVisibilityState.ALWAYS_SHOW);
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarSettingChangeOrigin.APP_MENU);
        watcher4.assertExpected();
        assertEquals(
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));
    }

    @Test
    @Features.EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testIsBookmarkBarVisibleForState_Desktop() {
        mOverrideContextRule.setIsDesktop(true);
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);

        // 1. ALWAYS_SHOW: returns true for both NTP and standard pages.
        setUserPrefState(BookmarkBarVisibilityState.ALWAYS_SHOW);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        assertTrue(BookmarkBarUtils.isBookmarkBarVisibleForState(mActivity, mProfile, false, mTab));
        assertTrue(BookmarkBarUtils.isBookmarkBarVisibleForState(mActivity, mProfile, false, null));

        // 2. ALWAYS_HIDE: returns false for all pages.
        setUserPrefState(BookmarkBarVisibilityState.ALWAYS_HIDE);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        assertFalse(
                BookmarkBarUtils.isBookmarkBarVisibleForState(mActivity, mProfile, false, mTab));

        // 3. ONLY_SHOW_ON_NTP: returns true only on NTP.
        setUserPrefState(BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP);
        assertFalse(
                BookmarkBarUtils.isBookmarkBarVisibleForState(mActivity, mProfile, false, null));
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        assertFalse(
                BookmarkBarUtils.isBookmarkBarVisibleForState(mActivity, mProfile, false, mTab));
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        assertTrue(BookmarkBarUtils.isBookmarkBarVisibleForState(mActivity, mProfile, false, mTab));
    }

    @Test
    @Features.EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testIsBookmarkBarVisibleForState_Tablet() {
        mOverrideContextRule.setIsDesktop(false);
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);

        // 1. ALWAYS_SHOW on tablet.
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        assertTrue(BookmarkBarUtils.isBookmarkBarVisibleForState(mActivity, mProfile, false, mTab));
        assertTrue(BookmarkBarUtils.isBookmarkBarVisibleForState(mActivity, mProfile, false, null));

        // 2. ALWAYS_HIDE on tablet.
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        assertFalse(
                BookmarkBarUtils.isBookmarkBarVisibleForState(mActivity, mProfile, false, mTab));

        // 3. ONLY_SHOW_ON_NTP on tablet.
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        assertFalse(
                BookmarkBarUtils.isBookmarkBarVisibleForState(mActivity, mProfile, false, null));
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        assertFalse(
                BookmarkBarUtils.isBookmarkBarVisibleForState(mActivity, mProfile, false, mTab));
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        assertTrue(BookmarkBarUtils.isBookmarkBarVisibleForState(mActivity, mProfile, false, mTab));
    }

    @Test
    @Features.EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testMetrics_RecordStartUpMetricsForVisibilityState_Desktop() {
        mOverrideContextRule.setIsDesktop(true);

        // 1. ALWAYS_SHOW: Verifies that even if activity is incompatible for testing, the
        // underlying user preference is recorded on startup.
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(false);
        setUserPrefState(BookmarkBarVisibilityState.ALWAYS_SHOW);
        var watcher1 =
                newBuilder()
                        .expectIntRecord(
                                BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP,
                                BookmarkBarVisibilityState.ALWAYS_SHOW)
                        .expectIntRecord(
                                BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP_REASON,
                                BookmarkBarVisibilityStateOnStartUpReason.ALWAYS_SHOW_BY_USER_PREF)
                        .build();
        BookmarkBarUtils.recordStartUpMetricsForVisibilityState(mProfile);
        watcher1.assertExpected();

        // 2. ONLY_SHOW_ON_NTP
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);
        setUserPrefState(BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP);
        var watcher2 =
                newBuilder()
                        .expectIntRecord(
                                BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP,
                                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP)
                        .expectIntRecord(
                                BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP_REASON,
                                BookmarkBarVisibilityStateOnStartUpReason
                                        .ONLY_SHOW_ON_NTP_BY_USER_PREF)
                        .build();
        BookmarkBarUtils.recordStartUpMetricsForVisibilityState(mProfile);
        watcher2.assertExpected();

        // 3. ALWAYS_HIDE
        setUserPrefState(BookmarkBarVisibilityState.ALWAYS_HIDE);
        var watcher3 =
                newBuilder()
                        .expectIntRecord(
                                BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP,
                                BookmarkBarVisibilityState.ALWAYS_HIDE)
                        .expectIntRecord(
                                BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP_REASON,
                                BookmarkBarVisibilityStateOnStartUpReason.ALWAYS_HIDE_BY_USER_PREF)
                        .build();
        BookmarkBarUtils.recordStartUpMetricsForVisibilityState(mProfile);
        watcher3.assertExpected();
    }

    @Test
    @Features.EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testMetrics_RecordStartUpMetricsForVisibilityState_Tablet() {
        mOverrideContextRule.setIsDesktop(false);

        // 1. Explicit ALWAYS_SHOW: Verifies that even if activity is incompatible, the device
        // setting is recorded directly.
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(false);
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        var watcher1 =
                newBuilder()
                        .expectIntRecord(
                                BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP,
                                BookmarkBarVisibilityState.ALWAYS_SHOW)
                        .expectIntRecord(
                                BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP_REASON,
                                BookmarkBarVisibilityStateOnStartUpReason
                                        .ALWAYS_SHOW_BY_DEVICE_PREF)
                        .build();
        BookmarkBarUtils.recordStartUpMetricsForVisibilityState(mProfile);
        watcher1.assertExpected();

        // 2. Explicit ONLY_SHOW_ON_NTP
        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(true);
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        var watcher2 =
                newBuilder()
                        .expectIntRecord(
                                BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP,
                                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP)
                        .expectIntRecord(
                                BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP_REASON,
                                BookmarkBarVisibilityStateOnStartUpReason
                                        .ONLY_SHOW_ON_NTP_BY_DEVICE_PREF)
                        .build();
        BookmarkBarUtils.recordStartUpMetricsForVisibilityState(mProfile);
        watcher2.assertExpected();

        // 3. Explicit ALWAYS_HIDE
        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                mProfile,
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
        var watcher3 =
                newBuilder()
                        .expectIntRecord(
                                BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP,
                                BookmarkBarVisibilityState.ALWAYS_HIDE)
                        .expectIntRecord(
                                BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP_REASON,
                                BookmarkBarVisibilityStateOnStartUpReason
                                        .ALWAYS_HIDE_BY_DEVICE_PREF)
                        .build();
        BookmarkBarUtils.recordStartUpMetricsForVisibilityState(mProfile);
        watcher3.assertExpected();

        // 4. Default device state (no explicit setting)
        clearDevicePrefs();
        var watcher4 =
                newBuilder()
                        .expectNoRecords(BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP)
                        .expectIntRecord(
                                BookmarkBarUtils.VISIBILITY_STATE_ON_START_UP_REASON,
                                BookmarkBarVisibilityStateOnStartUpReason.DEFAULT_DEVICE_VALUE)
                        .build();
        BookmarkBarUtils.recordStartUpMetricsForVisibilityState(mProfile);
        watcher4.assertExpected();
    }

    @Test
    public void testGetClickModifier() {
        assertEquals(
                BookmarkBarClickModifier.MIDDLE_CLICK,
                BookmarkBarUtils.getClickModifier(
                        /* isCtrlPressed= */ false,
                        /* isShiftPressed= */ false,
                        /* isMiddleClick= */ true));
        assertEquals(
                BookmarkBarClickModifier.MIDDLE_CLICK,
                BookmarkBarUtils.getClickModifier(
                        /* isCtrlPressed= */ true,
                        /* isShiftPressed= */ false,
                        /* isMiddleClick= */ true));
        assertEquals(
                BookmarkBarClickModifier.MIDDLE_CLICK,
                BookmarkBarUtils.getClickModifier(
                        /* isCtrlPressed= */ true,
                        /* isShiftPressed= */ true,
                        /* isMiddleClick= */ true));
        assertEquals(
                BookmarkBarClickModifier.CTRL,
                BookmarkBarUtils.getClickModifier(
                        /* isCtrlPressed= */ true,
                        /* isShiftPressed= */ false,
                        /* isMiddleClick= */ false));
        assertEquals(
                BookmarkBarClickModifier.CTRL,
                BookmarkBarUtils.getClickModifier(
                        /* isCtrlPressed= */ true,
                        /* isShiftPressed= */ true,
                        /* isMiddleClick= */ false));
        assertEquals(
                BookmarkBarClickModifier.SHIFT,
                BookmarkBarUtils.getClickModifier(
                        /* isCtrlPressed= */ false,
                        /* isShiftPressed= */ true,
                        /* isMiddleClick= */ false));
        assertEquals(
                BookmarkBarClickModifier.NO_MODIFIER,
                BookmarkBarUtils.getClickModifier(
                        /* isCtrlPressed= */ false,
                        /* isShiftPressed= */ false,
                        /* isMiddleClick= */ false));
    }

    @Test
    public void testRecordClickModifier() {
        var watcher =
                newBuilder()
                        .expectIntRecord(
                                BookmarkBarUtils.BOOKMARK_BAR_CLICK_MODIFIER,
                                BookmarkBarClickModifier.CTRL)
                        .expectIntRecord(
                                BookmarkBarUtils.BOOKMARK_BAR_CLICK_MODIFIER,
                                BookmarkBarClickModifier.SHIFT)
                        .expectIntRecord(
                                BookmarkBarUtils.BOOKMARK_BAR_CLICK_MODIFIER,
                                BookmarkBarClickModifier.MIDDLE_CLICK)
                        .expectIntRecord(
                                BookmarkBarUtils.BOOKMARK_BAR_CLICK_MODIFIER,
                                BookmarkBarClickModifier.NO_MODIFIER)
                        .build();

        BookmarkBarUtils.recordClickModifier(
                /* isCtrlPressed= */ true, /* isShiftPressed= */ false, /* isMiddleClick= */ false);
        BookmarkBarUtils.recordClickModifier(
                /* isCtrlPressed= */ false, /* isShiftPressed= */ true, /* isMiddleClick= */ false);
        BookmarkBarUtils.recordClickModifier(
                /* isCtrlPressed= */ false, /* isShiftPressed= */ false, /* isMiddleClick= */ true);
        BookmarkBarUtils.recordClickModifier(
                /* isCtrlPressed= */ false,
                /* isShiftPressed= */ false,
                /* isMiddleClick= */ false);

        watcher.assertExpected();
    }
}
