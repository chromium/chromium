// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabbed_mode;

import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.verify;

import static org.chromium.base.test.transit.ViewFinder.waitForNoView;
import static org.chromium.base.test.transit.ViewFinder.waitForView;

import android.app.Activity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;

import androidx.annotation.Nullable;
import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TestName;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarSceneLayer;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarSceneLayerJni;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarSettingChangeOrigin;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManagerSupplier;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicUtils;
import org.chromium.chrome.browser.glic.settings.GlicNavigationUtils;
import org.chromium.chrome.browser.metrics.UmaSessionStats;
import org.chromium.chrome.browser.metrics.UmaSessionStatsJni;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.preferences.ProfilePreferenceKeys;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.segmentation_platform.SegmentationPlatformServiceFactory;
import org.chromium.chrome.browser.share.send_tab_to_self.EntryPointDisplayReason;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridge;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridgeJni;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.toolbar.top.TopToolbarCoordinator;
import org.chromium.chrome.browser.toolbar.top.tab_strip.TabStripTransitionCoordinator;
import org.chromium.chrome.browser.toolbar.top.tab_strip.TabStripTransitionCoordinator.TabStripTransitionObserver;
import org.chromium.chrome.browser.ui.app_rating.AppRatingManager;
import org.chromium.chrome.browser.ui.app_rating.AppRatingManagerFactory;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.chrome.browser.user_education.UserEducationUtils.OptionalPromoType;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.testhtmls.NavigatePageStations;
import org.chromium.chrome.test.util.browser.signin.SigninTestRule;
import org.chromium.components.bookmarks.BookmarkBarVisibilityState;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.policy.test.annotations.Policies;
import org.chromium.components.policy.test.annotations.Policies.Add;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.SearchEngineChoiceService;
import org.chromium.components.segmentation_platform.ClassificationResult;
import org.chromium.components.segmentation_platform.SegmentationPlatformConstants;
import org.chromium.components.segmentation_platform.SegmentationPlatformService;
import org.chromium.components.segmentation_platform.prediction_status.PredictionStatus;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.variations.SyntheticTrialAnnotationMode;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.base.DeviceFormFactor;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeoutException;

