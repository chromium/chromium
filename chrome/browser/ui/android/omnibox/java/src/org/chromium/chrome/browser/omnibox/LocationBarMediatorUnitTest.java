// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.nullable;
import static org.mockito.Mockito.atLeast;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.animation.ObjectAnimator;
import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.os.Build;
import android.util.Property;
import android.view.ContextThemeWrapper;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;
import android.view.Window;
import android.widget.TextView;

import androidx.test.core.app.ApplicationProvider;

import org.jni_zero.JniUniquePtr;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.MockitoAnnotations;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;
import org.robolectric.config.ConfigurationRegistry;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.IntentUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.banners.AppMenuVerbiage;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.layouts.toolbar.ToolbarWidthConsumer;
import org.chromium.chrome.browser.lens.LensController;
import org.chromium.chrome.browser.lens.LensEntryPoint;
import org.chromium.chrome.browser.lens.LensQueryParams;
import org.chromium.chrome.browser.omnibox.LocationBarDataProvider.AppInstallState;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics.ImeActionKeyDownResult;
import org.chromium.chrome.browser.omnibox.OmniboxPrerender.NativeOmniboxPrerender;
import org.chromium.chrome.browser.omnibox.OmniboxPrerender.Natives;
import org.chromium.chrome.browser.omnibox.SearchEngineService.SearchEngineNameObserver;
import org.chromium.chrome.browser.omnibox.UrlBar.ScrollType;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridgeJni;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.PopupState;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentModelList;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxCoordinator;
import org.chromium.chrome.browser.omnibox.geo.GeolocationHeader;
import org.chromium.chrome.browser.omnibox.status.StatusCoordinator;
import org.chromium.chrome.browser.omnibox.status.StatusProperties.StatusIconResource;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteController;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteCoordinator;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteCoordinator.NavigationTarget;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxAnimator;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxLoadUrlParams;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsContainer;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsDropdown;
import org.chromium.chrome.browser.omnibox.suggestions.SelectionController.TraversalMode;
import org.chromium.chrome.browser.omnibox.suggestions.SiteSearchActivationSource;
import org.chromium.chrome.browser.omnibox.voice.VoiceRecognitionHandler;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.prefetch.settings.PreloadPagesSettingsBridge;
import org.chromium.chrome.browser.prefetch.settings.PreloadPagesSettingsBridgeJni;
import org.chromium.chrome.browser.prefetch.settings.PreloadPagesState;
import org.chromium.chrome.browser.preloading.PreloadingFeatureMap;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.chrome.browser.util.BrowserUiUtils;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.browser_ui.accessibility.PageZoomIndicatorCoordinator;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.widget.chips.ChipView;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler.BackPressResult;
import org.chromium.components.contextual_search.InputState;
import org.chromium.components.contextual_search.InputStateBuilder;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteInput.AutocompleteState;
import org.chromium.components.omnibox.AutocompleteInput.DisplayState;
import org.chromium.components.omnibox.AutocompleteInput.SiteSearchData;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.AutocompleteMatchBuilder;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.components.omnibox.OmniboxSuggestionType;
import org.chromium.components.omnibox.TextSelection;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.AiModeButtonUiConfig;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.security_state.ConnectionSecurityLevel;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.webapps.AddToHomescreenCoordinator;
import org.chromium.components.webapps.AppBannerManager;
import org.chromium.components.webapps.AppBannerManagerJni;
import org.chromium.content_public.browser.WebContents;
import org.chromium.omnibox.mojom.NavigationPredictor;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for LocationBarMediator. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(
        shadows = {LocationBarMediatorUnitTest.ObjectAnimatorShadow.class},
        qualifiers = "w1000dp")
@DisableFeatures({OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_ENTER_KEY_DOWN})
@SuppressWarnings("DoNotMock") // TODO(567604165): Remove mocking of Views / Activities
public class LocationBarMediatorUnitTest {

    @Implements(ObjectAnimator.class)
    static class ObjectAnimatorShadow {
        private static ObjectAnimator sUrlAnimator;

        @Implementation
        public static <T> ObjectAnimator ofFloat(
                T target, Property<T, Float> property, float... values) {
            return sUrlAnimator;
        }

        static void setUrlAnimator(ObjectAnimator objectAnimator) {
            sUrlAnimator = objectAnimator;
        }
    }

    private static final String TEST_URL = "http://www.example.org";
    private static final String TEST_USER_TEXT = "user query";
    private static final String TEST_INITIAL_USER_TEXT = "initial text";

    private static int sGeoHeaderPrimeCount;
    private static int sGeoHeaderStopCount;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule = new AccountManagerTestRule();

    @Mock private LocationBarLayout mLocationBarLayout;
    @Mock private LocationBarTablet mLocationBarTablet;
    @Mock private ViewGroup mLocationBarParent;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private LocationBarDataProvider mLocationBarDataProvider;
    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private LocationBarEmbedder mLocationBarEmbedder;
    @Mock private AutocompleteCoordinator mAutocompleteCoordinator;
    @Mock private UrlBarCoordinator mUrlCoordinator;
    @Mock private StatusCoordinator mStatusCoordinator;
    @Mock private Natives mPrerenderJni;
    @Mock private JniUniquePtr<NativeOmniboxPrerender> mNativeOmniboxPrerender;
    @Mock private TextView mView;
    @Mock private View mTabView;
    @Mock private KeyEvent mKeyEvent;
    @Mock private BackKeyBehaviorDelegate mOverrideBackKeyBehaviorDelegate;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ObjectAnimator mUrlAnimator;
    @Mock private View mRootView;
    @Mock private SearchEngineService mSearchEngineService;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private AddToHomescreenCoordinator mAddToHomescreenCoordinator;
    @Mock private PageZoomIndicatorCoordinator mPageZoomIndicatorCoordinator;
    @Mock private LocationBarFocusScrimHandler mScrimHandler;
    @Mock private LensController mLensController;
    @Mock private IdentityServicesProvider mIdentityServicesProvider;
    @Mock private IdentityManager mIdentityManager;
    @Mock private Profile mProfile;
    @Mock private PrefService mPrefService;
    @Mock private PrefChangeRegistrar mPrefChangeRegistrar;
    @Mock private PreloadPagesSettingsBridge.Natives mPreloadPagesSettingsJni;
    @Mock private OmniboxSuggestionsDropdownEmbedderImpl mEmbedderImpl;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private AppBannerManager mAppBannerManager;
    @Mock private AppBannerManager.Natives mAppBannerManagerJni;
    @Mock private NewTabPageDelegate mNewTabPageDelegate;
    @Mock private FuseboxCoordinator mFuseboxCoordinator;
    @Mock private FuseboxGuidedTourController mFuseboxGuidedTourController;
    @Mock private FuseboxAttachmentModelList mFuseboxAttachmentModelList;
    @Mock private AutocompleteController mAutocompleteController;
    @Mock private ComposeboxQueryControllerBridge mComposeboxBridge;
    @Mock private ComposeboxQueryControllerBridge.Natives mComposeboxBridgeJni;
    @Mock private OmniboxSuggestionsContainer mSuggestionsContainer;
    @Mock private VoiceRecognitionHandler mVoiceRecognitionHandler;
    @Mock private View mUrlBar;
    @Mock private View mDeleteButton;
    @Mock private ChipView mActivationChip;
    @Mock private View mFocusThief;
    @Mock private Activity mActivity;
    @Mock private Window mWindow;
    @Mock private AutocompleteMatch mAutocompleteMatch;
    @Mock private Tracker mTracker;
    @Mock private LocationBarNavigator mNavigator;
    @Mock private PreloadingFeatureMap mPreloadingFeatureMap;

    @Captor private ArgumentCaptor<OmniboxLoadUrlParams> mOmniboxLoadUrlParamsCaptor;
    @Captor private ArgumentCaptor<Callback<Boolean>> mOnInteractionCompletedCallbackCaptor;
    @Captor private ArgumentCaptor<UrlBarData> mUrlBarDataCaptor;
    @Captor private ArgumentCaptor<FuseboxSessionState> mFuseboxSessionStateCaptor;
    @Captor private ArgumentCaptor<Boolean> mBooleanCaptor;
    @Captor private ArgumentCaptor<SearchEngineNameObserver> mObserverCaptor;
    @Captor private ArgumentCaptor<Callback<Boolean>> mCallbackCaptor;
    @Captor private ArgumentCaptor<View.OnLayoutChangeListener> mOnLayoutChangeListenerCaptor;

    private OmniboxSuggestionsDropdown mDropdown;
    private View mMicButton;
    private View mNavigateButton;
    private View mPlusButton;
    private View mPlaceholder;
    private Callback<Boolean> mOnInteractionCompletedCallback;
    private Context mContext;
    private OmniboxResourceProvider mOmniboxResourceProvider;
    private final SettableMonotonicObservableSupplier<Profile> mProfileSupplier =
            ObservableSuppliers.createMonotonic();
    private LocationBarMediator mMediator;
    private LocationBarMediator mTabletMediator;
    private UrlBarData mUrlBarData;
    private boolean mIsToolbarMicEnabled;
    private LocationBarEmbedderUiOverrides mUiOverrides;
    private OneshotSupplierImpl<TemplateUrlService> mTemplateUrlServiceSupplier;
    private final SettableNonNullObservableSupplier<@FuseboxState Integer> mFuseboxStateSupplier =
            ObservableSuppliers.createNonNull(FuseboxState.EXPANDED);
    private final SettableNonNullObservableSupplier<@FuseboxLayoutMode Integer>
            mFuseboxLayoutModeSupplier =
                    ObservableSuppliers.createNonNull(FuseboxLayoutMode.TOOLBAR);
    private final SettableNonNullObservableSupplier<Boolean> mWindowHasFocusSupplier =
            ObservableSuppliers.createNonNull(true);
    private final SettableNonNullObservableSupplier<Boolean> mHasAttachmentsSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableMonotonicObservableSupplier<InputState> mInputStateSupplier =
            ObservableSuppliers.createMonotonic();
    private final UserDataHost mTabUserDataHost = new UserDataHost();
    private final FuseboxSessionState mSessionState = new FuseboxSessionState();
    private final SettableNonNullObservableSupplier<Boolean> mScrimVisibilitySupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean> mUrlTextWrappingSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNullableObservableSupplier<AiModeButtonUiConfig>
            mAiModeButtonUiConfigSupplier = ObservableSuppliers.createNullable();
    private final SettableNonNullObservableSupplier<StatusIconResource> mAiModeButtonIconSupplier =
            ObservableSuppliers.createNonNull(
                    new StatusIconResource(R.drawable.ic_search_spark_24dp, Resources.ID_NULL));
    private final OmniboxAnimator mOmniboxAnimator = new OmniboxAnimator(1.0f, 0);

    // Members capturing final state of the LocationBarLayout elements.
    private boolean mNavigateButtonIsVisible;
    private String mUrlTextWithAutocomplete = "";

    /**
     * Pre-warms Robolectric bytecode instrumentation and Mockito ByteBuddy dynamic mock generation
     * before any individual {@code @Test} method's 30-second timeout timer starts.
     *
     * <p>{@link BaseRobolectricTestRunner} wraps each individual test method (including its
     * {@code @Rule}s such as {@link MockitoRule} and {@code @Before setUp()}) in a 30-second {@code
     * BaseTimeLimitedStatement}. Because this test class declares ~58 {@code @Mock} fields spanning
     * deep Android View/Activity hierarchies and large Omnibox coordinators, the very first test
     * method to execute in the class (determined by JUnit's {@code MethodSorter.DEFAULT} hashCode
     * order, e.g. {@code testFinishUrlFocusChange_afterDestroy_isNoOp}) would otherwise absorb the
     * entire one-time per-class cold-start cost of {@code SandboxClassLoader.maybeInstrumentClass}
     * and {@code SubclassBytecodeGenerator.mockClass}. Under heavy multi-JVM shard contention or
     * code coverage instrumentation on CI bots, that cold-start initialization alone takes 18–37s
     * and causes the first test method to flakily fail with {@code TestTimedOutException: test
     * timed out after 30000 milliseconds} before its test body even runs, while all subsequent
     * tests in the class complete in ~150ms once the classes and ByteBuddy mock types are cached.
     *
     * <p>Do NOT remove this {@code @BeforeClass} method: running {@link
     * MockitoAnnotations#openMocks} and loading {@link LocationBarMediator} here executes the
     * one-time class instrumentation and ByteBuddy mock compilation under the shard-level timeout
     * rather than the first test method's 30-second per-test timeout, populating {@code
     * SandboxClassLoader} and Mockito's {@code TypeCachingBytecodeGenerator} cache ahead of Test
     * #1.
     */
    @BeforeClass
    public static void setUpClass() throws Exception {
        if (ConfigurationRegistry.instance == null) return;
        Class.forName(LocationBarMediator.class.getName());
        MockitoAnnotations.openMocks(new LocationBarMediatorUnitTest()).close();
    }

    @Before
    @SuppressWarnings("DirectInvocationOnMock")
    public void setUp() {
        // All lenient() mock actions below should be reevaluated at some point. There is a
        // likelihood some of these are not needed anymore. Infrequent actions should ideally
        // be moved to tests that actually need them.
        // The reason we use lenient() mocks is to suppress abundant "unused action on mock"
        // warnings being emitted any time each of the 140+ tests below is not using that
        // action.
        mOmniboxAnimator.setFloatValues(1.0f);
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mDropdown = new OmniboxSuggestionsDropdown(mContext, null);
        mMicButton = new View(mContext);
        mNavigateButton = new View(mContext);
        mPlusButton = new View(mContext);
        mPlaceholder = new View(mContext);
        mOmniboxResourceProvider =
                new OmniboxResourceProvider(mContext, BrandedColorScheme.APP_DEFAULT);

        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        lenient().when(mPrefService.createPrefChangeRegistrar()).thenReturn(mPrefChangeRegistrar);
        lenient().doReturn(mProfile).when(mProfile).getOriginalProfile();
        lenient().doReturn(true).when(mPrefService).getBoolean(Pref.SHOW_AI_MODE_OMNIBOX_BUTTON);

        AutocompleteController.setInstanceForTesting(mAutocompleteController);
        PreloadingFeatureMap.setInstanceForTesting(mPreloadingFeatureMap);
        ResettersForTesting.register(() -> PreloadingFeatureMap.setInstanceForTesting(null));
        TrackerFactory.setTrackerForTests(mTracker);
        ComposeboxQueryControllerBridge.setInstanceForTesting(mComposeboxBridge);
        ComposeboxQueryControllerBridgeJni.setInstanceForTesting(mComposeboxBridgeJni);
        lenient().doReturn(true).when(mComposeboxBridgeJni).isFuseboxEligibleForProfile(any());
        lenient().doReturn(mInputStateSupplier).when(mComposeboxBridge).getInputStateSupplier();

        mUrlBarData =
                UrlBarData.create(
                        /* url= */ null,
                        /* displayText= */ "text",
                        /* originStartIndex= */ 0,
                        /* originEndIndex= */ 0,
                        /* editingText= */ "text");
        lenient().doReturn(true).when(mSearchEngineService).shouldShowSearchEngineLogo();
        lenient().doReturn(true).when(mSearchEngineService).isDefaultSearchEngineGoogle();
        lenient().doReturn("Google").when(mSearchEngineService).getSearchEngineName();
        lenient()
                .doReturn(R.string.omnibox_empty_hint_with_dse_name)
                .when(mSearchEngineService)
                .getOmniboxHintStringRes();
        // Defaults to an eligible client: native only hands over a config when the AI Mode entry
        // point is permitted, so a non-null value is what "AIM eligible" looks like in Java.
        mAiModeButtonUiConfigSupplier.set(createTestAiModeButtonUiConfig());
        lenient()
                .doReturn(mAiModeButtonUiConfigSupplier)
                .when(mSearchEngineService)
                .getAiModeButtonUiConfigSupplier();
        lenient()
                .doReturn(mAiModeButtonIconSupplier)
                .when(mSearchEngineService)
                .getAiModeButtonIconSupplier();
        SearchEngineService.setInstanceForTesting(mSearchEngineService);
        lenient().doReturn(mUrlBarData).when(mLocationBarDataProvider).getUrlBarData();
        lenient()
                .doReturn(ChromeColors.getDefaultThemeColor(mContext, /* isIncognito= */ false))
                .when(mLocationBarDataProvider)
                .getPrimaryColor();
        lenient().doReturn(mTab).when(mLocationBarDataProvider).getTab();
        lenient().doReturn(true).when(mLocationBarDataProvider).hasTab();
        lenient().doReturn(mTabView).when(mTab).getView();
        lenient()
                .doReturn(PageClassification.OTHER)
                .when(mLocationBarDataProvider)
                .getPageClassification(anyBoolean());
        lenient().doReturn(mSessionState).when(mLocationBarDataProvider).getFuseboxSessionState();
        lenient()
                .doReturn(mNewTabPageDelegate)
                .when(mLocationBarDataProvider)
                .getNewTabPageDelegate();
        lenient().doReturn(JUnitTestGURLs.BLUE_1).when(mLocationBarDataProvider).getCurrentGurl();
        lenient().doReturn("").when(mLocationBarDataProvider).getTitle();
        lenient().doReturn(mWebContents).when(mTab).getWebContents();
        lenient().doReturn(JUnitTestGURLs.BLUE_1).when(mTab).getUrl();
        lenient().doReturn(mRootView).when(mLocationBarLayout).getRootView();
        lenient().doReturn(mRootView).when(mLocationBarTablet).getRootView();
        lenient().doReturn(mWindow).when(mActivity).getWindow();
        lenient().doReturn(true).when(mWindow).isActive();
        lenient().doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();
        OmniboxPrerenderJni.setInstanceForTesting(mPrerenderJni);
        lenient().doReturn(mNativeOmniboxPrerender).when(mPrerenderJni).init();
        PreloadPagesSettingsBridgeJni.setInstanceForTesting(mPreloadPagesSettingsJni);
        lenient().doReturn(mProfile).when(mTab).getProfile();
        lenient()
                .doReturn(mIdentityManager)
                .when(mIdentityServicesProvider)
                .getIdentityManager(mProfile);
        lenient()
                .doReturn(ControlsPosition.TOP)
                .when(mBrowserControlsStateProvider)
                .getControlsPosition();
        lenient().doReturn(mTabUserDataHost).when(mTab).getUserDataHost();
        IdentityServicesProvider.setInstanceForTests(mIdentityServicesProvider);
        mTemplateUrlServiceSupplier = new OneshotSupplierImpl<>();
        mTemplateUrlServiceSupplier.set(mTemplateUrlService);
        mUiOverrides = new LocationBarEmbedderUiOverrides();

        lenient()
                .doAnswer(i -> mNavigateButtonIsVisible = i.getArgument(0))
                .when(mLocationBarLayout)
                .setNavigateButtonVisibility(anyBoolean());

        lenient()
                .doReturn(mFuseboxStateSupplier)
                .when(mFuseboxCoordinator)
                .getFuseboxStateSupplier();
        lenient()
                .doReturn(mHasAttachmentsSupplier)
                .when(mFuseboxCoordinator)
                .getHasAttachmentsSupplier();
        lenient()
                .doReturn(mFuseboxLayoutModeSupplier)
                .when(mFuseboxCoordinator)
                .getFuseboxLayoutModeSupplier();
        lenient()
                .doAnswer(_ -> mUrlTextWithAutocomplete)
                .when(mUrlCoordinator)
                .getTextWithAutocomplete();

        ComposeboxQueryControllerBridge.setInstanceForTesting(mComposeboxBridge);

        AppBannerManagerJni.setInstanceForTesting(mAppBannerManagerJni);
        long objectId = AppBannerManager.registerObjectForTesting(mAppBannerManager);
        lenient()
                .doReturn(objectId)
                .when(mAppBannerManagerJni)
                .getJavaBannerManagerObjectIdForWebContents(mWebContents);
        lenient()
                .doReturn(mScrimVisibilitySupplier)
                .when(mScrimHandler)
                .getScrimVisibilitySupplier();
        lenient().doReturn(mUrlBar).when(mLocationBarLayout).getUrlBar();
        lenient().doReturn(mDeleteButton).when(mLocationBarLayout).getDeleteButton();
        lenient().doReturn(mActivationChip).when(mLocationBarLayout).getActivationChip();
        lenient()
                .doReturn(mPlusButton)
                .when(mLocationBarLayout)
                .findViewById(R.id.fusebox_plus_button);
        lenient().doReturn(mMicButton).when(mLocationBarLayout).getMicButton();
        lenient().doReturn(mNavigateButton).when(mLocationBarLayout).getNavigateButton();
        lenient().doReturn(mFocusThief).when(mLocationBarLayout).getFocusThief();
        lenient().doReturn(false).when(mLocationBarLayout).isTooNarrowForExpandedActivationChip();
        lenient().doReturn(true).when(mNavigator).loadUrl(any());

        mMediator =
                new LocationBarMediator(
                        mContext,
                        mLocationBarLayout,
                        mLocationBarDataProvider,
                        mOmniboxResourceProvider,
                        mUiOverrides,
                        mProfileSupplier,
                        mNavigator,
                        mTemplateUrlServiceSupplier,
                        mOverrideBackKeyBehaviorDelegate,
                        mWindowAndroid,
                        /* isTablet= */ false,
                        mLensController,
                        () -> mIsToolbarMicEnabled,
                        mEmbedderImpl,
                        mBrowserControlsStateProvider,
                        () -> mModalDialogManager,
                        mPageZoomIndicatorCoordinator,
                        mFuseboxCoordinator,
                        mFuseboxGuidedTourController,
                        mLocationBarEmbedder,
                        /* omniboxChipManager= */ null,
                        mScrimHandler,
                        mWindowHasFocusSupplier);
        verify(mFuseboxCoordinator)
                .setOnInteractionCompletedCallback(mOnInteractionCompletedCallbackCaptor.capture());
        mOnInteractionCompletedCallback = mOnInteractionCompletedCallbackCaptor.getValue();
        lenient().doReturn(true).when(mScrimHandler).isScrimShown();
        lenient()
                .doReturn(mOmniboxAnimator)
                .when(mAutocompleteCoordinator)
                .setupSuggestionsListShowAnimation();

        lenient()
                .doReturn(mUrlTextWrappingSupplier)
                .when(mUrlCoordinator)
                .getUrlTextWrappingSupplier();
        mMediator.setCoordinators(mUrlCoordinator, mAutocompleteCoordinator, mStatusCoordinator);
        mMediator.setAddToHomescreenCoordinatorForTesting(mAddToHomescreenCoordinator);
        ObjectAnimatorShadow.setUrlAnimator(mUrlAnimator);

        mTabletMediator = createTabletMediator();
        mProfileSupplier.set(mProfile);

        sGeoHeaderPrimeCount = 0;
        sGeoHeaderStopCount = 0;
        GeolocationHeader.setPrimeLocationForGeoHeaderIfEnabledForTesting(
                () -> sGeoHeaderPrimeCount++);
        GeolocationHeader.setStopListeningForLocationUpdatesForTesting(() -> sGeoHeaderStopCount++);
        mSessionState
                .getAutocompleteInput()
                .getAutocompleteStateSupplier()
                .addSyncObserver(
                        state -> {
                            if (mAutocompleteCoordinator == null) return;
                            if (state == AutocompleteState.STANDBY) {
                                mAutocompleteCoordinator.stopAutocomplete();
                                mAutocompleteCoordinator.endInput();
                                if (mSessionState.getAutocompleteInput().getDisplayState()
                                        == DisplayState.SUGGESTIONS) {
                                    mMediator.onSuggestionsChanged(
                                            null, /* hasSuggestions= */ false);
                                }
                            } else if (state == AutocompleteState.DISABLED) {
                                mAutocompleteCoordinator.endInput();
                            }
                        });
    }

    private LocationBarMediator createTabletMediator() {
        lenient().doReturn(mUrlBar).when(mLocationBarTablet).getUrlBar();
        lenient().doReturn(mDeleteButton).when(mLocationBarTablet).getDeleteButton();
        lenient().doReturn(mActivationChip).when(mLocationBarTablet).getActivationChip();
        lenient()
                .doReturn(mPlusButton)
                .when(mLocationBarTablet)
                .findViewById(R.id.fusebox_plus_button);
        lenient().doReturn(mMicButton).when(mLocationBarTablet).getMicButton();
        lenient().doReturn(mNavigateButton).when(mLocationBarTablet).getNavigateButton();
        lenient().doReturn(mFocusThief).when(mLocationBarTablet).getFocusThief();

        var tabletMediator =
                new LocationBarMediator(
                        mContext,
                        mLocationBarTablet,
                        mLocationBarDataProvider,
                        mOmniboxResourceProvider,
                        mUiOverrides,
                        mProfileSupplier,
                        mNavigator,
                        mTemplateUrlServiceSupplier,
                        mOverrideBackKeyBehaviorDelegate,
                        mWindowAndroid,
                        /* isTablet= */ true,
                        mLensController,
                        () -> mIsToolbarMicEnabled,
                        mEmbedderImpl,
                        mBrowserControlsStateProvider,
                        () -> mModalDialogManager,
                        mPageZoomIndicatorCoordinator,
                        mFuseboxCoordinator,
                        mFuseboxGuidedTourController,
                        mLocationBarEmbedder,
                        /* omniboxChipManager= */ null,
                        mScrimHandler,
                        mWindowHasFocusSupplier);
        tabletMediator.setCoordinators(
                mUrlCoordinator, mAutocompleteCoordinator, mStatusCoordinator);
        return tabletMediator;
    }

