// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browsing_data;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.RootMatchers.isDialog;
import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.allOf;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.base.test.transit.ViewFinder.expectView;
import static org.chromium.base.test.transit.ViewFinder.waitForView;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.text.Spanned;
import android.text.style.ClickableSpan;
import android.view.View;
import android.widget.Button;
import android.widget.ListView;
import android.widget.Spinner;
import android.widget.TextView;

import androidx.appcompat.app.AlertDialog;
import androidx.collection.ArraySet;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentManager;
import androidx.preference.CheckBoxPreference;
import androidx.preference.Preference;
import androidx.preference.PreferenceScreen;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.espresso.NoMatchingViewException;
import androidx.test.espresso.UiController;
import androidx.test.espresso.ViewAction;
import androidx.test.espresso.contrib.RecyclerViewActions;
import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;

import org.hamcrest.Matcher;
import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Assume;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.stubbing.Answer;

import org.chromium.base.DeviceInfo;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.TravelException;
import org.chromium.base.test.transit.ViewPresence;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.PayloadCallbackHelper;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridge.OnClearBrowsingDataListener;
import org.chromium.chrome.browser.browsing_data.ClearBrowsingDataFragment.DialogOption;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncher;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncherFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.notifications.channels.SiteChannelsManager;
import org.chromium.chrome.browser.password_manager.CredentialManagerLauncherFactory;
import org.chromium.chrome.browser.password_manager.FakeCredentialManagerLauncherFactoryImpl;
import org.chromium.chrome.browser.password_manager.FakePasswordCheckupClientHelperFactoryImpl;
import org.chromium.chrome.browser.password_manager.FakePasswordManagerBackendSupportHelper;
import org.chromium.chrome.browser.password_manager.PasswordCheckupClientHelperFactory;
import org.chromium.chrome.browser.password_manager.PasswordManagerBackendSupportHelper;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.privacy.settings.PrivacySettings;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.searchwidget.SearchActivity;
import org.chromium.chrome.browser.settings.SettingsActivity;
import org.chromium.chrome.browser.settings.SettingsActivityInterface;
import org.chromium.chrome.browser.settings.SettingsInTab;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.settings.SettingsTestRule;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.sync.FakeSyncServiceImpl;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.util.browser.signin.SigninTestRule;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.settings.SpinnerPreference;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.browsing_data.DeleteBrowsingDataAction;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.sync.DataType;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.Arrays;
import java.util.List;
import java.util.Set;
import java.util.concurrent.atomic.AtomicReference;