/** Tests for {@link TabbedRootUiCoordinator}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
public class TabbedRootUiCoordinatorTest {
    private static final String OPTIONAL_PROMO_HISTOGRAM = "Startup.Android.OptionalPromoTypeShown";

    @Rule public SigninTestRule mSigninTestRule = new SigninTestRule();
    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule public TestName mTestName = new TestName();

    @Rule public MockitoRule mockito = MockitoJUnit.rule();

    private WebPageStation mPage;
    private Profile mProfile;
    private TabbedRootUiCoordinator mTabbedRootUiCoordinator;
    private @Nullable Callback<ClassificationResult> mSegmentationCallback;

    @Mock private BookmarkBarSceneLayer.Natives mBookmarkBarSceneLayerJni;
    @Mock private SearchEngineChoiceService mSearchEngineChoiceService;
    @Mock private Tracker mTracker;
    @Mock private UmaSessionStats.Natives mUmaSessionStatsJniMock;
    @Mock private SegmentationPlatformService mSegmentationService;
    @Mock private AppRatingManager mAppRatingManager;

    @Before
    public void setUp() {
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
        BookmarkBarSceneLayerJni.setInstanceForTesting(mBookmarkBarSceneLayerJni);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SearchEngineChoiceService.setInstanceForTests(mSearchEngineChoiceService);
                    doReturn(false).when(mSearchEngineChoiceService).isDeviceChoiceDialogEligible();
                });

        TabbedRootUiCoordinator.setDisableTopControlsAnimationsForTesting(true);
        GlicEnabling.setEnabledForTesting(false);
    }

    @After
    public void tearDown() {
        mSigninTestRule.signOut();
        TrackerFactory.setTrackerForTests(null);
        GlicNavigationUtils.setLauncher(null);
    }

    private void registerBookmarkBarPrefsResetter() {
        ResettersForTesting.register(
                () -> {
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> {
                                if (mProfile != null) {
                                    PrefService prefService = UserPrefs.get(mProfile);
                                    prefService.clearPref(Pref.SHOW_BOOKMARK_BAR);
                                    prefService.clearPref(Pref.BOOKMARK_BAR_VISIBILITY_STATE);
                                    prefService.clearPref(
                                            Pref.BOOKMARK_BAR_DEVICE_SHOW_BOOKMARK_BAR);
                                    prefService.clearPref(
                                            Pref.BOOKMARK_BAR_DEVICE_VISIBILITY_STATE);
                                }
                            });
                });
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.PHONE})
    @DisabledTest
    // TODO(crbug.com/447525636): Re-enable tests.
    public void testTopControlsHeightWithBookmarkBarOnPhone() {
        mPage = mActivityTestRule.startOnBlankPage();
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    testTopControlsHeightWithBookmarkBar(/* expectBookmarkBar= */ false);
                });
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testTopControlsHeightWithBookmarkBarOnTablet() {
        registerBookmarkBarPrefsResetter();
        BookmarkBarUtils.setBookmarkBarVisibleForTesting(true);
        mPage = mActivityTestRule.startOnBlankPage();
        mProfile = mActivityTestRule.getProfile(/* incognito= */ false);
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    final ChromeTabbedActivity activity = mActivityTestRule.getActivity();

                    // Enable the bookmark bar setting for the test.
                    BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                            activity.getProfileProviderSupplier().get().getOriginalProfile(),
                            true,
                            /* fromKeyboardShortcut= */ false);
                    testTopControlsHeightWithBookmarkBar(/* expectBookmarkBar= */ true);
                });
    }

    @Test
    @MediumTest
    @Add({@Policies.Item(key = "BrowserSignin", string = "2")})
    @CommandLineFlags.Remove({ChromeSwitches.DISABLE_STARTUP_PROMOS})
    public void testForcedSignin() {
        mSigninTestRule.addAccountThenSigninAndEnableHistorySync(TestAccounts.ACCOUNT1);

        // The user is already signed in at first, so the fullscreen signin prompt is not displayed.
        mPage = mActivityTestRule.startOnBlankPage();
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();
        waitForNoView(withText(R.string.signin_fre_title_signin_forced_by_policy));

        // The fullscreen prompt should be displayed upon signout.
        mSigninTestRule.signOut();
        waitForView(withText(R.string.signin_fre_title_signin_forced_by_policy));
    }

    /**
     * Regression test for crbug.com/561505435: the forced sign-in prompt must be displayed on
     * sign-out even when the startup promo path is skipped.
     */
    @Test
    @MediumTest
    @Add({@Policies.Item(key = "BrowserSignin", string = "2")})
    @CommandLineFlags.Add({ChromeSwitches.DISABLE_STARTUP_PROMOS})
    public void testForcedSigninWhenStartupPromosDisabled() {
        mSigninTestRule.addAccountThenSigninAndEnableHistorySync(TestAccounts.ACCOUNT1);

        // The user is already signed in at first, so the fullscreen signin prompt is not displayed.
        mPage = mActivityTestRule.startOnBlankPage();
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();
        waitForNoView(withText(R.string.signin_fre_title_signin_forced_by_policy));

        // The fullscreen prompt should be displayed upon signout, without waiting for the activity
        // to be resumed again.
        mSigninTestRule.signOut();
        waitForView(withText(R.string.signin_fre_title_signin_forced_by_policy));
    }

    @Test
    @LargeTest
    @Add({@Policies.Item(key = "BrowserSignin", string = "2")})
    @CommandLineFlags.Remove({ChromeSwitches.DISABLE_STARTUP_PROMOS})
    public void testForcedSigninWhenSigninNotAllowed() {
        mSigninTestRule.addAccountThenSigninAndEnableHistorySync(TestAccounts.ACCOUNT1);

        // The user is already signed in at first, so the fullscreen signin prompt is not displayed.
        mPage = mActivityTestRule.startOnBlankPage();
        waitForNoView(withText(R.string.signin_fre_title_signin_forced_by_policy));

        // Mock ExternalAuthUtils to simulate Google Play Services missing, making signin not
        // allowed.
        ExternalAuthUtils externalAuthUtils = mock(ExternalAuthUtils.class);
        doReturn(true).when(externalAuthUtils).isGooglePlayServicesMissing(any());
        ExternalAuthUtils.setInstanceForTesting(externalAuthUtils);

        // The fullscreen prompt should not be displayed upon signout because signin is not allowed.
        mSigninTestRule.signOut();
        assertEquals(
                ActivityState.RESUMED, ApplicationStatus.getStateForActivity(mPage.getActivity()));
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    @CommandLineFlags.Remove({ChromeSwitches.DISABLE_STARTUP_PROMOS})
    @CommandLineFlags.Add({"variations-override-country=ca"})
    public void testAppRatingPromoPending_FinishesStartupFlowWhenShown() {
        startWithAppRatingPromoPending();

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        OPTIONAL_PROMO_HISTOGRAM, OptionalPromoType.APP_RATING_PROMPT);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNotNull(mSegmentationCallback);
                    mSegmentationCallback.onResult(
                            new ClassificationResult(
                                    PredictionStatus.SUCCEEDED,
                                    new String[] {
                                        SegmentationPlatformConstants.SEARCH_USER_MODEL_LABEL_HIGH
                                    },
                                    /* requestId= */ 0L));
                    verify(mTracker).notifyEvent(EventConstants.ANDROID_STARTUP_PROMO_SHOWN);
                    verify(mAppRatingManager).requestAndShowReviewFlow(any(), any());
                    verify(mTracker, never())
                            .shouldTriggerHelpUi(
                                    FeatureConstants.READ_LATER_APP_MENU_BOOKMARKS_FEATURE);
                });
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    @CommandLineFlags.Remove({ChromeSwitches.DISABLE_STARTUP_PROMOS})
    @CommandLineFlags.Add({"variations-override-country=ca"})
    public void testAppRatingPromoPending_FinishesStartupFlowWhenNotShown() {
        startWithAppRatingPromoPending();

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        OPTIONAL_PROMO_HISTOGRAM, OptionalPromoType.NONE_SHOWN);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNotNull(mSegmentationCallback);
                    mSegmentationCallback.onResult(
                            new ClassificationResult(
                                    PredictionStatus.FAILED,
                                    /* orderedLabels= */ new String[] {},
                                    /* requestId= */ 0L));
                    verify(mTracker, never())
                            .notifyEvent(EventConstants.ANDROID_STARTUP_PROMO_SHOWN);
                    // The cold-start IPHs held back while App Rating was pending now run.
                    verify(mTracker)
                            .shouldTriggerHelpUi(
                                    FeatureConstants.READ_LATER_APP_MENU_BOOKMARKS_FEATURE);
                });
        histogramWatcher.assertExpected();
    }

    /** Starts Chrome so the App Rating promo is waiting on its segmentation result. */
    private void startWithAppRatingPromoPending() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(
                        ChromePreferenceKeys.PROMOS_SKIPPED_ON_FIRST_START, /* value= */ true);
        ResettersForTesting.register(
                () -> {
                    ChromeSharedPreferences.getInstance()
                            .removeKey(ChromePreferenceKeys.PROMOS_SKIPPED_ON_FIRST_START);
                    AppRatingManagerFactory.setInstanceForTesting(null);
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> {
                                if (mProfile != null) {
                                    UserPrefs.get(mProfile).clearPref(Pref.APP_RATING_PROMPT_SHOWN);
                                }
                            });
                });

        doReturn(true).when(mTracker).isInitialized();
        doAnswer(
                        invocation -> {
                            invocation
                                    .<Callback<Boolean>>getArgument(0)
                                    .onResult(/* result= */ true);
                            return null;
                        })
                .when(mTracker)
                .addOnInitializedCallback(any());
        doReturn(true)
                .when(mTracker)
                .wouldTriggerHelpUi(eq(FeatureConstants.APP_RATING_PROMPT_FEATURE), any());
        doReturn(true)
                .when(mTracker)
                .shouldTriggerHelpUi(eq(FeatureConstants.APP_RATING_PROMPT_FEATURE), any());
        TrackerFactory.setTrackerForTests(mTracker);

        doAnswer(
                        invocation -> {
                            mSegmentationCallback = invocation.getArgument(3);
                            return null;
                        })
                .when(mSegmentationService)
                .getClassificationResult(
                        eq(SegmentationPlatformConstants.POWER_USER_KEY), any(), any(), any());
        SegmentationPlatformServiceFactory.setForTests(mSegmentationService);
        AppRatingManagerFactory.setInstanceForTesting(mAppRatingManager);

        HistogramWatcher noRecordWatcher =
                HistogramWatcher.newBuilder().expectNoRecords(OPTIONAL_PROMO_HISTOGRAM).build();
        mActivityTestRule.startFromLauncherAtNtp();
        mProfile = mActivityTestRule.getProfile(/* incognito= */ false);
        CriteriaHelper.pollUiThread(
                () -> mSegmentationCallback != null, "App Rating never asked for segmentation.");

        // While App Rating is pending, startup must not record a shown promo, show cold-start IPHs,
        // or log the histogram.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verify(mTracker, never())
                            .notifyEvent(EventConstants.ANDROID_STARTUP_PROMO_SHOWN);
                    verify(mTracker, never())
                            .shouldTriggerHelpUi(
                                    FeatureConstants.READ_LATER_APP_MENU_BOOKMARKS_FEATURE);
                });
        noRecordWatcher.assertExpected();
    }

    private void testTopControlsHeightWithBookmarkBar(boolean expectBookmarkBar) {
        // Verify bookmark bar (in-)existence.
        final var activity = mActivityTestRule.getActivity();
        final @Nullable var bookmarkBar = activity.findViewById(R.id.bookmark_bar);
        assertThat(bookmarkBar != null).isEqualTo(expectBookmarkBar);

        // Verify browser controls manager existence.
        final var browserControlsManager =
                BrowserControlsManagerSupplier.getValueOrNullFrom(activity.getWindowAndroid());
        assertNotNull(browserControlsManager);

        // Verify toolbar existence.
        final var toolbarManager = mTabbedRootUiCoordinator.getToolbarManagerSupplier().get();
        assertNotNull(toolbarManager);
        final var toolbar = toolbarManager.getToolbar();
        assertNotNull(toolbar);

        // Verify top controls height.
        final int tabStripHeight = toolbar.getTabStripHeight();
        final int toolbarHeight = toolbar.getHeight();
        final int bookmarkBarHeight = bookmarkBar != null ? bookmarkBar.getHeight() : 0;
        assertEquals(
                "Verify top controls height.",
                tabStripHeight + toolbarHeight + bookmarkBarHeight,
                browserControlsManager.getTopControlsHeight());
    }

    @Test
    @MediumTest
    public void testActivityTitle() {
        mPage = mActivityTestRule.startOnBlankPage();
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();

        final ChromeTabbedActivity activity = mPage.getActivity();
        EmbeddedTestServer testServer = mActivityTestRule.getTestServer();

        mPage =
                mPage.openUrlInNewTab(
                        testServer.getURL(NavigatePageStations.PATH_ONE),
                        WebPageStation.newBuilder().withExpectedTitle("One"));
        assertTrue(
                "Activity title should contain tab title.",
                activity.getTitle().toString().contains("One"));

        mPage =
                mPage.openUrlInNewTab(
                        testServer.getURL(NavigatePageStations.PATH_TWO),
                        WebPageStation.newBuilder().withExpectedTitle("Two"));
        assertTrue(
                "Activity title should contain tab title.",
                activity.getTitle().toString().contains("Two"));

        mPage =
                mPage.loadPageProgrammatically(
                        testServer.getURL(NavigatePageStations.PATH_THREE),
                        WebPageStation.newBuilder().withExpectedTitle("Three"));
        assertTrue(
                "Activity title should contain tab title.",
                activity.getTitle().toString().contains("Three"));

        String tabSwitcherLabel =
                activity.getResources().getString(R.string.accessibility_tab_switcher_title);
        mPage.openRegularTabSwitcher();
        assertTrue(
                "Activity title should contain GTS label.",
                activity.getTitle().toString().contains(tabSwitcherLabel));
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.ONLY_TABLET})
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testToggleTabStripMetrics() {
        registerVerticalTabsPrefsResetter();
        mPage = mActivityTestRule.startOnBlankPage();
        mProfile = mActivityTestRule.getProfile(/* incognito= */ false);
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();

        // Ensure we start with VT disabled.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ProfileSharedPreferences.getForProfileToken(
                                    ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                            .writeBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, false);
                    UserPrefs.get(mProfile).clearPref(Pref.VERTICAL_TABS_ENABLED_TIMESTAMP);
                });

        // 1. Toggle ON: HT -> VT.
        ThreadUtils.runOnUiThreadBlocking(() -> mTabbedRootUiCoordinator.toggleTabStrip());

        // Verify preference is set to true, and timestamp is stored.
        assertTrue(
                ProfileSharedPreferences.getForProfileToken(
                                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                        .readBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, false));
        long startTime =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                UserPrefs.get(mProfile)
                                        .getLong(Pref.VERTICAL_TABS_ENABLED_TIMESTAMP));
        assertTrue(startTime > 0);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher("Android.VerticalTabs.DurationEnabled");

        mFakeTimeTestRule.advanceMillis(5);

        // 2. Toggle OFF: VT -> HT
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabbedRootUiCoordinator.toggleTabStrip();
                });

        // Verify preference is set to false, and timestamp is cleared.
        assertFalse(
                ProfileSharedPreferences.getForProfileToken(
                                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                        .readBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, false));
        assertEquals(
                0L,
                (long)
                        ThreadUtils.runOnUiThreadBlocking(
                                () ->
                                        UserPrefs.get(mProfile)
                                                .getLong(Pref.VERTICAL_TABS_ENABLED_TIMESTAMP)));

        // Verify histogram was logged.
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.ONLY_TABLET})
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testTabCountOnToggle_ToggleTabStrip() {
        startWithVerticalTabsDisabledAndTwoTabs();
        createTabGroupForActivityTab();
        setThisWindowAsLastAccessed();
        int tabCount = getRegularTabCount();
        int tabGroupCount = getRegularTabGroupCount();

        // Toggle ON: HT -> VT.
        var enableWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.VerticalTabs.TabCountOnToggle.Enable", tabCount)
                        .expectNoRecords("Android.VerticalTabs.TabCountOnToggle.Disable")
                        .expectIntRecord(
                                "Android.VerticalTabs.TabGroupCountOnToggle.Enable", tabGroupCount)
                        .expectNoRecords("Android.VerticalTabs.TabGroupCountOnToggle.Disable")
                        .build();
        ThreadUtils.runOnUiThreadBlocking(() -> mTabbedRootUiCoordinator.toggleTabStrip());
        enableWatcher.assertExpected();

        // Toggle OFF: VT -> HT.
        var disableWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.VerticalTabs.TabCountOnToggle.Disable", tabCount)
                        .expectNoRecords("Android.VerticalTabs.TabCountOnToggle.Enable")
                        .expectIntRecord(
                                "Android.VerticalTabs.TabGroupCountOnToggle.Disable", tabGroupCount)
                        .expectNoRecords("Android.VerticalTabs.TabGroupCountOnToggle.Enable")
                        .build();
        ThreadUtils.runOnUiThreadBlocking(() -> mTabbedRootUiCoordinator.toggleTabStrip());
        disableWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.ONLY_TABLET})
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testTabCountOnToggle_PrefWrite() {
        startWithVerticalTabsDisabledAndTwoTabs();
        createTabGroupForActivityTab();
        setThisWindowAsLastAccessed();
        int tabCount = getRegularTabCount();
        int tabGroupCount = getRegularTabGroupCount();

        // Writing the preference directly, as the settings page does, also records.
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.VerticalTabs.TabCountOnToggle.Enable", tabCount)
                        .expectIntRecord(
                                "Android.VerticalTabs.TabGroupCountOnToggle.Enable", tabGroupCount)
                        .build();
        ThreadUtils.runOnUiThreadBlocking(
                () -> VerticalTabUtils.setVerticalTabsEnabled(mPage.getActivity(), true));
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.ONLY_TABLET})
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testTabCountOnToggle_NotLastAccessedWindow() {
        startWithVerticalTabsDisabledAndTwoTabs();
        int currentInstanceId =
                mPage.getActivity().getMultiInstanceMangerForTesting().getCurrentInstanceId();
        MultiWindowUtils.setLastAccessedWindowIdForTesting(currentInstanceId + 1);

        // Another window was used more recently, so this window should not record.
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.VerticalTabs.TabCountOnToggle.Enable")
                        .expectNoRecords("Android.VerticalTabs.TabCountOnToggle.Disable")
                        .expectNoRecords("Android.VerticalTabs.TabGroupCountOnToggle.Enable")
                        .expectNoRecords("Android.VerticalTabs.TabGroupCountOnToggle.Disable")
                        .build();
        ThreadUtils.runOnUiThreadBlocking(() -> mTabbedRootUiCoordinator.toggleTabStrip());
        histogramWatcher.assertExpected();
    }

    /** Starts the activity with Vertical Tabs disabled and two regular tabs open. */
    private void startWithVerticalTabsDisabledAndTwoTabs() {
        registerVerticalTabsPrefsResetter();
        ProfileSharedPreferences.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                .writeBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, false);
        mPage = mActivityTestRule.startOnBlankPage();
        mProfile = mActivityTestRule.getProfile(/* incognito= */ false);
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();
        mActivityTestRule.loadUrlInNewTab(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        CriteriaHelper.pollUiThread(() -> getRegularTabCount() == 2);
    }

    /** Marks the test activity's window as the most recently accessed Chrome window. */
    private void setThisWindowAsLastAccessed() {
        MultiWindowUtils.setLastAccessedWindowIdForTesting(
                mPage.getActivity().getMultiInstanceMangerForTesting().getCurrentInstanceId());
    }

    private int getRegularTabCount() {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mPage.getActivity()
                                .getTabModelSelector()
                                .getModel(/* incognito= */ false)
                                .getCount());
    }

    /** Puts the activity's current tab into its own tab group. */
    private void createTabGroupForActivityTab() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ChromeTabbedActivity activity = mPage.getActivity();
                    activity.getTabModelSelector()
                            .getModel(/* incognito= */ false)
                            .createSingleTabGroup(activity.getActivityTab());
                });
        CriteriaHelper.pollUiThread(() -> getRegularTabGroupCount() == 1);
    }

    private int getRegularTabGroupCount() {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mPage.getActivity()
                                .getTabModelSelector()
                                .getModel(/* incognito= */ false)
                                .getTabGroupCount());
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.ONLY_TABLET})
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testGlicToolbarButtonWithVerticalTabs_SidePanelFormFactor() {
        startWithVerticalTabsAndGlic(/* isSidePanelFormFactor= */ true);

        // The pinned tab strip Glic button moves to the toolbar.
        assertTrue(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> getTopToolbarCoordinator().shouldShowGlicToolbarButton()));
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.ONLY_TABLET})
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testGlicToolbarButtonWithVerticalTabs_NotSidePanelFormFactor() {
        // Foldables use the Glic bottom sheet and have no tab strip Glic button, so Glic must not
        // be pinned, which would hide the adaptive toolbar Glic button.
        startWithVerticalTabsAndGlic(/* isSidePanelFormFactor= */ false);

        assertFalse(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> getTopToolbarCoordinator().shouldShowGlicToolbarButton()));
    }

    @Test
    @MediumTest
    @EnableFeatures({
        ChromeFeatureList.GLIC,
        ChromeFeatureList.GLIC_ACTOR,
        ChromeFeatureList.TAB_BOTTOM_SHEET
    })
    public void testGlicUiCoordinatorCreatedWhenGlicActorEnabled() {
        startWithGlic();

        assertNotNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mTabbedRootUiCoordinator.getGlicUiCoordinatorForTesting()));
    }

    @Test
    @MediumTest
    @EnableFeatures({ChromeFeatureList.GLIC, ChromeFeatureList.TAB_BOTTOM_SHEET})
    @DisableFeatures(ChromeFeatureList.GLIC_ACTOR)
    public void testGlicUiCoordinatorNotCreatedWhenGlicActorDisabled() {
        startWithGlic();

        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mTabbedRootUiCoordinator.getGlicUiCoordinatorForTesting()));
    }

    @Test
    @MediumTest
    @EnableFeatures({ChromeFeatureList.GLIC, ChromeFeatureList.GLIC_ACTOR})
    public void testActorUrlFocusListenerRegisteredWhenGlicActorEnabled() {
        startWithGlic();

        assertNotNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mTabbedRootUiCoordinator.getActorUrlFocusChangeListenerForTesting()));
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.GLIC)
    @DisableFeatures(ChromeFeatureList.GLIC_ACTOR)
    public void testActorUrlFocusListenerNotRegisteredWhenGlicActorDisabled() {
        startWithGlic();

        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mTabbedRootUiCoordinator.getActorUrlFocusChangeListenerForTesting()));
    }

    private void startWithGlic() {
        GlicEnabling.setEnabledForTesting(true);
        mPage = mActivityTestRule.startOnBlankPage();
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();
    }

    private void startWithVerticalTabsAndGlic(boolean isSidePanelFormFactor) {
        GlicEnabling.setEnabledForTesting(true);
        GlicUtils.setIsSidePanelFormFactorForTesting(isSidePanelFormFactor);
        VerticalTabUtils.setVerticalTabsEnabled(ContextUtils.getApplicationContext(), true);
        ResettersForTesting.register(VerticalTabUtils::resetSharedPrefsForTesting);

        mPage = mActivityTestRule.startOnBlankPage();
        // Vertical tabs are set up asynchronously, together with the pinned Glic state.
        mPage.expectVerticalTabs();
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();
    }

    private TopToolbarCoordinator getTopToolbarCoordinator() {
        return mTabbedRootUiCoordinator
                .getToolbarManagerSupplier()
                .get()
                .getTopToolbarCoordinator();
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.ONLY_TABLET})
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testVerticalTabsSyntheticFieldTrial_StartupAndToggle() {
        UmaSessionStatsJni.setInstanceForTesting(mUmaSessionStatsJniMock);

        // Ensure we start with VT disabled.
        ProfileSharedPreferences.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                .writeBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, false);

        // Start activity. This will trigger onFinishNativeInitialization.
        mPage = mActivityTestRule.startOnBlankPage();
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();

        // Verify startup registration (should be Disabled because preference is false).
        verify(mUmaSessionStatsJniMock)
                .registerSyntheticFieldTrial(
                        "VerticalTabsAndroid", "Disabled", SyntheticTrialAnnotationMode.NEXT_LOG);

        // Reset mock to verify toggle registration.
        reset(mUmaSessionStatsJniMock);

        // Toggle ON: HT -> VT
        ThreadUtils.runOnUiThreadBlocking(() -> mTabbedRootUiCoordinator.toggleTabStrip());

        // Verify toggle registration (should be Enabled).
        verify(mUmaSessionStatsJniMock)
                .registerSyntheticFieldTrial(
                        "VerticalTabsAndroid", "Enabled", SyntheticTrialAnnotationMode.NEXT_LOG);

        // Reset mock again.
        reset(mUmaSessionStatsJniMock);

        // Toggle OFF: VT -> HT
        ThreadUtils.runOnUiThreadBlocking(() -> mTabbedRootUiCoordinator.toggleTabStrip());

        // Verify toggle registration (should be Disabled).
        verify(mUmaSessionStatsJniMock)
                .registerSyntheticFieldTrial(
                        "VerticalTabsAndroid", "Disabled", SyntheticTrialAnnotationMode.NEXT_LOG);
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.ONLY_TABLET})
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testCanActivateTabLayoutToggleMenu_SwitchingInProgress() {
        ProfileSharedPreferences.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                .writeBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, false);

        mPage = mActivityTestRule.startOnBlankPage();
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(
                            mTabbedRootUiCoordinator
                                    .canActivateTabLayoutToggleMenu()
                                    .getAsBoolean());

                    // 1. Toggle ON: HT -> VT. Immediately after starting, switching is in progress.
                    mTabbedRootUiCoordinator.toggleTabStrip();
                    assertFalse(
                            mTabbedRootUiCoordinator
                                    .canActivateTabLayoutToggleMenu()
                                    .getAsBoolean());
                });

        // Wait for the transition to Vertical Tabs to complete.
        CriteriaHelper.pollUiThread(
                () -> mTabbedRootUiCoordinator.canActivateTabLayoutToggleMenu().getAsBoolean());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // 2. Toggle OFF: VT -> HT. Immediately after starting, switching is in
                    // progress.
                    mTabbedRootUiCoordinator.toggleTabStrip();
                    assertFalse(
                            mTabbedRootUiCoordinator
                                    .canActivateTabLayoutToggleMenu()
                                    .getAsBoolean());
                });

        // Wait for the transition back to Horizontal Tabs to complete.
        CriteriaHelper.pollUiThread(
                () -> mTabbedRootUiCoordinator.canActivateTabLayoutToggleMenu().getAsBoolean());
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.ONLY_TABLET})
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testCanActivateTabLayoutToggleMenu_NonForegroundActivity() {
        ProfileSharedPreferences.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                .writeBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, false);

        mPage = mActivityTestRule.startOnBlankPage();
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();

        Activity otherActivity = ThreadUtils.runOnUiThreadBlocking(Activity::new);
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        // Simulate another Activity in multi-window mode becoming the focused
                        // foreground Activity.
                        ApplicationStatus.onStateChangeForTesting(
                                otherActivity, ActivityState.CREATED);
                        ApplicationStatus.onStateChangeForTesting(
                                otherActivity, ActivityState.RESUMED);

                        // A non-foreground Activity should not set switching in progress when the
                        // preference changes.
                        mTabbedRootUiCoordinator.toggleTabStrip();
                        assertTrue(
                                mTabbedRootUiCoordinator
                                        .canActivateTabLayoutToggleMenu()
                                        .getAsBoolean());
                    });
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        ApplicationStatus.onStateChangeForTesting(
                                otherActivity, ActivityState.DESTROYED);
                        ApplicationStatus.onStateChangeForTesting(
                                mPage.getActivity(), ActivityState.RESUMED);
                    });
        }
    }

    @Test
    @MediumTest
    @Restriction({DeviceFormFactor.ONLY_TABLET})
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testToggleVerticalTabs_ShowsTabList() throws TimeoutException {
        registerVerticalTabsPrefsResetter();
        ProfileSharedPreferences.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                .writeBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, false);
        mPage = mActivityTestRule.startOnBlankPage();
        mProfile = mActivityTestRule.getProfile(/* incognito= */ false);
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        Tab tab =
                mActivityTestRule.loadUrlInNewTab(
                        mActivityTestRule.getTestServer().getURL(NavigatePageStations.PATH_ONE));
        CriteriaHelper.pollUiThread(() -> tab.getTitle().equals("One"));

        // Turn Vertical Tabs on.
        ThreadUtils.runOnUiThreadBlocking(() -> mTabbedRootUiCoordinator.toggleTabStrip());
        waitForVerticalTabList(activity, /* tabCount= */ 2, /* selectedTitle= */ "One");

        // Turn Vertical Tabs off and wait for the horizontal tab strip to finish showing.
        TabStripTransitionCoordinator transitionCoordinator =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> activity.getToolbarManager().getTabStripTransitionCoordinator());
        assertNotNull(transitionCoordinator);
        CallbackHelper tabStripShown = new CallbackHelper();
        TabStripTransitionObserver observer =
                success -> {
                    if (success) tabStripShown.notifyCalled();
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    transitionCoordinator.addObserver(observer);
                    mTabbedRootUiCoordinator.toggleTabStrip();
                });
        tabStripShown.waitForNext();
        ThreadUtils.runOnUiThreadBlocking(() -> transitionCoordinator.removeObserver(observer));
        CriteriaHelper.pollUiThread(
                () ->
                        activity.findViewById(R.id.vertical_tab_rail_container) == null
                                && mTabbedRootUiCoordinator
                                        .canActivateTabLayoutToggleMenu()
                                        .getAsBoolean());

        // Turn Vertical Tabs on again.
        ThreadUtils.runOnUiThreadBlocking(() -> mTabbedRootUiCoordinator.toggleTabStrip());
        waitForVerticalTabList(activity, /* tabCount= */ 2, /* selectedTitle= */ "One");
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @EnableFeatures({ChromeFeatureList.BOOKMARKS_BAR_NTP})
    public void testBookmarkBarMenuAction_StateChanges() {
        registerBookmarkBarPrefsResetter();
        mPage = mActivityTestRule.startOnBlankPage();
        mProfile = mActivityTestRule.getProfile(/* incognito= */ false);
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();

        UserActionTester userActionTester = new UserActionTester();
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        // Reset testing override so that actual preference logic is evaluated.
                        BookmarkBarUtils.setBookmarkBarVisibleForTesting(null);
                        final ChromeTabbedActivity activity = mActivityTestRule.getActivity();
                        final Profile profile =
                                activity.getProfileProviderSupplier().get().getOriginalProfile();

                        // Set the tri-state pref to ALWAYS_HIDE initially, and also boolean so
                        // tests align
                        BookmarkBarUtils.setBookmarkBarVisibilityState(
                                profile,
                                BookmarkBarVisibilityState.ALWAYS_HIDE,
                                BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
                        if (BookmarkBarUtils.shouldUseProfileUserPrefs()) {
                            BookmarkBarUtils.setUserPrefsShowBookmarksBar(
                                    profile, false, /* fromKeyboardShortcut= */ false);
                        } else {
                            BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                                    profile, false, /* fromKeyboardShortcut= */ false);
                        }

                        // Initial state: hidden and 0 actions recorded.
                        assertEquals(
                                BookmarkBarVisibilityState.ALWAYS_HIDE,
                                BookmarkBarUtils.getBookmarkBarVisibilityState(
                                        activity, profile, false));
                        assertEquals(
                                0,
                                userActionTester.getActionCount("MobileMenuBookmarkBarAlwaysShow"));
                        assertEquals(
                                0,
                                userActionTester.getActionCount("MobileMenuBookmarkBarAlwaysHide"));
                        assertEquals(
                                0, userActionTester.getActionCount("MobileMenuBookmarkBarOnlyNtp"));

                        // 1. "Always show": shows bookmark bar and records action.
                        assertTrue(
                                mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                        R.id.bookmark_bar_state_always_show_menu_id,
                                        /* fromMenu= */ true));
                        assertEquals(
                                BookmarkBarVisibilityState.ALWAYS_SHOW,
                                BookmarkBarUtils.getBookmarkBarVisibilityState(
                                        activity, profile, false));
                        assertEquals(
                                1,
                                userActionTester.getActionCount("MobileMenuBookmarkBarAlwaysShow"));

                        // Redundant "Always show": stays visible, no new action recorded.
                        assertTrue(
                                mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                        R.id.bookmark_bar_state_always_show_menu_id,
                                        /* fromMenu= */ true));
                        assertEquals(
                                BookmarkBarVisibilityState.ALWAYS_SHOW,
                                BookmarkBarUtils.getBookmarkBarVisibilityState(
                                        activity, profile, false));
                        assertEquals(
                                1,
                                userActionTester.getActionCount("MobileMenuBookmarkBarAlwaysShow"));

                        // 2. "Only show on NTP": sets to ONLY_SHOW_ON_NTP and records action.
                        assertTrue(
                                mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                        R.id.bookmark_bar_state_only_ntp_menu_id,
                                        /* fromMenu= */ true));
                        assertEquals(
                                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                                BookmarkBarUtils.getBookmarkBarVisibilityState(
                                        activity, profile, false));
                        assertEquals(
                                1, userActionTester.getActionCount("MobileMenuBookmarkBarOnlyNtp"));

                        // Redundant "Only show on NTP": stays ONLY_SHOW_ON_NTP, no new action
                        // recorded.
                        assertTrue(
                                mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                        R.id.bookmark_bar_state_only_ntp_menu_id,
                                        /* fromMenu= */ true));
                        assertEquals(
                                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                                BookmarkBarUtils.getBookmarkBarVisibilityState(
                                        activity, profile, false));
                        assertEquals(
                                1, userActionTester.getActionCount("MobileMenuBookmarkBarOnlyNtp"));

                        // 3. "Always hide": hides bookmark bar and records action.
                        assertTrue(
                                mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                        R.id.bookmark_bar_state_always_hide_menu_id,
                                        /* fromMenu= */ true));
                        assertEquals(
                                BookmarkBarVisibilityState.ALWAYS_HIDE,
                                BookmarkBarUtils.getBookmarkBarVisibilityState(
                                        activity, profile, false));
                        assertEquals(
                                1,
                                userActionTester.getActionCount("MobileMenuBookmarkBarAlwaysHide"));

                        // Redundant "Always hide": stays hidden, no new action recorded.
                        assertTrue(
                                mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                        R.id.bookmark_bar_state_always_hide_menu_id,
                                        /* fromMenu= */ true));
                        assertEquals(
                                BookmarkBarVisibilityState.ALWAYS_HIDE,
                                BookmarkBarUtils.getBookmarkBarVisibilityState(
                                        activity, profile, false));
                        assertEquals(
                                1,
                                userActionTester.getActionCount("MobileMenuBookmarkBarAlwaysHide"));
                    });

            assertEquals(1, userActionTester.getActionCount("MobileMenuBookmarkBarAlwaysShow"));
            assertEquals(1, userActionTester.getActionCount("MobileMenuBookmarkBarAlwaysHide"));
            assertEquals(1, userActionTester.getActionCount("MobileMenuBookmarkBarOnlyNtp"));
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @EnableFeatures({ChromeFeatureList.BOOKMARKS_BAR_NTP})
    public void testBookmarkBarMenuAction_IncompatibleActivity() {
        mPage = mActivityTestRule.startOnBlankPage();
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();

        UserActionTester userActionTester = new UserActionTester();
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(false);

                        assertFalse(
                                mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                        R.id.bookmark_bar_state_only_ntp_menu_id,
                                        /* fromMenu= */ true));
                        assertFalse(
                                mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                        R.id.bookmark_bar_state_always_show_menu_id,
                                        /* fromMenu= */ true));
                        assertFalse(
                                mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                        R.id.bookmark_bar_state_always_hide_menu_id,
                                        /* fromMenu= */ true));

                        assertEquals(
                                0, userActionTester.getActionCount("MobileMenuBookmarkBarOnlyNtp"));
                        assertEquals(
                                0,
                                userActionTester.getActionCount("MobileMenuBookmarkBarAlwaysShow"));
                        assertEquals(
                                0,
                                userActionTester.getActionCount("MobileMenuBookmarkBarAlwaysHide"));
                    });
        } finally {
            BookmarkBarUtils.setActivityStateBookmarkBarCompatibleForTesting(null);
            userActionTester.tearDown();
        }
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testBookmarkBarToggleKeyboardShortcut_V1() {
        registerBookmarkBarPrefsResetter();
        mPage = mActivityTestRule.startOnBlankPage();
        mProfile = mActivityTestRule.getProfile(/* incognito= */ false);
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkBarUtils.setBookmarkBarVisibleForTesting(null);
                    final ChromeTabbedActivity activity = mActivityTestRule.getActivity();
                    final Profile profile =
                            activity.getProfileProviderSupplier().get().getOriginalProfile();
                    if (BookmarkBarUtils.shouldUseProfileUserPrefs()) {
                        BookmarkBarUtils.setUserPrefsShowBookmarksBar(
                                profile, false, /* fromKeyboardShortcut= */ false);
                    } else {
                        BookmarkBarUtils.setDevicePrefShowBookmarksBar(
                                profile, false, /* fromKeyboardShortcut= */ false);
                    }

                    // Initial state: hidden.
                    assertFalse(mTabbedRootUiCoordinator.getBookmarkBarVisibility());

                    // 1. Toggle keyboard shortcut when hidden -> becomes visible.
                    assertTrue(
                            mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                    R.id.toggle_bookmark_bar, /* fromMenu= */ false));
                    assertTrue(mTabbedRootUiCoordinator.getBookmarkBarVisibility());

                    // 2. Toggle keyboard shortcut when visible -> becomes hidden.
                    assertTrue(
                            mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                    R.id.toggle_bookmark_bar, /* fromMenu= */ false));
                    assertFalse(mTabbedRootUiCoordinator.getBookmarkBarVisibility());
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testBookmarkBarToggleKeyboardShortcut_V2() {
        registerBookmarkBarPrefsResetter();
        mPage = mActivityTestRule.startOnBlankPage();
        mProfile = mActivityTestRule.getProfile(/* incognito= */ false);
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkBarUtils.setBookmarkBarVisibleForTesting(null);
                    final ChromeTabbedActivity activity = mActivityTestRule.getActivity();
                    final Profile profile =
                            activity.getProfileProviderSupplier().get().getOriginalProfile();

                    // 1. Initial state: ALWAYS_HIDE -> becomes visible (ALWAYS_SHOW).
                    BookmarkBarUtils.setBookmarkBarVisibilityState(
                            profile,
                            BookmarkBarVisibilityState.ALWAYS_HIDE,
                            BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
                    assertEquals(
                            BookmarkBarVisibilityState.ALWAYS_HIDE,
                            BookmarkBarUtils.getBookmarkBarVisibilityState(
                                    activity, profile, /* isXrFullSpaceMode= */ false));
                    assertFalse(mTabbedRootUiCoordinator.getBookmarkBarVisibility());

                    assertTrue(
                            mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                    R.id.toggle_bookmark_bar, /* fromMenu= */ false));
                    assertEquals(
                            BookmarkBarVisibilityState.ALWAYS_SHOW,
                            BookmarkBarUtils.getBookmarkBarVisibilityState(
                                    activity, profile, /* isXrFullSpaceMode= */ false));
                    assertTrue(mTabbedRootUiCoordinator.getBookmarkBarVisibility());

                    // 2. Toggle when ALWAYS_SHOW -> becomes hidden (ALWAYS_HIDE).
                    assertTrue(
                            mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                    R.id.toggle_bookmark_bar, /* fromMenu= */ false));
                    assertEquals(
                            BookmarkBarVisibilityState.ALWAYS_HIDE,
                            BookmarkBarUtils.getBookmarkBarVisibilityState(
                                    activity, profile, /* isXrFullSpaceMode= */ false));
                    assertFalse(mTabbedRootUiCoordinator.getBookmarkBarVisibility());

                    // 3. Toggle when ONLY_SHOW_ON_NTP (on blank page, not NTP) -> becomes visible
                    // (ALWAYS_SHOW).
                    BookmarkBarUtils.setBookmarkBarVisibilityState(
                            profile,
                            BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                            BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
                    assertEquals(
                            BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                            BookmarkBarUtils.getBookmarkBarVisibilityState(
                                    activity, profile, /* isXrFullSpaceMode= */ false));
                    assertFalse(mTabbedRootUiCoordinator.getBookmarkBarVisibility());

                    assertTrue(
                            mTabbedRootUiCoordinator.handleMenuOrKeyboardAction(
                                    R.id.toggle_bookmark_bar, /* fromMenu= */ false));
                    assertEquals(
                            BookmarkBarVisibilityState.ALWAYS_SHOW,
                            BookmarkBarUtils.getBookmarkBarVisibilityState(
                                    activity, profile, /* isXrFullSpaceMode= */ false));
                    assertTrue(mTabbedRootUiCoordinator.getBookmarkBarVisibility());
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testBookmarkBarVisibility_OnlyShowOnNtp() {
        registerBookmarkBarPrefsResetter();
        mPage = mActivityTestRule.startOnBlankPage();
        mProfile = mActivityTestRule.getProfile(/* incognito= */ false);
        mTabbedRootUiCoordinator =
                (TabbedRootUiCoordinator) mPage.getActivity().getRootUiCoordinatorForTesting();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkBarUtils.setBookmarkBarVisibleForTesting(null);
                    final ChromeTabbedActivity activity = mActivityTestRule.getActivity();
                    final Profile profile =
                            activity.getProfileProviderSupplier().get().getOriginalProfile();

                    BookmarkBarUtils.setBookmarkBarVisibilityState(
                            profile,
                            BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                            BookmarkBarSettingChangeOrigin.APPEARANCE_SETTINGS);
                    assertFalse(mTabbedRootUiCoordinator.getBookmarkBarVisibility());
                });

        // Navigate to NTP -> bookmark bar becomes visible.
        mActivityTestRule.loadUrl(UrlConstants.NTP_URL);
        ThreadUtils.runOnUiThreadBlocking(
                () -> assertTrue(mTabbedRootUiCoordinator.getBookmarkBarVisibility()));

        // Navigate away from NTP to blank page -> bookmark bar becomes hidden.
        mActivityTestRule.loadUrl(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        ThreadUtils.runOnUiThreadBlocking(
                () -> assertFalse(mTabbedRootUiCoordinator.getBookmarkBarVisibility()));
    }

    @Test
    @MediumTest
    public void testSendTabToSelfOmniboxIphOnNavigation() {
        String url = mActivityTestRule.getTestServer().getURL(NavigatePageStations.PATH_ONE);
        setUpSendTabToSelfOmniboxIph(url);

        mPage = mActivityTestRule.startOnBlankPage();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verify(mTracker).wouldTriggerHelpUi(FeatureConstants.SEND_TAB_TO_SELF_OMNIBOX);
                    verify(mTracker, never())
                            .shouldTriggerHelpUi(FeatureConstants.SEND_TAB_TO_SELF_OMNIBOX);
                });

        mPage = mPage.loadWebPageProgrammatically(url);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verify(mTracker).shouldTriggerHelpUi(FeatureConstants.SEND_TAB_TO_SELF_OMNIBOX);
                });
    }

    @Test
    @MediumTest
    public void testSendTabToSelfOmniboxIphOnTabSwitch() {
        String url = mActivityTestRule.getTestServer().getURL(NavigatePageStations.PATH_ONE);
        setUpSendTabToSelfOmniboxIph(url);

        mPage = mActivityTestRule.startOnUrl(url);
        Tab firstTab = mPage.getTab();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verify(mTracker, never())
                            .shouldTriggerHelpUi(FeatureConstants.SEND_TAB_TO_SELF_OMNIBOX);
                });

        RegularNewTabPageStation ntp = mPage.openNewTabFast();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verify(mTracker, never())
                            .shouldTriggerHelpUi(FeatureConstants.SEND_TAB_TO_SELF_OMNIBOX);
                });

        if (ntp.getActivity().isTablet()) {
            // Hub exit can race the toolbar unhiding, see https://crbug.com/583352331.
            mPage =
                    ntp.expectTabStrip()
                            .expectTab(firstTab.getId())
                            .select(WebPageStation.newBuilder());
        } else {
            mPage = ntp.openRegularTabSwitcher().selectTabAtIndex(0, WebPageStation.newBuilder());
        }
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    verify(mTracker).shouldTriggerHelpUi(FeatureConstants.SEND_TAB_TO_SELF_OMNIBOX);
                });
    }

    private void setUpSendTabToSelfOmniboxIph(String url) {
        doAnswer(
                        invocation -> {
                            invocation.<Callback<Boolean>>getArgument(0).onResult(true);
                            return null;
                        })
                .when(mTracker)
                .addOnInitializedCallback(any());
        doReturn(true).when(mTracker).wouldTriggerHelpUi(FeatureConstants.SEND_TAB_TO_SELF_OMNIBOX);
        TrackerFactory.setTrackerForTests(mTracker);

        SendTabToSelfAndroidBridge.Natives bridgeMock =
                mock(SendTabToSelfAndroidBridge.Natives.class);
        SendTabToSelfAndroidBridgeJni.setInstanceForTesting(bridgeMock);
        ResettersForTesting.register(
                () -> SendTabToSelfAndroidBridgeJni.setInstanceForTesting(null));
        doReturn(null).when(bridgeMock).getEntryPointDisplayReason(any(), any());
        doReturn(EntryPointDisplayReason.OFFER_FEATURE)
                .when(bridgeMock)
                .getEntryPointDisplayReason(any(), eq(url));
    }

    private void registerVerticalTabsPrefsResetter() {
        ResettersForTesting.register(
                () -> {
                    ProfileSharedPreferences.getForProfileToken(
                                    ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                            .removeKey(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED);
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> {
                                if (mProfile != null) {
                                    UserPrefs.get(mProfile)
                                            .clearPref(Pref.VERTICAL_TABS_ENABLED_TIMESTAMP);
                                }
                            });
                });
    }

    /** Waits for the vertical tab rail to list {@code tabCount} tabs with one of them selected. */
    private void waitForVerticalTabList(Activity activity, int tabCount, String selectedTitle) {
        CriteriaHelper.pollUiThread(
                () -> {
                    if (!mTabbedRootUiCoordinator.canActivateTabLayoutToggleMenu().getAsBoolean()) {
                        return false;
                    }
                    ViewGroup tabList = getVerticalTabList(activity);
                    return tabList != null
                            && tabList.isShown()
                            && tabList.getChildCount() == tabCount;
                });
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ViewGroup tabList = getVerticalTabList(activity);
                    assertNotNull(tabList);
                    List<String> selectedTitles = new ArrayList<>();
                    for (int i = 0; i < tabList.getChildCount(); i++) {
                        View row = tabList.getChildAt(i);
                        if (!row.isSelected()) continue;
                        TextView title = row.findViewById(R.id.tab_title);
                        selectedTitles.add(title.getText().toString());
                    }
                    assertEquals(List.of(selectedTitle), selectedTitles);
                });
    }

    private static @Nullable ViewGroup getVerticalTabList(Activity activity) {
        // The Hub uses the same list id, so look only inside the rail.
        View rail = activity.findViewById(R.id.vertical_tab_rail_container);
        return rail == null ? null : rail.findViewById(R.id.tab_list_recycler_view);
    }
}