    private void updateTabletWidthConsumers(LocationBarMediator locationBarMediator) {
        int buttonWidth =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.location_bar_action_icon_width);
        locationBarMediator.getMicButtonToolbarWidthConsumer().updateVisibility(buttonWidth);
        locationBarMediator.getLensButtonToolbarWidthConsumer().updateVisibility(buttonWidth);
        locationBarMediator.getInstallButtonToolbarWidthConsumer().updateVisibility(buttonWidth);
        locationBarMediator.getBookmarkButtonToolbarWidthConsumer().updateVisibility(buttonWidth);
        locationBarMediator.getZoomButtonToolbarWidthConsumer().updateVisibility(buttonWidth);
    }

    /**
     * Initializes {@link #mTabletMediator} and gives the install button enough toolbar width to
     * show, then clears the resulting invocations on the tablet layout and embedder.
     */
    private void setUpTabletInstallButton() {
        mTabletMediator.onFinishNativeInitialization();
        int buttonWidth =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.location_bar_action_icon_width);
        mTabletMediator.getInstallButtonToolbarWidthConsumer().updateVisibility(buttonWidth);
        clearInvocations(mLocationBarTablet, mLocationBarEmbedder);
    }

    private void setUpMediatorAndCoordinator() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        lenient().doReturn(true).when(mAutocompleteCoordinator).hasAutocompleteController();
        lenient().doReturn(null).when(mAutocompleteCoordinator).getSuggestionsContainer();
    }

    /** Moves the keyboard selection from the UrlBar to the Delete button. */
    private void selectDeleteButton() {
        // Make only UrlBar and Delete button visible to simplify selection.
        doReturn(View.GONE).when(mActivationChip).getVisibility();
        mPlusButton.setVisibility(View.GONE);
        mMicButton.setVisibility(View.GONE);
        mNavigateButton.setVisibility(View.GONE);
        doReturn(View.VISIBLE).when(mDeleteButton).getVisibility();

        // Send TAB to move selection from UrlBar (index 0) to Delete button (index 1 in visible
        // views).
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        doReturn(KeyEvent.KEYCODE_TAB).when(mKeyEvent).getKeyCode();
        doReturn(true).when(mKeyEvent).hasNoModifiers();

        assertTrue(mMediator.onKey(mView, KeyEvent.KEYCODE_TAB, mKeyEvent));
    }

    private void setUpEnterKeyEvent(long eventTime) {
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        doReturn(KeyEvent.KEYCODE_ENTER).when(mKeyEvent).getKeyCode();
        lenient().doReturn(eventTime).when(mKeyEvent).getEventTime();
    }

    private void setUpForwardTabKeyEvent() {
        doReturn(KeyEvent.KEYCODE_TAB).when(mKeyEvent).getKeyCode();
        doReturn(true).when(mKeyEvent).hasNoModifiers();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
    }

    private void assertAutocompleteState(@AutocompleteState int state) {
        assertEquals(state, mSessionState.getAutocompleteInput().getAutocompleteState());
    }

    private void assertDisplayState(@DisplayState int state) {
        assertEquals(state, mSessionState.getAutocompleteInput().getDisplayState());
    }

    private void assertUserText(String text) {
        assertEquals(text, mSessionState.getAutocompleteInput().getUserText());
    }

    private void assertSelection(TextSelection selection) {
        assertEquals(selection, mSessionState.getAutocompleteInput().getSelection());
    }

    /**
     * Makes {@code mUrlCoordinator.requestFocus()} deliver the focus change synchronously, as the
     * real UrlBar does.
     */
    private void stubSynchronousFocusOnRequest() {
        doAnswer(
                        invocation -> {
                            mMediator.onUrlFocusChange(/* hasFocus= */ true);
                            return null;
                        })
                .when(mUrlCoordinator)
                .requestFocus();
    }

    private void assertDraftingNoFocusProperties() {
        assertDraftingNoFocusProperties(mMediator);
    }

    private void assertDraftingNoFocusProperties(LocationBarMediator mediator) {
        assertTrue(mSessionState.isSessionActive());
        assertDisplayState(DisplayState.DRAFTING_NO_FOCUS);
        assertAutocompleteState(AutocompleteState.STANDBY);
        assertFalse(mediator.isUrlBarFocused());
    }

    private void activateSessionState(@Nullable WebContents webContents) {
        mSessionState.activate(
                mContext,
                webContents,
                mProfileSupplier,
                mLocationBarDataProvider,
                /* onFullyActivated= */ null);
    }

    /** Activates the session on a page that supplies the initial text, as done on focus. */
    private void activateSessionWithInitialTextOfPage(GURL pageUrl) {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        UrlBarData.setShouldShowUrlForTesting(true);
        doReturn(pageUrl).when(mLocationBarDataProvider).getCurrentGurl();
        mTabletMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        activateSessionState(/* webContents= */ null);
        assertFalse(mSessionState.getAutocompleteInput().getInitialUserText().isEmpty());
    }

    /** Emulates switching to the tab owning {@code mSessionState} while it shows the given page. */
    private void switchToSessionTabShowing(GURL pageUrl) {
        doReturn(pageUrl).when(mLocationBarDataProvider).getCurrentGurl();
        mTabletMediator.onTabChanged(null);
        mTabletMediator.onUrlChanged(/* isTabChanging= */ true);
    }

    private void beginInput(AutocompleteInput input) {
        beginInput(mMediator, input);
    }

    private void beginInput(LocationBarMediator mediator, AutocompleteInput input) {
        mediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mediator.beginInput(input);
    }

    /** Sets up a session in {@code displayState}, with user text that differs from the initial. */
    private void setupSession(@DisplayState int displayState) {
        setupSession(displayState, /* textDiffers= */ true);
    }

    private void setupSession(@DisplayState int displayState, boolean textDiffers) {
        setupSession(mMediator, displayState, textDiffers);
    }

    private void setupSession(
            LocationBarMediator mediator, @DisplayState int displayState, boolean textDiffers) {
        String userText = TEST_USER_TEXT;
        String initialText = textDiffers ? TEST_INITIAL_USER_TEXT : userText;
        AutocompleteInput input = new AutocompleteInput().setDisplayState(displayState);
        beginInput(mediator, input);
        // We set the text after beginInput so that they aren't overwritten on activation.
        mSessionState.getAutocompleteInput().setUserText(userText).setInitialUserText(initialText);
        assertEquals(textDiffers, mediator.userInputDiffersFromInitial());
        assertDisplayState(displayState);
    }

    private void setUpTabToActivationChip(@DisplayState int displayState) {
        setUpTabToActivationChip(displayState, /* withInitialUserText= */ false);
    }

    private void setUpTabToActivationChip(
            @DisplayState int displayState, boolean withInitialUserText) {
        doReturn(KeyEvent.KEYCODE_TAB).when(mKeyEvent).getKeyCode();
        doReturn(true).when(mKeyEvent).hasNoModifiers();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        doReturn(View.VISIBLE).when(mActivationChip).getVisibility();

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setDisplayState(displayState);
        mMediator.beginInput(input);
        if (withInitialUserText) {
            input.setInitialUserText(TEST_INITIAL_USER_TEXT);
            doReturn(TEST_INITIAL_USER_TEXT).when(mUrlCoordinator).getTextWithoutAutocomplete();
        }
        clearInvocations(mUrlCoordinator, mUrlBar);
    }

    private AutocompleteInput beginPopoverInputForAiModeButton() {
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.beginInput(input);
        return input;
    }

    /** Begins AI Mode button input with native routing a request with the given tool to the SRP. */
    private AutocompleteInput beginSrpRoutedInputForAiModeButton(
            @AutocompleteRequestType int requestType) {
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        setWillFulfillInAim(false);
        input.setRequestType(requestType);
        assertEquals(FulfillmentMode.SRP, (int) mSessionState.getFulfillmentModeSupplier().get());
        return input;
    }

    private void setWillFulfillInAim(boolean willFulfillInAim) {
        mInputStateSupplier.set(
                new InputStateBuilder().withWillFulfillInAim(willFulfillInAim).build());
    }

    /** Makes entering explicit AI Mode switch the session to AI Mode fulfillment, like native. */
    private void stubEnterExplicitAimModeSwitchesToAim() {
        doAnswer(
                        _ -> {
                            setWillFulfillInAim(true);
                            return null;
                        })
                .when(mComposeboxBridge)
                .enterExplicitAimMode();
    }

    /** Stubs the views needed for the location bar to reparent into the suggestions container. */
    private void setUpReparentingToSuggestionsContainer() {
        doReturn(mLocationBarParent).when(mLocationBarLayout).getParent();
        doReturn(mSuggestionsContainer).when(mAutocompleteCoordinator).getSuggestionsContainer();
        doReturn(mDropdown).when(mSuggestionsContainer).takeDropdownView();
        doReturn(new MarginLayoutParams(-2, -2)).when(mLocationBarLayout).getLayoutParams();
        doReturn(mPlaceholder)
                .when(mLocationBarLayout)
                .findViewById(R.id.suggestions_container_placeholder);
        doReturn(2).when(mLocationBarLayout).indexOfChild(mPlaceholder);
    }

    @Test
    public void testGetVoiceRecognitionHandler_safeToCallAfterDestroy() {
        mMediator.onFinishNativeInitialization();
        mMediator.destroy();
        mMediator.getVoiceRecognitionHandler();
    }

    @Test
    public void testDestroy_destroysOmniboxPrerender() {
        mMediator.onFinishNativeInitialization();
        mMediator.destroy();
        verify(mNativeOmniboxPrerender).destroy();
    }

    @Test
    public void testDestroyEndsInput() {
        AutocompleteInput input = mSessionState.getAutocompleteInput();

        mMediator.beginInput(input);
        assertTrue(mSessionState.isSessionActive());
        assertTrue(input.getRequestTypeSupplier().hasObservers());

        mMediator.destroy();
        assertFalse(mSessionState.isSessionActive());
        mSessionState.destroy();
        assertFalse(input.getRequestTypeSupplier().hasObservers());
    }

    @Test
    public void testEndInput_retainsPageClassificationFromSessionStart() {
        doReturn(PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS)
                .when(mLocationBarDataProvider)
                .getPageClassification(anyBoolean());
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        beginInput(input);
        assertEquals(
                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                input.getPageClassification());

        // The tab has already navigated to the search results page by the time the session is
        // torn down. Session end metrics must still be attributed to the page the session was
        // started on, so capture what the autocomplete component observes when it is told to end
        // the session.
        lenient()
                .doReturn(PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT)
                .when(mLocationBarDataProvider)
                .getPageClassification(anyBoolean());
        List<Integer> observedPageClassifications = new ArrayList<>();
        doAnswer(
                        invocation -> {
                            observedPageClassifications.add(input.getPageClassification());
                            return null;
                        })
                .when(mAutocompleteCoordinator)
                .endInput();

        mMediator.endInput();

        assertFalse(mSessionState.isSessionActive());
        // Only the first observation matters. It is the call made while the session is still
        // active, which is when session end metrics are recorded. The test harness in setUp()
        // re-invokes endInput() when the input is reset and disabled during deactivation.
        assertFalse(observedPageClassifications.isEmpty());
        assertEquals(
                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                (int) observedPageClassifications.get(0));
    }

    @Test
    public void testBeginOrResumeInput_refreshesPageMetadata() {
        doReturn(PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS)
                .when(mLocationBarDataProvider)
                .getPageClassification(anyBoolean());
        doReturn(JUnitTestGURLs.NTP_URL).when(mLocationBarDataProvider).getCurrentGurl();
        doReturn("New tab").when(mLocationBarDataProvider).getTitle();
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        beginInput(input);
        assertEquals(
                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                input.getPageClassification());
        assertEquals(JUnitTestGURLs.NTP_URL, input.getPageUrl());
        assertEquals("New tab", input.getPageTitle());

        // Resuming the session on a different page picks up that page's metadata.
        doReturn(PageClassification.OTHER)
                .when(mLocationBarDataProvider)
                .getPageClassification(anyBoolean());
        doReturn(JUnitTestGURLs.BLUE_1).when(mLocationBarDataProvider).getCurrentGurl();
        doReturn("Blue").when(mLocationBarDataProvider).getTitle();
        mMediator.beginOrResumeInput(/* activateNewSession= */ false);

        assertEquals(PageClassification.OTHER, input.getPageClassification());
        assertEquals(JUnitTestGURLs.BLUE_1, input.getPageUrl());
        assertEquals("Blue", input.getPageTitle());
    }

    @Test
    public void testBeginInput_appliesPageMetadataToRequest() {
        doReturn(PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS)
                .when(mLocationBarDataProvider)
                .getPageClassification(anyBoolean());
        doReturn(JUnitTestGURLs.NTP_URL).when(mLocationBarDataProvider).getCurrentGurl();
        doReturn("New tab").when(mLocationBarDataProvider).getTitle();

        // A fresh request carries no page metadata of its own.
        AutocompleteInput request = new AutocompleteInput(OmniboxFocusReason.OMNIBOX_TAP);
        beginInput(request);

        assertEquals(
                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                request.getPageClassification());
        assertEquals(JUnitTestGURLs.NTP_URL, request.getPageUrl());
        assertEquals("New tab", request.getPageTitle());
        AutocompleteInput sessionInput = mSessionState.getAutocompleteInput();
        assertEquals(
                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                sessionInput.getPageClassification());
        assertEquals(JUnitTestGURLs.NTP_URL, sessionInput.getPageUrl());
        assertEquals("New tab", sessionInput.getPageTitle());
    }

    @Test
    public void testDisplayStateChanged_updatesSelectionMode() {
        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();
        assertEquals(TraversalMode.SATURATING, selectionController.getSelectionModeForTesting());

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        mMediator.beginInput(input);
        assertEquals(TraversalMode.SATURATING, selectionController.getSelectionModeForTesting());

        input.setDisplayState(DisplayState.SUGGESTIONS);
        assertEquals(TraversalMode.WRAPPING, selectionController.getSelectionModeForTesting());

        input.setDisplayState(DisplayState.DRAFTING);
        assertEquals(TraversalMode.SATURATING, selectionController.getSelectionModeForTesting());
    }

    @Test
    public void testOnSuggestionsChanged_notifiesLayoutEvenWhenInputNull() {
        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ false);
        verify(mLocationBarLayout).onSuggestionsChanged(/* hasSuggestions= */ false);
    }

    @Test
    public void testBeginInput_StandbyNoFocus() {
        var input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);

        mMediator.beginInput(input);
        verify(mUrlCoordinator, never()).requestFocus();
        assertEquals(DisplayState.DRAFTING_NO_FOCUS, input.getDisplayState());
        verify(mLocationBarLayout, never()).setShowFocusRing(true);
        verify(mLocationBarLayout, atLeastOnce()).setShowFocusRing(false);
    }

    @Test
    public void testOnFuseboxInteractionCompleted_StandbyNoFocus() {
        var input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);
        mMediator.beginInput(input);
        clearInvocations(mUrlCoordinator);

        // Simulate an action taken by setting request type to AI_MODE.
        input.setRequestType(AutocompleteRequestType.AI_MODE);

        // Trigger the action (dismiss with action taken)
        mOnInteractionCompletedCallback.onResult(true);

        assertAutocompleteState(AutocompleteState.ENABLED);
        assertEquals(OmniboxFocusReason.FAKE_BOX_TAP, input.getFocusReason());
        verify(mUrlCoordinator).requestFocus();
    }

    @Test
    public void testBeginInput_StandbyNoFocus_focusGainedShowsFocusRing() {
        var input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);
        mMediator.beginInput(input);
        clearInvocations(mLocationBarLayout);

        mMediator.onUrlFocusChange(true);
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
        verify(mLocationBarLayout, atLeastOnce()).setShowFocusRing(true);
    }

    @Test
    public void testOnFuseboxPopupDismissed_StandbyNoFocus() {
        var input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);
        mMediator.beginInput(input);

        // Trigger the dismiss (no action taken)
        mOnInteractionCompletedCallback.onResult(false);

        assertFalse(mSessionState.isSessionActive());
    }

    @Test
    public void testRevertChanges_focused() {
        var state = mSessionState;
        var input = state.getAutocompleteInput();
        input.setUserText("modified text").setInitialUserText("initial text");
        mMediator.beginInput(input);

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        clearInvocations(mUrlCoordinator);

        mMediator.revertChanges();

        verify(mUrlCoordinator).setUrlBarData(mUrlBarDataCaptor.capture(), anyInt(), any());

        assertEquals(input.getUserText(), input.getInitialUserText());
        assertEquals(mUrlBarDataCaptor.getValue().displayText, input.getInitialUserText());
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
    }

    @Test
    public void testRevertChanges_unFocused() {
        doReturn(JUnitTestGURLs.BLUE_1).when(mLocationBarDataProvider).getCurrentGurl();
        mMediator.revertChanges();
        verify(mUrlCoordinator)
                .setUrlBarData(mUrlBarData, ScrollType.SCROLL_TO_TLD, TextSelection.SELECT_ALL);
    }

    @Test
    public void testGetUrlBarDataForCurrentInput_UneditedUrl() {
        AutocompleteInput input = new AutocompleteInput();
        GURL url = JUnitTestGURLs.BLUE_1;
        input.setUserText("www.blue.com").setInitialUserText("www.blue.com").setPageUrl(url);

        UrlBarData data = mMediator.getUrlBarDataForCurrentInput(input);
        assertEquals(url, data.url);
        assertEquals("www.blue.com", data.displayText.toString());
    }

    @Test
    public void testGetUrlBarDataForCurrentInput_EditedText() {
        AutocompleteInput input = new AutocompleteInput();
        GURL url = JUnitTestGURLs.BLUE_1;
        input.setUserText("user text").setInitialUserText("www.blue.com").setPageUrl(url);

        UrlBarData data = mMediator.getUrlBarDataForCurrentInput(input);
        assertNull(data.url);
        assertEquals("user text", data.displayText.toString());
    }

    @Test
    public void testGetUrlBarDataForCurrentInput_EmptyText() {
        AutocompleteInput input = new AutocompleteInput();
        GURL url = JUnitTestGURLs.BLUE_1;
        input.setUserText("").setInitialUserText("").setPageUrl(url);

        UrlBarData data = mMediator.getUrlBarDataForCurrentInput(input);
        assertNull(data.url);
        assertEquals("", data.displayText.toString());
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testOnSuggestionsChanged() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        verify(mPrerenderJni).initializeForProfile(mNativeOmniboxPrerender, mProfile);

        doReturn(PreloadPagesState.NO_PRELOADING)
                .when(mPreloadPagesSettingsJni)
                .getState(eq(mProfile));
        mMediator.beginInput(new AutocompleteInput().setUserText("text"));
        mMediator.onSuggestionsChanged(
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setDisplayText("text")
                        .setIsSearch(true)
                        .setAllowedToBeDefaultMatch(true)
                        .build(),
                true);
        verify(mPrerenderJni, never())
                .prerenderMaybe(any(), anyString(), anyString(), anyLong(), any(), any());

        doReturn(PreloadPagesState.STANDARD_PRELOADING)
                .when(mPreloadPagesSettingsJni)
                .getState(eq(mProfile));
        GURL url = JUnitTestGURLs.RED_1;
        doReturn(url).when(mLocationBarDataProvider).getCurrentGurl();
        mMediator.setUrl(url, null);
        doReturn(true).when(mLocationBarDataProvider).hasTab();
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        doReturn(456L).when(mAutocompleteCoordinator).getCurrentNativeAutocompleteResult();
        doReturn(true).when(mUrlCoordinator).shouldAutocomplete();
        mMediator.setIsUrlBarFocusedWithoutAnimationsForTesting(true);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        AutocompleteMatch defaultMatch =
                AutocompleteMatchBuilder.searchWithType(OmniboxSuggestionType.SEARCH_SUGGEST)
                        .setDisplayText("text")
                        .setInlineAutocompletion("textWithAutocomplete")
                        .setAdditionalText("additionalText")
                        .setIsSearch(false)
                        .setAllowedToBeDefaultMatch(true)
                        .build();
        mMediator.onSuggestionsChanged(defaultMatch, /* hasSuggestions= */ true);
        verify(mPrerenderJni)
                .prerenderMaybe(
                        mNativeOmniboxPrerender,
                        "text",
                        JUnitTestGURLs.RED_1.getSpec(),
                        456L,
                        mProfile,
                        mTab);
        verify(mUrlCoordinator)
                .setAutocompleteText("text", "textWithAutocomplete", "additionalText", null);

        clearInvocations(mPrerenderJni);
        var state = mSessionState;
        state.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        mMediator.onSuggestionsChanged(defaultMatch, /* hasSuggestions= */ true);
        verify(mPrerenderJni, never())
                .prerenderMaybe(any(), anyString(), anyString(), anyLong(), any(), any());

        state.getAutocompleteInput().setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        mMediator.onSuggestionsChanged(defaultMatch, /* hasSuggestions= */ true);
        verify(mPrerenderJni, never())
                .prerenderMaybe(any(), anyString(), anyString(), anyLong(), any(), any());
    }

    @Test
    public void testOnSuggestionsChanged_nullMatch() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.beginInput(new AutocompleteInput().setUserText("text"));

        doReturn(true).when(mUrlCoordinator).shouldAutocomplete();

        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ false);
        verify(mUrlCoordinator).setAutocompleteText("text", null, null, null);
    }

    @Test
    public void testScrimOpacity_unconventionalRequestTypeWithoutSuggestions() {
        mMediator.onFinishNativeInitialization();
        mMediator.setProfile(mProfile);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        // Conventional request type: scrim is never opaque.
        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ false);
        verify(mScrimHandler, atLeastOnce()).setUseOpaqueScrim(false);
        verify(mScrimHandler, never()).setUseOpaqueScrim(true);

        // Unconventional request type without suggestions: scrim is opaque.
        clearInvocations(mScrimHandler);
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        verify(mScrimHandler).setUseOpaqueScrim(true);

        // Unconventional request type with suggestions: scrim is not opaque.
        clearInvocations(mScrimHandler);
        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ true);
        verify(mScrimHandler).setUseOpaqueScrim(false);

        // Suggestions cleared again: scrim is opaque.
        clearInvocations(mScrimHandler);
        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ false);
        verify(mScrimHandler).setUseOpaqueScrim(true);
    }

    @Test
    public void testScrimOpacity_incognito_neverOpaque() {
        doReturn(true).when(mLocationBarDataProvider).isIncognitoBranded();
        mMediator.onFinishNativeInitialization();
        mMediator.setProfile(mProfile);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        // Unconventional request type without suggestions: scrim is still not opaque.
        clearInvocations(mScrimHandler);
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ false);
        verify(mScrimHandler, atLeastOnce()).setUseOpaqueScrim(false);
        verify(mScrimHandler, never()).setUseOpaqueScrim(true);
    }

    @Test
    public void testScrimOpacity_tablet_neverOpaque() {
        mTabletMediator.onFinishNativeInitialization();
        mTabletMediator.setProfile(mProfile);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        mTabletMediator.onUrlFocusChange(/* hasFocus= */ true);

        // Unconventional request type without suggestions: scrim is still not opaque.
        clearInvocations(mScrimHandler);
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        mTabletMediator.onSuggestionsChanged(null, /* hasSuggestions= */ false);
        verify(mScrimHandler, atLeastOnce()).setUseOpaqueScrim(false);
        verify(mScrimHandler, never()).setUseOpaqueScrim(true);
    }

    @Test
    public void testSuspendInput_enabledState_transitionsToStandby() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.ENABLED);
        mMediator.beginInput(input);

        mMediator.suspendInput();
        assertAutocompleteState(AutocompleteState.STANDBY);
    }

    @Test
    public void testOnUrlTextChanged_updatesShouldAutocomplete() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        var state = mSessionState;
        var input = state.getAutocompleteInput();

        doReturn(true).when(mUrlCoordinator).shouldAutocomplete();
        mMediator.onUrlTextChanged("test");
        assertTrue(input.shouldAllowUserTextAutocompletion());

        doReturn(false).when(mUrlCoordinator).shouldAutocomplete();
        mMediator.onUrlTextChanged("test2");
        assertFalse(input.shouldAllowUserTextAutocompletion());
    }

    @Test
    public void testOnUrlTextChanged_preservesSelection() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        FuseboxSessionState state = mSessionState;
        AutocompleteInput input = state.getAutocompleteInput();

        doReturn(true).when(mUrlCoordinator).shouldAutocomplete();
        doReturn(3).when(mUrlCoordinator).getSelectionStart();
        doReturn(3).when(mUrlCoordinator).getSelectionEnd();

        mMediator.onUrlTextChanged("tezst");
        assertEquals(3, input.getSelection().from);
        assertEquals(3, input.getSelection().to);
    }

    @Test
    public void testOnUrlTextChanged_resetsActivationChipFocus() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        doReturn(View.VISIBLE).when(mActivationChip).getVisibility();

        var input = mSessionState.getAutocompleteInput();
        mMediator.beginInput(input);
        clearInvocations(mUrlBar);

        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();
        assertTrue(selectionController.selectNextItem());
        verify(mActivationChip).setSelected(true);
        verify(mUrlBar).setSelected(false);

        clearInvocations(mActivationChip, mUrlBar);
        mMediator.onUrlTextChanged("test");

        verify(mActivationChip, atLeastOnce()).setSelected(false);
        verify(mUrlBar).setSelected(true);
    }

    /** Verifies that typing a space after text triggers site search. */
    @Test
    public void testOnUrlTextChangedTypedSpaceTriggersSiteSearch() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        doReturn(true)
                .when(mAutocompleteCoordinator)
                .triggerSiteSearch(SiteSearchActivationSource.SPACE);

        mMediator.onUrlTextRichChanged(new UrlBarTextChangeInfo("youtube", 0, 0, 7));

        // Simulate user typing space and updating cursor location.
        mMediator.onUrlTextRichChanged(new UrlBarTextChangeInfo("youtube ", 7, 0, 1));

        verify(mAutocompleteCoordinator).triggerSiteSearch(SiteSearchActivationSource.SPACE);
    }

    /** Verifies that pasting text that ends with a space does NOT trigger site search. */
    @Test
    public void testOnUrlTextChangedPastedTextWithSpaceDoesNotTriggerSiteSearch() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        // Paste "youtube " directly.
        mMediator.onUrlTextRichChanged(new UrlBarTextChangeInfo("youtube ", 0, 0, 8));

        verify(mAutocompleteCoordinator, never())
                .triggerSiteSearch(SiteSearchActivationSource.SPACE);
    }

    /** Verifies that backspacing from "query a" to "query " does NOT trigger site search. */
    @Test
    public void testOnUrlTextChangedBackspaceToSpaceDoesNotTriggerSiteSearch() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        mMediator.onUrlTextRichChanged(new UrlBarTextChangeInfo("youtube a", 0, 0, 9));
        // Backspace deleted "a", leaving "youtube ". Should not trigger.
        mMediator.onUrlTextRichChanged(new UrlBarTextChangeInfo("youtube ", 8, 1, 0));

        verify(mAutocompleteCoordinator, never())
                .triggerSiteSearch(SiteSearchActivationSource.SPACE);
    }

    @Test
    public void testShouldTriggerSiteSearchScenarios() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        // Scenario 1: Deletion -> False
        UrlBarTextChangeInfo deleteInfo = new UrlBarTextChangeInfo("text", 4, 1, 0);
        assertFalse(mMediator.shouldTriggerSiteSearch(deleteInfo));

        // Scenario 2: Replacement with non-space -> False
        UrlBarTextChangeInfo replaceNonSpaceInfo = new UrlBarTextChangeInfo("texa", 3, 1, 1);
        assertFalse(mMediator.shouldTriggerSiteSearch(replaceNonSpaceInfo));

        // Scenario 3: Multiple character insertion -> False
        UrlBarTextChangeInfo multiInsertInfo = new UrlBarTextChangeInfo("text  ", 4, 0, 2);
        assertFalse(mMediator.shouldTriggerSiteSearch(multiInsertInfo));

        // Scenario 4: Non-space character -> False
        UrlBarTextChangeInfo nonSpaceInfo = new UrlBarTextChangeInfo("texts", 4, 0, 1);
        assertFalse(mMediator.shouldTriggerSiteSearch(nonSpaceInfo));

        // Scenario 5: Space with empty before -> False
        UrlBarTextChangeInfo spaceEmptyBeforeInfo = new UrlBarTextChangeInfo(" ", 0, 0, 1);
        assertFalse(mMediator.shouldTriggerSiteSearch(spaceEmptyBeforeInfo));

        // Scenario 6: Space with multiple words before -> False
        UrlBarTextChangeInfo spaceMultiWordsInfo =
                new UrlBarTextChangeInfo("word1 word2 ", 11, 0, 1);
        assertFalse(mMediator.shouldTriggerSiteSearch(spaceMultiWordsInfo));

        // Scenario 7: Space with single word before -> True
        UrlBarTextChangeInfo spaceSingleWordInfo = new UrlBarTextChangeInfo("word1 ", 5, 0, 1);
        assertTrue(mMediator.shouldTriggerSiteSearch(spaceSingleWordInfo));

        // Scenario 8: Replacement with space (single word before) -> True
        UrlBarTextChangeInfo replaceWithSpaceInfo =
                new UrlBarTextChangeInfo(
                        "word ", 4, 1, 1); // e.g. replacing '1' in "word1" with ' '
        assertTrue(mMediator.shouldTriggerSiteSearch(replaceWithSpaceInfo));

        // Scenario 9: Leading space -> False
        UrlBarTextChangeInfo leadingSpaceInfo = new UrlBarTextChangeInfo(" keyword ", 8, 0, 1);
        assertFalse(mMediator.shouldTriggerSiteSearch(leadingSpaceInfo));

        // Scenario 10: Space after a trailing space -> False
        UrlBarTextChangeInfo spaceAfterTrailingSpaceInfo =
                new UrlBarTextChangeInfo("word1  ", 6, 0, 1);
        assertFalse(mMediator.shouldTriggerSiteSearch(spaceAfterTrailingSpaceInfo));
    }

    @Test
    public void testLoadUrl_delegatesToNavigator() {
        mMediator.onFinishNativeInitialization();

        OmniboxLoadUrlParams params =
                new OmniboxLoadUrlParams.Builder(TEST_URL, PageTransition.TYPED).build();
        mMediator.loadUrl(params);

        verify(mNavigator).loadUrl(params);
    }

    @Test
    public void testLoadUrl_navigatorDidNotConsumeLoad_focusesCurrentTab() {
        mMediator.onFinishNativeInitialization();
        when(mNavigator.loadUrl(any())).thenReturn(true);

        mMediator.loadUrl(new OmniboxLoadUrlParams.Builder(TEST_URL, PageTransition.TYPED).build());
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabView).requestFocus();
    }

    @Test
    public void testLoadUrl_navigatorConsumedLoad_doesNotFocusCurrentTab() {
        mMediator.onFinishNativeInitialization();
        when(mNavigator.loadUrl(any())).thenReturn(false);

        mMediator.loadUrl(new OmniboxLoadUrlParams.Builder(TEST_URL, PageTransition.TYPED).build());
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabView, never()).requestFocus();
    }

    @Test
    public void testLoadUrlFromVoice_delegatesToAutocompleteCoordinator() {
        String sampleVoiceQuery = "sample voice query";
        mMediator.loadUrlFromVoice(sampleVoiceQuery);
        verify(mAutocompleteCoordinator).loadUrlFromVoice(sampleVoiceQuery);
    }

    @Test
    public void testLoadUrl_clearsFocus() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        mScrimVisibilitySupplier.set(true);
        assertTrue(mMediator.isUrlBarFocused());

        mMediator.loadUrl(
                new OmniboxLoadUrlParams.Builder(TEST_URL, PageTransition.TYPED)
                        .setOpenInNewTab(/* openInNewTab= */ false)
                        .build());

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // Simulate scrim dismissal to restore focus to the tab.
        mScrimVisibilitySupplier.set(false);

        verify(mTabView).requestFocus();
        verify(mAutocompleteCoordinator, atLeastOnce()).endInput();
        verify(mUrlCoordinator).endInput();
    }

    @Test
    public void testLoadUrl_NativeNotInitialized() {
        if (BuildConfig.ENABLE_ASSERTS) {
            try {
                mMediator.loadUrl(
                        new OmniboxLoadUrlParams.Builder(TEST_URL, PageTransition.TYPED)
                                .setOpenInNewTab(/* openInNewTab= */ false)
                                .build());
                throw new Error("Expected an assert to be triggered.");
            } catch (AssertionError e) {
            }
        }
    }

    @Test
    public void testAllowKeyboardLearning() {
        doReturn(false).when(mLocationBarDataProvider).isOffTheRecord();
        assertTrue(mMediator.allowKeyboardLearning());

        doReturn(true).when(mLocationBarDataProvider).isOffTheRecord();
        assertFalse(mMediator.allowKeyboardLearning());
    }

    @Test
    public void testGetViewForUrlBackFocus() {
        clearInvocations(mLocationBarDataProvider);
        doReturn(mView).when(mTab).getView();
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        assertEquals(mView, mMediator.getViewForUrlBackFocus());
        verify(mTab).getView();

        doReturn(null).when(mLocationBarDataProvider).getTab();
        assertNull(mMediator.getViewForUrlBackFocus());
        verify(mLocationBarDataProvider, times(2)).getTab();
        verify(mTab).getView();
    }

    @Test
    public void testOnConfigurationChanged_qwertyKeyboard() {
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.ENABLED);
        Configuration config = new Configuration();
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true); // Adopt Desktop functionality.

        mMediator.beginInput(input);
        mMediator.onConfigurationChanged(config);
        // Do not clear focus if autocomplete is engaged (= the user has likely typed text).
        verify(mUrlCoordinator, never()).clearFocus();

        input.setAutocompleteState(AutocompleteState.STANDBY);
        mMediator.onConfigurationChanged(config);
        // Fall back to standby state and never clear focus, allowing the user to resume session by
        // typing.
        verify(mUrlCoordinator, never()).clearFocus();
    }

    @Test
    public void testOnConfigurationChanged_nonQwertyKeyboard() {
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.ENABLED);
        Configuration config = new Configuration();

        OmniboxCapabilities.setHasDesktopExperienceForTesting(false); // non-Desktop functionality.
        mMediator.onConfigurationChanged(config);
        verify(mUrlCoordinator, never()).clearFocus();

        mMediator.beginInput(input);
        // Simulate focus change to make mUrlHasFocus true.
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        mMediator.onConfigurationChanged(config);
        verify(mUrlCoordinator, never()).clearFocus();

        input.setAutocompleteState(AutocompleteState.STANDBY);
        mMediator.onConfigurationChanged(config);
        verify(mUrlCoordinator).clearFocus();
    }

    @Test
    public void testOnKey_back() {
        assertFalse(mMediator.onKey(mView, KeyEvent.KEYCODE_BACK, mKeyEvent));
        assertFalse(mMediator.onKey(mView, KeyEvent.KEYCODE_BACK, mKeyEvent));

        verify(
                        mOverrideBackKeyBehaviorDelegate,
                        never().description("should not handle KEYCODE_BACK"))
                .handleBackKeyPressed();
    }

    @Test
    public void testOnKey_del_clearsKeyword() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        AutocompleteInput input = new AutocompleteInput();
        input.setSiteSearchData(new SiteSearchData("keyword", "Search keyword"));
        mMediator.beginInput(input);

        doReturn("").when(mUrlCoordinator).getTextWithoutAutocomplete();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();

        clearInvocations(mUrlCoordinator);

        assertTrue(mMediator.onKey(mView, KeyEvent.KEYCODE_DEL, mKeyEvent));
        FuseboxSessionState state = FuseboxSessionState.from(mLocationBarDataProvider);
        assertNull(state.getAutocompleteInput().getSiteSearchData());

        verify(mUrlCoordinator)
                .setUrlBarData(
                        mUrlBarDataCaptor.capture(),
                        eq(ScrollType.NO_SCROLL),
                        eq(TextSelection.SELECT_END));
        assertEquals("keyword", mUrlBarDataCaptor.getValue().displayText.toString());
    }

    @Test
    public void testOnKey_del_clearsKeywordEnteredViaSpace() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        AutocompleteInput input = new AutocompleteInput();
        input.setSiteSearchData(
                new SiteSearchData("keyword", "Search keyword", /* enteredViaSpace= */ true));
        mMediator.beginInput(input);

        doReturn("").when(mUrlCoordinator).getTextWithoutAutocomplete();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();

        clearInvocations(mUrlCoordinator);

        assertTrue(mMediator.onKey(mView, KeyEvent.KEYCODE_DEL, mKeyEvent));
        FuseboxSessionState state = FuseboxSessionState.from(mLocationBarDataProvider);
        assertNull(state.getAutocompleteInput().getSiteSearchData());

        verify(mUrlCoordinator)
                .setUrlBarData(
                        mUrlBarDataCaptor.capture(),
                        eq(ScrollType.NO_SCROLL),
                        eq(TextSelection.SELECT_END));
        assertEquals("keyword ", mUrlBarDataCaptor.getValue().displayText.toString());
    }

    @Test
    public void testOnKey_del_withText() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        AutocompleteInput input = new AutocompleteInput();
        input.setSiteSearchData(new SiteSearchData("keyword", "Search keyword"));
        mMediator.beginInput(input);

        doReturn("text").when(mUrlCoordinator).getTextWithoutAutocomplete();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();

        assertFalse(mMediator.onKey(mView, KeyEvent.KEYCODE_DEL, mKeyEvent));
        assertEquals("keyword", input.getSiteSearchData().keyword);
    }

    @Test
    public void testOnKey_del_noKeyword() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        AutocompleteInput input = new AutocompleteInput();
        mMediator.beginInput(input);

        assertFalse(mMediator.onKey(mView, KeyEvent.KEYCODE_DEL, mKeyEvent));
        assertNull(input.getSiteSearchData());
    }

    @Test
    public void testOnKey_escape() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        var input = mSessionState.getAutocompleteInput();
        input.setUserText("some text");
        input.setInitialUserText("initial text");
        input.setDisplayState(DisplayState.SUGGESTIONS);

        {
            // Step 1: expect suggestions to be cleared (transition to STANDBY) if user presses
            // <esc>.
            assertTrue(mMediator.handleEscPress());
            assertEquals(DisplayState.DRAFTING, input.getDisplayState());
            verify(mAutocompleteCoordinator).stopAutocomplete();
            verify(mAutocompleteCoordinator).endInput();
            verify(mUrlCoordinator, never()).endInput();
        }

        {
            // Step 2: expect content to be reverted if suggestions are already cleared.
            assertEquals(DisplayState.DRAFTING, input.getDisplayState());
            clearInvocations(mLocationBarLayout);
            clearInvocations(mAutocompleteCoordinator);
            assertTrue(mMediator.handleEscPress());
            verify(mLocationBarLayout).setDeleteButtonVisibility(false);
            assertEquals(input.getUserText(), input.getInitialUserText());
            verify(mAutocompleteCoordinator, never()).endInput();
            verify(mUrlCoordinator, never()).endInput();
        }

        {
            // Step 3: if both user text and initial user text are same, expect the input to be
            // canceled.
            clearInvocations(mAutocompleteCoordinator);
            clearInvocations(mUrlCoordinator);
            assertTrue(mMediator.handleEscPress());
            verify(mAutocompleteCoordinator, atLeastOnce()).endInput();
            verify(mUrlCoordinator).endInput();
        }

        {
            // Step 4: no other actions can be taken: bail
            assertFalse(mMediator.handleEscPress());
        }
    }

    @Test
    public void testEscapePress_stepsDownDisplayState() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setDisplayState(DisplayState.SUGGESTIONS);

        assertTrue(mMediator.handleEscPress());
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
    }

    @Test
    public void testEscapePress_restoresFocusRingAfterNavigation() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setDisplayState(DisplayState.SUGGESTIONS);

        // Simulate navigation to suggestions.
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        doReturn(KeyEvent.KEYCODE_DPAD_DOWN).when(mKeyEvent).getKeyCode();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_DPAD_DOWN, mKeyEvent));

        // Verify focus ring is NOT shown (because URL bar is not selected).
        verify(mLocationBarLayout, atLeastOnce()).setShowFocusRing(false);
        clearInvocations(mLocationBarLayout);

        // Press ESC
        assertTrue(mMediator.handleEscPress());

        // Verify focus ring is restored.
        verify(mLocationBarLayout, atLeastOnce()).setShowFocusRing(true);
        verify(mLocationBarLayout, never()).setShowFocusRing(false);
    }

    @Test
    public void testEscapePress_noTab() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        doReturn(false).when(mLocationBarDataProvider).hasTab();
        doReturn(true).when(mOverrideBackKeyBehaviorDelegate).handleBackKeyPressed();

        var input = mSessionState.getAutocompleteInput();
        input.setUserText("some text");
        input.setInitialUserText("some text");
        input.setAutocompleteState(AutocompleteState.STANDBY);

        assertTrue(mMediator.handleEscPress());
        verify(mOverrideBackKeyBehaviorDelegate).handleBackKeyPressed();
    }

    @Test
    public void testEscapePress_resetsRequestTypeToSearch() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.ENABLED);
        input.setDisplayState(DisplayState.SUGGESTIONS);
        input.setRequestType(AutocompleteRequestType.AI_MODE);

        assertTrue(mMediator.handleEscPress());
        assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
        assertAutocompleteState(AutocompleteState.STANDBY);
    }

    @Test
    public void testEscapePress_revertChangesResetsRequestTypeToSearch() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setInitialUserText("initial text");
        input.setUserText("modified text");
        input.setAutocompleteState(AutocompleteState.STANDBY);
        input.setRequestType(AutocompleteRequestType.AI_MODE);

        assertTrue(mMediator.handleEscPress());
        assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
        assertEquals(input.getInitialUserText(), input.getUserText());
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
    }

    @Test
    public void testEscapePress_revertChangesClearsSiteSearchData() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        SiteSearchData siteSearchData = new SiteSearchData("@bookmarks", "Search Bookmarks");
        input.setInitialUserText("en.wikipedia.org/wiki/Main_Page");
        input.setUserText("wiki");
        input.setSiteSearchData(siteSearchData);
        input.setDisplayState(DisplayState.SUGGESTIONS);

        // 1st ESC: dismiss suggestions -> DRAFTING + STANDBY, keeping active site search chip.
        assertTrue(mMediator.handleEscPress());
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
        assertAutocompleteState(AutocompleteState.STANDBY);
        assertEquals(siteSearchData, input.getSiteSearchData());

        // 2nd ESC: revert changes -> restores initial URL and clears site search chip.
        clearInvocations(mAutocompleteCoordinator, mUrlCoordinator);
        assertTrue(mMediator.handleEscPress());
        assertNull(input.getSiteSearchData());
        assertEquals(input.getInitialUserText(), input.getUserText());
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
        assertAutocompleteState(AutocompleteState.STANDBY);
        verify(mUrlCoordinator)
                .setUrlBarData(
                        mUrlBarDataCaptor.capture(),
                        eq(ScrollType.NO_SCROLL),
                        eq(TextSelection.SELECT_ALL));
        assertEquals("en.wikipedia.org/wiki/Main_Page", mUrlBarDataCaptor.getValue().displayText);
        verify(mUrlCoordinator).setKeyboardVisibility(false);
        verify(mAutocompleteCoordinator, never()).endInput();
        verify(mUrlCoordinator, never()).endInput();

        // 3rd ESC: input matches initial and has no site search -> ends input.
        assertTrue(mMediator.handleEscPress());
        verify(mAutocompleteCoordinator, atLeastOnce()).endInput();
        verify(mUrlCoordinator).endInput();
    }

    @Test
    public void testEscapePress_activeSiteSearchWithMatchingUserTextRevertsChanges() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setInitialUserText("");
        input.setUserText("");
        input.setSiteSearchData(new SiteSearchData("@bookmarks", "Search Bookmarks"));
        input.setAutocompleteState(AutocompleteState.STANDBY);
        input.setDisplayState(DisplayState.DRAFTING);

        // Even though userText matches initialUserText, active site search should trigger
        // revertChanges() rather than immediately ending input.
        clearInvocations(mAutocompleteCoordinator, mUrlCoordinator);
        assertTrue(mMediator.handleEscPress());
        assertNull(input.getSiteSearchData());
        assertEquals("", input.getUserText());
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
        verify(mUrlCoordinator)
                .setUrlBarData(
                        mUrlBarDataCaptor.capture(),
                        eq(ScrollType.NO_SCROLL),
                        eq(TextSelection.SELECT_ALL));
        assertEquals("", mUrlBarDataCaptor.getValue().displayText);
        verify(mUrlCoordinator).setKeyboardVisibility(false);
        verify(mAutocompleteCoordinator, never()).endInput();
        verify(mUrlCoordinator, never()).endInput();

        // Next ESC ends input now that site search is cleared.
        assertTrue(mMediator.handleEscPress());
        verify(mAutocompleteCoordinator, atLeastOnce()).endInput();
        verify(mUrlCoordinator).endInput();
    }

    @Test
    public void testEscapePress_restoresFocusToTabAfterScrimDismissed() {
        AutocompleteInput input = new AutocompleteInput();
        input.setDisplayState(DisplayState.SUGGESTIONS);
        mMediator.beginInput(input);
        mScrimVisibilitySupplier.set(true);

        // 1st ESC: state -> STANDBY. Focus should NOT be restored.
        assertTrue(mMediator.handleEscPress());
        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ false);
        verify(mTabView, never()).requestFocus();

        // 2nd ESC: state -> STANDBY and text == initial -> defocus.
        assertTrue(mMediator.handleEscPress());

        // Focus should still NOT be restored yet (waiting for scrim hide).
        verify(mTabView, never()).requestFocus();

        // Simulate scrim dismissal.
        mScrimVisibilitySupplier.set(false);

        // Focus should now be restored to the tab view.
        verify(mTabView).requestFocus();
    }

    @Test
    public void testEscapePress_scrimShownAgain_cancelsFocusRestoration() {
        AutocompleteInput input = new AutocompleteInput();
        input.setDisplayState(DisplayState.SUGGESTIONS);
        mMediator.beginInput(input);

        // 1st ESC: state -> STANDBY.
        assertTrue(mMediator.handleEscPress());
        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ false);

        // 2nd ESC: defocus.
        assertTrue(mMediator.handleEscPress());

        // Simulate scrim shown again (user re-interaction).
        mScrimVisibilitySupplier.set(true);

        // Simulate scrim dismissal (animation finally completes).
        mScrimVisibilitySupplier.set(false);

        // Focus should NOT be restored because it was canceled by the show event.
        verify(mTabView, never()).requestFocus();
    }

    @Test
    public void testEscapePress_scrimNotShown_focusesImmediately() {
        doReturn(false).when(mScrimHandler).isScrimShown();

        AutocompleteInput input = new AutocompleteInput();
        input.setAutocompleteState(AutocompleteState.STANDBY);
        mMediator.beginInput(input);

        // Press Escape (simulates 3rd press).
        assertTrue(mMediator.handleEscPress());

        // Focus should be restored immediately because no scrim is showing.
        verify(mTabView).requestFocus();
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testOnKey_right() {
        doReturn(KeyEvent.KEYCODE_DPAD_RIGHT).when(mKeyEvent).getKeyCode();
        doReturn(true).when(mKeyEvent).hasNoModifiers();
        doReturn("a").when(mView).getText();
        doReturn(0).when(mView).getSelectionStart();
        doReturn(1).when(mView).getSelectionEnd();

        assertFalse(mMediator.onKey(mView, KeyEvent.KEYCODE_DPAD_RIGHT, mKeyEvent));

        doReturn(1).when(mView).getSelectionStart();
        assertTrue(mMediator.onKey(mView, KeyEvent.KEYCODE_DPAD_RIGHT, mKeyEvent));
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testOnKey_leftRtl() {
        doReturn(KeyEvent.KEYCODE_DPAD_LEFT).when(mKeyEvent).getKeyCode();
        doReturn(true).when(mKeyEvent).hasNoModifiers();
        doReturn("a").when(mView).getText();
        doReturn(0).when(mView).getSelectionStart();
        doReturn(1).when(mView).getSelectionEnd();
        doReturn(View.LAYOUT_DIRECTION_RTL).when(mView).getLayoutDirection();

        assertFalse(mMediator.onKey(mView, KeyEvent.KEYCODE_DPAD_LEFT, mKeyEvent));

        doReturn(1).when(mView).getSelectionStart();
        assertTrue(mMediator.onKey(mView, KeyEvent.KEYCODE_DPAD_LEFT, mKeyEvent));
    }

    @Test
    public void testOnKey_unhandled() {
        doReturn(KeyEvent.KEYCODE_BUTTON_14).when(mKeyEvent).getAction();
        assertFalse(mMediator.onKey(mView, KeyEvent.KEYCODE_BACK, mKeyEvent));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_ENTER_KEY_DOWN)
    public void testOnKey_enter_noSuggestionSelected() {
        setUpMediatorAndCoordinator();
        setUpEnterKeyEvent(9999L);

        assertTrue(mMediator.onKey(mView, KeyEvent.KEYCODE_ENTER, mKeyEvent));

        // Verify prefetch is triggered.
        verify(mAutocompleteCoordinator)
                .prefetchDefaultMatch(eq(9999L), eq(NavigationPredictor.ENTER_KEY_DOWN));

        // Verify navigation is triggered.
        verify(mAutocompleteCoordinator)
                .loadTypedOmniboxText(eq(9999L), eq(NavigationTarget.CURRENT_TAB));
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_ENTER_KEY_DOWN)
    public void testOnKey_enter_noSuggestionSelected_featureDisabled() {
        setUpMediatorAndCoordinator();
        setUpEnterKeyEvent(9999L);

        assertTrue(mMediator.onKey(mView, KeyEvent.KEYCODE_ENTER, mKeyEvent));

        // Verify prefetch is NOT triggered.
        verify(mAutocompleteCoordinator, never()).prefetchDefaultMatch(anyLong(), anyInt());

        // Verify navigation is triggered.
        verify(mAutocompleteCoordinator)
                .loadTypedOmniboxText(eq(9999L), eq(NavigationTarget.CURRENT_TAB));
    }

    @Test
    public void testOnImeActionKeyDown_urlBarSelected() {
        setUpMediatorAndCoordinator();
        // The result is recorded by the AutocompleteMediator.
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_RESULT)
                        .build();

        mMediator.onImeActionKeyDown(1234L);

        verify(mAutocompleteCoordinator).onImeActionKeyDown(1234L);
        histogramWatcher.assertExpected();
    }

    @Test
    public void testOnImeActionKeyDown_deleteButtonSelected() {
        setUpMediatorAndCoordinator();
        selectDeleteButton();
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        OmniboxMetrics.HISTOGRAM_IME_ACTION_KEY_DOWN_RESULT,
                        ImeActionKeyDownResult.DROPPED_URL_BAR_NOT_SELECTED);

        mMediator.onImeActionKeyDown(1234L);

        verify(mAutocompleteCoordinator, never()).onImeActionKeyDown(nullable(Long.class));
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_ENTER_KEY_DOWN)
    public void testOnKey_enter_deleteButtonSelected() {
        setUpMediatorAndCoordinator();
        selectDeleteButton();

        // Send ENTER KeyDown event to activate the selected Delete button.
        setUpEnterKeyEvent(0L);

        assertTrue(mMediator.onKey(mView, KeyEvent.KEYCODE_ENTER, mKeyEvent));

        // Verify Delete button activation was triggered (performClick).
        verify(mDeleteButton).performClick();

        // Verify prefetch was NOT triggered.
        verify(mAutocompleteCoordinator, never()).prefetchDefaultMatch(anyLong(), anyInt());

        // Verify UrlBar navigation was NOT triggered.
        verify(mAutocompleteCoordinator, never()).loadTypedOmniboxText(anyLong(), anyInt());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SEARCH_PREFETCH_ON_ENTER_KEY_DOWN)
    public void testOnKey_enter_suggestionSelected() {
        setUpMediatorAndCoordinator();
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        doReturn(true).when(mAutocompleteCoordinator).handleKeyEvent(anyInt(), any());

        // 1. Select a suggestion in the dropdown via DPAD_DOWN.
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        doReturn(KeyEvent.KEYCODE_DPAD_DOWN).when(mKeyEvent).getKeyCode();
        assertTrue(mMediator.onKey(mView, KeyEvent.KEYCODE_DPAD_DOWN, mKeyEvent));

        // 2. Press ENTER while the dropdown suggestion is selected.
        setUpEnterKeyEvent(9999L);
        assertTrue(mMediator.onKey(mView, KeyEvent.KEYCODE_ENTER, mKeyEvent));

        // Verify Enter is handled by the dropdown rather than prefetching the default match.
        verify(mAutocompleteCoordinator).handleKeyEvent(KeyEvent.KEYCODE_ENTER, mKeyEvent);
        verify(mAutocompleteCoordinator, never()).prefetchDefaultMatch(anyLong(), anyInt());
        verify(mAutocompleteCoordinator, never()).loadTypedOmniboxText(anyLong(), anyInt());
    }

    @Test
    public void testHandleTypingStarted_triggersFocusAnimation() {
        mMediator.addUrlFocusChangeListener(mUrlCoordinator);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        mMediator.setIsUrlBarFocusedWithoutAnimationsForTesting(true);

        // Typing started will emit suggestions changed.
        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ false);

        verify(mUrlCoordinator, times(2)).onUrlFocusChange(/* hasFocus= */ true);
    }

    @Test
    public void testUpdateColors_lightBrandedColor() {
        doReturn(Color.parseColor("#eaecf0" /*Light grey color*/))
                .when(mLocationBarDataProvider)
                .getPrimaryColor();

        mMediator.updateBrandedColorScheme();

        verify(mLocationBarLayout).setDeleteButtonTint(any(ColorStateList.class));
        verify(mStatusCoordinator).setBrandedColorScheme(BrandedColorScheme.LIGHT_BRANDED_THEME);
        verify(mAutocompleteCoordinator)
                .updateVisualsForState(BrandedColorScheme.LIGHT_BRANDED_THEME);
        assertEquals(
                BrandedColorScheme.LIGHT_BRANDED_THEME,
                mOmniboxResourceProvider.getBrandedColorScheme());
    }

    @Test
    public void testUpdateColors_darkBrandedColor() {
        doReturn(Color.BLACK).when(mLocationBarDataProvider).getPrimaryColor();

        mMediator.updateBrandedColorScheme();

        verify(mLocationBarLayout).setDeleteButtonTint(any(ColorStateList.class));
        verify(mStatusCoordinator).setBrandedColorScheme(BrandedColorScheme.DARK_BRANDED_THEME);
        verify(mAutocompleteCoordinator)
                .updateVisualsForState(BrandedColorScheme.DARK_BRANDED_THEME);
        assertEquals(
                BrandedColorScheme.DARK_BRANDED_THEME,
                mOmniboxResourceProvider.getBrandedColorScheme());
    }

    @Test
    public void testUpdateColors_incognito() {
        final int primaryColor =
                ChromeColors.getDefaultThemeColor(mContext, /* isIncognito= */ true);
        doReturn(primaryColor).when(mLocationBarDataProvider).getPrimaryColor();
        doReturn(true).when(mLocationBarDataProvider).isIncognitoBranded();

        mMediator.updateBrandedColorScheme();

        verify(mLocationBarLayout).setDeleteButtonTint(any(ColorStateList.class));
        verify(mStatusCoordinator).setBrandedColorScheme(BrandedColorScheme.INCOGNITO);
        verify(mAutocompleteCoordinator).updateVisualsForState(BrandedColorScheme.INCOGNITO);
        assertEquals(
                BrandedColorScheme.INCOGNITO, mOmniboxResourceProvider.getBrandedColorScheme());
    }

    @Test
    public void testUpdateColors_default() {
        mMediator.updateBrandedColorScheme();

        verify(mLocationBarLayout).setDeleteButtonTint(any(ColorStateList.class));
        verify(mStatusCoordinator).setBrandedColorScheme(BrandedColorScheme.APP_DEFAULT);
        verify(mAutocompleteCoordinator).updateVisualsForState(BrandedColorScheme.APP_DEFAULT);
        assertEquals(
                BrandedColorScheme.APP_DEFAULT, mOmniboxResourceProvider.getBrandedColorScheme());
    }

    @Test
    public void testUpdateColors_setColorScheme() {
        doReturn(Color.BLACK).when(mLocationBarDataProvider).getPrimaryColor();
        var url = JUnitTestGURLs.BLUE_1;
        UrlBarData urlBarData = UrlBarData.forUrl(url);
        doReturn(urlBarData).when(mLocationBarDataProvider).getUrlBarData();
        doReturn(url).when(mLocationBarDataProvider).getCurrentGurl();

        mMediator.updateBrandedColorScheme();
        verify(mLocationBarLayout).setDeleteButtonTint(any());
        verify(mStatusCoordinator).setBrandedColorScheme(BrandedColorScheme.DARK_BRANDED_THEME);
        verify(mAutocompleteCoordinator)
                .updateVisualsForState(BrandedColorScheme.DARK_BRANDED_THEME);
        assertEquals(
                BrandedColorScheme.DARK_BRANDED_THEME,
                mOmniboxResourceProvider.getBrandedColorScheme());
    }

    @Test
    public void testSetUrl() {
        mProfileSupplier.set(mProfile);
        mMediator.onFinishNativeInitialization();

        var url = JUnitTestGURLs.BLUE_1;
        UrlBarData urlBarData = UrlBarData.forUrl(url);
        mMediator.setUrl(url, urlBarData);

        // Assume that the URL bar is now focused without focus animations.
        mMediator.setIsUrlBarFocusedWithoutAnimationsForTesting(true);
        mMediator.beginOrResumeInput(/* activateNewSession= */ true);
        mMediator.setUrl(url, urlBarData);

        // Verify that setUrl() never clears focus when the URL bar is focused without animations.
        verify(mUrlCoordinator, never()).clearFocus();

        // Verify that setUrlBarData() was invoked exactly once, after the first invocation of
        // setUrl() when the URL bar was not focused.
        verify(mUrlCoordinator)
                .setUrlBarData(urlBarData, ScrollType.SCROLL_TO_TLD, TextSelection.SELECT_ALL);
    }

    @Test
    public void testBeginInput_focusedFromFakebox() {
        mMediator.onFinishNativeInitialization();
        mMediator.beginInput(
                new AutocompleteInput().setFocusReason(OmniboxFocusReason.FAKE_BOX_TAP));
        assertTrue(mMediator.didFocusUrlFromFakebox());
        verify(mUrlCoordinator).requestFocus();
    }

    @Test
    public void testBeginInput_recordsFocusReason() {
        mMediator.onFinishNativeInitialization();
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.OmniboxFocusReason", OmniboxFocusReason.FAKE_BOX_LONG_PRESS);
        mMediator.beginInput(
                new AutocompleteInput().setFocusReason(OmniboxFocusReason.FAKE_BOX_LONG_PRESS));
        watcher.assertExpected();
        assertTrue(mMediator.didFocusUrlFromFakebox());
        verify(mUrlCoordinator).requestFocus();
    }

    @Test
    public void testEndInput_notFocused() {
        mMediator.endInput();
        verify(mUrlCoordinator, never()).clearFocus();
    }

    @Test
    public void testEndInput_focusMovesToThief() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        mMediator.beginInput(input);
        mMediator.endInput();

        verify(mUrlCoordinator).clearFocus();
        verify(mFocusThief).requestFocus();
    }

    @Test
    public void testEndInputDeactivatesSession() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        mMediator.beginInput(input);
        assertTrue(mSessionState.isSessionActive());

        mMediator.endInput();
        assertFalse(mSessionState.isSessionActive());
    }

    @Test
    public void testBeginInput_NtpAIMode() {
        mMediator.onFinishNativeInitialization();
        mMediator.setProfile(mProfile);

        mMediator.beginInput(
                new AutocompleteInput()
                        .setFocusReason(OmniboxFocusReason.NTP_AI_MODE)
                        .setRequestType(AutocompleteRequestType.AI_MODE));
        verify(mUrlCoordinator).requestFocus();

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mFuseboxCoordinator).beginInput(mFuseboxSessionStateCaptor.capture());
        verify(mStatusCoordinator).beginInput(mFuseboxSessionStateCaptor.getValue());
        verify(mUrlCoordinator).beginInput(mFuseboxSessionStateCaptor.getValue());
        verify(mComposeboxBridge).enterExplicitAimMode();
        assertEquals(
                OmniboxFocusReason.NTP_AI_MODE,
                mFuseboxSessionStateCaptor.getValue().getAutocompleteInput().getFocusReason());
    }

    @Test
    public void testBeginInput_activeSession_ntpAiMode_entersExplicitAimMode() {
        mMediator.onFinishNativeInitialization();
        mMediator.beginInput(
                new AutocompleteInput(OmniboxFocusReason.OMNIBOX_TAP)
                        .setRequestType(AutocompleteRequestType.SEARCH));
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mComposeboxBridge, never()).enterExplicitAimMode();

        mMediator.beginInput(
                new AutocompleteInput(OmniboxFocusReason.NTP_AI_MODE)
                        .setRequestType(AutocompleteRequestType.AI_MODE));
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mComposeboxBridge).enterExplicitAimMode();
    }

    @Test
    public void testBeginInput_ntpGalleryChip_doesNotEnterExplicitAimMode() {
        mMediator.onFinishNativeInitialization();

        mMediator.beginInput(
                new AutocompleteInput(OmniboxFocusReason.NTP_GALLERY_CHIP_CLICKED)
                        .setRequestType(AutocompleteRequestType.AI_MODE));
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mComposeboxBridge, never()).enterExplicitAimMode();
    }

    @Test
    public void testBeginInput_ntpCreateImages_doesNotEnterExplicitAimMode() {
        mMediator.onFinishNativeInitialization();

        mMediator.beginInput(
                new AutocompleteInput(OmniboxFocusReason.NTP_AI_MODE)
                        .setRequestType(AutocompleteRequestType.IMAGE_GENERATION));
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mComposeboxBridge, never()).enterExplicitAimMode();
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testBeginInput_pastedText() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.beginInput(new AutocompleteInput().setUserText("pastedText"));
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mUrlCoordinator).requestFocus();

        verify(mAutocompleteCoordinator).beginInput(mFuseboxSessionStateCaptor.capture());
        verify(mUrlCoordinator).beginInput(mFuseboxSessionStateCaptor.getValue());
        assertEquals(
                "pastedText",
                mFuseboxSessionStateCaptor.getValue().getAutocompleteInput().getUserText());
    }

    @Test
    public void testBeginInput_initializationOrder() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.beginInput(new AutocompleteInput());
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mUrlCoordinator).beginInput(any());
        verify(mAutocompleteCoordinator).beginInput(any());
    }

    @Test
    public void testOnUrlFocusChange() {
        testOnUrlFocusChange(/* expectDesktopMode= */ false);
    }

    @Test
    public void testOnUrlFocusChange_isNotDesktopMode() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(false);
        testOnUrlFocusChange(/* expectDesktopMode= */ false);
    }

    @Test
    public void testOnUrlFocusChange_hasDesktopExperience() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        testOnUrlFocusChange(/* expectDesktopMode= */ true);
    }

    @Test
    public void testAnimateIconChanges_bottomToolbar() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsStateProvider).getControlsPosition();
        clearInvocations(mStatusCoordinator);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        verify(mStatusCoordinator).setShouldAnimateIconChanges(false);
    }

    @Test
    public void testAnimateIconChanges_desktopPlatform() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        clearInvocations(mStatusCoordinator);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        verify(mStatusCoordinator).setShouldAnimateIconChanges(false);
    }

    private void testOnUrlFocusChange(boolean expectDesktopMode) {
        mProfileSupplier.set(mProfile);
        doReturn(JUnitTestGURLs.BLUE_1).when(mLocationBarDataProvider).getCurrentGurl();
        mMediator.addUrlFocusChangeListener(mUrlCoordinator);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        assertTrue(mMediator.isUrlBarFocused());
        verify(mStatusCoordinator).setShouldAnimateIconChanges(true);
        verify(mUrlCoordinator).beginInput(any());
        verify(mUrlCoordinator).onUrlFocusChange(/* hasFocus= */ true);

        mMediator.finishUrlFocusChange(true, true);
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testOnUrlFocusChange_geolocation() {
        int primeCount = sGeoHeaderPrimeCount;
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.addUrlFocusChangeListener(mUrlCoordinator);
        doReturn(true).when(mLocationBarDataProvider).hasTab();
        doReturn(mTab).when(mLocationBarDataProvider).getTab();

        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        assertEquals(primeCount + 1, sGeoHeaderPrimeCount);
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testOnUrlFocusChange_geolocationPreNative() {
        OneshotSupplierImpl<TemplateUrlService> templateUrlServiceSupplier =
                new OneshotSupplierImpl<>();
        mMediator =
                new LocationBarMediator(
                        mContext,
                        mLocationBarLayout,
                        mLocationBarDataProvider,
                        mOmniboxResourceProvider,
                        mUiOverrides,
                        mProfileSupplier,
                        mNavigator,
                        templateUrlServiceSupplier,
                        mOverrideBackKeyBehaviorDelegate,
                        mWindowAndroid,
                        /* isTablet= */ false,
                        mLensController,
                        () -> mIsToolbarMicEnabled,
                        mEmbedderImpl,
                        mBrowserControlsStateProvider,
                        () -> mModalDialogManager,
                        mPageZoomIndicatorCoordinator,
                        mFuseboxCoordinator,
                        mFuseboxGuidedTourController,
                        mLocationBarEmbedder,
                        /* omniboxChipManager= */ null,
                        mScrimHandler,
                        mWindowHasFocusSupplier);
        mMediator.setCoordinators(mUrlCoordinator, mAutocompleteCoordinator, mStatusCoordinator);
        int primeCount = sGeoHeaderPrimeCount;
        mProfileSupplier.set(mProfile);
        mMediator.addUrlFocusChangeListener(mUrlCoordinator);
        doReturn(true).when(mLocationBarDataProvider).hasTab();
        doReturn(mTab).when(mLocationBarDataProvider).getTab();

        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        assertEquals(primeCount, sGeoHeaderPrimeCount);
        templateUrlServiceSupplier.set(mTemplateUrlService);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(primeCount + 1, sGeoHeaderPrimeCount);
    }

    @Test
    public void testOnUrlFocusChange_notFocusedTablet() {
        mProfileSupplier.set(mProfile);
        doReturn(mNewTabPageDelegate).when(mLocationBarDataProvider).getNewTabPageDelegate();
        mTabletMediator.addUrlFocusChangeListener(mUrlCoordinator);
        doReturn(true).when(mLocationBarDataProvider).hasTab();
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        UrlBarData urlBarData =
                UrlBarData.create(
                        /* url= */ null,
                        /* displayText= */ "text",
                        /* originStartIndex= */ 0,
                        /* originEndIndex= */ 0,
                        /* editingText= */ "text");
        doReturn(urlBarData).when(mLocationBarDataProvider).getUrlBarData();
        mTabletMediator.onUrlFocusChange(/* hasFocus= */ true);
        clearInvocations(mStatusCoordinator);

        mTabletMediator.onUrlFocusChange(/* hasFocus= */ false);

        assertFalse(mTabletMediator.isUrlBarFocused());
        verify(mStatusCoordinator).setShouldAnimateIconChanges(false);
        verify(mStatusCoordinator).endInput();
        verify(mUrlCoordinator).endInput();
        verify(mUrlCoordinator).onUrlFocusChange(/* hasFocus= */ false);
        verify(mUrlCoordinator, atLeastOnce())
                .setUrlBarData(urlBarData, ScrollType.SCROLL_TO_TLD, TextSelection.SELECT_ALL);
    }

    @Test
    public void testHandleUrlFocusAnimation_tablet() {
        doReturn(mNewTabPageDelegate).when(mLocationBarDataProvider).getNewTabPageDelegate();
        doAnswer(
                        invocation -> {
                            ((Rect) invocation.getArgument(0)).set(0, 0, 10, 10);
                            return null;
                        })
                .when(mRootView)
                .getLocalVisibleRect(any());

        mTabletMediator.addUrlFocusChangeListener(mUrlCoordinator);
        mTabletMediator.handleUrlFocusAnimation(/* hasFocus= */ true);

        verify(mUrlCoordinator).onUrlFocusChange(/* hasFocus= */ true);
        verify(mUrlAnimator).start();
        verify(mUrlAnimator).setDuration(anyLong());
        verify(mUrlAnimator).addListener(any());
    }

    @Test
    public void testHandleUrlFocusAnimation_ntp() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        doReturn(mNewTabPageDelegate).when(mLocationBarDataProvider).getNewTabPageDelegate();

        mTabletMediator.addUrlFocusChangeListener(mUrlCoordinator);
        mTabletMediator.handleUrlFocusAnimation(/* hasFocus= */ true);

        verify(mUrlCoordinator).onUrlFocusChange(/* hasFocus= */ true);
        verify(mUrlAnimator, never()).start();
        verify(mUrlAnimator, never()).setDuration(anyLong());
        verify(mUrlAnimator, never()).addListener(any());
    }

    @Test
    public void testHandleUrlFocusAnimation_phone() {
        mMediator.addUrlFocusChangeListener(mUrlCoordinator);
        mMediator.handleUrlFocusAnimation(/* hasFocus= */ true);

        verify(mUrlCoordinator).onUrlFocusChange(/* hasFocus= */ true);
        verify(mUrlAnimator, never()).start();
        verify(mUrlAnimator, never()).setDuration(anyLong());
        verify(mUrlAnimator, never()).addListener(any());
    }

    @Test
    public void testSetUrlFocusChangeInProgress() {
        OmniboxFeatures.setDebounceKeyboardVisibilityForTesting(false);
        mMediator.addUrlFocusChangeListener(mUrlCoordinator);
        mMediator.setUrlFocusChangeInProgress(/* inProgress= */ true);
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        AccessibilityStateTestHelper.setAccessibilityEnabledForTesting(true);
        mMediator.beginInput(
                new AutocompleteInput()
                        .setUserText("text")
                        .setFocusReason(OmniboxFocusReason.FAKE_BOX_TAP));
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        mMediator.setUrlFocusChangeInProgress(/* inProgress= */ false);

        verify(mUrlCoordinator).onUrlAnimationFinished(true);
        verify(mUrlCoordinator).clearFocus();
        // The first invocation of requestFocus() is from setUrlBarFocus, which we use above to set
        // mUrlFocusedFromFakebox to true.
        verify(mUrlCoordinator, times(2)).requestFocus();

        verify(mAutocompleteCoordinator, atLeastOnce())
                .beginInput(mFuseboxSessionStateCaptor.capture());
        assertEquals(
                "text", mFuseboxSessionStateCaptor.getValue().getAutocompleteInput().getUserText());
    }

    @Test
    public void testSetUrlFocusChangeInProgress_accessibilityWorkaroundSuppressedByFlag() {
        OmniboxFeatures.setDebounceKeyboardVisibilityForTesting(true);
        OmniboxFeatures.setDebounceKeyboardVisibilityInUrlBarForTesting(false);
        assertFalse(OmniboxFeatures.shouldDebounceKeyboardVisibilityInUrlBar());
        mMediator.addUrlFocusChangeListener(mUrlCoordinator);
        mMediator.setUrlFocusChangeInProgress(/* inProgress= */ true);
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        AccessibilityStateTestHelper.setAccessibilityEnabledForTesting(true);
        mMediator.beginInput(
                new AutocompleteInput()
                        .setUserText("text")
                        .setFocusReason(OmniboxFocusReason.FAKE_BOX_TAP));
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        clearInvocations(mUrlCoordinator);

        mMediator.setUrlFocusChangeInProgress(/* inProgress= */ false);

        // The UrlBar must never be blurred: UrlBarCoordinator hides the keyboard on blur, and
        // nothing re-shows it afterwards. See crbug.com/534375541.
        verify(mUrlCoordinator, never()).clearFocus();
        verify(mUrlCoordinator, never()).requestFocus();
        verify(mUrlCoordinator).onUrlAnimationFinished(true);
    }

    @Test
    public void testSetUrlFocusChangeInProgress_accessibilityWorkaroundPreservesSession() {
        OmniboxFeatures.setDebounceKeyboardVisibilityForTesting(false);
        mMediator.addUrlFocusChangeListener(mUrlCoordinator);
        mMediator.setUrlFocusChangeInProgress(/* inProgress= */ true);
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        AccessibilityStateTestHelper.setAccessibilityEnabledForTesting(true);
        mMediator.beginInput(
                new AutocompleteInput()
                        .setUserText("text")
                        .setFocusReason(OmniboxFocusReason.FAKE_BOX_TAP));
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        doAnswer(
                        invocation -> {
                            mMediator.onUrlFocusChange(/* hasFocus= */ false);
                            return null;
                        })
                .when(mUrlCoordinator)
                .clearFocus();

        doAnswer(
                        invocation -> {
                            mMediator.onUrlFocusChange(/* hasFocus= */ true);
                            return null;
                        })
                .when(mUrlCoordinator)
                .requestFocus();

        clearInvocations(mAutocompleteCoordinator);

        doReturn(mOmniboxAnimator)
                .when(mAutocompleteCoordinator)
                .setupSuggestionsListShowAnimation();
        mMediator.setUrlFocusChangeInProgress(/* inProgress= */ false);

        verify(mUrlCoordinator).clearFocus();
        verify(mUrlCoordinator, times(2)).requestFocus();
        verify(mAutocompleteCoordinator, never()).endInput();
    }

    @Test
    public void testMicUpdatedAfterEventTriggered() {
        mMediator.onVoiceAvailabilityImpacted();
        verify(mLocationBarLayout, atLeast(1)).setMicButtonVisibility(false);
        verify(mLocationBarLayout, never()).setMicButtonVisibility(true);

        clearInvocations(mLocationBarLayout);
        doReturn(mDeleteButton).when(mLocationBarLayout).getDeleteButton();
        doReturn(mUrlBar).when(mLocationBarLayout).getUrlBar();
        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);
        mMediator.onFinishNativeInitialization();
        mMediator.onVoiceAvailabilityImpacted();

        verify(mLocationBarLayout, atLeast(1)).setMicButtonVisibility(false);
        verify(mLocationBarLayout, never()).setMicButtonVisibility(true);

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        doReturn(true).when(mVoiceRecognitionHandler).isVoiceSearchEnabled();
        mMediator.onVoiceAvailabilityImpacted();

        verify(mLocationBarLayout).setMicButtonVisibility(true);
    }

    @Test
    public void testButtonVisibility_phone() {
        // Regression test for phones: toolbar mic visibility shouldn't impact the location
        // bar mic.
        verifyPhoneMicButtonVisibility();
    }

    @Test
    public void testButtonVisibility_phone_toolbarMicEnabled() {
        // Regression test for phones: toolbar mic visibility shouldn't impact the location
        // bar mic.
        mIsToolbarMicEnabled = true;
        verifyPhoneMicButtonVisibility();
    }

    @Test
    public void testOnUrlFocusChange_setEmptyUrl_deleteButtonNotVisible() {
        mMediator.onFinishNativeInitialization();
        mMediator.setIsUrlBarFocusedWithoutAnimationsForTesting(false);
        mMediator.onUrlFocusChange(/* hasFocus= */ false);
        clearInvocations(mLocationBarLayout, mUrlCoordinator);

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mUrlCoordinator).beginInput(any());
        verify(mLocationBarLayout, atLeastOnce()).setDeleteButtonVisibility(false);
        verify(mLocationBarLayout, never()).setDeleteButtonVisibility(true);
    }

    @Test
    public void testOnUrlFocusChange_setNonEmptyUrl_deleteButtonVisible() {
        mMediator.onFinishNativeInitialization();
        mMediator.setIsUrlBarFocusedWithoutAnimationsForTesting(false);
        mMediator.onUrlFocusChange(/* hasFocus= */ false);

        /* Simulate desktop-like behaviour, where the userText is filled in. */
        mSessionState.getAutocompleteInput().setUserText("google.com");
        doReturn("google.com").when(mUrlCoordinator).getTextWithAutocomplete();
        clearInvocations(mLocationBarLayout, mUrlCoordinator);

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mUrlCoordinator).beginInput(any());
        verify(mLocationBarLayout, atLeastOnce()).setDeleteButtonVisibility(true);
        verify(mLocationBarLayout, never()).setDeleteButtonVisibility(false);
    }

    private void verifyPhoneMicButtonVisibility() {
        VoiceRecognitionHandler voiceRecognitionHandler = mock(VoiceRecognitionHandler.class);
        mMediator.setVoiceRecognitionHandlerForTesting(voiceRecognitionHandler);
        mMediator.onFinishNativeInitialization();
        clearInvocations(mLocationBarLayout);
        doReturn(mDeleteButton).when(mLocationBarLayout).getDeleteButton();
        doReturn(mUrlBar).when(mLocationBarLayout).getUrlBar();

        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setDeleteButtonVisibility(false);

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();
        doReturn(true).when(voiceRecognitionHandler).isVoiceSearchEnabled();
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setMicButtonVisibility(true);
        verify(mLocationBarLayout, never()).setDeleteButtonVisibility(true);

        doReturn("text").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setDeleteButtonVisibility(true);
    }

    @Test
    public void testMicButtonVisibility_toolbarMicDisabled_tablet() {
        verifyMicButtonVisibilityWhenFocusChanges(true);
    }

    @Test
    public void testMicButtonVisibility_toolbarMicEnabled_tablet() {
        mIsToolbarMicEnabled = true;
        verifyMicButtonVisibilityWhenFocusChanges(false);
    }

    @Test
    public void testMicButtonVisibility_toolbarMicEnabled_tablet_aimRequest() {
        mIsToolbarMicEnabled = true;
        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        verifyMicButtonVisibilityWhenFocusChanges(true);
    }

    // Sets up and executes a test for visibility of a mic button on a tablet.
    // The mic button should not be visible if toolbar mic is visible as well.
    private void verifyMicButtonVisibilityWhenFocusChanges(boolean shouldBeVisible) {
        VoiceRecognitionHandler voiceRecognitionHandler = mock(VoiceRecognitionHandler.class);
        mTabletMediator.setVoiceRecognitionHandlerForTesting(voiceRecognitionHandler);
        mTabletMediator.onFinishNativeInitialization();
        mTabletMediator.setShouldShowButtonsWhenUnfocusedForTablet(true);
        mTabletMediator.setIsUrlBarFocusedWithoutAnimationsForTesting(true);
        mTabletMediator.beginOrResumeInput(/* activateNewSession= */ true);
        mTabletMediator.onUrlFocusChange(/* hasFocus= */ true);
        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();
        doReturn(true).when(voiceRecognitionHandler).isVoiceSearchEnabled();
        clearInvocations(mLocationBarTablet);
        doReturn(mDeleteButton).when(mLocationBarTablet).getDeleteButton();
        doReturn(mUrlBar).when(mLocationBarTablet).getUrlBar();

        mTabletMediator.updateButtonVisibility();
        updateTabletWidthConsumers(mTabletMediator);
        ArgumentCaptor<Boolean> captor = ArgumentCaptor.forClass(Boolean.class);
        verify(mLocationBarTablet, atLeastOnce()).setMicButtonVisibility(captor.capture());
        verify(mLocationBarEmbedder, atLeastOnce()).onWidthConsumerVisibilityChanged();
        assertEquals(shouldBeVisible, captor.getValue());
    }

    @Test
    public void testLensButtonVisibility_lensDisabled_tablet() {
        doReturn(false).when(mLensController).isLensEnabled(any());
        verifyLensButtonVisibilityWhenFocusChanges(false, "");
    }

    @Test
    public void testLensButtonVisibility_lensEnabled_tablet() {
        doReturn(true).when(mLensController).isLensEnabled(any());
        verifyLensButtonVisibilityWhenFocusChanges(true, "");
    }

    @Test
    public void testLensButtonVisibility_lensDisabledWithInputText_tablet() {
        doReturn(false).when(mLensController).isLensEnabled(any());
        verifyLensButtonVisibilityWhenFocusChanges(false, "text");
    }

    @Test
    public void testLensButtonVisibility_lensEnabledWithInputText_tablet() {
        // Do not show lens when the omnibox already has input.
        doReturn(true).when(mLensController).isLensEnabled(any());
        verifyLensButtonVisibilityWhenFocusChanges(false, "text");
    }

    @Test
    public void testLensButtonVisibility_lensEnabled_suppressedByUiOverrides() {
        mUiOverrides.setLensEntrypointAllowed(false);
        verifyLensButtonVisibilityWhenFocusChanges(false, "");
    }

    @Test
    public void testLensButtonVisibility_lensEnabled_suppressedWhenAndroidAutoProjected() {
        doReturn(true).when(mLensController).isLensEnabled(any());
        BrowserUiUtils.setIsAndroidAutoProjectedForTesting(false);
        verifyLensButtonVisibilityWhenFocusChanges(/* shouldBeVisible= */ true, "");

        BrowserUiUtils.setIsAndroidAutoProjectedForTesting(true);
        verifyLensButtonVisibilityWhenFocusChanges(/* shouldBeVisible= */ false, "");
    }

    private void verifyLensButtonVisibilityWhenFocusChanges(
            boolean shouldBeVisible, String inputText) {
        mTabletMediator.resetLastCachedIsLensOnOmniboxEnabledForTesting();
        mTabletMediator.setLensControllerForTesting(mLensController);
        mTabletMediator.onFinishNativeInitialization();
        mTabletMediator.setShouldShowButtonsWhenUnfocusedForTablet(true);
        mTabletMediator.setIsUrlBarFocusedWithoutAnimationsForTesting(true);
        mTabletMediator.onUrlFocusChange(/* hasFocus= */ true);
        doReturn(inputText).when(mUrlCoordinator).getTextWithAutocomplete();
        clearInvocations(mLocationBarTablet);
        doReturn(mDeleteButton).when(mLocationBarTablet).getDeleteButton();
        doReturn(mUrlBar).when(mLocationBarTablet).getUrlBar();

        mTabletMediator.updateButtonVisibility();
        updateTabletWidthConsumers(mTabletMediator);
        ArgumentCaptor<Boolean> captor = ArgumentCaptor.forClass(Boolean.class);
        verify(mLocationBarTablet, atLeastOnce()).setLensButtonVisibility(captor.capture());
        verify(mLocationBarEmbedder, atLeastOnce()).onWidthConsumerVisibilityChanged();
        assertEquals(shouldBeVisible, captor.getValue());
    }

    @Test
    public void testButtonVisibility_showMicUnfocused() {
        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);
        mMediator.onFinishNativeInitialization();
        mTabletMediator.setShouldShowButtonsWhenUnfocusedForTablet(false);
        mMediator.setShouldShowMicButtonWhenUnfocusedForPhone(true);
        doReturn(true).when(mVoiceRecognitionHandler).isVoiceSearchEnabled();

        mMediator.updateButtonVisibility();
        updateTabletWidthConsumers(mTabletMediator);
        verify(mLocationBarLayout, atLeastOnce()).setMicButtonVisibility(mBooleanCaptor.capture());
        verify(mLocationBarEmbedder, atLeastOnce()).onWidthConsumerVisibilityChanged();
        assertTrue(mBooleanCaptor.getValue());
    }

    @Test
    public void testButtonVisibility_showMicUnfocused_toolbarMicDisabled_tablet() {
        verifyMicButtonVisibilityWhenShowMicUnfocused(true);
    }

    @Test
    public void testButtonVisibility_showMicUnfocused_suppressedByUiOverrides() {
        mUiOverrides.setVoiceEntrypointAllowed(false);
        verifyMicButtonVisibilityWhenShowMicUnfocused(false);
    }

    @Test
    public void testButtonVisibility_showMicUnfocused_toolbarMicEnabled_tablet() {
        mIsToolbarMicEnabled = true;
        verifyMicButtonVisibilityWhenShowMicUnfocused(false);
    }

    private void verifyMicButtonVisibilityWhenShowMicUnfocused(boolean shouldBeVisible) {
        mTabletMediator.onFinishNativeInitialization();
        mTabletMediator.setShouldShowButtonsWhenUnfocusedForTablet(false);
        mTabletMediator.setShouldShowMicButtonWhenUnfocusedForTesting(true);
        VoiceRecognitionHandler voiceRecognitionHandler = mock(VoiceRecognitionHandler.class);
        mTabletMediator.setVoiceRecognitionHandlerForTesting(voiceRecognitionHandler);
        doReturn(true).when(voiceRecognitionHandler).isVoiceSearchEnabled();
        clearInvocations(mLocationBarTablet);
        doReturn(mDeleteButton).when(mLocationBarTablet).getDeleteButton();
        doReturn(mUrlBar).when(mLocationBarTablet).getUrlBar();

        mTabletMediator.updateButtonVisibility();
        updateTabletWidthConsumers(mTabletMediator);
        ArgumentCaptor<Boolean> captor = ArgumentCaptor.forClass(Boolean.class);
        verify(mLocationBarTablet, atLeastOnce()).setMicButtonVisibility(captor.capture());
        verify(mLocationBarEmbedder, atLeastOnce()).onWidthConsumerVisibilityChanged();
        assertEquals(shouldBeVisible, captor.getValue());
    }

    @Test
    public void testButtonVisibility_tablet() {
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        mTabletMediator.onFinishNativeInitialization();
        clearInvocations(mLocationBarTablet);
        doReturn(mDeleteButton).when(mLocationBarTablet).getDeleteButton();
        doReturn(mUrlBar).when(mLocationBarTablet).getUrlBar();
        int buttonWidth =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.location_bar_action_icon_width);
        mTabletMediator
                .getBookmarkButtonToolbarWidthConsumerForTesting()
                .updateVisibility(buttonWidth);
        mTabletMediator.updateButtonVisibility();

        verify(mLocationBarTablet).setMicButtonVisibility(false);
        verify(mLocationBarTablet, times(2)).setBookmarkButtonVisibility(true);
        verify(mLocationBarEmbedder, atLeastOnce()).onWidthConsumerVisibilityChanged();
    }

    @Test
    public void testButtonVisibility_tabletDontShowUnfocused() {
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        mTabletMediator.onFinishNativeInitialization();
        mTabletMediator.setShouldShowButtonsWhenUnfocusedForTablet(false);
        clearInvocations(mLocationBarTablet);
        doReturn(mDeleteButton).when(mLocationBarTablet).getDeleteButton();
        doReturn(mUrlBar).when(mLocationBarTablet).getUrlBar();
        mTabletMediator.updateButtonVisibility();

        verify(mLocationBarTablet).setMicButtonVisibility(false);
        verify(mLocationBarTablet).setBookmarkButtonVisibility(false);
        verify(mLocationBarEmbedder, atLeastOnce()).onWidthConsumerVisibilityChanged();
    }

    @Test
    public void testOnTouchAfterFocus_triggerUrlFocusChange() {
        mMediator.onFinishNativeInitialization();
        doReturn("").when(mUrlCoordinator).getTextWithoutAutocomplete();
        mMediator.addUrlFocusChangeListener(mUrlCoordinator);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        mMediator.setIsUrlBarFocusedWithoutAnimationsForTesting(true);
        mMediator.onTouchAfterFocus();
    }

    @Test
    public void testOnTouchAfterFocus_notHandled_focusedViaTap() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        assertTrue(mMediator.isUrlBarFocused());
        assertEquals(
                OmniboxFocusReason.OMNIBOX_TAP,
                mSessionState.getAutocompleteInput().getFocusReason());
        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.STANDBY);

        mMediator.onTouchAfterFocus();

        assertAutocompleteState(AutocompleteState.STANDBY);
    }

    @Test
    public void testOnTouchAfterFocus_notHandled_notInStandby() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);

        mMediator.showUrlBarCursorWithoutFocusAnimations();
        assertEquals(
                OmniboxFocusReason.DEFAULT_WITH_HARDWARE_KEYBOARD,
                mSessionState.getAutocompleteInput().getFocusReason());
        assertAutocompleteState(AutocompleteState.STANDBY);

        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);

        mMediator.onTouchAfterFocus();

        assertAutocompleteState(AutocompleteState.ENABLED);
    }

    @Test
    public void testOnTouchAfterFocus_withHardwareKeyboard_triggersSuggestions() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);

        // Start session with hardware keyboard focus (goes to STANDBY)
        mMediator.showUrlBarCursorWithoutFocusAnimations();
        assertTrue(mSessionState.isSessionActive());
        assertAutocompleteState(AutocompleteState.STANDBY);
        assertEquals(
                OmniboxFocusReason.DEFAULT_WITH_HARDWARE_KEYBOARD,
                mSessionState.getAutocompleteInput().getFocusReason());

        // Verify autocomplete hasn't started suggestions yet (we are in STANDBY)
        // Wait, beginInput was called once during showUrlBarCursorWithoutFocusAnimations.
        // It should have called mAutocompleteCoordinator.beginInput.
        verify(mAutocompleteCoordinator).beginInput(any());

        // Now touch it. This should trigger suggestions (transition to ENABLED and call
        // beginOrResumeInput)
        mMediator.onTouchAfterFocus();

        // It should have transitioned to ENABLED
        assertAutocompleteState(AutocompleteState.ENABLED);
        // Focus reason should be updated
        assertEquals(
                OmniboxFocusReason.TAP_AFTER_FOCUS_FROM_KEYBOARD,
                mSessionState.getAutocompleteInput().getFocusReason());

        // In the streamlined architecture, onTouchAfterFocus transitions state without
        // calling beginOrResumeInput again.
        verify(mAutocompleteCoordinator).beginInput(any());
    }

    @Test
    public void testOnTouchAfterFocus_withoutHardwareKeyboard_doesNotTriggerSuggestions() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        // Start a regular session (focus reason will be OMNIBOX_TAP by default, but we need it to
        // be in STANDBY to not return early on that check)
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setFocusReason(OmniboxFocusReason.OMNIBOX_TAP);
        input.setAutocompleteState(AutocompleteState.STANDBY);
        mMediator.beginInput(input);

        verify(mAutocompleteCoordinator).beginInput(any());

        // Touch it. It should return early because focus reason is not
        // DEFAULT_WITH_HARDWARE_KEYBOARD.
        mMediator.onTouchAfterFocus();

        // AutocompleteState should remain STANDBY
        assertAutocompleteState(AutocompleteState.STANDBY);

        // mAutocompleteCoordinator.beginInput should NOT have been called again.
        verify(mAutocompleteCoordinator).beginInput(any());
    }

    @Test
    public void testFusedLocationProvider() {
        mProfileSupplier.set(mProfile);
        mMediator.onFinishNativeInitialization();
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(1, sGeoHeaderPrimeCount);

        mMediator.onPauseWithNative();
        assertEquals(1, sGeoHeaderStopCount);
        assertEquals(1, sGeoHeaderPrimeCount);

        mMediator.onResumeWithNative();
        assertEquals(2, sGeoHeaderPrimeCount);
        assertEquals(1, sGeoHeaderStopCount);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void navigateButtonVisibility() {
        mMediator.onFinishNativeInitialization();
        mMediator.setProfile(mProfile);
        doReturn("text").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        var state = mSessionState;
        state.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);
        assertTrue(mNavigateButtonIsVisible);

        state.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        assertTrue(mNavigateButtonIsVisible);

        state.getAutocompleteInput().setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        assertTrue(mNavigateButtonIsVisible);
    }

    @Test
    public void testBeginOrResumeInput_updatesModeImmediately() {
        mMediator.onFinishNativeInitialization();
        mMediator.setProfile(mProfile);
        AtomicInteger callbackMode = new AtomicInteger(FulfillmentMode.SRP);
        mMediator.setOnFulfillmentModeChangedListener(callbackMode::set);
        FuseboxSessionState state = mSessionState;

        state.getAutocompleteInput().setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        assertEquals(FulfillmentMode.AIM, callbackMode.get());
        verify(mLocationBarLayout).onFulfillmentModeChanged(FulfillmentMode.AIM);

        mMediator.onUrlFocusChange(/* hasFocus= */ false);
        state.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        assertEquals(FulfillmentMode.SRP, callbackMode.get());
        verify(mLocationBarLayout).onFulfillmentModeChanged(FulfillmentMode.SRP);
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testGlifActivation_dynamicEnabled_tracksFulfillmentState() {
        mMediator.onFinishNativeInitialization();
        mMediator.setProfile(mProfile);
        AtomicInteger callbackMode = new AtomicInteger(FulfillmentMode.SRP);
        mMediator.setOnFulfillmentModeChangedListener(callbackMode::set);
        SettableMonotonicObservableSupplier<InputState> inputStateSupplier =
                ObservableSuppliers.createMonotonic();
        doReturn(inputStateSupplier).when(mComposeboxBridge).getInputStateSupplier();
        inputStateSupplier.set(new InputStateBuilder().withWillFulfillInAim(false).build());
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        RobolectricUtil.runAllBackgroundAndUi();
        clearInvocations(mLocationBarLayout);

        // SRP-routed tool does not activate GLIF while willFulfillInAim is false.
        mSessionState
                .getAutocompleteInput()
                .setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        assertEquals(FulfillmentMode.SRP, callbackMode.get());
        verify(mLocationBarLayout, never()).onFulfillmentModeChanged(FulfillmentMode.AIM);

        // Flipping InputState to AIM activates GLIF on both layout and toolbar listener.
        inputStateSupplier.set(new InputStateBuilder().withWillFulfillInAim(true).build());
        assertEquals(FulfillmentMode.AIM, callbackMode.get());
        verify(mLocationBarLayout).onFulfillmentModeChanged(FulfillmentMode.AIM);

        // Flipping InputState back to SRP deactivates GLIF even while still in a tool mode.
        clearInvocations(mLocationBarLayout);
        inputStateSupplier.set(new InputStateBuilder().withWillFulfillInAim(false).build());
        assertEquals(FulfillmentMode.SRP, callbackMode.get());
        verify(mLocationBarLayout).onFulfillmentModeChanged(FulfillmentMode.SRP);

        // Ending input removes the fulfillment observer from the session.
        mMediator.endInput();
        assertFalse(mSessionState.getFulfillmentModeSupplier().hasObservers());
    }

    @Test
    public void testDeleteButtonClicked() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        AutocompleteInput input = new AutocompleteInput().setUserText("test query");
        mMediator.beginInput(input);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mAutocompleteCoordinator).beginInput(mFuseboxSessionStateCaptor.capture());
        assertEquals(
                "test query",
                mFuseboxSessionStateCaptor.getValue().getAutocompleteInput().getUserText());
        clearInvocations(mAutocompleteCoordinator, mUrlCoordinator);

        mMediator.deleteButtonClicked(null);
        assertEquals(
                "", mFuseboxSessionStateCaptor.getValue().getAutocompleteInput().getUserText());
        verify(mUrlCoordinator).setUrlBarData(mUrlBarDataCaptor.capture(), anyInt(), any());
        assertTrue(mUrlBarDataCaptor.getValue().displayText.isEmpty());
        verify(mUrlCoordinator).requestAccessibilityFocus();
    }

    @Test
    public void testInstallButtonClicked() {
        mMediator.installButtonClicked(null);
        verify(mAddToHomescreenCoordinator).showForAppMenu(AppMenuVerbiage.APP_MENU_OPTION_INSTALL);
    }

    @Test
    public void testRestoringText() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        doReturn(JUnitTestGURLs.NTP_URL).when(mLocationBarDataProvider).getCurrentGurl();
        mTabletMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        RobolectricUtil.runAllBackgroundAndUi();

        // Simulate typing in current tab.
        String newText = "new text";
        mMediator.beginInput(new AutocompleteInput().setUserText(newText));
        ShadowLooper.runUiThreadTasks();

        // Set up and switch to a different tab (we technically only need fusebox session state).
        FuseboxSessionState previousTabSessionState = new FuseboxSessionState();
        doReturn(previousTabSessionState).when(mLocationBarDataProvider).getFuseboxSessionState();
        mTabletMediator.onTabChanged(null);

        // Simulate typing in the other tab.
        String previousText = "previous text";
        mMediator.beginInput(new AutocompleteInput().setUserText(previousText));
        ShadowLooper.runUiThreadTasks();

        // Emulate a tab switch back to original tab (again, fusebox session state suffices).
        doReturn(mSessionState).when(mLocationBarDataProvider).getFuseboxSessionState();
        mTabletMediator.onTabChanged(null);
        ShadowLooper.runUiThreadTasks();

        verify(mAutocompleteCoordinator, atLeastOnce())
                .beginInput(mFuseboxSessionStateCaptor.capture());
        assertEquals(
                newText,
                mFuseboxSessionStateCaptor.getValue().getAutocompleteInput().getUserText());
    }

    @Test
    public void testOnTabChanged_uneditedInitialTextOfOtherPage_endsRetainedSession() {
        activateSessionWithInitialTextOfPage(JUnitTestGURLs.URL_1);

        switchToSessionTabShowing(JUnitTestGURLs.URL_2);

        assertFalse(mSessionState.isSessionActive());
        verify(mAutocompleteCoordinator, never()).beginInput(any());
    }

    @Test
    public void testOnTabChanged_uneditedInitialTextOfSamePage_restoresRetainedSession() {
        activateSessionWithInitialTextOfPage(JUnitTestGURLs.URL_1);
        String initialText = mSessionState.getAutocompleteInput().getInitialUserText();

        switchToSessionTabShowing(JUnitTestGURLs.URL_1);

        assertTrue(mSessionState.isSessionActive());
        assertUserText(initialText);
        verify(mAutocompleteCoordinator, atLeastOnce()).beginInput(any());
    }

    @Test
    public void testOnTabChanged_editedTextOnOtherPage_restoresRetainedSession() {
        activateSessionWithInitialTextOfPage(JUnitTestGURLs.URL_1);
        mSessionState.getAutocompleteInput().setUserText(TEST_USER_TEXT);

        switchToSessionTabShowing(JUnitTestGURLs.URL_2);

        assertTrue(mSessionState.isSessionActive());
        assertUserText(TEST_USER_TEXT);
        verify(mAutocompleteCoordinator, atLeastOnce()).beginInput(any());
    }

    @Test
    public void testRestoringTextAndEditingStateOnTablet() {
        // Recreate mediator to respect the overridden feature flag and params.
        mTabletMediator = createTabletMediator();
        mTabletMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        RobolectricUtil.runAllBackgroundAndUi();

        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        doReturn(mNewTabPageDelegate).when(mLocationBarDataProvider).getNewTabPageDelegate();
        doReturn(JUnitTestGURLs.NTP_URL).when(mLocationBarDataProvider).getCurrentGurl();

        // Prepare a session state to be restored.
        String newText = "new text";
        doReturn(newText).when(mUrlCoordinator).getTextWithoutAutocomplete();
        final int newSelectionStart = 2;
        final int newSelectionEnd = 6;
        var newState = mSessionState;
        newState.getAutocompleteInput().setUserText(newText);
        newState.getAutocompleteInput()
                .setSelection(new TextSelection(newSelectionStart, newSelectionEnd));
        activateSessionState(/* webContents= */ null);

        FuseboxSessionState previousState = new FuseboxSessionState();
        doReturn(previousState).when(mLocationBarDataProvider).getFuseboxSessionState();

        // Emulate a state where the omnibox is focused and user has typed a text.
        mTabletMediator.onUrlFocusChange(/* hasFocus= */ true);
        String previousText = "previous text";
        final int previousSelectionStart = 1;
        final int previousSelectionEnd = 5;

        // Note: input state is tracked by autocomplete.
        previousState.getAutocompleteInput().setUserText(previousText);
        doReturn(previousSelectionStart).when(mUrlCoordinator).getSelectionStart();
        doReturn(previousSelectionEnd).when(mUrlCoordinator).getSelectionEnd();

        // Restore the original session state.
        doReturn(newState).when(mLocationBarDataProvider).getFuseboxSessionState();
        mTabletMediator.onTabChanged(null);
        mTabletMediator.onUrlChanged(true);

        verify(mAutocompleteCoordinator, atLeastOnce())
                .beginInput(mFuseboxSessionStateCaptor.capture());
        assertEquals(
                newText,
                mFuseboxSessionStateCaptor.getValue().getAutocompleteInput().getUserText());

        // The state for previousTab was saved.
        assertTrue(previousState.isSessionActive());
        assertEquals(previousText, previousState.getAutocompleteInput().getUserText());
        assertEquals(
                previousSelectionStart, previousState.getAutocompleteInput().getSelection().from);
        assertEquals(previousSelectionEnd, previousState.getAutocompleteInput().getSelection().to);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testNavigateButton_showsWhenExpandedAndFocusedWithText() {
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        doReturn("text").when(mUrlCoordinator).getTextWithAutocomplete();

        mMediator.updateButtonVisibility();
        assertTrue(mNavigateButtonIsVisible);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testNavigateButton_hidesWhenExpandedAndFocusedWithoutText() {
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();
        mHasAttachmentsSupplier.set(false);

        mMediator.updateButtonVisibility();
        assertFalse(mNavigateButtonIsVisible);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testNavigateButton_showsWhenExpandedAndFocusedWithoutTextButWithAttachments() {
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();
        mHasAttachmentsSupplier.set(true);

        mMediator.updateButtonVisibility();
        assertTrue(mNavigateButtonIsVisible);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testNavigateButton_hidesWhenCompact() {
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        doReturn("text").when(mUrlCoordinator).getTextWithAutocomplete();

        mMediator.updateButtonVisibility();
        assertFalse(mNavigateButtonIsVisible);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testNavigateButton_hidesWhenNotFocused() {
        mMediator.onUrlFocusChange(/* hasFocus= */ false);
        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        doReturn("text").when(mUrlCoordinator).getTextWithAutocomplete();

        mMediator.updateButtonVisibility();
        assertFalse(mNavigateButtonIsVisible);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testNavigateButton_visibilityUpdatesOnFuseboxStateChange() {
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        doReturn("text").when(mUrlCoordinator).getTextWithAutocomplete();
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mMediator.updateButtonVisibility();
        assertFalse(mNavigateButtonIsVisible);

        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        assertTrue(mNavigateButtonIsVisible);
    }

    @Test
    public void testInstallButton_visibleIfInstallable() {
        doReturn(true).when(mAppBannerManagerJni).isProbablyPromotable(mWebContents);
        setUpTabletInstallButton();

        mTabletMediator.onInstallabilityUpdated(mAppBannerManager);
        verify(mLocationBarTablet).setInstallButtonVisibility(true);
        verify(mLocationBarEmbedder).onWidthConsumerVisibilityChanged();
    }

    @Test
    public void testInstallButton_invisibleIfNotInstallable() {
        doReturn(false).when(mAppBannerManagerJni).isProbablyPromotable(mWebContents);
        setUpTabletInstallButton();

        mTabletMediator.onInstallabilityUpdated(mAppBannerManager);
        verify(mLocationBarTablet).setInstallButtonVisibility(false);
        verify(mLocationBarEmbedder).onWidthConsumerVisibilityChanged();
    }

    @Test
    public void testInstallButton_invisibleOmniboxIsFocused() {
        setUpTabletInstallButton();
        mTabletMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarTablet, mLocationBarEmbedder);

        mTabletMediator.onInstallabilityUpdated(mAppBannerManager);
        verify(mLocationBarTablet).setInstallButtonVisibility(false);
        verify(mLocationBarEmbedder).onWidthConsumerVisibilityChanged();
    }

    @Test
    public void testInstallButton_visibilityRespondsToAppInstallationStateChange() {
        doReturn(true).when(mAppBannerManagerJni).isProbablyPromotable(mWebContents);
        setUpTabletInstallButton();

        // 0. Install state not known yet (computed asynchronously) -> Install button stays hidden.
        doReturn(AppInstallState.UNKNOWN).when(mLocationBarDataProvider).getAppInstallState();
        mTabletMediator.onAppInstallationStateChanged();
        verify(mLocationBarTablet).setInstallButtonVisibility(false);

        clearInvocations(mLocationBarTablet, mLocationBarEmbedder);

        // 1. App is not installed yet -> Install button should show
        doReturn(AppInstallState.NOT_INSTALLED).when(mLocationBarDataProvider).getAppInstallState();
        mTabletMediator.onAppInstallationStateChanged();
        verify(mLocationBarTablet).setInstallButtonVisibility(true);

        clearInvocations(mLocationBarTablet, mLocationBarEmbedder);

        // 2. App becomes installed -> Install button should hide
        doReturn(AppInstallState.INSTALLED).when(mLocationBarDataProvider).getAppInstallState();
        mTabletMediator.onAppInstallationStateChanged();
        verify(mLocationBarTablet).setInstallButtonVisibility(false);
    }

    @Test
    public void testInstallButton_visibilityRespondsToPendingAppInstallation() {
        doReturn(true).when(mAppBannerManagerJni).isProbablyPromotable(mWebContents);
        setUpTabletInstallButton();

        doReturn(AppInstallState.NOT_INSTALLED).when(mLocationBarDataProvider).getAppInstallState();
        mTabletMediator.onAppInstallationStateChanged();
        verify(mLocationBarTablet).setInstallButtonVisibility(true);

        clearInvocations(mLocationBarTablet, mLocationBarEmbedder);

        doReturn(AppInstallState.PENDING_INSTALL)
                .when(mLocationBarDataProvider)
                .getAppInstallState();
        mTabletMediator.onAppInstallationStateChanged();
        verify(mLocationBarTablet).setInstallButtonVisibility(false);

        clearInvocations(mLocationBarTablet, mLocationBarEmbedder);

        doReturn(AppInstallState.NOT_INSTALLED).when(mLocationBarDataProvider).getAppInstallState();
        mTabletMediator.onAppInstallationStateChanged();
        verify(mLocationBarTablet).setInstallButtonVisibility(true);
    }

    @Test
    public void testInstallButton_restoredWhenPendingInstallationFails() {
        doReturn(true).when(mAppBannerManagerJni).isProbablyPromotable(mWebContents);
        setUpTabletInstallButton();

        // 1. Pending installation in progress -> install button is suppressed.
        doReturn(AppInstallState.PENDING_INSTALL)
                .when(mLocationBarDataProvider)
                .getAppInstallState();
        mTabletMediator.onAppInstallationStateChanged();
        verify(mLocationBarTablet).setInstallButtonVisibility(false);

        clearInvocations(mLocationBarTablet, mLocationBarEmbedder);

        // 2. Pending installation fails / is cancelled -> install button is restored.
        doReturn(AppInstallState.NOT_INSTALLED).when(mLocationBarDataProvider).getAppInstallState();
        mTabletMediator.onAppInstallationStateChanged();
        verify(mLocationBarTablet).setInstallButtonVisibility(true);
    }

    @Test
    public void testInstallButton_stateChangeDoesNotQueryInstallStateWhenNotPromotable() {
        doReturn(false).when(mAppBannerManagerJni).isProbablyPromotable(mWebContents);
        setUpTabletInstallButton();
        clearInvocations(mLocationBarDataProvider);

        // getAppInstallState() can be expensive and can start a PackageManager query, so it must
        // not be queried when the page is not promotable.
        mTabletMediator.onAppInstallationStateChanged();
        verify(mLocationBarTablet).setInstallButtonVisibility(false);
        verify(mLocationBarDataProvider, never()).getAppInstallState();
    }

    @Test
    public void testInstallButton_stateChangeDoesNotShowInstallButtonOnPhone() {
        clearInvocations(mLocationBarLayout, mLocationBarDataProvider, mAppBannerManagerJni);

        // The install button is never shown on phones, so nothing is queried.
        mMediator.onAppInstallationStateChanged();
        verify(mLocationBarLayout).setInstallButtonVisibility(false);
        verify(mLocationBarLayout, never()).setInstallButtonVisibility(true);
        verify(mAppBannerManagerJni, never()).isProbablyPromotable(any());
        verify(mLocationBarDataProvider, never()).getAppInstallState();
    }

    @Test
    public void testZoomButtonClicked() {
        mMediator.onFinishNativeInitialization();
        mMediator.zoomButtonClicked(null);
        verify(mPageZoomIndicatorCoordinator).show();
    }

    @Test
    public void testShouldShowZoomButton_featureEnabledAndNotDefaultZoom() {
        mMediator.onFinishNativeInitialization();
        verify(mLocationBarLayout, never()).setZoomButtonVisibility(true);
    }

    @Test
    public void testShouldShowZoomButton_featureEnabledAndDefaultZoom() {
        mMediator.onFinishNativeInitialization();
        verify(mLocationBarLayout, never()).setZoomButtonVisibility(false);
    }

    @Test
    public void testShouldShowZoomButton_nullWebContents() {
        mMediator.onFinishNativeInitialization();
        verify(mLocationBarLayout, never()).setZoomButtonVisibility(false);
    }

    @Test
    public void testUpdateZoomButtonVisibility_popupShowing() {
        mTabletMediator.onFinishNativeInitialization();
        doReturn(mWebContents).when(mTab).getWebContents();
        when(mPageZoomIndicatorCoordinator.isZoomLevelDefault()).thenReturn(false);
        int buttonWidth =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.location_bar_action_icon_width);
        mTabletMediator.getZoomButtonToolbarWidthConsumer().updateVisibility(buttonWidth);
        mTabletMediator.updateZoomButtonVisibilityForTesting();

        verify(mLocationBarTablet, atLeastOnce()).setZoomButtonVisibility(true);
        verify(mLocationBarEmbedder, atLeastOnce()).onWidthConsumerVisibilityChanged();
    }

    @Test
    public void testUpdateZoomButtonVisibility_hideButton() {
        mMediator.onFinishNativeInitialization();
        clearInvocations(mLocationBarEmbedder);

        mMediator.updateZoomButtonVisibilityForTesting();
        verify(mLocationBarLayout).setZoomButtonVisibility(false);
        verify(mLocationBarEmbedder).onWidthConsumerVisibilityChanged();
    }

    @Test
    public void testShouldShowZoomButton_defaultZoom_popupShowing() {
        mTabletMediator.onFinishNativeInitialization();
        when(mPageZoomIndicatorCoordinator.isZoomLevelDefault()).thenReturn(true);
        when(mPageZoomIndicatorCoordinator.isPopupWindowShowing()).thenReturn(true);
        assertTrue(mTabletMediator.shouldShowZoomButton());
    }

    @Test
    public void testMicButtonToolbarWidthConsumer() {
        int buttonWidth =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.location_bar_action_icon_width);
        assertFalse(mTabletMediator.shouldShowMicButton());

        mTabletMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);
        mTabletMediator.onFinishNativeInitialization();
        mTabletMediator.setShouldShowButtonsWhenUnfocusedForTablet(true);
        doReturn(true).when(mVoiceRecognitionHandler).isVoiceSearchEnabled();
        mTabletMediator.onUrlFocusChange(/* hasFocus= */ true);

        assertTrue(mTabletMediator.shouldShowMicButton());

        ToolbarWidthConsumer micButtonConsumer = mTabletMediator.getMicButtonToolbarWidthConsumer();
        clearInvocations(mLocationBarTablet);

        micButtonConsumer.updateVisibility(buttonWidth);
        verify(mLocationBarTablet).setMicButtonVisibility(true);
        clearInvocations(mLocationBarTablet);

        micButtonConsumer.updateVisibility(0);
        verify(mLocationBarTablet).setMicButtonVisibility(false);
        clearInvocations(mLocationBarTablet);
    }

    @Test
    public void testMicButtonToolbarWidthConsumer_suggestionsPopover() {
        int buttonWidth =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.location_bar_action_icon_width);
        mTabletMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);
        mTabletMediator.onFinishNativeInitialization();
        mTabletMediator.setShouldShowButtonsWhenUnfocusedForTablet(true);
        doReturn(true).when(mVoiceRecognitionHandler).isVoiceSearchEnabled();
        mTabletMediator.onUrlFocusChange(/* hasFocus= */ true);

        ToolbarWidthConsumer micButtonConsumer = mTabletMediator.getMicButtonToolbarWidthConsumer();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        clearInvocations(mLocationBarTablet);

        assertTrue(micButtonConsumer.hasSpaceToShow());
        assertEquals(buttonWidth, micButtonConsumer.updateVisibility(0));
        verify(mLocationBarTablet).setMicButtonVisibility(true);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateButtonVisibility_SearchMode_noQuery_showMic() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);
        doReturn(true).when(mVoiceRecognitionHandler).isVoiceSearchEnabled();

        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);
        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarLayout);
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setMicButtonVisibility(/* shouldShow= */ true);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateButtonVisibility_SearchMode_withQuery_hideMic() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);

        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);
        doReturn("text").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarLayout);
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setMicButtonVisibility(/* shouldShow= */ false);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateButtonVisibility_AimMode_noQuery_showMic() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);
        doReturn(true).when(mVoiceRecognitionHandler).isVoiceSearchEnabled();

        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarLayout);
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setMicButtonVisibility(/* shouldShow= */ true);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateButtonVisibility_AimMode_withQuery_hideMic() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);

        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        doReturn("text").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarLayout);
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setMicButtonVisibility(/* shouldShow= */ false);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateButtonVisibility_suggestionsPopover() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        mProfileSupplier.set(mProfile);
        mMediator.onFinishNativeInitialization();
        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        doReturn(true).when(mVoiceRecognitionHandler).isVoiceSearchEnabled();

        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarLayout);
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setMicButtonVisibility(/* shouldShow= */ true);

        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        clearInvocations(mLocationBarLayout);
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setMicButtonVisibility(/* shouldShow= */ false);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateButtonVisibility_suggestionsPopover_withQuery() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        mProfileSupplier.set(mProfile);
        mTabletMediator.onFinishNativeInitialization();
        mTabletMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        doReturn(true).when(mVoiceRecognitionHandler).isVoiceSearchEnabled();

        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        doReturn("text").when(mUrlCoordinator).getTextWithAutocomplete();
        mTabletMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarTablet);
        updateTabletWidthConsumers(mTabletMediator);
        verify(mLocationBarTablet).setMicButtonVisibility(/* shouldShow= */ true);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateButtonVisibility_suggestionsPopover_toolbarMicEnabled() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        mProfileSupplier.set(mProfile);
        mTabletMediator.onFinishNativeInitialization();
        mTabletMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        doReturn(true).when(mVoiceRecognitionHandler).isVoiceSearchEnabled();
        mIsToolbarMicEnabled = true;

        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        doReturn("text").when(mUrlCoordinator).getTextWithAutocomplete();
        mTabletMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarTablet);
        updateTabletWidthConsumers(mTabletMediator);
        verify(mLocationBarTablet).setMicButtonVisibility(/* shouldShow= */ true);
    }

    @Test
    public void testFuseboxLayoutMode_PropagatedOnInitialization() {
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        verify(mLocationBarLayout).setFuseboxLayoutMode(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateButtonVisibility_ImageGenMode_noQuery_showMic() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);
        doReturn(true).when(mVoiceRecognitionHandler).isVoiceSearchEnabled();

        mSessionState
                .getAutocompleteInput()
                .setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarLayout);
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setMicButtonVisibility(/* shouldShow= */ true);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateButtonVisibility_ImageGenMode_withQuery_hideMic() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);

        mSessionState
                .getAutocompleteInput()
                .setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        doReturn("text").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarLayout);
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setMicButtonVisibility(/* shouldShow= */ false);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateButtonVisibility_DeepSearchMode_noQuery_showMic() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);
        doReturn(true).when(mVoiceRecognitionHandler).isVoiceSearchEnabled();

        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.DEEP_SEARCH);
        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarLayout);
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setMicButtonVisibility(/* shouldShow= */ true);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateButtonVisibility_DeepSearchMode_withQuery_hideMic() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);

        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.DEEP_SEARCH);
        doReturn("text").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarLayout);
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setMicButtonVisibility(/* shouldShow= */ false);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateButtonVisibility_CanvasMode_noQuery_showMic() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);
        doReturn(true).when(mVoiceRecognitionHandler).isVoiceSearchEnabled();

        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.CANVAS);
        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarLayout);
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setMicButtonVisibility(/* shouldShow= */ true);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testUpdateButtonVisibility_CanvasMode_withQuery_hideMic() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);

        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.CANVAS);
        doReturn("text").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        clearInvocations(mLocationBarLayout);
        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout).setMicButtonVisibility(/* shouldShow= */ false);
    }

    @Test
    public void testLensButtonToolbarWidthConsumer() {
        int buttonWidth =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.location_bar_action_icon_width);
        assertFalse(mTabletMediator.shouldShowLensButton());

        mTabletMediator.onFinishNativeInitialization();
        mTabletMediator.resetLastCachedIsLensOnOmniboxEnabledForTesting();
        doReturn(true).when(mLensController).isLensEnabled(any());
        mUiOverrides.setLensEntrypointAllowed(true);
        mTabletMediator.setLensControllerForTesting(mLensController);
        mTabletMediator.onUrlFocusChange(/* hasFocus= */ true);

        assertTrue(mTabletMediator.shouldShowLensButton());

        ToolbarWidthConsumer lensButtonConsumer =
                mTabletMediator.getLensButtonToolbarWidthConsumer();
        clearInvocations(mLocationBarTablet);

        lensButtonConsumer.updateVisibility(buttonWidth);
        verify(mLocationBarTablet).setLensButtonVisibility(true);
        clearInvocations(mLocationBarTablet);

        lensButtonConsumer.updateVisibility(0);
        verify(mLocationBarTablet).setLensButtonVisibility(false);
        clearInvocations(mLocationBarTablet);
    }

    @Test
    public void testBookmarkButtonToolbarWidthConsumer() {
        int buttonWidth =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.location_bar_action_icon_width);
        mTabletMediator.onFinishNativeInitialization();
        assertTrue(mTabletMediator.shouldShowBookmarkButton());

        ToolbarWidthConsumer bookmarkButtonConsumer =
                mTabletMediator.getBookmarkButtonToolbarWidthConsumer();
        clearInvocations(mLocationBarTablet);

        bookmarkButtonConsumer.updateVisibility(buttonWidth);
        assertTrue(mTabletMediator.shouldShowBookmarkButton());
        verify(mLocationBarTablet).setBookmarkButtonVisibility(true);
        clearInvocations(mLocationBarTablet);

        bookmarkButtonConsumer.updateVisibility(0);
        verify(mLocationBarTablet).setBookmarkButtonVisibility(false);
        clearInvocations(mLocationBarTablet);
    }

    @Test
    public void testBookmarkButton_ntp() {
        mTabletMediator.onFinishNativeInitialization();
        doReturn(JUnitTestGURLs.NTP_URL).when(mLocationBarDataProvider).getCurrentGurl();
        assertFalse(mTabletMediator.shouldShowBookmarkButton());

        doReturn(GURL.emptyGURL()).when(mLocationBarDataProvider).getCurrentGurl();
        assertFalse(mTabletMediator.shouldShowBookmarkButton());
    }

    @Test
    public void testInstallButtonToolbarWidthConsumer() {
        int buttonWidth =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.location_bar_action_icon_width);
        mTabletMediator.onFinishNativeInitialization();
        assertFalse(mTabletMediator.shouldShowInstallButton());

        doReturn(true).when(mAppBannerManagerJni).isProbablyPromotable(mWebContents);
        assertTrue(mTabletMediator.shouldShowInstallButton());

        ToolbarWidthConsumer installButtonConsumer =
                mTabletMediator.getInstallButtonToolbarWidthConsumer();
        clearInvocations(mLocationBarTablet);

        installButtonConsumer.updateVisibility(buttonWidth);
        verify(mLocationBarTablet).setInstallButtonVisibility(true);
        clearInvocations(mLocationBarTablet);

        installButtonConsumer.updateVisibility(0);
        verify(mLocationBarTablet).setInstallButtonVisibility(false);
        clearInvocations(mLocationBarTablet);
    }

    @Test
    public void testInstallButtonSuppressedWhenAppInstalled() {
        mTabletMediator.onFinishNativeInitialization();

        // 1. If no app is installed, shouldShowInstallButton() can be true
        doReturn(true).when(mAppBannerManagerJni).isProbablyPromotable(mWebContents);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(mTabletMediator.shouldShowInstallButton());

        // 2. Mock the data provider to return installed app
        doReturn(AppInstallState.INSTALLED).when(mLocationBarDataProvider).getAppInstallState();
        mTabletMediator.onUrlChanged(/* isTabChanging= */ false);

        // 3. Verify shouldShowInstallButton() is now false
        assertFalse(mTabletMediator.shouldShowInstallButton());
    }

    @Test
    public void testInstallButtonSuppressedWhenPendingAppInstall() {
        mTabletMediator.onFinishNativeInitialization();

        doReturn(true).when(mAppBannerManagerJni).isProbablyPromotable(mWebContents);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(mTabletMediator.shouldShowInstallButton());

        doReturn(AppInstallState.PENDING_INSTALL)
                .when(mLocationBarDataProvider)
                .getAppInstallState();
        mTabletMediator.onUrlChanged(/* isTabChanging= */ false);

        assertFalse(mTabletMediator.shouldShowInstallButton());
    }

    @Test
    public void testInstallButtonSuppressedWhenInstallStateUnknown() {
        mTabletMediator.onFinishNativeInitialization();

        doReturn(true).when(mAppBannerManagerJni).isProbablyPromotable(mWebContents);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(mTabletMediator.shouldShowInstallButton());

        doReturn(AppInstallState.UNKNOWN).when(mLocationBarDataProvider).getAppInstallState();
        mTabletMediator.onUrlChanged(/* isTabChanging= */ false);

        assertFalse(mTabletMediator.shouldShowInstallButton());
    }

    @Test
    public void testShouldShowInstallButton_doesNotQueryInstallStateWhenNotPromotable() {
        mTabletMediator.onFinishNativeInitialization();
        doReturn(false).when(mAppBannerManagerJni).isProbablyPromotable(mWebContents);
        clearInvocations(mLocationBarDataProvider);

        assertFalse(mTabletMediator.shouldShowInstallButton());
        verify(mLocationBarDataProvider, never()).getAppInstallState();
    }

    @Test
    public void testShouldShowInstallButton_doesNotQueryInstallStateWithoutWebContents() {
        mTabletMediator.onFinishNativeInitialization();
        doReturn(null).when(mTab).getWebContents();
        clearInvocations(mLocationBarDataProvider);

        assertFalse(mTabletMediator.shouldShowInstallButton());
        verify(mLocationBarDataProvider, never()).getAppInstallState();
    }

    @Test
    public void testShouldShowInstallButton_doesNotQueryInstallStateWhenFocused() {
        mTabletMediator.onFinishNativeInitialization();
        doReturn(true).when(mAppBannerManagerJni).isProbablyPromotable(mWebContents);
        assertTrue(mTabletMediator.shouldShowInstallButton());

        mTabletMediator.onUrlFocusChange(/* hasFocus= */ true);
        clearInvocations(mLocationBarDataProvider);

        assertFalse(mTabletMediator.shouldShowInstallButton());
        verify(mLocationBarDataProvider, never()).getAppInstallState();
    }

    @Test
    public void testShouldShowInstallButton_returnsFalseOnPhoneWithoutQueries() {
        mMediator.onFinishNativeInitialization();
        clearInvocations(mLocationBarDataProvider, mAppBannerManagerJni);

        assertFalse(mMediator.shouldShowInstallButton());
        verify(mAppBannerManagerJni, never()).isProbablyPromotable(any());
        verify(mLocationBarDataProvider, never()).getAppInstallState();
    }

    @Test
    public void testZoomButtonToolbarWidthConsumer_notVisible() {
        int buttonWidth =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.location_bar_action_icon_width);
        mTabletMediator.onFinishNativeInitialization();
        when(mPageZoomIndicatorCoordinator.isZoomLevelDefault()).thenReturn(true);
        assertFalse(mTabletMediator.shouldShowZoomButton());

        ToolbarWidthConsumer zoomButtonConsumer =
                mTabletMediator.getZoomButtonToolbarWidthConsumer();
        clearInvocations(mLocationBarTablet);

        zoomButtonConsumer.updateVisibility(buttonWidth);
        verify(mLocationBarTablet).setZoomButtonVisibility(false);
        clearInvocations(mLocationBarTablet);

        zoomButtonConsumer.updateVisibility(0);
        verify(mLocationBarTablet).setZoomButtonVisibility(false);
        clearInvocations(mLocationBarTablet);
    }

    @Test
    public void testZoomButtonToolbarWidthConsumer() {
        int buttonWidth =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.location_bar_action_icon_width);
        mTabletMediator.onFinishNativeInitialization();
        when(mPageZoomIndicatorCoordinator.isZoomLevelDefault()).thenReturn(false);
        assertTrue(mTabletMediator.shouldShowZoomButton());

        ToolbarWidthConsumer zoomButtonConsumer =
                mTabletMediator.getZoomButtonToolbarWidthConsumer();
        clearInvocations(mLocationBarTablet, mLocationBarEmbedder);

        zoomButtonConsumer.updateVisibility(buttonWidth);
        verify(mLocationBarTablet).setZoomButtonVisibility(true);
        verify(mLocationBarEmbedder, never()).onWidthConsumerVisibilityChanged();
        clearInvocations(mLocationBarTablet, mLocationBarEmbedder);

        zoomButtonConsumer.updateVisibility(0);
        verify(mLocationBarTablet).setZoomButtonVisibility(false);
        verify(mLocationBarEmbedder, never()).onWidthConsumerVisibilityChanged();
        clearInvocations(mLocationBarTablet, mLocationBarEmbedder);
    }

    @Test
    public void testOnSearchEngineName_UpdatesHintText() {
        mMediator.onFinishNativeInitialization();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSearchEngineService).addSearchEngineNameObserver(mObserverCaptor.capture());
        SearchEngineNameObserver observer = mObserverCaptor.getValue();

        // Case 1: Google
        verify(mUrlCoordinator).setUrlBarHintText(eq("Search Google or type URL"));
        verify(mUrlCoordinator).setAccessibilityHintText(eq("Search Google or type URL"));

        // Case 2: Yahoo (Non-Google)
        clearInvocations(mUrlCoordinator);
        doReturn("Yahoo").when(mSearchEngineService).getSearchEngineName();
        observer.onSearchEngineNameChanged();
        verify(mUrlCoordinator).setUrlBarHintText(eq("Search Yahoo or type URL"));
        verify(mUrlCoordinator).setAccessibilityHintText(eq("Search Yahoo or type URL"));
    }

    @Test
    public void testOnSearchEngineName_EmbedderControlledHint_DoesNotUpdateHintText() {
        mUiOverrides.setEmbedderControlledHint(true);

        mMediator.onFinishNativeInitialization();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mSearchEngineService).addSearchEngineNameObserver(mObserverCaptor.capture());
        SearchEngineNameObserver observer = mObserverCaptor.getValue();

        clearInvocations(mUrlCoordinator);
        observer.onSearchEngineNameChanged();

        verify(mUrlCoordinator, never()).setUrlBarHintText(any());
        verify(mUrlCoordinator, never()).setAccessibilityHintText(any());
    }

    @Test
    public void testOnSearchBoxHintTextChanged_SiteSearchActive_HidesHintText() {
        mMediator.onFinishNativeInitialization();
        RobolectricUtil.runAllBackgroundAndUi();

        // Begin input to set mCurrentInput.
        var input = mSessionState.getAutocompleteInput();
        mMediator.beginInput(input);
        RobolectricUtil.runAllBackgroundAndUi();

        // Set site search data.
        input.setSiteSearchData(new SiteSearchData("keyword", "Search keyword"));

        // Verify hint text is set to empty.
        verify(mUrlCoordinator).setUrlBarHintText(eq(""));
        verify(mUrlCoordinator).setAccessibilityHintText(eq(null));
    }

    @Test
    public void testEndInputResetsHint() {
        mProfileSupplier.set(mProfile);
        mMediator.onFinishNativeInitialization();
        RobolectricUtil.runAllBackgroundAndUi();

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        RobolectricUtil.runAllBackgroundAndUi();
        clearInvocations(mUrlCoordinator);

        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        verify(mUrlCoordinator, atLeastOnce()).setUrlBarHintText(eq("Ask anything"));

        clearInvocations(mUrlCoordinator);
        mMediator.onUrlFocusChange(/* hasFocus= */ false);
        verify(mUrlCoordinator).setUrlBarHintText(eq("Search Google or type URL"));
    }

    @Test
    public void testOnBackButtonClicked() {
        UserActionTester actionTester = new UserActionTester();
        doReturn(true).when(mTab).canGoBack();
        mMediator.onBackButtonClicked();
        verify(mTab).goBack();
        assertEquals(1, actionTester.getActionCount("MobileOmnibox.Back"));
    }

    @Test
    public void testBackButtonClicked_cannotGoBack() {
        UserActionTester actionTester = new UserActionTester();
        doReturn(false).when(mTab).canGoBack();
        mMediator.onBackButtonClicked();
        verify(mTab, never()).goBack();
        assertEquals(1, actionTester.getActionCount("MobileOmnibox.Back"));
    }

    @Test
    public void testBackButtonClicked_nullTab() {
        UserActionTester actionTester = new UserActionTester();
        doReturn(null).when(mLocationBarDataProvider).getTab();
        doReturn(true).when(mOverrideBackKeyBehaviorDelegate).handleBackKeyPressed();
        mMediator.onBackButtonClicked();
        verify(mOverrideBackKeyBehaviorDelegate).handleBackKeyPressed();
        assertEquals(1, actionTester.getActionCount("MobileOmnibox.Back"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testUpdateBackButtonVisibility_visible() {
        clearInvocations(mLocationBarLayout);
        mMediator.updateBackButtonVisibility();
        verify(mLocationBarLayout).setBackButtonVisibility(true);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testUpdateBackButtonVisibility_hidden() {
        clearInvocations(mLocationBarLayout);
        mMediator.updateBackButtonVisibility();
        verify(mLocationBarLayout).setBackButtonVisibility(false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testUpdateBackButtonVisibility_hiddenWhenFocused() {
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        clearInvocations(mLocationBarLayout);
        mMediator.updateBackButtonVisibility();
        verify(mLocationBarLayout).setBackButtonVisibility(false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testUpdateBackButtonVisibility_hiddenOnNtp() {
        doReturn(new GURL("chrome://newtab/")).when(mTab).getUrl();
        clearInvocations(mLocationBarLayout);
        mMediator.updateBackButtonVisibility();
        verify(mLocationBarLayout).setBackButtonVisibility(false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testUpdateBackButtonVisibility_hiddenOnEmptyUrl() {
        doReturn(GURL.emptyGURL()).when(mTab).getUrl();
        clearInvocations(mLocationBarLayout);
        mMediator.updateBackButtonVisibility();
        verify(mLocationBarLayout).setBackButtonVisibility(false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testUpdateBackButtonVisibility_hiddenInMiniOriginMode() {
        mMediator.setMiniOriginMode(true);
        clearInvocations(mLocationBarLayout);
        mMediator.updateBackButtonVisibility();
        verify(mLocationBarLayout).setBackButtonVisibility(false);

        mMediator.setMiniOriginMode(false);
        verify(mLocationBarLayout).setBackButtonVisibility(true);
    }

    @Test
    public void testOnSuggestionsChanged_triggersScrimVisibility() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mMediator.beginInput(new AutocompleteInput());
        verify(mScrimHandler).setVisibility(true);
        clearInvocations(mScrimHandler);

        // Show scrim in all contexts if there are any suggestions to show.
        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ true);
        verify(mScrimHandler).setVisibility(true);
        clearInvocations(mScrimHandler);

        // Show scrim on mobile devices even if there are no suggestions to show.
        OmniboxCapabilities.setHasDesktopExperienceForTesting(false);
        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ false);
        verify(mScrimHandler).setVisibility(true);
        clearInvocations(mScrimHandler);

        // On desktop, we show no suggestions in select cases, e.g. on the NTP where the omnibox is
        // prefocused. We don't want to show the scrim in that scenario either.
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        mMediator.suspendInput();
        mMediator.beginInput(
                new AutocompleteInput().setAutocompleteState(AutocompleteState.STANDBY));
        verify(mScrimHandler).setVisibility(false);
        clearInvocations(mScrimHandler);
        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ false);
        verify(mScrimHandler).setVisibility(false);
        clearInvocations(mScrimHandler);
    }

    @Test
    public void testOnSuggestionsChanged_aimRequest_keepsSuggestionsDisplayState() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        mMediator.beginInput(input);

        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ true);
        assertEquals(DisplayState.SUGGESTIONS, input.getDisplayState());

        // When 0 suggestions arrive (hasSuggestions = false), AI mode should stay in SUGGESTIONS
        // mode.
        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ false);
        assertEquals(DisplayState.SUGGESTIONS, input.getDisplayState());
    }

    @Test
    public void testDisplayStateTransitions_conventionalSearch() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        assertEquals(DisplayState.WEBSITE, input.getDisplayState());

        mMediator.beginInput(input);
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());

        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ true);
        assertEquals(DisplayState.SUGGESTIONS, input.getDisplayState());

        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ false);
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());

        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ true);
        assertEquals(DisplayState.SUGGESTIONS, input.getDisplayState());

        mMediator.endInput();
        assertEquals(DisplayState.WEBSITE, input.getDisplayState());

        mMediator.beginInput(input);
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
    }

    @Test
    public void testDisplayStateTransitions_suspendInput() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        AutocompleteInput input = mSessionState.getAutocompleteInput();

        mMediator.beginInput(input);
        mMediator.onSuggestionsChanged(null, /* hasSuggestions= */ true);
        assertEquals(DisplayState.SUGGESTIONS, input.getDisplayState());

        mMediator.suspendInput();
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
    }

    @Test
    public void testOnFuseboxStateChanged_expanded_setsSuggestionsDisplayState() {
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        mMediator.beginInput(input);
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());

        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        assertEquals(DisplayState.SUGGESTIONS, input.getDisplayState());
    }

    @Test
    public void testBeginInput_triggersScrimUpdate() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.beginInput(new AutocompleteInput().setUserText("test"));
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mScrimHandler).updateScrimVisualState();
    }

    @Test
    public void testReparenting_notEnabled() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        assertFalse(mMediator.isParentedToSuggestionsContainer());
        mMediator.handleUrlFocusAnimation(/* hasFocus= */ true);
        assertFalse(mMediator.isParentedToSuggestionsContainer());
        mMediator.handleUrlFocusAnimation(/* hasFocus= */ false);
        assertFalse(mMediator.isParentedToSuggestionsContainer());
    }

    @Test
    public void testRunWhileReparenting_whenFocused() {
        doReturn(true).when(mUrlCoordinator).hasFocus();
        Runnable action = mock(Runnable.class);

        mMediator.runWhileReparenting(action);

        InOrder inOrder = inOrder(mUrlCoordinator, action);
        inOrder.verify(mUrlCoordinator).startReparenting();
        inOrder.verify(action).run();
        inOrder.verify(mUrlCoordinator).finishReparenting(true);
    }

    @Test
    public void testRunWhileReparenting_whenUnfocused() {
        doReturn(false).when(mUrlCoordinator).hasFocus();
        Runnable action = mock(Runnable.class);

        mMediator.runWhileReparenting(action);

        verify(action).run();
        verify(mUrlCoordinator, never()).startReparenting();
        verify(mUrlCoordinator, never()).finishReparenting(anyBoolean());
    }

    @Test
    public void testRunWhileReparenting_nestedDoesNotEndOuterReparenting() {
        doReturn(true).when(mUrlCoordinator).hasFocus();
        Runnable innerAction = mock(Runnable.class);

        mMediator.runWhileReparenting(
                () -> {
                    mMediator.runWhileReparenting(innerAction);
                    verify(innerAction).run();
                    verify(mUrlCoordinator, never()).finishReparenting(anyBoolean());
                });

        verify(mUrlCoordinator, times(1)).startReparenting();
        verify(mUrlCoordinator, times(1)).finishReparenting(true);
    }

    @Test
    public void testReparenting() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);

        doReturn(mLocationBarParent).when(mLocationBarLayout).getParent();
        doReturn(mSuggestionsContainer).when(mAutocompleteCoordinator).getSuggestionsContainer();
        doReturn(mDropdown).when(mSuggestionsContainer).takeDropdownView();
        MarginLayoutParams layoutParams = new MarginLayoutParams(-2, -2);
        doReturn(layoutParams).when(mLocationBarLayout).getLayoutParams();
        doReturn(mPlaceholder)
                .when(mLocationBarLayout)
                .findViewById(R.id.suggestions_container_placeholder);
        int placeholderIndex = 2;
        doReturn(placeholderIndex).when(mLocationBarLayout).indexOfChild(mPlaceholder);

        mSessionState.getAutocompleteInput().setDisplayState(DisplayState.SUGGESTIONS);
        mMediator.handleUrlFocusAnimation(/* hasFocus= */ true);
        assertTrue(mMediator.isParentedToSuggestionsContainer());
        assertEquals(MarginLayoutParams.MATCH_PARENT, layoutParams.width);
        assertEquals(MarginLayoutParams.MATCH_PARENT, layoutParams.height);
        verify(mSuggestionsContainer).addView(mLocationBarLayout, 0, layoutParams);
        verify(mLocationBarLayout).addView(mDropdown, placeholderIndex);
        verify(mUrlCoordinator).startReparenting();
        verify(mUrlCoordinator).finishReparenting(true);

        clearInvocations(mUrlCoordinator);
        mMediator.endInput();
        assertFalse(mMediator.isParentedToSuggestionsContainer());
        verify(mSuggestionsContainer).removeView(mLocationBarLayout);
        verify(mLocationBarParent).addView(mLocationBarLayout, 0, layoutParams);
        assertEquals(MarginLayoutParams.MATCH_PARENT, layoutParams.width);
        assertEquals(MarginLayoutParams.MATCH_PARENT, layoutParams.height);
        verify(mLocationBarLayout).removeView(mDropdown);
        verify(mUrlCoordinator).startReparenting();
        verify(mUrlCoordinator).finishReparenting(false);
    }

    @Test
    public void testReparenting_releasesParentFocusOnlyWhenLocationBarIsFocused() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);

        doReturn(mLocationBarParent).when(mLocationBarLayout).getParent();
        doReturn(mSuggestionsContainer).when(mAutocompleteCoordinator).getSuggestionsContainer();
        doReturn(mDropdown).when(mSuggestionsContainer).takeDropdownView();
        doReturn(new MarginLayoutParams(-2, -2)).when(mLocationBarLayout).getLayoutParams();
        doReturn(mPlaceholder)
                .when(mLocationBarLayout)
                .findViewById(R.id.suggestions_container_placeholder);

        // Toolbar focus is held by the location bar: release it so removeView() keeps the UrlBar
        // focused (and the IME composition intact). The release must precede removeView(), which
        // would otherwise unfocus the subtree first; assert that at the time removeView() runs.
        doReturn(mLocationBarLayout).when(mLocationBarParent).getFocusedChild();
        doAnswer(
                        inv -> {
                            verify(mLocationBarParent).clearChildFocus(mLocationBarLayout);
                            return null;
                        })
                .when(mLocationBarParent)
                .removeView(mLocationBarLayout);
        mSessionState.getAutocompleteInput().setDisplayState(DisplayState.SUGGESTIONS);
        mMediator.handleUrlFocusAnimation(/* hasFocus= */ true);
        verify(mLocationBarParent).removeView(mLocationBarLayout);

        // Focus moved to another window branch (e.g. web contents) before leaving SUGGESTIONS:
        // the focus chain must not be cleared, or the focused view would be orphaned.
        doReturn(null).when(mSuggestionsContainer).getFocusedChild();
        mMediator.endInput();
        verify(mSuggestionsContainer, never()).clearChildFocus(any());
        verify(mSuggestionsContainer).removeView(mLocationBarLayout);
    }

    @Test
    public void testReparentToToolbar_preservesFocusInStandby() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);

        doReturn(mLocationBarParent).when(mLocationBarLayout).getParent();
        doReturn(mSuggestionsContainer).when(mAutocompleteCoordinator).getSuggestionsContainer();
        doReturn(mDropdown).when(mSuggestionsContainer).takeDropdownView();
        MarginLayoutParams layoutParams = new MarginLayoutParams(-2, -2);
        doReturn(layoutParams).when(mLocationBarLayout).getLayoutParams();
        doReturn(mPlaceholder)
                .when(mLocationBarLayout)
                .findViewById(R.id.suggestions_container_placeholder);
        int placeholderIndex = 2;
        doReturn(placeholderIndex).when(mLocationBarLayout).indexOfChild(mPlaceholder);

        mSessionState.getAutocompleteInput().setDisplayState(DisplayState.SUGGESTIONS);
        activateSessionState(mWebContents);
        mMediator.beginInput(mSessionState.getAutocompleteInput());
        assertTrue(mMediator.isParentedToSuggestionsContainer());
        verify(mUrlCoordinator).finishReparenting(true);

        clearInvocations(mUrlCoordinator);
        mSessionState.getAutocompleteInput().setDisplayState(DisplayState.DRAFTING);
        assertFalse(mMediator.isParentedToSuggestionsContainer());
        verify(mUrlCoordinator).finishReparenting(true);
    }

    private void reparentToSuggestionsContainerInLayout() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        setUpReparentingToSuggestionsContainer();

        mSessionState.getAutocompleteInput().setDisplayState(DisplayState.SUGGESTIONS);
        mMediator.handleUrlFocusAnimation(/* hasFocus= */ true);
        assertTrue(mMediator.isParentedToSuggestionsContainer());
        doReturn(true).when(mLocationBarLayout).isInLayout();
    }

    @Test
    public void testReparentToToolbar_inLayout_delayedDropdownRemovalRunsAfterDestroy() {
        reparentToSuggestionsContainerInLayout();

        mMediator.endInput();
        assertFalse(mMediator.isParentedToSuggestionsContainer());
        verify(mLocationBarLayout, never()).removeView(mDropdown);

        mMediator.destroy();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mLocationBarLayout).removeView(mDropdown);
    }

    @Test
    public void testDestroy_whileReparentedInLayout_runsDelayedDropdownRemoval() {
        reparentToSuggestionsContainerInLayout();

        mMediator.destroy();
        assertFalse(mMediator.isParentedToSuggestionsContainer());
        verify(mLocationBarLayout, never()).removeView(mDropdown);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mLocationBarLayout).removeView(mDropdown);
    }

    private AutocompleteInput setupDesktopSuggestionsSession() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);

        doReturn(mLocationBarParent).when(mLocationBarLayout).getParent();
        doReturn(mSuggestionsContainer).when(mAutocompleteCoordinator).getSuggestionsContainer();
        doReturn(mDropdown).when(mSuggestionsContainer).takeDropdownView();
        MarginLayoutParams layoutParams = new MarginLayoutParams(-2, -2);
        doReturn(layoutParams).when(mLocationBarLayout).getLayoutParams();
        doReturn(mPlaceholder)
                .when(mLocationBarLayout)
                .findViewById(R.id.suggestions_container_placeholder);
        int placeholderIndex = 2;
        doReturn(placeholderIndex).when(mLocationBarLayout).indexOfChild(mPlaceholder);

        mSessionState.getAutocompleteInput().setDisplayState(DisplayState.SUGGESTIONS);
        mMediator.handleUrlFocusAnimation(/* hasFocus= */ true);
        assertTrue(mMediator.isParentedToSuggestionsContainer());

        clearInvocations(mLocationBarLayout);

        return mSessionState.getAutocompleteInput();
    }

    private AutocompleteInput setupDesktopDynamicFulfillmentSession(boolean willFulfillInAim) {
        setWillFulfillInAim(willFulfillInAim);
        return setupDesktopSuggestionsSession();
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testDesktopDeleteButton() {
        AutocompleteInput input = setupDesktopSuggestionsSession();
        input.setUserText("modified text").setInitialUserText("initial text");
        input.setRequestType(AutocompleteRequestType.AI_MODE);

        mMediator.deleteButtonClicked(null);
        assertEquals("", input.getUserText());
        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
        verify(mLocationBarLayout, never()).setDeleteButtonVisibility(false);

        mMediator.deleteButtonClicked(null);
        assertEquals("initial text", input.getUserText());
        assertEquals(TextSelection.SELECT_END, input.getSelection());
        assertEquals(AutocompleteState.STANDBY, input.getAutocompleteState());
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
        assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
        verify(mLocationBarLayout, atLeastOnce()).setDeleteButtonVisibility(false);
    }

    @Test
    public void testDesktopDeleteButton_withCustomTool_revertsToAiMode() {
        AutocompleteInput input = setupDesktopSuggestionsSession();
        input.setUserText("").setInitialUserText("initial text");
        input.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);

        mMediator.deleteButtonClicked(null);
        assertEquals("", input.getUserText());
        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());

        mMediator.deleteButtonClicked(null);
        assertEquals("initial text", input.getUserText());
        assertEquals(TextSelection.SELECT_END, input.getSelection());
        assertEquals(AutocompleteState.STANDBY, input.getAutocompleteState());
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
        assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
    }

    @Test
    public void testDesktopDeleteButton_withAttachments_clearsAttachments() {
        AutocompleteInput input = setupDesktopSuggestionsSession();
        doReturn(false).doReturn(true).when(mFuseboxAttachmentModelList).isEmpty();
        mMediator.setAttachmentModelList(mFuseboxAttachmentModelList);

        input.setUserText("").setInitialUserText("initial text");
        input.setRequestType(AutocompleteRequestType.AI_MODE);

        mMediator.deleteButtonClicked(null);
        verify(mFuseboxAttachmentModelList).clear();
        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());

        mMediator.deleteButtonClicked(null);
        assertEquals("initial text", input.getUserText());
        assertEquals(TextSelection.SELECT_END, input.getSelection());
        assertEquals(AutocompleteState.STANDBY, input.getAutocompleteState());
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
        assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
    }

    @Test
    public void testDesktopDeleteButton_withTextToolAndAttachments() {
        AutocompleteInput input = setupDesktopSuggestionsSession();
        doReturn(false).doReturn(true).when(mFuseboxAttachmentModelList).isEmpty();
        mMediator.setAttachmentModelList(mFuseboxAttachmentModelList);

        input.setUserText("deep search query").setInitialUserText("initial text");
        input.setRequestType(AutocompleteRequestType.DEEP_SEARCH);

        mMediator.deleteButtonClicked(null);
        assertEquals("", input.getUserText());
        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
        verify(mFuseboxAttachmentModelList).clear();

        mMediator.deleteButtonClicked(null);
        assertEquals("initial text", input.getUserText());
        assertEquals(TextSelection.SELECT_END, input.getSelection());
        assertEquals(AutocompleteState.STANDBY, input.getAutocompleteState());
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
        assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testDesktopDeleteButton_srpTool_returnsToSearch() {
        AutocompleteInput input =
                setupDesktopDynamicFulfillmentSession(/* willFulfillInAim= */ false);
        doReturn(false).when(mFuseboxAttachmentModelList).isEmpty();
        mMediator.setAttachmentModelList(mFuseboxAttachmentModelList);
        input.setUserText("draw a cat").setInitialUserText("initial text");
        input.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);

        mMediator.deleteButtonClicked(null);

        verify(mFuseboxAttachmentModelList).clear();
        assertEquals("", input.getUserText());
        assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
        verify(mLocationBarLayout, atLeastOnce()).setDeleteButtonVisibility(false);
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testDesktopDeleteButton_srpToolWithoutText_returnsToSearch() {
        AutocompleteInput input =
                setupDesktopDynamicFulfillmentSession(/* willFulfillInAim= */ false);
        input.setUserText("").setInitialUserText("initial text");
        input.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);

        mMediator.deleteButtonClicked(null);

        assertEquals("", input.getUserText());
        assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testDesktopDeleteButton_aimFulfillingTool_revertsToAiMode() {
        AutocompleteInput input =
                setupDesktopDynamicFulfillmentSession(/* willFulfillInAim= */ true);
        input.setUserText("draw a cat").setInitialUserText("initial text");
        input.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);

        mMediator.deleteButtonClicked(null);
        assertEquals("", input.getUserText());
        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
        verify(mComposeboxBridge, never()).enterExplicitAimMode();

        mMediator.deleteButtonClicked(null);
        assertEquals("initial text", input.getUserText());
        assertEquals(AutocompleteState.STANDBY, input.getAutocompleteState());
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
        assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testDesktopDeleteButton_searchWithAttachments_clearsAndStaysInSearch() {
        AutocompleteInput input =
                setupDesktopDynamicFulfillmentSession(/* willFulfillInAim= */ false);
        doReturn(false).when(mFuseboxAttachmentModelList).isEmpty();
        mMediator.setAttachmentModelList(mFuseboxAttachmentModelList);
        input.setUserText("photo query").setInitialUserText("initial text");
        input.setRequestType(AutocompleteRequestType.SEARCH);

        mMediator.deleteButtonClicked(null);

        verify(mFuseboxAttachmentModelList).clear();
        assertEquals("", input.getUserText());
        assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
    }

    @Test
    public void testDesktopDeleteButton_searchWithoutContent_doesNotExitAiMode() {
        AutocompleteInput input = setupDesktopSuggestionsSession();
        input.setUserText("").setInitialUserText("initial text");
        input.setRequestType(AutocompleteRequestType.SEARCH);
        clearInvocations(mUrlCoordinator);

        mMediator.deleteButtonClicked(null);

        verify(mUrlCoordinator, never()).setUrlBarData(any(), anyInt(), any());
        assertEquals("", input.getUserText());
        assertEquals(DisplayState.SUGGESTIONS, input.getDisplayState());
        assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
    }

    @Test
    public void testOnAttachmentListChanged_withAttachments_promotesDisplayStateToSuggestions() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        setupSession(DisplayState.DRAFTING, /* textDiffers= */ false);

        doReturn(false).when(mFuseboxAttachmentModelList).isEmpty();
        mMediator.setAttachmentModelList(mFuseboxAttachmentModelList);

        mMediator.onAttachmentListChanged();
        assertDisplayState(DisplayState.SUGGESTIONS);
    }

    @Test
    public void testOnAttachmentListChanged_emptyAttachments_doesNotPromoteDisplayState() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        setupSession(DisplayState.DRAFTING, /* textDiffers= */ false);

        doReturn(true).when(mFuseboxAttachmentModelList).isEmpty();
        mMediator.setAttachmentModelList(mFuseboxAttachmentModelList);

        mMediator.onAttachmentListChanged();
        assertDisplayState(DisplayState.DRAFTING);
    }

    @Test
    public void testDeleteButton_mobile_doesNotRevertCustomToolToAiMode() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setUserText("generate an image");
        input.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);

        mMediator.deleteButtonClicked(null);
        assertEquals("", input.getUserText());
        assertEquals(AutocompleteRequestType.IMAGE_GENERATION, input.getRequestType());

        mMediator.deleteButtonClicked(null);
        assertEquals(AutocompleteRequestType.IMAGE_GENERATION, input.getRequestType());
    }

    @Test
    public void testDeleteButtonVisibility_hasDesktopExperience() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        mMediator.onFinishNativeInitialization();
        doReturn("google.com").when(mUrlCoordinator).getTextWithAutocomplete();

        mMediator.beginInput(new AutocompleteInput().setUserText("google.com"));
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mLocationBarLayout, never()).setDeleteButtonVisibility(true);
    }

    @Test
    public void testDeleteButtonVisibility_hasDesktopExperience_aiMode_draftingNoPopover() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        mMediator.onFinishNativeInitialization();
        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();

        mMediator.beginInput(
                new AutocompleteInput()
                        .setUserText("")
                        .setRequestType(AutocompleteRequestType.AI_MODE));
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        verify(mLocationBarLayout, never()).setDeleteButtonVisibility(true);
    }

    @Test
    public void testDeleteButtonVisibility_hasDesktopExperience_aiMode_reparenting() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        setUpReparentingToSuggestionsContainer();

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setDisplayState(DisplayState.DRAFTING);
        mMediator.beginInput(input);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // While in SEARCH and DRAFTING mode, not reparented to suggestions container.
        assertFalse(mMediator.isParentedToSuggestionsContainer());
        verify(mLocationBarLayout, never()).setDeleteButtonVisibility(true);

        // Transition to AI_MODE and SUGGESTIONS mode triggers reparenting to suggestions container.
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        input.setDisplayState(DisplayState.SUGGESTIONS);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertTrue(mMediator.isParentedToSuggestionsContainer());
        verify(mLocationBarLayout, atLeastOnce()).setDeleteButtonVisibility(true);

        // Transition back to DRAFTING mode reparents back to toolbar and hides delete button.
        input.setDisplayState(DisplayState.DRAFTING);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertFalse(mMediator.isParentedToSuggestionsContainer());
        verify(mLocationBarLayout, atLeastOnce()).setDeleteButtonVisibility(false);
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_PREFETCH_SELECTED_SUGGESTIONS_OMT_ANDROID)
    public void testIsKeyboardSuppressed() {
        SettableNonNullObservableSupplier<Integer> popupStateSupplier =
                ObservableSuppliers.createNonNull(PopupState.HIDDEN);
        doReturn(popupStateSupplier).when(mFuseboxCoordinator).getPopupStateSupplier();

        // 1. Popup state is HIDDEN -> not suppressed
        popupStateSupplier.set(PopupState.HIDDEN);
        assertFalse(mMediator.isKeyboardSuppressed());

        // 2. Popup state is FLOATING -> not suppressed
        popupStateSupplier.set(PopupState.FLOATING);
        assertFalse(mMediator.isKeyboardSuppressed());

        // 3. Popup state is BOTTOM -> suppressed
        popupStateSupplier.set(PopupState.BOTTOM);
        assertTrue(mMediator.isKeyboardSuppressed());

        // 4. Suggestions dropdown scrolled -> not suppressed when feature is disabled
        popupStateSupplier.set(PopupState.HIDDEN);
        mMediator.onSuggestionDropdownScroll();
        assertFalse(mMediator.isKeyboardSuppressed());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_PREFETCH_SELECTED_SUGGESTIONS_OMT_ANDROID)
    public void testIsKeyboardSuppressed_omtPrefetchEnabled() {
        SettableNonNullObservableSupplier<Integer> popupStateSupplier =
                ObservableSuppliers.createNonNull(PopupState.HIDDEN);
        doReturn(popupStateSupplier).when(mFuseboxCoordinator).getPopupStateSupplier();

        // 1. Suggestions dropdown scrolled -> suppressed
        mMediator.onSuggestionDropdownScroll();
        assertTrue(mMediator.isKeyboardSuppressed());

        // 2. Suggestions dropdown overscrolled to top -> not suppressed
        mMediator.onSuggestionDropdownOverscrolledToTop();
        assertFalse(mMediator.isKeyboardSuppressed());

        // 3. Suggestions dropdown scrolled, then UrlBar touched -> not suppressed
        mMediator.onSuggestionDropdownScroll();
        assertTrue(mMediator.isKeyboardSuppressed());
        mMediator.onUrlBarTouchDown();
        assertFalse(mMediator.isKeyboardSuppressed());

        // 4. Suggestions dropdown scrolled, then input session suspended -> not suppressed
        mMediator.beginInput(mSessionState.getAutocompleteInput());
        mMediator.onSuggestionDropdownScroll();
        assertTrue(mMediator.isKeyboardSuppressed());
        mMediator.suspendInput();
        assertFalse(mMediator.isKeyboardSuppressed());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testUrlBarAccessibilityWarning_notSecure_flagOn() {
        mMediator.onFinishNativeInitialization();
        doReturn(ConnectionSecurityLevel.WARNING).when(mLocationBarDataProvider).getSecurityLevel();
        clearInvocations(mUrlCoordinator);

        mMediator.onSecurityStateChanged();

        verify(mUrlCoordinator)
                .setAccessibilityWarning(
                        eq(mContext.getString(R.string.page_info_not_secure_description)));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testUrlBarAccessibilityWarning_secure_flagOn() {
        mMediator.onFinishNativeInitialization();
        doReturn(ConnectionSecurityLevel.SECURE).when(mLocationBarDataProvider).getSecurityLevel();
        clearInvocations(mUrlCoordinator);

        mMediator.onSecurityStateChanged();

        verify(mUrlCoordinator).setAccessibilityWarning(eq(null));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testUrlBarAccessibilityWarning_notSecure_flagOff() {
        mMediator.onFinishNativeInitialization();
        clearInvocations(mUrlCoordinator);

        mMediator.onSecurityStateChanged();

        verify(mUrlCoordinator).setAccessibilityWarning(eq(null));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testUrlBarAccessibilityWarning_notSecure_flagOn_focused() {
        mMediator.onFinishNativeInitialization();
        doReturn(ConnectionSecurityLevel.WARNING).when(mLocationBarDataProvider).getSecurityLevel();

        // Focus the URL bar.
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        clearInvocations(mUrlCoordinator);

        mMediator.onSecurityStateChanged();

        // The warning should be null because the URL bar is focused.
        verify(mUrlCoordinator).setAccessibilityWarning(eq(null));

        // Unfocus the URL bar.
        clearInvocations(mUrlCoordinator);
        mMediator.onUrlFocusChange(/* hasFocus= */ false);

        // Now that it's unfocused, it should set the non-secure warning.
        verify(mUrlCoordinator)
                .setAccessibilityWarning(
                        eq(mContext.getString(R.string.page_info_not_secure_description)));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testUrlBarAccessibilityWarning_ntp_flagOn() {
        mMediator.onFinishNativeInitialization();
        doReturn(new GURL("chrome-native://newtab/")).when(mTab).getUrl();
        doReturn(ConnectionSecurityLevel.NONE).when(mLocationBarDataProvider).getSecurityLevel();
        clearInvocations(mUrlCoordinator);

        mMediator.onSecurityStateChanged();

        verify(mUrlCoordinator).setAccessibilityWarning(eq(null));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testUrlBarAccessibilityWarning_emptyUrl_flagOn() {
        mMediator.onFinishNativeInitialization();
        doReturn(GURL.emptyGURL()).when(mTab).getUrl();
        doReturn(ConnectionSecurityLevel.NONE).when(mLocationBarDataProvider).getSecurityLevel();
        clearInvocations(mUrlCoordinator);

        mMediator.onSecurityStateChanged();

        verify(mUrlCoordinator).setAccessibilityWarning(eq(null));
    }

    @Test
    public void testReparenting_onSessionRestoration_whenUrlAlreadyFocused() {
        // Start in a focused but not reparented state.
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        assertFalse(mMediator.isParentedToSuggestionsContainer());

        // Complete initialization after focus has already happened.
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        doReturn(mLocationBarParent).when(mLocationBarLayout).getParent();
        doReturn(mSuggestionsContainer).when(mAutocompleteCoordinator).getSuggestionsContainer();
        doReturn(mDropdown).when(mSuggestionsContainer).takeDropdownView();
        MarginLayoutParams layoutParams = new MarginLayoutParams(-2, -2);
        doReturn(layoutParams).when(mLocationBarLayout).getLayoutParams();
        doReturn(mPlaceholder)
                .when(mLocationBarLayout)
                .findViewById(R.id.suggestions_container_placeholder);
        int placeholderIndex = 2;
        doReturn(placeholderIndex).when(mLocationBarLayout).indexOfChild(mPlaceholder);

        mSessionState.getAutocompleteInput().setDisplayState(DisplayState.SUGGESTIONS);
        mMediator.beginInput(mSessionState.getAutocompleteInput());

        assertTrue(mMediator.isParentedToSuggestionsContainer());
        verify(mSuggestionsContainer).addView(mLocationBarLayout, 0, layoutParams);
        verify(mUrlCoordinator).startReparenting();
        verify(mUrlCoordinator).finishReparenting(true);
    }

    @Test
    public void testStandbyEndsWithRequestTypeChanged() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        clearInvocations(mLocationBarLayout);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        mMediator.beginInput(input);
        verify(mLocationBarLayout, atLeastOnce()).setShowFocusRing(true);
        verify(mLocationBarLayout, never()).setShowFocusRing(false);
        clearInvocations(mLocationBarLayout);

        input.setDisplayState(DisplayState.SUGGESTIONS);
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mLocationBarLayout, atLeastOnce()).setShowFocusRing(false);
        verify(mLocationBarLayout, never()).setShowFocusRing(true);
    }

    @Test
    public void onUrlFocusChange_keyboardForward_entersStandbyNoPopover() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mMediator.onUrlFocusChange(new UrlBarFocusChangeInfo(true, View.FOCUS_FORWARD));

        verify(mLocationBarLayout, atLeastOnce()).setShowFocusRing(true);
        verify(mUrlCoordinator, never()).startReparenting();
    }

    @Test
    public void onUrlFocusChange_programmaticFocus_keepsExistingPath() {
        mMediator.onUrlFocusChange(new UrlBarFocusChangeInfo(true, View.FOCUS_DOWN));

        verify(mLocationBarLayout, atLeastOnce()).setShowFocusRing(true);
    }

    @Test
    public void testTranslateDisplaySelectionToEditing() {
        // display: "youtube.com/?app=desktop", selection [3,7] = "tube"
        // editing: "www.youtube.com/?app=desktop", expect [7,11] = "tube"
        assertEquals(
                new TextSelection(7, 11),
                LocationBarMediator.translateDisplaySelectionToEditing(
                        new TextSelection(3, 7),
                        "youtube.com/?app=desktop",
                        "www.youtube.com/?app=desktop"));

        // Collapsed selection (just a cursor) -> unchanged, never select-all.
        assertEquals(
                new TextSelection(5, 5),
                LocationBarMediator.translateDisplaySelectionToEditing(
                        new TextSelection(5, 5), "youtube.com", "www.youtube.com"));
    }

    @Test
    @SuppressWarnings("unchecked")
    public void testAlwaysShowAiModePrefTogglesAndSyncs() throws Exception {
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        verify(mUrlCoordinator).setShowAiMode(true);
        verify(mUrlCoordinator).setShowAiModeLabel("Always show AI Mode");
        verify(mUrlCoordinator).setShowAiModeCallback(mCallbackCaptor.capture());
        assertNotNull(mCallbackCaptor.getValue());

        // Toggle the pref via callback (set to false) and verify it writes to PrefService
        // and updates the coordinator directly
        mCallbackCaptor.getValue().onResult(false);
        verify(mPrefService).setBoolean(Pref.SHOW_AI_MODE_OMNIBOX_BUTTON, false);
        verify(mUrlCoordinator).setShowAiMode(false);

        clearInvocations(mUrlCoordinator);
        mAiModeButtonUiConfigSupplier.set(
                createTestAiModeButtonUiConfig(
                        "Always show Bing Copilot",
                        "https://bing.com/chat?q={searchTerms}",
                        new GURL("https://bing.com/chat")));
        verify(mUrlCoordinator).setShowAiModeLabel("Always show Bing Copilot");
    }

    @Test
    public void testAlwaysShowAiMode_disabledWhenNotAimEligible() {
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mAiModeButtonUiConfigSupplier.set(null);
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        verify(mUrlCoordinator).setShowAiModeLabel(null);
        verify(mUrlCoordinator).setShowAiModeCallback(null);
    }

    @Test
    @SuppressWarnings("unchecked")
    public void testAlwaysShowAiMode_aimEligible_notFuseboxEligible() {
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        doReturn(false).when(mComposeboxBridgeJni).isFuseboxEligibleForProfile(any());
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        verify(mUrlCoordinator).setShowAiMode(true);
        verify(mUrlCoordinator).setShowAiModeLabel("Always show AI Mode");
        verify(mUrlCoordinator).setShowAiModeCallback(mCallbackCaptor.capture());
        assertNotNull(mCallbackCaptor.getValue());
    }

    @Test
    public void testHandleKeyNavigationEventIneligibleKey() {
        doReturn(KeyEvent.KEYCODE_A).when(mKeyEvent).getKeyCode();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        assertFalse(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_A, mKeyEvent));
    }

    @Test
    public void testHandleKeyNavigationEvent_activate() {
        doReturn(KeyEvent.KEYCODE_ENTER).when(mKeyEvent).getKeyCode();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        doReturn(9999L).when(mKeyEvent).getEventTime();

        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_ENTER, mKeyEvent));
        verify(mAutocompleteCoordinator)
                .loadTypedOmniboxText(eq(9999L), eq(NavigationTarget.CURRENT_TAB));

        doReturn(true).when(mKeyEvent).isAltPressed();
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_ENTER, mKeyEvent));
        verify(mAutocompleteCoordinator)
                .loadTypedOmniboxText(eq(9999L), eq(NavigationTarget.NEW_TAB));

        doReturn(false).when(mKeyEvent).isAltPressed();
        doReturn(true).when(mKeyEvent).isShiftPressed();
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_ENTER, mKeyEvent));
        verify(mAutocompleteCoordinator)
                .loadTypedOmniboxText(eq(9999L), eq(NavigationTarget.NEW_WINDOW));

        // Open in background tab. alt + shift + enter case
        doReturn(true).when(mKeyEvent).isAltPressed();
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_ENTER, mKeyEvent));
        verify(mAutocompleteCoordinator)
                .loadTypedOmniboxText(eq(9999L), eq(NavigationTarget.NEW_BACKGROUND_TAB));
    }

    @Test
    public void testHandleKeyNavigationEvent_delegateToAutocomplete() {
        doReturn(KeyEvent.KEYCODE_TAB).when(mKeyEvent).getKeyCode();
        doReturn(true).when(mKeyEvent).hasNoModifiers();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        mPlusButton.setVisibility(View.VISIBLE);
        doReturn(View.VISIBLE).when(mDeleteButton).getVisibility();
        doReturn(View.GONE).when(mActivationChip).getVisibility();
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        doReturn(true).when(mAutocompleteCoordinator).isFirstItemSelectedByDefault();

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH).setUserText("user text");
        mMediator.beginInput(input);

        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();
        assertEquals(2, selectionController.getPosition().intValue());
        doReturn(true).when(mAutocompleteCoordinator).selectFirstItem();
        doReturn(true)
                .when(mAutocompleteCoordinator)
                .handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertEquals(4, selectionController.getPosition().intValue());
        verify(mAutocompleteCoordinator).selectFirstItem();
        verify(mAutocompleteCoordinator).handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);
        assertTrue(selectionController.isAutocompleteListSelected());

        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertEquals(4, selectionController.getPosition().intValue());
        assertTrue(selectionController.isAutocompleteListSelected());

        doReturn(KeyEvent.KEYCODE_ENTER).when(mKeyEvent).getKeyCode();
        doReturn(true)
                .when(mAutocompleteCoordinator)
                .handleKeyEvent(KeyEvent.KEYCODE_ENTER, mKeyEvent);
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_ENTER, mKeyEvent));
        verify(mAutocompleteCoordinator).handleKeyEvent(KeyEvent.KEYCODE_ENTER, mKeyEvent);

        doReturn(KeyEvent.KEYCODE_TAB).when(mKeyEvent).getKeyCode();
        doReturn(false)
                .when(mAutocompleteCoordinator)
                .handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);
        when(mAutocompleteCoordinator.getSelectedIndex()).thenReturn(1, 2);
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertEquals(5, selectionController.getPosition().intValue());
        assertFalse(selectionController.isAutocompleteListSelected());
        verify(mAutocompleteCoordinator).resetSelection();

        doReturn(false).when(mKeyEvent).hasNoModifiers();
        doReturn(true).when(mKeyEvent).hasModifiers(KeyEvent.META_SHIFT_ON);
        doReturn(true).when(mAutocompleteCoordinator).selectLastItem();
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertEquals(4, selectionController.getPosition().intValue());
        verify(mAutocompleteCoordinator).selectFirstItem();
        assertTrue(selectionController.isAutocompleteListSelected());

        when(mAutocompleteCoordinator.getSelectedIndex()).thenReturn(2, 1);
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertFalse(selectionController.isAutocompleteListSelected());
        verify(mAutocompleteCoordinator, times(2)).resetSelection();
        assertEquals(2, selectionController.getPosition().intValue());
    }

    @Test
    public void testHandleKeyNavigationEventDelegateToFusebox() {
        doReturn(KeyEvent.KEYCODE_TAB).when(mKeyEvent).getKeyCode();
        doReturn(true).when(mKeyEvent).hasNoModifiers();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        mPlusButton.setVisibility(View.VISIBLE);
        doReturn(View.VISIBLE).when(mDeleteButton).getVisibility();
        doReturn(View.GONE).when(mActivationChip).getVisibility();
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        mHasAttachmentsSupplier.set(true);

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH).setUserText("user text");
        mMediator.beginInput(input);

        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();

        // Position 0: UrlBar
        // Position 1: ActivationChip (GONE)
        // Position 2: DeleteButton
        // Position 3: FuseboxAttachments
        // Position 4: AutocompleteList

        // Move to DeleteButton
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertEquals(2, selectionController.getPosition().intValue());

        // Move to FuseboxAttachments
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertEquals(3, selectionController.getPosition().intValue());
        verify(mFuseboxCoordinator).selectFirstAttachment();

        // Test delegation of key event to FuseboxCoordinator when FuseboxAttachments is selected
        doReturn(true).when(mFuseboxCoordinator).handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mFuseboxCoordinator).handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);

        // Test moving backwards to FuseboxAttachments
        doReturn(false).when(mKeyEvent).hasNoModifiers();
        doReturn(true).when(mKeyEvent).hasModifiers(KeyEvent.META_SHIFT_ON);

        // Move from AutocompleteList (Position 4) back to FuseboxAttachments (Position 3)
        selectionController.selectAutocompleteList();
        assertEquals(4, selectionController.getPosition().intValue());
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertEquals(3, selectionController.getPosition().intValue());
        verify(mFuseboxCoordinator).selectLastAttachment();
    }

    @Test
    public void testOnPerformPasteAndGo() {
        mMediator.onFinishNativeInitialization();
        mMediator.onPerformPasteAndGo("pasted text");
        verify(mAutocompleteCoordinator)
                .loadPastedText(eq("pasted text"), anyLong(), eq(NavigationTarget.CURRENT_TAB));
    }

    @Test
    public void testHandleKeyNavigationEvent_ctrlTab_notHandled() {
        doReturn(KeyEvent.KEYCODE_TAB).when(mKeyEvent).getKeyCode();
        doReturn(false).when(mKeyEvent).hasNoModifiers();
        doReturn(false).when(mKeyEvent).hasModifiers(KeyEvent.META_SHIFT_ON);
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();

        assertFalse(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
    }

    @Test
    public void testHandleKeyNavigationEvent_dpadDown_standby_togglesEnabled() {
        doReturn(KeyEvent.KEYCODE_DPAD_DOWN).when(mKeyEvent).getKeyCode();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();

        var input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.STANDBY);
        mMediator.beginInput(input);

        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_DPAD_DOWN, mKeyEvent));
        assertAutocompleteState(AutocompleteState.ENABLED);
    }

    @Test
    public void testHandleKeyNavigationEvent_dpadDown_notStandby_doesNotToggle() {
        doReturn(KeyEvent.KEYCODE_DPAD_DOWN).when(mKeyEvent).getKeyCode();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();

        var input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.ENABLED);
        mMediator.beginInput(input);

        assertFalse(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_DPAD_DOWN, mKeyEvent));
        assertAutocompleteState(AutocompleteState.ENABLED);
    }

    @Test
    public void testHandleKeyNavigationEvent_dpadUp_standby_togglesEnabled() {
        doReturn(KeyEvent.KEYCODE_DPAD_UP).when(mKeyEvent).getKeyCode();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();

        var input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.STANDBY);
        mMediator.beginInput(input);

        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_DPAD_UP, mKeyEvent));
        assertAutocompleteState(AutocompleteState.ENABLED);
    }

    @Test
    public void testHandleKeyNavigationEvent_dpadUp_notStandby_doesNotToggle() {
        doReturn(KeyEvent.KEYCODE_DPAD_UP).when(mKeyEvent).getKeyCode();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();

        var input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.ENABLED);
        mMediator.beginInput(input);

        assertFalse(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_DPAD_UP, mKeyEvent));
        assertAutocompleteState(AutocompleteState.ENABLED);
    }

    @Test
    public void testHandleKeyNavigationEvent_dpadInStandbyWhenTextWrapping_notHandled() {
        doReturn(KeyEvent.KEYCODE_DPAD_DOWN).when(mKeyEvent).getKeyCode();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        mUrlTextWrappingSupplier.set(true);

        var input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.STANDBY);
        mMediator.beginInput(input);

        assertFalse(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_DPAD_DOWN, mKeyEvent));
        assertAutocompleteState(AutocompleteState.STANDBY);
    }

    @Test
    public void testHandleKeyNavigationEvent_urlBarAutocomplete_activationChipVisible() {
        setUpForwardTabKeyEvent();
        doReturn(View.VISIBLE).when(mActivationChip).getVisibility();
        doReturn(true).when(mUrlCoordinator).hasAutocomplete();

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH).setUserText("user text");
        mMediator.beginInput(input);

        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mUrlCoordinator).maybeAcceptInlineSuggestion(mKeyEvent);
        verify(mActivationChip).setSelected(true);
    }

    @Test
    public void testHandleKeyNavigationEvent_urlBarAutocomplete_activationChipGone() {
        setUpForwardTabKeyEvent();
        doReturn(View.GONE).when(mDeleteButton).getVisibility();
        doReturn(View.GONE).when(mActivationChip).getVisibility();
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        doReturn(true).when(mAutocompleteCoordinator).isFirstItemSelectedByDefault();
        doReturn(true).when(mAutocompleteCoordinator).selectFirstItem();
        doReturn(true)
                .when(mAutocompleteCoordinator)
                .handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);
        doReturn(true).when(mUrlCoordinator).hasAutocomplete();

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH).setUserText("user text");
        mMediator.beginInput(input);

        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mUrlCoordinator, never()).maybeAcceptInlineSuggestion(any());
        verify(mAutocompleteCoordinator).selectFirstItem();
        verify(mAutocompleteCoordinator).handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);
    }

    @Test
    public void testHandleKeyNavigationEvent_urlBarAutocomplete_deleteButtonVisible() {
        setUpForwardTabKeyEvent();
        doReturn(View.VISIBLE).when(mDeleteButton).getVisibility();
        doReturn(View.GONE).when(mActivationChip).getVisibility();
        doReturn(true).when(mUrlCoordinator).hasAutocomplete();

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH).setUserText("user text");
        mMediator.beginInput(input);

        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mUrlCoordinator, never()).maybeAcceptInlineSuggestion(any());
        verify(mDeleteButton).setSelected(true);
    }

    @Test
    public void testHandleKeyNavigationEvent_activationChipAppearsDuringAutocompleteTraversal() {
        setUpForwardTabKeyEvent();
        doReturn(View.GONE).when(mDeleteButton).getVisibility();
        doReturn(View.GONE).when(mActivationChip).getVisibility();
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        doReturn(true).when(mAutocompleteCoordinator).isFirstItemSelectedByDefault();
        doReturn(true).when(mAutocompleteCoordinator).selectFirstItem();
        doReturn(true)
                .when(mAutocompleteCoordinator)
                .handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH).setUserText("youtube.com");
        mMediator.beginInput(input);

        // First Tab enters the autocomplete list while the activation chip is hidden.
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mAutocompleteCoordinator).selectFirstItem();
        clearInvocations(mAutocompleteCoordinator);

        // Simulating a Search suggestion becoming selected makes the activation chip visible.
        doReturn(View.VISIBLE).when(mActivationChip).getVisibility();
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mAutocompleteCoordinator, never()).selectFirstItem();
        verify(mAutocompleteCoordinator).handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);

        // Shift+Tab exiting the autocomplete list can now reach the visible activation chip.
        doReturn(false).when(mKeyEvent).hasNoModifiers();
        doReturn(true).when(mKeyEvent).hasModifiers(KeyEvent.META_SHIFT_ON);
        doReturn(false)
                .when(mAutocompleteCoordinator)
                .handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mActivationChip).setSelected(true);
    }

    @Test
    public void testHandleKeyNavigationEvent_activationOnHiddenView_resetsSelection() {
        setUpForwardTabKeyEvent();
        doReturn(View.VISIBLE).when(mActivationChip).getVisibility();
        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH).setUserText("user text");
        mMediator.beginInput(input);

        // Tab to the activation chip, then hide it before pressing Enter.
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        doReturn(View.GONE).when(mActivationChip).getVisibility();
        doReturn(KeyEvent.KEYCODE_ENTER).when(mKeyEvent).getKeyCode();
        doReturn(1234L).when(mKeyEvent).getEventTime();

        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_ENTER, mKeyEvent));
        verify(mAutocompleteCoordinator).loadTypedOmniboxText(1234L, NavigationTarget.CURRENT_TAB);
    }

    @Test
    public void testHandleKeyNavigationEvent_tabToActivationChip() {
        setUpTabToActivationChip(DisplayState.SUGGESTIONS, /* withInitialUserText= */ true);

        // Tab from UrlBar to ActivationChip.
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mActivationChip).setSelected(true);
        verify(mUrlCoordinator)
                .setUrlBarData(any(), eq(ScrollType.NO_SCROLL), eq(TextSelection.SELECT_END));
    }

    @Test
    public void testHandleKeyNavigationEvent_tabToActivationChip_drafting() {
        setUpTabToActivationChip(DisplayState.DRAFTING);

        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mActivationChip).setSelected(true);
        verify(mUrlBar).setSelected(false);
    }

    @Test
    public void testHandleKeyNavigationEvent_tabToActivationChip_suggestions() {
        setUpTabToActivationChip(DisplayState.SUGGESTIONS);

        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mActivationChip).setSelected(true);
        verify(mUrlBar).setSelected(true);
    }

    @Test
    public void testHandleKeyNavigationEvent_navigateToFirstItemInTypedState() {
        doReturn(KeyEvent.KEYCODE_TAB).when(mKeyEvent).getKeyCode();
        doReturn(true).when(mKeyEvent).hasNoModifiers();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        mPlusButton.setVisibility(View.VISIBLE);
        doReturn(View.GONE).when(mDeleteButton).getVisibility();
        doReturn(View.VISIBLE).when(mActivationChip).getVisibility();
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        doReturn(true).when(mAutocompleteCoordinator).isFirstItemSelectedByDefault();
        doReturn(true).when(mAutocompleteCoordinator).selectFirstItem();
        doReturn(true)
                .when(mAutocompleteCoordinator)
                .handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH).setUserText("user text");
        mMediator.beginInput(input);

        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();
        verify(mAutocompleteCoordinator).selectFirstItem();
        verify(mAutocompleteCoordinator).handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);
        assertTrue(selectionController.isAutocompleteListSelected());

        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertEquals(4, selectionController.getPosition().intValue());
        assertTrue(selectionController.isAutocompleteListSelected());

        doReturn(false).when(mKeyEvent).hasNoModifiers();
        doReturn(true).when(mKeyEvent).hasModifiers(KeyEvent.META_SHIFT_ON);
        when(mAutocompleteCoordinator.getSelectedIndex()).thenReturn(1, 0);
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mAutocompleteCoordinator).resetSelection();
        assertFalse(selectionController.isAutocompleteListSelected());
    }

    @Test
    public void testHandleKeyNavigationEvent_typedSingleSuggestionSkipsPastAutocomplete() {
        setUpForwardTabKeyEvent();
        mPlusButton.setVisibility(View.VISIBLE);
        doReturn(View.GONE).when(mDeleteButton).getVisibility();
        doReturn(View.VISIBLE).when(mActivationChip).getVisibility();
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        doReturn(true).when(mAutocompleteCoordinator).isFirstItemSelectedByDefault();
        doReturn(true).when(mAutocompleteCoordinator).selectFirstItem();
        doReturn(false)
                .when(mAutocompleteCoordinator)
                .handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH)
                .setDisplayState(DisplayState.SUGGESTIONS)
                .setUserText("user text");
        mMediator.beginInput(input);

        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();

        // Tab 1: UrlBar -> AIM chip.
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertEquals(1, selectionController.getPosition().intValue());

        // Tab 2: AIM chip -> Autocomplete (single suggestion) -> skips directly to Plus button.
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mAutocompleteCoordinator).selectFirstItem();
        verify(mAutocompleteCoordinator).resetSelection();
        assertEquals(5, selectionController.getPosition().intValue());
        assertFalse(selectionController.isAutocompleteListSelected());
    }

    @Test
    public void testHandleKeyNavigationEvent_shiftTabTypedSingleSuggestionSkipsPastAutocomplete() {
        doReturn(KeyEvent.KEYCODE_TAB).when(mKeyEvent).getKeyCode();
        doReturn(false).when(mKeyEvent).hasNoModifiers();
        doReturn(true).when(mKeyEvent).hasModifiers(KeyEvent.META_SHIFT_ON);
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        mPlusButton.setVisibility(View.VISIBLE);
        mMicButton.setVisibility(View.GONE);
        mNavigateButton.setVisibility(View.GONE);
        doReturn(View.GONE).when(mDeleteButton).getVisibility();
        doReturn(View.VISIBLE).when(mActivationChip).getVisibility();
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        doReturn(true).when(mAutocompleteCoordinator).isFirstItemSelectedByDefault();
        doReturn(true).when(mAutocompleteCoordinator).selectLastItem();
        doReturn(true).when(mAutocompleteCoordinator).isFirstItemSelected();

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH)
                .setDisplayState(DisplayState.SUGGESTIONS)
                .setUserText("user text");
        mMediator.beginInput(input);

        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();

        // Shift+Tab 1: UrlBar (0) -> wraps to Plus button (5).
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertEquals(5, selectionController.getPosition().intValue());

        // Shift+Tab 2: Plus button (5) -> Autocomplete (1 item: index 0) -> resets & skips to AIM
        // chip (1).
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mAutocompleteCoordinator).selectLastItem();
        verify(mAutocompleteCoordinator).resetSelection();
        assertEquals(1, selectionController.getPosition().intValue());
        assertFalse(selectionController.isAutocompleteListSelected());
    }

    @Test
    public void testHandleKeyNavigationEvent_shiftTabEmptyAutocomplete_selectsLastAttachment() {
        doReturn(KeyEvent.KEYCODE_TAB).when(mKeyEvent).getKeyCode();
        doReturn(false).when(mKeyEvent).hasNoModifiers();
        doReturn(true).when(mKeyEvent).hasModifiers(KeyEvent.META_SHIFT_ON);
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        mPlusButton.setVisibility(View.VISIBLE);
        mMicButton.setVisibility(View.GONE);
        mNavigateButton.setVisibility(View.GONE);
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        doReturn(false).when(mAutocompleteCoordinator).selectLastItem();
        mHasAttachmentsSupplier.set(true);

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH)
                .setDisplayState(DisplayState.SUGGESTIONS)
                .setUserText("user text");
        mMediator.beginInput(input);

        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();

        // Shift+Tab 1: UrlBar (0) -> wraps to Plus button (5).
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertEquals(5, selectionController.getPosition().intValue());

        // Shift+Tab 2: Plus button (5) -> empty Autocomplete (4) -> skips to attachments (3).
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        assertEquals(3, selectionController.getPosition().intValue());
        verify(mFuseboxCoordinator).selectLastAttachment();
    }

    @Test
    public void testHandleKeyNavigationEvent_shiftTabToFirst_resetsSelectionBeforeActivationChip() {
        doReturn(KeyEvent.KEYCODE_TAB).when(mKeyEvent).getKeyCode();
        doReturn(false).when(mKeyEvent).hasNoModifiers();
        doReturn(true).when(mKeyEvent).hasModifiers(KeyEvent.META_SHIFT_ON);
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        doReturn(View.GONE).when(mDeleteButton).getVisibility();
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        doReturn(true).when(mAutocompleteCoordinator).isFirstItemSelectedByDefault();
        doReturn(true)
                .when(mAutocompleteCoordinator)
                .handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);

        // Simulate view 0 being detached so previewMatchUrl initially keeps the AIM chip hidden
        // until resetSelection() synchronously restores the default match preview.
        int[] chipVisibility = {View.GONE};
        doAnswer(invocation -> chipVisibility[0]).when(mActivationChip).getVisibility();
        doAnswer(
                        invocation -> {
                            chipVisibility[0] = View.VISIBLE;
                            return null;
                        })
                .when(mAutocompleteCoordinator)
                .resetSelection();

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH)
                .setDisplayState(DisplayState.SUGGESTIONS)
                .setUserText("user text");
        mMediator.beginInput(input);

        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();
        selectionController.selectAutocompleteList();

        when(mAutocompleteCoordinator.getSelectedIndex()).thenReturn(1, 0);
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mAutocompleteCoordinator).resetSelection();
        assertEquals(1, selectionController.getPosition().intValue());
        verify(mActivationChip).setSelected(true);
    }

    @Test
    public void testHandleKeyNavigationEvent_shiftTabHeaderSkippedToFirst_selectsLastAttachment() {
        doReturn(KeyEvent.KEYCODE_TAB).when(mKeyEvent).getKeyCode();
        doReturn(false).when(mKeyEvent).hasNoModifiers();
        doReturn(true).when(mKeyEvent).hasModifiers(KeyEvent.META_SHIFT_ON);
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        doReturn(true).when(mAutocompleteCoordinator).isFirstItemSelectedByDefault();
        doReturn(true)
                .when(mAutocompleteCoordinator)
                .handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);
        mHasAttachmentsSupplier.set(true);

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH)
                .setDisplayState(DisplayState.SUGGESTIONS)
                .setUserText("user text");
        mMediator.beginInput(input);

        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();
        selectionController.selectAutocompleteList();
        assertTrue(selectionController.isAutocompleteListSelected());

        // Simulate Shift+Tab skipping an unselectable item at index 1 (2 -> 0).
        when(mAutocompleteCoordinator.getSelectedIndex()).thenReturn(2, 0);
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mAutocompleteCoordinator).resetSelection();
        assertEquals(3, selectionController.getPosition().intValue());
        verify(mFuseboxCoordinator).selectLastAttachment();
    }

    @Test
    public void testHandleKeyNavigationEvent_nonDefaultFirstItemSelectionDoesNotSkipFirstItem() {
        setUpForwardTabKeyEvent();
        mPlusButton.setVisibility(View.VISIBLE);
        doReturn(View.GONE).when(mDeleteButton).getVisibility();
        doReturn(View.GONE).when(mActivationChip).getVisibility();
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        doReturn(false).when(mAutocompleteCoordinator).isFirstItemSelectedByDefault();
        doReturn(true).when(mAutocompleteCoordinator).selectFirstItem();

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH)
                .setDisplayState(DisplayState.SUGGESTIONS)
                .setUserText("user text");
        mMediator.beginInput(input);

        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();

        // When the first item is not selected by default (e.g. mobile or Tab Search Overlay),
        // entering autocomplete selects the first item without re-handling Tab.
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mAutocompleteCoordinator).selectFirstItem();
        verify(mAutocompleteCoordinator, never()).handleKeyEvent(anyInt(), any());
        assertTrue(selectionController.isAutocompleteListSelected());
        assertEquals(4, selectionController.getPosition().intValue());
    }

    @Test
    public void testHandleKeyNavigationEvent_multipleRoundsOfTabbingRevisitActivationChip() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        setUpForwardTabKeyEvent();
        mPlusButton.setVisibility(View.VISIBLE);
        mMicButton.setVisibility(View.GONE);
        mNavigateButton.setVisibility(View.GONE);
        doReturn(View.GONE).when(mDeleteButton).getVisibility();
        doReturn(View.VISIBLE).when(mActivationChip).getVisibility();
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();
        doReturn(true).when(mAutocompleteCoordinator).selectFirstItem();

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH)
                .setDisplayState(DisplayState.SUGGESTIONS);
        mMediator.beginInput(input);
        input.setInitialUserText("https://example.com").setUserText("https://example.com");
        String[] currentUrlText = {"https://example.com"};
        doAnswer(invocation -> currentUrlText[0])
                .when(mUrlCoordinator)
                .getTextWithoutAutocomplete();
        doAnswer(
                        invocation -> {
                            UrlBarData data = invocation.getArgument(0);
                            currentUrlText[0] = data.editingText != null ? data.editingText : "";
                            return true;
                        })
                .when(mUrlCoordinator)
                .setUrlBarData(any(), anyInt(), any());

        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();

        for (int round = 0; round < 3; round++) {
            // UrlBar (0) -> AIM chip (1).
            clearInvocations(mActivationChip);
            assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
            assertEquals(1, selectionController.getPosition().intValue());
            verify(mActivationChip).setSelected(true);
            assertEquals("", input.getUserText());
            assertEquals("", currentUrlText[0]);

            // AIM chip (1) -> Autocomplete (4), selects first suggestion.
            assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
            assertTrue(selectionController.isAutocompleteListSelected());
            currentUrlText[0] = "https://news.example.com";
            input.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);

            // Advance through suggestions, then hit end of dropdown (returns false).
            doReturn(true)
                    .when(mAutocompleteCoordinator)
                    .handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);
            assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
            assertTrue(selectionController.isAutocompleteListSelected());

            clearInvocations(mAutocompleteCoordinator, mLocationBarLayout);
            doReturn(false)
                    .when(mAutocompleteCoordinator)
                    .handleKeyEvent(KeyEvent.KEYCODE_TAB, mKeyEvent);
            assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
            verify(mAutocompleteCoordinator).resetSelection();
            // Clearing previewed suggestion text must also clear previewMatchUrl and refresh
            // button/AIM-chip state.
            assertEquals("", currentUrlText[0]);
            assertNull(input.getPreviewMatchUrl());
            verify(mLocationBarLayout, atLeastOnce()).setAiModeButtonState(anyInt());
            assertFalse(selectionController.isAutocompleteListSelected());
            assertEquals(5, selectionController.getPosition().intValue()); // Plus button.

            // Plus button (5) -> wraps back to UrlBar (0).
            assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
            assertEquals(0, selectionController.getPosition().intValue());
        }
    }

    @Test
    public void testHandleKeyNavigationEvent_downKeySelectsAutocomplete() {
        doReturn(KeyEvent.KEYCODE_DPAD_DOWN).when(mKeyEvent).getKeyCode();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        mPlusButton.setVisibility(View.VISIBLE);
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH).setUserText("user text");
        mMediator.beginInput(input);

        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();
        assertEquals(0, selectionController.getPosition().intValue());
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_DPAD_DOWN, mKeyEvent));
        assertEquals(4, selectionController.getPosition().intValue());
        assertTrue(selectionController.isAutocompleteListSelected());
        verify(mAutocompleteCoordinator).handleKeyEvent(KeyEvent.KEYCODE_DPAD_DOWN, mKeyEvent);
    }

    @Test
    public void testHandleKeyNavigationEvent_upKeySelectsAutocomplete() {
        doReturn(KeyEvent.KEYCODE_DPAD_UP).when(mKeyEvent).getKeyCode();
        doReturn(KeyEvent.ACTION_DOWN).when(mKeyEvent).getAction();
        mPlusButton.setVisibility(View.VISIBLE);
        doReturn(true).when(mAutocompleteCoordinator).isServingSuggestions();

        var input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH).setUserText("user text");
        mMediator.beginInput(input);

        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();
        assertEquals(0, selectionController.getPosition().intValue());
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_DPAD_UP, mKeyEvent));
        assertEquals(4, selectionController.getPosition().intValue());
        assertTrue(selectionController.isAutocompleteListSelected());
        verify(mAutocompleteCoordinator).handleKeyEvent(KeyEvent.KEYCODE_DPAD_UP, mKeyEvent);
    }

    @Test
    public void testShowUrlBarCursorWithoutFocusAnimations_disabledState_earlyReturns() {
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.DISABLED);

        mMediator.showUrlBarCursorWithoutFocusAnimations();

        assertFalse(mSessionState.isSessionActive());
    }

    @Test
    public void testShowUrlBarCursorWithoutFocusAnimations_enabledState_startsSession() {
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);

        mMediator.showUrlBarCursorWithoutFocusAnimations();

        assertTrue(mSessionState.isSessionActive());
        assertAutocompleteState(AutocompleteState.STANDBY);
    }

    @Test
    public void testShowUrlBarCursorWithoutFocusAnimations_activeSession_preservesExistingInput() {
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mSessionState.getAutocompleteInput().setUserText("active text", TextSelection.SELECT_END);
        activateSessionState(mWebContents);
        assertTrue(mSessionState.isSessionActive());

        mMediator.showUrlBarCursorWithoutFocusAnimations();

        assertEquals("active text", mSessionState.getAutocompleteInput().getUserText());
    }

    @Test
    public void
            testShowUrlBarCursorWithoutFocusAnimations_activeSession_resumesInputAndRequestsFocus() {
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mSessionState.getAutocompleteInput().setUserText("active text", TextSelection.SELECT_END);
        activateSessionState(mWebContents);
        assertTrue(mSessionState.isSessionActive());
        clearInvocations(mUrlCoordinator);

        mMediator.showUrlBarCursorWithoutFocusAnimations();

        verify(mUrlCoordinator).beginInput(mSessionState);
        verify(mUrlCoordinator).requestFocus();
        assertTrue(mMediator.isUrlBarFocusedWithoutAnimation());
    }

    @Test
    public void testBeginInput_fromUnanimatedFocus_transitionsToEnabledAndDoesNotShowScrim() {
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);

        mMediator.showUrlBarCursorWithoutFocusAnimations();
        assertTrue(mSessionState.isSessionActive());
        assertAutocompleteState(AutocompleteState.STANDBY);
        assertTrue(mMediator.isUrlBarFocusedWithoutAnimation());
        verify(mScrimHandler, never()).setVisibility(true);

        mMediator.beginInput(
                new AutocompleteInput(OmniboxFocusReason.FAKE_BOX_TAP)
                        .setAutocompleteState(AutocompleteState.ENABLED));

        assertAutocompleteState(AutocompleteState.ENABLED);
        assertFalse(mMediator.isUrlBarFocusedWithoutAnimation());
        // We don't show the scrim on desktop
        verify(mScrimHandler, never()).setVisibility(true);
    }

    @Test
    public void testOnUrlFocusChange_regularFocus_transitionsToEnabledState() {
        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.DISABLED);

        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        assertAutocompleteState(AutocompleteState.ENABLED);
    }

    @Test
    public void testOnTabChanged_enabledState_transitionsToStandby() {
        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
        activateSessionState(mWebContents);
        mMediator.beginInput(mSessionState.getAutocompleteInput());
        assertTrue(mSessionState.isSessionActive());

        mMediator.onTabChanged(null);

        assertAutocompleteState(AutocompleteState.STANDBY);
        assertTrue(mMediator.isUrlBarFocusedWithoutAnimation());
    }

    @Test
    public void testOnTabChanged_activeInput_focusesCurrentTab() {
        mMediator.beginInput(mSessionState.getAutocompleteInput());
        mSessionState.deactivate();
        assertFalse(mSessionState.isSessionActive());
        mMediator.onTabChanged(null);

        verify(mTabView).requestFocus();
    }

    @Test
    public void testOnTabChanged_inactiveInput_doesNotFocusCurrentTab() {
        assertFalse(mSessionState.isSessionActive());
        mMediator.onTabChanged(null);

        verify(mTabView, never()).requestFocus();
    }

    @Test
    public void testTabSwitch_previouslyDeactivated_remainsDisabled() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);

        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
        activateSessionState(mWebContents);
        mMediator.beginInput(mSessionState.getAutocompleteInput());
        assertTrue(mSessionState.isSessionActive());

        mMediator.onUrlFocusChange(/* hasFocus= */ false);
        assertFalse(mSessionState.isSessionActive());
        assertAutocompleteState(AutocompleteState.DISABLED);

        // Simulate switching to another tab and back. We always return the same input anyway.
        mMediator.onTabChanged(null);
        mMediator.onTabChanged(null);
        assertFalse(mSessionState.isSessionActive());

        mMediator.onUrlChanged(/* isTabChanging= */ true);
        assertFalse(mSessionState.isSessionActive());
        assertAutocompleteState(AutocompleteState.DISABLED);
    }

    @Test
    public void testEscPress_transitionsStates() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);

        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
        mSessionState.getAutocompleteInput().setDisplayState(DisplayState.SUGGESTIONS);
        activateSessionState(mWebContents);
        mMediator.beginInput(mSessionState.getAutocompleteInput());
        assertTrue(mSessionState.isSessionActive());

        mSessionState.getAutocompleteInput().setUserText("query");
        mSessionState.getAutocompleteInput().setInitialUserText("example.com");

        assertTrue(mMediator.handleEscPress());
        assertAutocompleteState(AutocompleteState.STANDBY);
        assertEquals(DisplayState.DRAFTING, mSessionState.getAutocompleteInput().getDisplayState());
        assertEquals("query", mSessionState.getAutocompleteInput().getUserText());

        clearInvocations(mUrlCoordinator);
        assertTrue(mMediator.handleEscPress());
        assertAutocompleteState(AutocompleteState.STANDBY);
        assertEquals(DisplayState.DRAFTING, mSessionState.getAutocompleteInput().getDisplayState());
        assertEquals("example.com", mSessionState.getAutocompleteInput().getUserText());
        verify(mUrlCoordinator)
                .setUrlBarData(any(), eq(ScrollType.NO_SCROLL), eq(TextSelection.SELECT_ALL));

        assertTrue(mMediator.handleEscPress());
        assertFalse(mSessionState.isSessionActive());
        assertAutocompleteState(AutocompleteState.DISABLED);
        assertEquals(DisplayState.WEBSITE, mSessionState.getAutocompleteInput().getDisplayState());
    }

    @Test
    public void testEscPress_transitionsStates_withRealTextChange() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        doAnswer(
                        invocation -> {
                            UrlBarData data = invocation.getArgument(0);
                            mMediator.onUrlTextChanged(data.displayText.toString());
                            return true;
                        })
                .when(mUrlCoordinator)
                .setUrlBarData(any(), anyInt(), any());

        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
        mSessionState.getAutocompleteInput().setDisplayState(DisplayState.SUGGESTIONS);
        activateSessionState(mWebContents);
        mMediator.beginInput(mSessionState.getAutocompleteInput());
        assertTrue(mSessionState.isSessionActive());

        mSessionState.getAutocompleteInput().setUserText("query");
        mSessionState
                .getAutocompleteInput()
                .setInitialInput("example.com", JUnitTestGURLs.EXAMPLE_URL);
        mSessionState.getAutocompleteInput().setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);

        assertTrue(mMediator.handleEscPress());
        assertAutocompleteState(AutocompleteState.STANDBY);
        assertEquals(DisplayState.DRAFTING, mSessionState.getAutocompleteInput().getDisplayState());
        assertEquals("query", mSessionState.getAutocompleteInput().getUserText());
        assertTrue(mMediator.handleEscPress());
        assertAutocompleteState(AutocompleteState.STANDBY);
        assertEquals(DisplayState.DRAFTING, mSessionState.getAutocompleteInput().getDisplayState());
        assertEquals("example.com", mSessionState.getAutocompleteInput().getUserText());
        assertEquals(
                JUnitTestGURLs.EXAMPLE_URL,
                mSessionState.getAutocompleteInput().getPreviewMatchUrl());
        assertTrue(mMediator.handleEscPress());
        assertFalse(mSessionState.isSessionActive());
        assertAutocompleteState(AutocompleteState.DISABLED);
        assertEquals(DisplayState.WEBSITE, mSessionState.getAutocompleteInput().getDisplayState());
    }

    @Test
    public void testTabSwitch_withPreviewText_commitsPreviewText() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
        activateSessionState(mWebContents);
        mMediator.beginInput(mSessionState.getAutocompleteInput());
        assertTrue(mSessionState.isSessionActive());

        mSessionState.getAutocompleteInput().setUserText("www.");
        mSessionState.getAutocompleteInput().setInitialUserText("example.com");
        mSessionState.getAutocompleteInput().setPreviewText("www.example.com");

        mMediator.onTabChanged(null);

        assertAutocompleteState(AutocompleteState.STANDBY);
        assertEquals("www.example.com", mSessionState.getAutocompleteInput().getUserText());
        assertFalse(mSessionState.getAutocompleteInput().hasPreviewText());
        assertEquals(new TextSelection(4, 15), mSessionState.getAutocompleteInput().getSelection());
    }

    @Test
    public void testTabSwitch_maintainsPreviewMatchUrl() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        AutocompleteInput input = new AutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.beginInput(input);

        mSessionState.getAutocompleteInput().setPreviewMatchUrl(JUnitTestGURLs.RED_1);

        mMediator.suspendInput();

        // Switch to a different tab with its own session state.
        FuseboxSessionState nextTabSessionState = new FuseboxSessionState();
        nextTabSessionState.getAutocompleteInput().setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        doReturn(nextTabSessionState).when(mLocationBarDataProvider).getFuseboxSessionState();
        mMediator.onTabChanged(null);

        assertEquals(
                JUnitTestGURLs.BLUE_1,
                nextTabSessionState.getAutocompleteInput().getPreviewMatchUrl());

        // Switch back to the original tab.
        mMediator.suspendInput();
        doReturn(mSessionState).when(mLocationBarDataProvider).getFuseboxSessionState();
        mMediator.onTabChanged(null);

        assertEquals(
                JUnitTestGURLs.RED_1, mSessionState.getAutocompleteInput().getPreviewMatchUrl());
    }

    @Test
    public void testEscPress_withPreviewText_upgradesToUserTextAndGoesToStandby() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
        activateSessionState(mWebContents);
        mMediator.beginInput(mSessionState.getAutocompleteInput());
        assertTrue(mSessionState.isSessionActive());

        mSessionState.getAutocompleteInput().setUserText("goo");
        mSessionState.getAutocompleteInput().setInitialUserText("example.com");
        doReturn(true).when(mUrlCoordinator).shouldAutocomplete();
        doReturn("gle.com").when(mAutocompleteMatch).getInlineAutocompletion();
        mSessionState.getAutocompleteInput().setPreviewText("google.com");
        mMediator.onSuggestionsChanged(mAutocompleteMatch, /* hasSuggestions= */ true);

        clearInvocations(mUrlCoordinator);
        assertEquals("google.com", mSessionState.getAutocompleteInput().getPreviewText());
        assertTrue(mSessionState.getAutocompleteInput().hasPreviewText());
        assertTrue(mMediator.handleEscPress());
        assertAutocompleteState(AutocompleteState.STANDBY);
        assertEquals("google.com", mSessionState.getAutocompleteInput().getUserText());
        assertEquals(new TextSelection(3, 10), mSessionState.getAutocompleteInput().getSelection());
        assertFalse(mSessionState.getAutocompleteInput().hasPreviewText());
        verify(mUrlCoordinator)
                .setUrlBarData(
                        any(),
                        eq(ScrollType.NO_SCROLL),
                        eq(mSessionState.getAutocompleteInput().getSelection()));
    }

    @Test
    public void testTypeCharacter_replacingOriginalUrl_doesNotAutoCommit() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
        activateSessionState(mWebContents);
        mSessionState.getAutocompleteInput().setUserText("google.com");
        mSessionState.getAutocompleteInput().setSelection(TextSelection.SELECT_ALL);
        mMediator.beginInput(mSessionState.getAutocompleteInput());
        assertTrue(mSessionState.isSessionActive());

        mMediator.onUrlTextChanged("w");

        assertEquals("w", mSessionState.getAutocompleteInput().getUserText());

        doReturn(true).when(mUrlCoordinator).shouldAutocomplete();
        doReturn("ikipedia.org").when(mAutocompleteMatch).getInlineAutocompletion();
        mSessionState.getAutocompleteInput().setPreviewText("wikipedia.org");
        mMediator.onSuggestionsChanged(mAutocompleteMatch, /* hasSuggestions= */ true);

        assertEquals("w", mSessionState.getAutocompleteInput().getUserText());
        assertEquals("wikipedia.org", mSessionState.getAutocompleteInput().getPreviewText());
        assertTrue(mSessionState.getAutocompleteInput().hasPreviewText());
    }

    @Test
    public void testOnSuggestionsChanged_withSiteSearchData_preservesSiteSearchLabel() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        mSessionState.getAutocompleteInput().setAutocompleteState(AutocompleteState.ENABLED);
        activateSessionState(mWebContents);
        mSessionState.getAutocompleteInput().setUserText("t");
        mSessionState
                .getAutocompleteInput()
                .setSiteSearchData(new SiteSearchData("bing.com", "Search Microsoft Bing"));
        mMediator.beginInput(mSessionState.getAutocompleteInput());
        doReturn(true).when(mUrlCoordinator).shouldAutocomplete();
        doReturn("est").when(mAutocompleteMatch).getInlineAutocompletion();
        mMediator.onSuggestionsChanged(mAutocompleteMatch, /* hasSuggestions= */ true);

        verify(mUrlCoordinator).setAutocompleteText("t", "est", null, "Search Microsoft Bing");
    }

    @Test
    public void testUrlBarAccessibilityOrder() {
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.beginInput(input);
        mMediator.updateActivationChip();
        verify(mUrlBar, atLeastOnce())
                .setAccessibilityTraversalBefore(R.id.fusebox_activation_chip);

        input.setRequestType(AutocompleteRequestType.AI_MODE);
        doReturn(View.VISIBLE).when(mDeleteButton).getVisibility();
        mMediator.updateButtonVisibility();
        verify(mUrlBar, atLeastOnce()).setAccessibilityTraversalBefore(R.id.delete_button);

        doReturn(View.GONE).when(mDeleteButton).getVisibility();
        mMediator.updateButtonVisibility();
        verify(mUrlBar, atLeastOnce())
                .setAccessibilityTraversalBefore(R.id.omnibox_suggestions_dropdown);
    }

    @Test
    public void testOnWindowFocusChanged_updatesFocusRing() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);
        activateSessionState(mWebContents);

        clearInvocations(mLocationBarLayout);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.STANDBY);
        mMediator.beginInput(input);

        // By default, window is focused (mocked in setUp) and we are in STANDBY.
        // So focus ring should be shown.
        verify(mLocationBarLayout, atLeastOnce()).setShowFocusRing(true);
        verify(mLocationBarLayout, never()).setShowFocusRing(false);
        clearInvocations(mLocationBarLayout);

        // Lose window focus -> focus ring should be hidden.
        mWindowHasFocusSupplier.set(false);
        verify(mLocationBarLayout, atLeastOnce()).setShowFocusRing(false);
        verify(mLocationBarLayout, never()).setShowFocusRing(true);
        clearInvocations(mLocationBarLayout);

        // Regain window focus -> focus ring should be shown again.
        mWindowHasFocusSupplier.set(true);
        verify(mLocationBarLayout, atLeastOnce()).setShowFocusRing(true);
        verify(mLocationBarLayout, never()).setShowFocusRing(false);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testOnWindowFocusChanged_attachedSession_doesNotBeginInputAgain() {
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        doReturn(GURL.emptyGURL()).when(mLocationBarDataProvider).getCurrentGurl();

        // Gaining window focus without a session places the cursor and starts a session.
        mWindowHasFocusSupplier.set(false);
        mWindowHasFocusSupplier.set(true);
        assertTrue(mSessionState.isSessionActive());
        clearInvocations(mFuseboxCoordinator);

        // Regaining window focus (e.g. after a popup closes) must not begin input again.
        mWindowHasFocusSupplier.set(false);
        mWindowHasFocusSupplier.set(true);
        verify(mFuseboxCoordinator, never()).beginInput(any());
    }

    @Test
    public void testBeginInput_ReentrancyGuard() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        stubSynchronousFocusOnRequest();

        // Clear invocations to start fresh.
        clearInvocations(mUrlCoordinator);

        AutocompleteInput input = new AutocompleteInput();
        mMediator.beginInput(input);

        // Verify beginInput is called only once.
        verify(mUrlCoordinator).beginInput(any());
    }

    @Test
    public void testOnScrimClicked_draftingTextMatches_clearsSession() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        setupSession(DisplayState.DRAFTING, /* textDiffers= */ false);

        mMediator.onScrimClicked();

        assertFalse(mSessionState.isSessionActive());
        assertAutocompleteState(AutocompleteState.DISABLED);
        assertFalse(mMediator.isUrlBarFocused());
    }

    @Test
    public void testOnScrimClicked_draftingTextDiffers_enterDraftingNoFocus() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        setupSession(DisplayState.DRAFTING, /* textDiffers= */ true);

        mMediator.onScrimClicked();

        assertDraftingNoFocusProperties();
    }

    @Test
    public void testOnScrimClicked_suggestionsTextDiffers_enterDraftingNoFocus() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        setupSession(DisplayState.SUGGESTIONS, /* textDiffers= */ true);

        mMediator.onScrimClicked();

        assertDraftingNoFocusProperties();
    }

    @Test
    public void testOnScrimClicked_tablet_suggestionsTextDiffers_enterDraftingNoFocus() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        setupSession(mTabletMediator, DisplayState.SUGGESTIONS, /* textDiffers= */ true);

        mTabletMediator.onScrimClicked();

        assertDraftingNoFocusProperties(mTabletMediator);
    }

    @Test
    public void testOnScrimClicked_tablet_textMatches_endsInput() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        setupSession(mTabletMediator, DisplayState.SUGGESTIONS, /* textDiffers= */ false);

        mTabletMediator.onScrimClicked();

        assertFalse(mSessionState.isSessionActive());
        assertAutocompleteState(AutocompleteState.DISABLED);
        assertFalse(mTabletMediator.isUrlBarFocused());
    }

    @Test
    public void testEnterDraftingNoFocus_withPreviewText_commitsPreviewText() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        beginInput(
                new AutocompleteInput()
                        .setDisplayState(DisplayState.DRAFTING)
                        .setUserText("goo")
                        .setInitialUserText(TEST_INITIAL_USER_TEXT)
                        .setPreviewText("google.com"));

        mMediator.onScrimClicked();

        assertDraftingNoFocusProperties();
        assertUserText("google.com");
    }

    @Test
    public void testBeginInput_fromDraftingNoFocus_restartsSession() {
        setupSession(DisplayState.DRAFTING_NO_FOCUS, /* textDiffers= */ true);

        mMediator.beginInput(new AutocompleteInput(OmniboxFocusReason.FAKE_BOX_TAP));

        assertDisplayState(DisplayState.DRAFTING);
        assertUserText("");
    }

    @Test
    public void testOnScrimClicked_phone_endsInput() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        setupSession(DisplayState.SUGGESTIONS, /* textDiffers= */ true);

        mMediator.onScrimClicked();

        assertFalse(mSessionState.isSessionActive());
        assertAutocompleteState(AutocompleteState.DISABLED);
        assertFalse(mMediator.isUrlBarFocused());
    }

    @Test
    public void testOnUrlFocusChange_losingFocus_draftingTextDiffers_enterDraftingNoFocus() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        setupSession(DisplayState.DRAFTING, /* textDiffers= */ true);

        mMediator.onUrlFocusChange(/* hasFocus= */ false);

        assertDraftingNoFocusProperties();
        verify(mUrlCoordinator)
                .setUrlBarData(
                        any(), eq(ScrollType.SCROLL_TO_BEGINNING), eq(TextSelection.SELECT_END));
    }

    @Test
    public void testOnUrlFocusChange_losingFocus_phone_draftingTextDiffers_endsSession() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        setupSession(DisplayState.DRAFTING, /* textDiffers= */ true);

        mMediator.onUrlFocusChange(/* hasFocus= */ false);

        assertFalse(mSessionState.isSessionActive());
        assertFalse(mMediator.isUrlBarFocused());
    }

    @Test
    public void testOnUrlFocusChange_losingFocus_draftingTextMatches_endsSession() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        setupSession(DisplayState.DRAFTING, /* textDiffers= */ false);

        mMediator.onUrlFocusChange(/* hasFocus= */ false);

        assertFalse(mSessionState.isSessionActive());
        assertFalse(mMediator.isUrlBarFocused());
    }

    @Test
    public void testOnUrlFocusChange_losingFocus_withSiteSearchData_enterDraftingNoFocus() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        SiteSearchData siteSearchData = new SiteSearchData("youtube.com", "YouTube");
        beginInput(
                new AutocompleteInput()
                        .setDisplayState(DisplayState.DRAFTING)
                        .setUserText("")
                        .setInitialUserText("")
                        .setSiteSearchData(siteSearchData));

        mMediator.onUrlFocusChange(/* hasFocus= */ false);

        assertDraftingNoFocusProperties();
        assertEquals(siteSearchData, mSessionState.getAutocompleteInput().getSiteSearchData());
    }

    @Test
    public void testBeginInput_fromDraftingNoFocus_withCopiedSiteSearchInput_focusesAndPreserves() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        SiteSearchData siteSearchData = new SiteSearchData("youtube.com", "YouTube");
        beginInput(
                new AutocompleteInput()
                        .setDisplayState(DisplayState.DRAFTING_NO_FOCUS)
                        .setUserText("")
                        .setSiteSearchData(siteSearchData));
        clearInvocations(mUrlCoordinator);

        AutocompleteInput restored =
                new AutocompleteInput(OmniboxFocusReason.ACTIVITY_RECREATION_RESTORATION);
        restored.copyFrom(mSessionState.getAutocompleteInput());
        restored.setFocusReason(OmniboxFocusReason.ACTIVITY_RECREATION_RESTORATION);
        restored.setDisplayState(DisplayState.DRAFTING);
        mMediator.beginInput(restored);

        assertTrue(mSessionState.isSessionActive());
        assertDisplayState(DisplayState.DRAFTING);
        assertEquals(siteSearchData, mSessionState.getAutocompleteInput().getSiteSearchData());
        verify(mUrlCoordinator).requestFocus();
    }

    @Test
    public void testOnUrlFocusChange_gainingFocus_fromDraftingNoFocus_resumeSession() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        beginInput(
                new AutocompleteInput()
                        .setDisplayState(DisplayState.DRAFTING_NO_FOCUS)
                        .setUserText(TEST_USER_TEXT)
                        .setPageUrl(JUnitTestGURLs.BLUE_1));

        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        assertTrue(mSessionState.isSessionActive());
        assertUserText(TEST_USER_TEXT);
        assertTrue(mMediator.isUrlBarFocused());
    }

    @Test
    public void testOnUrlFocusChange_gainingFocus_fromDraftingNoFocus_selectAllText() {
        beginInput(new AutocompleteInput().setDisplayState(DisplayState.DRAFTING_NO_FOCUS));

        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        assertEquals(TextSelection.SELECT_ALL, mSessionState.getAutocompleteInput().getSelection());
        verify(mUrlCoordinator)
                .setUrlBarData(any(), eq(ScrollType.NO_SCROLL), eq(TextSelection.SELECT_ALL));
    }

    @Test
    public void testOnUrlFocusChange_gainingFocus_fromDraftingNoFocus_pushesTextInDrafting() {
        beginInput(new AutocompleteInput().setDisplayState(DisplayState.DRAFTING_NO_FOCUS));
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        List<Integer> displayStates = new ArrayList<>();
        doAnswer(
                        invocation -> {
                            displayStates.add(input.getDisplayState());
                            return true;
                        })
                .when(mUrlCoordinator)
                .setUrlBarData(any(), anyInt(), any());

        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        assertEquals(List.of(DisplayState.DRAFTING), displayStates);
    }

    @Test
    public void testFocusAndSelectAllText_fromDraftingNoFocus_refocusesWithoutRestarting() {
        setupSession(DisplayState.DRAFTING_NO_FOCUS);
        stubSynchronousFocusOnRequest();

        mMediator.focusAndSelectAllText(OmniboxFocusReason.MENU_OR_KEYBOARD_ACTION);

        assertDisplayState(DisplayState.DRAFTING);
        assertSelection(TextSelection.SELECT_ALL);
    }

    @Test
    public void testFocusAndSelectAllText_fromDrafting_reselectsText() {
        setupSession(DisplayState.DRAFTING);

        mMediator.focusAndSelectAllText(OmniboxFocusReason.MENU_OR_KEYBOARD_ACTION);

        assertDisplayState(DisplayState.DRAFTING);
        assertSelection(TextSelection.SELECT_ALL);
    }

    @Test
    public void testFocusAndSelectAllText_fromSuggestions_reselectsText() {
        setupSession(DisplayState.SUGGESTIONS);

        mMediator.focusAndSelectAllText(OmniboxFocusReason.MENU_OR_KEYBOARD_ACTION);

        assertDisplayState(DisplayState.SUGGESTIONS);
        assertSelection(TextSelection.SELECT_ALL);
    }

    @Test
    public void testFocusAndSelectAllText_withoutSession_beginsInput() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.focusAndSelectAllText(OmniboxFocusReason.MENU_OR_KEYBOARD_ACTION);

        // DRAFTING rather than SUGGESTIONS: the session is still awaiting suggestions.
        assertDisplayState(DisplayState.DRAFTING);
    }

    @Test
    public void testOnTabChanged_restoresDraftingNoFocusTabState() {
        AutocompleteInput input =
                new AutocompleteInput().setDisplayState(DisplayState.DRAFTING_NO_FOCUS);
        beginInput(input);

        FuseboxSessionState newTabState = new FuseboxSessionState();
        doReturn(newTabState).when(mLocationBarDataProvider).getFuseboxSessionState();
        mMediator.onTabChanged(null);

        doReturn(mSessionState).when(mLocationBarDataProvider).getFuseboxSessionState();
        mMediator.onTabChanged(null);

        assertDraftingNoFocusProperties();
    }

    @Test
    public void testOnUrlChanged_activeSession_refreshesPageMetadata() {
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        beginInput(input);
        assertEquals(JUnitTestGURLs.BLUE_1, input.getPageUrl());

        doReturn(JUnitTestGURLs.URL_2).when(mLocationBarDataProvider).getCurrentGurl();
        doReturn("Two").when(mLocationBarDataProvider).getTitle();
        doReturn(PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT)
                .when(mLocationBarDataProvider)
                .getPageClassification(anyBoolean());
        mMediator.onUrlChanged(/* isTabChanging= */ false);

        assertTrue(mSessionState.isSessionActive());
        assertEquals(JUnitTestGURLs.URL_2, input.getPageUrl());
        assertEquals("Two", input.getPageTitle());
        assertEquals(
                PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT,
                input.getPageClassification());
    }

    @Test
    public void testOnUrlChanged_afterLoadUrlFromInput_retainsPageMetadataUntilInputEnds() {
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        beginInput(input);
        mMediator.loadUrl(new OmniboxLoadUrlParams.Builder(TEST_URL, PageTransition.TYPED).build());

        // The navigation is reported before the task that ends the input session has run.
        doReturn(JUnitTestGURLs.URL_2).when(mLocationBarDataProvider).getCurrentGurl();
        mMediator.onUrlChanged(/* isTabChanging= */ false);

        assertTrue(mSessionState.isSessionActive());
        assertEquals(JUnitTestGURLs.BLUE_1, input.getPageUrl());
    }

    @Test
    public void testOnUrlChanged_loadUrlFromInputNotStarted_refreshesPageMetadata() {
        doReturn(false).when(mNavigator).loadUrl(any());
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        beginInput(input);
        mMediator.loadUrl(new OmniboxLoadUrlParams.Builder(TEST_URL, PageTransition.TYPED).build());

        doReturn(JUnitTestGURLs.URL_2).when(mLocationBarDataProvider).getCurrentGurl();
        mMediator.onUrlChanged(/* isTabChanging= */ false);

        assertEquals(JUnitTestGURLs.URL_2, input.getPageUrl());
    }

    @Test
    public void testOnUrlChanged_newSessionAfterLoadUrlFromInput_refreshesPageMetadata() {
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        beginInput(input);
        mMediator.loadUrl(new OmniboxLoadUrlParams.Builder(TEST_URL, PageTransition.TYPED).build());

        // The session is ended, and another one started, before the task posted by loadUrl() runs.
        mMediator.endInput();
        mMediator.beginInput(input);

        doReturn(JUnitTestGURLs.URL_2).when(mLocationBarDataProvider).getCurrentGurl();
        mMediator.onUrlChanged(/* isTabChanging= */ false);

        assertEquals(JUnitTestGURLs.URL_2, input.getPageUrl());
    }

    @Test
    public void testOnUrlChanged_endsDraftingNoFocusSession() {
        AutocompleteInput input =
                new AutocompleteInput()
                        .setDisplayState(DisplayState.DRAFTING_NO_FOCUS)
                        .setPageUrl(JUnitTestGURLs.BLUE_1);
        beginInput(input);

        UrlBarData newUrlData = UrlBarData.forUrl(JUnitTestGURLs.RED_1);
        doReturn(newUrlData).when(mLocationBarDataProvider).getUrlBarData();
        clearInvocations(mUrlCoordinator);

        mMediator.onUrlChanged(/* isTabChanging= */ false);

        assertFalse(mSessionState.isSessionActive());
        verify(mUrlCoordinator, atLeastOnce())
                .setUrlBarData(
                        eq(newUrlData), eq(ScrollType.SCROLL_TO_TLD), eq(TextSelection.SELECT_ALL));
    }

    @Test
    public void testOnUrlChanged_desktop_standbySession_doesNotEndInput() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input =
                new AutocompleteInput()
                        .setDisplayState(DisplayState.DRAFTING)
                        .setAutocompleteState(AutocompleteState.STANDBY)
                        .setPageUrl(JUnitTestGURLs.BLUE_1);
        beginInput(input);

        UrlBarData newUrlData = UrlBarData.forUrl(JUnitTestGURLs.RED_1);
        doReturn(newUrlData).when(mLocationBarDataProvider).getUrlBarData();
        clearInvocations(mUrlCoordinator);

        mMediator.onUrlChanged(/* isTabChanging= */ false);

        assertTrue(mSessionState.isSessionActive());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testMaybeShowOrClearCursorInLocationBar_aboutBlank_doesNotFocus() {
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        doReturn(JUnitTestGURLs.ABOUT_BLANK).when(mLocationBarDataProvider).getCurrentGurl();

        mTabletMediator.maybeShowOrClearCursorInLocationBar();

        assertFalse(mSessionState.isSessionActive());
        verify(mUrlCoordinator, never()).requestFocus();
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testMaybeShowOrClearCursorInLocationBar_ntp_focusesInStandby() {
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        doReturn(GURL.emptyGURL()).when(mLocationBarDataProvider).getCurrentGurl();

        mTabletMediator.maybeShowOrClearCursorInLocationBar();

        assertTrue(mSessionState.isSessionActive());
        assertAutocompleteState(AutocompleteState.STANDBY);
        verify(mUrlCoordinator).requestFocus();
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testMaybeShowOrClearCursorInLocationBar_clearsUnfocusedStandbySessionOnNavigation() {
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        doReturn(GURL.emptyGURL()).when(mLocationBarDataProvider).getCurrentGurl();

        mTabletMediator.maybeShowOrClearCursorInLocationBar();
        assertTrue(mTabletMediator.isUrlBarFocusedWithoutAnimation());

        doReturn(JUnitTestGURLs.ABOUT_BLANK).when(mLocationBarDataProvider).getCurrentGurl();
        mTabletMediator.maybeShowOrClearCursorInLocationBar();

        assertFalse(mTabletMediator.isUrlBarFocusedWithoutAnimation());
        assertFalse(mSessionState.isSessionActive());
    }

    @Test
    public void testOnUrlChanged_tabChanging_preservesDraftingNoFocusSession() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        beginInput(
                new AutocompleteInput()
                        .setDisplayState(DisplayState.DRAFTING_NO_FOCUS)
                        .setAutocompleteState(AutocompleteState.STANDBY)
                        .setPageUrl(JUnitTestGURLs.BLUE_1));

        mMediator.onUrlChanged(/* isTabChanging= */ true);

        assertDraftingNoFocusProperties();
    }

    @Test
    public void testUpdateActivationChip_visibility() {
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);

        // Initial zero-prefix focus on a webpage.
        input.setInitialUserText("page.com");
        input.setUserText("page.com");
        input.setPreviewMatchUrl(new GURL("https://page.com"));
        clearInvocations(mLocationBarLayout);
        mMediator.beginInput(input);
        verify(mLocationBarLayout, never()).setAiModeButtonState(AiModeButtonState.HIDDEN);
        clearInvocations(mLocationBarLayout);

        input.setSiteSearchData(new SiteSearchData("test", "Test"));
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.HIDDEN);

        input.setSiteSearchData(null);
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.VISIBLE_INACTIVE);

        // When user types a new URL, it hides the chip.
        input.setUserText("https://example.com");
        input.setPreviewMatchUrl(new GURL("https://example.com"));
        verify(mLocationBarLayout, times(2)).setAiModeButtonState(AiModeButtonState.HIDDEN);

        input.setPreviewMatchUrl(null);
        verify(mLocationBarLayout, times(3))
                .setAiModeButtonState(AiModeButtonState.VISIBLE_INACTIVE);

        clearInvocations(mLocationBarLayout);
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        verify(mLocationBarLayout, atLeastOnce()).setAiModeButtonState(AiModeButtonState.HIDDEN);

        mMediator.endInput();
    }

    @Test
    public void testUpdateActivationChip_windowFocusChanged() {
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setPreviewMatchUrl(null);
        clearInvocations(mLocationBarLayout);
        mMediator.beginInput(input);

        verify(mLocationBarLayout, never()).setAiModeButtonState(AiModeButtonState.HIDDEN);
        clearInvocations(mLocationBarLayout);

        mWindowHasFocusSupplier.set(false);
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.HIDDEN);

        mWindowHasFocusSupplier.set(true);
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.VISIBLE_INACTIVE);
    }

    @Test
    public void testUpdateActivationChip_prefChanged() {
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setPreviewMatchUrl(null);
        clearInvocations(mLocationBarLayout);
        mMediator.beginInput(input);

        verify(mLocationBarLayout, never()).setAiModeButtonState(AiModeButtonState.HIDDEN);
        clearInvocations(mLocationBarLayout);

        doReturn(123L).when(mProfile).getNativeBrowserContextPointer();
        doReturn(false).when(mPrefService).getBoolean(Pref.SHOW_AI_MODE_OMNIBOX_BUTTON);
        mMediator.updateActivationChip();

        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.HIDDEN);
    }

    @Test
    public void testUpdateActivationChip_draftingNoFocus() {
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);

        mMediator.beginInput(input);
        mMediator.updateActivationChip();

        verify(mLocationBarLayout, never())
                .setAiModeButtonState(AiModeButtonState.VISIBLE_INACTIVE);
    }

    @Test
    public void testUpdateActivationChip_pageClassificationEligibility() {
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setPreviewMatchUrl(null);
        mMediator.beginInput(input);
        clearInvocations(mLocationBarLayout);

        input.setPageClassification(PageClassification.INVALID_SPEC);
        mMediator.updateActivationChip();
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.HIDDEN);
        clearInvocations(mLocationBarLayout);

        input.setPageClassification(PageClassification.OTHER_ON_CCT);
        mMediator.updateActivationChip();
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.HIDDEN);
        clearInvocations(mLocationBarLayout);

        input.setPageClassification(PageClassification.HOME_PAGE);
        mMediator.updateActivationChip();
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.VISIBLE_INACTIVE);
    }

    @Test
    public void testOnUrlFocusChange_focusFromDraftingNoFocus_showsActivationChip() {
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        setupSession(DisplayState.DRAFTING_NO_FOCUS, /* textDiffers= */ true);
        clearInvocations(mLocationBarLayout);

        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        assertEquals(DisplayState.DRAFTING, mSessionState.getAutocompleteInput().getDisplayState());
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.VISIBLE_INACTIVE);
    }

    @Test
    public void testActivationChipClicked_transitionsStandbyToEnabled() {
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setAutocompleteState(AutocompleteState.STANDBY);
        input.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.beginInput(input);

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        assertEquals(AutocompleteState.ENABLED, input.getAutocompleteState());
        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
    }

    @Test
    public void testActivationChipClicked_otherText() {
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setInitialUserText("google.com");
        doReturn("suggestion text").when(mUrlCoordinator).getTextWithoutAutocomplete();
        mMediator.beginInput(input);
        clearInvocations(mAutocompleteCoordinator, mUrlCoordinator);

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
        verify(mAutocompleteCoordinator)
                .loadTypedOmniboxText(anyLong(), eq(NavigationTarget.CURRENT_TAB));
    }

    @Test
    public void testActivationChipClicked_emptyText() {
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setInitialUserText("google.com");
        doReturn("").when(mUrlCoordinator).getTextWithoutAutocomplete();
        mMediator.beginInput(input);
        clearInvocations(mAutocompleteCoordinator, mUrlCoordinator);

        var watcher =
                expectAimEntrypointActivatedHistograms(
                        /* userTextPresent= */ false, /* viaKeyboard= */ false, ".google");

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
        verify(mAutocompleteCoordinator, never()).loadTypedOmniboxText(anyLong(), anyInt());
        watcher.assertExpected();
    }

    @Test
    public void testActivationChipClicked_currentUrl() {
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.beginInput(input);
        input.setInitialUserText("google.com");
        doReturn("google.com").when(mUrlCoordinator).getTextWithoutAutocomplete();
        clearInvocations(mAutocompleteCoordinator, mUrlCoordinator);

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
        verify(mAutocompleteCoordinator, never()).loadTypedOmniboxText(anyLong(), anyInt());
        verify(mUrlCoordinator)
                .setUrlBarData(any(), eq(ScrollType.NO_SCROLL), eq(TextSelection.SELECT_END));
    }

    @Test
    public void testActivationChipClicked_aimEligible_notFuseboxEligible_loadsComposeplateUrl() {
        GURL composeplateUrl = new GURL("https://google.com/aim");
        doReturn(composeplateUrl).when(mTemplateUrlService).getComposeplateUrl();
        doReturn(false).when(mComposeboxBridgeJni).isFuseboxEligibleForProfile(any());
        doReturn(mTab).when(mLocationBarDataProvider).getTab();

        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setInitialUserText("");
        doReturn("").when(mUrlCoordinator).getTextWithoutAutocomplete();
        mMediator.beginInput(input);

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
        verify(mNavigator).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(composeplateUrl.getSpec(), mOmniboxLoadUrlParamsCaptor.getValue().url);
        assertEquals(
                PageTransition.FROM_ADDRESS_BAR,
                mOmniboxLoadUrlParamsCaptor.getValue().transitionType);
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_AI_MODE),
                mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
    }

    @Test
    public void testActivationChipClicked_withUserText_expandsNavigationUrl() {
        doReturn(false).when(mSearchEngineService).isDefaultSearchEngineGoogle();
        mAiModeButtonUiConfigSupplier.set(
                createTestAiModeButtonUiConfig(
                        "https://3p.com/ai?q={searchTerms}", new GURL("https://3p.com/ai")));
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);

        doReturn(new GURL("https://3p.com/ai?q=cat+pictures"))
                .when(mTemplateUrlService)
                .expandUrlTemplate(eq("https://3p.com/ai?q={searchTerms}"), eq("cat pictures"));

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setInitialUserText("page.com");
        input.setUserText("cat pictures");
        doReturn("cat pictures").when(mUrlCoordinator).getTextWithoutAutocomplete();
        mMediator.beginInput(input);

        var watcher =
                expectAimEntrypointActivatedHistograms(
                        /* userTextPresent= */ true, /* viaKeyboard= */ false, ".3p");

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
        verify(mNavigator).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals(
                "https://3p.com/ai?q=cat+pictures", mOmniboxLoadUrlParamsCaptor.getValue().url);
        assertEquals(
                PageTransition.FROM_ADDRESS_BAR,
                mOmniboxLoadUrlParamsCaptor.getValue().transitionType);
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_AI_MODE),
                mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
        verify(mAutocompleteCoordinator, never()).loadTypedOmniboxText(anyLong(), anyInt());
        watcher.assertExpected();
    }

    @Test
    public void testActivationChipClicked_unchangedUrlBarText_loadsNavigationUrlEmpty() {
        mAiModeButtonUiConfigSupplier.set(
                createTestAiModeButtonUiConfig(
                        "https://3p.com/ai?q={searchTerms}", new GURL("https://3p.com/ai")));
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.beginInput(input);

        input.setInitialUserText("page.com");
        input.setUserText("page.com");
        doReturn("page.com").when(mUrlCoordinator).getTextWithoutAutocomplete();

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
        verify(mNavigator).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals("https://3p.com/ai", mOmniboxLoadUrlParamsCaptor.getValue().url);
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_AI_MODE),
                mOmniboxLoadUrlParamsCaptor.getValue().navigationInitiator);
        verify(mTemplateUrlService, never()).expandUrlTemplate(any(), any());
    }

    @Test
    public void testActivationChipClicked_expandUrlTemplateReturnsNull_loadsNavigationUrlEmpty() {
        mAiModeButtonUiConfigSupplier.set(
                createTestAiModeButtonUiConfig(
                        "https://3p.com/ai?q={searchTerms}", new GURL("https://3p.com/ai")));
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);

        doReturn(null)
                .when(mTemplateUrlService)
                .expandUrlTemplate(eq("https://3p.com/ai?q={searchTerms}"), eq("cat pictures"));

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setInitialUserText("page.com");
        input.setUserText("cat pictures");
        mMediator.beginInput(input);

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
        verify(mNavigator).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals("https://3p.com/ai", mOmniboxLoadUrlParamsCaptor.getValue().url);
    }

    @Test
    public void testActivationChipClicked_emptyUserText_loadsNavigationUrlEmpty() {
        mAiModeButtonUiConfigSupplier.set(
                createTestAiModeButtonUiConfig(
                        "https://3p.com/ai?q={searchTerms}", new GURL("https://3p.com/ai")));
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setUserText("");
        mMediator.beginInput(input);

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
        verify(mNavigator).loadUrl(mOmniboxLoadUrlParamsCaptor.capture());
        assertEquals("https://3p.com/ai", mOmniboxLoadUrlParamsCaptor.getValue().url);
    }

    @Test
    public void testActivationChipClicked_configWithoutNavigationUrls_fallsThrough() {
        // Google's config declares no navigation URLs, so the click must reach the in-product
        // handling rather than navigating nowhere.
        setUpMediatorAndCoordinator();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setInitialUserText("google.com");
        input.setUserText("cat pictures");
        doReturn("suggestion text").when(mUrlCoordinator).getTextWithoutAutocomplete();
        mMediator.beginInput(input);

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        verify(mNavigator, never()).loadUrl(any());
        verify(mAutocompleteCoordinator)
                .loadTypedOmniboxText(anyLong(), eq(NavigationTarget.CURRENT_TAB));
    }

    @Test
    public void testActivationChipActivatedViaKeyboard_recordsHistograms() {
        setUpMediatorAndCoordinator();
        setUpTabToActivationChip(DisplayState.SUGGESTIONS, /* withInitialUserText= */ true);
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);

        // Tab from UrlBar to ActivationChip (which clears unchanged initial URL text).
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        doReturn("").when(mUrlCoordinator).getTextWithoutAutocomplete();

        var watcher =
                expectAimEntrypointActivatedHistograms(
                        /* userTextPresent= */ false, /* viaKeyboard= */ true, ".google");

        doReturn(KeyEvent.KEYCODE_ENTER).when(mKeyEvent).getKeyCode();
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_ENTER, mKeyEvent));

        watcher.assertExpected();
    }

    private static HistogramWatcher expectAimEntrypointActivatedHistograms(
            boolean userTextPresent, boolean viaKeyboard, String engineSuffix) {
        return HistogramWatcher.newBuilder()
                .expectBooleanRecord(
                        OmniboxMetrics.HISTOGRAM_AIM_ENTRYPOINT_ACTIVATED_USER_TEXT_PRESENT,
                        userTextPresent)
                .expectBooleanRecord(
                        OmniboxMetrics.HISTOGRAM_AIM_ENTRYPOINT_ACTIVATED_USER_TEXT_PRESENT
                                + engineSuffix,
                        userTextPresent)
                .expectBooleanRecord(
                        OmniboxMetrics.HISTOGRAM_AIM_ENTRYPOINT_ACTIVATED_VIA_KEYBOARD, viaKeyboard)
                .expectBooleanRecord(
                        OmniboxMetrics.HISTOGRAM_AIM_ENTRYPOINT_ACTIVATED_VIA_KEYBOARD
                                + engineSuffix,
                        viaKeyboard)
                .build();
    }

    @Test
    public void testActivationChip_aimEligible_notFuseboxEligible_visible() {
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        doReturn(false).when(mComposeboxBridgeJni).isFuseboxEligibleForProfile(any());

        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setInitialUserText("page.com");
        input.setUserText("page.com");
        clearInvocations(mLocationBarLayout);
        mMediator.beginInput(input);

        verify(mLocationBarLayout, never()).setAiModeButtonState(AiModeButtonState.HIDDEN);
    }

    /**
     * Builds a Google-shaped config: its entry point is fulfilled in product, so it has no URLs.
     */
    private static AiModeButtonUiConfig createTestAiModeButtonUiConfig() {
        return createTestAiModeButtonUiConfig(/* navigationUrl= */ "", GURL.emptyGURL());
    }

    /**
     * Builds a config declaring where engaging the AI Mode entry point navigates to. Only third
     * party engines supply these; see {@link AiModeButtonUiConfig}.
     */
    private static AiModeButtonUiConfig createTestAiModeButtonUiConfig(
            String navigationUrl, GURL navigationUrlEmpty) {
        return createTestAiModeButtonUiConfig(
                "Always show AI Mode", navigationUrl, navigationUrlEmpty);
    }

    private static AiModeButtonUiConfig createTestAiModeButtonUiConfig(
            String contextMenuLabel, String navigationUrl, GURL navigationUrlEmpty) {
        return new AiModeButtonUiConfig(
                "AI Mode",
                "Ask AI Mode",
                "AI Mode button",
                contextMenuLabel,
                "Ask AI Mode",
                GURL.emptyGURL(),
                navigationUrl,
                navigationUrlEmpty);
    }

    /**
     * Drives the mediator into the state where the activation chip is shown iff the AI Mode config
     * is non-null. Fusebox eligibility is switched off so that it cannot independently satisfy the
     * visibility check.
     */
    private void beginPopoverSearchInputWithoutFusebox() {
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        doReturn(false).when(mComposeboxBridgeJni).isFuseboxEligibleForProfile(any());
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setInitialUserText("page.com");
        input.setUserText("page.com");
        mMediator.beginInput(input);
    }

    @Test
    public void testActivationChip_configCleared_hidesChip() {
        beginPopoverSearchInputWithoutFusebox();
        clearInvocations(mLocationBarLayout, mActivationChip);

        mAiModeButtonUiConfigSupplier.set(null);

        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.HIDDEN);
        verify(mActivationChip).setText("");
        verify(mActivationChip).setContentDescription(null);
        verify(mActivationChip).setTooltipText(null);
    }

    @Test
    public void testActivationChip_configArrives_showsChip() {
        mAiModeButtonUiConfigSupplier.set(null);
        beginPopoverSearchInputWithoutFusebox();
        clearInvocations(mLocationBarLayout, mActivationChip);

        mAiModeButtonUiConfigSupplier.set(createTestAiModeButtonUiConfig());

        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.VISIBLE_INACTIVE);
        verify(mActivationChip).setText("AI Mode");
        verify(mActivationChip).setContentDescription("AI Mode button");
        verify(mActivationChip).setTooltipText("Ask AI Mode");
    }

    @Test
    public void testActivationChip_iconUpdatedFromSupplier_resourceIconTinted() {
        mMediator.onFinishNativeInitialization();
        clearInvocations(mLocationBarLayout);

        mAiModeButtonIconSupplier.set(
                new StatusIconResource(
                        R.drawable.ic_search_24dp, R.color.default_icon_color_tint_list));

        verify(mLocationBarLayout)
                .setAiModeButtonStartIcon(any(Drawable.class), /* tintWithTextColor= */ eq(true));
        verify(mLocationBarLayout).setAiModeButtonEndIcon(null);
    }

    @Test
    public void testActivationChip_iconUpdatedFromSupplier_bitmapIconNotTinted() {
        mMediator.onFinishNativeInitialization();
        clearInvocations(mLocationBarLayout);

        Bitmap bitmap = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
        mAiModeButtonIconSupplier.set(
                new StatusIconResource("https://3p.com/favicon.ico", bitmap, 0));

        verify(mLocationBarLayout)
                .setAiModeButtonStartIcon(any(Drawable.class), /* tintWithTextColor= */ eq(false));
        verify(mLocationBarLayout).setAiModeButtonEndIcon(null);
    }

    @Test
    public void testActivationChip_iconObserverRemovedOnDestroy() {
        mMediator.onFinishNativeInitialization();
        assertTrue(mAiModeButtonIconSupplier.hasObservers());

        mMediator.destroy();

        assertFalse(mAiModeButtonIconSupplier.hasObservers());
    }

    @Test
    @DisableFeatures({
        OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testAiModeButtonState_flagDisabled_hiddenInAiMode() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());

        input.setRequestType(AutocompleteRequestType.AI_MODE);
        assertEquals(AiModeButtonState.HIDDEN, mMediator.computeAiModeButtonState());

        input.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        assertEquals(AiModeButtonState.HIDDEN, mMediator.computeAiModeButtonState());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonState_notDesktop_hiddenInAiMode() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());

        input.setRequestType(AutocompleteRequestType.AI_MODE);
        assertEquals(AiModeButtonState.HIDDEN, mMediator.computeAiModeButtonState());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonState_derivedFromRequestTypeAndContent() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());

        // Typing in conventional search does not change the button.
        doReturn("query").when(mUrlCoordinator).getTextWithAutocomplete();
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());

        input.setRequestType(AutocompleteRequestType.AI_MODE);
        assertEquals(AiModeButtonState.VISIBLE_ACTIVE_SEND, mMediator.computeAiModeButtonState());

        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();
        assertEquals(AiModeButtonState.VISIBLE_ACTIVE, mMediator.computeAiModeButtonState());

        mHasAttachmentsSupplier.set(true);
        assertEquals(AiModeButtonState.VISIBLE_ACTIVE_SEND, mMediator.computeAiModeButtonState());

        // Tool modes behave like AI Mode; only content decides between ACTIVE and SEND.
        mHasAttachmentsSupplier.set(false);
        input.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        assertEquals(AiModeButtonState.VISIBLE_ACTIVE, mMediator.computeAiModeButtonState());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonState_updatedWhenAttachmentsChange() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        clearInvocations(mLocationBarLayout);

        mHasAttachmentsSupplier.set(true);
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.VISIBLE_ACTIVE_SEND);
        verify(mLocationBarLayout, atLeastOnce())
                .setAiModeButtonStartIcon(/* icon= */ null, /* tintWithTextColor= */ true);
        verify(mLocationBarLayout, atLeastOnce()).setAiModeButtonEndIcon(any(Drawable.class));

        clearInvocations(mLocationBarLayout);
        mHasAttachmentsSupplier.set(false);
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.VISIBLE_ACTIVE);
        verify(mLocationBarLayout, atLeastOnce())
                .setAiModeButtonStartIcon(any(Drawable.class), /* tintWithTextColor= */ eq(true));
        verify(mLocationBarLayout, atLeastOnce()).setAiModeButtonEndIcon(null);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonState_updatedWhenTextChanges() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        input.setPreviewMatchUrl(null);
        clearInvocations(mLocationBarLayout);

        doReturn("query").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlTextChanged("query");
        verify(mLocationBarLayout, atLeastOnce())
                .setAiModeButtonState(AiModeButtonState.VISIBLE_ACTIVE_SEND);
        verify(mLocationBarLayout, atLeastOnce())
                .setAiModeButtonStartIcon(/* icon= */ null, /* tintWithTextColor= */ true);
        verify(mLocationBarLayout, atLeastOnce()).setAiModeButtonEndIcon(any(Drawable.class));

        clearInvocations(mLocationBarLayout);
        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlTextChanged("");
        verify(mLocationBarLayout, atLeastOnce())
                .setAiModeButtonState(AiModeButtonState.VISIBLE_ACTIVE);
        verify(mLocationBarLayout, atLeastOnce())
                .setAiModeButtonStartIcon(any(Drawable.class), /* tintWithTextColor= */ eq(true));
        verify(mLocationBarLayout, atLeastOnce()).setAiModeButtonEndIcon(null);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonIcons_compactChange_reappliesIcons() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        mHasAttachmentsSupplier.set(true);
        doReturn(true).when(mLocationBarLayout).isTooNarrowForExpandedActivationChip();
        clearInvocations(mLocationBarLayout);

        mMediator.updateActivationChipCompact();

        verify(mLocationBarLayout).setActivationChipCompact(true);
        verify(mLocationBarLayout)
                .setAiModeButtonStartIcon(/* icon= */ null, /* tintWithTextColor= */ true);
        verify(mLocationBarLayout).setAiModeButtonEndIcon(any(Drawable.class));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonIcons_colorSchemeChange_reappliesIcons() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        doReturn(true).when(mLocationBarDataProvider).isIncognitoBranded();
        clearInvocations(mLocationBarLayout);

        mMediator.updateBrandedColorScheme();

        verify(mLocationBarLayout).updateVisualsForState();
        verify(mLocationBarLayout, atLeastOnce())
                .setAiModeButtonStartIcon(any(Drawable.class), /* tintWithTextColor= */ eq(true));
        verify(mLocationBarLayout, atLeastOnce()).setAiModeButtonEndIcon(null);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON + ":show_exit_icon/true")
    public void testAiModeButtonIcons_exitIconVariation() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        clearInvocations(mLocationBarLayout);

        // Expanded active AI Mode shows the trailing close icon.
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        verify(mLocationBarLayout, atLeastOnce())
                .setAiModeButtonStartIcon(/* icon= */ null, /* tintWithTextColor= */ false);
        verify(mLocationBarLayout, atLeastOnce()).setAiModeButtonEndIcon(any(Drawable.class));

        // Compact active AI Mode keeps the AI Mode icon instead of showing the close icon.
        clearInvocations(mLocationBarLayout);
        doReturn(true).when(mLocationBarLayout).isActivationChipCompact();
        mMediator.updateActivationChip();
        verify(mLocationBarLayout, atLeastOnce())
                .setAiModeButtonStartIcon(any(Drawable.class), /* tintWithTextColor= */ eq(true));
        verify(mLocationBarLayout, atLeastOnce()).setAiModeButtonEndIcon(null);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonLabels_describeClickAction() {
        mAiModeButtonUiConfigSupplier.set(createTestAiModeButtonUiConfig());
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        clearInvocations(mActivationChip);

        input.setRequestType(AutocompleteRequestType.AI_MODE);
        String exitLabel = mContext.getString(R.string.ntp_compose_exit_a11y_label);
        // Both the request type and the fulfillment mode change, each refreshing the labels.
        verify(mActivationChip, atLeastOnce()).setContentDescription(exitLabel);
        verify(mActivationChip, atLeastOnce()).setTooltipText(exitLabel);

        mHasAttachmentsSupplier.set(true);
        String sendLabel = mContext.getString(R.string.ntp_compose_send_a11y_label);
        verify(mActivationChip).setContentDescription(sendLabel);
        verify(mActivationChip).setTooltipText(sendLabel);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonClicked_active_switchesToSearch() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        input.setUserText("").setInitialUserText("initial text");

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        // Back to standby with the original text, like the delete button's final step.
        assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
        assertEquals("initial text", input.getUserText());
        assertEquals(AutocompleteState.STANDBY, input.getAutocompleteState());
        assertEquals(DisplayState.DRAFTING, input.getDisplayState());
        verify(mUrlCoordinator, never()).dispatchGoEvent();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonClicked_activeWithCustomTool_exitsToSearch() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        input.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        assertEquals(AiModeButtonState.VISIBLE_ACTIVE, mMediator.computeAiModeButtonState());

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        // Unlike the delete button, does not step back to AI Mode first.
        assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
    }

    @Test
    public void testEnterAiMode_entersExplicitAimModeBeforeRequestType() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        doAnswer(
                        _ -> {
                            assertEquals(AutocompleteRequestType.SEARCH, input.getRequestType());
                            return null;
                        })
                .when(mComposeboxBridge)
                .enterExplicitAimMode();

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        verify(mComposeboxBridge).enterExplicitAimMode();
        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testAiModeButtonState_srpRoutedTool_inactiveUntilAimFulfillment() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input =
                beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.IMAGE_GENERATION);
        input.setPreviewMatchUrl(null);
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());

        input.setUserText("query");
        mUrlTextWithAutocomplete = "query";
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE_SEND, mMediator.computeAiModeButtonState());

        setWillFulfillInAim(true);
        assertEquals(AiModeButtonState.VISIBLE_ACTIVE_SEND, mMediator.computeAiModeButtonState());

        input.setUserText("");
        mUrlTextWithAutocomplete = "";
        assertEquals(AiModeButtonState.VISIBLE_ACTIVE, mMediator.computeAiModeButtonState());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testAiModeButtonState_srpRoutedAiMode_unpressedWithAndWithoutAttachment() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.AI_MODE);
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());

        mHasAttachmentsSupplier.set(true);
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE_SEND, mMediator.computeAiModeButtonState());

        mHasAttachmentsSupplier.set(false);
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonState_statefulDisabled_srpRoutedInactiveUntilAimFulfillment() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input =
                beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.AI_MODE);
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());

        mHasAttachmentsSupplier.set(true);
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE_SEND, mMediator.computeAiModeButtonState());

        input.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE_SEND, mMediator.computeAiModeButtonState());

        setWillFulfillInAim(true);
        assertEquals(AiModeButtonState.HIDDEN, mMediator.computeAiModeButtonState());

        setWillFulfillInAim(false);
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE_SEND, mMediator.computeAiModeButtonState());

        mHasAttachmentsSupplier.set(false);
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonClicked_statefulDisabled_srpRoutedToolEntersAimAndHides() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input =
                beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.IMAGE_GENERATION);
        doAnswer(
                        _ -> {
                            setWillFulfillInAim(true);
                            return null;
                        })
                .when(mComposeboxBridge)
                .enterExplicitAimMode();
        clearInvocations(mLocationBarLayout);

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        verify(mComposeboxBridge).enterExplicitAimMode();
        assertEquals(AutocompleteRequestType.IMAGE_GENERATION, input.getRequestType());
        assertEquals(AiModeButtonState.HIDDEN, mMediator.computeAiModeButtonState());
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.HIDDEN);

        clearInvocations(mLocationBarLayout);
        setWillFulfillInAim(false);
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.VISIBLE_INACTIVE);
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testDeleteButtonVisibility_statefulDisabled_followsFulfillmentMode() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input =
                beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.AI_MODE);
        setUpReparentingToSuggestionsContainer();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        input.setDisplayState(DisplayState.SUGGESTIONS);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertTrue(mMediator.isParentedToSuggestionsContainer());
        verify(mLocationBarLayout, never()).setDeleteButtonVisibility(true);
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());

        clearInvocations(mLocationBarLayout);
        setWillFulfillInAim(true);
        verify(mLocationBarLayout).setDeleteButtonVisibility(true);
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.HIDDEN);

        clearInvocations(mLocationBarLayout);
        setWillFulfillInAim(false);
        verify(mLocationBarLayout).setDeleteButtonVisibility(false);
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.VISIBLE_INACTIVE);
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testAiModeButtonState_updatedWhenFulfillmentModeChanges() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input =
                beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.IMAGE_GENERATION);
        input.setPreviewMatchUrl(null);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        input.setUserText("query");
        mUrlTextWithAutocomplete = "query";
        clearInvocations(mLocationBarLayout);

        setWillFulfillInAim(true);
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.VISIBLE_ACTIVE_SEND);
        verify(mLocationBarLayout).setNavigateButtonVisibility(false);

        clearInvocations(mLocationBarLayout);
        setWillFulfillInAim(false);
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.VISIBLE_INACTIVE_SEND);
        verify(mLocationBarLayout).setNavigateButtonVisibility(false);
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButton_statefulDisabled_srpSendShowsArrowAndHidesNavigateButton() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.AI_MODE);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        clearInvocations(mLocationBarLayout);

        mHasAttachmentsSupplier.set(true);
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.VISIBLE_INACTIVE_SEND);
        verify(mLocationBarLayout, atLeastOnce())
                .setAiModeButtonStartIcon(/* icon= */ null, /* tintWithTextColor= */ true);
        verify(mLocationBarLayout, atLeastOnce()).setAiModeButtonEndIcon(any(Drawable.class));
        assertFalse(mNavigateButtonIsVisible);

        clearInvocations(mLocationBarLayout);
        setWillFulfillInAim(true);
        verify(mLocationBarLayout).setAiModeButtonState(AiModeButtonState.HIDDEN);
        assertTrue(mNavigateButtonIsVisible);
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButton_inactiveSend_windowFocusRegained_hidesNavigateButton() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.AI_MODE);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);

        // Attachments arrive while a picker window has focus.
        mWindowHasFocusSupplier.set(false);
        mHasAttachmentsSupplier.set(true);
        assertTrue(mNavigateButtonIsVisible);

        mWindowHasFocusSupplier.set(true);
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE_SEND, mMediator.computeAiModeButtonState());
        assertFalse(mNavigateButtonIsVisible);
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonLabels_inactiveSend_keepsEnterLabels() {
        mAiModeButtonUiConfigSupplier.set(createTestAiModeButtonUiConfig());
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.AI_MODE);
        clearInvocations(mActivationChip);

        mHasAttachmentsSupplier.set(true);
        verify(mActivationChip).setContentDescription("AI Mode button");
        verify(mActivationChip).setTooltipText("Ask AI Mode");
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonClicked_inactiveSend_imageOnly_entersAimAndSubmits() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input =
                beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.AI_MODE);
        mHasAttachmentsSupplier.set(true);
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE_SEND, mMediator.computeAiModeButtonState());
        stubEnterExplicitAimModeSwitchesToAim();
        doAnswer(
                        _ -> {
                            assertEquals(
                                    FulfillmentMode.AIM,
                                    (int) mSessionState.getFulfillmentModeSupplier().get());
                            return null;
                        })
                .when(mUrlCoordinator)
                .dispatchGoEvent();

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        verify(mUrlCoordinator).dispatchGoEvent();
        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testAiModeButtonClicked_inactiveSend_srpRoutedToolWithText_keepsToolAndSubmits() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input =
                beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.IMAGE_GENERATION);
        input.setPreviewMatchUrl(null);
        input.setUserText("a cat");
        mUrlTextWithAutocomplete = "a cat";
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE_SEND, mMediator.computeAiModeButtonState());
        stubEnterExplicitAimModeSwitchesToAim();
        doReturn(View.VISIBLE).when(mActivationChip).getVisibility();
        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();
        selectionController.selectNextItem();
        assertEquals(Integer.valueOf(1), selectionController.getPosition());
        doAnswer(
                        _ -> {
                            assertEquals(Integer.valueOf(0), selectionController.getPosition());
                            return null;
                        })
                .when(mUrlCoordinator)
                .dispatchGoEvent();

        mMediator.onActivationChipClicked(/* viaKeyboard= */ true);

        verify(mUrlCoordinator).dispatchGoEvent();
        assertEquals(AutocompleteRequestType.IMAGE_GENERATION, input.getRequestType());
        assertEquals(FulfillmentMode.AIM, (int) mSessionState.getFulfillmentModeSupplier().get());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonClicked_inactiveSend_conventionalSearchWithText_routesToAiMode() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input =
                beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.SEARCH);
        input.setPreviewMatchUrl(null);
        input.setUserText("a cat");
        mUrlTextWithAutocomplete = "a cat";
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE_SEND, mMediator.computeAiModeButtonState());
        stubEnterExplicitAimModeSwitchesToAim();

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        verify(mUrlCoordinator).dispatchGoEvent();
        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
        assertEquals(FulfillmentMode.AIM, (int) mSessionState.getFulfillmentModeSupplier().get());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonState_conventionalSearch_unchangedPageUrl_noSendArrow() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input =
                beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.SEARCH);
        // Focusing the omnibox on a web page keeps the page URL in the URL bar.
        input.setPreviewMatchUrl(null);
        input.setInitialUserText("example.com").setUserText("example.com");
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());

        input.setUserText("cats");
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE_SEND, mMediator.computeAiModeButtonState());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonState_thirdPartyEngineWithText_noSendArrow() {
        doReturn(false).when(mSearchEngineService).isDefaultSearchEngineGoogle();
        mAiModeButtonUiConfigSupplier.set(
                createTestAiModeButtonUiConfig(
                        "https://3p.com/ai?q={searchTerms}", new GURL("https://3p.com/ai")));
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input =
                beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.SEARCH);
        input.setPreviewMatchUrl(null);
        input.setUserText("cat pictures");

        // Third party engines keep the click that navigates to their own AI Mode destination.
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonState_revertChangesWithSiteSearch_reactivelyUpdatesToInactive() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input =
                beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.SEARCH);
        input.setPreviewMatchUrl(null);
        input.setInitialUserText("");
        input.setUserText("wiki");
        input.setSiteSearchData(new SiteSearchData("@bookmarks", "Search Bookmarks"));
        // Simulate stale view text that has not yet been updated before revertChanges() runs.
        mUrlTextWithAutocomplete = "wiki";
        assertEquals(AiModeButtonState.HIDDEN, mMediator.computeAiModeButtonState());

        clearInvocations(mLocationBarLayout);
        mMediator.revertChanges();

        assertNull(input.getSiteSearchData());
        assertEquals("", input.getUserText());
        assertEquals(AiModeButtonState.VISIBLE_INACTIVE, mMediator.computeAiModeButtonState());
        verify(mLocationBarLayout, atLeastOnce())
                .setAiModeButtonState(AiModeButtonState.VISIBLE_INACTIVE);
        verify(mLocationBarLayout, never())
                .setAiModeButtonState(AiModeButtonState.VISIBLE_INACTIVE_SEND);
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testAiModeButtonClicked_inactiveWithSrpRoutedTool_keepsTool() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input =
                beginSrpRoutedInputForAiModeButton(AutocompleteRequestType.IMAGE_GENERATION);

        mMediator.onActivationChipClicked(/* viaKeyboard= */ false);

        verify(mComposeboxBridge).enterExplicitAimMode();
        assertEquals(AutocompleteRequestType.IMAGE_GENERATION, input.getRequestType());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testAiModeButtonClicked_send_submits() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        mUrlTextWithAutocomplete = "query";
        doReturn(View.VISIBLE).when(mActivationChip).getVisibility();
        LocationBarSelectionController selectionController =
                mMediator.getSelectionControllerForTesting();
        selectionController.selectNextItem();
        assertEquals(Integer.valueOf(1), selectionController.getPosition());
        doAnswer(
                        _ -> {
                            assertEquals(Integer.valueOf(0), selectionController.getPosition());
                            return null;
                        })
                .when(mUrlCoordinator)
                .dispatchGoEvent();

        mMediator.onActivationChipClicked(/* viaKeyboard= */ true);

        verify(mUrlCoordinator).dispatchGoEvent();
        assertEquals(AutocompleteRequestType.AI_MODE, input.getRequestType());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testNavigateButton_hiddenWhileAiModeButtonSends() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        mFuseboxStateSupplier.set(FuseboxState.EXPANDED);
        doReturn("query").when(mUrlCoordinator).getTextWithAutocomplete();

        mMediator.updateButtonVisibility();

        assertFalse(mNavigateButtonIsVisible);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_STATEFUL_AI_MODE_BUTTON)
    public void testDeleteButtonVisibility_hiddenInAiModeWithStatefulButton() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        AutocompleteInput input = beginPopoverInputForAiModeButton();
        setUpReparentingToSuggestionsContainer();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);

        input.setRequestType(AutocompleteRequestType.AI_MODE);
        input.setDisplayState(DisplayState.SUGGESTIONS);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertTrue(mMediator.isParentedToSuggestionsContainer());
        verify(mLocationBarLayout, never()).setDeleteButtonVisibility(true);
    }

    @Test
    public void testActivationChipSelectionChanged_clearsUrl() {
        setUpMediatorAndCoordinator();
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setDisplayState(DisplayState.SUGGESTIONS);
        mMediator.beginInput(input);
        input.setInitialUserText("google.com");
        doReturn("google.com").when(mUrlCoordinator).getTextWithoutAutocomplete();
        clearInvocations(mUrlCoordinator);

        mMediator.onActivationChipSelectionChanged(true);

        verify(mUrlCoordinator)
                .setUrlBarData(any(), eq(ScrollType.NO_SCROLL), eq(TextSelection.SELECT_END));
    }

    @Test
    public void testActivationChipSelectionChanged_doesNotClearIfDifferent() {
        setUpMediatorAndCoordinator();
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setDisplayState(DisplayState.SUGGESTIONS);
        mMediator.beginInput(input);
        input.setInitialUserText("google.com");
        doReturn("different text").when(mUrlCoordinator).getTextWithoutAutocomplete();
        clearInvocations(mUrlCoordinator);

        mMediator.onActivationChipSelectionChanged(true);

        verify(mUrlCoordinator, never()).setUrlBarData(any(), anyInt(), any());
    }

    @Test
    public void testActivationChipSelectionChanged_doesNotClearIfEmpty() {
        setUpMediatorAndCoordinator();
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setDisplayState(DisplayState.SUGGESTIONS);
        mMediator.beginInput(input);
        input.setInitialUserText("google.com");
        clearInvocations(mUrlCoordinator);

        mMediator.onActivationChipSelectionChanged(true);

        verify(mUrlCoordinator, never()).setUrlBarData(any(), anyInt(), any());
    }

    @Test
    public void testActivationChipSelectionChanged_doesNotClearInDraftingState() {
        setUpMediatorAndCoordinator();
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.SEARCH);
        input.setDisplayState(DisplayState.DRAFTING);
        mMediator.beginInput(input);
        input.setInitialUserText("google.com");
        clearInvocations(mUrlCoordinator);

        mMediator.onActivationChipSelectionChanged(true);

        verify(mUrlCoordinator, never()).setUrlBarData(any(), anyInt(), any());
    }

    @Test
    public void testActivationChipSelectionChanged_doesNotClearInAiMode() {
        setUpMediatorAndCoordinator();
        AutocompleteInput input = mSessionState.getAutocompleteInput();
        input.setRequestType(AutocompleteRequestType.AI_MODE);
        input.setDisplayState(DisplayState.SUGGESTIONS);
        mMediator.beginInput(input);
        input.setInitialUserText("google.com");
        clearInvocations(mUrlCoordinator);

        mMediator.onActivationChipSelectionChanged(true);

        verify(mUrlCoordinator, never()).setUrlBarData(any(), anyInt(), any());
    }

    @Test
    public void testTouchUrlBar_urlBarSelected() {
        setUpTabToActivationChip(DisplayState.DRAFTING);
        assertTrue(mMediator.handleKeyNavigationEvent(KeyEvent.KEYCODE_TAB, mKeyEvent));
        verify(mUrlBar).setSelected(false);

        clearInvocations(mUrlBar);
        mMediator.onUrlBarTouchDown();
        verify(mUrlBar).setSelected(true);
    }

    @Test
    public void updateActivationChipCompact_narrowLocationBarTriggersCompact() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        when(mLocationBarLayout.isTooNarrowForExpandedActivationChip()).thenReturn(true);
        mMediator.updateActivationChipCompact();
        verify(mLocationBarLayout).setActivationChipCompact(true);
    }

    @Test
    public void updateActivationChipCompact_wideLocationBarDoesNotTriggerCompact() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(/* isDesktopPlatform= */ true);
        when(mLocationBarLayout.isTooNarrowForExpandedActivationChip()).thenReturn(false);
        when(mLocationBarLayout.isUrlBarTextOverflowing()).thenReturn(false);
        mMediator.updateActivationChipCompact();
        verify(mLocationBarLayout, never()).setActivationChipCompact(true);
    }

    @Test
    public void updateActivationChipCompact_textOverflowTriggersCompact() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        when(mLocationBarLayout.isUrlBarTextOverflowing()).thenReturn(true);
        mMediator.updateActivationChipCompact();
        verify(mLocationBarLayout).setActivationChipCompact(true);
    }

    @Test
    public void urlTextWrappingSupplier_triggersUpdateActivationChipCompact() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        when(mLocationBarLayout.isActivationChipCompact()).thenReturn(false);
        verify(mLocationBarLayout, never()).setActivationChipCompact(true);

        mUrlTextWrappingSupplier.set(true);
        verify(mLocationBarLayout).setActivationChipCompact(true);
    }

    @Test
    public void onLocationBarLayoutChange_triggersUpdateActivationChipCompact() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        verify(mLocationBarLayout)
                .addOnLayoutChangeListener(mOnLayoutChangeListenerCaptor.capture());

        when(mLocationBarLayout.isUrlBarTextOverflowing()).thenReturn(true);
        when(mLocationBarLayout.isActivationChipCompact()).thenReturn(false);

        mOnLayoutChangeListenerCaptor
                .getValue()
                .onLayoutChange(mLocationBarLayout, 0, 0, 400, 50, 0, 0, 300, 50);

        verify(mLocationBarLayout).setActivationChipCompact(true);
    }

    @Test
    public void testOnTabChanged_resetsActivationChipCompact() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        when(mLocationBarLayout.isActivationChipCompact()).thenReturn(false);

        mMediator.beginInput(mSessionState.getAutocompleteInput());
        mUrlTextWrappingSupplier.set(true);

        verify(mLocationBarLayout).setActivationChipCompact(true);
        when(mLocationBarLayout.isActivationChipCompact()).thenReturn(true);

        mSessionState.deactivate();
        mMediator.onTabChanged(null);

        verify(mLocationBarLayout).setActivationChipCompact(false);
    }

    @Test
    public void testHandleEscPress_suggestionsDisplayState_transitionsToDrafting() {
        mSessionState.getAutocompleteInput().setDisplayState(DisplayState.SUGGESTIONS);
        mSessionState.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);
        mMediator.beginInput(mSessionState.getAutocompleteInput());

        assertTrue(mMediator.handleEscPress());
        assertEquals(DisplayState.DRAFTING, mSessionState.getAutocompleteInput().getDisplayState());
        assertAutocompleteState(AutocompleteState.STANDBY);
    }

    @Test
    public void testSelectAllText() {
        mMediator.beginInput(mSessionState.getAutocompleteInput());
        clearInvocations(mUrlCoordinator);

        mSessionState.getAutocompleteInput().setPreviewText("preview");
        assertTrue(mSessionState.getAutocompleteInput().hasPreviewText());

        mMediator.selectAllText();

        assertFalse(mSessionState.getAutocompleteInput().hasPreviewText());
        assertEquals("preview", mSessionState.getAutocompleteInput().getUserText());
        assertEquals(TextSelection.SELECT_ALL, mSessionState.getAutocompleteInput().getSelection());
        verify(mUrlCoordinator).selectAllText();
    }

    @Test
    public void testBeginInput_searchQuery() {
        mMediator.onFinishNativeInitialization();
        mProfileSupplier.set(mProfile);

        mMediator.beginInput(
                new AutocompleteInput()
                        .setUserText(TEST_USER_TEXT)
                        .setFocusReason(OmniboxFocusReason.SEARCH_QUERY));
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mUrlCoordinator).requestFocus();
        assertUserText(TEST_USER_TEXT);
        assertEquals(
                OmniboxFocusReason.SEARCH_QUERY,
                mSessionState.getAutocompleteInput().getFocusReason());
    }

    @Test
    public void testFinishUrlFocusChange_afterDestroy_isNoOp() {
        mMediator.onFinishNativeInitialization();
        mMediator.destroy();
        clearInvocations(mUrlCoordinator);

        mMediator.setUrlFocusChangeInProgress(false);
        mMediator.finishUrlFocusChange(
                /* showExpandedState= */ true, /* shouldShowKeyboard= */ true);

        verify(mUrlCoordinator, never()).setKeyboardVisibility(anyBoolean());
    }

    @Test
    public void testSetUrlFocusChangeFraction_updatesButtonVisibilityOnlyOnFocusFlip() {
        mMediator.setVoiceRecognitionHandlerForTesting(mVoiceRecognitionHandler);
        mMediator.onFinishNativeInitialization();
        doReturn(true).when(mVoiceRecognitionHandler).isVoiceSearchEnabled();
        clearInvocations(mVoiceRecognitionHandler);

        // The first non-zero fraction focuses the location bar from NTP scroll...
        mMediator.setUrlFocusChangeFraction(0.5f, 0.5f);
        verify(mVoiceRecognitionHandler, atLeastOnce()).isVoiceSearchEnabled();
        clearInvocations(mVoiceRecognitionHandler);

        // ... subsequent fractions don't change the focus state, so buttons aren't recomputed.
        mMediator.setUrlFocusChangeFraction(0.6f, 0.6f);
        verify(mVoiceRecognitionHandler, never()).isVoiceSearchEnabled();
    }

    @Test
    public void testOnIncognitoStateChanged_updatesLensButtonAndIncognitoColors() {
        setUpFocusedOmniboxWithLens();

        doReturn(false).when(mLensController).isLensEnabled(any());
        doReturn(true).when(mLocationBarDataProvider).isIncognitoBranded();
        mMediator.onIncognitoStateChanged();

        verify(mLocationBarLayout, atLeastOnce()).setLensButtonVisibility(false);
        verify(mUrlCoordinator).setIncognitoColorsEnabled(true);
        assertEquals(
                BrandedColorScheme.INCOGNITO, mOmniboxResourceProvider.getBrandedColorScheme());
        clearInvocations(mLocationBarLayout, mUrlCoordinator);

        doReturn(true).when(mLensController).isLensEnabled(any());
        doReturn(false).when(mLocationBarDataProvider).isIncognitoBranded();
        mMediator.onIncognitoStateChanged();

        verify(mLocationBarLayout, atLeastOnce()).setLensButtonVisibility(true);
        verify(mUrlCoordinator).setIncognitoColorsEnabled(false);
        assertEquals(
                BrandedColorScheme.APP_DEFAULT, mOmniboxResourceProvider.getBrandedColorScheme());
    }

    @Test
    public void testOnTemplateURLServiceChanged_updatesLensButtonOnNextVisibilityUpdate() {
        setUpFocusedOmniboxWithLens();

        doReturn(true).when(mLensController).isLensEnabled(any());
        mMediator.onTemplateURLServiceChanged();
        // Note: the search engine change only refreshes the cached Lens eligibility; the buttons
        // themselves are only repainted by the next visibility update.
        verify(mLocationBarLayout, never()).setLensButtonVisibility(true);

        mMediator.updateButtonVisibility();
        verify(mLocationBarLayout, atLeastOnce()).setLensButtonVisibility(true);
    }

    @Test
    public void testTemplateUrlServiceAvailable_refreshesLensEligibilityAndVisibility() {
        OneshotSupplierImpl<TemplateUrlService> templateUrlServiceSupplier =
                new OneshotSupplierImpl<>();
        LocationBarMediator mediator =
                new LocationBarMediator(
                        mContext,
                        mLocationBarLayout,
                        mLocationBarDataProvider,
                        mOmniboxResourceProvider,
                        mUiOverrides,
                        mProfileSupplier,
                        mNavigator,
                        templateUrlServiceSupplier,
                        mOverrideBackKeyBehaviorDelegate,
                        mWindowAndroid,
                        /* isTablet= */ false,
                        mLensController,
                        () -> mIsToolbarMicEnabled,
                        mEmbedderImpl,
                        mBrowserControlsStateProvider,
                        () -> mModalDialogManager,
                        mPageZoomIndicatorCoordinator,
                        mFuseboxCoordinator,
                        mFuseboxGuidedTourController,
                        mLocationBarEmbedder,
                        /* omniboxChipManager= */ null,
                        mScrimHandler,
                        mWindowHasFocusSupplier);
        mediator.setCoordinators(mUrlCoordinator, mAutocompleteCoordinator, mStatusCoordinator);
        doAnswer(
                        invocation -> {
                            LensQueryParams params = invocation.getArgument(0);
                            return params.getTemplateUrlService() == mTemplateUrlService;
                        })
                .when(mLensController)
                .isLensEnabled(any());
        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();

        mediator.onFinishNativeInitialization();
        mediator.onUrlFocusChange(/* hasFocus= */ true);
        assertFalse(mediator.isLensEnabled(LensEntryPoint.OMNIBOX));
        verify(mLocationBarLayout, atLeastOnce()).setLensButtonVisibility(false);
        clearInvocations(mLocationBarLayout);

        templateUrlServiceSupplier.set(mTemplateUrlService);
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(mediator.isLensEnabled(LensEntryPoint.OMNIBOX));
        verify(mLocationBarLayout).setLensButtonVisibility(true);
    }

    @Test
    public void testHandleBackPress_reflectedByBackPressChangedSupplier() {
        assertFalse(mMediator.getHandleBackPressChangedSupplier().get());
        assertEquals(BackPressResult.FAILURE, mMediator.handleBackPress());

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        assertTrue(mMediator.getHandleBackPressChangedSupplier().get());
        assertEquals(BackPressResult.SUCCESS, mMediator.handleBackPress());

        mMediator.onUrlFocusChange(/* hasFocus= */ false);
        assertFalse(mMediator.getHandleBackPressChangedSupplier().get());
    }

    /** Focuses the phone Omnibox with an empty query and a freshly evaluated Lens eligibility. */
    private void setUpFocusedOmniboxWithLens() {
        mMediator.setLensControllerForTesting(mLensController);
        mMediator.resetLastCachedIsLensOnOmniboxEnabledForTesting();
        mMediator.onFinishNativeInitialization();
        doReturn("").when(mUrlCoordinator).getTextWithAutocomplete();
        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        clearInvocations(mLocationBarLayout, mUrlCoordinator);
    }

    @Test
    public void testShareText_plainTextPopulatesExtraText() {
        Intent sendIntent = shareTextAndCaptureSendIntent("search query");

        assertEquals(Intent.ACTION_SEND, sendIntent.getAction());
        assertEquals("search query", sendIntent.getStringExtra(Intent.EXTRA_TEXT));
    }

    @Test
    public void testShareText_urlTextIsForwardedVerbatim() {
        Intent sendIntent = shareTextAndCaptureSendIntent("https://www.example.com/path");

        assertEquals("https://www.example.com/path", sendIntent.getStringExtra(Intent.EXTRA_TEXT));
    }

    /** Invokes {@link LocationBarMediator#shareText} and returns the ACTION_SEND intent. */
    private Intent shareTextAndCaptureSendIntent(String text) {
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(new UnownedUserDataHost());
        mMediator.shareText(text);

        ArgumentCaptor<Intent> chooserCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mWindowAndroid).showIntent(chooserCaptor.capture(), any(), any());
        Intent sendIntent =
                IntentUtils.safeGetParcelableExtra(chooserCaptor.getValue(), Intent.EXTRA_INTENT);
        assertNotNull(sendIntent);
        return sendIntent;
    }

    @Test
    public void testGuidedTourController_beginAndEndInputForwarded() {
        mMediator.beginInput(new AutocompleteInput(OmniboxFocusReason.FUSEBOX_GUIDED_TOUR));
        verify(mFuseboxGuidedTourController).beginInput(OmniboxFocusReason.FUSEBOX_GUIDED_TOUR);

        mMediator.endInput();
        verify(mFuseboxGuidedTourController).endInput();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SKIP_DUPLICATE_ZPS_PREFETCH)
    public void testOnUrlFocusChange_skipsFocusZpsPrefetchWhenEnabled() {
        mMediator.onFinishNativeInitialization();

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mAutocompleteCoordinator).beginInput(mSessionState);
        verify(mAutocompleteController, never()).startPrefetch(any(), any());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SKIP_DUPLICATE_ZPS_PREFETCH)
    public void testBeginInput_fakeBoxTap_skipsFocusZpsPrefetchWhenEnabled() {
        mMediator.onFinishNativeInitialization();
        stubSynchronousFocusOnRequest();

        mMediator.beginInput(new AutocompleteInput(OmniboxFocusReason.FAKE_BOX_TAP));
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mAutocompleteCoordinator).beginInput(mSessionState);
        verify(mAutocompleteController, never()).startPrefetch(any(), any());
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_SKIP_DUPLICATE_ZPS_PREFETCH)
    public void testOnUrlFocusChange_runsFocusZpsPrefetchWhenDisabled() {
        doReturn(mWebContents).when(mLocationBarDataProvider).getWebContents();
        mMediator.onFinishNativeInitialization();

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mAutocompleteController).startPrefetch(eq(mWebContents), any());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SKIP_DUPLICATE_ZPS_PREFETCH)
    public void testOnUrlFocusChange_preservesZpsPrefetchForStandbyKeyboardFocus() {
        doReturn(mWebContents).when(mLocationBarDataProvider).getWebContents();
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mMediator.onFinishNativeInitialization();

        mMediator.onUrlFocusChange(
                new UrlBarFocusChangeInfo(/* hasFocus= */ true, View.FOCUS_FORWARD));
        RobolectricUtil.runAllBackgroundAndUi();

        assertAutocompleteState(AutocompleteState.STANDBY);
        verify(mAutocompleteController).startPrefetch(eq(mWebContents), any());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SKIP_DUPLICATE_ZPS_PREFETCH)
    public void testOnUrlFocusChange_preservesZpsPrefetchWhenNotZeroPrefix() {
        doReturn(mWebContents).when(mLocationBarDataProvider).getWebContents();
        mMediator.onFinishNativeInitialization();
        stubSynchronousFocusOnRequest();

        mMediator.beginInput(
                new AutocompleteInput(OmniboxFocusReason.OMNIBOX_TAP).setUserText("query"));
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mAutocompleteController).startPrefetch(eq(mWebContents), any());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SKIP_DUPLICATE_ZPS_PREFETCH)
    public void testHintZeroSuggestRefresh_preservedOutsideFocusWhenEnabled() {
        doReturn(mWebContents).when(mLocationBarDataProvider).getWebContents();
        mMediator.onFinishNativeInitialization();

        mMediator.hintZeroSuggestRefresh();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mAutocompleteController).startPrefetch(eq(mWebContents), any());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SKIP_DUPLICATE_ZPS_PREFETCH)
    public void testOnUrlFocusChange_skipsFocusZpsPrefetch_startsPrewarmWhenEnabled() {
        doReturn(true).when(mPreloadingFeatureMap).shouldPrewarmOnZeroSuggest();
        doReturn(mWebContents).when(mLocationBarDataProvider).getWebContents();
        mMediator.onFinishNativeInitialization();

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mAutocompleteController, never()).startPrefetch(any(), any());
        verify(mAutocompleteController).startPrewarm(mWebContents);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SKIP_DUPLICATE_ZPS_PREFETCH)
    public void testOnUrlFocusChange_skipsFocusZpsPrefetch_doesNotPrewarmWhenPrewarmDisabled() {
        doReturn(false).when(mPreloadingFeatureMap).shouldPrewarmOnZeroSuggest();
        lenient().doReturn(mWebContents).when(mLocationBarDataProvider).getWebContents();
        mMediator.onFinishNativeInitialization();

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mAutocompleteController, never()).startPrefetch(any(), any());
        verify(mAutocompleteController, never()).startPrewarm(any());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SKIP_DUPLICATE_ZPS_PREFETCH)
    public void testOnUrlFocusChange_skipsFocusZpsPrefetch_doesNotPrewarmWhenLoading() {
        lenient().doReturn(true).when(mPreloadingFeatureMap).shouldPrewarmOnZeroSuggest();
        lenient().doReturn(mWebContents).when(mLocationBarDataProvider).getWebContents();
        doReturn(true).when(mLocationBarDataProvider).isLoading();
        mMediator.onFinishNativeInitialization();

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mAutocompleteController, never()).startPrewarm(any());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SKIP_DUPLICATE_ZPS_PREFETCH)
    public void testOnUrlFocusChange_skipsFocusZpsPrefetch_doesNotPrewarmWhenWebContentsNull() {
        doReturn(true).when(mPreloadingFeatureMap).shouldPrewarmOnZeroSuggest();
        doReturn(null).when(mLocationBarDataProvider).getWebContents();
        mMediator.onFinishNativeInitialization();

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mAutocompleteController, never()).startPrewarm(any());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SKIP_DUPLICATE_ZPS_PREFETCH)
    public void
            testOnUrlFocusChange_skipsFocusZpsPrefetch_doesNotPrewarmWhenWebContentsDestroyed() {
        doReturn(true).when(mPreloadingFeatureMap).shouldPrewarmOnZeroSuggest();
        doReturn(mWebContents).when(mLocationBarDataProvider).getWebContents();
        doReturn(true).when(mWebContents).isDestroyed();
        mMediator.onFinishNativeInitialization();

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mAutocompleteController, never()).startPrewarm(any());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SKIP_DUPLICATE_ZPS_PREFETCH)
    public void testOnUrlFocusChange_skipsFocusZpsPrefetch_doesNotPrewarmInIncognito() {
        lenient().doReturn(true).when(mPreloadingFeatureMap).shouldPrewarmOnZeroSuggest();
        lenient().doReturn(mWebContents).when(mLocationBarDataProvider).getWebContents();
        doReturn(true).when(mLocationBarDataProvider).isIncognito();
        mMediator.onFinishNativeInitialization();

        mMediator.onUrlFocusChange(/* hasFocus= */ true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mAutocompleteController, never()).startPrefetch(any(), any());
        verify(mAutocompleteController, never()).startPrewarm(any());
    }
}