/** Tests for ClearBrowsingDataFragment interaction with underlying data model. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@Batch(Batch.PER_CLASS)
public class ClearBrowsingDataFragmentTest {
    @Rule(order = 0)
    public final SigninTestRule mSigninTestRule = SigninTestRule.createWithCleanups();

    @Rule(order = 1)
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule(order = 2)
    public SettingsTestRule<ClearBrowsingDataFragment> mSettingsActivityTestRule =
            new SettingsTestRule<>(ClearBrowsingDataFragment.class);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BrowsingDataBridge.Natives mBrowsingDataBridgeMock;
    @Mock private BrowsingDataCounterBridge.Natives mBrowsingDataCounterBridgeMock;

    @Mock private HelpAndFeedbackLauncher mHelpAndFeedbackLauncher;

    @Mock private SettingsIndexData mSearchIndexDataMock;

    @Mock private CustomTabLauncher mCustomTabLauncherMock;

    @Mock private TemplateUrlService mTemplateUrlServiceMock;

    @Mock private TemplateUrl mTemplateUrlMock;

    @Mock private SettingsNavigation mSettingsNavigationMock;

    private UserActionTester mUserActionTester;

    private final CallbackHelper mCallbackHelper = new CallbackHelper();

    @TimePeriod private static final int DEFAULT_TIME_PERIOD = TimePeriod.ALL_TIME;

    @Before
    public void setUp() throws Exception {
        BrowsingDataBridgeJni.setInstanceForTesting(mBrowsingDataBridgeMock);
        BrowsingDataCounterBridgeJni.setInstanceForTesting(mBrowsingDataCounterBridgeMock);
        // Ensure that whenever the mock is asked to clear browsing data, the callback is
        // immediately called.
        doAnswer(
                        (Answer<Void>)
                                invocation -> {
                                    ((OnClearBrowsingDataListener) invocation.getArgument(1))
                                            .onBrowsingDataCleared();
                                    mCallbackHelper.notifyCalled();
                                    return null;
                                })
                .when(mBrowsingDataBridgeMock)
                .clearBrowsingData(any(), any(), any(), anyInt(), any(), any());

        // Default to delete all history.
        when(mBrowsingDataBridgeMock.getBrowsingDataDeletionTimePeriod(any()))
                .thenReturn(DEFAULT_TIME_PERIOD);

        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlServiceMock);
        doReturn(true).when(mTemplateUrlServiceMock).isDefaultSearchEngineGoogle();

        mActivityTestRule.startOnBlankPage();
        mUserActionTester = new UserActionTester();

        // There can be some left-over notification channels from other tests.
        // TODO(crbug.com/41452182): Find a general solution to avoid leaking channels between
        // tests.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SiteChannelsManager manager = SiteChannelsManager.getInstance();
                    manager.deleteAllSiteChannels();
                });
    }

    @After
    public void tearDown() {
        if (mUserActionTester != null) {
            mUserActionTester.tearDown();
        }
    }

    /** Waits for the progress dialog to disappear from the given CBD preference. */
    private void waitForProgressToComplete(final ClearBrowsingDataFragment preferences) {
        // For pre-M, give it a bit more time to complete.
        final long kDelay = CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL;

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(preferences.getProgressDialog(), Matchers.nullValue());
                },
                kDelay,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    private static void clickClearButton(Fragment preferences) {
        Button clearButton = preferences.getView().findViewById(R.id.clear_button);
        Assert.assertNotNull(clearButton);
        Assert.assertTrue(clearButton.isEnabled());
        clearButton.callOnClick();
    }

    private SettingsActivityInterface startPreferences() {
        SettingsActivityInterface settingsActivity =
                mSettingsActivityTestRule.startSettingsActivity(
                        ClearBrowsingDataFragment.createFragmentArgs(
                                mActivityTestRule.getActivity().getClass().getName()));
        ClearBrowsingDataFragment fragment = mSettingsActivityTestRule.getFragment();
        CriteriaHelper.pollUiThread(
                () -> {
                    RecyclerView recyclerView = fragment.getListView();
                    Criteria.checkThat(recyclerView, Matchers.notNullValue());
                    Criteria.checkThat(recyclerView.getChildCount(), Matchers.greaterThan(0));
                });
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    fragment.getClearBrowsingDataFetcher()
                            .fetchImportantSites(fragment.getProfile());
                });
        return settingsActivity;
    }

    @Test
    @LargeTest
    public void testSigningOut() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        final ClearBrowsingDataFragment preferences =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();
        if (!SettingsInTab.shouldOpenSettingsInTab()) {
            waitForView(withId(R.id.menu_id_targeted_help));
        }

        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_detail))))
                .perform(RecyclerViewActions.scrollToLastPosition());
        onView(withText(preferences.buildSignOutOfChromeText().toString()))
                .perform(clickOnSignOutLink());

        // Title of the confirm sign out dialog.
        onView(withText(R.string.sign_out_title)).inRoot(isDialog()).check(matches(isDisplayed()));
        onView(withText(R.string.sign_out)).inRoot(isDialog()).perform(click());

        Profile profile = mActivityTestRule.getProfile(false);
        CriteriaHelper.pollUiThread(
                () ->
                        !IdentityServicesProvider.get()
                                .getIdentityManager(profile)
                                .hasPrimaryAccount(),
                "Account should be signed out!");
        // Footer should be hidden after sign-out.
        onView(withText(preferences.buildSignOutOfChromeText().toString())).check(doesNotExist());
    }

    @Test
    @LargeTest
    public void testSigningOut_UnsavedDataDialog() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    FakeSyncServiceImpl fakeSyncService = new FakeSyncServiceImpl();
                    fakeSyncService.setTypesWithUnsyncedData(Set.of(DataType.BOOKMARKS));
                    SyncServiceFactory.setInstanceForTesting(fakeSyncService);
                });
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        final ClearBrowsingDataFragment preferences =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();
        if (!SettingsInTab.shouldOpenSettingsInTab()) {
            waitForView(withId(R.id.menu_id_targeted_help));
        }

        onView(allOf(withId(R.id.recycler_view), isDescendantOfA(withId(R.id.preferences_detail))))
                .perform(RecyclerViewActions.scrollToLastPosition());
        onView(withText(preferences.buildSignOutOfChromeText().toString()))
                .perform(clickOnSignOutLink());

        // Title of the confirm sign out dialog.
        onView(withText(R.string.sign_out_unsaved_data_title))
                .inRoot(isDialog())
                .check(matches(isDisplayed()));
        onView(withText(R.string.sign_out_unsaved_data_primary_button))
                .inRoot(isDialog())
                .perform(click());

        Profile profile = mActivityTestRule.getProfile(false);
        CriteriaHelper.pollUiThread(
                () ->
                        !IdentityServicesProvider.get()
                                .getIdentityManager(profile)
                                .hasPrimaryAccount(),
                "Account should be signed out!");
        // Footer should be hidden after sign-out.
        onView(withText(preferences.buildSignOutOfChromeText().toString())).check(doesNotExist());
    }

    /**
     * Tests that a fragment with all options preselected indeed has all checkboxes checked on
     * startup, and that deletion with all checkboxes checked completes successfully.
     */
    @Test
    @MediumTest
    public void testClearingEverything() throws Exception {
        setDataTypesToClear(ClearBrowsingDataFragment.getAllOptions().toArray(new Integer[0]));

        final ClearBrowsingDataFragment preferences =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();
        final Profile expectedProfile = preferences.getProfile();

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Privacy.DeleteBrowsingData.Action",
                        DeleteBrowsingDataAction.CLEAR_BROWSING_DATA_DIALOG);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PreferenceScreen screen = preferences.getPreferenceScreen();

                    for (int i = 0; i < screen.getPreferenceCount(); ++i) {
                        Preference pref = screen.getPreference(i);
                        if (!(pref instanceof CheckBoxPreference)) {
                            continue;
                        }
                        CheckBoxPreference checkbox = (CheckBoxPreference) pref;
                        Assert.assertTrue(checkbox.isChecked());
                    }
                    clickClearButton(preferences);
                });

        waitForProgressToComplete(preferences);
        mCallbackHelper.waitForOnly();

        // Verify DeleteBrowsingDataAction metric is recorded.
        histogramWatcher.assertExpected();

        // Verify that we got the appropriate call to clear all data.
        verify(mBrowsingDataBridgeMock)
                .clearBrowsingData(
                        eq(expectedProfile),
                        any(),
                        eq(getAllDataTypes(preferences)),
                        eq(DEFAULT_TIME_PERIOD),
                        any(),
                        any());
    }

    private static int[] getAllDataTypes(ClearBrowsingDataFragment fragment) {
        List<Integer> dialogTypes =
                ClearBrowsingDataFragment.getDialogOptions(fragment.getArguments());

        int[] datatypes = new int[dialogTypes.size()];
        int i = 0;
        for (Integer type : dialogTypes) {
            datatypes[i++] = ClearBrowsingDataFragment.getDataType(type);
        }

        Arrays.sort(datatypes);
        return datatypes;
    }

    /**
     * Tests that changing the time interval for a deletion changes the option prefs of Clear
     * Browsing Data and affects the delete request if the deletion goes through.
     */
    @Test
    @MediumTest
    public void testTimeIntervalChangedAndDelete() throws Exception {
        setDataTypesToClear(DialogOption.CLEAR_CACHE);

        final ClearBrowsingDataFragment preferences =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();
        final Profile expectedProfile = preferences.getProfile();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    changeTimePeriodTo(preferences, TimePeriod.LAST_HOUR);
                    clickClearButton(preferences);
                });

        waitForProgressToComplete(preferences);
        mCallbackHelper.waitForOnly();

        // Verify that we got the appropriate call to clear all data.
        verify(mBrowsingDataBridgeMock)
                .clearBrowsingData(
                        eq(expectedProfile),
                        any(),
                        eq(new int[] {BrowsingDataType.CACHE}),
                        eq(TimePeriod.LAST_HOUR),
                        any(),
                        any());

        // Verify the preferences are saved if the deletion goes through.
        verify(mBrowsingDataBridgeMock)
                .setBrowsingDataDeletionTimePeriod(eq(expectedProfile), eq(TimePeriod.LAST_HOUR));
        verify(mBrowsingDataBridgeMock)
                .setBrowsingDataDeletionPreference(
                        eq(expectedProfile), eq(BrowsingDataType.CACHE), eq(true));
    }

    /**
     * Tests that the page names Privacy as the page to return to once the deletion completes, so
     * that it does not depend on navigation history the deletion itself may have removed.
     */
    @Test
    @MediumTest
    public void testDeletionFinishesToPrivacySettings() throws Exception {
        setDataTypesToClear(DialogOption.CLEAR_CACHE);

        final ClearBrowsingDataFragment preferences =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();
        SettingsNavigationFactory.setInstanceForTesting(mSettingsNavigationMock);

        ThreadUtils.runOnUiThreadBlocking(() -> clickClearButton(preferences));

        waitForProgressToComplete(preferences);
        mCallbackHelper.waitForOnly();

        verify(mSettingsNavigationMock)
                .finishCurrentSettings(preferences, PrivacySettings.class, /* parentArgs= */ null);
    }

    /**
     * Tests that changing the time interval for a deletion does not change the option prefs of
     * Clear Browsing Data if the deletion doesn't go through.
     */
    @Test
    @MediumTest
    public void testTimeIntervalChangedAndDismiss() throws Exception {
        setDataTypesToClear(DialogOption.CLEAR_CACHE);

        final ClearBrowsingDataFragment preferences =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();
        final Profile expectedProfile = preferences.getProfile();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    changeTimePeriodTo(preferences, TimePeriod.LAST_HOUR);
                });

        // Verify the preferences are not set if the deletion doesn't go through.
        verify(mBrowsingDataBridgeMock, never()).setBrowsingDataDeletionTimePeriod(any(), anyInt());
        verify(mBrowsingDataBridgeMock, never())
                .setBrowsingDataDeletionPreference(eq(expectedProfile), anyInt(), anyBoolean());
    }

    /** Selects the specified time for browsing data removal. */
    private void changeTimePeriodTo(ClearBrowsingDataFragment preferences, @TimePeriod int time) {
        SpinnerPreference spinnerPref =
                (SpinnerPreference)
                        preferences.findPreference(ClearBrowsingDataFragment.PREF_TIME_RANGE);
        Spinner spinner = spinnerPref.getSpinnerForTesting();
        int itemCount = spinner.getAdapter().getCount();
        for (int i = 0; i < itemCount; i++) {
            var option = (TimePeriodUtils.TimePeriodSpinnerOption) spinner.getAdapter().getItem(i);
            if (option.getTimePeriod() == time) {
                spinner.setSelection(i);
                return;
            }
        }
        Assert.fail("Failed to find time period " + time);
    }

    @Test
    @MediumTest
    public void testHelpButtonClicked() {
        // Settings in a tab doesn't have a help button or menu.
        Assume.assumeTrue(!SettingsInTab.shouldOpenSettingsInTab());

        startPreferences();
        ClearBrowsingDataFragment fragment = mSettingsActivityTestRule.getFragment();

        HelpAndFeedbackLauncherFactory.setInstanceForTesting(mHelpAndFeedbackLauncher);
        onView(withId(R.id.menu_id_targeted_help)).perform(click());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verify(mHelpAndFeedbackLauncher)
                            .show(
                                    mSettingsActivityTestRule.getActivity(),
                                    fragment.getString(R.string.help_context_clear_browsing_data),
                                    null);
                });
    }

    @Test
    @MediumTest
    public void testTitleShown() {
        startPreferences();
        if (!SettingsInTab.shouldOpenSettingsInTab()) {
            waitForView(withId(R.id.menu_id_targeted_help));
        }
        waitForView(withText(R.string.clear_browsing_data_title));
    }

    @Test
    @MediumTest
    public void testSearchableIndex_SignOutText_AlwaysRemoved() {
        var indexProvider = ClearBrowsingDataFragment.SEARCH_INDEX_DATA_PROVIDER;
        indexProvider.updateDynamicPreferences(
                mActivityTestRule.getActivity(), mSearchIndexDataMock, null);
        verify(mSearchIndexDataMock)
                .removeEntry(
                        indexProvider.getUniqueId(
                                ClearBrowsingDataFragment.PREF_SIGN_OUT_OF_CHROME_TEXT));
    }

    @Test
    @MediumTest
    public void testSearchableIndex_ManageOtherGoogleData_AlwaysRemoved() {
        var indexProvider = ClearBrowsingDataFragment.SEARCH_INDEX_DATA_PROVIDER;
        indexProvider.updateDynamicPreferences(
                mActivityTestRule.getActivity(), mSearchIndexDataMock, null);
        verify(mSearchIndexDataMock)
                .removeEntry(
                        indexProvider.getUniqueId(
                                ClearBrowsingDataFragment
                                        .PREF_MANAGE_OTHER_GOOGLE_DATA_EXPANDABLE));
        verify(mSearchIndexDataMock)
                .removeEntry(
                        indexProvider.getUniqueId(
                                ClearBrowsingDataFragment.PREF_MY_ACTIVITY_LINK_OUT));
        verify(mSearchIndexDataMock)
                .removeEntry(
                        indexProvider.getUniqueId(
                                ClearBrowsingDataFragment.PREF_SEARCH_HISTORY_LINK_OUT));
        verify(mSearchIndexDataMock)
                .removeEntry(
                        indexProvider.getUniqueId(
                                ClearBrowsingDataFragment
                                        .PREF_SEARCH_HISTORY_LINK_OUT_OTHER_DSE));
        verify(mSearchIndexDataMock)
                .removeEntry(
                        indexProvider.getUniqueId(
                                ClearBrowsingDataFragment.PREF_PASSWORD_MANAGER_LINK_OUT));
    }

    @Test
    @MediumTest
    public void testSearchableIndex_ClearTabs_NotRemovedIfContextIsNotSearchActivity() {
        var indexProvider = ClearBrowsingDataFragment.SEARCH_INDEX_DATA_PROVIDER;
        // Using ChromeTabbedActivity (from rule) which is not SearchActivity.
        indexProvider.updateDynamicPreferences(
                mActivityTestRule.getActivity(), mSearchIndexDataMock, null);
        verify(mSearchIndexDataMock, never())
                .removeEntry(
                        indexProvider.getUniqueId(
                                ClearBrowsingDataFragment.getPreferenceKey(
                                        DialogOption.CLEAR_TABS)));
    }

    /**
     * A helper Runnable that opens the Settings activity containing a ClearBrowsingDataFragment
     * fragment and clicks the "Clear" button.
     */
    static class OpenPreferencesEnableDialogAndClickClearRunnable implements Runnable {
        final SettingsActivityInterface mSettingsActivity;

        /**
         * Instantiates this OpenPreferencesEnableDialogAndClickClearRunnable.
         *
         * @param settingsActivity A Settings activity containing ClearBrowsingDataFragment
         *     fragment.
         */
        public OpenPreferencesEnableDialogAndClickClearRunnable(SettingsActivityInterface settingsActivity) {
            mSettingsActivity = settingsActivity;
        }

        @Override
        public void run() {
            ClearBrowsingDataFragment fragment =
                    (ClearBrowsingDataFragment) mSettingsActivity.getMainFragment();

            // Enable the dialog and click the "Clear" button.
            ((ClearBrowsingDataFragment) mSettingsActivity.getMainFragment())
                    .getClearBrowsingDataFetcher()
                    .enableDialogAboutOtherFormsOfBrowsingHistory();
            clickClearButton(fragment);
        }
    }

    /**
     * A criterion that is satisfied when a ClearBrowsingDataFragment fragment in the given Settings
     * activity is closed.
     */
    static class PreferenceScreenClosedCriterion implements Runnable {
        final SettingsActivityInterface mSettingsActivity;

        /**
         * Instantiates this PreferenceScreenClosedCriterion.
         *
         * @param settingsActivity A Settings activity containing ClearBrowsingDataFragment
         *     fragment.
         */
        public PreferenceScreenClosedCriterion(SettingsActivityInterface settingsActivity) {
            mSettingsActivity = settingsActivity;
        }

        @Override
        public void run() {
            // Once the fragment is closed, settings in a tab shows another fragment (such as
            // PrivacySettings) in its place, while SettingsActivity keeps it as the main
            // fragment but hidden.
            if (!(mSettingsActivity.getMainFragment()
                    instanceof ClearBrowsingDataFragment fragment)) {
                return;
            }
            Criteria.checkThat(fragment.isVisible(), Matchers.is(false));
        }
    }

    private static void waitForPreferenceScreenClosed(SettingsActivityInterface settingsActivity) {
        CriteriaHelper.pollUiThread(
                new PreferenceScreenClosedCriterion(settingsActivity),
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL_LONG,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    /**
     * Tests that if the dialog about other forms of browsing history is enabled, it will be shown
     * after the deletion completes, if and only if browsing history was checked for deletion and it
     * has not been shown before.
     */
    @Test
    @LargeTest
    public void testDialogAboutOtherFormsOfBrowsingHistory() throws Exception {
        // Sign in.
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        // Start with the dialog not shown yet.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        UserPrefs.get(mActivityTestRule.getProfile(false))
                                .setBoolean(
                                        Pref.CLEAR_BROWSING_DATA_OTHER_FORMS_OF_HISTORY_DIALOG_SHOWN,
                                        false));

        // History is not selected. We still need to select some other datatype, otherwise the
        // "Clear" button won't be enabled.
        setDataTypesToClear(DialogOption.CLEAR_CACHE);
        final SettingsActivityInterface settingsActivity1 = startPreferences();
        ThreadUtils.runOnUiThreadBlocking(
                new OpenPreferencesEnableDialogAndClickClearRunnable(settingsActivity1));
        mCallbackHelper.waitForCallback(0);

        assertDataTypesCleared(BrowsingDataType.CACHE);

        // The dialog about other forms of history is not shown. The Clear Browsing Data preferences
        // is closed as usual.
        waitForPreferenceScreenClosed(settingsActivity1);
        // Reopen Clear Browsing Data preferences, this time with history selected for clearing.
        setDataTypesToClear(DialogOption.CLEAR_HISTORY);
        final SettingsActivityInterface settingsActivity2 = startPreferences();
        ThreadUtils.runOnUiThreadBlocking(
                new OpenPreferencesEnableDialogAndClickClearRunnable(settingsActivity2));

        // The dialog about other forms of history should now be shown.
        CriteriaHelper.pollUiThread(
                () -> {
                    ClearBrowsingDataFragment fragment =
                            (ClearBrowsingDataFragment) settingsActivity2.getMainFragment();
                    OtherFormsOfHistoryDialogFragment dialog =
                            fragment.getDialogAboutOtherFormsOfBrowsingHistory();
                    Criteria.checkThat(dialog, Matchers.notNullValue());
                    Criteria.checkThat(dialog.getActivity(), Matchers.notNullValue());
                    Criteria.checkThat(dialog.getDialog(), Matchers.notNullValue());
                    Criteria.checkThat(dialog.getDialog().isShowing(), Matchers.is(true));
                });

        // Close that dialog.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ClearBrowsingDataFragment fragment =
                            (ClearBrowsingDataFragment) settingsActivity2.getMainFragment();
                    AlertDialog dialog =
                            (AlertDialog)
                                    fragment.getDialogAboutOtherFormsOfBrowsingHistory()
                                            .getDialog();
                    dialog.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
                });

        // That should close the preference screen as well.
        waitForPreferenceScreenClosed(settingsActivity2);
        if (SettingsInTab.shouldOpenSettingsInTab()) {
            assertFalse(mSettingsActivityTestRule.getActivity().isFinishing());
        }

        mCallbackHelper.waitForCallback(1);
        // Verify history cleared.
        assertDataTypesCleared(BrowsingDataType.HISTORY);

        // Reopen Clear Browsing Data preferences and clear history once again.
        setDataTypesToClear(DialogOption.CLEAR_HISTORY);
        final SettingsActivityInterface settingsActivity3 = startPreferences();
        final Profile expectedProfile = mSettingsActivityTestRule.getFragment().getProfile();
        ThreadUtils.runOnUiThreadBlocking(
                new OpenPreferencesEnableDialogAndClickClearRunnable(settingsActivity3));

        // The dialog about other forms of browsing history is still enabled, and history has been
        // selected for deletion. However, the dialog has already been shown before, and therefore
        // we won't show it again. Expect that the preference screen closes.
        waitForPreferenceScreenClosed(settingsActivity3);

        int[] expectedTypes = new int[] {BrowsingDataType.HISTORY};
        // Should be cleared again.
        verify(mBrowsingDataBridgeMock, times(2))
                .clearBrowsingData(
                        eq(expectedProfile), any(), eq(expectedTypes), anyInt(), any(), any());
    }

    /**
     * Verify that we got the appropriate call to clear browsing data with the given types.
     *
     * @param types Values of BrowsingDataType to remove.
     */
    private void assertDataTypesCleared(int... types) {
        // TODO(yfriedman): Add testing for time period.
        verify(mBrowsingDataBridgeMock)
                .clearBrowsingData(any(), any(), eq(types), eq(DEFAULT_TIME_PERIOD), any(), any());
    }

    /** This presses the 'clear' button on the root preference page. */
    private Runnable getPressClearRunnable(final ClearBrowsingDataFragment preferences) {
        return () -> clickClearButton(preferences);
    }

    /** This presses the clear button in the important sites dialog */
    private Runnable getPressButtonInImportantDialogRunnable(
            final ClearBrowsingDataFragment preferences, final int whichButton) {
        return () -> {
            Assert.assertNotNull(preferences);
            ConfirmImportantSitesDialogFragment dialog =
                    preferences.getImportantSitesDialogFragment();
            ((AlertDialog) dialog.getDialog()).getButton(whichButton).performClick();
        };
    }

    /**
     * This waits until the important dialog fragment & the given number of important sites are
     * shown.
     */
    private void waitForImportantDialogToShow(
            final ClearBrowsingDataFragment preferences, final int numImportantSites) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(preferences, Matchers.notNullValue());
                    Criteria.checkThat(
                            preferences.getImportantSitesDialogFragment(), Matchers.notNullValue());
                    Criteria.checkThat(
                            preferences.getImportantSitesDialogFragment().getDialog(),
                            Matchers.notNullValue());
                    Criteria.checkThat(
                            preferences.getImportantSitesDialogFragment().getDialog().isShowing(),
                            Matchers.is(true));

                    ListView sitesList =
                            preferences.getImportantSitesDialogFragment().getSitesList();
                    Criteria.checkThat(
                            sitesList.getAdapter().getCount(), Matchers.is(numImportantSites));
                    Criteria.checkThat(
                            sitesList.getChildCount(),
                            Matchers.greaterThanOrEqualTo(numImportantSites));
                });
    }

    private void markOriginsAsImportant(final String[] importantOrigins) {
        doAnswer(
                        invocation -> {
                            BrowsingDataBridge.ImportantSitesCallback callback =
                                    invocation.getArgument(1);
                            // Reason '0' is still a reason so just init the array.
                            int[] reasons = new int[importantOrigins.length];
                            callback.onImportantRegisterableDomainsReady(
                                    importantOrigins, importantOrigins, reasons, false);
                            return null;
                        })
                .when(mBrowsingDataBridgeMock)
                .fetchImportantSites(any(), any());

        // Return arbitrary number above 1.
        when(mBrowsingDataBridgeMock.getMaxImportantSites()).thenReturn(3);
    }

    /**
     * Tests that the important sites dialog is shown, and if we don't deselect anything we
     * correctly clear everything.
     */
    @Test
    @MediumTest
    @Feature({"SiteEngagement"})
    public void testImportantSitesDialogNoFiltering() throws Exception {
        // Sign in.
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        final String[] importantOrigins = {"http://www.facebook.com", "https://www.google.com"};
        // First mark our origins as important.
        markOriginsAsImportant(importantOrigins);
        setDataTypesToClear(DialogOption.CLEAR_HISTORY, DialogOption.CLEAR_CACHE);

        ClearBrowsingDataFragment preferences =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();

        // Clear in root preference.
        ThreadUtils.runOnUiThreadBlocking(getPressClearRunnable(preferences));
        // Check that the important sites dialog is shown, and the list is visible.
        waitForImportantDialogToShow(preferences, 2);
        // Clear in important dialog.
        ThreadUtils.runOnUiThreadBlocking(
                getPressButtonInImportantDialogRunnable(preferences, AlertDialog.BUTTON_POSITIVE));
        waitForProgressToComplete(preferences);
        mCallbackHelper.waitForOnly();

        // Verify history cleared.
        assertDataTypesCleared(BrowsingDataType.HISTORY, BrowsingDataType.CACHE);
    }

    /**
     * Tests that the important sites dialog is shown and if we cancel nothing happens.
     *
     * <p>http://crbug.com/41322002
     */
    @Test
    @MediumTest
    @Feature({"SiteEngagement"})
    public void testImportantSitesDialogNoopOnCancel() throws Exception {
        // Sign in.
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        final String[] importantOrigins = {"http://www.facebook.com", "http://www.google.com"};
        // First mark our origins as important.
        markOriginsAsImportant(importantOrigins);
        setDataTypesToClear(DialogOption.CLEAR_HISTORY, DialogOption.CLEAR_CACHE);

        SettingsActivityInterface settingsActivity = startPreferences();
        ClearBrowsingDataFragment fragment =
                (ClearBrowsingDataFragment) settingsActivity.getMainFragment();
        Profile expectedProfile = fragment.getProfile();
        ThreadUtils.runOnUiThreadBlocking(getPressClearRunnable(fragment));
        // Check that the important sites dialog is shown, and the list is visible.
        waitForImportantDialogToShow(fragment, 2);
        // Press the cancel button.
        ThreadUtils.runOnUiThreadBlocking(
                getPressButtonInImportantDialogRunnable(fragment, AlertDialog.BUTTON_NEGATIVE));
        mSettingsActivityTestRule.getActivity().finish();

        // Nothing was cleared.
        verify(mBrowsingDataBridgeMock, never())
                .clearBrowsingData(eq(expectedProfile), any(), any(), anyInt(), any(), any());
    }

    /**
     * Tests that the important sites dialog is shown, we can successfully uncheck options, and
     * clicking clear doesn't clear the protected domain.
     */
    @Test
    @MediumTest
    @Feature({"SiteEngagement"})
    public void testImportantSitesDialog() throws Exception {
        // Sign in.
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        final String kKeepDomain = "https://www.chrome.com";
        final String kClearDomain = "https://www.google.com";

        final String[] importantOrigins = {kKeepDomain, kClearDomain};

        // First mark our origins as important.
        markOriginsAsImportant(importantOrigins);

        setDataTypesToClear(DialogOption.CLEAR_HISTORY, DialogOption.CLEAR_CACHE);

        final SettingsActivityInterface settingsActivity = startPreferences();
        final ClearBrowsingDataFragment fragment =
                (ClearBrowsingDataFragment) settingsActivity.getMainFragment();
        final Profile expectedProfile = fragment.getProfile();

        // Uncheck the first item (our internal web server).
        ThreadUtils.runOnUiThreadBlocking(getPressClearRunnable(fragment));
        waitForImportantDialogToShow(fragment, 2);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ListView sitesList = fragment.getImportantSitesDialogFragment().getSitesList();
                    sitesList.performItemClick(
                            sitesList.getChildAt(0), 0, sitesList.getAdapter().getItemId(0));
                });

        // Check that our server origin is in the set of deselected domains.
        CriteriaHelper.pollUiThread(
                () -> {
                    ConfirmImportantSitesDialogFragment dialog =
                            fragment.getImportantSitesDialogFragment();
                    Criteria.checkThat(
                            dialog.getDeselectedDomains(), Matchers.hasItem(kKeepDomain));
                });

        // Click the clear button.
        ThreadUtils.runOnUiThreadBlocking(
                getPressButtonInImportantDialogRunnable(fragment, AlertDialog.BUTTON_POSITIVE));

        waitForProgressToComplete(fragment);
        mCallbackHelper.waitForOnly();

        int[] expectedTypes = new int[] {BrowsingDataType.HISTORY, BrowsingDataType.CACHE};
        String[] keepDomains = new String[] {kKeepDomain};
        String[] ignoredDomains = new String[] {kClearDomain};

        verify(mBrowsingDataBridgeMock)
                .clearBrowsingData(
                        eq(expectedProfile),
                        any(),
                        eq(expectedTypes),
                        eq(DEFAULT_TIME_PERIOD),
                        eq(keepDomains),
                        eq(ignoredDomains));
    }

    /**
     * Tests that clicking clear twice, before the important sites dialog appears, shows the dialog
     * only once, as a child of the page, and that confirming it clears only once. Two dialogs,
     * shown alongside the page, let one outlive the page once the other cleared and finished it.
     * Regression test for b/580100671.
     */
    @Test
    @MediumTest
    @Feature({"SiteEngagement"})
    public void testImportantSitesDialogShownOnce() throws Exception {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);
        markOriginsAsImportant(new String[] {"http://www.facebook.com", "https://www.google.com"});
        setDataTypesToClear(DialogOption.CLEAR_HISTORY, DialogOption.CLEAR_CACHE);

        ClearBrowsingDataFragment fragment =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();
        Profile expectedProfile = fragment.getProfile();

        // Click twice in one task, so that the second click lands before the first dialog shows.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    clickClearButton(fragment);
                    clickClearButton(fragment);
                });
        waitForImportantDialogToShow(fragment, 2);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    FragmentManager activityFragmentManager =
                            fragment.requireActivity().getSupportFragmentManager();
                    assertEquals(1, countImportantSitesDialogs(activityFragmentManager));
                    assertEquals(1, countImportantSitesDialogs(fragment.getChildFragmentManager()));
                });

        ThreadUtils.runOnUiThreadBlocking(
                getPressButtonInImportantDialogRunnable(fragment, AlertDialog.BUTTON_POSITIVE));
        waitForProgressToComplete(fragment);
        mCallbackHelper.waitForOnly();
        verify(mBrowsingDataBridgeMock, times(1))
                .clearBrowsingData(eq(expectedProfile), any(), any(), anyInt(), any(), any());
    }

    /** Counts the important sites dialogs in {@code fragmentManager} and its descendants. */
    private static int countImportantSitesDialogs(FragmentManager fragmentManager) {
        int count = 0;
        for (Fragment fragment : fragmentManager.getFragments()) {
            if (fragment instanceof ConfirmImportantSitesDialogFragment) ++count;
            if (fragment.isAdded()) {
                count += countImportantSitesDialogs(fragment.getChildFragmentManager());
            }
        }
        return count;
    }

    @Test
    @MediumTest
    public void testTabsCheckbox_SingleInstance() {
        MultiWindowUtils.setInstanceCountForTesting(1);
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Privacy.ClearBrowsingData.TabsEnabled", true);

        ClearBrowsingDataFragment preferences =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();
        CheckBoxPreference checkboxPreference =
                preferences.findPreference(
                        ClearBrowsingDataFragment.getPreferenceKey(DialogOption.CLEAR_TABS));

        assertNotNull(checkboxPreference);
        assertTrue(checkboxPreference.isEnabled());
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testTabsCheckbox_MultiInstance() {
        MultiWindowUtils.setInstanceCountForTesting(3);
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Privacy.ClearBrowsingData.TabsEnabled", false);

        ClearBrowsingDataFragment preferences =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();
        CheckBoxPreference checkboxPreference =
                preferences.findPreference(
                        ClearBrowsingDataFragment.getPreferenceKey(DialogOption.CLEAR_TABS));

        assertNotNull(checkboxPreference);
        assertFalse(checkboxPreference.isEnabled());
        assertEquals(
                ApplicationProvider.getApplicationContext()
                        .getString(R.string.clear_tabs_disabled_summary),
                checkboxPreference.getSummary());
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testSnackbarShown_defaultTimePeriod() throws Exception {
        setDataTypesToClear(DialogOption.CLEAR_CACHE);

        final ClearBrowsingDataFragment preferences =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    clickClearButton(preferences);
                });

        waitForProgressToComplete(preferences);
        mCallbackHelper.waitForOnly();

        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        final String expectedSnackbarMessage =
                activity.getResources().getString(R.string.quick_delete_snackbar_all_time_message);
        waitForSnackbar(expectedSnackbarMessage);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "https://crbug.com/462460128")
    public void testSnackbarShown_changeTimePeriod() throws Exception {
        setDataTypesToClear(DialogOption.CLEAR_CACHE);

        final ClearBrowsingDataFragment preferences =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    changeTimePeriodTo(preferences, TimePeriod.LAST_HOUR);
                    clickClearButton(preferences);
                });

        waitForProgressToComplete(preferences);
        mCallbackHelper.waitForOnly();

        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        final String expectedSnackbarMessage =
                activity.getString(
                        R.string.quick_delete_snackbar_message,
                        TimePeriodUtils.getTimePeriodString(activity, TimePeriod.LAST_HOUR));
        waitForSnackbar(expectedSnackbarMessage);
    }

    @Test
    @MediumTest
    public void testTabsCheckboxHidden_WhenLaunchedFromSearch() {
        mSettingsActivityTestRule.startSettingsActivity(
                ClearBrowsingDataFragment.createFragmentArgs(SearchActivity.class.getName()));
        ClearBrowsingDataFragment fragment = mSettingsActivityTestRule.getFragment();

        CheckBoxPreference checkboxPreference =
                fragment.findPreference(
                        ClearBrowsingDataFragment.getPreferenceKey(DialogOption.CLEAR_TABS));

        assertNull(checkboxPreference);
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.DBD_PASSWORD_REMOVAL_ON_ANDROID)
    public void testPasswordsCheckboxIsHidded_WhenPasswordRemovalAndroidEnabled() {
        ClearBrowsingDataFragment preferences =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();
        CheckBoxPreference checkboxPreference =
                preferences.findPreference(
                        ClearBrowsingDataFragment.getPreferenceKey(DialogOption.CLEAR_PASSWORDS));

        assertNull(checkboxPreference);
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.DBD_PASSWORD_REMOVAL_ON_ANDROID)
    public void testMyActivityLinkOut() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        ClearBrowsingDataFragment fragment =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();
        fragment.setCustomTabLauncher(mCustomTabLauncherMock);

        clickOnPrefWithTitle(
                fragment.getString(
                        R.string.clear_browsing_data_manage_other_google_data_expandable_title));

        verifyPrefWithTextVisible(fragment.getString(R.string.my_activity_link_out_title));
        clickOnPrefWithTitle(fragment.getString(R.string.my_activity_link_out_title));
        verify(mCustomTabLauncherMock).openUrlInCct(any(), eq(UrlConstants.MY_ACTIVITY_URL_IN_CBD));
        assertEquals(
                1,
                mUserActionTester.getActionCount(
                        "Settings.DeleteBrowsingData.MyActivityLinkClick"));
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.DBD_PASSWORD_REMOVAL_ON_ANDROID)
    public void testSearchHistoryLinkOut_GoogleDSE() {
        doReturn(true).when(mTemplateUrlServiceMock).isDefaultSearchEngineGoogle();
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        ClearBrowsingDataFragment fragment =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();
        fragment.setCustomTabLauncher(mCustomTabLauncherMock);

        clickOnPrefWithTitle(
                fragment.getString(
                        R.string.clear_browsing_data_manage_other_google_data_expandable_title));

        Preference searchHistoryPref =
                fragment.findPreference(ClearBrowsingDataFragment.PREF_SEARCH_HISTORY_LINK_OUT);
        assertNotNull(searchHistoryPref);
        verifyPrefWithTextVisible(searchHistoryPref.getTitle().toString());

        Preference searchHistoryPrefOtherDse =
                fragment.findPreference(
                        ClearBrowsingDataFragment.PREF_SEARCH_HISTORY_LINK_OUT_OTHER_DSE);
        assertNotNull(searchHistoryPrefOtherDse);
        assertFalse(searchHistoryPrefOtherDse.isVisible());

        assertEquals(
                fragment.getString(R.string.my_activity_link_out_description),
                searchHistoryPref.getSummary().toString());

        clickOnPrefWithTitle(searchHistoryPref.getTitle().toString());
        verify(mCustomTabLauncherMock)
                .openUrlInCct(any(), eq(UrlConstants.GOOGLE_SEARCH_HISTORY_URL_IN_CBD));
        assertEquals(
                1,
                mUserActionTester.getActionCount(
                        "Settings.DeleteBrowsingData.GoogleSearchHistoryLinkClick"));
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.DBD_PASSWORD_REMOVAL_ON_ANDROID)
    public void testSearchHistoryLinkOut_OtherDSE() {
        doReturn(false).when(mTemplateUrlServiceMock).isDefaultSearchEngineGoogle();
        doReturn(mTemplateUrlMock)
                .when(mTemplateUrlServiceMock)
                .getDefaultSearchEngineTemplateUrl();
        doReturn("DuckDuckGo").when(mTemplateUrlMock).getShortName();

        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        ClearBrowsingDataFragment fragment =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();

        clickOnPrefWithTitle(
                fragment.getString(
                        R.string.clear_browsing_data_manage_other_google_data_expandable_title));

        Preference searchHistoryPref =
                fragment.findPreference(ClearBrowsingDataFragment.PREF_SEARCH_HISTORY_LINK_OUT);
        assertNotNull(searchHistoryPref);
        assertFalse(searchHistoryPref.isVisible());

        Preference searchHistoryOtherDsePref =
                fragment.findPreference(
                        ClearBrowsingDataFragment.PREF_SEARCH_HISTORY_LINK_OUT_OTHER_DSE);
        assertNotNull(searchHistoryOtherDsePref);
        assertFalse(searchHistoryOtherDsePref.isSelectable());

        String summary =
                fragment.getString(
                        R.string.search_history_link_out_description_other_dse, "DuckDuckGo");
        assertEquals(summary, searchHistoryOtherDsePref.getSummary().toString());
        verifyPrefWithTextVisible(summary);
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.DBD_PASSWORD_REMOVAL_ON_ANDROID)
    public void testPasswordManagerLinkOut() {
        DeviceInfo.setGmsVersionCodeForTest("250000000");
        FakeCredentialManagerLauncherFactoryImpl fakeLauncherFactory =
                new FakeCredentialManagerLauncherFactoryImpl();
        CredentialManagerLauncherFactory.setFactoryForTesting(fakeLauncherFactory);
        PasswordCheckupClientHelperFactory.setFactoryForTesting(
                new FakePasswordCheckupClientHelperFactoryImpl());
        FakePasswordManagerBackendSupportHelper fakeBackendHelper =
                new FakePasswordManagerBackendSupportHelper();
        fakeBackendHelper.setBackendPresent(true);
        PasswordManagerBackendSupportHelper.setInstanceForTesting(fakeBackendHelper);
        PayloadCallbackHelper<PendingIntent> successCallbackHelper = new PayloadCallbackHelper<>();
        fakeLauncherFactory.setSuccessCallback(successCallbackHelper::notifyCalled);

        Context context = ApplicationProvider.getApplicationContext();
        fakeLauncherFactory.setIntent(
                PendingIntent.getActivity(
                        context,
                        123,
                        new Intent(context, SettingsActivity.class),
                        PendingIntent.FLAG_IMMUTABLE));

        ClearBrowsingDataFragment fragment =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();

        clickOnPrefWithTitle(
                fragment.getString(
                        R.string.clear_browsing_data_manage_other_google_data_expandable_title));

        String title = fragment.getString(R.string.password_manager_link_out_title);
        verifyPrefWithTextVisible(title);
        clickOnPrefWithTitle(title);

        assertNotNull(successCallbackHelper.getOnlyPayloadBlocking());
        assertEquals(
                1,
                mUserActionTester.getActionCount(
                        "Settings.DeleteBrowsingData.PasswordManagerLinkClick"));
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.DBD_PASSWORD_REMOVAL_ON_ANDROID)
    public void testManageOtherGoogleDataSection() {
        mSigninTestRule.addAccountThenSignin(TestAccounts.ACCOUNT1);

        ClearBrowsingDataFragment fragment =
                (ClearBrowsingDataFragment) startPreferences().getMainFragment();

        String manageOtherGoogleDataSectionTitle =
                fragment.getString(
                        R.string.clear_browsing_data_manage_other_google_data_expandable_title);

        String passwordManagerLinkOutTitle =
                fragment.getString(R.string.password_manager_link_out_title);
        String searchHistoryLinkOutTitle =
                fragment.getString(R.string.search_history_link_out_title);
        String myActivityLinkOutTitle = fragment.getString(R.string.my_activity_link_out_title);

        verifyPrefWithTextVisible(manageOtherGoogleDataSectionTitle);

        // "Manage other Google data" is initially collapsed.
        verifyPrefWithTextHidden(passwordManagerLinkOutTitle);
        verifyPrefWithTextHidden(searchHistoryLinkOutTitle);
        verifyPrefWithTextHidden(myActivityLinkOutTitle);

        // Expand the "Manage other Google data" section and verify content is visible.
        clickOnPrefWithTitle(manageOtherGoogleDataSectionTitle);

        verifyPrefWithTextVisible(passwordManagerLinkOutTitle);
        verifyPrefWithTextVisible(searchHistoryLinkOutTitle);
        verifyPrefWithTextVisible(myActivityLinkOutTitle);

        // After signing out, only the password manager link out must be visible.
        mSigninTestRule.signOut();

        verifyPrefWithTextVisible(passwordManagerLinkOutTitle);
        verifyPrefWithTextHidden(searchHistoryLinkOutTitle);
        verifyPrefWithTextHidden(myActivityLinkOutTitle);
    }

    private ViewPresence<View> scrollToAndWaitForPrefWithText(String text) {
        ViewPresence<View> recyclerView =
                waitForView(
                        allOf(
                                withId(R.id.recycler_view),
                                isDescendantOfA(withId(R.id.preferences_detail))));
        AtomicReference<ViewPresence<View>> prefView = new AtomicReference<>();
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    recyclerView.performViewAction(
                            RecyclerViewActions.scrollTo(hasDescendant(withText(text))));
                    try {
                        prefView.set(
                                expectView(
                                        allOf(
                                                withText(text),
                                                isDescendantOfA(withId(R.id.preferences_detail)))));
                    } catch (TravelException e) {
                        throw new CriteriaNotSatisfiedException(e);
                    }
                });
        return prefView.get();
    }

    private void clickOnPrefWithTitle(String title) {
        scrollToAndWaitForPrefWithText(title).click();
    }

    private void verifyPrefWithTextVisible(String text) {
        scrollToAndWaitForPrefWithText(text);
    }

    private void verifyPrefWithTextHidden(String text) {
        onView(withText(text)).check(doesNotExist());
    }

    /**
     * Wait for the snackbar to show post deletion. SettingsActivity finishes after deleting, so the
     * snackbar shows on the main activity. Settings in a tab stays open on the parent settings page
     * instead, so the snackbar shows on the settings host activity.
     */
    private void waitForSnackbar(String expectedSnackbarMessage) {
        Activity activity =
                SettingsInTab.shouldOpenSettingsInTab()
                        ? mSettingsActivityTestRule.getActivity()
                        : mActivityTestRule.getActivity();
        CriteriaHelper.pollUiThread(
                () -> {
                    SnackbarManager snackbarManager =
                            ((SnackbarManager.SnackbarManageable) activity).getSnackbarManager();
                    Criteria.checkThat(snackbarManager.isShowing(), Matchers.is(true));
                    TextView snackbarMessage = activity.findViewById(R.id.snackbar_message);
                    Criteria.checkThat(snackbarMessage, Matchers.notNullValue());
                    Criteria.checkThat(
                            snackbarMessage.getText().toString(),
                            Matchers.is(expectedSnackbarMessage));
                });
    }

    private void setDataTypesToClear(final Integer... typesToClear) {
        Set<Integer> typesToClearSet = new ArraySet<>(Arrays.asList(typesToClear));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (@DialogOption Integer option : ClearBrowsingDataFragment.getAllOptions()) {
                        boolean enabled = typesToClearSet.contains(option);
                        when(mBrowsingDataBridgeMock.getBrowsingDataDeletionPreference(
                                        any(), eq(ClearBrowsingDataFragment.getDataType(option))))
                                .thenReturn(enabled);
                    }
                });
    }

    // TODO(crbug.com/40846557): Move this to a test util class.
    private ViewAction clickOnSignOutLink() {
        return new ViewAction() {
            @Override
            public Matcher<View> getConstraints() {
                return Matchers.instanceOf(TextView.class);
            }

            @Override
            public String getDescription() {
                return "Clicks on the sign out link in the clear browsing data footer";
            }

            @Override
            public void perform(UiController uiController, View view) {
                TextView textView = (TextView) view;
                Spanned spannedString = (Spanned) textView.getText();
                ClickableSpan[] spans =
                        spannedString.getSpans(0, spannedString.length(), ClickableSpan.class);
                if (spans.length != 1) {
                    throw new NoMatchingViewException.Builder()
                            .includeViewHierarchy(true)
                            .withRootView(textView)
                            .build();
                }
                spans[0].onClick(view);
            }
        };
    }
}
