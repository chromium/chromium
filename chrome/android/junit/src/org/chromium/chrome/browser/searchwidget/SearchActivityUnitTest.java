// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.searchwidget;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.robolectric.Shadows.shadowOf;

import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;

import android.app.Activity;
import android.app.SearchManager;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.View;
import android.view.View.OnClickListener;

import androidx.core.content.ContextCompat;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowActivity;

import org.chromium.base.Callback;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.LaunchIntentDispatcher;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator.LeaseReason;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.content.WebContentsFactory;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.lifecycle.TopResumedActivityChangedObserver;
import org.chromium.chrome.browser.metrics.UmaActivityObserver;
import org.chromium.chrome.browser.omnibox.LocationBarBackgroundDrawable;
import org.chromium.chrome.browser.omnibox.LocationBarCoordinator;
import org.chromium.chrome.browser.omnibox.UrlBar;
import org.chromium.chrome.browser.omnibox.UrlBarCoordinator;
import org.chromium.chrome.browser.omnibox.status.StatusCoordinator;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteCoordinator;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxLoadUrlParams;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactoryJni;
import org.chromium.chrome.browser.searchwidget.SearchActivity.TerminationReason;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBuilder;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityClient.IntentBuilder;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.IntentOrigin;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.ResolutionType;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.SearchType;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid.IntentCallback;
import org.chromium.ui.edge_to_edge.EdgeToEdgeManager;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSystemBarColorHelper;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.url.GURL;

import java.util.Map;
import java.util.Set;

@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({ChromeFeatureList.UMA_SESSION_CORRECTNESS_FIXES})
public class SearchActivityUnitTest {
    private static class TestSearchActivity extends SearchActivity {
        private boolean mFinishedDeferredInitialization;
        private boolean mRecreated;
        private @Nullable EdgeToEdgeManager mEdgeToEdgeManagerForTesting;

        @Override
        protected @LaunchIntentDispatcher.Action int maybeDispatchLaunchIntent(
                Intent intent, @Nullable Bundle savedInstanceState) {
            return LaunchIntentDispatcher.Action.FINISH_ACTIVITY;
        }

        @Override
        void finishDeferredInitialization() {
            mFinishedDeferredInitialization = true;
        }

        @Override
        @SuppressWarnings("MissingSuperCall")
        public void recreate() {
            mRecreated = true;
        }

        @Override
        public @Nullable EdgeToEdgeManager getEdgeToEdgeManager() {
            return mEdgeToEdgeManagerForTesting != null
                    ? mEdgeToEdgeManagerForTesting
                    : super.getEdgeToEdgeManager();
        }

        void setEdgeToEdgeManagerForTesting(@Nullable EdgeToEdgeManager edgeToEdgeManager) {
            mEdgeToEdgeManagerForTesting = edgeToEdgeManager;
        }
    }

    private static final String TEST_URL = "https://abc.xyz/";
    private static final OmniboxLoadUrlParams LOAD_URL_PARAMS_SIMPLE =
            new OmniboxLoadUrlParams.Builder(TEST_URL, PageTransition.TYPED).build();
    private static final String HISTOGRAM_SUFFIX_SEARCH_WIDGET = ".SearchWidget";
    private static final String HISTOGRAM_SUFFIX_SHORTCUTS_WIDGET = ".ShortcutsWidget";
    private static final String HISTOGRAM_SUFFIX_LAUNCHER = ".Launcher";
    private static final String HISTOGRAM_SUFFIX_HUB = ".Hub";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private SearchActivityUtils.TestDelegate mUtils;
    @Mock private TemplateUrlService mTemplateUrlSvc;
    @Mock private Profile mProfile;
    @Mock private Profile mSecondaryProfile;
    @Mock private Profile mSecondaryOtrProfile;
    @Mock private TemplateUrlServiceFactoryJni mTemplateUrlFactoryJni;
    @Mock private WebContents mWebContents;
    @Mock private Tab mTab;
    @Mock private SearchActivity.SearchActivityDelegate mDelegate;
    @Mock private AutocompleteCoordinator mAutocompleteCoordinator;
    @Mock private TopResumedActivityChangedObserver mTopResumedObserver;
    @Mock private UmaActivityObserver mUmaObserver;
    @Mock private LocationBarBackgroundDrawable mSearchBoxBackground;
    @Mock private LocationBarCoordinator mLocationBarCoordinator;
    @Mock private UrlBarCoordinator mUrlCoordinator;
    @Mock private StatusCoordinator mStatusCoordinator;
    @Mock private BackPressManager mBackPressManager;
    @Mock private IntentCallback mIntentCallback;
    @Mock private EdgeToEdgeManager mEdgeToEdgeManager;
    @Mock private EdgeToEdgeSystemBarColorHelper mEdgeToEdgeSystemBarColorHelper;
    @Mock private ArchivedTabModelOrchestrator mArchivedTabModelOrchestrator;
    @Mock private Destroyable mArchivedTabsLease;
    @Mock private Destroyable mInitObserver;
    @Captor private ArgumentCaptor<AutocompleteInput> mAutocompleteInputCaptor;
    @Captor private ArgumentCaptor<Runnable> mInitRunnableCaptor;

    private MonotonicObservableSupplier<Profile> mProfileSupplier;

    private ActivityController<TestSearchActivity> mController;
    private TestSearchActivity mActivity;
    private ShadowActivity mShadowActivity;
    private SearchBoxDataProvider mDataProvider;
    private SearchActivityLocationBarLayout mLocationBar;
    private UrlBar mUrlBar;
    private View mAnchorView;
    private View mControlContainer;

    @Before
    public void setUp() {
        FirstRunStatus.setFirstRunFlowComplete(true);
        mController = Robolectric.buildActivity(TestSearchActivity.class);
        mActivity = mController.get();
        mActivity.setInitializedForTesting(true);
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mShadowActivity = shadowOf(mActivity);
        mDataProvider = mActivity.getSearchBoxDataProviderForTesting();

        // Many of the scenarios could be tested by simply applying a test instance of the
        // TemplateUrlService to TemplateUrlServiceFactory#setInstanceForTesting.
        // Some scenarios however require Factory to return null, which isn't currently possible.
        TemplateUrlServiceFactoryJni.setInstanceForTesting(mTemplateUrlFactoryJni);
        lenient()
                .doReturn(mTemplateUrlSvc)
                .when(mTemplateUrlFactoryJni)
                .getTemplateUrlService(any());

        mProfileSupplier = mActivity.getProfileSupplierForTesting();
        mActivity.createProfileProvider();

        SearchActivity.setDelegateForTests(mDelegate);
        mLocationBar = new SearchActivityLocationBarLayout(mActivity, /* attrs= */ null);
        mLocationBar.initialize(
                mAutocompleteCoordinator,
                mUrlCoordinator,
                mStatusCoordinator,
                mDataProvider,
                /* windowAndroid= */ null,
                new OmniboxResourceProvider(mActivity, BrandedColorScheme.APP_DEFAULT));
        mLocationBar.setBackground(mSearchBoxBackground);
        mLocationBar.setFocusable(true);
        mLocationBar.setFocusableInTouchMode(true);
        mUrlBar = mLocationBar.findViewById(R.id.url_bar);
        mUrlBar.setFocusable(true);
        mUrlBar.setFocusableInTouchMode(true);
        mActivity.setLocationBarLayoutForTesting(mLocationBar);
        mActivity.getLifecycleDispatcher().register(mTopResumedObserver);

        mAnchorView = new View(mActivity);
        GradientDrawable anchorViewBackground = new GradientDrawable();
        anchorViewBackground.setTint(
                ContextCompat.getColor(mActivity, R.color.search_suggestion_bg_color));
        mAnchorView.setBackground(anchorViewBackground);
        mActivity.setAnchorViewForTesting(mAnchorView);

        mControlContainer = new View(mActivity);
        mActivity.setControlContainerForTesting(mControlContainer);

        mActivity.setLocationBarCoordinatorForTesting(mLocationBarCoordinator);

        lenient()
                .when(mLocationBarCoordinator.getStatusCoordinator())
                .thenReturn(mStatusCoordinator);
        lenient().when(mLocationBarCoordinator.getUrlBarCoordinator()).thenReturn(mUrlCoordinator);

        SearchActivityUtils.setDelegateForTesting(mUtils);
        WebContentsFactory.setWebContentsForTesting(mWebContents);
        TabBuilder.setTabForTesting(mTab);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
    }

