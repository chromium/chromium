// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.appearance.settings;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.mockito.Mockito.anyBoolean;
import static org.mockito.Mockito.anyInt;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.appearance.settings.AppearanceSettingsFragment.PREF_ADDRESS_BAR;
import static org.chromium.chrome.browser.appearance.settings.AppearanceSettingsFragment.PREF_BOOKMARK_BAR;
import static org.chromium.chrome.browser.appearance.settings.AppearanceSettingsFragment.PREF_BOOKMARK_BAR_SWITCH;
import static org.chromium.chrome.browser.appearance.settings.AppearanceSettingsFragment.PREF_BOTTOM_BAR_SWITCH;
import static org.chromium.chrome.browser.appearance.settings.AppearanceSettingsFragment.PREF_GLIC_BOTTOM_BAR_BUTTON_SWITCH;
import static org.chromium.chrome.browser.appearance.settings.AppearanceSettingsFragment.PREF_HOMEPAGE;
import static org.chromium.chrome.browser.appearance.settings.AppearanceSettingsFragment.PREF_TAB_POSITION;
import static org.chromium.chrome.browser.appearance.settings.AppearanceSettingsFragment.PREF_TOOLBAR_SHORTCUT;
import static org.chromium.chrome.browser.appearance.settings.AppearanceSettingsFragment.PREF_UI_THEME;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.HOMEPAGE_ENABLED;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.TOOLBAR_TOP_ANCHORED;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.UI_THEME_SETTING;
import static org.chromium.chrome.browser.preferences.ProfilePreferenceKeys.VERTICAL_TABS_ENABLED;
import static org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant.NEW_TAB;
import static org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant.NONE;

import androidx.preference.Preference;
import androidx.test.annotation.UiThreadTest;
import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.AfterClass;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.stubbing.Answer;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarSettingChangeOrigin;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicEnablingJni;
import org.chromium.chrome.browser.homepage.HomepageManager;
import org.chromium.chrome.browser.homepage.settings.HomepageSettings;
import org.chromium.chrome.browser.night_mode.NightModeUtils;
import org.chromium.chrome.browser.night_mode.ThemeType;
import org.chromium.chrome.browser.night_mode.settings.ThemeSettingsFragment;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.preferences.ProfilePreferenceKeys;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.toolbar.ToolbarPositionController.ToolbarPositionAndSource;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarStatePredictor;
import org.chromium.chrome.browser.toolbar.adaptive.settings.AdaptiveToolbarSettingsFragment;
import org.chromium.chrome.browser.toolbar.settings.AddressBarPreference;
import org.chromium.chrome.browser.toolbar.settings.AddressBarSettingsFragment;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.components.bookmarks.BookmarkBarVisibilityState;
import org.chromium.components.browser_ui.settings.BlankUiTestActivitySettingsTestRule;
import org.chromium.components.browser_ui.settings.ChromeSwitchPreference;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.prefs.PrefChangeRegistrar.PrefObserver;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.ui.base.DeviceFormFactor;

import java.util.HashSet;
import java.util.Set;

/** Tests for {@link AppearanceSettingsFragment}. */
@Batch(Batch.PER_CLASS)
@RunWith(ChromeJUnit4ClassRunner.class)
public class AppearanceSettingsFragmentTest {

    @Rule
    public final BlankUiTestActivitySettingsTestRule mSettingsTestRule =
            new BlankUiTestActivitySettingsTestRule();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private GlicEnabling.Natives mGlicEnablingJni;
    @Mock private Profile mProfile;
    @Mock private SettingsIndexData mIndexData;
    @Mock private UserPrefs.Natives mUserPrefsJni;
    @Mock private Tracker mTracker;

    private final PrefService mPrefService = spy(PrefService.createForTesting());

    private Set<PrefObserver> mBookmarkBarSettingObserverCache;
    private SettableNonNullObservableSupplier<Boolean> mBookmarkBarSettingSupplier;
    private SettableNonNullObservableSupplier<Integer> mBookmarkBarVisibilityStateSupplier;
    private boolean mBottomBarGlicButtonEnabled;
    private AppearanceSettingsFragment mSettings;
    private UserActionTester mUserActionTester;

