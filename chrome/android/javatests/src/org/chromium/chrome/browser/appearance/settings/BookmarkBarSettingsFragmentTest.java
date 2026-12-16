// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.appearance.settings;

import static org.hamcrest.Matchers.anyOf;
import static org.hamcrest.Matchers.instanceOf;
import static org.hamcrest.Matchers.is;
import static org.hamcrest.Matchers.notNullValue;
import static org.hamcrest.Matchers.nullValue;
import static org.mockito.Mockito.anyInt;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.appearance.settings.BookmarkBarSettingsFragment.PREF_BOOKMARK_BAR;

import androidx.lifecycle.Lifecycle.State;
import androidx.preference.Preference;
import androidx.test.annotation.UiThreadTest;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;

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
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarSettingChangeOrigin;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.MainSettings;
import org.chromium.chrome.browser.settings.SettingsHostFragment;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.sync.settings.GoogleServicesSettings;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.ChromeTabbedActivityTestRule;
import org.chromium.components.bookmarks.BookmarkBarVisibilityState;
import org.chromium.components.browser_ui.settings.BlankUiTestActivitySettingsTestRule;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.prefs.PrefChangeRegistrar.PrefObserver;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.ui.base.DeviceFormFactor;

import java.util.HashSet;
import java.util.Set;

/** Tests for {@link BookmarkBarSettingsFragment}. */
@Batch(Batch.PER_CLASS)
@RunWith(ChromeJUnit4ClassRunner.class)
@EnableFeatures({ChromeFeatureList.BOOKMARKS_BAR_NTP})
public class BookmarkBarSettingsFragmentTest {

    @Rule
    public final BlankUiTestActivitySettingsTestRule mSettingsTestRule =
            new BlankUiTestActivitySettingsTestRule();

    @Rule
    public final ChromeTabbedActivityTestRule mActivityTestRule =
            new ChromeTabbedActivityTestRule();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private SettingsNavigation mSettingsNavigation;
    @Mock private Tracker mTracker;
    @Mock private UserPrefs.Natives mUserPrefsJni;

    private final PrefService mPrefService = spy(PrefService.createForTesting());

    private Set<PrefObserver> mBookmarkBarSettingObserverCache;
    private SettableNonNullObservableSupplier<Integer> mBookmarkBarSettingSupplier;
    private BookmarkBarSettingsFragment mSettings;

    @Before
    @UiThreadTest
    public void setUp() {
        // Set up mocks.
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mUserPrefsJni.get(mProfile)).thenReturn(mPrefService);
        TrackerFactory.setTrackerForTests(mTracker);