    @After
    public void tearDown() {
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        ProfileManager.resetForTesting();
        FirstRunStatus.setFirstRunFlowComplete(false);
        IdentityServicesProvider.setInstanceForTests(null);
        TemplateUrlServiceFactory.setInstanceForTesting(null);
    }

    private Intent buildTestWidgetIntent(@IntentOrigin int intentOrigin) {
        return newIntentBuilder(intentOrigin, TEST_URL).build();
    }

    private Intent buildTestServiceIntent(@IntentOrigin int intentOrigin) {
        return newIntentBuilder(intentOrigin, TEST_URL)
                .setResolutionType(ResolutionType.SEND_TO_CALLER)
                .build();
    }

    private IntentBuilder newIntentBuilder(@IntentOrigin int intentOrigin, String url) {
        return new SearchActivityClientImpl(mActivity, intentOrigin)
                .newIntentBuilder()
                .setPageUrl(new GURL(url));
    }

    private void setProfile(Profile profile) {
        ProfileManager.setLastUsedProfileForTesting(profile);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
    }

    @Test
    public void searchActivity_forcesPhoneUi() {
        assertTrue(mActivity.getEmbedderUiOverridesForTesting().isForcedPhoneStyleOmnibox());
    }

    @Test
    public void loadUrl_dispatchResultToCallingActivity() {
        setProfile(mProfile);
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);

        ArgumentCaptor<OmniboxLoadUrlParams> captor =
                ArgumentCaptor.forClass(OmniboxLoadUrlParams.class);