    @Before
    @UiThreadTest
    public void setUp() {
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
        mUserActionTester = new UserActionTester();

        // Set up mocks.
        TrackerFactory.setTrackerForTests(mTracker);
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        when(mUserPrefsJni.get(mProfile)).thenReturn(mPrefService);

        // Set up natives.
        GlicEnablingJni.setInstanceForTesting(mGlicEnablingJni);
        UserPrefsJni.setInstanceForTesting(mUserPrefsJni);

        // Cache bookmark bar setting observers.
        mBookmarkBarSettingObserverCache = new HashSet<>();

        // Update bookmark bar setting and notify observers when supplier changes.
        mBookmarkBarSettingSupplier = ObservableSuppliers.createNonNull(false);
        mBookmarkBarSettingSupplier.addSyncObserverAndPostIfNonNull(
                enabled -> {
                    BookmarkBarUtils.setSettingEnabledForTesting(enabled);
                    // Safely call onPreferenceChange only on non-null observers (since tablets
                    // don't call #initBookmarkBarPrefForUserPrefs).
                    mBookmarkBarSettingObserverCache.stream()
                            .filter(observer -> observer != null)
                            .forEach(PrefObserver::onPreferenceChange);
                });

        // Update supplier when bookmark bar setting changes.
        doAnswer(runCallbackWithValueAtIndex(mBookmarkBarSettingSupplier::set, 1))
                .when(mPrefService)
                .setBoolean(eq(Pref.SHOW_BOOKMARK_BAR), anyBoolean());

        // Update bookmark bar visibility state setting and notify observers when supplier changes.
        mBookmarkBarVisibilityStateSupplier =
                ObservableSuppliers.createNonNull(BookmarkBarVisibilityState.ALWAYS_HIDE);
        mBookmarkBarVisibilityStateSupplier.addSyncObserverAndPostIfNonNull(
                state -> {
                    mBookmarkBarSettingObserverCache.stream()
                            .filter(observer -> observer != null)
                            .forEach(PrefObserver::onPreferenceChange);
                });

        // Update supplier when bookmark bar visibility state changes.
        doAnswer(runCallbackWithValueAtIndex(mBookmarkBarVisibilityStateSupplier::set, 1))
                .when(mPrefService)
                .setInteger(eq(Pref.BOOKMARK_BAR_VISIBILITY_STATE), anyInt());

        doAnswer(i -> mBookmarkBarVisibilityStateSupplier.get())
                .when(mPrefService)
                .getInteger(eq(Pref.BOOKMARK_BAR_VISIBILITY_STATE));

        // Back the bottom bar GLIC button pref with a field, starting from its registered default.
        mBottomBarGlicButtonEnabled = true;
        doAnswer(i -> mBottomBarGlicButtonEnabled)
                .when(mPrefService)
                .getBoolean(eq(Pref.BOTTOM_BAR_GLIC_BUTTON_ENABLED));
        doAnswer(i -> mBottomBarGlicButtonEnabled = i.getArgument(1))
                .when(mPrefService)
                .setBoolean(eq(Pref.BOTTOM_BAR_GLIC_BUTTON_ENABLED), anyBoolean());
    }

    @After
    @UiThreadTest
    public void tearDownPerTest() {
        mUserActionTester.tearDown();
        ProfileSharedPreferences.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                .removeKey(VERTICAL_TABS_ENABLED);
        ProfileSharedPreferences.get(mProfile).removeKey(ProfilePreferenceKeys.BOTTOM_BAR_ENABLED);
        AddressBarPreference.setToolbarPositionAndSource(ToolbarPositionAndSource.TOP_SETTINGS);
        ChromeSharedPreferences.getInstance().removeKey(TOOLBAR_TOP_ANCHORED);
        ChromeSharedPreferences.getInstance().removeKey(HOMEPAGE_ENABLED);
    }

    @AfterClass
    public static void tearDown() {
        GlicEnablingJni.setInstanceForTesting(null);
        UserPrefsJni.setInstanceForTesting(null);
    }

    @Test
    @SmallTest
    public void testSettingsAppearanceOpenedEventSent() {
        launchSettings();
        verify(mTracker).notifyEvent(EventConstants.SETTINGS_APPEARANCE_OPENED);
    }

