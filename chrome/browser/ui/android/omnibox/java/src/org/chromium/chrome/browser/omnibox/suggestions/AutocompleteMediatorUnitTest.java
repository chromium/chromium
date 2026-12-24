// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.Handler;
import android.view.ContextThemeWrapper;
import android.view.KeyEvent;
import android.view.View;

import androidx.annotation.Nullable;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowBuild;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowPackageManager;
import org.robolectric.shadows.ShadowPausedSystemClock;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.omnibox.DeferredIMEWindowInsetApplicationCallback;
import org.chromium.chrome.browser.omnibox.FuseboxSessionState;
import org.chromium.chrome.browser.omnibox.LocationBarDataProvider;
import org.chromium.chrome.browser.omnibox.LocationBarEmbedderUiOverrides;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics.ImeActionKeyDownResult;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics.PrefetchResult;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.UrlBarEditingTextStateProvider;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxCoordinator;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.AiModeActivationSource;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.FuseboxAttachmentButtonType;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteCoordinator.NavigationTarget;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteCoordinator.OmniboxSuggestionsVisualStateObserver;
import org.chromium.chrome.browser.omnibox.suggestions.SelectionController.TraversalMode;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionCommonProperties.RoundSides;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxActionDelegateImpl;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxActionFactory;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxActionInSuggest;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxContextualSearchFulfillmentAction;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxLensOverlayAction;
import org.chromium.chrome.browser.omnibox.suggestions.action.OmniboxPedal;
import org.chromium.chrome.browser.omnibox.suggestions.action.SiteSearchAction;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.chrome.browser.preferences.ProfilePreferenceKeys;
import org.chromium.chrome.browser.preloading.PreloadingFeatureMap;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.Tab.LoadUrlResult;
import org.chromium.chrome.browser.tab.Tab.TabLoadStatus;
import org.chromium.chrome.browser.ui.extensions.ExtensionUi;
import org.chromium.chrome.browser.ui.extensions.ExtensionUiBackend;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.favicon.LargeIconBridgeJni;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteInput.AutocompleteState;
import org.chromium.components.omnibox.AutocompleteInput.SiteSearchData;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.AutocompleteMatchBuilder;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.AutocompleteResult;
import org.chromium.components.omnibox.AutocompleteStopReason;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.omnibox.OmniboxSuggestionType;
import org.chromium.components.omnibox.action.OmniboxPedalId;
import org.chromium.components.omnibox.suggestions.OmniboxSuggestionUiType;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.StarterPackId;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.omnibox.mojom.NavigationPredictor;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyObservable.PropertyObserver;
import org.chromium.ui.mojom.WindowOpenDisposition;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.lang.ref.WeakReference;
import java.time.Duration;
import java.util.ArrayList;
import java.util.List;
import java.util.function.Consumer;