        // Set up natives.
        UserPrefsJni.setInstanceForTesting(mUserPrefsJni);
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);

        // Cache bookmark bar setting observers.
        mBookmarkBarSettingObserverCache = new HashSet<>();
        BookmarkBarUtils.setSettingObserverCacheForTesting(mBookmarkBarSettingObserverCache);

        // Update bookmark bar setting and notify observers when supplier changes.
        mBookmarkBarSettingSupplier =
                ObservableSuppliers.createNonNull(BookmarkBarVisibilityState.ALWAYS_HIDE);
        mBookmarkBarSettingSupplier.addSyncObserverAndPostIfNonNull(
                state -> {
                    mBookmarkBarSettingObserverCache.stream()
                            .filter(observer -> observer != null)
                            .forEach(PrefObserver::onPreferenceChange);
                });

        // Update supplier when bookmark bar setting changes.
        doAnswer(runCallbackWithValueAtIndex(mBookmarkBarSettingSupplier::set, 1))
                .when(mPrefService)
                .setInteger(eq(Pref.BOOKMARK_BAR_VISIBILITY_STATE), anyInt());

        doAnswer(i -> mBookmarkBarSettingSupplier.get())
                .when(mPrefService)
                .getInteger(eq(Pref.BOOKMARK_BAR_VISIBILITY_STATE));
    }

    @AfterClass
    public static void tearDown() {
        UserPrefsJni.setInstanceForTesting(null);
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(null);
        TrackerFactory.setTrackerForTests(null);
    }

    @Test
    @SmallTest
    public void testBookmarkBarPreferenceIsPresent() {
        launchSettings();
        assertRadioButtonGroupExists(PREF_BOOKMARK_BAR);
        verify(mTracker).notifyEvent(EventConstants.SETTINGS_APPEARANCE_OPENED);
    }

    @Test
    @SmallTest
    public void testIneligibleDevice_FinishesWithoutShowingPreferences() {
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(false);
        SettingsNavigationFactory.setInstanceForTesting(mSettingsNavigation);
        // launchSettings() cannot be used here because launchPreference() waits for a non-null
        // PreferenceScreen, which the ineligible fragment intentionally skips creating.
        mSettingsTestRule.launchActivity(null);
        CriteriaHelper.pollUiThread(
                () ->
                        mSettingsTestRule
                                .getActivity()
                                .getLifecycle()
                                .getCurrentState()
                                .isAtLeast(State.RESUMED));
        BookmarkBarSettingsFragment fragment =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            BookmarkBarSettingsFragment f = new BookmarkBarSettingsFragment();
                            f.setProfile(mProfile);
                            mSettingsTestRule
                                    .getActivity()
                                    .getSupportFragmentManager()
                                    .beginTransaction()
                                    .replace(android.R.id.content, f)
                                    .commitNow();
                            return f;
                        });
        Assert.assertNull(fragment.getPreferenceScreen());
        verify(mTracker, never()).notifyEvent(EventConstants.SETTINGS_APPEARANCE_OPENED);
        verify(mSettingsNavigation)
                .finishCurrentSettings(
                        fragment, AppearanceSettingsFragment.class, /* parentArgs= */ null);
    }

    @Test
    @MediumTest
    @CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
    @EnableFeatures({ChromeFeatureList.SETTINGS_IN_TAB, ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV})
    public void testIneligibleDevice_TabHostedFinishesOnRecreate() {
        UserPrefsJni.setInstanceForTesting(null);
        TrackerFactory.setTrackerForTests(null);
        BookmarkBarUtils.setSettingObserverCacheForTesting(null);
        BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(true);
        try {
            mActivityTestRule.startMainActivityOnBlankPage();
            mActivityTestRule.loadUrl("chrome-native://settings/bookmarkBar");
            CriteriaHelper.pollUiThread(
                    () -> {
                        var hostFragment =
                                SettingsHostFragment.get(mActivityTestRule.getActivity());
                        Criteria.checkThat(hostFragment, notNullValue());
                        var mainFragment = hostFragment.getMainFragment();
                        Criteria.checkThat(
                                mainFragment, instanceOf(BookmarkBarSettingsFragment.class));
                        Criteria.checkThat(mainFragment.isResumed(), is(true));
                    });

            BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(false);
            mActivityTestRule.recreateActivity();

            // During activity recreation, BookmarkBarSettingsFragment.onStart() runs before
            // SettingsPageFragmentDelegateImpl re-binds SettingsInTabNavigationDelegate to the
            // restored host, so finishCurrentSettings() falls back to main settings (which shows
            // GoogleServicesSettings in two-column mode, or removes the detail fragment in
            // single-column mode where getMainFragment() can be MainSettings or null if onStart()
            // ran before SlidingPaneLayout's first layout pass).
            CriteriaHelper.pollUiThread(
                    () -> {
                        var hostFragment =
                                SettingsHostFragment.get(mActivityTestRule.getActivity());
                        Criteria.checkThat(hostFragment, notNullValue());
                        Criteria.checkThat(hostFragment.isResumed(), is(true));
                        Criteria.checkThat(hostFragment.getActiveFragment(), notNullValue());
                        Criteria.checkThat(
                                hostFragment.getMainFragment(),
                                anyOf(
                                        nullValue(),
                                        instanceOf(GoogleServicesSettings.class),
                                        instanceOf(MainSettings.class)));
                    });
        } finally {
            BookmarkBarUtils.setDeviceBookmarkBarCompatibleForTesting(null);
        }
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.DESKTOP)
    public void testBookmarkBarPreferenceUpdatesSettingWhenChanged_Desktop() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> mBookmarkBarSettingSupplier.set(BookmarkBarVisibilityState.ALWAYS_SHOW));
        launchSettings();

        final var bookmarkBarPref = assertRadioButtonGroupExists(PREF_BOOKMARK_BAR);
        CriteriaHelper.pollUiThread(() -> bookmarkBarPref.getAlwaysShowButtonForTesting() != null);
        CriteriaHelper.pollUiThread(
                () -> bookmarkBarPref.getOnlyShowOnNtpButtonForTesting() != null);
        CriteriaHelper.pollUiThread(() -> bookmarkBarPref.getAlwaysHideButtonForTesting() != null);
        Assert.assertTrue(bookmarkBarPref.getAlwaysShowButtonForTesting().isChecked());
        Assert.assertFalse(bookmarkBarPref.getOnlyShowOnNtpButtonForTesting().isChecked());
        Assert.assertFalse(bookmarkBarPref.getAlwaysHideButtonForTesting().isChecked());

        ThreadUtils.runOnUiThreadBlocking(
                bookmarkBarPref.getOnlyShowOnNtpButtonForTesting()::performClick);
        Assert.assertTrue(bookmarkBarPref.getOnlyShowOnNtpButtonForTesting().isChecked());
        Assert.assertFalse(bookmarkBarPref.getAlwaysShowButtonForTesting().isChecked());
        Assert.assertFalse(bookmarkBarPref.getAlwaysHideButtonForTesting().isChecked());
        Assert.assertEquals(
                (Integer) BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                mBookmarkBarSettingSupplier.get());

        ThreadUtils.runOnUiThreadBlocking(
                bookmarkBarPref.getAlwaysHideButtonForTesting()::performClick);
        Assert.assertTrue(bookmarkBarPref.getAlwaysHideButtonForTesting().isChecked());
        Assert.assertFalse(bookmarkBarPref.getOnlyShowOnNtpButtonForTesting().isChecked());
        Assert.assertFalse(bookmarkBarPref.getAlwaysShowButtonForTesting().isChecked());
        Assert.assertEquals(
                (Integer) BookmarkBarVisibilityState.ALWAYS_HIDE,
                mBookmarkBarSettingSupplier.get());

        ThreadUtils.runOnUiThreadBlocking(
                bookmarkBarPref.getAlwaysShowButtonForTesting()::performClick);
        Assert.assertTrue(bookmarkBarPref.getAlwaysShowButtonForTesting().isChecked());
        Assert.assertFalse(bookmarkBarPref.getOnlyShowOnNtpButtonForTesting().isChecked());
        Assert.assertFalse(bookmarkBarPref.getAlwaysHideButtonForTesting().isChecked());
        Assert.assertEquals(
                (Integer) BookmarkBarVisibilityState.ALWAYS_SHOW,
                mBookmarkBarSettingSupplier.get());
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.DESKTOP)
    public void testBookmarkBarPreferenceIsUpdatedWhenSettingChanges_Desktop() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> mBookmarkBarSettingSupplier.set(BookmarkBarVisibilityState.ALWAYS_SHOW));
        launchSettings();

        final var bookmarkBarPref = assertRadioButtonGroupExists(PREF_BOOKMARK_BAR);
        CriteriaHelper.pollUiThread(() -> bookmarkBarPref.getAlwaysShowButtonForTesting() != null);
        CriteriaHelper.pollUiThread(
                () -> bookmarkBarPref.getOnlyShowOnNtpButtonForTesting() != null);
        CriteriaHelper.pollUiThread(() -> bookmarkBarPref.getAlwaysHideButtonForTesting() != null);
        Assert.assertTrue(bookmarkBarPref.getAlwaysShowButtonForTesting().isChecked());

        ThreadUtils.runOnUiThreadBlocking(
                () -> mBookmarkBarSettingSupplier.set(BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP));
        Assert.assertTrue(bookmarkBarPref.getOnlyShowOnNtpButtonForTesting().isChecked());

        ThreadUtils.runOnUiThreadBlocking(
                () -> mBookmarkBarSettingSupplier.set(BookmarkBarVisibilityState.ALWAYS_HIDE));
        Assert.assertTrue(bookmarkBarPref.getAlwaysHideButtonForTesting().isChecked());

        ThreadUtils.runOnUiThreadBlocking(
                () -> mBookmarkBarSettingSupplier.set(BookmarkBarVisibilityState.ALWAYS_SHOW));
        Assert.assertTrue(bookmarkBarPref.getAlwaysShowButtonForTesting().isChecked());
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void testBookmarkBarPreferenceUpdatesSettingWhenChanged_NonDesktop() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                            mProfile,
                            BookmarkBarVisibilityState.ALWAYS_SHOW,
                            BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
                });
        launchSettings();

        final var bookmarkBarPref = assertRadioButtonGroupExists(PREF_BOOKMARK_BAR);
        CriteriaHelper.pollUiThread(() -> bookmarkBarPref.getAlwaysShowButtonForTesting() != null);
        CriteriaHelper.pollUiThread(
                () -> bookmarkBarPref.getOnlyShowOnNtpButtonForTesting() != null);
        CriteriaHelper.pollUiThread(() -> bookmarkBarPref.getAlwaysHideButtonForTesting() != null);
        Assert.assertTrue(bookmarkBarPref.getAlwaysShowButtonForTesting().isChecked());

        ThreadUtils.runOnUiThreadBlocking(
                bookmarkBarPref.getOnlyShowOnNtpButtonForTesting()::performClick);
        Assert.assertTrue(bookmarkBarPref.getOnlyShowOnNtpButtonForTesting().isChecked());
        Assert.assertEquals(
                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));
        Assert.assertTrue(
                BookmarkBarUtils.hasUserSetDevicePrefBookmarkBarVisibilityState(mProfile));

        ThreadUtils.runOnUiThreadBlocking(
                bookmarkBarPref.getAlwaysHideButtonForTesting()::performClick);
        Assert.assertTrue(bookmarkBarPref.getAlwaysHideButtonForTesting().isChecked());
        Assert.assertEquals(
                BookmarkBarVisibilityState.ALWAYS_HIDE,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));
        Assert.assertTrue(
                BookmarkBarUtils.hasUserSetDevicePrefBookmarkBarVisibilityState(mProfile));

        ThreadUtils.runOnUiThreadBlocking(
                bookmarkBarPref.getAlwaysShowButtonForTesting()::performClick);
        Assert.assertTrue(bookmarkBarPref.getAlwaysShowButtonForTesting().isChecked());
        Assert.assertEquals(
                BookmarkBarVisibilityState.ALWAYS_SHOW,
                BookmarkBarUtils.getDevicePrefBookmarkBarVisibilityState(mProfile));
        Assert.assertTrue(
                BookmarkBarUtils.hasUserSetDevicePrefBookmarkBarVisibilityState(mProfile));
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void testBookmarkBarPreferenceIsUpdatedWhenSettingChanges_NonDesktop() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                            mProfile,
                            BookmarkBarVisibilityState.ALWAYS_SHOW,
                            BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
                });
        launchSettings();

        final var bookmarkBarPref = assertRadioButtonGroupExists(PREF_BOOKMARK_BAR);
        CriteriaHelper.pollUiThread(() -> bookmarkBarPref.getAlwaysShowButtonForTesting() != null);
        CriteriaHelper.pollUiThread(
                () -> bookmarkBarPref.getOnlyShowOnNtpButtonForTesting() != null);
        CriteriaHelper.pollUiThread(() -> bookmarkBarPref.getAlwaysHideButtonForTesting() != null);
        Assert.assertTrue(bookmarkBarPref.getAlwaysShowButtonForTesting().isChecked());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                                mProfile,
                                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS));
        Assert.assertTrue(bookmarkBarPref.getOnlyShowOnNtpButtonForTesting().isChecked());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                                mProfile,
                                BookmarkBarVisibilityState.ALWAYS_HIDE,
                                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS));
        Assert.assertTrue(bookmarkBarPref.getAlwaysHideButtonForTesting().isChecked());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        BookmarkBarUtils.setDevicePrefBookmarkBarVisibilityState(
                                mProfile,
                                BookmarkBarVisibilityState.ALWAYS_SHOW,
                                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS));
        Assert.assertTrue(bookmarkBarPref.getAlwaysShowButtonForTesting().isChecked());
    }

    private RadioButtonGroupBookmarkBarPreference assertRadioButtonGroupExists(String prefKey) {
        final Preference pref = mSettings.findPreference(prefKey);
        Assert.assertNotNull(pref);
        Assert.assertTrue(pref instanceof RadioButtonGroupBookmarkBarPreference);
        return (RadioButtonGroupBookmarkBarPreference) pref;
    }

    private void launchSettings() {
        mSettingsTestRule.launchPreference(
                BookmarkBarSettingsFragment.class,
                /* fragmentArgs= */ null,
                (fragment) -> ((BookmarkBarSettingsFragment) fragment).setProfile(mProfile));
        mSettings = (BookmarkBarSettingsFragment) mSettingsTestRule.getPreferenceFragment();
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