    @Test
    @SmallTest
    public void testBookmarkBarPreferenceIsAbsentWhenDisabled() {
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(false);
        launchSettings();
        Assert.assertNull(mSettings.findPreference(PREF_BOOKMARK_BAR));
        Assert.assertNull(mSettings.findPreference(PREF_BOOKMARK_BAR_SWITCH));
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testBookmarkBarPreferenceIsPresentWhenEnabled_FlagDisabled() {
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);
        launchSettings();
        assertSwitchExists(PREF_BOOKMARK_BAR_SWITCH);
        Assert.assertNull(mSettings.findPreference(PREF_BOOKMARK_BAR));
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testBookmarkBarPreferenceIsPresentWhenEnabled_FlagEnabled()
            throws ClassNotFoundException {
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);
        launchSettings();
        assertSettingsExists(PREF_BOOKMARK_BAR, BookmarkBarSettingsFragment.class);
        Assert.assertNull(mSettings.findPreference(PREF_BOOKMARK_BAR_SWITCH));
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    @Restriction(DeviceFormFactor.DESKTOP)
    public void testBookmarkBarPreferenceSummary_Desktop() throws ClassNotFoundException {
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mBookmarkBarVisibilityStateSupplier.set(
                                BookmarkBarVisibilityState.ALWAYS_SHOW));
        launchSettings();

        final var bookmarkBarPref =
                assertSettingsExists(PREF_BOOKMARK_BAR, BookmarkBarSettingsFragment.class);
        final var context = mSettings.getContext();
        Assert.assertEquals(
                context.getString(R.string.bookmark_bar_setting_always_show),
                bookmarkBarPref.getSummary());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mBookmarkBarVisibilityStateSupplier.set(
                                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP));
        Assert.assertEquals(
                context.getString(R.string.bookmark_bar_setting_only_show_bookmarks_bar_on_ntp),
                bookmarkBarPref.getSummary());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mBookmarkBarVisibilityStateSupplier.set(
                                BookmarkBarVisibilityState.ALWAYS_HIDE));
        Assert.assertEquals(
                context.getString(R.string.bookmark_bar_setting_always_hide),
                bookmarkBarPref.getSummary());
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void testBookmarkBarPreferenceSummary_NonDesktop() throws ClassNotFoundException {
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                            mProfile,
                            BookmarkBarVisibilityState.ALWAYS_SHOW,
                            BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
                });
        launchSettings();

        final var bookmarkBarPref =
                assertSettingsExists(PREF_BOOKMARK_BAR, BookmarkBarSettingsFragment.class);
        final var context = mSettings.getContext();
        Assert.assertEquals(
                context.getString(R.string.bookmark_bar_setting_always_show),
                bookmarkBarPref.getSummary());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                            mProfile,
                            BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                            BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
                });
        Assert.assertEquals(
                context.getString(R.string.bookmark_bar_setting_only_show_bookmarks_bar_on_ntp),
                bookmarkBarPref.getSummary());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                            mProfile,
                            BookmarkBarVisibilityState.ALWAYS_HIDE,
                            BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
                });
        Assert.assertEquals(
                context.getString(R.string.bookmark_bar_setting_always_hide),
                bookmarkBarPref.getSummary());
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.DESKTOP)
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testBookmarkBarPreferenceUpdatesSettingWhenChanged_Desktop() {
        ThreadUtils.runOnUiThreadBlocking(() -> mBookmarkBarSettingSupplier.set(true));
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);
        launchSettings();

        final var bookmarkBarPref = assertSwitchExists(PREF_BOOKMARK_BAR_SWITCH);
        Assert.assertTrue(bookmarkBarPref.isChecked());

        ThreadUtils.runOnUiThreadBlocking(bookmarkBarPref::performClick);
        Assert.assertFalse(bookmarkBarPref.isChecked());
        Assert.assertFalse(mBookmarkBarSettingSupplier.get());

        ThreadUtils.runOnUiThreadBlocking(bookmarkBarPref::performClick);
        Assert.assertTrue(bookmarkBarPref.isChecked());
        Assert.assertTrue(mBookmarkBarSettingSupplier.get());
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.DESKTOP)
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testBookmarkBarPreferenceIsUpdatedWhenSettingChanges_Desktop() {
        ThreadUtils.runOnUiThreadBlocking(() -> mBookmarkBarSettingSupplier.set(true));
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);
        launchSettings();

        final var bookmarkBarPref = assertSwitchExists(PREF_BOOKMARK_BAR_SWITCH);
        Assert.assertTrue(bookmarkBarPref.isChecked());

        ThreadUtils.runOnUiThreadBlocking(() -> mBookmarkBarSettingSupplier.set(false));
        Assert.assertFalse(bookmarkBarPref.isChecked());

        ThreadUtils.runOnUiThreadBlocking(() -> mBookmarkBarSettingSupplier.set(true));
        Assert.assertTrue(bookmarkBarPref.isChecked());
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testBookmarkBarPreferenceUpdatesSettingWhenChanged_NonDesktop() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                            mProfile, true, /* fromKeyboardShortcut= */ false);
                });
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);
        launchSettings();

        final var bookmarkBarPref = assertSwitchExists(PREF_BOOKMARK_BAR_SWITCH);
        Assert.assertTrue(bookmarkBarPref.isChecked());

        ThreadUtils.runOnUiThreadBlocking(bookmarkBarPref::performClick);
        Assert.assertFalse(bookmarkBarPref.isChecked());
        Assert.assertFalse(BookmarkBarUtils.isDevicePrefShowBookmarksBarEnabled(mProfile));
        Assert.assertTrue(BookmarkBarUtils.hasUserSetDevicePrefShowBookmarksBar(mProfile));

        ThreadUtils.runOnUiThreadBlocking(bookmarkBarPref::performClick);
        Assert.assertTrue(bookmarkBarPref.isChecked());
        Assert.assertTrue(BookmarkBarUtils.isDevicePrefShowBookmarksBarEnabled(mProfile));
        Assert.assertTrue(BookmarkBarUtils.hasUserSetDevicePrefShowBookmarksBar(mProfile));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testBookmarkBarPreferenceIsUpdatedWhenSettingChanges_NonDesktop() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                            mProfile, true, /* fromKeyboardShortcut= */ false);
                });

        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);
        launchSettings();

        final var bookmarkBarPref = assertSwitchExists(PREF_BOOKMARK_BAR_SWITCH);
        Assert.assertTrue(bookmarkBarPref.isChecked());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                                mProfile, false, /* fromKeyboardShortcut= */ true));
        Assert.assertFalse(bookmarkBarPref.isChecked());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                                mProfile, true, /* fromKeyboardShortcut= */ false));
        Assert.assertTrue(bookmarkBarPref.isChecked());
    }

    @Test
    @SmallTest
    public void testToolbarShortcutPreferenceIsAbsentWhenDisabled() {
        AdaptiveToolbarStatePredictor.setToolbarStateForTesting(NONE);
        launchSettings();
        Assert.assertNull(mSettings.findPreference(PREF_TOOLBAR_SHORTCUT));
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testToolbarShortcutPreferenceIsPresentWhenEnabled() throws ClassNotFoundException {
        AdaptiveToolbarStatePredictor.setToolbarStateForTesting(NEW_TAB);
        launchSettings();
        Preference pref =
                assertSettingsExists(PREF_TOOLBAR_SHORTCUT, AdaptiveToolbarSettingsFragment.class);
        assertEquals(mSettings.getString(R.string.toolbar_shortcut), pref.getTitle());
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testToolbarShortcutPreferenceTitleWhenMoveParamEnabled()
            throws ClassNotFoundException {
        AdaptiveToolbarStatePredictor.setToolbarStateForTesting(NEW_TAB);
        launchSettings();
        Preference pref =
                assertSettingsExists(PREF_TOOLBAR_SHORTCUT, AdaptiveToolbarSettingsFragment.class);
        assertEquals(mSettings.getString(R.string.address_bar_shortcut), pref.getTitle());
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR + ":move_toolbar_settings_to_appearance/false")
    public void testToolbarShortcutPreferenceTitleWhenMoveParamDisabled()
            throws ClassNotFoundException {
        AdaptiveToolbarStatePredictor.setToolbarStateForTesting(NEW_TAB);
        launchSettings();
        Preference pref =
                assertSettingsExists(PREF_TOOLBAR_SHORTCUT, AdaptiveToolbarSettingsFragment.class);
        assertEquals(mSettings.getString(R.string.toolbar_shortcut), pref.getTitle());
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testTabPositionPreferenceIsAbsentWhenDisabled() {
        launchSettings();
        assertNull(mSettings.findPreference(PREF_TAB_POSITION));
    }

    @Test
    @SmallTest
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testTabPositionPreferenceIsPresent() throws ClassNotFoundException {
        VerticalTabUtils.setIsVerticalTabsEligibleForTesting(true);
        launchSettings();

        final var tabPositionPref =
                assertSettingsExists(PREF_TAB_POSITION, TabPositionSettingsFragment.class);
        final var context = mSettings.getContext();
        assertEquals(
                context.getString(R.string.tab_position_horizontal), tabPositionPref.getSummary());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        ProfileSharedPreferences.getForProfileToken(
                                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                                .writeBoolean(VERTICAL_TABS_ENABLED, true));
        assertEquals(
                context.getString(R.string.tab_position_vertical), tabPositionPref.getSummary());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        ProfileSharedPreferences.getForProfileToken(
                                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                                .writeBoolean(VERTICAL_TABS_ENABLED, false));
        assertEquals(
                context.getString(R.string.tab_position_horizontal), tabPositionPref.getSummary());
    }

    @Test
    @SmallTest
    public void testUiThemePreference() throws ClassNotFoundException {
        launchSettings();

        final var uiThemePref = assertSettingsExists(PREF_UI_THEME, ThemeSettingsFragment.class);

        final var context = mSettings.getContext();
        Assert.assertEquals(
                NightModeUtils.getThemeSettingTitle(context, NightModeUtils.getThemeSetting()),
                uiThemePref.getSummary());

        final var prefs = ChromeSharedPreferences.getInstance();
        for (int theme = 0; theme < ThemeType.NUM_ENTRIES; theme++) {
            ThreadUtils.runOnUiThreadBlocking(mSettings::onPause);
            ThreadUtils.runOnUiThreadBlocking(mSettings::onStop);
            prefs.writeInt(UI_THEME_SETTING, theme);
            ThreadUtils.runOnUiThreadBlocking(mSettings::onStart);
            ThreadUtils.runOnUiThreadBlocking(mSettings::onResume);
            Assert.assertEquals(
                    NightModeUtils.getThemeSettingTitle(context, theme), uiThemePref.getSummary());
        }
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testBottomBarPreferenceIsAbsentWhenNotEligible() {
        launchSettings();
        assertNull(mSettings.findPreference(PREF_BOTTOM_BAR_SWITCH));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testBottomBarPreferenceIsAbsentOnTablet() {
        launchSettings();
        assertNull(mSettings.findPreference(PREF_BOTTOM_BAR_SWITCH));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR + ":show_settings_toggle/false")
    public void testBottomBarPreferenceIsAbsentWhenToggleParamOff() {
        launchSettings();
        assertNull(mSettings.findPreference(PREF_BOTTOM_BAR_SWITCH));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testBottomBarPreferenceIsPresentWhenEligible() {
        launchSettings();
        final var bottomBarSwitch = assertSwitchExists(PREF_BOTTOM_BAR_SWITCH);
        Assert.assertTrue(bottomBarSwitch.isChecked());
        Assert.assertEquals(0, mUserActionTester.getActionCount("Settings.BottomBar.Enabled"));
        Assert.assertEquals(0, mUserActionTester.getActionCount("Settings.BottomBar.Disabled"));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testBottomBarPreferenceReflectsPref() {
        BottomBarConfigUtils.setBottomBarUserEnabled(mProfile, false);
        launchSettings();
        Assert.assertFalse(assertSwitchExists(PREF_BOTTOM_BAR_SWITCH).isChecked());
        Assert.assertEquals(0, mUserActionTester.getActionCount("Settings.BottomBar.Enabled"));
        Assert.assertEquals(0, mUserActionTester.getActionCount("Settings.BottomBar.Disabled"));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testBottomBarPreferenceTurnsOff() {
        launchSettings();
        final var bottomBarSwitch = assertSwitchExists(PREF_BOTTOM_BAR_SWITCH);

        ThreadUtils.runOnUiThreadBlocking(bottomBarSwitch::performClick);

        Assert.assertFalse(bottomBarSwitch.isChecked());
        Assert.assertFalse(BottomBarConfigUtils.isBottomBarUserEnabled(mProfile));
        Assert.assertEquals(0, mUserActionTester.getActionCount("Settings.BottomBar.Enabled"));
        Assert.assertEquals(1, mUserActionTester.getActionCount("Settings.BottomBar.Disabled"));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testBottomBarPreferenceTurnsOn() {
        BottomBarConfigUtils.setBottomBarUserEnabled(mProfile, false);
        launchSettings();
        final var bottomBarSwitch = assertSwitchExists(PREF_BOTTOM_BAR_SWITCH);

        ThreadUtils.runOnUiThreadBlocking(bottomBarSwitch::performClick);

        Assert.assertTrue(bottomBarSwitch.isChecked());
        Assert.assertTrue(BottomBarConfigUtils.isBottomBarUserEnabled(mProfile));
        Assert.assertEquals(1, mUserActionTester.getActionCount("Settings.BottomBar.Enabled"));
        Assert.assertEquals(0, mUserActionTester.getActionCount("Settings.BottomBar.Disabled"));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testGlicBottomBarButtonPreferenceIsAbsentWhenNotOffered() {
        launchSettings();
        assertNull(mSettings.findPreference(PREF_GLIC_BOTTOM_BAR_BUTTON_SWITCH));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR + ":move_toolbar_settings_to_appearance/false")
    public void testGlicBottomBarButtonPreferenceIsAbsentWhenMoveParamOff() {
        offerGlicBottomBarButton();
        launchSettings();
        assertNull(mSettings.findPreference(PREF_GLIC_BOTTOM_BAR_BUTTON_SWITCH));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testGlicBottomBarButtonPreferenceIsPresentWhenOffered() {
        offerGlicBottomBarButton();
        launchSettings();
        final var glicSwitch = assertSwitchExists(PREF_GLIC_BOTTOM_BAR_BUTTON_SWITCH);
        Assert.assertTrue(glicSwitch.isVisible());
        Assert.assertTrue(glicSwitch.isEnabled());
        Assert.assertTrue(glicSwitch.isChecked());
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testGlicBottomBarButtonPreferenceTurnsOff() {
        offerGlicBottomBarButton();
        launchSettings();
        final var glicSwitch = assertSwitchExists(PREF_GLIC_BOTTOM_BAR_BUTTON_SWITCH);

        ThreadUtils.runOnUiThreadBlocking(glicSwitch::performClick);

        Assert.assertFalse(BottomBarConfigUtils.isGlicButtonEnabled(mProfile));
        Assert.assertEquals(
                1, mUserActionTester.getActionCount("Glic.Settings.BottomBarGlicButton.Disabled"));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testGlicBottomBarButtonPreferenceHidesWhenBottomBarTurnsOff() {
        offerGlicBottomBarButton();
        launchSettings();
        final var bottomBarSwitch = assertSwitchExists(PREF_BOTTOM_BAR_SWITCH);

        ThreadUtils.runOnUiThreadBlocking(bottomBarSwitch::performClick);

        Assert.assertFalse(assertSwitchExists(PREF_GLIC_BOTTOM_BAR_BUTTON_SWITCH).isVisible());
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testGlicBottomBarButtonPreferenceShowsWhenBottomBarTurnsOn() {
        when(mGlicEnablingJni.isEnabledForProfile(mProfile)).thenReturn(true);
        BottomBarConfigUtils.setBottomBarUserEnabled(mProfile, false);
        launchSettings();

        ThreadUtils.runOnUiThreadBlocking(assertSwitchExists(PREF_BOTTOM_BAR_SWITCH)::performClick);

        Assert.assertTrue(assertSwitchExists(PREF_GLIC_BOTTOM_BAR_BUTTON_SWITCH).isVisible());
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testGlicBottomBarButtonPreferenceDisabledByPolicy() {
        when(mGlicEnablingJni.isDisabledByPolicy(mProfile)).thenReturn(true);
        when(mGlicEnablingJni.shouldShowSettingsPage(mProfile)).thenReturn(true);
        launchSettings();
        final var glicSwitch = assertSwitchExists(PREF_GLIC_BOTTOM_BAR_BUTTON_SWITCH);
        Assert.assertFalse(glicSwitch.isEnabled());
        Assert.assertFalse(glicSwitch.isChecked());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testSearchIndex_GlicBottomBarButtonNotOffered() {
        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                ContextUtils.getApplicationContext(), mIndexData, mProfile);
        verify(mIndexData)
                .removeEntryForKey(
                        AppearanceSettingsFragment.class.getName(),
                        PREF_GLIC_BOTTOM_BAR_BUTTON_SWITCH);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testSearchIndex_GlicBottomBarButtonOffered() {
        offerGlicBottomBarButton();
        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                ContextUtils.getApplicationContext(), mIndexData, mProfile);
        verify(mIndexData, never())
                .removeEntryForKey(
                        AppearanceSettingsFragment.class.getName(),
                        PREF_GLIC_BOTTOM_BAR_BUTTON_SWITCH);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testSearchIndex_GlicBottomBarButtonOffered_BottomBarOff() {
        offerGlicBottomBarButton();
        BottomBarConfigUtils.setBottomBarUserEnabled(mProfile, false);
        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                ContextUtils.getApplicationContext(), mIndexData, mProfile);
        verify(mIndexData)
                .removeEntryForKey(
                        AppearanceSettingsFragment.class.getName(),
                        PREF_GLIC_BOTTOM_BAR_BUTTON_SWITCH);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testSearchIndex_BottomBarNotEligible() {
        var context = ContextUtils.getApplicationContext();
        String prefFragment = AppearanceSettingsFragment.class.getName();

        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                context, mIndexData, mProfile);

        verify(mIndexData).removeEntryForKey(prefFragment, PREF_BOTTOM_BAR_SWITCH);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testSearchIndex_BottomBarOnTablet() {
        var context = ContextUtils.getApplicationContext();
        String prefFragment = AppearanceSettingsFragment.class.getName();

        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                context, mIndexData, mProfile);

        verify(mIndexData).removeEntryForKey(prefFragment, PREF_BOTTOM_BAR_SWITCH);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR + ":show_settings_toggle/false")
    public void testSearchIndex_BottomBarToggleParamOff() {
        var context = ContextUtils.getApplicationContext();
        String prefFragment = AppearanceSettingsFragment.class.getName();

        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                context, mIndexData, mProfile);

        verify(mIndexData).removeEntryForKey(prefFragment, PREF_BOTTOM_BAR_SWITCH);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testSearchIndex_BottomBarEligible() {
        var context = ContextUtils.getApplicationContext();
        String prefFragment = AppearanceSettingsFragment.class.getName();

        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                context, mIndexData, mProfile);

        verify(mIndexData, never()).removeEntryForKey(prefFragment, PREF_BOTTOM_BAR_SWITCH);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testSearchIndex_BookmarkBarNotCompatible() {
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(false);
        SettingsIndexData indexData = mock(SettingsIndexData.class);
        var context = ContextUtils.getApplicationContext();
        String prefFragment = AppearanceSettingsFragment.class.getName();

        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                context, indexData, mProfile);

        verify(indexData).removeEntryForKey(prefFragment, PREF_BOOKMARK_BAR);
        verify(indexData).removeEntryForKey(prefFragment, PREF_BOOKMARK_BAR_SWITCH);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testSearchIndex_BookmarkBarCompatible_SubpageEnabled() {
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);
        SettingsIndexData indexData = mock(SettingsIndexData.class);
        var context = ContextUtils.getApplicationContext();
        String prefFragment = AppearanceSettingsFragment.class.getName();

        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                context, indexData, mProfile);

        verify(indexData).removeEntryForKey(prefFragment, PREF_BOOKMARK_BAR_SWITCH);
        verify(indexData, never()).removeEntryForKey(prefFragment, PREF_BOOKMARK_BAR);
        verify(indexData)
                .updateEntrySummaryForKey(
                        prefFragment, PREF_BOOKMARK_BAR, R.string.bookmark_bar_setting_always_hide);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testSearchIndex_BookmarkBarCompatible_SubpageDisabled() {
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);
        SettingsIndexData indexData = mock(SettingsIndexData.class);
        var context = ContextUtils.getApplicationContext();
        String prefFragment = AppearanceSettingsFragment.class.getName();

        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                context, indexData, mProfile);

        verify(indexData).removeEntryForKey(prefFragment, PREF_BOOKMARK_BAR);
        verify(indexData, never()).removeEntryForKey(prefFragment, PREF_BOOKMARK_BAR_SWITCH);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testSearchIndex_TabPositionNotEligible() {
        var context = ContextUtils.getApplicationContext();
        String prefFragment = AppearanceSettingsFragment.class.getName();

        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                context, mIndexData, mProfile);

        verify(mIndexData).removeEntryForKey(prefFragment, PREF_TAB_POSITION);
    }

    @Test
    @SmallTest
    @UiThreadTest
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testSearchIndex_TabPosition() {
        VerticalTabUtils.setIsVerticalTabsEligibleForTesting(true);
        var context = ContextUtils.getApplicationContext();
        String prefFragment = AppearanceSettingsFragment.class.getName();

        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                context, mIndexData, mProfile);

        verify(mIndexData, never()).removeEntryForKey(prefFragment, PREF_TAB_POSITION);
        verify(mIndexData, never())
                .updateEntrySummaryForKey(eq(prefFragment), eq(PREF_TAB_POSITION), anyInt());
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testAddressBarPreferenceIsAbsentWhenBottomBarDisabled() {
        launchSettings();
        assertNull(mSettings.findPreference(PREF_ADDRESS_BAR));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testAddressBarPreferenceIsAbsentOnTablet() {
        DeviceInfo.setIsFoldableForTesting(false);
        launchSettings();
        assertNull(mSettings.findPreference(PREF_ADDRESS_BAR));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR + ":move_toolbar_settings_to_appearance/false")
    public void testAddressBarPreferenceIsAbsentWhenMoveParamOff() {
        launchSettings();
        assertNull(mSettings.findPreference(PREF_ADDRESS_BAR));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testAddressBarPreferenceIsPresentWhenEligible() throws ClassNotFoundException {
        launchSettings();

        final var addressBarPref =
                assertSettingsExists(PREF_ADDRESS_BAR, AddressBarSettingsFragment.class);
        final var context = mSettings.getContext();
        assertEquals(
                context.getString(R.string.address_bar_settings_top), addressBarPref.getSummary());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        AddressBarPreference.setToolbarPositionAndSource(
                                ToolbarPositionAndSource.BOTTOM_SETTINGS));
        assertEquals(
                context.getString(R.string.address_bar_settings_bottom),
                addressBarPref.getSummary());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        AddressBarPreference.setToolbarPositionAndSource(
                                ToolbarPositionAndSource.TOP_SETTINGS));
        assertEquals(
                context.getString(R.string.address_bar_settings_top), addressBarPref.getSummary());
    }

    @Test
    @SmallTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testHomepagePreferenceIsAbsentWhenBottomBarDisabled() {
        launchSettings();
        assertNull(mSettings.findPreference(PREF_HOMEPAGE));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testHomepagePreferenceIsAbsentOnTablet() {
        DeviceInfo.setIsFoldableForTesting(false);
        launchSettings();
        assertNull(mSettings.findPreference(PREF_HOMEPAGE));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR + ":move_toolbar_settings_to_appearance/false")
    public void testHomepagePreferenceIsAbsentWhenMoveParamOff() {
        launchSettings();
        assertNull(mSettings.findPreference(PREF_HOMEPAGE));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testHomepagePreferenceIsPresentWhenEligible() throws ClassNotFoundException {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        HomepageManager.getForProfileToken(
                                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                                .setJavaPrefHomepageEnabled(true));
        launchSettings();

        final var homepagePref = assertSettingsExists(PREF_HOMEPAGE, HomepageSettings.class);
        final var context = mSettings.getContext();
        assertEquals(context.getString(R.string.text_on), homepagePref.getSummary());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        HomepageManager.getForProfileToken(
                                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                                .setJavaPrefHomepageEnabled(false));
        assertEquals(context.getString(R.string.text_off), homepagePref.getSummary());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        HomepageManager.getForProfileToken(
                                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                                .setJavaPrefHomepageEnabled(true));
        assertEquals(context.getString(R.string.text_on), homepagePref.getSummary());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testSearchIndex_MoveToolbarSettingsNotEligible() {
        var context = ContextUtils.getApplicationContext();
        String prefFragment = AppearanceSettingsFragment.class.getName();

        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                context, mIndexData, mProfile);

        verify(mIndexData).removeEntryForKey(prefFragment, PREF_ADDRESS_BAR);
        verify(mIndexData).removeEntryForKey(prefFragment, PREF_HOMEPAGE);
        verify(mIndexData, never())
                .updateEntryForKey(eq(prefFragment), eq(PREF_TOOLBAR_SHORTCUT), anyInt());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(
            ChromeFeatureList.ANDROID_BOTTOM_BAR + ":move_toolbar_settings_to_appearance/false")
    public void testSearchIndex_MoveToolbarSettingsParamOff() {
        var context = ContextUtils.getApplicationContext();
        String prefFragment = AppearanceSettingsFragment.class.getName();

        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                context, mIndexData, mProfile);

        verify(mIndexData).removeEntryForKey(prefFragment, PREF_ADDRESS_BAR);
        verify(mIndexData).removeEntryForKey(prefFragment, PREF_HOMEPAGE);
        verify(mIndexData, never())
                .updateEntryForKey(eq(prefFragment), eq(PREF_TOOLBAR_SHORTCUT), anyInt());
    }

    @Test
    @SmallTest
    @UiThreadTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testSearchIndex_MoveToolbarSettingsEligible() {
        var context = ContextUtils.getApplicationContext();
        String prefFragment = AppearanceSettingsFragment.class.getName();

        AppearanceSettingsFragment.SEARCH_INDEX_DATA_PROVIDER.updateDynamicPreferences(
                context, mIndexData, mProfile);

        verify(mIndexData, never()).removeEntryForKey(prefFragment, PREF_ADDRESS_BAR);
        verify(mIndexData, never()).removeEntryForKey(prefFragment, PREF_HOMEPAGE);
        verify(mIndexData)
                .updateEntryForKey(
                        prefFragment, PREF_TOOLBAR_SHORTCUT, R.string.address_bar_shortcut);
    }

    private Preference assertSettingsExists(String prefKey, Class settingsFragmentClass)
            throws ClassNotFoundException {
        final Preference pref = mSettings.findPreference(prefKey);
        Assert.assertNotNull(pref);
        Assert.assertNotNull(pref.getFragment());
        Assert.assertEquals(settingsFragmentClass, Class.forName(pref.getFragment()));
        return pref;
    }

    private ChromeSwitchPreference assertSwitchExists(String prefKey) {
        final Preference pref = mSettings.findPreference(prefKey);
        Assert.assertNotNull(pref);
        Assert.assertTrue(pref instanceof ChromeSwitchPreference);
        return (ChromeSwitchPreference) pref;
    }

    private void offerGlicBottomBarButton() {
        when(mGlicEnablingJni.isEnabledForProfile(mProfile)).thenReturn(true);
    }

    private void launchSettings() {
        mSettingsTestRule.launchPreference(
                AppearanceSettingsFragment.class,
                /* fragmentArgs= */ null,
                (fragment) -> ((AppearanceSettingsFragment) fragment).setProfile(mProfile));
        mSettings = (AppearanceSettingsFragment) mSettingsTestRule.getPreferenceFragment();
        mBookmarkBarSettingObserverCache.add(mSettings.getPrefObserverForTesting());
    }

    private <T> Answer<Void> runCallbackWithValueAtIndex(Callback<T> callback, int index) {
        return invocation -> {
            final T value = invocation.getArgument(index);
            callback.onResult(value);
            return null;
        };
    }
}