        try (var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON,
                                TerminationReason.NAVIGATION)
                        .expectIntRecord(
                                SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON
                                        + HISTOGRAM_SUFFIX_HUB,
                                TerminationReason.NAVIGATION)
                        .build()) {
            mActivity.loadUrl(LOAD_URL_PARAMS_SIMPLE, false);
            verify(mUtils).resolveOmniboxRequestForResult(eq(mActivity), captor.capture());
        }

        assertEquals(TEST_URL, captor.getValue().url);
        assertNull(mShadowActivity.getNextStartedActivity());
    }

    @Test
    public void loadUrl_openInChromeBrowser() {
        setProfile(mProfile);
        mActivity.handleNewIntent(
                buildTestWidgetIntent(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET), false);

        mActivity.loadUrl(LOAD_URL_PARAMS_SIMPLE, false);
        verify(mUtils, never()).resolveOmniboxRequestForResult(any(), any());
        assertNotNull(mShadowActivity.getNextStartedActivity());
    }

    @Test
    public void terminateSession_dispatchResultToCallingActivity() {
        var intent = buildTestServiceIntent(IntentOrigin.HUB);
        mActivity.handleNewIntent(intent, false);
        clearInvocations(mUtils);

        // Start at the first non-NAVIGATION reason. NAVIGATION is covered by a separate test
        // because it resolves termination slightly differently.
        for (@TerminationReason int reason = TerminationReason.NAVIGATION + 1;
                reason < TerminationReason.COUNT;
                reason++) {
            try (var watcher =
                    HistogramWatcher.newBuilder()
                            .expectIntRecord(
                                    SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON, reason)
                            .expectIntRecord(
                                    SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON
                                            + HISTOGRAM_SUFFIX_HUB,
                                    reason)
                            .build()) {
                mActivity.finish(reason, null);
                verify(mUtils).resolveOmniboxRequestForResult(mActivity, null);
                clearInvocations(mUtils);

                // Subsequent calls must be ignored.
                mActivity.finish(reason, null);
                verifyNoMoreInteractions(mUtils);

                mShadowActivity.resetIsFinishing();
            }
        }
    }

    @Test
    public void terminateSession_startsChrome() {
        var intent =
                newIntentBuilder(IntentOrigin.LAUNCHER, TEST_URL)
                        .setResolutionType(ResolutionType.OPEN_OR_LAUNCH_CHROME)
                        .build();
        mActivity.handleNewIntent(intent, false);
        clearInvocations(mUtils);

        // Start at the first non-NAVIGATION reason. NAVIGATION is covered by a separate test
        // because it resolves termination slightly differently.
        for (@TerminationReason int reason = TerminationReason.NAVIGATION + 1;
                reason < TerminationReason.COUNT;
                reason++) {
            try (var watcher =
                    HistogramWatcher.newBuilder()
                            .expectIntRecord(
                                    SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON, reason)
                            .expectIntRecord(
                                    SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON
                                            + HISTOGRAM_SUFFIX_LAUNCHER,
                                    reason)
                            .build()) {
                mActivity.finish(reason, null);

                Intent nextStartedActivity = mShadowActivity.getNextStartedActivity();
                assertNotNull(nextStartedActivity);
                assertNull(nextStartedActivity.getData());
                verifyNoMoreInteractions(mUtils);
                clearInvocations(mUtils);

                // Subsequent calls must be ignored.
                mShadowActivity.clearNextStartedActivities();
                mActivity.finish(reason, null);
                assertNull(mShadowActivity.getNextStartedActivity());
                mShadowActivity.resetIsFinishing();
            }
        }
    }

    @Test
    public void terminateSession_searchWidget() {
        mActivity.handleNewIntent(buildTestWidgetIntent(IntentOrigin.SEARCH_WIDGET), false);
        clearInvocations(mUtils);

        for (@TerminationReason int reason = TerminationReason.NAVIGATION;
                reason < TerminationReason.COUNT;
                reason++) {
            try (var watcher =
                    HistogramWatcher.newBuilder()
                            .expectIntRecord(
                                    SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON, reason)
                            .expectIntRecord(
                                    SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON
                                            + HISTOGRAM_SUFFIX_SEARCH_WIDGET,
                                    reason)
                            .build()) {
                mActivity.finish(reason, null);
                verifyNoMoreInteractions(mUtils);

                // Verify that termination reason is recorded exactly once.
                mActivity.finish(reason, null);
                verifyNoMoreInteractions(mUtils);
                mShadowActivity.resetIsFinishing();
            }
        }
        verify(mUtils, never()).resolveOmniboxRequestForResult(any(), any());
    }

    @Test
    public void terminateSession_shortcutsWidget() {
        mActivity.handleNewIntent(
                buildTestWidgetIntent(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET), false);
        clearInvocations(mUtils);

        for (@TerminationReason int reason = TerminationReason.NAVIGATION;
                reason < TerminationReason.COUNT;
                reason++) {
            try (var watcher =
                    HistogramWatcher.newBuilder()
                            .expectIntRecord(
                                    SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON, reason)
                            .expectIntRecord(
                                    SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON
                                            + HISTOGRAM_SUFFIX_SHORTCUTS_WIDGET,
                                    reason)
                            .build()) {
                mActivity.finish(reason, null);
                verifyNoMoreInteractions(mUtils);

                // Verify that termination reason is recorded exactly once.
                mActivity.finish(reason, null);
                verifyNoMoreInteractions(mUtils);
                mShadowActivity.resetIsFinishing();
            }
        }
        verify(mUtils, never()).resolveOmniboxRequestForResult(any(), any());
    }

    @Test
    public void handleNewIntent_forHubSearch() {
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);

        assertEquals(
                PageClassification.ANDROID_HUB,
                mDataProvider.getPageClassification(/* prefetch= */ true));
        assertEquals(
                PageClassification.ANDROID_HUB,
                mDataProvider.getPageClassification(/* prefetch= */ false));
        assertFalse(mActivity.getEmbedderUiOverridesForTesting().isLensEntrypointAllowed());
        assertFalse(mActivity.getEmbedderUiOverridesForTesting().isVoiceEntrypointAllowed());
        assertTrue(mActivity.getEmbedderUiOverridesForTesting().isEmbedderControlledHint());

        verify(mStatusCoordinator).setOnStatusIconNavigateBackButtonPress(any());
    }

    @Test
    public void exitSearchViaCustomBackArrow_HubSearch() {
        View view = new View(mActivity);

        ArgumentCaptor<OnClickListener> captor = ArgumentCaptor.forClass(OnClickListener.class);
        var histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON
                                        + HISTOGRAM_SUFFIX_HUB,
                                TerminationReason.CUSTOM_BACK_ARROW)
                        .build();

        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);
        verify(mStatusCoordinator).setOnStatusIconNavigateBackButtonPress(captor.capture());
        OnClickListener listener = captor.getValue();
        listener.onClick(view);
        histograms.assertExpected();
    }

    @Test
    public void cancelHubSearch_onBackKeyPressed() {
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);
        var histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON
                                        + HISTOGRAM_SUFFIX_HUB,
                                TerminationReason.BACK_KEY_PRESSED)
                        .build();

        assertFalse(mActivity.isFinishing());
        assertFalse(mActivity.isActivityFinishingOrDestroyed());
        mActivity.handleBackKeyPressed();
        assertTrue(mActivity.isActivityFinishingOrDestroyed());
        assertTrue(mActivity.isFinishing());
        histograms.assertExpected();
    }

    @Test
    public void handleNewIntent_forSearchWidget() {
        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        SearchActivity.HISTOGRAM_INTENT_ORIGIN, IntentOrigin.SEARCH_WIDGET)) {
            mActivity.handleNewIntent(buildTestWidgetIntent(IntentOrigin.SEARCH_WIDGET), false);
        }

        assertEquals(
                PageClassification.ANDROID_SEARCH_WIDGET,
                mDataProvider.getPageClassification(/* prefetch= */ true));
        assertEquals(
                PageClassification.ANDROID_SEARCH_WIDGET,
                mDataProvider.getPageClassification(/* prefetch= */ false));
        assertFalse(mActivity.getEmbedderUiOverridesForTesting().isLensEntrypointAllowed());
        assertTrue(mActivity.getEmbedderUiOverridesForTesting().isVoiceEntrypointAllowed());
    }

    @Test
    public void handleNewIntent_forQuickActionSearchWidget() {
        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        SearchActivity.HISTOGRAM_INTENT_ORIGIN,
                        IntentOrigin.QUICK_ACTION_SEARCH_WIDGET)) {
            mActivity.handleNewIntent(
                    buildTestWidgetIntent(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET), false);
        }

        assertEquals(
                PageClassification.ANDROID_SHORTCUTS_WIDGET,
                mDataProvider.getPageClassification(/* prefetch= */ true));
        assertEquals(
                PageClassification.ANDROID_SHORTCUTS_WIDGET,
                mDataProvider.getPageClassification(/* prefetch= */ false));
        assertTrue(mActivity.getEmbedderUiOverridesForTesting().isLensEntrypointAllowed());
        assertTrue(mActivity.getEmbedderUiOverridesForTesting().isVoiceEntrypointAllowed());
    }

    @Test
    public void handleNewIntent_passIntentUrlToLocationBarData() {
        mActivity.handleNewIntent(buildTestWidgetIntent(IntentOrigin.SEARCH_WIDGET), false);
        assertEquals(TEST_URL, mDataProvider.getCurrentGurl().getSpec());
    }

    @Test
    public void recordUsage_searchWidget() {
        int[] searchTypes = new int[] {SearchType.TEXT, SearchType.VOICE, SearchType.LENS};

        for (var searchType : searchTypes) {
            var tester = new UserActionTester();

            SearchActivity.recordUsage(IntentOrigin.SEARCH_WIDGET, searchType);

            var actions = tester.getActions();
            assertEquals(1, actions.size());
            assertEquals(SearchActivity.USED_ANY_FROM_SEARCH_WIDGET, actions.get(0));

            tester.tearDown();
        }
    }

    @Test
    public void recordUsage_shortcutsWidget() {
        var searchTypes =
                Map.of(
                        SearchType.TEXT,
                        SearchActivity.USED_TEXT_FROM_SHORTCUTS_WIDGET,
                        SearchType.VOICE,
                        SearchActivity.USED_VOICE_FROM_SHORTCUTS_WIDGET,
                        SearchType.LENS,
                        SearchActivity.USED_LENS_FROM_SHORTCUTS_WIDGET,
                        // Invalid search type.
                        ~0,
                        "");

        for (var searchType : searchTypes.entrySet()) {
            var tester = new UserActionTester();

            SearchActivity.recordUsage(
                    IntentOrigin.QUICK_ACTION_SEARCH_WIDGET, searchType.getKey());
            var value = searchType.getValue();
            var actions = tester.getActions();
            if (value.isEmpty()) {
                assertEquals(0, actions.size());
            } else {
                assertEquals(1, actions.size());
                assertEquals(value, actions.get(0));
            }

            tester.tearDown();
        }
    }

    @Test
    public void recordUsage_unknownOrigins() {
        var originsToSkip =
                Set.of(
                        IntentOrigin.SEARCH_WIDGET,
                        IntentOrigin.QUICK_ACTION_SEARCH_WIDGET,
                        IntentOrigin.HUB);
        int[] searchTypes = new int[] {SearchType.TEXT, SearchType.VOICE, SearchType.LENS};

        for (int origin = 0; origin < 10; origin++) {
            if (originsToSkip.contains(origin)) continue;

            for (int searchType : searchTypes) {
                var tester = new UserActionTester();

                SearchActivity.recordUsage(origin, searchType);
                assertEquals(0, tester.getActions().size());

                tester.tearDown();
            }
        }
    }

    @Test
    public void finishNativeInitialization_stopActivityWhenSearchEnginePromoCanceled() {
        mActivity.handleNewIntent(new Intent(), false);

        setProfile(mProfile);
        mActivity.finishNativeInitialization();

        ArgumentCaptor<Callback<Boolean>> captor = MockitoHelper.callbackCaptor();
        verify(mDelegate)
                .showSearchEngineDialogIfNeeded(eq(mActivity), eq(mProfile), captor.capture());

        // Notify Activity that the search engine promo dialog was canceled.
        captor.getValue().onResult(false);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        assertFalse(mActivity.mFinishedDeferredInitialization);
        assertTrue(mActivity.isFinishing());
    }

    @Test
    public void finishNativeInitialization_stopActivityWhenSearchEnginePromoFailed() {
        mActivity.handleNewIntent(new Intent(), false);

        setProfile(mProfile);
        mActivity.finishNativeInitialization();

        ArgumentCaptor<Callback<Boolean>> captor = MockitoHelper.callbackCaptor();
        verify(mDelegate)
                .showSearchEngineDialogIfNeeded(eq(mActivity), eq(mProfile), captor.capture());

        // "should never happen".
        captor.getValue().onResult(null);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        assertFalse(mActivity.mFinishedDeferredInitialization);
        assertTrue(mActivity.isFinishing());
    }

    @Test
    public void finishNativeInitialization_resumeActivityAfterSearchEnginePromoCleared() {
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.UNKNOWN), false);

        setProfile(mProfile);
        mActivity.finishNativeInitialization();

        ArgumentCaptor<Callback<Boolean>> captor = MockitoHelper.callbackCaptor();
        verify(mDelegate)
                .showSearchEngineDialogIfNeeded(eq(mActivity), eq(mProfile), captor.capture());

        // Notify Activity that the search engine promo dialog was completed.
        captor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        assertTrue(mActivity.mFinishedDeferredInitialization);
        assertFalse(mActivity.isFinishing());
    }

    @Test
    public void finish_recordsUnspecifiedTerminationReason() {
        mActivity.handleNewIntent(new Intent(), false);

        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON,
                        TerminationReason.UNSPECIFIED)) {
            mActivity.finish();
        }
    }

    @Test
    public void finishNativeInitialization_abortIfActivityTerminated() {
        mActivity.handleNewIntent(new Intent(), false);

        setProfile(mProfile);
        mActivity.finishNativeInitialization();

        ArgumentCaptor<Callback<Boolean>> captor = MockitoHelper.callbackCaptor();
        verify(mDelegate)
                .showSearchEngineDialogIfNeeded(eq(mActivity), eq(mProfile), captor.capture());

        // Cancel activity, and notify that the search engine promo dialog was completed.
        mActivity.finish(TerminationReason.ACTIVITY_FOCUS_LOST, null);
        captor.getValue().onResult(true);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        assertFalse(mActivity.mFinishedDeferredInitialization);
    }

    @Test
    public void finishNativeInitialization_setHubSearchBoxUrlBarElements() {
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);

        setProfile(mProfile);
        mActivity.finishNativeInitialization();

        String expectedText = mActivity.getResources().getString(R.string.hub_search_empty_hint);

        verify(mUrlCoordinator).setUrlBarHintText(expectedText);
    }

    @Test
    public void cancelSearch_onBackKeyPressed() {
        mActivity.handleNewIntent(new Intent(), false);

        assertFalse(mActivity.isFinishing());
        assertFalse(mActivity.isActivityFinishingOrDestroyed());
        mActivity.handleBackKeyPressed();
        assertTrue(mActivity.isActivityFinishingOrDestroyed());
        assertTrue(mActivity.isFinishing());
    }

    @Test
    public void cancelSearch_onBackGesture() {
        // Same as above, but with predictive back gesture enabled.
        mActivity.handleNewIntent(new Intent(), false);

        assertFalse(mActivity.isFinishing());
        assertFalse(mActivity.isActivityFinishingOrDestroyed());
        mActivity.getOnBackPressedDispatcher().onBackPressed();
        assertTrue(mActivity.isActivityFinishingOrDestroyed());
        assertTrue(mActivity.isFinishing());
    }

    @Test
    public void tapOutside_doesNotCancelSearch() {
        mActivity.handleNewIntent(new Intent(), false);

        assertFalse(mActivity.isFinishing());
        assertFalse(mActivity.isActivityFinishingOrDestroyed());
        var view = mActivity.createContentView();
        view.performClick();
        assertFalse(mActivity.isActivityFinishingOrDestroyed());
        assertFalse(mActivity.isFinishing());
    }

    @Test
    public void handleNewIntent_tracksProfileManager() {
        mActivity.handleNewIntent(buildTestWidgetIntent(IntentOrigin.SEARCH_WIDGET), false);
        assertNull(mProfileSupplier.get());
        setProfile(mProfile);
        assertEquals(mProfile, mProfileSupplier.get());
    }

    @Test
    public void onNewIntent_applyQuery() {
        ArgumentCaptor<AutocompleteInput> captor = ArgumentCaptor.forClass(AutocompleteInput.class);

        var intent = buildTestWidgetIntent(IntentOrigin.SEARCH_WIDGET);
        intent.putExtra(SearchManager.QUERY, "query1");
        mUrlBar.setHint(null);
        mActivity.onNewIntent(intent);
        assertEquals("Search or type URL", mUrlBar.getHint());
        // atLeastOnce: endSession() also calls setUrlBarFocus(null) before the new query;
        // the captor keeps the last (new) input.
        verify(mLocationBarCoordinator, atLeastOnce()).setUrlBarFocus(captor.capture());
        assertEquals("query1", captor.getValue().getUserText());
        clearInvocations(mLocationBarCoordinator);

        intent = buildTestWidgetIntent(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET);
        intent.putExtra(SearchManager.QUERY, "query2");
        mUrlBar.setHint(null);
        mActivity.onNewIntent(intent);
        assertEquals("Search or type URL", mUrlBar.getHint());
        verify(mLocationBarCoordinator, atLeastOnce()).setUrlBarFocus(captor.capture());
        assertEquals("query2", captor.getValue().getUserText());
        clearInvocations(mLocationBarCoordinator);

        intent = buildTestWidgetIntent(IntentOrigin.SEARCH_WIDGET);
        intent.putExtra(SearchManager.QUERY, "");
        mUrlBar.setHint(null);
        mActivity.onNewIntent(intent);
        assertEquals("Search or type URL", mUrlBar.getHint());
        verify(mLocationBarCoordinator, atLeastOnce()).setUrlBarFocus(captor.capture());
        assertEquals("", captor.getValue().getUserText());
        clearInvocations(mLocationBarCoordinator);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void handleNewIntent_aiModeRequestType_flagEnabled() {
        var intent =
                newIntentBuilder(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET, TEST_URL)
                        .setRequestType(AutocompleteRequestType.AI_MODE)
                        .build();
        mActivity.handleNewIntent(intent, false);
        verify(mLocationBarCoordinator).setUrlBarFocus(mAutocompleteInputCaptor.capture());
        assertEquals(
                AutocompleteRequestType.AI_MODE,
                mAutocompleteInputCaptor.getValue().getRequestType());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void handleNewIntent_aiModeRequestType_flagDisabled() {
        var intent =
                newIntentBuilder(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET, TEST_URL)
                        .setRequestType(AutocompleteRequestType.AI_MODE)
                        .build();
        mActivity.handleNewIntent(intent, false);
        verify(mLocationBarCoordinator).setUrlBarFocus(mAutocompleteInputCaptor.capture());
        assertEquals(
                AutocompleteRequestType.SEARCH,
                mAutocompleteInputCaptor.getValue().getRequestType());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void handleNewIntent_requestTypeDoesNotCarryOverToNextSession() {
        var intent =
                newIntentBuilder(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET, TEST_URL)
                        .setRequestType(AutocompleteRequestType.AI_MODE)
                        .build();
        mActivity.handleNewIntent(intent, false);
        verify(mLocationBarCoordinator).setUrlBarFocus(mAutocompleteInputCaptor.capture());
        assertEquals(
                AutocompleteRequestType.AI_MODE,
                mAutocompleteInputCaptor.getValue().getRequestType());
        clearInvocations(mLocationBarCoordinator);

        mActivity.onNewIntent(buildTestWidgetIntent(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET));
        // endSession() ends the previous input (null), then beginQuery() begins the new one.
        verify(mLocationBarCoordinator, times(2))
                .setUrlBarFocus(mAutocompleteInputCaptor.capture());
        assertEquals(
                AutocompleteRequestType.SEARCH,
                mAutocompleteInputCaptor.getValue().getRequestType());
    }

    @Test
    public void onResumeWithNative_fromSearchWidget() {
        mActivity.onNewIntent(buildTestWidgetIntent(IntentOrigin.SEARCH_WIDGET));
        mActivity.setUmaActivityObserverForTesting(mUmaObserver);
        mActivity.onResumeWithNative();

        verify(mUmaObserver).startUmaSession(eq(null), any());
        verifyNoMoreInteractions(mUmaObserver);
    }

    @Test
    public void onResumeWithNative_fromQuickActionWidget() {
        mActivity.onNewIntent(buildTestWidgetIntent(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET));
        mActivity.setUmaActivityObserverForTesting(mUmaObserver);
        mActivity.onResumeWithNative();

        verify(mUmaObserver).startUmaSession(eq(null), any());
        verifyNoMoreInteractions(mUmaObserver);
    }

    @Test
    public void shouldStartGpuProcess_alwaysTrue() {
        assertTrue(mActivity.shouldStartGpuProcess());
    }

    @Test
    public void onUrlFocusChange_propagateFocusGainEvent() {
        LocationBarCoordinator coordinator = mock(LocationBarCoordinator.class);
        mActivity.setLocationBarCoordinatorForTesting(coordinator);
        mActivity.onUrlFocusChange(true);
        verify(coordinator).setUrlFocusChangeInProgress(false);
        assertFalse(mActivity.isFinishing());
    }

    @Test
    public void recordNavigationTargetType() {
        setProfile(mProfile);
        GURL nativeUrl = new GURL(getOriginalNativeNtpUrl());
        GURL searchUrl = new GURL("https://google.com");
        GURL webUrl = new GURL("https://abc.xyz");

        var variants =
                Map.of(
                        nativeUrl, SearchActivity.NavigationTargetType.NATIVE_PAGE,
                        searchUrl, SearchActivity.NavigationTargetType.SEARCH,
                        webUrl, SearchActivity.NavigationTargetType.URL);

        doReturn(true)
                .when(mTemplateUrlSvc)
                .isSearchResultsPageFromDefaultSearchProvider(searchUrl);

        for (var entry : variants.entrySet()) {
            var type = entry.getValue();
            try (var watcher =
                    HistogramWatcher.newBuilder()
                            .expectIntRecord(SearchActivity.HISTOGRAM_NAVIGATION_TARGET_TYPE, type)
                            .expectIntRecord(
                                    SearchActivity.HISTOGRAM_NAVIGATION_TARGET_TYPE
                                            + HISTOGRAM_SUFFIX_SEARCH_WIDGET,
                                    type)
                            .build()) {
                mActivity.onNewIntent(buildTestWidgetIntent(IntentOrigin.SEARCH_WIDGET));
                mActivity.recordNavigationTargetType(entry.getKey());
            }

            try (var watcher =
                    HistogramWatcher.newBuilder()
                            .expectIntRecord(SearchActivity.HISTOGRAM_NAVIGATION_TARGET_TYPE, type)
                            .expectIntRecord(
                                    SearchActivity.HISTOGRAM_NAVIGATION_TARGET_TYPE
                                            + HISTOGRAM_SUFFIX_SHORTCUTS_WIDGET,
                                    type)
                            .build()) {
                mActivity.onNewIntent(
                        buildTestWidgetIntent(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET));
                mActivity.recordNavigationTargetType(entry.getKey());
            }

            try (var watcher =
                    HistogramWatcher.newBuilder()
                            .expectIntRecord(SearchActivity.HISTOGRAM_NAVIGATION_TARGET_TYPE, type)
                            .expectIntRecord(
                                    SearchActivity.HISTOGRAM_NAVIGATION_TARGET_TYPE
                                            + HISTOGRAM_SUFFIX_HUB,
                                    type)
                            .build()) {
                mActivity.onNewIntent(buildTestServiceIntent(IntentOrigin.HUB));
                mActivity.recordNavigationTargetType(entry.getKey());
            }
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void onTopResumedActivityChanged_clearOmniboxFocusIfNotActive() {
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.SEARCH_WIDGET), false);
        mLocationBar.requestOmniboxFocus();
        assertTrue(mUrlBar.hasFocus());
        mActivity.onTopResumedActivityChanged(false);
        assertFalse(mUrlBar.hasFocus());
        verify(mTopResumedObserver).onTopResumedActivityChanged(false);
    }

    @Test
    public void onTopResumedActivityChanged_requestOmniboxFocusIfActive() {
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.SEARCH_WIDGET), false);
        mLocationBar.clearOmniboxFocus();
        assertFalse(mUrlBar.hasFocus());
        mActivity.onTopResumedActivityChanged(true);
        assertTrue(mUrlBar.hasFocus());
        verify(mTopResumedObserver).onTopResumedActivityChanged(true);
    }

    @Test
    public void onTopResumedActivityChanged_finishActivityFocusLostHubSearch() {
        var histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                SearchActivity.HISTOGRAM_SESSION_TERMINATION_REASON
                                        + HISTOGRAM_SUFFIX_HUB,
                                TerminationReason.ACTIVITY_FOCUS_LOST)
                        .build();

        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);
        mActivity.onTopResumedActivityChanged(false);
        histograms.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void bindCallbackToCurrentSession_forwardsResultForSameSession() {
        var intent =
                newIntentBuilder(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET, TEST_URL)
                        .setRequestType(AutocompleteRequestType.AI_MODE)
                        .build();
        mActivity.handleNewIntent(intent, /* activityPresent= */ false);
        IntentCallback wrapped = mActivity.bindCallbackToCurrentSession(mIntentCallback);

        Intent data = new Intent();
        wrapped.onIntentCompleted(Activity.RESULT_OK, data);
        verify(mIntentCallback).onIntentCompleted(Activity.RESULT_OK, data);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void bindCallbackToCurrentSession_dropsResultAfterNewIntent() {
        var intent =
                newIntentBuilder(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET, TEST_URL)
                        .setRequestType(AutocompleteRequestType.AI_MODE)
                        .build();
        mActivity.handleNewIntent(intent, /* activityPresent= */ false);
        IntentCallback wrapped = mActivity.bindCallbackToCurrentSession(mIntentCallback);

        mActivity.handleNewIntent(intent, /* activityPresent= */ true);
        wrapped.onIntentCompleted(Activity.RESULT_OK, new Intent());
        verify(mIntentCallback, never()).onIntentCompleted(anyInt(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void bindCallbackToCurrentSession_nullCallback_returnsNull() {
        mActivity.handleNewIntent(
                buildTestWidgetIntent(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET),
                /* activityPresent= */ false);
        assertNull(mActivity.bindCallbackToCurrentSession(null));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void bindCallbackToCurrentSession_flagDisabled_returnsCallbackUnchanged() {
        mActivity.handleNewIntent(
                buildTestWidgetIntent(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET),
                /* activityPresent= */ false);
        assertEquals(mIntentCallback, mActivity.bindCallbackToCurrentSession(mIntentCallback));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void onTopResumedActivityChanged_keepsDraftOnFocusLoss() {
        mActivity.handleNewIntent(
                buildTestWidgetIntent(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET),
                /* activityPresent= */ false);
        mLocationBar.requestOmniboxFocus();

        mActivity.onTopResumedActivityChanged(false);
        assertTrue(mUrlBar.hasFocus());
        verify(mLocationBarCoordinator, never()).setUrlBarFocus(null);

        // The retained draft is discarded when a new session starts.
        mActivity.handleNewIntent(
                buildTestWidgetIntent(IntentOrigin.QUICK_ACTION_SEARCH_WIDGET),
                /* activityPresent= */ true);
        verify(mLocationBarCoordinator).setUrlBarFocus(null);
    }

    // Window bar colors cannot be set when edge-to-edge is enforced (Android 16+).
    @Test
    @Config(sdk = BaseRobolectricTestRunner.MIN_SDK)
    public void verifySearchBoxColorScheme_toggleIncognitoStatus() {
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);

        // Assert that the search box has the correct color scheme on inflation.
        int expectedRegularColor = mActivity.getColor(R.color.omnibox_suggestion_dropdown_bg);
        assertEquals(
                ColorStateList.valueOf(expectedRegularColor),
                ((GradientDrawable) mAnchorView.getBackground()).getColor());
        verify(mSearchBoxBackground)
                .setBackgroundColor(
                        ContextCompat.getColor(mActivity, R.color.search_suggestion_bg_color));
        // Assert that the control container has the same color as the anchor view.
        assertEquals(
                expectedRegularColor,
                ((ColorDrawable) mControlContainer.getBackground()).getColor());
        assertEquals(expectedRegularColor, mActivity.getWindow().getStatusBarColor());

        // Toggle the incognito state and check that the search box has the correct color scheme.
        mDataProvider.initialize(
                mActivity, /* isIncognitoBranded= */ true, /* isOffTheRecord= */ true);
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);

        int expectedIncognitoColor = mActivity.getColor(R.color.omnibox_dropdown_bg_incognito);
        assertEquals(
                ColorStateList.valueOf(expectedIncognitoColor),
                ((GradientDrawable) mAnchorView.getBackground()).getColor());
        verify(mSearchBoxBackground)
                .setBackgroundColor(
                        ContextCompat.getColor(
                                mActivity, R.color.toolbar_text_box_background_incognito));
        assertEquals(
                expectedIncognitoColor,
                ((ColorDrawable) mControlContainer.getBackground()).getColor());
        assertEquals(expectedIncognitoColor, mActivity.getWindow().getStatusBarColor());

        // Toggle to non-incognito and check that the search box has the correct color scheme.
        mDataProvider.initialize(
                mActivity, /* isIncognitoBranded= */ false, /* isOffTheRecord= */ false);
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);

        assertEquals(
                ColorStateList.valueOf(expectedRegularColor),
                ((GradientDrawable) mAnchorView.getBackground()).getColor());
        verify(mSearchBoxBackground, times(2))
                .setBackgroundColor(
                        ContextCompat.getColor(mActivity, R.color.search_suggestion_bg_color));
        assertEquals(
                expectedRegularColor,
                ((ColorDrawable) mControlContainer.getBackground()).getColor());
        assertEquals(expectedRegularColor, mActivity.getWindow().getStatusBarColor());
    }

    @Test
    public void verifySystemBarColors_withEdgeToEdgeHelper() {
        doReturn(mEdgeToEdgeSystemBarColorHelper)
                .when(mEdgeToEdgeManager)
                .getEdgeToEdgeSystemBarColorHelper();
        doReturn(true).when(mEdgeToEdgeSystemBarColorHelper).canSetStatusBarColor();
        mActivity.setEdgeToEdgeManagerForTesting(mEdgeToEdgeManager);

        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);

        int expectedRegularColor = mActivity.getColor(R.color.omnibox_suggestion_dropdown_bg);
        verify(mEdgeToEdgeSystemBarColorHelper)
                .setStatusBarColor(expectedRegularColor, /* forceLightIconColor= */ false);
        verify(mEdgeToEdgeSystemBarColorHelper).setNavigationBarColor(expectedRegularColor);

        mDataProvider.initialize(
                mActivity, /* isIncognitoBranded= */ true, /* isOffTheRecord= */ true);
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);

        int expectedIncognitoColor = mActivity.getColor(R.color.omnibox_dropdown_bg_incognito);
        verify(mEdgeToEdgeSystemBarColorHelper)
                .setStatusBarColor(expectedIncognitoColor, /* forceLightIconColor= */ false);
        verify(mEdgeToEdgeSystemBarColorHelper).setNavigationBarColor(expectedIncognitoColor);
    }

    @Test
    public void searchUiCoordinator_doesNotColorSystemBars() {
        // SearchUiCoordinator is embedded in windows it does not own (e.g. the tab search overlay),
        // so it must leave the system bars of its hosting activity alone.
        mActivity.getWindow().setStatusBarColor(Color.CYAN);
        mActivity.getWindow().setNavigationBarColor(Color.MAGENTA);

        SearchUiCoordinator coordinator = new SearchUiCoordinator(mActivity, mDataProvider);
        coordinator.setSearchBox(mLocationBar);
        coordinator.setAnchorView(mAnchorView);
        coordinator.setControlContainer(mControlContainer);
        coordinator.setLocationBarCoordinator(mLocationBarCoordinator);

        coordinator.setColorScheme(/* isIncognito= */ true);
        coordinator.setColorScheme(/* isIncognito= */ false);
        coordinator.beginQuery(
                SearchActivitySession.forHub(/* query= */ null), /* windowAndroid= */ null);

        assertEquals(Color.CYAN, mActivity.getWindow().getStatusBarColor());
        assertEquals(Color.MAGENTA, mActivity.getWindow().getNavigationBarColor());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.KEYBOARD_ESC_BACK_NAVIGATION)
    public void testDispatchKeyEvent_escapeKey_consumedByBackPressManager() {
        doReturn(true).when(mBackPressManager).processEscapeKeyEvent();
        mActivity.setBackPressManagerForTesting(mBackPressManager);

        KeyEvent event = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE);
        assertTrue(mActivity.dispatchKeyEvent(event));
        assertFalse(mActivity.isFinishing());
        verify(mBackPressManager).processEscapeKeyEvent();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.KEYBOARD_ESC_BACK_NAVIGATION)
    public void testDispatchKeyEvent_escapeKey_notConsumedByBackPressManager() {
        doReturn(false).when(mBackPressManager).processEscapeKeyEvent();
        mActivity.setBackPressManagerForTesting(mBackPressManager);

        KeyEvent event = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE);
        assertTrue(mActivity.dispatchKeyEvent(event));
        assertTrue(mActivity.isFinishing());
        verify(mBackPressManager).processEscapeKeyEvent();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.KEYBOARD_ESC_BACK_NAVIGATION)
    public void testDispatchKeyEvent_escapeKey_featureDisabled() {
        mActivity.setBackPressManagerForTesting(mBackPressManager);

        KeyEvent event = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE);
        assertFalse(mActivity.dispatchKeyEvent(event));
        assertFalse(mActivity.isFinishing());
        verify(mBackPressManager, never()).processEscapeKeyEvent();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.KEYBOARD_ESC_BACK_NAVIGATION)
    public void testDispatchKeyEvent_otherKeys_notIntercepted() {
        mActivity.setBackPressManagerForTesting(mBackPressManager);

        KeyEvent event = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER);
        assertFalse(mActivity.dispatchKeyEvent(event));
        assertFalse(mActivity.isFinishing());
        verify(mBackPressManager, never()).processEscapeKeyEvent();
    }

    @Test
    public void hubSearch_acquiresAndReleasesArchivedTabsLeaseAndRefreshesAutocomplete() {
        setUpArchivedTabsOrchestrator(/* setProfile= */ true);
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);
        verify(mArchivedTabModelOrchestrator).acquireLease(LeaseReason.SEARCH_OVERLAY);
        verify(mArchivedTabModelOrchestrator).runOnTabStateInitialized(any());

        mInitRunnableCaptor.getValue().run();
        verify(mLocationBarCoordinator).refreshAutocomplete();

        mActivity.finish(TerminationReason.CUSTOM_BACK_ARROW, null);
        verify(mInitObserver).destroy();
        verify(mArchivedTabsLease).destroy();
    }

    @Test
    public void hubSearch_acquiresArchivedTabsLeaseWhenProfileAvailableAtNativeInit() {
        setUpArchivedTabsOrchestrator(/* setProfile= */ false);
        doReturn(true).when(mArchivedTabModelOrchestrator).isTabStateInitialized();

        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);
        verify(mArchivedTabModelOrchestrator, never()).acquireLease(anyInt());

        setProfile(mProfile);
        mActivity.finishNativeInitialization();
        verify(mArchivedTabModelOrchestrator).acquireLease(LeaseReason.SEARCH_OVERLAY);
        verify(mArchivedTabModelOrchestrator, never()).runOnTabStateInitialized(any());

        mActivity.finish(TerminationReason.CUSTOM_BACK_ARROW, null);
        verify(mArchivedTabsLease).destroy();
    }

    @Test
    public void hubSearch_skipsNonHubOrIncognitoAndReleasesOnEndSessionOrFinish() {
        setUpArchivedTabsOrchestrator(/* setProfile= */ true);
        doReturn(true).when(mSecondaryOtrProfile).isOffTheRecord();
        doReturn(mSecondaryOtrProfile).when(mProfile).getPrimaryOtrProfile(true);
        Intent incognitoHubIntent = buildTestServiceIntent(IntentOrigin.HUB);
        incognitoHubIntent.putExtra(SearchActivityExtras.EXTRA_IS_INCOGNITO, true);
        mActivity.setIntent(incognitoHubIntent);
        mActivity.createProfileProvider();
        mActivity.handleNewIntent(incognitoHubIntent, false);
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.SEARCH_WIDGET), false);
        verify(mArchivedTabModelOrchestrator, never()).acquireLease(anyInt());

        Intent regularHubIntent = buildTestServiceIntent(IntentOrigin.HUB);
        mActivity.setIntent(regularHubIntent);
        mActivity.createProfileProvider();
        mActivity.handleNewIntent(regularHubIntent, false);
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.SEARCH_WIDGET), true);
        verify(mInitObserver).destroy();
        verify(mArchivedTabsLease).destroy();

        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), true);
        mActivity.finish(TerminationReason.CUSTOM_BACK_ARROW, null);
        verify(mInitObserver, times(2)).destroy();
        verify(mArchivedTabsLease, times(2)).destroy();
        mInitRunnableCaptor.getValue().run();
        verify(mLocationBarCoordinator, never()).refreshAutocomplete();
    }

    private void setUpArchivedTabsOrchestrator(boolean setProfile) {
        lenient().doReturn(false).when(mProfile).isOffTheRecord();
        lenient()
                .doReturn(mArchivedTabsLease)
                .when(mArchivedTabModelOrchestrator)
                .acquireLease(LeaseReason.SEARCH_OVERLAY);
        lenient().doReturn(false).when(mArchivedTabModelOrchestrator).isTabStateInitialized();
        lenient()
                .doReturn(mInitObserver)
                .when(mArchivedTabModelOrchestrator)
                .runOnTabStateInitialized(mInitRunnableCaptor.capture());
        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedTabModelOrchestrator);
        if (setProfile) {
            setProfile(mProfile);
        }
    }

    @Test
    public void onNewIntent_recreatesWhenProfileOrIncognitoChanges() {
        doReturn("Default").when(mProfile).getBaseName();
        doReturn("Profile 1").when(mSecondaryProfile).getBaseName();
        setProfile(mProfile);

        // Same profile token and incognito state: reuse activity without recreating.
        Intent firstIntent = buildTestServiceIntent(IntentOrigin.HUB);
        ProfileTokenUtils.addProfileToIntent(mProfile, firstIntent);
        Intent sameProfileIntent = buildTestServiceIntent(IntentOrigin.HUB);
        ProfileTokenUtils.addProfileToIntent(mProfile, sameProfileIntent);

        mActivity.onNewIntent(sameProfileIntent, firstIntent);
        assertFalse(mActivity.mRecreated);
        assertEquals(sameProfileIntent, mActivity.getIntent());

        // Same profile token, different incognito state: recreate without running handleNewIntent.
        clearInvocations(mLocationBarCoordinator);
        Intent incognitoIntent = buildTestServiceIntent(IntentOrigin.HUB);
        incognitoIntent.putExtra(SearchActivityExtras.EXTRA_IS_INCOGNITO, true);
        ProfileTokenUtils.addProfileToIntent(mProfile, incognitoIntent);
        mActivity.onNewIntent(incognitoIntent, sameProfileIntent);
        assertTrue(mActivity.mRecreated);
        assertEquals(incognitoIntent, mActivity.getIntent());
        verify(mLocationBarCoordinator, never()).setUrlBarFocus(any());

        // Different profile token: recreate without running handleNewIntent.
        mActivity.mRecreated = false;
        Intent secondaryIntent = buildTestServiceIntent(IntentOrigin.HUB);
        ProfileTokenUtils.addProfileToIntent(mSecondaryProfile, secondaryIntent);
        mActivity.onNewIntent(secondaryIntent, sameProfileIntent);
        assertTrue(mActivity.mRecreated);
        assertEquals(secondaryIntent, mActivity.getIntent());
        verify(mLocationBarCoordinator, never()).setUrlBarFocus(any());

        // Tokenized -> untokenized: recreate so fallback profile is re-resolved.
        mActivity.mRecreated = false;
        Intent widgetIntent = buildTestWidgetIntent(IntentOrigin.SEARCH_WIDGET);
        mActivity.onNewIntent(widgetIntent, secondaryIntent);
        assertTrue(mActivity.mRecreated);
        assertEquals(widgetIntent, mActivity.getIntent());
        verify(mLocationBarCoordinator, never()).setUrlBarFocus(any());
    }

    @Test
    public void createProfileProvider_resolvesIncognitoProfileFromIntent() {
        doReturn(true).when(mSecondaryOtrProfile).isOffTheRecord();
        doReturn(mSecondaryOtrProfile).when(mProfile).getPrimaryOtrProfile(true);
        setProfile(mProfile);

        Intent incognitoIntent = buildTestServiceIntent(IntentOrigin.HUB);
        incognitoIntent.putExtra(SearchActivityExtras.EXTRA_IS_INCOGNITO, true);
        mActivity.setIntent(incognitoIntent);
        mActivity.createProfileProvider();
        assertEquals(mSecondaryOtrProfile, mProfileSupplier.get());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void handleNewIntent_endsPreviousOmniboxInput() {
        setProfile(mProfile);
        mActivity.handleNewIntent(buildTestServiceIntent(IntentOrigin.HUB), false);
        clearInvocations(mLocationBarCoordinator);

        mActivity.handleNewIntent(
                buildTestServiceIntent(IntentOrigin.HUB), /* activityPresent= */ true);
        verify(mLocationBarCoordinator).setUrlBarFocus(null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLEAR_INTENT_WHEN_RECREATED)
    public void onCreate_preservesIntentExtrasWhenRecreatedWithClearIntentFlagEnabled() {
        Intent intent = buildTestServiceIntent(IntentOrigin.HUB);
        intent.putExtra(SearchActivityExtras.EXTRA_IS_INCOGNITO, true);
        intent.putExtra(SearchManager.QUERY, "test_query");

        mActivity.setIntent(intent);
        mController.create(new Bundle());

        Intent resultIntent = mActivity.getIntent();
        assertTrue(SearchActivityUtils.getIntentIncognitoStatus(resultIntent));
        assertEquals(IntentOrigin.HUB, SearchActivityUtils.getIntentOrigin(resultIntent));
        assertEquals("test_query", SearchActivityUtils.getIntentQuery(resultIntent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLEAR_INTENT_WHEN_RECREATED)
    public void onCreate_rewritesFromHistoryIntentWithClearIntentFlagEnabled() {
        Intent intent = buildTestServiceIntent(IntentOrigin.HUB);
        intent.putExtra(SearchManager.QUERY, "test_query");
        intent.addFlags(Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY);

        mActivity.setIntent(intent);
        mController.create();

        Intent resultIntent = mActivity.getIntent();
        assertEquals(Intent.ACTION_MAIN, resultIntent.getAction());
        assertFalse(resultIntent.hasExtra(SearchManager.QUERY));
    }

    @Test
    public void searchBoxDataProvider_nonIncognitoBrandedOtrProfile() {
        mDataProvider.initialize(
                mActivity, /* isIncognitoBranded= */ false, /* isOffTheRecord= */ true);
        assertFalse(mDataProvider.isIncognitoBranded());
        assertEquals(
                ChromeColors.getPrimaryBackgroundColor(mActivity, /* isIncognito= */ false),
                mDataProvider.getPrimaryColor());
        assertTrue(mDataProvider.isOffTheRecord());
        assertTrue(mDataProvider.isIncognito());

        mDataProvider.initialize(
                mActivity, /* isIncognitoBranded= */ true, /* isOffTheRecord= */ true);
        assertTrue(mDataProvider.isIncognitoBranded());
        assertEquals(
                ChromeColors.getPrimaryBackgroundColor(mActivity, /* isIncognito= */ true),
                mDataProvider.getPrimaryColor());
        assertTrue(mDataProvider.isOffTheRecord());
        assertTrue(mDataProvider.isIncognito());
    }

    @Test
    public void openChromeBrowser_stampsOriginWindowId() {
        setProfile(mProfile);
        Intent intent = newIntentBuilder(IntentOrigin.HUB, TEST_URL).build();
        intent.putExtra(SearchActivityExtras.EXTRA_ORIGINATING_WINDOW_ID, 7);
        mActivity.handleNewIntent(intent, /* activityPresent= */ false);

        mActivity.finish(TerminationReason.NAVIGATION, LOAD_URL_PARAMS_SIMPLE);

        Intent launchedIntent = mShadowActivity.getNextStartedActivity();
        assertEquals(7, launchedIntent.getIntExtra(BrowserIntentUtils.EXTRA_WINDOW_ID, -1));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void openChromeBrowser_stampsOriginalProfileToken() {
        doReturn("Default").when(mProfile).getBaseName();
        doReturn(mProfile).when(mProfile).getOriginalProfile();
        doReturn(true).when(mSecondaryOtrProfile).isOffTheRecord();
        doReturn(mSecondaryOtrProfile).when(mProfile).getPrimaryOtrProfile(true);
        doReturn(mProfile).when(mSecondaryOtrProfile).getOriginalProfile();
        setProfile(mProfile);

        Intent intent = newIntentBuilder(IntentOrigin.HUB, TEST_URL).build();
        intent.putExtra(SearchActivityExtras.EXTRA_IS_INCOGNITO, true);
        mActivity.setIntent(intent);
        mActivity.createProfileProvider();
        mActivity.handleNewIntent(intent, false);
        mActivity.finish(TerminationReason.NAVIGATION, LOAD_URL_PARAMS_SIMPLE);

        Intent launchedIntent = mShadowActivity.getNextStartedActivity();
        assertNotNull(launchedIntent);
        String token = ProfileTokenUtils.getProfileToken(launchedIntent);
        assertEquals("Default", ProfileTokenUtils.getOriginalProfileBaseName(token));
        assertTrue(ProfileTokenUtils.parseProfileToken(token).getOtrProfileId().isEmpty());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void openChromeBrowser_omitsProfileTokenWhenFlagDisabled() {
        setProfile(mProfile);

        mActivity.handleNewIntent(newIntentBuilder(IntentOrigin.HUB, TEST_URL).build(), false);
        mActivity.finish(TerminationReason.NAVIGATION, LOAD_URL_PARAMS_SIMPLE);

        Intent launchedIntent = mShadowActivity.getNextStartedActivity();
        assertNotNull(launchedIntent);
        assertFalse(ProfileTokenUtils.hasProfileToken(launchedIntent));
    }
}