/** Tests for {@link AutocompleteMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = ShadowLooper.class)
public class AutocompleteMediatorUnitTest {
    private static final int SUGGESTION_MIN_HEIGHT = 20;
    private static final long TEST_EVENT_TIME = 123L;
    private static final GURL PAGE_URL = new GURL("https://www.site.com/page.html");
    private static final String PAGE_TITLE = "Page Title";
    private static final String TABS_STARTER_PACK_KEYWORD = "@tabs";
    private static final String SAMPLE_QUERY = "sample query";
    private static final ComponentName DIALER_ACTIVITY =
            new ComponentName("com.example.dialer", "com.example.dialer.DialerActivity");

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private AutocompleteDelegate mAutocompleteDelegate;
    @Mock private UrlBarEditingTextStateProvider mTextStateProvider;
    @Mock private SuggestionProcessor mMockProcessor;
    @Mock private AutocompleteController mAutocompleteController;
    @Mock private AutocompleteMatch mAutocompleteMatch;
    @Mock private AutocompleteController.Natives mControllerJniMock;
    @Mock private LocationBarDataProvider mLocationBarDataProvider;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private OmniboxActionDelegateImpl mOmniboxActionDelegate;
    @Mock private LargeIconBridge.Natives mLargeIconBridgeJniMock;
    @Mock private NavigationHandle mNavigationHandle;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private OmniboxSuggestionsDropdownEmbedder mEmbedder;
    @Mock private InsetObserver mInsetObserver;
    @Mock private OmniboxSuggestionsVisualStateObserver mVisualStateObserver;
    @Mock private DeferredIMEWindowInsetApplicationCallback mDeferredImeCallback;
    @Mock private FuseboxCoordinator mFuseboxCoordinator;
    @Mock private LocationBarEmbedderUiOverrides mUiOverrides;
    @Mock private SideUiStateProvider mSideUiStateProvider;
    @Mock private PreloadingFeatureMap mPreloadingFeatureMap;
    @Mock private ComposeboxQueryControllerBridge mComposeboxQueryControllerBridge;
    @Mock private Callback<GURL> mGurlCallback;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private Profile mProfile;
    @Mock private PrefService mPrefService;
    @Mock private TemplateUrl mTemplateUrl;
    @Mock private PropertyObserver<PropertyKey> mPropertyObserver;
    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private ExtensionUiBackend mExtensionUiBackend;

    @Captor private ArgumentCaptor<OmniboxLoadUrlParams> mOmniboxLoadUrlParamsCaptor;
    @Captor private ArgumentCaptor<Consumer<SiteSearchData>> mKeywordModeEnteredCaptor;
    @Captor private ArgumentCaptor<Callback<GURL>> mUrlCallbackCaptor;
    @Captor private ArgumentCaptor<AutocompleteInput> mAutocompleteInputCaptor;
    @Captor private ArgumentCaptor<PropertyModel> mDialogCaptor;

    private Activity mActivity;
    private PropertyModel mListModel;
    private OmniboxResourceProvider mResourceProvider;
    private AutocompleteMediator mMediator;
    private List<AutocompleteMatch> mSuggestionsList;
    private AutocompleteResult mAutocompleteResult;
    private ModelList mSuggestionModels;
    private SettableNonNullObservableSupplier<@ControlsPosition Integer> mToolbarPositionSupplier;
    private SettableNonNullObservableSupplier<@FuseboxState Integer> mFuseboxStateSupplier;
    private SettableNonNullObservableSupplier<@FuseboxLayoutMode Integer>
            mFuseboxLayoutModeSupplier;
    private SettableNonNullObservableSupplier<Boolean> mUrlTextWrappingSupplier;
    private final SettableNullableObservableSupplier<SideUiStateProvider>
            mSideUiStateProviderSupplier = ObservableSuppliers.createNullable();
    private Context mContext;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        mResourceProvider =
                new OmniboxResourceProvider(mContext, BrandedColorScheme.LIGHT_BRANDED_THEME);

        OmniboxActionFactory.setDialerAvailableForTesting(null);
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        PreloadingFeatureMap.setInstanceForTesting(mPreloadingFeatureMap);
        LargeIconBridgeJni.setInstanceForTesting(mLargeIconBridgeJniMock);
        AutocompleteControllerJni.setInstanceForTesting(mControllerJniMock);
        mToolbarPositionSupplier = ObservableSuppliers.createNonNull(ControlsPosition.TOP);
        mFuseboxStateSupplier = ObservableSuppliers.createNonNull(FuseboxState.DISABLED);
        mFuseboxLayoutModeSupplier = ObservableSuppliers.createNonNull(FuseboxLayoutMode.TOOLBAR);
        mUrlTextWrappingSupplier = ObservableSuppliers.createNonNull(false);
        lenient()
                .doReturn(new SideUiSpecs(0, 0))
                .when(mSideUiStateProvider)
                .getCurrentSideUiSpecs();

        lenient().doReturn(mAutocompleteController).when(mControllerJniMock).getForProfile(any());

        mSuggestionModels = new ModelList();
        mListModel =
                new PropertyModel.Builder(SuggestionListProperties.ALL_KEYS)
                        .with(SuggestionListProperties.SUGGESTION_MODELS, mSuggestionModels)
                        .build();

        var controller = Robolectric.buildActivity(Activity.class).setup();
        controller.windowFocusChanged(true);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        mActivity = controller.get();
        lenient().doReturn(mInsetObserver).when(mWindowAndroid).getInsetObserver();
        lenient().doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();
        lenient()
                .doReturn(mToolbarPositionSupplier)
                .when(mLocationBarDataProvider)
                .getToolbarPositionSupplier();

        lenient()
                .doReturn(mFuseboxStateSupplier)
                .when(mFuseboxCoordinator)
                .getFuseboxStateSupplier();
        lenient()
                .doReturn(mFuseboxLayoutModeSupplier)
                .when(mFuseboxCoordinator)
                .getFuseboxLayoutModeSupplier();
        mSideUiStateProviderSupplier.set(mSideUiStateProvider);
        lenient()
                .doReturn(mSideUiStateProviderSupplier)
                .when(mUiOverrides)
                .getSideUiStateProviderSupplier();

        mMediator = createMediator();
        mMediator
                .getDropdownItemViewInfoListBuilderForTest()
                .registerSuggestionProcessor(mMockProcessor);
        lenient().doReturn(SUGGESTION_MIN_HEIGHT).when(mMockProcessor).getMinimumViewHeight();
        lenient().doReturn(true).when(mMockProcessor).doesProcessSuggestion(any(), anyInt());
        lenient()
                .doAnswer((invocation) -> new PropertyModel(SuggestionCommonProperties.ALL_KEYS))
                .when(mMockProcessor)
                .createModel();
        lenient().doReturn(OmniboxSuggestionUiType.DEFAULT).when(mMockProcessor).getViewTypeId();

        mSuggestionsList = buildSampleSuggestionsList(10, "Suggestion");
        mAutocompleteResult = spy(AutocompleteResult.fromCache(mSuggestionsList, null));
        lenient().doReturn(true).when(mAutocompleteDelegate).isKeyboardActive();
        lenient().doReturn("").when(mTextStateProvider).getTextWithAutocomplete();
        lenient()
                .when(mAutocompleteController.onNavigationLikely(any(), any(), anyInt(), anyInt()))
                .thenReturn(true);
        setUpLocationBarDataProvider(
                JUnitTestGURLs.NTP_URL,
                "New Tab Page",
                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS);

        mMediator.setOmniboxSuggestionsVisualStateObserver(mVisualStateObserver);
        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ true);
    }

    private AutocompleteMediator createMediator() {
        return new AutocompleteMediator(
                mContext,
                mResourceProvider,
                mAutocompleteDelegate,
                mTextStateProvider,
                mListModel,
                new Handler(),
                () -> mModalDialogManager,
                null,
                null,
                mLocationBarDataProvider,
                tabGroupId -> {},
                url -> false,
                mOmniboxActionDelegate,
                mActivityLifecycleDispatcher,
                mEmbedder,
                mWindowAndroid,
                mDeferredImeCallback,
                mFuseboxCoordinator,
                mUiOverrides,
                mUrlTextWrappingSupplier);
    }

    /**
     * Build a fake suggestions list with elements named 'Suggestion #', where '#' is the suggestion
     * index (1-based).
     *
     * @param count Number of autocomplete suggestions to generate.
     * @param prefix Text prefix to prepend to each generated suggestion query.
     * @return List of suggestions.
     */
    private List<AutocompleteMatch> buildSampleSuggestionsList(int count, String prefix) {
        List<AutocompleteMatch> list = new ArrayList<>();
        for (int index = 0; index < count; ++index) {
            AutocompleteMatchBuilder builder =
                    AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                            .setDisplayText(prefix + (index + 1));
            if (index == 0) {
                builder.setInlineAutocompletion("inline_autocomplete")
                        .setAllowedToBeDefaultMatch(/* allowedToBeDefaultMatch= */ true);
            }
            list.add(builder.build());
        }

        return list;
    }

    /**
     * Build AutocompleteInput for the supplied input parameters.
     *
     * @param url The URL to report as a current URL.
     * @param title The Page Title to report.
     * @param pageClassification The Page classification to report.
     * @return A mocked FuseboxSessionState for the given input.
     */
    private FuseboxSessionState createSession(
            GURL url, String title, @PageClassification int pageClassification) {
        var autocompleteInput = new AutocompleteInput();
        autocompleteInput.setPageUrl(url);
        autocompleteInput.setPageTitle(title);
        autocompleteInput.setPageClassification(pageClassification);

        var session = mock(FuseboxSessionState.class);
        lenient().doReturn(mProfile).when(session).getProfile();
        lenient().doReturn(mAutocompleteController).when(session).getAutocompleteController();
        lenient().doReturn(autocompleteInput).when(session).getAutocompleteInput();
        lenient()
                .doReturn(mComposeboxQueryControllerBridge)
                .when(session)
                .getComposeboxQueryControllerBridge();
        return session;
    }

    private FuseboxSessionState createEmptySession() {
        return createSession(PAGE_URL, PAGE_TITLE, PageClassification.BLANK);
    }

    private FuseboxSessionState createSession(@AutocompleteRequestType int requestType) {
        var session = createSession(PAGE_URL, PAGE_TITLE, PageClassification.OTHER);
        session.getAutocompleteInput().setRequestType(requestType);
        return session;
    }

    private FuseboxSessionState createSession(
            @AutocompleteRequestType int requestType, String userText) {
        var session = createSession(requestType);
        session.getAutocompleteInput().setUserText(userText);
        return session;
    }

    private FuseboxSessionState setUpSessionForPendingItemSelection() {
        var session = createEmptySession();
        mMediator.beginInput(session);
        mMediator.allowPendingItemSelection();
        return session;
    }

    private AutocompleteMatch createSearchSuggestMatch() {
        return AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                .setDisplayText(SAMPLE_QUERY)
                .setIsSearch(/* isSearch= */ true)
                .setAllowedToBeDefaultMatch(/* allowedToBeDefaultMatch= */ true)
                .build();
    }

    private AutocompleteMatch createExactUrlMatch(GURL url) {
        return AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                .setDisplayText(SAMPLE_QUERY)
                .setIsSearch(/* isSearch= */ false)
                .setAllowedToBeDefaultMatch(/* allowedToBeDefaultMatch= */ true)
                .setUrl(url)
                .build();
    }

    private AutocompleteResult createAutocompleteResult(AutocompleteMatch... matches) {
        return AutocompleteResult.fromCache(List.of(matches), /* groupsInfo= */ null);
    }

    private void loadUrlForOmniboxMatch(GURL url) {
        loadUrlForOmniboxMatch(mAutocompleteMatch, url);
    }

    private void loadUrlForOmniboxMatch(AutocompleteMatch match, GURL url) {
        mMediator.loadUrlForOmniboxMatch(
                /* matchIndex= */ 0,
                match,
                url,
                /* inputStart= */ 0,
                /* openInNewTab= */ false,
                /* openInNewWindow= */ false,
                /* openInBackground= */ false);
    }

    private void setUpSessionAndMatch(
            @AutocompleteRequestType int requestType, @OmniboxSuggestionType int matchType) {
        var session = createSession(requestType);
        mMediator.beginInput(session);
        doReturn(matchType).when(mAutocompleteMatch).getType();
    }

    private void verifyLoadUrl(GURL expectedUrl) {
        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(expectedUrl.getSpec(), mOmniboxLoadUrlParamsCaptor.getValue().url);
    }

    /**
     * Clicks a search suggestion in AI Mode from the given page and returns the resulting load
     * parameters.
     *
     * @param pageUrl The URL of the page the query is submitted from.
     * @param modifiers The key modifiers held while clicking the suggestion.
     */
    private OmniboxLoadUrlParams clickAimSuggestionAndGetParams(GURL pageUrl, int modifiers) {
        setUpLocationBarDataProvider(pageUrl, PAGE_TITLE, PageClassification.OTHER);
        mMediator.beginInput(createSession(AutocompleteRequestType.AI_MODE));
        doAnswer(
                        invocation -> {
                            Callback<GURL> callback = invocation.getArgument(1);
                            callback.onResult(JUnitTestGURLs.BLUE_1);
                            return null;
                        })
                .when(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(any(), any());

        mMediator.onSuggestionClicked(
                createSearchSuggestMatch(), /* matchIndex= */ 0, JUnitTestGURLs.RED_1, modifiers);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        return mOmniboxLoadUrlParamsCaptor.getValue();
    }

    private void verifySuggestionModelsRoundSides(@RoundSides int roundSides) {
        assertTrue(mSuggestionModels.size() > 0);
        for (int i = 0; i < mSuggestionModels.size(); i++) {
            PropertyModel model = mSuggestionModels.get(i).model;
            if (model.containsKey(SuggestionCommonProperties.BG_ROUND_SIDES)) {
                assertEquals(
                        "Unexpected round sides for suggestion at position " + i,
                        roundSides,
                        model.get(SuggestionCommonProperties.BG_ROUND_SIDES));
            }
        }
    }

    /**
     * Set up LocationBarDataProvider to report supplied values.
     *
     * @param url The URL to report as a current URL.
     * @param title The Page Title to report.
     * @param pageClassification The Page classification to report.
     */
    void setUpLocationBarDataProvider(
            GURL url, String title, @PageClassification int pageClassification) {
        lenient().when(mLocationBarDataProvider.hasTab()).thenReturn(true);
        lenient().when(mLocationBarDataProvider.getCurrentGurl()).thenReturn(url);
        lenient().when(mLocationBarDataProvider.getTitle()).thenReturn(title);
        lenient()
                .when(mLocationBarDataProvider.getPageClassification(/* prefetch= */ false))
                .thenReturn(pageClassification);
    }

    /** Sets the native object reference for all suggestions in mSuggestionList. */
    void setSuggestionNativeObjectRef() {
        for (int index = 0; index < mSuggestionsList.size(); index++) {
            mSuggestionsList.get(index).updateNativeObjectRef(index + 1);
        }
    }

    private static HistogramWatcher expectImeActionKeyDownResult(
            @ImeActionKeyDownResult int result) {
        return HistogramWatcher.newSingleRecordWatcher(
                OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_RESULT, result);
    }

    /** Begins input and offers suggestions computed for the supplied user text. */
    private FuseboxSessionState beginInputWithSuggestionsFor(String userText) {
        var session = createEmptySession();
        session.getAutocompleteInput().setUserText(userText);
        mMediator.beginInput(session);
        mSuggestionsList.add(0, createDefaultMatch(userText, JUnitTestGURLs.URL_1));
        // Pass a copy: AutocompleteResult keeps a reference to the list, and the mediator ignores
        // results that are equal to the current ones.
        mMediator.onSuggestionsReceived(
                AutocompleteResult.fromCache(new ArrayList<>(mSuggestionsList), null),
                /* isFinal= */ true);
        return session;
    }

    private static AutocompleteMatch createDefaultMatch(String userText, GURL url) {
        // AutocompleteMatch#equals() does not compare URLs, and the mediator ignores results that
        // are equal to the current ones. The description makes matches for different URLs differ.
        return AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED)
                .setDisplayText(userText)
                .setDescription(url.getSpec())
                .setInlineAutocompletion("")
                .setAllowedToBeDefaultMatch(/* allowedToBeDefaultMatch= */ true)
                .setUrl(url)
                .build();
    }

    /** Clicks a match for http://example.com/ of the given type, after the user typed userText. */
    private OmniboxLoadUrlParams clickHttpMatchAfterTyping(
            String userText, @OmniboxSuggestionType int type) {
        var session = createEmptySession();
        session.getAutocompleteInput().setUserText(userText);
        mMediator.beginInput(session);
        var url = new GURL("http://example.com/");
        var match = new AutocompleteMatchBuilder(type).setUrl(url).build();

        mMediator.onSuggestionClicked(match, /* matchIndex= */ 0, url, /* modifiers= */ 0);
        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        return mOmniboxLoadUrlParamsCaptor.getValue();
    }

    @Test
    public void beginEndInput_propagatesSessionStateToProcessors() {
        // beginInput must notify processors that the session is active so per-session
        // state (e.g. cached suggestion images) can be set up.
        mMediator.beginInput(createEmptySession());
        verify(mMockProcessor, atLeastOnce()).onOmniboxSessionStateChange(true);

        clearInvocations(mMockProcessor);

        // endInput must notify processors that the session has ended so per-session
        // state can be released. Regression test: this used to be propagated as `true`,
        // preventing DropdownItemViewInfoListBuilder from clearing its image cache.
        mMediator.endInput();
        verify(mMockProcessor, atLeastOnce()).onOmniboxSessionStateChange(false);
        verify(mMockProcessor, never()).onOmniboxSessionStateChange(true);
    }

    @Test
    public void endInput_clearsSiteSearchChip() {
        var session = createEmptySession();
        mMediator.beginInput(session);
        session.getAutocompleteInput()
                .setSiteSearchData(new SiteSearchData("history", "Search history"));
        verify(mTextStateProvider).setSiteSearchChip("Search history");

        mMediator.endInput();
        verify(mTextStateProvider).setSiteSearchChip(null);
    }

    @Test
    public void beginInput_restoresSiteSearchChip() {
        var session = createEmptySession();
        session.getAutocompleteInput()
                .setSiteSearchData(new SiteSearchData("history", "Search history"));

        mMediator.beginInput(session);
        verify(mTextStateProvider).setSiteSearchChip("Search history");

        clearInvocations(mTextStateProvider);
        mMediator.endInput();
        verify(mTextStateProvider).setSiteSearchChip(null);

        clearInvocations(mTextStateProvider);
        mMediator.beginInput(session);
        verify(mTextStateProvider).setSiteSearchChip("Search history");
    }

    @Test
    public void restoreInitialInput_clearsSiteSearchChipInStandby() {
        var session = createEmptySession();
        var input = session.getAutocompleteInput();
        input.setInitialUserText("https://example.com");
        input.setUserText("wiki");
        mMediator.beginInput(session);
        input.setSiteSearchData(new SiteSearchData("@bookmarks", "Search Bookmarks"));
        verify(mTextStateProvider).setSiteSearchChip("Search Bookmarks");

        clearInvocations(mTextStateProvider, mAutocompleteController);
        input.setAutocompleteState(AutocompleteState.STANDBY);
        input.restoreInitialInput();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTextStateProvider).setSiteSearchChip(null);
        verify(mAutocompleteController, never()).start(any(), any(), anyInt(), anyBoolean());
        verify(mAutocompleteController, never()).startZeroSuggest(any(), any());
    }

    /**
     * Verifies that triggerSiteSearch successfully executes a SITE_SEARCH action when a matching
     * suggestion with an action is available.
     */
    @Test
    public void triggerSiteSearchSpaceSuccess() {
        // Setup: Start session and mock text state.
        var session = createEmptySession();
        mMediator.beginInput(session);

        doReturn(true)
                .when(mPrefService)
                .getBoolean(AutocompleteMediator.KEYWORD_SPACE_TRIGGERING_ENABLED_PREF);
        doReturn("bing").when(mTextStateProvider).getTextWithoutAutocomplete();
        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn("bing").when(mTemplateUrl).getKeyword();
        doReturn("Bing").when(mTemplateUrl).getShortName();
        doReturn(mTemplateUrl).when(mAutocompleteController).getTemplateUrlForText("bing");

        assertTrue(mMediator.triggerSiteSearch(SiteSearchActivationSource.SPACE));
        verify(mAutocompleteDelegate).setOmniboxEditingText("");
    }

    /** Verifies that triggerSiteSearch fails (returns false) if the Omnibox text is empty. */
    @Test
    public void triggerSiteSearch_Failure_NoText() {
        mMediator.beginInput(createEmptySession());
        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(true)
                .when(mPrefService)
                .getBoolean(AutocompleteMediator.KEYWORD_SPACE_TRIGGERING_ENABLED_PREF);
        doReturn("").when(mTextStateProvider).getTextWithoutAutocomplete();

        assertFalse(mMediator.triggerSiteSearch(SiteSearchActivationSource.SPACE));
    }

    @Test
    public void triggerSiteSearch_Failure_AlreadyInSiteSearchMode() {
        var session = createEmptySession();
        mMediator.beginInput(session);
        session.getAutocompleteInput()
                .setSiteSearchData(new SiteSearchData("existing", "Existing site search"));

        assertFalse(mMediator.triggerSiteSearch(SiteSearchActivationSource.SPACE));
    }

    @Test
    public void updateSuggestionsList_worksWithNullList() {
        final int maximumListHeight = SUGGESTION_MIN_HEIGHT * 7;

        mMediator.onSuggestionDropdownHeightChanged(maximumListHeight);
        mMediator.onSuggestionsReceived(
                AutocompleteResult.fromCache(null, null), /* isFinal= */ true);

        assertEquals(0, mSuggestionModels.size());
        assertFalse(mListModel.get(SuggestionListProperties.OMNIBOX_SESSION_ACTIVE));
    }

    @Test
    public void updateSuggestionsList_worksWithEmptyList() {
        final int maximumListHeight = SUGGESTION_MIN_HEIGHT * 7;

        mMediator.onSuggestionDropdownHeightChanged(maximumListHeight);
        mMediator.onSuggestionsReceived(
                AutocompleteResult.fromCache(null, null), /* isFinal= */ true);

        assertEquals(0, mSuggestionModels.size());
        assertFalse(mListModel.get(SuggestionListProperties.OMNIBOX_SESSION_ACTIVE));
    }

    @Test
    public void updateSuggestionsList_scrolEventsWithConcealedItemsTogglesKeyboardVisibility() {
        mMediator.beginInput(createEmptySession());

        final int heightWithOneConcealedItem =
                (mSuggestionsList.size() - 2) * SUGGESTION_MIN_HEIGHT;

        mMediator.onSuggestionDropdownHeightChanged(heightWithOneConcealedItem);
        mMediator.onSuggestionsReceived(
                AutocompleteResult.fromCache(mSuggestionsList, null), /* isFinal= */ true);

        // With fully concealed elements, scroll should trigger keyboard hide.
        clearInvocations(mAutocompleteDelegate);
        mMediator.onSuggestionDropdownScroll();
        verify(mAutocompleteDelegate).setKeyboardVisibility(false);
        verify(mAutocompleteDelegate, never()).setKeyboardVisibility(true);

        // Pretend that the user scrolled back to top with an overscroll.
        // This should bring back the soft keyboard.
        clearInvocations(mAutocompleteDelegate);
        mMediator.onSuggestionDropdownOverscrolledToTop();
        verify(mAutocompleteDelegate).setKeyboardVisibility(true);
        verify(mAutocompleteDelegate, never()).setKeyboardVisibility(false);
    }

    @Test
    public void updateSuggestionsList_updateHeightWhenHardwareKeyboardIsConnected() {
        // Simulates behavior of physical keyboard being attached to the device.
        // In this scenario, requesting keyboard to come up will not result with an actual
        // keyboard showing on the screen. As a result, the updated height should be used
        // when estimating presence of fully concealed items on the suggestions list.
        //
        // Attaching and detaching physical keyboard will affect the space on the screen, but since
        // the list of suggestions does not change, we are keeping them in exactly the same order
        // (and keep the grouping prior to the change).
        // The grouping is only affected, when the new list is provided (as a result of user's
        // input).
        final int heightOfOAllSuggestions = mSuggestionsList.size() * SUGGESTION_MIN_HEIGHT;
        final int heightWithOneConcealedItem =
                (mSuggestionsList.size() - 1) * SUGGESTION_MIN_HEIGHT;

        // This will request keyboard to show up upon receiving next suggestions list.
        when(mAutocompleteDelegate.isKeyboardActive()).thenReturn(true);
        // Report the height of the suggestions list, indicating that the keyboard is not visible.
        // In both cases, the updated suggestions list height should be used to estimate presence of
        // fully concealed items on the suggestions list.
        mMediator.onSuggestionDropdownHeightChanged(heightOfOAllSuggestions);
        mMediator.onSuggestionsReceived(
                AutocompleteResult.fromCache(mSuggestionsList, null), /* isFinal= */ true);

        // Build separate list of suggestions so that these are accepted as a new set.
        // We want to follow the same restrictions as the original list (specifically: have a
        // resulting list of suggestions taller than the space in dropdown view), so make sure
        // the list sizes are same.
        List<AutocompleteMatch> newList =
                buildSampleSuggestionsList(mSuggestionsList.size(), "SuggestionB");
        mMediator.onSuggestionDropdownHeightChanged(heightWithOneConcealedItem);
        mMediator.onSuggestionsReceived(
                AutocompleteResult.fromCache(newList, null), /* isFinal= */ true);
    }

    @Test
    public void updateSuggestionsList_rejectsHeightUpdatesWhenKeyboardIsHidden() {
        // Simulates scenario where we receive dropdown height update after software keyboard is
        // explicitly hidden. In this scenario the updates should be rejected when estimating
        // presence of fully concealed items on the suggestions list.
        final int heightOfOAllSuggestions = mSuggestionsList.size() * SUGGESTION_MIN_HEIGHT;
        final int heightWithOneConcealedItem =
                (mSuggestionsList.size() - 1) * SUGGESTION_MIN_HEIGHT;

        // Report height change with keyboard visible
        mMediator.onSuggestionDropdownHeightChanged(heightWithOneConcealedItem);
        mMediator.onSuggestionsReceived(AutocompleteResult.fromCache(mSuggestionsList, null), true);

        // "Hide keyboard", report larger area and re-evaluate the results. We should see no
        // difference, as the logic should only evaluate presence of items concealed when keyboard
        // is active.
        when(mAutocompleteDelegate.isKeyboardActive()).thenReturn(false);
        mMediator.onSuggestionDropdownHeightChanged(heightOfOAllSuggestions);
        mMediator.onSuggestionsReceived(AutocompleteResult.fromCache(mSuggestionsList, null), true);
    }

    @Test
    public void setSessionState_mobileMode_emptyOmnibox() {
        // In Mobile mode, if LocationBar clears the Page URL on focus, Autocomplete requests
        // Zero-Prefix suggestions.
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ false);

        GURL url = new GURL("https://www.google.com");
        String title = "title";
        @PageClassification int pageClassification = PageClassification.BLANK;

        mMediator.beginInput(createSession(url, title, pageClassification));
        RobolectricUtil.runAllBackgroundAndUi();
        verifyAutocompleteStartZeroSuggest("", url, pageClassification, title);
    }

    @Test
    public void setSessionState_mobileMode_populatedOmnibox() {
        // In Mobile mode, if LocationBar does not clear the Page URL on focus, Autocomplete
        // requests Prefixed suggestions.
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ false);

        GURL url = new GURL("https://www.google.com");
        String title = "title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, title, pageClassification);
        session.getAutocompleteInput().setUserText("test");

        mMediator.beginInput(session);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verifyAutocompleteStart(url, pageClassification, "test", 0, true);
    }

    @Test
    public void testIsDesktopPlatform() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        assertTrue(OmniboxCapabilities.isDesktopPlatform());

        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        assertFalse(OmniboxCapabilities.isDesktopPlatform());

        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ null);
        // Verify it doesn't crash and returns the default value.
        OmniboxCapabilities.isDesktopPlatform();
    }

    public void verifyAutocompleteStart(
            GURL url,
            @PageClassification int pageClass,
            String userText,
            int cursorPos,
            boolean preventAutocomplete) {
        var captor = ArgumentCaptor.forClass(AutocompleteInput.class);
        verify(mAutocompleteController)
                .start(any(), captor.capture(), eq(cursorPos), eq(preventAutocomplete));
        verify(mAutocompleteController).start(any(), any(), anyInt(), anyBoolean());

        AutocompleteInput input = captor.getValue();
        assertEquals(pageClass, input.getPageClassification());
        assertEquals(userText, input.getUserText());
        assertEquals(url.getSpec(), input.getPageUrl().getSpec());

        clearInvocations(mAutocompleteController);
    }

    public void verifyAutocompleteStartZeroSuggest(
            String userText, GURL url, @PageClassification int pageClass, String pageTitle) {
        var captor = ArgumentCaptor.forClass(AutocompleteInput.class);
        verify(mAutocompleteController).startZeroSuggest(any(), captor.capture());
        verify(mAutocompleteController).startZeroSuggest(any(), any());

        AutocompleteInput input = captor.getValue();
        assertEquals(pageClass, input.getPageClassification());
        assertEquals(userText, input.getUserText());
        assertEquals(url.getSpec(), input.getPageUrl().getSpec());
        assertEquals(pageTitle, input.getPageTitle());

        clearInvocations(mAutocompleteController);
    }

    @Test
    public void setSessionState_desktopMode() {
        // In Desktop mode, Omnibox always retains the Page URL on focus.
        // Autocomplete should continue to request the Zero-Prefix suggestions.
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ true);

        GURL url = new GURL("https://www.google.com");
        String title = "title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, title, pageClassification);
        session.getAutocompleteInput().setUserText("Text").setInitialUserText("Text");

        mMediator.beginInput(session);
        RobolectricUtil.runAllBackgroundAndUi();
        // Strictly expect the call to `startZeroSuggest()` here, as Desktop mode retains the
        // Omnibox content on focus.
        verifyAutocompleteStartZeroSuggest("Text", url, pageClassification, title);
    }

    @Test
    public void onTextChanged_emptyTextTriggersZeroSuggest() {
        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        mMediator.beginInput(createSession(url, title, pageClassification));

        RobolectricUtil.runAllBackgroundAndUi();
        verifyAutocompleteStartZeroSuggest("", url, pageClassification, title);
    }

    @Test
    public void onInputChanged_initialTextTriggersZeroSuggest() {
        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, title, pageClassification);
        session.getAutocompleteInput()
                .setUserText("initial text")
                .setInitialUserText("initial text");
        mMediator.beginInput(session);

        RobolectricUtil.runAllBackgroundAndUi();
        verifyAutocompleteStartZeroSuggest("initial text", url, pageClassification, title);
    }

    @Test
    public void onTextChanged_noZeroSuggestInKeywordMode() {
        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, title, pageClassification);
        SiteSearchData data = new SiteSearchData("keyword", "Full Name");
        session.getAutocompleteInput().setSiteSearchData(data);

        mMediator.beginInput(session);

        RobolectricUtil.runAllBackgroundAndUi();
        verify(mAutocompleteController, never())
                .startZeroSuggest(any(), mAutocompleteInputCaptor.capture());
        clearInvocations(mAutocompleteController);
    }

    @Test
    public void onInputChanged_userTextDiffersFromInitialText_triggersPrefixedSuggest() {
        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, title, pageClassification);
        session.getAutocompleteInput().setUserText("user text").setInitialUserText("initial text");

        when(mTextStateProvider.getSelectionStart()).thenReturn(9);
        when(mTextStateProvider.getSelectionEnd()).thenReturn(9);
        when(mTextStateProvider.shouldAutocomplete()).thenReturn(false);

        mMediator.beginInput(session);

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verifyAutocompleteStart(url, pageClassification, "user text", 9, true);
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_POST_FRAME_AUTOCOMPLETE_START)
    public void onTextChanged_nonEmptyTextTriggersSuggestions() {
        GURL url = JUnitTestGURLs.BLUE_1;
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, url.getSpec(), pageClassification);
        mMediator.beginInput(session);

        when(mTextStateProvider.shouldAutocomplete()).thenReturn(true);
        when(mTextStateProvider.getSelectionStart()).thenReturn(4);
        when(mTextStateProvider.getSelectionEnd()).thenReturn(4);

        session.getAutocompleteInput().setUserText("test");
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verifyAutocompleteStart(url, pageClassification, "test", 4, false);
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_POST_FRAME_AUTOCOMPLETE_START)
    public void onTextChanged_cancelsPendingRequests() {
        GURL url = JUnitTestGURLs.BLUE_1;
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, url.getSpec(), pageClassification);
        mMediator.beginInput(session);

        when(mTextStateProvider.shouldAutocomplete()).thenReturn(true);
        when(mTextStateProvider.getSelectionStart()).thenReturn(4);
        when(mTextStateProvider.getSelectionEnd()).thenReturn(4);

        session.getAutocompleteInput().setUserText("test");
        session.getAutocompleteInput().setUserText("nottest");
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verifyAutocompleteStart(url, pageClassification, "nottest", 4, false);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_POST_FRAME_AUTOCOMPLETE_START)
    public void onTextChanged_postFrameStart_triggersSuggestionsAfterNextFrame() {
        GURL url = JUnitTestGURLs.BLUE_1;
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, url.getSpec(), pageClassification);
        mMediator.beginInput(session);

        when(mTextStateProvider.shouldAutocomplete()).thenReturn(true);
        when(mTextStateProvider.getSelectionStart()).thenReturn(4);
        when(mTextStateProvider.getSelectionEnd()).thenReturn(4);

        session.getAutocompleteInput().setUserText("test");
        // The request is deferred until the next frame has been produced; nothing should have
        // been started synchronously.
        verify(mAutocompleteController, never()).start(any(), any(), anyInt(), anyBoolean());

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verifyAutocompleteStart(url, pageClassification, "test", 4, false);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_POST_FRAME_AUTOCOMPLETE_START)
    public void onTextChanged_postFrameStart_coalescesEditsWithinFrame() {
        GURL url = JUnitTestGURLs.BLUE_1;
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, url.getSpec(), pageClassification);
        mMediator.beginInput(session);

        when(mTextStateProvider.shouldAutocomplete()).thenReturn(true);
        when(mTextStateProvider.getSelectionStart()).thenReturn(4);
        when(mTextStateProvider.getSelectionEnd()).thenReturn(4);

        session.getAutocompleteInput().setUserText("test");
        session.getAutocompleteInput().setUserText("nottest");
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        // Only the most recent edit should result in an autocomplete request.
        verifyAutocompleteStart(url, pageClassification, "nottest", 4, false);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_POST_FRAME_AUTOCOMPLETE_START)
    public void onTextChanged_postFrameStart_endInputCancelsPendingRequest() {
        GURL url = JUnitTestGURLs.BLUE_1;
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, url.getSpec(), pageClassification);
        mMediator.beginInput(session);

        when(mTextStateProvider.shouldAutocomplete()).thenReturn(true);
        when(mTextStateProvider.getSelectionStart()).thenReturn(4);
        when(mTextStateProvider.getSelectionEnd()).thenReturn(4);

        session.getAutocompleteInput().setUserText("test");
        mMediator.endInput();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verify(mAutocompleteController, never()).start(any(), any(), anyInt(), anyBoolean());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_POST_FRAME_AUTOCOMPLETE_START)
    public void onTextChanged_postFrameStart_reentrantEditSchedulesFollowUpRequest() {
        GURL url = JUnitTestGURLs.BLUE_1;
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, url.getSpec(), pageClassification);
        mMediator.beginInput(session);

        when(mTextStateProvider.shouldAutocomplete()).thenReturn(true);
        when(mTextStateProvider.getSelectionStart()).thenReturn(4);
        when(mTextStateProvider.getSelectionEnd()).thenReturn(4);

        // Simulate a text change arriving synchronously from within the autocomplete start, i.e.
        // a new request being scheduled re-entrantly while the previous one is executing. Not
        // currently reachable in production (the only caller is a user text change), but the
        // scheduling contract should hold regardless of what the action does.
        // The mediator passes the same mutable AutocompleteInput to every start() call, so record
        // the text each call saw instead of capturing the shared argument.
        List<String> startedUserTexts = new ArrayList<>();
        doAnswer(
                        inv -> {
                            String userText = session.getAutocompleteInput().getUserText();
                            startedUserTexts.add(userText);
                            if ("test".equals(userText)) {
                                session.getAutocompleteInput().setUserText("nottest");
                            }
                            return null;
                        })
                .when(mAutocompleteController)
                .start(any(), any(), anyInt(), anyBoolean());

        session.getAutocompleteInput().setUserText("test");
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        assertEquals(List.of("test", "nottest"), startedUserTexts);
    }

    @Test
    public void setSessionState_preventsTypedSuggestRequestOnDeactivation() {
        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, title, pageClassification);
        session.getAutocompleteInput().setUserText("text");

        // Simulate URL being focus changes.
        mMediator.beginInput(session);
        mMediator.endInput();
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mAutocompleteController, never()).startZeroSuggest(any(), any());

        // Simulate native being inititalized. Make sure no suggest requests are sent.
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mAutocompleteController, never()).start(any(), any(), anyInt(), anyBoolean());
    }

    @Test
    public void onSuggestionsReceived_triggersPrewarm() {
        mMediator.beginInput(createEmptySession());

        when(mPreloadingFeatureMap.shouldPrewarmOnAutocomplete()).thenReturn(true);
        when(mLocationBarDataProvider.getTab()).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents);

        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ false);
        verify(mAutocompleteController).startPrewarm(eq(mWebContents));
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void onSuggestionsReceived_sendsOnSuggestionsChanged() {
        FuseboxSessionState session = createEmptySession();
        mMediator.beginInput(session);
        mMediator.onSuggestionsReceived(AutocompleteResult.fromCache(mSuggestionsList, null), true);
        assertEquals("inline_autocomplete", session.getAutocompleteInput().getPreviewText());
        verify(mAutocompleteDelegate).onSuggestionsChanged(any(), anyBoolean());

        // Ensure duplicate requests are not suppressed, to preserve the
        // relationship between Native and Java AutocompleteResult objects.
        AutocompleteMatch defaultMatch =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setDisplayText("Suggestion1")
                        .setInlineAutocompletion("inline_autocomplete2")
                        .setAllowedToBeDefaultMatch(/* allowedToBeDefaultMatch= */ true)
                        .build();
        mSuggestionsList.remove(0);
        mSuggestionsList.add(0, defaultMatch);
        mMediator.onSuggestionsReceived(AutocompleteResult.fromCache(mSuggestionsList, null), true);
        assertEquals("inline_autocomplete2", session.getAutocompleteInput().getPreviewText());
        verify(mAutocompleteDelegate).onSuggestionsChanged(defaultMatch, true);

        // Clear the suggestions list so that we do not detect "unchanged suggestions" in the next
        // step. When suggestions are unchanged, we won't rebuild the list, and the events below
        // will not trigger.
        mMediator.onSuggestionsReceived(AutocompleteResult.fromCache(null, null), true);
        assertFalse(session.getAutocompleteInput().hasPreviewText());
        verify(mAutocompleteDelegate).onSuggestionsChanged(null, false);
        clearInvocations(mAutocompleteDelegate);

        defaultMatch =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED)
                        .setDisplayText("Suggestion1")
                        .setInlineAutocompletion("inline_autocomplete2")
                        .setAllowedToBeDefaultMatch(/* allowedToBeDefaultMatch= */ true)
                        .build();
        mSuggestionsList.clear();
        mSuggestionsList.add(0, defaultMatch);
        var autocompleteInput = session.getAutocompleteInput();
        autocompleteInput.setPageClassification(PageClassification.OTHER);
        autocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);
        mMediator.onSuggestionsReceived(AutocompleteResult.fromCache(mSuggestionsList, null), true);
        assertEquals("inline_autocomplete2", session.getAutocompleteInput().getPreviewText());
        verify(mAutocompleteDelegate).onSuggestionsChanged(defaultMatch, false);
    }

    @Test
    public void onSuggestionsReceived_wrappedTextWithoutPreview_suppressesSuggestionsOnDesktop() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ true);
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);
        mUrlTextWrappingSupplier.set(true);
        AutocompleteMatch match = createSearchSuggestMatch();
        AutocompleteResult autocompleteResult = createAutocompleteResult(match);

        mMediator.onSuggestionsReceived(autocompleteResult, /* isFinal= */ true);

        assertFalse(session.getAutocompleteInput().hasPreviewText());
        assertTrue(mSuggestionModels.isEmpty());
        verify(mMockProcessor, never()).createModel();
        verify(mAutocompleteDelegate).onSuggestionsChanged(match, /* hasSuggestions= */ true);
    }

    @Test
    public void onSuggestionsReceived_wrappedTextWithoutPreview_showsSuggestionsOnNonDesktop() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ false);
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);
        mUrlTextWrappingSupplier.set(true);
        AutocompleteMatch match = createSearchSuggestMatch();
        AutocompleteResult autocompleteResult = createAutocompleteResult(match);

        mMediator.onSuggestionsReceived(autocompleteResult, /* isFinal= */ true);

        assertFalse(session.getAutocompleteInput().hasPreviewText());
        assertFalse(mSuggestionModels.isEmpty());
        verify(mMockProcessor, atLeastOnce()).createModel();
        verify(mAutocompleteDelegate).onSuggestionsChanged(match, /* hasSuggestions= */ true);
    }

    @Test
    public void onSuggestionsReceived_wrappedTextWithPreview_showsSuggestions() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ true);
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);
        mUrlTextWrappingSupplier.set(true);

        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);

        assertTrue(session.getAutocompleteInput().hasPreviewText());
        assertFalse(mSuggestionModels.isEmpty());
        verify(mMockProcessor, atLeastOnce()).createModel();
        verify(mAutocompleteDelegate)
                .onSuggestionsChanged(mSuggestionsList.get(0), /* hasSuggestions= */ true);
    }

    @Test
    public void
            urlTextWrappingChanged_withMatchingPreviewAndUserText_suppressesSuggestionsOnDesktop() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ true);
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);

        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        session.getAutocompleteInput().setPreviewText(SAMPLE_QUERY);
        assertFalse(mSuggestionModels.isEmpty());

        clearInvocations(mMockProcessor, mAutocompleteDelegate);
        mUrlTextWrappingSupplier.set(true);

        assertTrue(mSuggestionModels.isEmpty());
        verify(mMockProcessor, never()).createModel();
        verify(mAutocompleteDelegate, never()).onSuggestionsChanged(any(), anyBoolean());
    }

    @Test
    public void urlTextWrappingChanged_withoutPreview_togglesSuggestionsOnDesktop() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ true);
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);
        AutocompleteMatch match = createSearchSuggestMatch();
        AutocompleteResult autocompleteResult = createAutocompleteResult(match);

        mMediator.onSuggestionsReceived(autocompleteResult, /* isFinal= */ true);
        assertFalse(session.getAutocompleteInput().hasPreviewText());
        assertFalse(mSuggestionModels.isEmpty());
        verify(mAutocompleteDelegate).onSuggestionsChanged(match, /* hasSuggestions= */ true);

        // Wrapping the text dynamically suppresses suggestions UI.
        clearInvocations(mMockProcessor, mAutocompleteDelegate);
        mUrlTextWrappingSupplier.set(true);
        assertTrue(mSuggestionModels.isEmpty());
        verify(mMockProcessor, never()).createModel();
        verify(mAutocompleteDelegate, never()).onSuggestionsChanged(any(), anyBoolean());

        // Unwrapping the text dynamically restores suggestions.
        clearInvocations(mMockProcessor, mAutocompleteDelegate);
        mUrlTextWrappingSupplier.set(false);
        assertFalse(mSuggestionModels.isEmpty());
        verify(mMockProcessor, atLeastOnce()).createModel();
        verify(mAutocompleteDelegate, never()).onSuggestionsChanged(any(), anyBoolean());
    }

    @Test
    public void urlTextWrappingChanged_withoutPreview_nonDesktop_keepsSuggestions() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ false);
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);
        AutocompleteMatch match = createSearchSuggestMatch();
        AutocompleteResult autocompleteResult = createAutocompleteResult(match);

        mMediator.onSuggestionsReceived(autocompleteResult, /* isFinal= */ true);
        assertFalse(session.getAutocompleteInput().hasPreviewText());
        assertFalse(mSuggestionModels.isEmpty());

        clearInvocations(mMockProcessor, mAutocompleteDelegate);
        mUrlTextWrappingSupplier.set(true);
        assertFalse(mSuggestionModels.isEmpty());
        verify(mMockProcessor, atLeastOnce()).createModel();
        verify(mAutocompleteDelegate, never()).onSuggestionsChanged(any(), anyBoolean());
    }

    @Test
    public void urlTextWrappingChanged_withPreview_keepsSuggestions() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ true);
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);

        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        assertTrue(session.getAutocompleteInput().hasPreviewText());
        assertFalse(mSuggestionModels.isEmpty());

        clearInvocations(mMockProcessor, mAutocompleteDelegate);
        mUrlTextWrappingSupplier.set(true);
        assertFalse(mSuggestionModels.isEmpty());
        verify(mMockProcessor, atLeastOnce()).createModel();
        verify(mAutocompleteDelegate, never()).onSuggestionsChanged(any(), anyBoolean());
    }

    @Test
    public void urlTextWrappingChanged_afterFocusingSuggestion_keepsSuggestionsOnDesktop() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ true);
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);
        AutocompleteMatch match = createSearchSuggestMatch();
        AutocompleteResult autocompleteResult = createAutocompleteResult(match);

        mMediator.onSuggestionsReceived(autocompleteResult, /* isFinal= */ true);
        assertFalse(session.getAutocompleteInput().hasPreviewText());
        assertFalse(mSuggestionModels.isEmpty());

        mMediator.allowPendingItemSelection();
        mMediator.setOmniboxEditingText("long suggestion text that wraps");
        assertEquals(
                "long suggestion text that wraps", session.getAutocompleteInput().getPreviewText());

        clearInvocations(mMockProcessor, mAutocompleteDelegate);
        mUrlTextWrappingSupplier.set(true);
        assertFalse(mSuggestionModels.isEmpty());
        verify(mMockProcessor, atLeastOnce()).createModel();
        verify(mAutocompleteDelegate, never()).onSuggestionsChanged(any(), anyBoolean());
    }

    @Test
    public void onSuggestionsReceived_destroyedUrlTextWrappingSupplier_doesNotCrash() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ true);
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);
        mUrlTextWrappingSupplier.destroy();

        mMediator.onSuggestionsReceived(
                createAutocompleteResult(createSearchSuggestMatch()), /* isFinal= */ true);

        assertFalse(mSuggestionModels.isEmpty());
    }

    @Test
    public void onSuggestionsReceived_searchMatch_nullPreviewUrl() {
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);
        AutocompleteResult autocompleteResult =
                createAutocompleteResult(createSearchSuggestMatch());

        mMediator.onSuggestionsReceived(autocompleteResult, /* isFinal= */ true);

        assertNull(session.getAutocompleteInput().getPreviewMatchUrl());
    }

    @Test
    public void onSuggestionsReceived_urlMatch_setPreviewUrl() {
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);
        AutocompleteResult autocompleteResult =
                createAutocompleteResult(createExactUrlMatch(PAGE_URL));

        mMediator.onSuggestionsReceived(autocompleteResult, /* isFinal= */ true);

        assertEquals(PAGE_URL, session.getAutocompleteInput().getPreviewMatchUrl());
    }

    @Test
    public void onSuggestionsReceived_aiModeMatch_nullPreviewUrl() {
        FuseboxSessionState session = createSession(AutocompleteRequestType.AI_MODE, SAMPLE_QUERY);
        mMediator.beginInput(session);
        AutocompleteResult autocompleteResult =
                createAutocompleteResult(createExactUrlMatch(PAGE_URL));

        mMediator.onSuggestionsReceived(autocompleteResult, /* isFinal= */ true);

        assertNull(session.getAutocompleteInput().getPreviewMatchUrl());
    }

    @Test
    public void onSuggestionsReceived_withDefaultMatch_updatesPreviewUrl() {
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH);
        session.getAutocompleteInput().setUserText(SAMPLE_QUERY);
        session.getAutocompleteInput().setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mMediator.beginInput(session);
        AutocompleteResult autocompleteResult =
                createAutocompleteResult(createExactUrlMatch(JUnitTestGURLs.RED_1));

        mMediator.onSuggestionsReceived(autocompleteResult, /* isFinal= */ true);

        assertEquals(JUnitTestGURLs.RED_1, session.getAutocompleteInput().getPreviewMatchUrl());
    }

    @Test
    public void onSuggestionsReceived_noDefaultMatchAndNonEmptyUserText_doesNotChangePreviewUrl() {
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH);
        session.getAutocompleteInput().setUserText(SAMPLE_QUERY);
        session.getAutocompleteInput().setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mMediator.beginInput(session);
        AutocompleteResult autocompleteResult = createAutocompleteResult();

        mMediator.onSuggestionsReceived(autocompleteResult, /* isFinal= */ true);

        assertEquals(JUnitTestGURLs.BLUE_1, session.getAutocompleteInput().getPreviewMatchUrl());
    }

    @Test
    public void onSuggestionsReceived_noDefaultMatchAndEmptyUserText_clearsPreviewUrl() {
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH);
        session.getAutocompleteInput().setUserText("");
        session.getAutocompleteInput().setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mMediator.beginInput(session);
        AutocompleteResult autocompleteResult = createAutocompleteResult();

        mMediator.onSuggestionsReceived(autocompleteResult, /* isFinal= */ true);

        assertNull(session.getAutocompleteInput().getPreviewMatchUrl());
    }

    @Test
    public void onSuggestionClicked_starterPack_extractsHintFromTemplateUrlService() {
        mMediator.onNativeInitialized();
        var session = createEmptySession();
        mMediator.beginInput(session);

        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn("Chat with Gemini")
                .when(mTemplateUrlService)
                .getFullNameFromTemplateUrl("@gemini");

        AutocompleteMatch match =
                new AutocompleteMatchBuilder()
                        .setType(OmniboxSuggestionType.STARTER_PACK)
                        .setAssociatedKeyword("@gemini")
                        .setDescription("Search @gemini Chat with Gemini")
                        .setStarterPackId(StarterPackId.NONE)
                        .build();

        mMediator.onSuggestionClicked(match, 0, JUnitTestGURLs.BLUE_1, /* modifiers= */ 0);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        SiteSearchData siteSearchData = session.getAutocompleteInput().getSiteSearchData();
        assertNotNull(siteSearchData);
        assertEquals("@gemini", siteSearchData.keyword);
        assertEquals("Chat with Gemini", siteSearchData.fullName);
        verify(mAutocompleteDelegate, never()).loadUrl(any());
    }

    @Test
    public void onSuggestionFocused_starterPack_entersKeywordMode() {
        mMediator.onNativeInitialized();
        var session = createEmptySession();
        mMediator.beginInput(session);
        assertTrue("Session should be active", mMediator.isInInputSession());
        mMediator.allowPendingItemSelection();

        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn("Chat with Gemini")
                .when(mTemplateUrlService)
                .getFullNameFromTemplateUrl("@gemini");

        AutocompleteMatch match =
                new AutocompleteMatchBuilder()
                        .setType(OmniboxSuggestionType.STARTER_PACK)
                        .setAssociatedKeyword("@gemini")
                        .setFillIntoEdit("@gemini")
                        .setStarterPackId(StarterPackId.NONE)
                        .build();

        mMediator.onSuggestionFocused(match);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        SiteSearchData siteSearchData = session.getAutocompleteInput().getSiteSearchData();
        assertNotNull(siteSearchData);
        assertEquals("@gemini", siteSearchData.keyword);
        assertEquals("Chat with Gemini", siteSearchData.fullName);
        verify(mAutocompleteDelegate).setOmniboxEditingText("");
    }

    @Test
    public void onSuggestionFocused_nonStarterPack_doesNotEnterKeywordMode() {
        mMediator.onNativeInitialized();
        var session = createEmptySession();
        mMediator.beginInput(session);
        assertTrue("Session should be active", mMediator.isInInputSession());
        mMediator.allowPendingItemSelection();

        AutocompleteMatch match =
                new AutocompleteMatchBuilder()
                        .setType(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED)
                        .setFillIntoEdit("something")
                        .build();

        mMediator.onSuggestionFocused(match);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertTrue(session.getAutocompleteInput().getSiteSearchData() == null);
        verify(mAutocompleteDelegate).setOmniboxEditingText("something");
    }

    @Test
    public void onSuggestionFocused_nonStarterPack_clearsPreview() {
        mMediator.onNativeInitialized();
        var session = createEmptySession();
        mMediator.beginInput(session);
        assertTrue("Session should be active", mMediator.isInInputSession());

        session.getAutocompleteInput().setPreviewText("preview");
        session.getAutocompleteInput()
                .setSiteSearchData(
                        new SiteSearchData(
                                "kw",
                                "name",
                                false,
                                StarterPackId.NONE,
                                /* isStarterPackPreview= */ true));

        AutocompleteMatch match =
                new AutocompleteMatchBuilder()
                        .setType(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED)
                        .setFillIntoEdit("something")
                        .build();

        mMediator.allowPendingItemSelection();
        mMediator.onSuggestionFocused(match);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertTrue(session.getAutocompleteInput().getSiteSearchData() == null);
        verify(mAutocompleteDelegate).setOmniboxEditingText("something");
    }

    @Test
    public void onSuggestionFocused_whileTypingInKeywordMode_doesNotClearKeywordMode() {
        mMediator.onNativeInitialized();
        FuseboxSessionState session = createEmptySession();
        mMediator.beginInput(session);
        assertTrue("Session should be active", mMediator.isInInputSession());

        SiteSearchData siteSearchData =
                new SiteSearchData("bing.com", "Search Microsoft Bing", false, StarterPackId.NONE);
        session.getAutocompleteInput().setSiteSearchData(siteSearchData);

        session.getAutocompleteInput().setPreviewText("test");

        AutocompleteMatch match =
                new AutocompleteMatchBuilder()
                        .setType(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED)
                        .setFillIntoEdit("bing.com test")
                        .build();

        mMediator.onSuggestionFocused(match);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertEquals(siteSearchData, session.getAutocompleteInput().getSiteSearchData());
    }

    @Test
    public void onSuggestionFocused_arrowDownInKeywordMode_doesNotClearKeywordMode() {
        mMediator.onNativeInitialized();
        FuseboxSessionState session = createEmptySession();
        mMediator.beginInput(session);
        assertTrue("Session should be active", mMediator.isInInputSession());

        SiteSearchData siteSearchData =
                new SiteSearchData("bing.com", "Search Microsoft Bing", false, StarterPackId.NONE);
        session.getAutocompleteInput().setSiteSearchData(siteSearchData);
        session.getAutocompleteInput().setPreviewText("test");

        // Simulate user pressing Down Arrow to navigate items
        mMediator.allowPendingItemSelection();

        AutocompleteMatch match1 =
                new AutocompleteMatchBuilder()
                        .setType(OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED)
                        .setFillIntoEdit("t")
                        .build();

        mMediator.onSuggestionFocused(match1);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertEquals(siteSearchData, session.getAutocompleteInput().getSiteSearchData());
        verify(mAutocompleteDelegate).setOmniboxEditingText("t");
    }

    @Test
    public void onSuggestionFocused_inlineAutocomplete_doesNotClearPreviewOrUpdateText() {
        mMediator.onNativeInitialized();
        var session = createEmptySession();
        mMediator.beginInput(session);
        assertTrue("Session should be active", mMediator.isInInputSession());

        // Simulate typing and getting inline autocomplete (which sets preview text but not site
        // search data)
        mMediator.propagateOmniboxSessionStateChange(/* isActive= */ true); // Ensures ignore = true
        session.getAutocompleteInput().setPreviewText("w.example.com");
        // siteSearchData remains null

        AutocompleteMatch match =
                new AutocompleteMatchBuilder()
                        .setType(OmniboxSuggestionType.HISTORY_URL)
                        .setFillIntoEdit("https://www.example.com")
                        .build();

        mMediator.onSuggestionFocused(match);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertEquals("w.example.com", session.getAutocompleteInput().getPreviewText());
        verify(mAutocompleteDelegate, never()).setOmniboxEditingText(any());
    }

    @Test
    public void onSuggestionFocused_urlMatch_setsPreviewMatchUrl() {
        var session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);
        mMediator.allowPendingItemSelection();
        AutocompleteMatch match = createExactUrlMatch(JUnitTestGURLs.RED_1);

        mMediator.onSuggestionFocused(match);

        assertEquals(JUnitTestGURLs.RED_1, session.getAutocompleteInput().getPreviewMatchUrl());
    }

    @Test
    public void onSuggestionFocused_searchMatch_clearsPreviewMatchUrl() {
        var session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        session.getAutocompleteInput().setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mMediator.beginInput(session);
        mMediator.allowPendingItemSelection();
        AutocompleteMatch match = createSearchSuggestMatch();

        mMediator.onSuggestionFocused(match);

        assertNull(session.getAutocompleteInput().getPreviewMatchUrl());
    }

    @Test
    public void onSuggestionFocused_emptyFillIntoEdit_doesNotFallbackToDisplayText() {
        setUpSessionForPendingItemSelection();

        AutocompleteMatch match =
                new AutocompleteMatchBuilder()
                        .setDisplayText("View your AI Mode history")
                        .setFillIntoEdit("")
                        .build();

        mMediator.onSuggestionFocused(match);

        verify(mAutocompleteDelegate).setOmniboxEditingText("");
    }

    @Test
    public void onSelectionReset_restoresDefaultMatchPreviewWhenPendingSelectionAllowed() {
        var session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);

        AutocompleteMatch defaultSearchMatch = createSearchSuggestMatch();
        AutocompleteMatch urlMatch = createExactUrlMatch(JUnitTestGURLs.RED_1);
        mMediator.onSuggestionsReceived(
                AutocompleteResult.fromCache(List.of(defaultSearchMatch, urlMatch), null),
                /* isFinal= */ true);

        // Simulate focusing a URL suggestion, which sets previewMatchUrl.
        mMediator.allowPendingItemSelection();
        mMediator.onSuggestionFocused(urlMatch);
        assertEquals(JUnitTestGURLs.RED_1, session.getAutocompleteInput().getPreviewMatchUrl());

        // Simulate exiting the dropdown where view 0 was detached so onSelectionReset runs with
        // pending selection still allowed.
        clearInvocations(mAutocompleteDelegate);
        mMediator.allowPendingItemSelection();
        mMediator.onSelectionReset(0);

        assertNull(session.getAutocompleteInput().getPreviewMatchUrl());
        verify(mAutocompleteDelegate).setOmniboxEditingText(defaultSearchMatch.getFillIntoEdit());
    }

    @Test
    public void onSelectionReset_ignoresPendingSelectionWhenParkedAtSentinel() {
        var session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);

        mMediator.allowPendingItemSelection();
        mMediator.onSelectionReset(null);

        // Subsequent spurious focus notifications should be ignored.
        clearInvocations(mAutocompleteDelegate);
        mMediator.onSuggestionFocused(createExactUrlMatch(JUnitTestGURLs.RED_1));
        verify(mAutocompleteDelegate, never()).setOmniboxEditingText(any());
    }

    @Test
    public void onSelectionReset_noOpWhenPendingSelectionAlreadyIgnored() {
        var session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);
        AutocompleteMatch defaultSearchMatch = createSearchSuggestMatch();
        mMediator.onSuggestionsReceived(
                AutocompleteResult.fromCache(List.of(defaultSearchMatch), null),
                /* isFinal= */ true);

        // mIgnoreOmniboxItemSelection is already true (e.g. view 0 already fired callback).
        clearInvocations(mAutocompleteDelegate);
        mMediator.onSelectionReset(0);
        verify(mAutocompleteDelegate, never()).setOmniboxEditingText(any());
    }

    @Test
    public void onSelectionReset_fallsBackToFirstSuggestionWhenDefaultMatchIsNull() {
        var session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);

        AutocompleteMatch nonDefaultSearchMatch =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setIsSearch(true)
                        .setAllowedToBeDefaultMatch(false)
                        .setFillIntoEdit("fallback query")
                        .build();
        AutocompleteMatch urlMatch = createExactUrlMatch(JUnitTestGURLs.RED_1);
        mMediator.onSuggestionsReceived(
                AutocompleteResult.fromCache(List.of(nonDefaultSearchMatch, urlMatch), null),
                /* isFinal= */ true);

        mMediator.allowPendingItemSelection();
        mMediator.onSuggestionFocused(urlMatch);
        assertEquals(JUnitTestGURLs.RED_1, session.getAutocompleteInput().getPreviewMatchUrl());

        clearInvocations(mAutocompleteDelegate);
        mMediator.allowPendingItemSelection();
        mMediator.onSelectionReset(0);

        assertNull(session.getAutocompleteInput().getPreviewMatchUrl());
        verify(mAutocompleteDelegate).setOmniboxEditingText("fallback query");
    }

    @Test
    public void onSelectionReset_nullAutocompleteResult_isSafeNoOp() {
        var session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);
        mMediator.allowPendingItemSelection();

        clearInvocations(mAutocompleteDelegate);
        mMediator.onSelectionReset(0);

        verify(mAutocompleteDelegate, never()).setOmniboxEditingText(any());
    }

    @Test
    public void onSuggestionClicked_TabsStarterPack() {
        mMediator.onNativeInitialized();
        mMediator.beginInput(createEmptySession());
        mMediator
                .getAutocompleteInputForTesting()
                .setSiteSearchData(
                        new SiteSearchData(
                                TABS_STARTER_PACK_KEYWORD,
                                "Tabs",
                                /* enteredViaSpace= */ false,
                                StarterPackId.TABS));
        doReturn(true).when(mOmniboxActionDelegate).switchToTab(anyInt(), any());
        GURL url = new GURL("https://example.com");
        AutocompleteMatch match =
                new AutocompleteMatchBuilder()
                        .setHasTabMatch(/* hasTabMatch= */ true)
                        .setType(OmniboxSuggestionType.OPEN_TAB)
                        .setAndroidTabId(123)
                        .setActions(
                                List.of(
                                        new OmniboxActionInSuggest(
                                                /* nativeInstance= */ 0,
                                                "hint",
                                                "acc",
                                                /* actionType= */ 1002,
                                                "",
                                                /* tabId= */ 123,
                                                /* presentationMode= */ 1)))
                        .build();

        mMediator.onSuggestionClicked(match, 0, url, /* modifiers= */ 0);

        verify(mOmniboxActionDelegate).switchToTab(eq(123), eq(url));
        verify(mAutocompleteDelegate, never()).loadUrl(any());
    }

    @Test
    public void onSuggestionClicked_TabsStarterPack_NonOpenTabMatch() {
        mMediator.onNativeInitialized();
        mMediator.beginInput(createEmptySession());
        mMediator
                .getAutocompleteInputForTesting()
                .setSiteSearchData(
                        new SiteSearchData(
                                TABS_STARTER_PACK_KEYWORD,
                                "Tabs",
                                /* enteredViaSpace= */ false,
                                StarterPackId.TABS));
        doReturn(true).when(mOmniboxActionDelegate).switchToTab(anyInt(), any());
        GURL url = new GURL("https://example.com");
        AutocompleteMatch match =
                new AutocompleteMatchBuilder()
                        .setHasTabMatch(/* hasTabMatch= */ true)
                        .setType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setAndroidTabId(123)
                        .setActions(
                                List.of(
                                        new OmniboxActionInSuggest(
                                                /* nativeInstance= */ 0,
                                                "hint",
                                                "acc",
                                                /* actionType= */ 1002,
                                                "",
                                                /* tabId= */ 123,
                                                /* presentationMode= */ 1)))
                        .build();

        mMediator.onSuggestionClicked(match, 0, url, /* modifiers= */ 0);

        verify(mOmniboxActionDelegate).switchToTab(eq(123), eq(url));
        verify(mAutocompleteDelegate, never()).loadUrl(any());
    }

    @Test
    public void onSuggestionClicked_doesNotOpenInNewTab() {
        mMediator.beginInput(createEmptySession());
        GURL url = JUnitTestGURLs.BLUE_1;

        mMediator.onSuggestionClicked(mSuggestionsList.get(0), 0, url, /* modifiers= */ 0);
        // Verify that the URL is not loaded in a new tab.
        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(mOmniboxLoadUrlParamsCaptor.getValue().url, url.getSpec());
        assertFalse(mOmniboxLoadUrlParamsCaptor.getValue().openInNewTab);
        assertFalse(mOmniboxLoadUrlParamsCaptor.getValue().isRecentlyClosedTab);

        // Verify the callback.
        mOmniboxLoadUrlParamsCaptor
                .getValue()
                .callback
                .onLoadUrl(
                        null,
                        new LoadUrlResult(TabLoadStatus.DEFAULT_PAGE_LOAD, mNavigationHandle));
        verify(mAutocompleteController)
                .createNavigationObserver(mNavigationHandle, mSuggestionsList.get(0));
    }

    @Test
    public void onSuggestionClicked_openInNewTab() {
        mMediator.beginInput(createEmptySession());
        GURL url = JUnitTestGURLs.BLUE_1;

        // Alt+Click/Enter -> open in new tab.
        mMediator.onSuggestionClicked(mSuggestionsList.get(0), 0, url, KeyEvent.META_ALT_ON);
        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(mOmniboxLoadUrlParamsCaptor.getValue().url, url.getSpec());
        assertTrue(mOmniboxLoadUrlParamsCaptor.getValue().openInNewTab);
        assertFalse(mOmniboxLoadUrlParamsCaptor.getValue().openInNewWindow);
    }

    @Test
    public void onSuggestionClicked_openInNewWindow() {
        mMediator.beginInput(createEmptySession());
        GURL url = JUnitTestGURLs.BLUE_1;

        // Shift+Click/Enter -> open in new window.
        mMediator.onSuggestionClicked(mSuggestionsList.get(0), 0, url, KeyEvent.META_SHIFT_ON);
        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(mOmniboxLoadUrlParamsCaptor.getValue().url, url.getSpec());
        assertFalse(mOmniboxLoadUrlParamsCaptor.getValue().openInNewTab);
        assertTrue(mOmniboxLoadUrlParamsCaptor.getValue().openInNewWindow);
    }

    @Test
    public void onSuggestionClicked_openInBackgroundTab() {
        mMediator.beginInput(createEmptySession());
        GURL url = JUnitTestGURLs.BLUE_1;

        // Alt+Shift+Click/Enter -> open in new background tab.
        mMediator.onSuggestionClicked(
                mSuggestionsList.get(0), 0, url, KeyEvent.META_ALT_ON | KeyEvent.META_SHIFT_ON);
        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(mOmniboxLoadUrlParamsCaptor.getValue().url, url.getSpec());
        assertTrue(mOmniboxLoadUrlParamsCaptor.getValue().openInNewTab);
        assertFalse(mOmniboxLoadUrlParamsCaptor.getValue().openInNewWindow);
        assertTrue(mOmniboxLoadUrlParamsCaptor.getValue().openInBackground);
    }

    @Test
    public void onSuggestionClicked_recentlyClosedTab() {
        mMediator.beginInput(createEmptySession());
        GURL url = JUnitTestGURLs.BLUE_1;
        var match =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.RECENTLY_CLOSED_TAB)
                        .setUrl(url)
                        .build();

        mMediator.onSuggestionClicked(match, 0, url, /* modifiers= */ 0);
        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertTrue(mOmniboxLoadUrlParamsCaptor.getValue().isRecentlyClosedTab);
    }

    @Test
    public void onSuggestionClicked_typedHttpUrl_setsUrlTypedWithHttpScheme() {
        assertTrue(
                clickHttpMatchAfterTyping(
                                "HTTP://example.com", OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .urlTypedWithHttpScheme);
    }

    @Test
    public void onSuggestionClicked_typedSchemelessUrl_doesNotSetUrlTypedWithHttpScheme() {
        // "example.com" also gives an http:// URL_WHAT_YOU_TYPED match. HTTPS-Upgrades must still
        // apply to it, so the URL scheme alone must not set the bit.
        assertFalse(
                clickHttpMatchAfterTyping("example.com", OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .urlTypedWithHttpScheme);
    }

    @Test
    public void onSuggestionClicked_historyUrl_doesNotSetUrlTypedWithHttpScheme() {
        assertFalse(
                clickHttpMatchAfterTyping("http://example.com", OmniboxSuggestionType.HISTORY_URL)
                        .urlTypedWithHttpScheme);
    }

    @Test
    public void loadPastedText_httpUrl_setsUrlTypedWithHttpScheme() {
        // The pasted text is not in the AutocompleteInput, so it must be checked directly.
        mMediator.beginInput(createEmptySession());
        var match =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .setUrl(new GURL("http://example.com/"))
                        .build();
        doReturn(match).when(mAutocompleteController).classify(any());

        mMediator.loadPastedText(
                "http://example.com", TEST_EVENT_TIME, NavigationTarget.CURRENT_TAB);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertTrue(mOmniboxLoadUrlParamsCaptor.getValue().urlTypedWithHttpScheme);
    }

    @Test
    public void loadTypedOmniboxText_httpUrl_setsUrlTypedWithHttpScheme() {
        // On Enter, the URL bar text is checked. The AutocompleteInput text may lag behind it.
        mMediator.beginInput(createEmptySession());
        when(mTextStateProvider.getTextWithAutocomplete()).thenReturn("http://example.com");
        var match =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .setUrl(new GURL("http://example.com/"))
                        .build();
        doReturn(match).when(mAutocompleteController).classify(any());

        mMediator.loadTypedOmniboxText(TEST_EVENT_TIME, NavigationTarget.CURRENT_TAB);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertTrue(mOmniboxLoadUrlParamsCaptor.getValue().urlTypedWithHttpScheme);
    }

    @Test
    public void onSuggestionClicked_typedHttpTextWithHttpsUrl_doesNotSetUrlTypedWithHttpScheme() {
        var session = createEmptySession();
        session.getAutocompleteInput().setUserText("http://example.com");
        mMediator.beginInput(session);
        var url = new GURL("https://example.com/");
        var match =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .setUrl(url)
                        .build();

        mMediator.onSuggestionClicked(match, /* matchIndex= */ 0, url, /* modifiers= */ 0);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertFalse(mOmniboxLoadUrlParamsCaptor.getValue().urlTypedWithHttpScheme);
    }

    @Test
    public void onSuggestionClicked_ClipboardImageSuggestion() {
        mMediator.beginInput(createEmptySession());
        var url = new GURL("http://test");
        var match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.CLIPBOARD_IMAGE)
                        .build();

        // Verify that loadUrlWithPostData is called for the clipboard image suggestion.
        mMediator.onSuggestionClicked(match, 0, url, /* modifiers= */ 0);
        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(mOmniboxLoadUrlParamsCaptor.getValue().url, url.getSpec());

        // Verify the callback.
        mOmniboxLoadUrlParamsCaptor
                .getValue()
                .callback
                .onLoadUrl(
                        null,
                        new LoadUrlResult(TabLoadStatus.DEFAULT_PAGE_LOAD, mNavigationHandle));
        verify(mAutocompleteController).createNavigationObserver(mNavigationHandle, match);
    }

    @Test
    public void onSuggestionClicked_aimIsSentSuggestionText() {
        String suggestionText = "test suggestion";
        AutocompleteMatch match =
                new AutocompleteMatchBuilder().setDisplayText(suggestionText).build();
        var session = createSession(PAGE_URL, PAGE_TITLE, PageClassification.OTHER);
        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        mMediator.beginInput(session);

        mMediator.onSuggestionClicked(
                match, /* matchIndex= */ 0, JUnitTestGURLs.RED_1, /* modifiers= */ 0);

        verify(mComposeboxQueryControllerBridge).getAimUrlFromInputState(any(), any());
        verifyNoMoreInteractions(mAutocompleteDelegate);
    }

    @Test
    public void setLayoutDirection_beforeInitialization() {
        mMediator.beginInput(createEmptySession());
        mMediator.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
        mMediator.onSuggestionDropdownHeightChanged(Integer.MAX_VALUE);
        mMediator.onSuggestionsReceived(
                AutocompleteResult.fromCache(mSuggestionsList, null), /* isFinal= */ true);
        assertEquals(mSuggestionsList.size(), mSuggestionModels.size());
        for (int i = 0; i < mSuggestionModels.size(); i++) {
            assertEquals(
                    i + "th model does not have the expected layout direction.",
                    View.LAYOUT_DIRECTION_RTL,
                    mSuggestionModels
                            .get(i)
                            .model
                            .get(SuggestionCommonProperties.LAYOUT_DIRECTION));
        }
    }

    @Test
    public void setLayoutDirection_afterInitialization() {
        mMediator.beginInput(createEmptySession());
        mMediator.onSuggestionDropdownHeightChanged(Integer.MAX_VALUE);
        mMediator.onSuggestionsReceived(
                AutocompleteResult.fromCache(mSuggestionsList, null), /* isFinal= */ true);
        assertEquals(mSuggestionsList.size(), mSuggestionModels.size());

        mMediator.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
        for (int i = 0; i < mSuggestionModels.size(); i++) {
            assertEquals(
                    i + "th model does not have the expected layout direction.",
                    View.LAYOUT_DIRECTION_RTL,
                    mSuggestionModels
                            .get(i)
                            .model
                            .get(SuggestionCommonProperties.LAYOUT_DIRECTION));
        }

        mMediator.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);
        for (int i = 0; i < mSuggestionModels.size(); i++) {
            assertEquals(
                    i + "th model does not have the expected layout direction.",
                    View.LAYOUT_DIRECTION_LTR,
                    mSuggestionModels
                            .get(i)
                            .model
                            .get(SuggestionCommonProperties.LAYOUT_DIRECTION));
        }
    }

    @Test
    public void onSuggestionDropdownHeightChanged_noCallsUntilSessionStarted() {
        mMediator.onSuggestionDropdownHeightChanged(Integer.MAX_VALUE);
        verifyNoMoreInteractions(mAutocompleteController);
    }

    @Test
    public void onSuggestionDropdownHeightChanged_updatedHeightPassedToNative() {
        mMediator.beginInput(createEmptySession());

        var res = ContextUtils.getApplicationContext().getResources();
        int suggestionHeight = res.getDimensionPixelSize(R.dimen.omnibox_suggestion_content_height);
        float displayDensity = res.getDisplayMetrics().density;

        mMediator.onSuggestionDropdownHeightChanged(100);

        verify(mAutocompleteController)
                .onSuggestionDropdownHeightChanged((int) (100 * displayDensity), suggestionHeight);
    }

    @Test
    public void setSessionState_triggersZeroSuggest() {
        // This scenario is true for the LFF devices with precision pointer
        // device attached.
        // Here we don't clear the URL in the omnibox, but still require the
        // Autocomplete to issue the zero prefix suggest request.

        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ true);

        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, title, pageClassification);
        session.getAutocompleteInput().setUserText(url.getSpec()).setInitialUserText(url.getSpec());

        mMediator.beginInput(session);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verifyAutocompleteStartZeroSuggest(url.getSpec(), url, pageClassification, title);
    }

    @Test
    public void setSessionState_trackSessionState() {
        assertFalse(mMediator.isOmniboxSessionActiveForTesting());

        mMediator.beginInput(createEmptySession());
        assertTrue(mMediator.isOmniboxSessionActiveForTesting());

        mMediator.endInput();
        assertFalse(mMediator.isOmniboxSessionActiveForTesting());
    }

    /**
     * Verify the values recorded by SuggestionList.RequestToUiModel.* histograms.
     *
     * @param firstHistogramTotalCount total number of recorded values for the
     *     RequestToUiModel.First histogram
     * @param firstHistogramTime the value to expect to be recorded as RequestToUiModel.First, or
     *     null if this histogram should not be recorded
     * @param lastHistogramTotalCount total number of recorded values for the RequestToUiModel.Last
     *     histogram
     * @param lastHistogramTime the value to expect to be recorded as RequestToUiModel.Last, or null
     *     if this histogram should not be recorded
     */
    private void verifySuggestionRequestToUiModelHistograms(
            int firstHistogramTotalCount,
            @Nullable Integer firstHistogramTime,
            int lastHistogramTotalCount,
            @Nullable Integer lastHistogramTime) {
        assertEquals(
                firstHistogramTotalCount,
                RecordHistogram.getHistogramTotalCountForTesting(
                        OmniboxMetrics.HISTOGRAM_SUGGESTIONS_REQUEST_TO_UI_MODEL_FIRST));
        assertEquals(
                lastHistogramTotalCount,
                RecordHistogram.getHistogramTotalCountForTesting(
                        OmniboxMetrics.HISTOGRAM_SUGGESTIONS_REQUEST_TO_UI_MODEL_LAST));

        if (firstHistogramTime != null) {
            assertEquals(
                    1,
                    RecordHistogram.getHistogramValueCountForTesting(
                            OmniboxMetrics.HISTOGRAM_SUGGESTIONS_REQUEST_TO_UI_MODEL_FIRST,
                            firstHistogramTime));
        }

        if (lastHistogramTime != null) {
            assertEquals(
                    1,
                    RecordHistogram.getHistogramValueCountForTesting(
                            OmniboxMetrics.HISTOGRAM_SUGGESTIONS_REQUEST_TO_UI_MODEL_LAST,
                            lastHistogramTime));
        }
    }

    @Test
    public void requestToUiModelTime_recordedForZps() {
        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, title, pageClassification);
        mMediator.beginInput(session);

        verifyAutocompleteStartZeroSuggest("", url, pageClassification, title);
        verifySuggestionRequestToUiModelHistograms(0, null, 0, null);

        // Report first results. Observe first results histogram reported.
        ShadowPausedSystemClock.advanceBy(Duration.ofMillis(100));
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ false);
        verifySuggestionRequestToUiModelHistograms(1, 100, 0, null);

        // Report next results. Observe first results histogram not reported.
        ShadowPausedSystemClock.advanceBy(Duration.ofMillis(300));
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ false);
        verifySuggestionRequestToUiModelHistograms(1, 100, 0, null);

        // Report last results. Observe two histograms reported.
        ShadowPausedSystemClock.advanceBy(Duration.ofMillis(100));
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        verifySuggestionRequestToUiModelHistograms(1, 100, 1, 500);
    }

    @Test
    public void requestToUiModelTime_notRecordedWhenCanceled_LastResult() {
        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, title, pageClassification);
        mMediator.beginInput(session);

        verifyAutocompleteStartZeroSuggest("", url, pageClassification, title);
        verifySuggestionRequestToUiModelHistograms(0, null, 0, null);

        // Report first results. Observe first results histogram reported.
        ShadowPausedSystemClock.advanceBy(Duration.ofMillis(10));
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ false);
        verifySuggestionRequestToUiModelHistograms(1, 10, 0, null);

        // Cancel the interaction.
        mMediator.endInput();

        // Report last results. Observe no final report.
        verifySuggestionRequestToUiModelHistograms(1, 10, 0, null);
    }

    @Test
    public void requestToUiModelTime_notRecordedWhenCanceled_FirstResult() {
        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, title, pageClassification);

        mMediator.beginInput(session);

        verifyAutocompleteStartZeroSuggest("", url, pageClassification, title);
        verifySuggestionRequestToUiModelHistograms(0, null, 0, null);

        // Cancel the interaction.
        mMediator.endInput();

        // Report first results. Observe no report (no focus).
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ false);
        verifySuggestionRequestToUiModelHistograms(0, null, 0, null);

        // Report last results. Observe no final report (no focus).
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        verifySuggestionRequestToUiModelHistograms(0, null, 0, null);
    }

    @Test
    public void requestToUiModelTime_recordsBothHistogramsWhenFirstResponseIsFinal() {
        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, title, pageClassification);
        mMediator.beginInput(session);

        verifyAutocompleteStartZeroSuggest("", url, pageClassification, title);
        verifySuggestionRequestToUiModelHistograms(0, null, 0, null);

        // Report first result as final. Observe both metrics reported.
        ShadowPausedSystemClock.advanceBy(Duration.ofMillis(150));
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        verifySuggestionRequestToUiModelHistograms(1, 150, 1, 150);
    }

    @Test
    public void requestToUiModelTime_subsequentKeyStrokesReportTimeSinceLastKeystroke() {
        UnsyncedSuggestionsListAnimation.setAnimationsDisabledForTesting(
                /* disabledForTesting= */ true);

        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, title, pageClassification);

        mMediator.beginInput(session);
        verifyAutocompleteStartZeroSuggest("", url, pageClassification, title);
        verifySuggestionRequestToUiModelHistograms(0, null, 0, null);

        // Report first result as final. Observe both metrics reported.
        ShadowPausedSystemClock.advanceBy(Duration.ofMillis(150));
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ false);
        verifySuggestionRequestToUiModelHistograms(1, 150, 0, null);

        // No change on key press. No unexpected recordings.
        // Need to run looper here to flush the pending operation.
        session.getAutocompleteInput().setUserText("a");
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verifySuggestionRequestToUiModelHistograms(1, 150, 0, null);

        // No change on key press. No unexpected recordings.
        ShadowPausedSystemClock.advanceBy(Duration.ofMillis(100));
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        verifySuggestionRequestToUiModelHistograms(2, 100, 1, 100);
        UnsyncedSuggestionsListAnimation.setAnimationsDisabledForTesting(
                /* disabledForTesting= */ false);
    }

    @Test
    public void onImeActionKeyDown_prefetchStarted() {
        var histogramWatcher =
                expectImeActionKeyDownResult(ImeActionKeyDownResult.PREFETCH_STARTED);
        beginInputWithSuggestionsFor("query");
        when(mTextStateProvider.getTextWithAutocomplete()).thenReturn("query");
        // The controller starts a prefetch by default (see setUp()).

        mMediator.onImeActionKeyDown(TEST_EVENT_TIME);

        verify(mAutocompleteController)
                .onNavigationLikely(
                        null, mSuggestionsList.get(0), 0, NavigationPredictor.ENTER_KEY_DOWN);
        histogramWatcher.assertExpected();
    }

    @Test
    public void onImeActionKeyDown_staleSuggestions() {
        var histogramWatcher =
                expectImeActionKeyDownResult(ImeActionKeyDownResult.DROPPED_STALE_SUGGESTIONS);
        // The latest keystroke has not been processed by autocomplete yet.
        beginInputWithSuggestionsFor("quer");
        when(mTextStateProvider.getTextWithAutocomplete()).thenReturn("query");

        mMediator.onImeActionKeyDown(TEST_EVENT_TIME);

        verify(mAutocompleteController, never())
                .onNavigationLikely(any(), any(), anyInt(), anyInt());
        histogramWatcher.assertExpected();
    }

    @Test
    public void onImeActionKeyDown_zeroPrefix() {
        var histogramWatcher =
                expectImeActionKeyDownResult(ImeActionKeyDownResult.DROPPED_ZERO_PREFIX);
        beginInputWithSuggestionsFor("");

        mMediator.onImeActionKeyDown(TEST_EVENT_TIME);

        verify(mAutocompleteController, never())
                .onNavigationLikely(any(), any(), anyInt(), anyInt());
        histogramWatcher.assertExpected();
    }

    @Test
    public void onImeActionKeyDown_noInputSession() {
        var histogramWatcher =
                expectImeActionKeyDownResult(ImeActionKeyDownResult.DROPPED_NO_INPUT_SESSION);

        mMediator.onImeActionKeyDown(TEST_EVENT_TIME);

        verify(mAutocompleteController, never())
                .onNavigationLikely(any(), any(), anyInt(), anyInt());
        histogramWatcher.assertExpected();
    }

    @Test
    public void prefetchDefaultMatchOnEnterKeyDown_skippedAfterImeForwardOfSameMatch() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecordTimes(
                                OmniboxMetrics
                                        .HISTOGRAM_SEARCH_PREFETCH_SUGGESTION_TOUCH_DOWN_DELAY,
                                1)
                        .build();
        beginInputWithSuggestionsFor("query");
        when(mTextStateProvider.getTextWithAutocomplete()).thenReturn("query");
        mMediator.onImeActionKeyDown(TEST_EVENT_TIME);

        mMediator.prefetchDefaultMatch(TEST_EVENT_TIME, NavigationPredictor.ENTER_KEY_DOWN);

        verify(mAutocompleteController)
                .onNavigationLikely(any(), any(), anyInt(), eq(NavigationPredictor.ENTER_KEY_DOWN));
        histogramWatcher.assertExpected();
    }

    @Test
    public void prefetchDefaultMatchOnEnterKeyDown_forwardedWithoutImeSignal() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecordTimes(
                                OmniboxMetrics
                                        .HISTOGRAM_SEARCH_PREFETCH_SUGGESTION_TOUCH_DOWN_DELAY,
                                1)
                        .build();
        beginInputWithSuggestionsFor("query");

        mMediator.prefetchDefaultMatch(TEST_EVENT_TIME, NavigationPredictor.ENTER_KEY_DOWN);

        verify(mAutocompleteController)
                .onNavigationLikely(
                        null, mSuggestionsList.get(0), 0, NavigationPredictor.ENTER_KEY_DOWN);
        histogramWatcher.assertExpected();
    }

    @Test
    public void prefetchDefaultMatchOnEnterKeyDown_forwardedAfterBeginInputWithoutEndInput() {
        beginInputWithSuggestionsFor("query");
        when(mTextStateProvider.getTextWithAutocomplete()).thenReturn("query");
        mMediator.onImeActionKeyDown(TEST_EVENT_TIME);

        // Jumping to another tab with an active omnibox calls beginInput() without endInput().
        beginInputWithSuggestionsFor("query");
        mMediator.prefetchDefaultMatch(TEST_EVENT_TIME, NavigationPredictor.ENTER_KEY_DOWN);

        verify(mAutocompleteController, times(2))
                .onNavigationLikely(any(), any(), anyInt(), eq(NavigationPredictor.ENTER_KEY_DOWN));
    }

    @Test
    public void onSuggestionTouchDown_noInputSession() {
        mMediator.onSuggestionTouchDown(
                mSuggestionsList.get(0), /* matchIndex= */ 0, /* eventTime= */ 0);

        verify(mAutocompleteController, never())
                .onNavigationLikely(any(), any(), anyInt(), anyInt());
    }

    @Test
    public void prefetchDefaultMatchOnEnterKeyDown_noSuggestions() {
        mMediator.beginInput(createEmptySession());

        mMediator.prefetchDefaultMatch(TEST_EVENT_TIME, NavigationPredictor.ENTER_KEY_DOWN);

        verify(mAutocompleteController, never())
                .onNavigationLikely(any(), any(), anyInt(), anyInt());
    }

    @Test
    public void prefetchDefaultMatchOnEnterKeyDown_nonConventionalRequestSkipped() {
        FuseboxSessionState session = beginInputWithSuggestionsFor("a red fox");
        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.IMAGE_GENERATION);

        mMediator.prefetchDefaultMatch(TEST_EVENT_TIME, NavigationPredictor.ENTER_KEY_DOWN);

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        mMediator.prefetchDefaultMatch(TEST_EVENT_TIME, NavigationPredictor.ENTER_KEY_DOWN);

        verify(mAutocompleteController, never())
                .onNavigationLikely(any(), any(), anyInt(), anyInt());
    }

    @Test
    public void onSuggestionTouchDown_nonConventionalRequestSkipped() {
        FuseboxSessionState session = beginInputWithSuggestionsFor("a red fox");
        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.IMAGE_GENERATION);

        mMediator.onSuggestionTouchDown(
                mSuggestionsList.get(0), /* matchIndex= */ 0, TEST_EVENT_TIME);

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        mMediator.onSuggestionTouchDown(
                mSuggestionsList.get(0), /* matchIndex= */ 0, TEST_EVENT_TIME);

        verify(mAutocompleteController, never())
                .onNavigationLikely(any(), any(), anyInt(), anyInt());
    }

    @Test
    public void onImeActionKeyDown_nonConventionalRequestSkipped() {
        HistogramWatcher histogramWatcher =
                expectImeActionKeyDownResult(
                        ImeActionKeyDownResult.DROPPED_NON_CONVENTIONAL_REQUEST);
        FuseboxSessionState session = beginInputWithSuggestionsFor("a red fox");
        when(mTextStateProvider.getTextWithAutocomplete()).thenReturn("a red fox");
        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);

        mMediator.onImeActionKeyDown(TEST_EVENT_TIME);

        verify(mAutocompleteController, never())
                .onNavigationLikely(any(), any(), anyInt(), anyInt());
        histogramWatcher.assertExpected();
    }

    @Test
    public void onImeActionKeyDown_leadTimeRecordedOnceOnActivation() {
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_LEAD_TIME, 80);
        beginInputWithSuggestionsFor("query");
        when(mTextStateProvider.getTextWithAutocomplete()).thenReturn("query");
        // Only the last touch-down before the activation counts.
        mMediator.onImeActionKeyDown(/* downTimeMs= */ 900L);
        mMediator.onImeActionKeyDown(/* downTimeMs= */ 1000L);

        mMediator.loadTypedOmniboxText(/* eventTime= */ 1080L, NavigationTarget.CURRENT_TAB);
        mMediator.loadTypedOmniboxText(/* eventTime= */ 1200L, NavigationTarget.CURRENT_TAB);

        histogramWatcher.assertExpected();
    }

    @Test
    public void touchDownForPrefetch_PrefetchHit() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                OmniboxMetrics.HISTOGRAM_SEARCH_PREFETCH_TOUCH_DOWN_PREFETCH_RESULT,
                                PrefetchResult.HIT)
                        .expectIntRecord(
                                OmniboxMetrics
                                        .HISTOGRAM_SEARCH_PREFETCH_NUM_PREFETCHES_STARTED_IN_OMNIBOX_SESSION,
                                1)
                        .build();
        setSuggestionNativeObjectRef();
        // Simulate omnibox session start, and offer suggestions.
        mMediator.beginInput(createEmptySession());
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);

        // Simulate a suggestion being touched down.
        mMediator.onSuggestionTouchDown(
                mSuggestionsList.get(0), /* matchIndex= */ 0, /* eventTime= */ 0);

        // Ensure that no extra signals are sent to native.
        verify(mAutocompleteController)
                .onNavigationLikely(
                        null, mSuggestionsList.get(0), 0, NavigationPredictor.TOUCH_DOWN);

        // Simulate a navigation to the suggestion that was prefetched. This causes metrics about
        // prefetch to be recorded.
        mMediator.onSuggestionClicked(
                mSuggestionsList.get(0),
                /* matchIndex= */ 0,
                JUnitTestGURLs.URL_1,
                /* modifiers= */ 0);

        // Ends the omnibox session to reset state of touch down prefetch, and record metrics.
        mMediator.endInput();

        histogramWatcher.assertExpected();
    }

    @Test
    public void onTopResumedActivityChanged_nonZeroSuggest() {
        GURL url = JUnitTestGURLs.BLUE_1;
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, url.getSpec(), pageClassification);
        mMediator.beginInput(session);

        when(mTextStateProvider.shouldAutocomplete()).thenReturn(true);
        when(mTextStateProvider.getSelectionStart()).thenReturn(4);
        when(mTextStateProvider.getSelectionEnd()).thenReturn(4);

        session.getAutocompleteInput().setUserText("test");
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verifyAutocompleteStart(url, pageClassification, "test", 4, false);

        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ false);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verify(mAutocompleteController, never()).start(any(), any(), anyInt(), anyBoolean());

        session.getAutocompleteInput().setUserText("test");

        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ true);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verifyAutocompleteStart(url, pageClassification, "test", 4, false);
    }

    @Test
    public void onTopResumedActivityChanged_zeroSuggest() {
        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(url, title, pageClassification);
        mMediator.beginInput(session);

        verifyAutocompleteStartZeroSuggest("", url, pageClassification, title);

        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ false);
        verify(mAutocompleteController, never()).startZeroSuggest(any(), any());

        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ true);
        verifyAutocompleteStartZeroSuggest("", url, pageClassification, title);
    }

    @Test
    public void updateVisualsForState_informsVisualStateObserver() {
        mResourceProvider.setBrandedColorScheme(BrandedColorScheme.LIGHT_BRANDED_THEME);
        mMediator.updateVisualsForState(BrandedColorScheme.LIGHT_BRANDED_THEME);
        verify(mVisualStateObserver)
                .onOmniboxSuggestionsBackgroundColorChanged(
                        eq(mResourceProvider.getSuggestionsDropdownBackgroundColor()));

        mResourceProvider.setBrandedColorScheme(BrandedColorScheme.INCOGNITO);
        mMediator.updateVisualsForState(BrandedColorScheme.INCOGNITO);
        verify(mVisualStateObserver)
                .onOmniboxSuggestionsBackgroundColorChanged(
                        eq(mResourceProvider.getSuggestionsDropdownBackgroundColor()));
    }

    @Test
    public void propagateOmniboxSessionStateChange_informsVisualStateObserver() {
        setUpLocationBarDataProvider(
                new GURL("https://abc.xyz"), "title", PageClassification.ANDROID_HUB);
        mMediator.beginInput(createEmptySession());

        mMediator.propagateOmniboxSessionStateChange(/* isActive= */ true);
        verify(mVisualStateObserver, atLeastOnce()).onOmniboxSessionStateChange(true);

        mMediator.endInput();

        mMediator.propagateOmniboxSessionStateChange(/* isActive= */ false);
        verify(mVisualStateObserver, atLeastOnce()).onOmniboxSessionStateChange(false);
    }

    @Test
    public void propagateOmniboxSessionStateChange_hubSearchContainerVisible() {
        var session =
                createSession(new GURL("https://abc.xyz"), "title", PageClassification.ANDROID_HUB);

        mMediator.beginInput(session);
        assertTrue(mListModel.get(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE));

        mMediator.endInput();

        var session2 =
                createSession(new GURL("https://abc.xyz"), "title", PageClassification.BLANK);
        mMediator.beginInput(session2);
        assertFalse(mListModel.get(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE));
    }

    @Test
    public void propagateOmniboxSessionStateChange_tabSearchOverlayContainerVisible() {
        var session =
                createSession(
                        new GURL("https://abc.xyz"),
                        "title",
                        PageClassification.ANDROID_TAB_SEARCH_OVERLAY);

        mMediator.beginInput(session);
        assertTrue(mListModel.get(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE));

        mMediator.endInput();

        var session2 =
                createSession(new GURL("https://abc.xyz"), "title", PageClassification.BLANK);
        mMediator.beginInput(session2);
        assertFalse(mListModel.get(SuggestionListProperties.CONTAINER_ALWAYS_VISIBLE));
    }

    @Test
    public void onTopResumedActivityChanged_hubSearchContainerVisible() {
        var session =
                createSession(new GURL("https://abc.xyz"), "title", PageClassification.ANDROID_HUB);

        mMediator.beginInput(session);
        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ true);
        assertTrue(mListModel.get(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED));

        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ false);
        assertTrue(mListModel.get(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED));
    }

    @Test
    public void onTopResumedActivityChanged_tabSearchOverlayContainerVisible() {
        var session =
                createSession(
                        new GURL("https://abc.xyz"),
                        "title",
                        PageClassification.ANDROID_TAB_SEARCH_OVERLAY);

        mMediator.beginInput(session);
        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ true);
        assertTrue(mListModel.get(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED));

        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ false);
        assertTrue(mListModel.get(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED));
    }

    @Test
    public void setSessionState_attachesImeCallback() {
        mMediator.beginInput(createEmptySession());
        verify(mDeferredImeCallback).attach(mWindowAndroid, /* armFocusToImeMetric= */ true);

        mMediator.endInput();
        verify(mDeferredImeCallback).detach();
    }

    @Test
    public void setSessionState_standbyNoFocusArmsFocusToImeMetricOnEnabled() {
        FuseboxSessionState session = createEmptySession();
        session.getAutocompleteInput().setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);

        mMediator.beginInput(session);
        verify(mDeferredImeCallback).attach(mWindowAndroid, /* armFocusToImeMetric= */ false);

        session.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
        verify(mDeferredImeCallback).armFocusToImeAnimationMetric();

        session.getAutocompleteInput().setAutocompleteState(AutocompleteState.STANDBY);
        verify(mDeferredImeCallback).cancelFocusToImeAnimationMetric();

        // Subsequent STANDBY -> ENABLED (e.g. HW keyboard typing / arrow key / enterAiMode())
        // must not re-arm the metric.
        clearInvocations(mDeferredImeCallback);
        session.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
        verify(mDeferredImeCallback, never()).armFocusToImeAnimationMetric();

        mMediator.endInput();
        verify(mDeferredImeCallback).detach();
    }

    @Test
    public void setSessionState_standbyToEnabledDoesNotArmFocusToImeMetric() {
        FuseboxSessionState session = createEmptySession();
        session.getAutocompleteInput().setAutocompleteState(AutocompleteState.STANDBY);

        mMediator.beginInput(session);
        verify(mDeferredImeCallback).attach(mWindowAndroid, /* armFocusToImeMetric= */ false);

        session.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
        verify(mDeferredImeCallback, never()).armFocusToImeAnimationMetric();

        mMediator.endInput();
        verify(mDeferredImeCallback).detach();
    }

    @Test
    public void testDefaultBrowserPromo_notShownWithIncorrectSuggestionType() {
        var url = new GURL("http://test");

        for (@OmniboxSuggestionType int type = 0; type <= OmniboxSuggestionType.MAX_VALUE; type++) {
            if (type != OmniboxSuggestionType.CLIPBOARD_URL) {
                var match = AutocompleteMatchBuilder.searchWithType(type).build();
                mMediator.onSuggestionClicked(match, 0, url, /* modifiers= */ 0);
                verify(
                                mAutocompleteDelegate,
                                never().description(
                                                "Default browser prompt should not show on"
                                                        + " OmniboxSuggestionType#"
                                                        + type))
                        .maybeShowDefaultBrowserPromo();
            }
        }
    }

    @Test
    public void testDefaultBrowserPromo_clipboardUrl() {
        mMediator.beginInput(createEmptySession());

        var url = new GURL("http://test");
        var match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.CLIPBOARD_URL)
                        .build();
        mMediator.onSuggestionClicked(match, 0, url, /* modifiers= */ 0);

        verify(mAutocompleteDelegate).maybeShowDefaultBrowserPromo();
    }

    @Test
    public void testDefaultBrowserPromo_pastedUrl() {
        mMediator.beginInput(createEmptySession());
        var url = new GURL("http://test");
        var match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .build();

        when(mTextStateProvider.wasLastEditPaste()).thenReturn(false);
        mMediator.onSuggestionClicked(match, 0, url, /* modifiers= */ 0);
        verify(mAutocompleteDelegate, never()).maybeShowDefaultBrowserPromo();

        when(mTextStateProvider.wasLastEditPaste()).thenReturn(true);
        mMediator.onSuggestionClicked(match, 0, url, /* modifiers= */ 0);
        verify(mAutocompleteDelegate).maybeShowDefaultBrowserPromo();
    }

    @Test
    public void loadTypedOmniboxText_aimUrl() {
        var session = createEmptySession();
        var autocompleteInput = session.getAutocompleteInput();
        autocompleteInput
                .setUserText("test")
                .setPageClassification(
                        PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS)
                .setRequestType(AutocompleteRequestType.AI_MODE);
        when(mTextStateProvider.getTextWithAutocomplete()).thenReturn("test");
        mMediator.beginInput(session);
        GURL url = JUnitTestGURLs.BLUE_2;
        doAnswer(
                        invocation -> {
                            Callback<GURL> cb = invocation.getArgument(1);
                            cb.onResult(url);
                            return null;
                        })
                .when(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(any(), any());

        AutocompleteMatch defaultMatch =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setDisplayText("test suggestion")
                        .setInlineAutocompletion("")
                        .setAllowedToBeDefaultMatch(/* allowedToBeDefaultMatch= */ true)
                        .setUrl(JUnitTestGURLs.GOOGLE_URL)
                        .build();
        mSuggestionsList.add(0, defaultMatch);
        mMediator.onSuggestionsReceived(AutocompleteResult.fromCache(mSuggestionsList, null), true);

        mMediator.loadTypedOmniboxText(123L, NavigationTarget.CURRENT_TAB);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(mOmniboxLoadUrlParamsCaptor.getValue().url, url.getSpec());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void loadTypedOmniboxText_emptyTextWithAttachments() {
        FuseboxSessionState session = createEmptySession();
        AutocompleteInput autocompleteInput = session.getAutocompleteInput();
        autocompleteInput
                .setUserText("")
                .setPageClassification(
                        PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS)
                .setRequestType(AutocompleteRequestType.AI_MODE);
        when(mTextStateProvider.getTextWithAutocomplete()).thenReturn("");
        SettableNonNullObservableSupplier<Boolean> hasAttachmentsSupplier =
                ObservableSuppliers.createNonNull(true);
        when(mFuseboxCoordinator.getHasAttachmentsSupplier()).thenReturn(hasAttachmentsSupplier);
        doAnswer(
                        invocation -> {
                            Callback<GURL> callback = invocation.getArgument(1);
                            callback.onResult(JUnitTestGURLs.BLUE_2);
                            return null;
                        })
                .when(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(any(), any());

        mMediator.beginInput(session);
        mMediator.loadTypedOmniboxText(TEST_EVENT_TIME, NavigationTarget.CURRENT_TAB);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(JUnitTestGURLs.BLUE_2.getSpec(), mOmniboxLoadUrlParamsCaptor.getValue().url);
        assertEquals(PageTransition.TYPED, mOmniboxLoadUrlParamsCaptor.getValue().transitionType);
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_AI_MODE),
                mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
    }

    @Test
    public void loadTypedOmniboxText_imageGenerationUrl() {
        var session = createEmptySession();
        var autocompleteInput = session.getAutocompleteInput();
        autocompleteInput
                .setUserText("test")
                .setPageClassification(
                        PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS)
                .setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        setUpLocationBarDataProvider(
                JUnitTestGURLs.NTP_URL,
                "New Tab Page",
                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS);
        when(mTextStateProvider.getTextWithAutocomplete()).thenReturn("test");
        mMediator.beginInput(session);
        GURL url2 = JUnitTestGURLs.BLUE_2;
        doAnswer(
                        invocation -> {
                            Callback<GURL> cb = invocation.getArgument(1);
                            cb.onResult(url2);
                            return null;
                        })
                .when(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(any(), any());

        AutocompleteMatch defaultMatch =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setDisplayText("test suggestion")
                        .setInlineAutocompletion("")
                        .setAllowedToBeDefaultMatch(/* allowedToBeDefaultMatch= */ true)
                        .setUrl(JUnitTestGURLs.GOOGLE_URL)
                        .build();
        mSuggestionsList.add(0, defaultMatch);
        mMediator.onSuggestionsReceived(AutocompleteResult.fromCache(mSuggestionsList, null), true);

        mMediator.loadTypedOmniboxText(TEST_EVENT_TIME, NavigationTarget.CURRENT_TAB);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(mOmniboxLoadUrlParamsCaptor.getValue().url, url2.getSpec());
    }

    @Test
    public void loadTypedOmniboxText_tabSearchOverlay_noSuggestions_doesNotLoadUrl() {
        var session = createEmptySession();
        var autocompleteInput = session.getAutocompleteInput();
        autocompleteInput
                .setUserText("query")
                .setPageClassification(PageClassification.ANDROID_TAB_SEARCH_OVERLAY);
        when(mTextStateProvider.getTextWithAutocomplete()).thenReturn("query");
        mMediator.beginInput(session);

        mMediator.loadTypedOmniboxText(TEST_EVENT_TIME, NavigationTarget.CURRENT_TAB);

        verify(mAutocompleteDelegate, never()).loadUrl(any());
        verify(mAutocompleteDelegate, never()).clearOmniboxFocus();
    }

    @Test
    public void loadTypedOmniboxText_tabSearchOverlay_withSuggestions_loadsUrl() {
        var session = createEmptySession();
        var autocompleteInput = session.getAutocompleteInput();
        autocompleteInput
                .setUserText("tab")
                .setPageClassification(PageClassification.ANDROID_TAB_SEARCH_OVERLAY);
        when(mTextStateProvider.getTextWithAutocomplete()).thenReturn("tab");
        mMediator.beginInput(session);

        AutocompleteMatch tabMatch =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.OPEN_TAB)
                        .setDisplayText("tab match")
                        .setInlineAutocompletion("")
                        .setAllowedToBeDefaultMatch(/* allowedToBeDefaultMatch= */ true)
                        .setUrl(JUnitTestGURLs.URL_1)
                        .build();
        mSuggestionsList.add(0, tabMatch);
        mMediator.onSuggestionsReceived(AutocompleteResult.fromCache(mSuggestionsList, null), true);

        mMediator.loadTypedOmniboxText(TEST_EVENT_TIME, NavigationTarget.CURRENT_TAB);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(JUnitTestGURLs.URL_1.getSpec(), mOmniboxLoadUrlParamsCaptor.getValue().url);
    }

    @Test
    public void loadUrlFromVoice_conventionalRequest_loadsUrl() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));
        doReturn(JUnitTestGURLs.BLUE_1).when(mTemplateUrlService).getUrlForVoiceSearchQuery(any());

        mMediator.loadUrlFromVoice("sample voice query", /* fallbackProfile= */ null);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(JUnitTestGURLs.BLUE_1.getSpec(), mOmniboxLoadUrlParamsCaptor.getValue().url);
        assertEquals(PageTransition.TYPED, mOmniboxLoadUrlParamsCaptor.getValue().transitionType);
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE),
                mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
    }

    @Test
    public void loadUrlFromVoice_outsideInputSession_loadsUrl() {
        doReturn(JUnitTestGURLs.BLUE_1).when(mTemplateUrlService).getUrlForVoiceSearchQuery(any());

        mMediator.loadUrlFromVoice("sample voice query", mProfile);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(JUnitTestGURLs.BLUE_1.getSpec(), mOmniboxLoadUrlParamsCaptor.getValue().url);
        assertEquals(PageTransition.TYPED, mOmniboxLoadUrlParamsCaptor.getValue().transitionType);
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE),
                mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
    }

    @Test
    public void loadUrlFromVoice_directUrlNavigation_attachesDirectUrlInitiator() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));
        doReturn(createExactUrlMatch(JUnitTestGURLs.URL_1))
                .when(mAutocompleteController)
                .classify(any());

        mMediator.loadUrlFromVoice("example.com", /* fallbackProfile= */ null);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(JUnitTestGURLs.URL_1.getSpec(), mOmniboxLoadUrlParamsCaptor.getValue().url);
        assertEquals(PageTransition.TYPED, mOmniboxLoadUrlParamsCaptor.getValue().transitionType);
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_DIRECT_URL_INPUT),
                mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
    }

    @Test
    public void loadUrlFromVoice_aimRequest_attachesAimInitiator() {
        mMediator.beginInput(createSession(AutocompleteRequestType.AI_MODE));
        doReturn(JUnitTestGURLs.BLUE_1).when(mTemplateUrlService).getUrlForVoiceSearchQuery(any());
        doAnswer(
                        invocation -> {
                            Callback<GURL> callback = invocation.getArgument(1);
                            callback.onResult(JUnitTestGURLs.BLUE_2);
                            return null;
                        })
                .when(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(any(), any());

        mMediator.loadUrlFromVoice("sample voice query", /* fallbackProfile= */ null);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(JUnitTestGURLs.BLUE_2.getSpec(), mOmniboxLoadUrlParamsCaptor.getValue().url);
        assertEquals(PageTransition.TYPED, mOmniboxLoadUrlParamsCaptor.getValue().transitionType);
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_AI_MODE),
                mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
    }

    @Test
    public void loadUrlFromVoice_nonHttpMatch_fallsBackToSearch() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));
        doReturn(createExactUrlMatch(JUnitTestGURLs.CHROME_ABOUT))
                .when(mAutocompleteController)
                .classify(any());
        doReturn(JUnitTestGURLs.BLUE_1).when(mTemplateUrlService).getUrlForVoiceSearchQuery(any());

        mMediator.loadUrlFromVoice("chrome://about", /* fallbackProfile= */ null);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(JUnitTestGURLs.BLUE_1.getSpec(), mOmniboxLoadUrlParamsCaptor.getValue().url);
    }

    @Test
    public void loadUrlFromVoice_nonHttpMatchWithoutDefaultSearch_doesNotLoadUrl() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));
        doReturn(createExactUrlMatch(JUnitTestGURLs.CHROME_ABOUT))
                .when(mAutocompleteController)
                .classify(any());
        doReturn(GURL.emptyGURL()).when(mTemplateUrlService).getUrlForVoiceSearchQuery(any());

        mMediator.loadUrlFromVoice("chrome://about", /* fallbackProfile= */ null);

        verify(mAutocompleteDelegate, never()).loadUrl(any());
    }

    @Test
    public void fuseboxStateChanges() {
        doReturn(false).when(mEmbedder).isPhoneStyleWindow();
        mMediator.beginInput(createEmptySession());
        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(mListModel.get(SuggestionListProperties.ROUND_TOP_CORNERS));
        assertFalse(mListModel.get(SuggestionListProperties.DRAW_OVER_ANCHOR));

        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mFuseboxStateSupplier.set(FuseboxState.DISABLED);
        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(mListModel.get(SuggestionListProperties.ROUND_TOP_CORNERS));
        assertTrue(mListModel.get(SuggestionListProperties.DRAW_OVER_ANCHOR));
    }

    @Test
    public void fuseboxStateChanges_phone() {
        doReturn(true).when(mEmbedder).isPhoneStyleWindow();
        mMediator.beginInput(createEmptySession());
        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(mListModel.get(SuggestionListProperties.ROUND_TOP_CORNERS));
        assertFalse(mListModel.get(SuggestionListProperties.DRAW_OVER_ANCHOR));
    }

    @Test
    public void fuseboxStateChanges_phone_popover() {
        doReturn(false).when(mEmbedder).isPhoneStyleWindow();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mMediator.beginInput(createEmptySession());
        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(mListModel.get(SuggestionListProperties.ROUND_TOP_CORNERS));
        assertTrue(mListModel.get(SuggestionListProperties.DRAW_OVER_ANCHOR));
    }

    @Test
    public void roundSidesPropagatedToModels_popoverLayoutModeTransitions() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mMediator.beginInput(createEmptySession());
        mMediator.onSuggestionsReceived(AutocompleteResult.fromCache(mSuggestionsList, null), true);

        verifySuggestionModelsRoundSides(RoundSides.NONE);

        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        verifySuggestionModelsRoundSides(RoundSides.NONE);

        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        verifySuggestionModelsRoundSides(RoundSides.NONE);
    }

    @Test
    public void roundSidesPropagatedToModels_toolbarLayoutModeTransitions() {
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.TOOLBAR);
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mMediator.beginInput(createEmptySession());
        mMediator.onSuggestionsReceived(AutocompleteResult.fromCache(mSuggestionsList, null), true);

        verifySuggestionModelsRoundSides(RoundSides.TOP_AND_BOTTOM);

        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        verifySuggestionModelsRoundSides(RoundSides.TOP_AND_BOTTOM);
    }

    @Test
    public void onKeywordModeEntered_setsSiteSearchData() {
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(JUnitTestGURLs.BLUE_1, "Title", pageClassification);
        mMediator.beginInput(session);

        verify(mOmniboxActionDelegate)
                .setOnKeywordModeEnteredCb(mKeywordModeEnteredCaptor.capture());

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        clearInvocations(mAutocompleteController);

        SiteSearchData data = new SiteSearchData("keyword", "Full Name");
        mKeywordModeEnteredCaptor.getValue().accept(data);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTextStateProvider).setSiteSearchChip("Full Name");
        assertEquals("", session.getAutocompleteInput().getUserText());
        assertEquals(data, session.getAutocompleteInput().getSiteSearchData());

        verify(mAutocompleteController).start(any(), any(), anyInt(), anyBoolean());
    }

    @Test
    public void onKeywordModeEntered_previewDoesNotTriggerAutocomplete() {
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(JUnitTestGURLs.BLUE_1, "Title", pageClassification);
        session.getAutocompleteInput().setUserText("original text");
        mMediator.beginInput(session);

        verify(mOmniboxActionDelegate)
                .setOnKeywordModeEnteredCb(mKeywordModeEnteredCaptor.capture());

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        clearInvocations(mAutocompleteController);
        clearInvocations(mTextStateProvider);
        clearInvocations(mAutocompleteDelegate);

        // Enter preview
        SiteSearchData data =
                new SiteSearchData("keyword", "Full Name", /* enteredViaSpace= */ false);
        mMediator.allowPendingItemSelection();
        mKeywordModeEnteredCaptor.getValue().accept(data);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTextStateProvider).setSiteSearchChip("Full Name");
        assertEquals("original text", session.getAutocompleteInput().getUserText());
        assertEquals("", session.getAutocompleteInput().getPreviewText());
        assertTrue(session.getAutocompleteInput().hasPreviewText());
        verify(mAutocompleteDelegate).setOmniboxEditingText("");

        verify(mAutocompleteController, never()).start(any(), any(), anyInt(), anyBoolean());
        verify(mAutocompleteController).stop(AutocompleteStopReason.INTERACTION);

        // Exit preview
        clearInvocations(mAutocompleteController);
        clearInvocations(mTextStateProvider);
        clearInvocations(mAutocompleteDelegate);

        mKeywordModeEnteredCaptor.getValue().accept(null);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertEquals("original text", session.getAutocompleteInput().getUserText());
        assertEquals("original text", session.getAutocompleteInput().getPreviewText());
        assertFalse(session.getAutocompleteInput().hasPreviewText());
        verify(mAutocompleteDelegate).setOmniboxEditingText("original text");

        verify(mAutocompleteController, never()).start(any(), any(), anyInt(), anyBoolean());
    }

    @Test
    public void onKeywordModeEntered_nullDoesNotClearText() {
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(JUnitTestGURLs.BLUE_1, "Title", pageClassification);
        session.getAutocompleteInput().setUserText("b");
        session.getAutocompleteInput().setSiteSearchData(new SiteSearchData("keyword", "label"));
        mMediator.beginInput(session);

        verify(mOmniboxActionDelegate)
                .setOnKeywordModeEnteredCb(mKeywordModeEnteredCaptor.capture());

        mMediator.allowPendingItemSelection();
        mKeywordModeEnteredCaptor.getValue().accept(null);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mTextStateProvider).setSiteSearchChip(null);
        assertEquals("b", session.getAutocompleteInput().getUserText());
    }

    @Test
    public void onRefineSuggestion_stripsKeyword() {
        @PageClassification int pageClassification = PageClassification.BLANK;
        var session = createSession(JUnitTestGURLs.BLUE_1, "Title", pageClassification);
        SiteSearchData data = new SiteSearchData("keyword", "Full Name");
        session.getAutocompleteInput().setSiteSearchData(data);
        mMediator.beginInput(session);

        AutocompleteMatch match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setDisplayText("keyword query")
                        .setFillIntoEdit("keyword query")
                        .build();

        mMediator.onRefineSuggestion(match);

        verify(mAutocompleteDelegate).setOmniboxEditingText("query ");
    }

    @Test
    public void setOmniboxEditingText_doesNotCommitUserText() {
        mMediator.onNativeInitialized();
        var session = createEmptySession();
        session.getAutocompleteInput().setUserText("user text");
        mMediator.beginInput(session);

        mMediator.allowPendingItemSelection();
        mMediator.setOmniboxEditingText("suggestion text");

        // Verify the source of truth (AutocompleteInput) userText is NOT updated, while previewText
        // is updated.
        assertEquals("user text", session.getAutocompleteInput().getUserText());
        assertEquals("suggestion text", session.getAutocompleteInput().getPreviewText());
        // Verify UI is updated with the suggestion text.
        verify(mAutocompleteDelegate).setOmniboxEditingText("suggestion text");
    }

    @Test
    public void setOmniboxEditingText_stripsKeywordWithoutCommittingUserText() {
        mMediator.onNativeInitialized();
        var session = createEmptySession();
        session.getAutocompleteInput().setUserText("u");
        session.getAutocompleteInput().setSiteSearchData(new SiteSearchData("keyword", "label"));
        mMediator.beginInput(session);

        mMediator.allowPendingItemSelection();
        mMediator.setOmniboxEditingText("keyword query");

        // Verify user text is NOT updated, while previewText is updated with stripped text.
        assertEquals("u", session.getAutocompleteInput().getUserText());
        assertEquals("query", session.getAutocompleteInput().getPreviewText());
        // Verify SiteSearchData is NOT cleared.
        assertNotNull(session.getAutocompleteInput().getSiteSearchData());
        // Verify UI is updated with stripped text.
        verify(mAutocompleteDelegate).setOmniboxEditingText("query");
    }

    @Test
    public void setOmniboxEditingText_preservesKeywordMode() {
        mMediator.onNativeInitialized();
        var session = createEmptySession();
        session.getAutocompleteInput().setUserText("user text");
        session.getAutocompleteInput().setSiteSearchData(new SiteSearchData("keyword", "label"));
        mMediator.beginInput(session);

        mMediator.allowPendingItemSelection();
        mMediator.setOmniboxEditingText("new text");

        assertEquals("user text", session.getAutocompleteInput().getUserText());
        assertNotNull(session.getAutocompleteInput().getSiteSearchData());
        verify(mAutocompleteDelegate).setOmniboxEditingText("new text");
    }

    @Test
    public void testExternallyDrivenFadeAnimation() {
        doReturn(true).when(mEmbedder).isWideWindow();
        var session = createEmptySession();
        mMediator.beginInput(session);
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        OmniboxAnimator result = mMediator.setupSuggestionsListShowAnimation();
        UnsyncedSuggestionsListAnimation animationDriver =
                (UnsyncedSuggestionsListAnimation) mMediator.getAnimationDriverForTesting();
        assertFalse(animationDriver.isRunning());
    }

    @Test
    public void testUnsyncedAnimation_doesNotShowKeyboardInStandbyNoFocus() {
        var session = createSession(AutocompleteRequestType.SEARCH);
        session.getAutocompleteInput().setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);
        mMediator.beginInput(session);

        clearInvocations(mAutocompleteDelegate);
        var animator = mMediator.setupSuggestionsListShowAnimation();
        animator.start();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mAutocompleteDelegate, never()).setKeyboardVisibility(true);
    }

    @Test
    public void testUnsyncedAnimation_showsKeyboardInEnabledState() {
        var session = createSession(AutocompleteRequestType.SEARCH);
        session.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
        mMediator.beginInput(session);

        clearInvocations(mAutocompleteDelegate);
        var animator = mMediator.setupSuggestionsListShowAnimation();
        animator.start();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mAutocompleteDelegate).setKeyboardVisibility(true);
    }

    @Test
    public void testUnsyncedAnimation_showsKeyboardInStandbyStateWithCompactFuseboxOnWideWindow() {
        doReturn(true).when(mEmbedder).isWideWindow();
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH);
        mMediator.beginInput(session);
        assertTrue(mMediator.shouldAnimateFuseboxPopover());

        session.getAutocompleteInput().setAutocompleteState(AutocompleteState.STANDBY);
        assertFalse(mMediator.shouldAnimateFuseboxPopover());

        clearInvocations(mAutocompleteDelegate);
        OmniboxAnimator animator = mMediator.setupSuggestionsListShowAnimation();
        animator.start();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mAutocompleteDelegate).setKeyboardVisibility(true);
    }

    @Test
    public void onTopResumedActivityChanged_managesObservers() {
        var session = createEmptySession();
        mMediator.beginInput(session);

        // Initially installed by beginInput -> setAutocompleteController.
        verify(mAutocompleteController).addOnSuggestionsReceivedListener(mMediator);

        // Deactivate: should remove observers and stop autocomplete.
        clearInvocations(mAutocompleteController);
        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ false);
        verify(mAutocompleteController).stop(AutocompleteStopReason.CLOBBERED);
        verify(mAutocompleteController).removeOnSuggestionsReceivedListener(mMediator);

        // Re-activate: should install observers and trigger suggestions.
        clearInvocations(mAutocompleteController);
        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ true);
        verify(mAutocompleteController).addOnSuggestionsReceivedListener(mMediator);
        // This will trigger startZeroSuggest because it's a new tab page in setup.
        verify(mAutocompleteController).startZeroSuggest(any(), any());
    }

    @Test
    public void onTopResumedActivityChanged_hubSearchRetainsObservers() {
        var session =
                createSession(new GURL("https://abc.xyz"), "title", PageClassification.ANDROID_HUB);
        mMediator.beginInput(session);

        clearInvocations(mAutocompleteController);
        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ false);
        verify(mAutocompleteController, never()).stop(anyInt());
        verify(mAutocompleteController, never()).removeOnSuggestionsReceivedListener(any());
    }

    @Test
    public void onTopResumedActivityChanged_tabSearchRetainsObservers() {
        var session =
                createSession(
                        new GURL("https://abc.xyz"),
                        "title",
                        PageClassification.ANDROID_TAB_SEARCH_OVERLAY);
        mMediator.beginInput(session);

        clearInvocations(mAutocompleteController);
        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ false);
        verify(mAutocompleteController, never()).stop(anyInt());
        verify(mAutocompleteController, never()).removeOnSuggestionsReceivedListener(any());
    }

    @Test
    public void isInInputSession_ignoresWindowFocus() {
        var session = createEmptySession();
        mMediator.beginInput(session);

        assertTrue(mMediator.isInInputSession());

        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ false);
        // Previously this would return false. Now it should still be true.
        assertTrue(mMediator.isInInputSession());

        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ true);
        assertTrue(mMediator.isInInputSession());

        mMediator.endInput();
        assertFalse(mMediator.isInInputSession());
    }

    @Test
    public void onTopResumedActivityChanged_dismissesDeleteDialog() {
        var session = createEmptySession();
        mMediator.beginInput(session);

        doReturn(true).when(mAutocompleteMatch).isDeletable();
        doReturn(1L).when(mAutocompleteMatch).getNativeObjectRef();

        mMediator.showDeleteDialog(mAutocompleteMatch, "Title", () -> {});

        // Verify dialog is shown.
        verify(mModalDialogManager).showDialog(any(), eq(ModalDialogType.APP));

        // Deactivate: should dismiss the dialog.
        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ false);
        verify(mModalDialogManager)
                .dismissDialog(any(), eq(DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE));
    }

    @Test
    public void onTopResumedActivityChanged_outsideInputSession_onlyUpdatesFocusProperty() {
        assertFalse(mMediator.isInInputSession());

        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ false);
        assertFalse(mListModel.get(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED));

        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ true);
        assertTrue(mListModel.get(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED));

        // Flush posted tasks so a delayed autocomplete request would be caught below.
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verify(mAutocompleteController, never()).stop(anyInt());
        verify(mAutocompleteController, never()).start(any(), any(), anyInt(), anyBoolean());
        verify(mAutocompleteController, never()).startZeroSuggest(any(), any());
        verify(mAutocompleteController, never()).addOnSuggestionsReceivedListener(any());
        verify(mAutocompleteController, never()).removeOnSuggestionsReceivedListener(any());
    }

    @Test
    public void confirmDeleteMatch_positiveClickDeletesMatch() {
        var session = createEmptySession();
        mMediator.beginInput(session);

        doReturn(true).when(mAutocompleteMatch).isDeletable();
        doReturn(1L).when(mAutocompleteMatch).getNativeObjectRef();

        mMediator.confirmDeleteMatch(mAutocompleteMatch, "Title");

        verify(mModalDialogManager).showDialog(mDialogCaptor.capture(), eq(ModalDialogType.APP));
        var dialog = mDialogCaptor.getValue();
        dialog.get(ModalDialogProperties.CONTROLLER)
                .onClick(dialog, ModalDialogProperties.ButtonType.POSITIVE);

        verify(mAutocompleteController).deleteMatch(mAutocompleteMatch);
        verify(mModalDialogManager)
                .dismissDialog(dialog, DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
    }

    @Test
    public void confirmDeleteMatch_negativeClickDismissesWithoutDeleting() {
        var session = createEmptySession();
        mMediator.beginInput(session);

        doReturn(true).when(mAutocompleteMatch).isDeletable();
        doReturn(1L).when(mAutocompleteMatch).getNativeObjectRef();

        mMediator.confirmDeleteMatch(mAutocompleteMatch, "Title");

        verify(mModalDialogManager).showDialog(mDialogCaptor.capture(), eq(ModalDialogType.APP));
        var dialog = mDialogCaptor.getValue();
        dialog.get(ModalDialogProperties.CONTROLLER)
                .onClick(dialog, ModalDialogProperties.ButtonType.NEGATIVE);

        verify(mAutocompleteController, never()).deleteMatch(any());
        verify(mModalDialogManager)
                .dismissDialog(dialog, DialogDismissalCause.NEGATIVE_BUTTON_CLICKED);
    }

    private void setUpSiteSearchSpaceTrigger(
            String keyword,
            String shortName,
            @Nullable String fullName,
            @Nullable String userQuery) {
        doReturn(true)
                .when(mPrefService)
                .getBoolean(AutocompleteMediator.KEYWORD_SPACE_TRIGGERING_ENABLED_PREF);
        doReturn(keyword + " " + userQuery).when(mTextStateProvider).getTextWithoutAutocomplete();
        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(keyword).when(mTemplateUrl).getKeyword();
        if (fullName == null || fullName.isEmpty()) {
            doReturn(shortName).when(mTemplateUrl).getShortName();
        }
        doReturn(fullName).when(mTemplateUrlService).getFullNameFromTemplateUrl(keyword);
        doReturn(mTemplateUrl)
                .when(mAutocompleteController)
                .getTemplateUrlForText(keyword + " " + userQuery);
    }

    @Test
    public void triggerSiteSearchSpaceWithQuerySuccess() {
        // Setup: Start session and mock text state with valid keyword and query.
        var session = createEmptySession();
        mMediator.beginInput(session);
        String query = "abc";
        setUpSiteSearchSpaceTrigger(
                /* keyword= */ "test",
                /* shortName= */ "Test",
                /* fullName= */ "Ask Test",
                /* userQuery= */ query);

        assertTrue(mMediator.triggerSiteSearch(SiteSearchActivationSource.SPACE));

        // Verify that the query "abc" was set in the omnibox.
        verify(mAutocompleteDelegate).setOmniboxEditingText(query);

        var siteSearchData = session.getAutocompleteInput().getSiteSearchData();
        assertNotNull(siteSearchData);
        assertEquals("test", siteSearchData.keyword);
        assertEquals("Ask Test", siteSearchData.fullName);
    }

    @Test
    public void triggerSiteSearchSpaceWithQuerySuccess_fallbackToShortName() {
        // Setup: Start session and mock text state with valid keyword and query.
        var session = createEmptySession();
        mMediator.beginInput(session);
        String query = "abc";
        setUpSiteSearchSpaceTrigger(
                /* keyword= */ "test",
                /* shortName= */ "Test",
                /* fullName= */ null,
                /* userQuery= */ query);

        assertTrue(mMediator.triggerSiteSearch(SiteSearchActivationSource.SPACE));

        // Verify that the query "abc" was set in the omnibox.
        verify(mAutocompleteDelegate).setOmniboxEditingText(query);

        var siteSearchData = session.getAutocompleteInput().getSiteSearchData();
        assertNotNull(siteSearchData);
        assertEquals("test", siteSearchData.keyword);
        assertEquals("Test", siteSearchData.fullName); // Should fall back to ShortName "Test"
    }

    @Test
    public void triggerSiteSearch_ReTriggerSuccess() {
        var session = createEmptySession();
        mMediator.beginInput(session);

        // 1. First trigger: user types "@gemini "
        setUpSiteSearchSpaceTrigger("@gemini", "Gemini", "Gemini AI", "");
        assertTrue(mMediator.triggerSiteSearch(SiteSearchActivationSource.SPACE));
        assertNotNull(session.getAutocompleteInput().getSiteSearchData());

        // 2. Backspace: simulate clearing site search data (exit keyword mode)
        session.getAutocompleteInput().setSiteSearchData(null);

        // 3. Second trigger: user deletes space then types space again -> "@gemini "
        doReturn("@gemini ").when(mTextStateProvider).getTextWithoutAutocomplete();
        doReturn(mTemplateUrl).when(mAutocompleteController).getTemplateUrlForText("@gemini ");

        assertTrue(mMediator.triggerSiteSearch(SiteSearchActivationSource.SPACE));
        assertNotNull(session.getAutocompleteInput().getSiteSearchData());
    }

    @Test
    public void triggerSiteSearch_NoOpsInAiMode() {
        FuseboxSessionState session = createSession(AutocompleteRequestType.AI_MODE);
        mMediator.beginInput(session);

        assertFalse(mMediator.triggerSiteSearch(SiteSearchActivationSource.SPACE));
    }

    @Test
    public void onInputChanged_setsAllowParkingAtSentinelProperty_mobile() {
        var session = createEmptySession();
        mMediator.beginInput(session);

        var input = session.getAutocompleteInput();
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ false);

        // ZPS -- use WRAPPING_WITH_SENTINEL mode on mobile.
        input.setUserText("");
        mMediator.onInputChanged();
        assertEquals(
                TraversalMode.WRAPPING_WITH_SENTINEL,
                mListModel.get(SuggestionListProperties.SELECTION_MODE));
        assertFalse(mMediator.isFirstItemSelectedByDefault());

        // Prefixed -- use WRAPPING_WITH_SENTINEL mode on mobile.
        input.setUserText("test");
        mMediator.onInputChanged();
        assertEquals(
                TraversalMode.WRAPPING_WITH_SENTINEL,
                mListModel.get(SuggestionListProperties.SELECTION_MODE));
        assertFalse(mMediator.isFirstItemSelectedByDefault());
    }

    @Test
    public void onInputChanged_setsSelectionModeProperty_desktop() {
        var session = createEmptySession();
        mMediator.beginInput(session);

        var input = session.getAutocompleteInput();
        OmniboxCapabilities.setHasDesktopExperienceForTesting(/* hasDesktopExperience= */ true);

        // ZPS -- use SENTINEL_THEN_WRAPPING mode.
        input.setUserText("");
        mMediator.onInputChanged();
        assertEquals(
                TraversalMode.SENTINEL_THEN_WRAPPING,
                mListModel.get(SuggestionListProperties.SELECTION_MODE));
        assertFalse(mMediator.isFirstItemSelectedByDefault());

        input.setPageClassification(PageClassification.OTHER);
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        mMediator.onInputChanged();
        assertEquals(
                TraversalMode.WRAPPING_WITH_SENTINEL,
                mListModel.get(SuggestionListProperties.SELECTION_MODE));
        assertFalse(mMediator.isFirstItemSelectedByDefault());

        // Prefixed -- use WRAPPING mode on desktop.
        input.setUserText("test");
        input.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.onInputChanged();
        assertEquals(
                TraversalMode.WRAPPING, mListModel.get(SuggestionListProperties.SELECTION_MODE));
        assertTrue(mMediator.isFirstItemSelectedByDefault());

        // Tab Search Overlay -- use SATURATING_WITH_SENTINEL mode on desktop.
        input.setPageClassification(PageClassification.ANDROID_TAB_SEARCH_OVERLAY);
        mMediator.onInputChanged();
        assertEquals(
                TraversalMode.SATURATING_WITH_SENTINEL,
                mListModel.get(SuggestionListProperties.SELECTION_MODE));
        assertFalse(mMediator.isFirstItemSelectedByDefault());
    }

    @Test
    public void onInputChanged_resetsSelection() {
        FuseboxSessionState session = createEmptySession();
        mMediator.beginInput(session);

        mListModel.addObserver(mPropertyObserver);

        mMediator.onInputChanged();
        verify(mPropertyObserver)
                .onPropertyChanged(mListModel, SuggestionListProperties.RESET_SELECTION);
    }

    @Test
    public void loadUrlForOmniboxMatch_conventional_loadsUrl() {
        setUpSessionAndMatch(AutocompleteRequestType.SEARCH, OmniboxSuggestionType.SEARCH_SUGGEST);

        loadUrlForOmniboxMatch(JUnitTestGURLs.RED_1);

        verifyLoadUrl(JUnitTestGURLs.RED_1);
    }

    @Test
    public void loadUrlForOmniboxMatch_aimSearchWhatYouTyped_getAimUrlFromInputState() {
        setUpSessionAndMatch(
                AutocompleteRequestType.AI_MODE, OmniboxSuggestionType.SEARCH_WHAT_YOU_TYPED);

        loadUrlForOmniboxMatch(JUnitTestGURLs.RED_1);

        verify(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(any(), mUrlCallbackCaptor.capture());
        verifyNoMoreInteractions(mComposeboxQueryControllerBridge);

        mUrlCallbackCaptor.getValue().onResult(JUnitTestGURLs.BLUE_1);
        verifyLoadUrl(JUnitTestGURLs.BLUE_1);
    }

    @Test
    public void loadUrlForOmniboxMatch_aimUrlWhatYouTyped_getAimUrlFromInputState() {
        setUpSessionAndMatch(
                AutocompleteRequestType.AI_MODE, OmniboxSuggestionType.URL_WHAT_YOU_TYPED);

        loadUrlForOmniboxMatch(JUnitTestGURLs.RED_1);

        verify(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(any(), mUrlCallbackCaptor.capture());
        verifyNoMoreInteractions(mComposeboxQueryControllerBridge);

        mUrlCallbackCaptor.getValue().onResult(JUnitTestGURLs.BLUE_1);
        verifyLoadUrl(JUnitTestGURLs.BLUE_1);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_AIM_OPEN_IN_NEW_TAB)
    public void onSuggestionClicked_aimOnWebPage_opensInNewTab() {
        assertTrue(clickAimSuggestionAndGetParams(PAGE_URL, /* modifiers= */ 0).openInNewTab);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_AIM_OPEN_IN_NEW_TAB)
    public void onSuggestionClicked_aimOnNtp_loadsInCurrentTab() {
        assertFalse(
                clickAimSuggestionAndGetParams(JUnitTestGURLs.NTP_URL, /* modifiers= */ 0)
                        .openInNewTab);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_AIM_OPEN_IN_NEW_TAB)
    public void onSuggestionClicked_aimOnWebPage_newWindowTakesPrecedence() {
        OmniboxLoadUrlParams params =
                clickAimSuggestionAndGetParams(PAGE_URL, KeyEvent.META_SHIFT_ON);
        assertFalse(params.openInNewTab);
        assertTrue(params.openInNewWindow);
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_AIM_OPEN_IN_NEW_TAB)
    public void onSuggestionClicked_aimOnWebPage_featureDisabled_loadsInCurrentTab() {
        assertFalse(clickAimSuggestionAndGetParams(PAGE_URL, /* modifiers= */ 0).openInNewTab);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_AIM_OPEN_IN_NEW_TAB)
    public void onSuggestionClicked_aimOnWebPage_desktopPlatform_loadsInCurrentTab() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        assertFalse(clickAimSuggestionAndGetParams(PAGE_URL, /* modifiers= */ 0).openInNewTab);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_AIM_OPEN_IN_NEW_TAB)
    public void onSuggestionClicked_conventionalOnWebPage_loadsInCurrentTab() {
        setUpLocationBarDataProvider(PAGE_URL, PAGE_TITLE, PageClassification.OTHER);
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));

        mMediator.onSuggestionClicked(
                createSearchSuggestMatch(),
                /* matchIndex= */ 0,
                JUnitTestGURLs.RED_1,
                /* modifiers= */ 0);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertFalse(mOmniboxLoadUrlParamsCaptor.getValue().openInNewTab);
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.OMNIBOX_AIM_OPEN_IN_NEW_TAB,
        OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT
    })
    public void loadTypedOmniboxText_aimAttachmentsOnlyOnWebPage_opensInNewTab() {
        setUpLocationBarDataProvider(PAGE_URL, PAGE_TITLE, PageClassification.OTHER);
        var session = createSession(AutocompleteRequestType.AI_MODE, /* userText= */ "");
        when(mTextStateProvider.getTextWithAutocomplete()).thenReturn("");
        when(mFuseboxCoordinator.getHasAttachmentsSupplier())
                .thenReturn(ObservableSuppliers.createNonNull(true));
        doAnswer(
                        invocation -> {
                            Callback<GURL> callback = invocation.getArgument(1);
                            callback.onResult(JUnitTestGURLs.BLUE_2);
                            return null;
                        })
                .when(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(any(), any());
        mMediator.beginInput(session);

        mMediator.loadTypedOmniboxText(TEST_EVENT_TIME, NavigationTarget.CURRENT_TAB);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertTrue(mOmniboxLoadUrlParamsCaptor.getValue().openInNewTab);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_AIM_OPEN_IN_NEW_TAB)
    public void loadUrlFromVoice_aimOnWebPage_opensInNewTab() {
        setUpLocationBarDataProvider(PAGE_URL, PAGE_TITLE, PageClassification.OTHER);
        mMediator.beginInput(createSession(AutocompleteRequestType.AI_MODE));
        doReturn(JUnitTestGURLs.BLUE_1).when(mTemplateUrlService).getUrlForVoiceSearchQuery(any());
        doAnswer(
                        invocation -> {
                            Callback<GURL> callback = invocation.getArgument(1);
                            callback.onResult(JUnitTestGURLs.BLUE_2);
                            return null;
                        })
                .when(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(any(), any());

        mMediator.loadUrlFromVoice("sample voice query", /* fallbackProfile= */ null);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertTrue(mOmniboxLoadUrlParamsCaptor.getValue().openInNewTab);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_AIM_OPEN_IN_NEW_TAB)
    public void loadPastedText_aimOnWebPage_opensInNewTab() {
        setUpLocationBarDataProvider(PAGE_URL, PAGE_TITLE, PageClassification.OTHER);
        mMediator.beginInput(createSession(AutocompleteRequestType.AI_MODE));
        doReturn(createSearchSuggestMatch()).when(mAutocompleteController).classify(any());
        doAnswer(
                        invocation -> {
                            Callback<GURL> callback = invocation.getArgument(1);
                            callback.onResult(JUnitTestGURLs.BLUE_2);
                            return null;
                        })
                .when(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(any(), any());

        mMediator.loadPastedText("pasted query", TEST_EVENT_TIME, NavigationTarget.CURRENT_TAB);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertTrue(mOmniboxLoadUrlParamsCaptor.getValue().openInNewTab);
    }

    @Test
    public void loadPastedText_httpsUrl_loadsUrl() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));
        doReturn(createExactUrlMatch(JUnitTestGURLs.BLUE_1))
                .when(mAutocompleteController)
                .classify(any());

        mMediator.loadPastedText("pasted text", TEST_EVENT_TIME, NavigationTarget.CURRENT_TAB);

        verifyLoadUrl(JUnitTestGURLs.BLUE_1);
    }

    @Test
    public void loadPastedText_searchMatch_loadsUrl() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));
        doReturn(createSearchSuggestMatch()).when(mAutocompleteController).classify(any());

        mMediator.loadPastedText("pasted text", TEST_EVENT_TIME, NavigationTarget.CURRENT_TAB);

        verifyLoadUrl(JUnitTestGURLs.SEARCH_URL);
    }

    @Test
    public void loadPastedText_nonHttpUrl_staysInOmnibox() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));
        for (GURL url : List.of(JUnitTestGURLs.CHROME_ABOUT, JUnitTestGURLs.ABOUT_BLANK)) {
            doReturn(createExactUrlMatch(url)).when(mAutocompleteController).classify(any());

            mMediator.loadPastedText("pasted text", TEST_EVENT_TIME, NavigationTarget.CURRENT_TAB);
        }

        verify(mAutocompleteDelegate, never()).loadUrl(any());
    }

    @Test
    public void loadPastedText_searchMatchWithNonHttpUrl_staysInOmnibox() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));
        AutocompleteMatch match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_OTHER_ENGINE)
                        .setDisplayText(SAMPLE_QUERY)
                        .setIsSearch(/* isSearch= */ true)
                        .setAllowedToBeDefaultMatch(/* allowedToBeDefaultMatch= */ true)
                        .setUrl(JUnitTestGURLs.CHROME_ABOUT)
                        .build();
        doReturn(match).when(mAutocompleteController).classify(any());

        mMediator.loadPastedText("pasted text", TEST_EVENT_TIME, NavigationTarget.CURRENT_TAB);

        verify(mAutocompleteDelegate, never()).loadUrl(any());
    }

    @Test
    public void loadPastedText_invalidUrl_staysInOmnibox() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));
        doReturn(createExactUrlMatch(GURL.emptyGURL()))
                .when(mAutocompleteController)
                .classify(any());

        mMediator.loadPastedText("pasted text", TEST_EVENT_TIME, NavigationTarget.CURRENT_TAB);

        verify(mAutocompleteDelegate, never()).loadUrl(any());
    }

    @Test
    public void loadUrlForOmniboxMatch_extensionMatch_dispatchesToExtensionUi() {
        ExtensionUi.setBackendForTesting(mExtensionUiBackend);
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        doReturn(mWebContents).when(mTab).getWebContents();

        setUpSessionAndMatch(
                AutocompleteRequestType.SEARCH, OmniboxSuggestionType.SEARCH_OTHER_ENGINE);
        doReturn(true).when(mAutocompleteMatch).isExtensionMatch();

        GURL extensionUrl = new GURL(UrlConstants.CHROME_EXTENSION_SCHEME + "://id/?q=test");
        mMediator.loadUrlForOmniboxMatch(
                /* matchIndex= */ 0,
                mAutocompleteMatch,
                extensionUrl,
                /* inputStart= */ 0,
                /* openInNewTab= */ true,
                /* openInNewWindow= */ false,
                /* openInBackground= */ false);

        // Verify that extension matches are dispatched to the extension system via
        // ExtensionUi rather than triggering a normal tab navigation via
        // AutocompleteDelegate.loadUrl().
        verify(mExtensionUiBackend)
                .onOmniboxExtensionInputEntered(
                        mWebContents,
                        extensionUrl.getSpec(),
                        WindowOpenDisposition.NEW_FOREGROUND_TAB);
        verify(mAutocompleteDelegate, never()).loadUrl(any());
    }

    @Test
    public void loadUrlForOmniboxMatch_extensionMatch_inBackground_dispatchesToExtensionUi() {
        ExtensionUi.setBackendForTesting(mExtensionUiBackend);
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        doReturn(mWebContents).when(mTab).getWebContents();

        setUpSessionAndMatch(
                AutocompleteRequestType.SEARCH, OmniboxSuggestionType.SEARCH_OTHER_ENGINE);
        doReturn(true).when(mAutocompleteMatch).isExtensionMatch();

        GURL extensionUrl = new GURL(UrlConstants.CHROME_EXTENSION_SCHEME + "://id/?q=test");
        mMediator.loadUrlForOmniboxMatch(
                /* matchIndex= */ 0,
                mAutocompleteMatch,
                extensionUrl,
                /* inputStart= */ 0,
                /* openInNewTab= */ true,
                /* openInNewWindow= */ false,
                /* openInBackground= */ true);

        verify(mExtensionUiBackend)
                .onOmniboxExtensionInputEntered(
                        mWebContents,
                        extensionUrl.getSpec(),
                        WindowOpenDisposition.NEW_BACKGROUND_TAB);
        verify(mAutocompleteDelegate, never()).loadUrl(any());
    }

    @Test
    public void loadUrlForOmniboxMatch_notExtensionMatch_loadsViaDelegate() {
        setUpSessionAndMatch(
                AutocompleteRequestType.SEARCH, OmniboxSuggestionType.SEARCH_OTHER_ENGINE);
        doReturn(false).when(mAutocompleteMatch).isExtensionMatch();

        GURL extensionUrl = new GURL(UrlConstants.CHROME_EXTENSION_SCHEME + "://id/options.html");
        mMediator.loadUrlForOmniboxMatch(
                /* matchIndex= */ 0,
                mAutocompleteMatch,
                extensionUrl,
                /* inputStart= */ 0,
                /* openInNewTab= */ false,
                /* openInNewWindow= */ false,
                /* openInBackground= */ false);

        verify(mAutocompleteDelegate).loadUrl(any());
    }

    @Test
    public void loadUrlForOmniboxMatch_inBackground() {
        setUpSessionAndMatch(AutocompleteRequestType.SEARCH, OmniboxSuggestionType.SEARCH_SUGGEST);
        mMediator.loadUrlForOmniboxMatch(
                /* matchIndex= */ 0,
                mAutocompleteMatch,
                JUnitTestGURLs.EXAMPLE_URL,
                /* inputStart= */ 0,
                /* openInNewTab= */ true,
                /* openInNewWindow= */ false,
                /* openInBackground= */ true);
        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertTrue(mOmniboxLoadUrlParamsCaptor.getValue().openInBackground);
    }

    @Test
    public void onNavigation_parkedAtSentinelInZeroPrefixState_clearsText() {
        var session = createEmptySession();
        session.getAutocompleteInput().setUserText("");
        mMediator.beginInput(session);
        RobolectricUtil.runAllBackgroundAndUi();

        mMediator.onSuggestionDropdownNavigation(true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mAutocompleteDelegate).setOmniboxEditingText("");
    }

    @Test
    public void installAutocompleteObservers_failsWhenActivityNotFocused() {
        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ false);

        var session = createEmptySession();
        mMediator.beginInput(session);

        // Verify that observers are NOT installed because activity is not focused.
        verify(mAutocompleteController, never()).addOnSuggestionsReceivedListener(any());
    }

    @Test
    public void onTopResumedActivityChanged_ignoredOnXiaomiDevices() {
        verifyOnTopResumedActivityChangedIgnored("Xiaomi");
    }

    @Test
    public void onTopResumedActivityChanged_ignoredOnVivoDevices() {
        verifyOnTopResumedActivityChangedIgnored("vivo");
    }

    @Test
    public void installAutocompleteObservers_xiaomiDeviceInstallsWhenWindowUnfocusedAtCreation() {
        verifyInstallsWhenWindowUnfocusedAtCreation("Xiaomi");
    }

    @Test
    public void installAutocompleteObservers_vivoDeviceInstallsWhenWindowUnfocusedAtCreation() {
        verifyInstallsWhenWindowUnfocusedAtCreation("vivo");
    }

    @Test
    public void installAutocompleteObservers_tabSearchInstallsWhenActivityNotFocused() {
        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ false);

        var session =
                createSession(
                        new GURL("https://abc.xyz"),
                        "title",
                        PageClassification.ANDROID_TAB_SEARCH_OVERLAY);
        mMediator.beginInput(session);

        // Verify that observers ARE installed for Tab Search even though activity is not focused.
        verify(mAutocompleteController).addOnSuggestionsReceivedListener(mMediator);
    }

    @Test
    public void adjustGurlForRequestType_noInputSession_noUrlAdjustment() {
        mMediator.adjustGurlForRequestType(JUnitTestGURLs.BLUE_1, mGurlCallback);

        verify(mGurlCallback).onResult(JUnitTestGURLs.BLUE_1);
        verifyNoInteractions(mComposeboxQueryControllerBridge);
    }

    @Test
    public void adjustGurlForRequestType_conventionalRequest_noUrlAdjustment() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));

        mMediator.adjustGurlForRequestType(JUnitTestGURLs.BLUE_1, mGurlCallback);

        verify(mGurlCallback).onResult(JUnitTestGURLs.BLUE_1);
        verifyNoInteractions(mComposeboxQueryControllerBridge);
    }

    @Test
    public void adjustGurlForRequestType_aim_getAimUrlFromInputState() {
        mMediator.beginInput(createSession(AutocompleteRequestType.AI_MODE));

        mMediator.adjustGurlForRequestType(JUnitTestGURLs.BLUE_1, mGurlCallback);

        verify(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(eq(JUnitTestGURLs.BLUE_1), mUrlCallbackCaptor.capture());
        mUrlCallbackCaptor.getValue().onResult(JUnitTestGURLs.BLUE_2);
        verify(mGurlCallback).onResult(JUnitTestGURLs.BLUE_2);
    }

    @Test
    public void adjustGurlForRequestType_imageGen_getAimUrlFromInputState() {
        mMediator.beginInput(createSession(AutocompleteRequestType.IMAGE_GENERATION));

        mMediator.adjustGurlForRequestType(JUnitTestGURLs.BLUE_1, mGurlCallback);

        verify(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(eq(JUnitTestGURLs.BLUE_1), mUrlCallbackCaptor.capture());
        mUrlCallbackCaptor.getValue().onResult(JUnitTestGURLs.BLUE_2);
        verify(mGurlCallback).onResult(JUnitTestGURLs.BLUE_2);
    }

    @Test
    public void adjustGurlForRequestType_canvas_getAimUrlFromInputState() {
        mMediator.beginInput(createSession(AutocompleteRequestType.CANVAS));

        mMediator.adjustGurlForRequestType(JUnitTestGURLs.BLUE_1, mGurlCallback);

        verify(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(eq(JUnitTestGURLs.BLUE_1), mUrlCallbackCaptor.capture());
        mUrlCallbackCaptor.getValue().onResult(JUnitTestGURLs.BLUE_2);
        verify(mGurlCallback).onResult(JUnitTestGURLs.BLUE_2);
    }

    @Test
    public void adjustGurlForRequestType_deepSearch_getAimUrlFromInputState() {
        mMediator.beginInput(createSession(AutocompleteRequestType.DEEP_SEARCH));

        mMediator.adjustGurlForRequestType(JUnitTestGURLs.BLUE_1, mGurlCallback);

        verify(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(eq(JUnitTestGURLs.BLUE_1), mUrlCallbackCaptor.capture());
        mUrlCallbackCaptor.getValue().onResult(JUnitTestGURLs.BLUE_2);
        verify(mGurlCallback).onResult(JUnitTestGURLs.BLUE_2);
    }

    @Test
    public void propagateOmniboxSessionStateChange_notMainBrowser() {
        when(mUiOverrides.isMainBrowserOmnibox()).thenReturn(false);
        mMediator.beginInput(createEmptySession());
        mMediator.propagateOmniboxSessionStateChange(/* isActive= */ true);
        assertEquals(
                false, mListModel.get(SuggestionListProperties.APPLY_MARGIN_FOR_LEFT_SIDE_BAR));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void propagateOmniboxSessionStateChange_verticalTabsDisabledAndMainBrowser() {
        when(mUiOverrides.isMainBrowserOmnibox()).thenReturn(true);
        mMediator.beginInput(createEmptySession());
        mMediator.propagateOmniboxSessionStateChange(/* isActive= */ true);
        assertEquals(
                false, mListModel.get(SuggestionListProperties.APPLY_MARGIN_FOR_LEFT_SIDE_BAR));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void propagateOmniboxSessionStateChange_verticalTabsEnabledAndMainBrowser() {
        when(mUiOverrides.isMainBrowserOmnibox()).thenReturn(true);
        int widthPx = ViewUtils.dpToPx(mContext, VerticalTabUtils.SIDE_UI_CONTAINER_WIDTH_DP);
        when(mSideUiStateProvider.getCurrentSideUiSpecs())
                .thenReturn(new SideUiSpecs(widthPx, /* rightContainerWidth= */ 0));
        ProfileSharedPreferences.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                .writeBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, true);
        mMediator.beginInput(createEmptySession());
        mMediator.propagateOmniboxSessionStateChange(/* isActive= */ true);
        assertEquals(true, mListModel.get(SuggestionListProperties.APPLY_MARGIN_FOR_LEFT_SIDE_BAR));
        assertEquals(widthPx, mListModel.get(SuggestionListProperties.LEFT_SIDE_BAR_MARGIN_PX));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void
            propagateOmniboxSessionStateChange_verticalTabsEnabledAndMainBrowser_railCollapsed() {
        when(mUiOverrides.isMainBrowserOmnibox()).thenReturn(true);
        int collapsedWidthPx =
                ViewUtils.dpToPx(mContext, VerticalTabUtils.SIDE_UI_CONTAINER_COLLAPSED_WIDTH_DP);
        when(mSideUiStateProvider.getCurrentSideUiSpecs())
                .thenReturn(new SideUiSpecs(collapsedWidthPx, /* rightContainerWidth= */ 0));
        ProfileSharedPreferences.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                .writeBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, true);
        mMediator.beginInput(createEmptySession());
        mMediator.propagateOmniboxSessionStateChange(/* isActive= */ true);
        assertEquals(true, mListModel.get(SuggestionListProperties.APPLY_MARGIN_FOR_LEFT_SIDE_BAR));
        assertEquals(
                collapsedWidthPx, mListModel.get(SuggestionListProperties.LEFT_SIDE_BAR_MARGIN_PX));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void sideUiStateProviderAvailableAfterInitialization() {
        LocationBarEmbedderUiOverrides uiOverrides = new LocationBarEmbedderUiOverrides();
        uiOverrides.setIsMainBrowserOmnibox();
        // Provider is initially null when mediator is constructed (e.g. on new window startup).
        ProfileSharedPreferences.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                .writeBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, true);

        PropertyModel listModel =
                new PropertyModel.Builder(SuggestionListProperties.ALL_KEYS)
                        .with(SuggestionListProperties.SUGGESTION_MODELS, new ModelList())
                        .build();
        AutocompleteMediator mediator =
                new AutocompleteMediator(
                        mContext,
                        mResourceProvider,
                        mAutocompleteDelegate,
                        mTextStateProvider,
                        listModel,
                        new Handler(),
                        () -> mModalDialogManager,
                        null,
                        null,
                        mLocationBarDataProvider,
                        tabGroupId -> {},
                        url -> false,
                        mOmniboxActionDelegate,
                        mActivityLifecycleDispatcher,
                        mEmbedder,
                        mWindowAndroid,
                        mDeferredImeCallback,
                        mFuseboxCoordinator,
                        uiOverrides,
                        mUrlTextWrappingSupplier);

        assertFalse(listModel.get(SuggestionListProperties.APPLY_MARGIN_FOR_LEFT_SIDE_BAR));
        assertEquals(0, listModel.get(SuggestionListProperties.LEFT_SIDE_BAR_MARGIN_PX));

        // SideUiStateProvider becomes available later.
        int widthPx = ViewUtils.dpToPx(mContext, VerticalTabUtils.SIDE_UI_CONTAINER_WIDTH_DP);
        when(mSideUiStateProvider.getCurrentSideUiSpecs())
                .thenReturn(new SideUiSpecs(widthPx, /* rightContainerWidth= */ 0));
        uiOverrides.setSideUiStateProvider(mSideUiStateProvider);

        assertTrue(listModel.get(SuggestionListProperties.APPLY_MARGIN_FOR_LEFT_SIDE_BAR));
        assertEquals(widthPx, listModel.get(SuggestionListProperties.LEFT_SIDE_BAR_MARGIN_PX));
        mediator.destroy();
    }

    @Test
    public void testStateTransitionToEnabled_triggersSuggestions() {
        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        FuseboxSessionState session = createSession(url, title, pageClassification);

        session.getAutocompleteInput()
                .setAutocompleteState(AutocompleteState.STANDBY)
                .setUserText("query")
                .setInitialUserText("example.com");

        mMediator.beginInput(session);

        verify(mAutocompleteController, never()).start(any(), any(), anyInt(), anyBoolean());
        verify(mAutocompleteController, never()).startZeroSuggest(any(), any());

        session.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mAutocompleteController)
                .start(any(), mAutocompleteInputCaptor.capture(), anyInt(), anyBoolean());
        assertEquals("query", mAutocompleteInputCaptor.getValue().getUserText());
    }

    @Test
    public void testStateTransitionToStandby_stopsAutocomplete() {
        GURL url = JUnitTestGURLs.BLUE_1;
        String title = "Title";
        @PageClassification int pageClassification = PageClassification.BLANK;
        FuseboxSessionState session = createSession(url, title, pageClassification);

        session.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
        mMediator.beginInput(session);

        session.getAutocompleteInput().setAutocompleteState(AutocompleteState.STANDBY);

        verify(mAutocompleteController).stop(AutocompleteStopReason.CLOBBERED);
    }

    @Test
    public void testApplyVerticalSpacing() {
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        FuseboxSessionState session = createSession(AutocompleteRequestType.AI_MODE, SAMPLE_QUERY);
        mMediator.beginInput(session);

        mMediator.onSuggestionsReceived(createAutocompleteResult(), /* isFinal= */ true);
        assertFalse(mListModel.get(SuggestionListProperties.APPLY_VERTICAL_PADDING));

        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.TOOLBAR);
        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        mMediator.onSuggestionsReceived(createAutocompleteResult(), /* isFinal= */ true);
        assertTrue(mListModel.get(SuggestionListProperties.APPLY_VERTICAL_PADDING));

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.onSuggestionsReceived(createAutocompleteResult(), /* isFinal= */ true);
        assertTrue(mListModel.get(SuggestionListProperties.APPLY_VERTICAL_PADDING));

        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mMediator.onSuggestionsReceived(createAutocompleteResult(), /* isFinal= */ true);
        assertTrue(mListModel.get(SuggestionListProperties.APPLY_VERTICAL_PADDING));
    }

    @Test
    public void onInputChanged_aimInIncognito_cancelsRequestsAndRendersEmpty() {
        // Non-Incognito OTR (isIncognitoBranded() defaults to false) also suppresses AIM
        // autocomplete.
        doReturn(true).when(mLocationBarDataProvider).isOffTheRecord();
        FuseboxSessionState session = createSession(AutocompleteRequestType.AI_MODE, SAMPLE_QUERY);
        mMediator.beginInput(session);

        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        assertEquals(mSuggestionsList.size(), mSuggestionModels.size());

        session.getAutocompleteInput().setUserText("new query");
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        verify(mAutocompleteController, never()).start(any(), any(), anyInt(), anyBoolean());
        verify(mAutocompleteController, atLeastOnce()).stop(AutocompleteStopReason.CLOBBERED);
        assertEquals(0, mSuggestionModels.size());
    }

    @Test
    public void beginInput_aimInIncognito_doesNotTriggerZeroSuggest() {
        doReturn(true).when(mLocationBarDataProvider).isOffTheRecord();
        FuseboxSessionState session = createSession(AutocompleteRequestType.AI_MODE, "");
        mMediator.beginInput(session);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        verify(mAutocompleteController, never()).startZeroSuggest(any(), any());
        verify(mAutocompleteController, never()).start(any(), any(), anyInt(), anyBoolean());
        assertEquals(0, mSuggestionModels.size());
    }

    @Test
    public void requestTypeChange_toAimInIncognito_clearsSuggestions() {
        doReturn(true).when(mLocationBarDataProvider).isOffTheRecord();
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);

        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        assertEquals(mSuggestionsList.size(), mSuggestionModels.size());

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        verify(mAutocompleteController, never()).start(any(), any(), anyInt(), anyBoolean());
        verify(mAutocompleteController, atLeastOnce()).stop(AutocompleteStopReason.CLOBBERED);
        assertEquals(0, mSuggestionModels.size());
    }

    @Test
    public void onInputChanged_aimNonIncognito_triggersAutocomplete() {
        doReturn(false).when(mLocationBarDataProvider).isOffTheRecord();
        FuseboxSessionState session = createSession(AutocompleteRequestType.AI_MODE, SAMPLE_QUERY);
        mMediator.beginInput(session);

        session.getAutocompleteInput().setUserText("aim search query");
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        verify(mAutocompleteController)
                .start(any(), mAutocompleteInputCaptor.capture(), anyInt(), anyBoolean());
        assertEquals("aim search query", mAutocompleteInputCaptor.getValue().getUserText());
    }

    @Test
    public void beginInput_aimNonIncognito_triggersZeroSuggest() {
        doReturn(false).when(mLocationBarDataProvider).isOffTheRecord();
        FuseboxSessionState session = createSession(AutocompleteRequestType.AI_MODE, "");
        mMediator.beginInput(session);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        verify(mAutocompleteController).startZeroSuggest(any(), any());
    }

    @Test
    public void onInputChanged_nonAimIncognito_triggersAutocomplete() {
        FuseboxSessionState session = createSession(AutocompleteRequestType.SEARCH, SAMPLE_QUERY);
        mMediator.beginInput(session);

        session.getAutocompleteInput().setUserText("incognito search query");
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        verify(mAutocompleteController)
                .start(any(), mAutocompleteInputCaptor.capture(), anyInt(), anyBoolean());
        assertEquals("incognito search query", mAutocompleteInputCaptor.getValue().getUserText());
    }

    @Test
    public void onOmniboxActionClicked_executesActionAndFinishesInteractionWhenHandled() {
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        SiteSearchAction siteSearchAction =
                new SiteSearchAction(
                        /* nativeInstance= */ 1,
                        "hint",
                        "accessibility",
                        "keyword",
                        StarterPackId.TABS);
        mMediator.onOmniboxActionClicked(mSuggestionsList.get(0), siteSearchAction, 0);
        verify(mOmniboxActionDelegate)
                .setSiteSearchData(
                        new SiteSearchData(
                                "keyword",
                                "hint",
                                /* enteredViaSpace= */ false,
                                StarterPackId.TABS));
        verify(mAutocompleteDelegate, never()).clearOmniboxFocus();

        OmniboxPedal pedalAction =
                new OmniboxPedal(
                        /* nativeInstance= */ 2,
                        "hint",
                        "accessibility",
                        OmniboxPedalId.LAUNCH_INCOGNITO);
        mMediator.onOmniboxActionClicked(mSuggestionsList.get(0), pedalAction, 0);
        verify(mOmniboxActionDelegate).openIncognitoTab();
        verify(mAutocompleteDelegate).clearOmniboxFocus();
    }

    @Test
    public void getDefaultMatch_returnsNullWhenEmptyOrMissing() {
        assertNull(mMediator.getDefaultMatch());
        assertNull(mMediator.getSuggestionAtForTest(0));

        mMediator.beginInput(createEmptySession());
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        assertEquals(mSuggestionsList.get(0), mMediator.getDefaultMatch());
        assertNull(mMediator.getSuggestionAtForTest(-1));
        assertNull(mMediator.getSuggestionAtForTest(mSuggestionsList.size()));
    }

    @Test
    public void onOmniboxActionClicked_stalePositionDoesNotCrash() {
        mMediator.beginInput(createEmptySession());
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        OmniboxPedal pedalAction =
                new OmniboxPedal(
                        /* nativeInstance= */ 2,
                        "hint",
                        "accessibility",
                        OmniboxPedalId.LAUNCH_INCOGNITO);
        mMediator.onOmniboxActionClicked(
                mSuggestionsList.get(0), pedalAction, mSuggestionsList.size() + 1);
        verify(mOmniboxActionDelegate).openIncognitoTab();
        verify(mAutocompleteDelegate).clearOmniboxFocus();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void constructor_preloadsDialerAsynchronouslyWhenStartupOptimizationsEnabled() {
        OmniboxActionFactory.setDialerAvailableForTesting(null);
        registerDialerActivity();
        AutocompleteMediator mediator = createMediator();
        assertFalse(OmniboxActionFactory.isDialerAvailable());

        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(OmniboxActionFactory.isDialerAvailable());
        mediator.destroy();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void constructor_queriesDialerSynchronouslyWhenStartupOptimizationsDisabled() {
        OmniboxActionFactory.setDialerAvailableForTesting(null);
        registerDialerActivity();
        AutocompleteMediator mediator = createMediator();
        assertTrue(OmniboxActionFactory.isDialerAvailable());
        mediator.destroy();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.MOBILE_CONTEXTUAL_SUGGESTIONS)
    public void onOmniboxActionClicked_openLens_attachesCurrentTabWhenFeatureEnabled() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mMediator.beginInput(createEmptySession());
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        doReturn(true)
                .when(mFuseboxCoordinator)
                .attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_ASK_SHORTCUT,
                        AiModeActivationSource.CONTEXTUAL_ASK_SHORTCUT);

        OmniboxLensOverlayAction action =
                new OmniboxLensOverlayAction(/* nativeInstance= */ 1, "Ask", "Ask about page");
        mMediator.onOmniboxActionClicked(mSuggestionsList.get(0), action, 0);

        verify(mAutocompleteController, never())
                .onSuggestionSelected(
                        any(), any(), anyInt(), anyInt(), any(), anyInt(), anyLong(), anyInt(),
                        any());
        verify(mFuseboxCoordinator)
                .attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_ASK_SHORTCUT,
                        AiModeActivationSource.CONTEXTUAL_ASK_SHORTCUT);
        verify(mOmniboxActionDelegate, never()).openLensOverlay();
        verify(mAutocompleteDelegate, never()).clearOmniboxFocus();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.MOBILE_CONTEXTUAL_SUGGESTIONS)
    public void onOmniboxActionClicked_openLens_fallsBackWhenAttachFails() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mMediator.beginInput(createEmptySession());
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        doReturn(false)
                .when(mFuseboxCoordinator)
                .attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_ASK_SHORTCUT,
                        AiModeActivationSource.CONTEXTUAL_ASK_SHORTCUT);

        OmniboxLensOverlayAction action =
                new OmniboxLensOverlayAction(/* nativeInstance= */ 1, "Ask", "Ask about page");
        mMediator.onOmniboxActionClicked(mSuggestionsList.get(0), action, 0);

        verify(mAutocompleteController)
                .onSuggestionSelected(
                        any(),
                        eq(mSuggestionsList.get(0)),
                        eq(0),
                        eq(action.disposition),
                        eq(PAGE_URL),
                        eq(PageClassification.BLANK),
                        anyLong(),
                        anyInt(),
                        eq(action));
        verify(mFuseboxCoordinator)
                .attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_ASK_SHORTCUT,
                        AiModeActivationSource.CONTEXTUAL_ASK_SHORTCUT);
        verify(mOmniboxActionDelegate).openLensOverlay();
        verify(mAutocompleteDelegate).clearOmniboxFocus();
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.MOBILE_CONTEXTUAL_SUGGESTIONS)
    public void onOmniboxActionClicked_openLens_fallsBackWhenFeatureDisabled() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mMediator.beginInput(createEmptySession());
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);

        OmniboxLensOverlayAction action =
                new OmniboxLensOverlayAction(/* nativeInstance= */ 1, "Ask", "Ask about page");
        mMediator.onOmniboxActionClicked(mSuggestionsList.get(0), action, 0);

        verify(mFuseboxCoordinator, never()).attachCurrentTab(anyInt(), anyInt());
        verify(mOmniboxActionDelegate).openLensOverlay();
        verify(mAutocompleteDelegate).clearOmniboxFocus();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.MOBILE_CONTEXTUAL_SUGGESTIONS)
    public void onSuggestionClicked_contextualFulfillment_attachesTabAndLoadsAimUrl() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        var session = createEmptySession();
        mMediator.beginInput(session);
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        doAnswer(
                        inv -> {
                            session.getAutocompleteInput()
                                    .setRequestType(AutocompleteRequestType.AI_MODE);
                            return true;
                        })
                .when(mFuseboxCoordinator)
                .attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_SUGGESTION,
                        AiModeActivationSource.CONTEXTUAL_SUGGESTION);

        GURL fulfillmentUrl = new GURL("https://www.google.com/search?q=context");
        GURL aimUrl = new GURL("https://www.google.com/search?q=context&udm=50");
        OmniboxContextualSearchFulfillmentAction action =
                new OmniboxContextualSearchFulfillmentAction(
                        /* nativeInstance= */ 1, "Summarize", "Summarize", fulfillmentUrl);
        AutocompleteMatch match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setUrl(fulfillmentUrl)
                        .setTakeoverAction(action)
                        .build();

        mMediator.onSuggestionClicked(match, 0, fulfillmentUrl, 0);

        verify(mAutocompleteController)
                .onSuggestionSelected(
                        any(),
                        eq(match),
                        eq(0),
                        eq(action.disposition),
                        eq(PAGE_URL),
                        eq(PageClassification.BLANK),
                        anyLong(),
                        anyInt(),
                        eq(action));
        verify(mFuseboxCoordinator)
                .attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_SUGGESTION,
                        AiModeActivationSource.CONTEXTUAL_SUGGESTION);
        verify(mOmniboxActionDelegate, never()).issueContextualSearchQuery(any());
        verify(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(eq(fulfillmentUrl), mUrlCallbackCaptor.capture());
        verify(mAutocompleteDelegate, never()).loadUrl(any());

        mUrlCallbackCaptor.getValue().onResult(aimUrl);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(aimUrl.getSpec(), mOmniboxLoadUrlParamsCaptor.getValue().url);
        ShadowLooper.runUiThreadTasks();
        verify(mAutocompleteDelegate).clearOmniboxFocus();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.MOBILE_CONTEXTUAL_SUGGESTIONS)
    public void onSuggestionClicked_contextualFulfillment_ignoresCallbackAfterSessionEnded() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        var session = createEmptySession();
        mMediator.beginInput(session);
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        doAnswer(
                        inv -> {
                            session.getAutocompleteInput()
                                    .setRequestType(AutocompleteRequestType.AI_MODE);
                            return true;
                        })
                .when(mFuseboxCoordinator)
                .attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_SUGGESTION,
                        AiModeActivationSource.CONTEXTUAL_SUGGESTION);

        GURL fulfillmentUrl = new GURL("https://www.google.com/search?q=context");
        GURL aimUrl = new GURL("https://www.google.com/search?q=context&udm=50");
        OmniboxContextualSearchFulfillmentAction action =
                new OmniboxContextualSearchFulfillmentAction(
                        /* nativeInstance= */ 1, "Summarize", "Summarize", fulfillmentUrl);
        AutocompleteMatch match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setUrl(fulfillmentUrl)
                        .setTakeoverAction(action)
                        .build();

        mMediator.onSuggestionClicked(match, 0, fulfillmentUrl, 0);
        verify(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(eq(fulfillmentUrl), mUrlCallbackCaptor.capture());

        mMediator.endInput();
        mUrlCallbackCaptor.getValue().onResult(aimUrl);
        ShadowLooper.runUiThreadTasks();

        verify(mAutocompleteDelegate, never()).loadUrl(any());
        verify(mAutocompleteDelegate, never()).clearOmniboxFocus();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.MOBILE_CONTEXTUAL_SUGGESTIONS)
    public void onSuggestionClicked_contextualFulfillment_fallsBackWhenAimUrlEmptyInSameSession() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        var session = createEmptySession();
        mMediator.beginInput(session);
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        doAnswer(
                        inv -> {
                            session.getAutocompleteInput()
                                    .setRequestType(AutocompleteRequestType.AI_MODE);
                            return true;
                        })
                .when(mFuseboxCoordinator)
                .attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_SUGGESTION,
                        AiModeActivationSource.CONTEXTUAL_SUGGESTION);

        GURL fulfillmentUrl = new GURL("https://www.google.com/search?q=context");
        OmniboxContextualSearchFulfillmentAction action =
                new OmniboxContextualSearchFulfillmentAction(
                        /* nativeInstance= */ 1, "Summarize", "Summarize", fulfillmentUrl);
        AutocompleteMatch match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setUrl(fulfillmentUrl)
                        .setTakeoverAction(action)
                        .build();

        mMediator.onSuggestionClicked(match, 0, fulfillmentUrl, 0);
        verify(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(eq(fulfillmentUrl), mUrlCallbackCaptor.capture());

        mUrlCallbackCaptor.getValue().onResult(GURL.emptyGURL());

        verify(mAutocompleteDelegate, never()).loadUrl(any());
        verify(mOmniboxActionDelegate).issueContextualSearchQuery(fulfillmentUrl);
        verify(mAutocompleteDelegate).clearOmniboxFocus();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.MOBILE_CONTEXTUAL_SUGGESTIONS)
    public void onSuggestionClicked_contextualFulfillment_ignoresSupersededEmptyCallback() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        var session = createEmptySession();
        mMediator.beginInput(session);
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        doAnswer(
                        inv -> {
                            session.getAutocompleteInput()
                                    .setRequestType(AutocompleteRequestType.AI_MODE);
                            return true;
                        })
                .when(mFuseboxCoordinator)
                .attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_SUGGESTION,
                        AiModeActivationSource.CONTEXTUAL_SUGGESTION);

        GURL firstUrl = new GURL("https://www.google.com/search?q=first");
        GURL secondUrl = new GURL("https://www.google.com/search?q=second");
        OmniboxContextualSearchFulfillmentAction firstAction =
                new OmniboxContextualSearchFulfillmentAction(
                        /* nativeInstance= */ 1, "First", "First", firstUrl);
        AutocompleteMatch firstMatch =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setUrl(firstUrl)
                        .setTakeoverAction(firstAction)
                        .build();
        OmniboxContextualSearchFulfillmentAction secondAction =
                new OmniboxContextualSearchFulfillmentAction(
                        /* nativeInstance= */ 2, "Second", "Second", secondUrl);
        AutocompleteMatch secondMatch =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setUrl(secondUrl)
                        .setTakeoverAction(secondAction)
                        .build();

        mMediator.onSuggestionClicked(firstMatch, 0, firstUrl, 0);
        mMediator.onSuggestionClicked(secondMatch, 1, secondUrl, 0);
        verify(mComposeboxQueryControllerBridge, times(2))
                .getAimUrlFromInputState(any(), mUrlCallbackCaptor.capture());

        // The first request's callback receives an empty GURL after being superseded; it must be
        // ignored so it neither falls back to issueContextualSearchQuery nor finishes interaction.
        mUrlCallbackCaptor.getAllValues().get(0).onResult(GURL.emptyGURL());

        verify(mOmniboxActionDelegate, never()).issueContextualSearchQuery(any());
        verify(mAutocompleteDelegate, never()).loadUrl(any());
        verify(mAutocompleteDelegate, never()).clearOmniboxFocus();
    }

    @Test
    public void onSuggestionClicked_emptyAimUrl_doesNotLoadUrlOrRecordNavigation() {
        var session = createSession(AutocompleteRequestType.AI_MODE);
        mMediator.beginInput(session);
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);

        AutocompleteMatch match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setUrl(JUnitTestGURLs.BLUE_1)
                        .build();
        mMediator.onSuggestionClicked(match, 0, JUnitTestGURLs.BLUE_1, 0);
        verify(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(eq(JUnitTestGURLs.BLUE_1), mUrlCallbackCaptor.capture());

        mUrlCallbackCaptor.getValue().onResult(GURL.emptyGURL());

        verify(mAutocompleteDelegate, never()).loadUrl(any());
        mMediator.endInput();
        verify(mFuseboxCoordinator).notifyOmniboxSessionEnded(/* userDidNavigate= */ eq(false));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.MOBILE_CONTEXTUAL_SUGGESTIONS)
    public void onSuggestionClicked_contextualFulfillment_fallsBackWhenAttachFails() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mMediator.beginInput(createEmptySession());
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);
        doReturn(false)
                .when(mFuseboxCoordinator)
                .attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_SUGGESTION,
                        AiModeActivationSource.CONTEXTUAL_SUGGESTION);

        GURL fulfillmentUrl = new GURL("https://www.google.com/search?q=context");
        OmniboxContextualSearchFulfillmentAction action =
                new OmniboxContextualSearchFulfillmentAction(
                        /* nativeInstance= */ 1, "Summarize", "Summarize", fulfillmentUrl);
        AutocompleteMatch match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setUrl(fulfillmentUrl)
                        .setTakeoverAction(action)
                        .build();

        mMediator.onSuggestionClicked(match, 0, fulfillmentUrl, 0);

        verify(mAutocompleteController)
                .onSuggestionSelected(
                        any(),
                        eq(match),
                        eq(0),
                        eq(action.disposition),
                        eq(PAGE_URL),
                        eq(PageClassification.BLANK),
                        anyLong(),
                        anyInt(),
                        eq(action));
        verify(mFuseboxCoordinator)
                .attachCurrentTab(
                        FuseboxAttachmentButtonType.CONTEXTUAL_SUGGESTION,
                        AiModeActivationSource.CONTEXTUAL_SUGGESTION);
        verify(mOmniboxActionDelegate).issueContextualSearchQuery(fulfillmentUrl);
        verify(mAutocompleteDelegate).clearOmniboxFocus();
        verify(mComposeboxQueryControllerBridge, never()).getAimUrlFromInputState(any(), any());
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.MOBILE_CONTEXTUAL_SUGGESTIONS)
    public void onSuggestionClicked_contextualFulfillment_fallsBackWhenFeatureDisabled() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mMediator.beginInput(createEmptySession());
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);

        GURL fulfillmentUrl = new GURL("https://www.google.com/search?q=context");
        OmniboxContextualSearchFulfillmentAction action =
                new OmniboxContextualSearchFulfillmentAction(
                        /* nativeInstance= */ 1, "Summarize", "Summarize", fulfillmentUrl);
        AutocompleteMatch match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setUrl(fulfillmentUrl)
                        .setTakeoverAction(action)
                        .build();

        mMediator.onSuggestionClicked(match, 0, fulfillmentUrl, 0);

        verify(mFuseboxCoordinator, never()).attachCurrentTab(anyInt(), anyInt());
        verify(mOmniboxActionDelegate).issueContextualSearchQuery(fulfillmentUrl);
        verify(mAutocompleteDelegate).clearOmniboxFocus();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.MOBILE_CONTEXTUAL_SUGGESTIONS + ":arm/mvt_ablation")
    public void onSuggestionClicked_contextualFulfillment_fallsBackInMvtAblationArm() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ false);
        mMediator.beginInput(createEmptySession());
        mMediator.onSuggestionsReceived(mAutocompleteResult, /* isFinal= */ true);

        GURL fulfillmentUrl = new GURL("https://www.google.com/search?q=context");
        OmniboxContextualSearchFulfillmentAction action =
                new OmniboxContextualSearchFulfillmentAction(
                        /* nativeInstance= */ 1, "Summarize", "Summarize", fulfillmentUrl);
        AutocompleteMatch match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setUrl(fulfillmentUrl)
                        .setTakeoverAction(action)
                        .build();

        mMediator.onSuggestionClicked(match, 0, fulfillmentUrl, 0);

        verify(mFuseboxCoordinator, never()).attachCurrentTab(anyInt(), anyInt());
        verify(mOmniboxActionDelegate).issueContextualSearchQuery(fulfillmentUrl);
        verify(mAutocompleteDelegate).clearOmniboxFocus();
    }

    private void verifyOnTopResumedActivityChangedIgnored(String manufacturer) {
        ShadowBuild.setManufacturer(manufacturer);
        mListModel.set(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED, true);

        var session = createEmptySession();
        mMediator.beginInput(session);
        verify(mAutocompleteController).addOnSuggestionsReceivedListener(mMediator);

        clearInvocations(mAutocompleteController);
        mMediator.onTopResumedActivityChanged(/* isTopResumedActivity= */ false);

        verify(mAutocompleteController, never()).stop(anyInt());
        verify(mAutocompleteController, never()).removeOnSuggestionsReceivedListener(any());
        assertTrue(mListModel.get(SuggestionListProperties.ACTIVITY_WINDOW_FOCUSED));
    }

    private void verifyInstallsWhenWindowUnfocusedAtCreation(String manufacturer) {
        ShadowBuild.setManufacturer(manufacturer);
        var controller = Robolectric.buildActivity(Activity.class).setup();
        controller.windowFocusChanged(false);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        doReturn(new WeakReference<>(controller.get())).when(mWindowAndroid).getActivity();

        AutocompleteMediator mediator = createMediator();
        var session = createEmptySession();
        mediator.beginInput(session);

        verify(mAutocompleteController).addOnSuggestionsReceivedListener(mediator);
        mediator.destroy();
    }

    @Test
    public void loadUrlForOmniboxMatch_detachedSearchMatch_attachesSearchInitiator() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));
        AutocompleteMatch match =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setTransition(PageTransition.GENERATED | PageTransition.FROM_ADDRESS_BAR)
                        .setUrl(JUnitTestGURLs.SEARCH_URL)
                        .build();
        assertEquals(0L, match.getNativeObjectRef());

        loadUrlForOmniboxMatch(match, JUnitTestGURLs.SEARCH_URL);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE),
                mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
    }

    @Test
    public void loadUrlForOmniboxMatch_typedUrl_attachesDirectUrlInitiator() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));
        AutocompleteMatch match =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .setTransition(PageTransition.TYPED)
                        .setUrl(JUnitTestGURLs.URL_1)
                        .build();

        loadUrlForOmniboxMatch(match, JUnitTestGURLs.URL_1);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_DIRECT_URL_INPUT),
                mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
    }

    @Test
    public void loadUrlForOmniboxMatch_pastedUrl_preservesDirectUrlInitiator() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));
        doReturn(true).when(mTextStateProvider).wasLastEditPaste();
        AutocompleteMatch match =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .setTransition(PageTransition.TYPED)
                        .setUrl(JUnitTestGURLs.URL_1)
                        .build();

        loadUrlForOmniboxMatch(match, JUnitTestGURLs.URL_1);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(PageTransition.LINK, mOmniboxLoadUrlParamsCaptor.getValue().transitionType);
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_DIRECT_URL_INPUT),
                mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
    }

    @Test
    public void loadUrlForOmniboxMatch_nonTypedNonGenerated_leavesInitiatorNull() {
        mMediator.beginInput(createSession(AutocompleteRequestType.SEARCH));
        AutocompleteMatch match =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.BOOKMARK_TITLE)
                        .setTransition(PageTransition.AUTO_BOOKMARK)
                        .setUrl(JUnitTestGURLs.URL_1)
                        .build();

        loadUrlForOmniboxMatch(match, JUnitTestGURLs.URL_1);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertNull(mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
    }

    @Test
    public void loadUrlForOmniboxMatch_aimAsyncTextQuery_attachesAimInitiator() {
        FuseboxSessionState session = createSession(AutocompleteRequestType.AI_MODE);
        mMediator.beginInput(session);
        AutocompleteMatch match =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .setTransition(PageTransition.TYPED)
                        .setUrl(JUnitTestGURLs.RED_1)
                        .build();
        assertEquals(0L, match.getNativeObjectRef());

        loadUrlForOmniboxMatch(match, JUnitTestGURLs.RED_1);
        verify(mComposeboxQueryControllerBridge)
                .getAimUrlFromInputState(any(), mUrlCallbackCaptor.capture());

        // Verify the initiator was resolved upfront even if the request type changes before the
        // async callback completes.
        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);
        mUrlCallbackCaptor.getValue().onResult(JUnitTestGURLs.BLUE_1);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(JUnitTestGURLs.BLUE_1.getSpec(), mOmniboxLoadUrlParamsCaptor.getValue().url);
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_AI_MODE),
                mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
    }

    @Test
    public void loadUrlForOmniboxMatch_aimWithoutBridge_fallsBackToMatchTransition() {
        FuseboxSessionState session = createSession(AutocompleteRequestType.AI_MODE);
        doReturn(null).when(session).getComposeboxQueryControllerBridge();
        mMediator.beginInput(session);
        AutocompleteMatch match =
                new AutocompleteMatchBuilder(OmniboxSuggestionType.URL_WHAT_YOU_TYPED)
                        .setTransition(
                                PageTransition.TYPED
                                        | PageTransition.FROM_ADDRESS_BAR
                                        | PageTransition.SERVER_REDIRECT)
                        .setUrl(JUnitTestGURLs.URL_1)
                        .build();

        loadUrlForOmniboxMatch(match, JUnitTestGURLs.URL_1);

        verify(mAutocompleteDelegate).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(JUnitTestGURLs.URL_1.getSpec(), mOmniboxLoadUrlParamsCaptor.getValue().url);
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_DIRECT_URL_INPUT),
                mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
    }

    private static void registerDialerActivity() {
        ShadowPackageManager shadowPackageManager =
                Shadows.shadowOf(RuntimeEnvironment.getApplication().getPackageManager());
        shadowPackageManager.addActivityIfNotPresent(DIALER_ACTIVITY);
        shadowPackageManager.addIntentFilterForActivity(
                DIALER_ACTIVITY, new IntentFilter(Intent.ACTION_DIAL));
    }
}
