// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.readaloud;

import static android.view.Display.INVALID_DISPLAY;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.Matchers.hasItems;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.anyBoolean;
import static org.mockito.Mockito.anyInt;
import static org.mockito.Mockito.anyLong;
import static org.mockito.Mockito.anyString;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Intent;
import android.content.res.Resources;
import android.view.WindowManager;

import androidx.appcompat.app.AppCompatActivity;

import com.google.common.collect.ImmutableList;
import com.google.common.collect.ImmutableMap;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationState;
import org.chromium.base.Callback;
import org.chromium.base.Promise;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.actor.ui.ActorUiTabController;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker;
import org.chromium.chrome.browser.device.DeviceConditions;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.FullscreenOptions;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.readaloud.ReadAloudMetrics.IneligibilityReason;
import org.chromium.chrome.browser.readaloud.exceptions.ReadAloudUnsupportedException;
import org.chromium.chrome.browser.readaloud.testing.MockPrefServiceHelper;
import org.chromium.chrome.browser.search_engines.SearchEngineType;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.signin.services.UnifiedConsentServiceBridge;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.translate.FakeTranslateBridgeJni;
import org.chromium.chrome.browser.translate.TranslateBridgeJni;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.modules.readaloud.Feedback.FeedbackType;
import org.chromium.chrome.modules.readaloud.Feedback.NegativeFeedbackReason;
import org.chromium.chrome.modules.readaloud.Playback;
import org.chromium.chrome.modules.readaloud.Playback.PlaybackTextPart;
import org.chromium.chrome.modules.readaloud.Playback.PlaybackTextType;
import org.chromium.chrome.modules.readaloud.PlaybackArgs;
import org.chromium.chrome.modules.readaloud.PlaybackArgs.PlaybackMode;
import org.chromium.chrome.modules.readaloud.PlaybackArgs.PlaybackModeSelectionEnablementStatus;
import org.chromium.chrome.modules.readaloud.PlaybackArgs.PlaybackVoice;
import org.chromium.chrome.modules.readaloud.PlaybackListener;
import org.chromium.chrome.modules.readaloud.PlaybackListener.PlaybackData;
import org.chromium.chrome.modules.readaloud.Player;
import org.chromium.chrome.modules.readaloud.ReadAloudPlaybackHooks;
import org.chromium.chrome.modules.readaloud.contentjs.Extractor;
import org.chromium.chrome.modules.readaloud.contentjs.Highlighter;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModelSelector;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.content_public.browser.GlobalRenderFrameHostId;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.selection.SelectionClient;
import org.chromium.content_public.browser.selection.SelectionPopupController;
import org.chromium.net.ConnectionType;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/** Unit tests for {@link ReadAloudController}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({
    ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS,
    ChromeFeatureList.GLIC,
    ReadAloudFeatures.READ_ALOUD_NATIVE
})
public class ReadAloudControllerUnitTest {
    private static final GURL sTestGURL = JUnitTestGURLs.EXAMPLE_URL;
    private static final Locale FR_FR = new Locale("fr", "FR");

    private static final ReadAloudController.ReadabilityInfo ALL_SUPPORTED =
            new ReadAloudController.ReadabilityInfo(
                    ImmutableMap.of(
                            PlaybackMode.CLASSIC,
                            new ReadAloudReadabilityHooks.ReadabilityResult(true, false),
                            PlaybackMode.OVERVIEW,
                            new ReadAloudReadabilityHooks.ReadabilityResult(true, false)),
                    0);

    private static final ReadAloudController.ReadabilityInfo OVERVIEW_ONLY_SUPPORTED =
            new ReadAloudController.ReadabilityInfo(
                    ImmutableMap.of(
                            PlaybackMode.CLASSIC,
                            new ReadAloudReadabilityHooks.ReadabilityResult(false, false),
                            PlaybackMode.OVERVIEW,
                            new ReadAloudReadabilityHooks.ReadabilityResult(true, false)),
                    0);

    private static final ReadAloudController.ReadabilityInfo CLASSIC_ONLY_SUPPORTED =
            new ReadAloudController.ReadabilityInfo(
                    ImmutableMap.of(
                            PlaybackMode.CLASSIC,
                            new ReadAloudReadabilityHooks.ReadabilityResult(true, false),
                            PlaybackMode.OVERVIEW,
                            new ReadAloudReadabilityHooks.ReadabilityResult(false, false)),
                    0);

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    private MockTab mTab;
    private ReadAloudController mController;
    private ReadAloudController mController2;
    private Activity mActivity;
    private Locale mDefaultLocale;

    private FakeTranslateBridgeJni mFakeTranslateBridge;
    private NonNullObservableSupplier<Profile> mProfileSupplier;
    private NonNullObservableSupplier<LayoutManager> mLayoutManagerSupplier;
    @Mock private Profile mMockProfile;
    @Mock private Profile mMockIncognitoProfile;
    @Mock private ReadAloudReadabilityHooks mHooksImpl;
    @Mock private ReadAloudPlaybackHooks mPlaybackHooks;
    @Mock private Player mPlayerCoordinator;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private Extractor mExtractor;
    @Mock private Highlighter mHighlighter;
    @Mock private PlaybackListener.PhraseTiming mPhraseTiming;
    @Mock private BottomControlsStacker mBottomControlsStacker;
    @Mock private LayoutManager mLayoutManager;
    @Mock private ReadAloudPrefs.Natives mReadAloudPrefsNatives;
    @Mock private ReadAloudFeatures.Natives mReadAloudFeaturesNatives;
    @Mock private ReadAloudNativeBridge.Natives mNativeBridgeNatives;
    @Mock private UserPrefsJni mUserPrefsNatives;
    @Mock private PrefService mPrefService;
    @Mock private ActorUiTabController mActorUiTabController;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private ActivityWindowAndroid mActivityWindowAndroid;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock Callback<PlaybackModeSelectionEnablementStatus> mPlaybackModeSelectionEnabledCallback;
    MockTabModelSelector mTabModelSelector;

    @Captor ArgumentCaptor<ReadAloudReadabilityHooks.ReadabilityPerModeCallback> mCallbackCaptor;
    @Captor ArgumentCaptor<ReadAloudPlaybackHooks.CreatePlaybackCallback> mPlaybackCallbackCaptor;
    @Captor ArgumentCaptor<PlaybackArgs> mPlaybackArgsCaptor;
    @Captor ArgumentCaptor<PlaybackListener> mPlaybackListenerCaptor;
    @Captor ArgumentCaptor<LayoutStateObserver> mLayoutStateObserver;
    @Captor ArgumentCaptor<FullscreenManager.Observer> mFullscreenObserver;
    @Captor ArgumentCaptor<BottomSheetObserver> mBottomSheetObserverCaptor;
    @Captor ArgumentCaptor<Callback<Boolean>> mGlicCallbackCaptor;

    @Mock private Playback mPlayback;
    @Mock private Playback.Metadata mMetadata;
    @Mock private WebContents mWebContents;
    @Mock private RenderFrameHost mRenderFrameHost;
    @Mock private TemplateUrl mSearchEngine;
    @Mock private SelectionClient mSelectionClient;
    @Mock private SelectionPopupController mSelectionPopupController;
    @Mock private NativePage mNativePage;
    @Mock private LayoutStateProvider mLayoutStateProvider;
    @Mock private FullscreenManager mFullscreenManager;
    @Mock private Tracker mTracker;
    private final GlobalRenderFrameHostId mGlobalRenderFrameHostId =
            new GlobalRenderFrameHostId(1, 1);
    public UserActionTester mUserActionTester;
    private HistogramWatcher mHighlightingEnabledOnStartupHistogram;
    private Promise<Long> mExtractorPromise;
    OneshotSupplierImpl<LayoutStateProvider> mLayoutStateProviderSupplier =
            new OneshotSupplierImpl<>();

    private FakeClock mClock;

    /** FakeClock for setting the time. */
    static class FakeClock implements ReadAloudController.Clock {
        private long mCurrentTimeMillis;

        FakeClock() {
            mCurrentTimeMillis = 0;
        }

        @Override
        public long currentTimeMillis() {
            return mCurrentTimeMillis;
        }

        void advanceCurrentTimeMillis(long millis) {
            mCurrentTimeMillis += millis;
        }
    }

    @Before
    public void setUp() {
        TrackerFactory.setTrackerForTests(mTracker);
        mDefaultLocale = Locale.getDefault();

        mLayoutStateProviderSupplier.set(mLayoutStateProvider);
        mProfileSupplier = ObservableSuppliers.createNonNull(mMockProfile);
        doReturn(true).when(mMockProfile).isNativeInitialized();

        mLayoutManagerSupplier = ObservableSuppliers.createNonNull(mLayoutManager);
        mActivity = Robolectric.buildActivity(AppCompatActivity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        when(mMockProfile.isOffTheRecord()).thenReturn(false);
        when(mMockIncognitoProfile.isOffTheRecord()).thenReturn(true);
        UnifiedConsentServiceBridge.setUrlKeyedAnonymizedDataCollectionEnabled(true);

        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);

        mFakeTranslateBridge = new FakeTranslateBridgeJni();
        TranslateBridgeJni.setInstanceForTesting(mFakeTranslateBridge);
        ReadAloudPrefsJni.setInstanceForTesting(mReadAloudPrefsNatives);
        ReadAloudFeaturesJni.setInstanceForTesting(mReadAloudFeaturesNatives);
        ReadAloudNativeBridgeJni.setInstanceForTesting(mNativeBridgeNatives);
        UserPrefsJni.setInstanceForTesting(mUserPrefsNatives);
        doReturn(mPrefService).when(mUserPrefsNatives).get(any());
        when(mPrefService.hasPrefPath("readaloud.playback_mode")).thenReturn(true);
        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.UNSPECIFIED.getValue());
        when(mPrefService.hasPrefPath("readaloud.opted_in")).thenReturn(true);
        when(mPrefService.getBoolean("readaloud.opted_in")).thenReturn(true);
        when(mPrefService.getBoolean(Pref.LISTEN_TO_THIS_PAGE_ENABLED)).thenReturn(true);
        mTabModelSelector =
                new MockTabModelSelector(
                        mMockProfile,
                        mMockIncognitoProfile,
                        /* tabCount= */ 2,
                        /* incognitoTabCount= */ 1,
                        (id, incognito) -> {
                            Profile profile = incognito ? mMockIncognitoProfile : mMockProfile;
                            MockTab tab = spy(MockTab.createAndInitialize(id, profile));
                            return tab;
                        });
        when(mHooksImpl.isEnabled()).thenReturn(true);
        when(mHooksImpl.getCompatibleLanguages())
                .thenReturn(new HashSet<>(Arrays.asList("en", "es", "fr", "ja")));
        initPlaybackHooks();
        ReadAloudController.setReadabilityHooks(mHooksImpl);
        ReadAloudController.setPlaybackHooks(mPlaybackHooks);

        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        doReturn(SearchEngineType.SEARCH_ENGINE_GOOGLE)
                .when(mTemplateUrlService)
                .getSearchEngineTypeFromTemplateUrl(anyString());
        doReturn("Google").when(mSearchEngine).getKeyword();
        doReturn(mSearchEngine).when(mTemplateUrlService).getDefaultSearchEngineTemplateUrl();

        mHighlightingEnabledOnStartupHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "ReadAloud.HighlightingEnabled.OnStartup", true);

        mClock = new FakeClock();
        ReadAloudController.setClockForTesting(mClock);

        doReturn(false).when(mWebContents).isDestroyed();
        mTab = mTabModelSelector.getCurrentTab();
        mTab.setGurlOverrideForTesting(sTestGURL);
        mTab.setWebContentsOverrideForTesting(mWebContents);
        mTab.getUserDataHost().setUserData(ActorUiTabController.class, mActorUiTabController);

        TapToSeekSelectionManager.setSmartSelectionClient(mSelectionClient);
        TapToSeekSelectionManager.setSelectionPopupController(mSelectionPopupController);

        GlicEnabling.setEnabledForTesting(false);
        ActorUiTabController.setActorUiSupportedForTesting(false);
        mController = createController();
        verify(mLayoutStateProvider).addObserver(mLayoutStateObserver.capture());
        verify(mFullscreenManager).addObserver(mFullscreenObserver.capture());
        verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
        when(mMetadata.languageCode()).thenReturn("en");
        when(mMetadata.playbackMode()).thenReturn(PlaybackMode.CLASSIC);
        when(mPlayback.getMetadata()).thenReturn(mMetadata);
        when(mWebContents.getMainFrame()).thenReturn(mRenderFrameHost);
        when(mRenderFrameHost.getGlobalRenderFrameHostId()).thenReturn(mGlobalRenderFrameHostId);
        mController.setHighlighterForTests(mHighlighter);
        mUserActionTester = new UserActionTester();
        mExtractorPromise = new Promise<>();
        when(mExtractor.getDateModified(any())).thenReturn(mExtractorPromise);
        mExtractorPromise.fulfill(1234567123456L);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
    }

    void initPlaybackHooks() {
        when(mPlaybackHooks.createPlayer(any())).thenReturn(mPlayerCoordinator);
        when(mPlaybackHooks.createExtractor()).thenReturn(mExtractor);
        doReturn(false).when(mPlaybackHooks).voicesInitialized();
        doReturn(List.of(new PlaybackVoice("en", "voiceA", "")))
                .when(mPlaybackHooks)
                .getVoicesFor(anyString());
    }

    private void resetPlaybackMocks() {
        reset(mPlayback);
        when(mPlayback.getMetadata()).thenReturn(mMetadata);
        reset(mPlaybackHooks);
        reset(mPlayerCoordinator);
        initPlaybackHooks();
    }

    private ReadAloudController createController() {
        var controller =
                new ReadAloudController(
                        mActivity,
                        mProfileSupplier,
                        mTabModelSelector.getModel(false),
                        mTabModelSelector.getModel(true),
                        mBottomSheetController,
                        mBottomControlsStacker,
                        mLayoutManagerSupplier,
                        mActivityWindowAndroid,
                        mActivityLifecycleDispatcher,
                        mLayoutStateProviderSupplier,
                        mFullscreenManager,
                        /* sideUiStateProviderSupplier= */ null);
        if (ReadAloudFeatures.isNativeEnabled()) {
            controller.onVoicesAvailable(
                    new String[] {"voiceA"},
                    new String[] {"Ruby"},
                    new String[] {"en"},
                    new String[] {"US"},
                    new int[] {PlaybackVoice.Pitch.MID},
                    new int[] {PlaybackVoice.Tone.WARM});
        }
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        return controller;
    }

    @After
    public void tearDown() {
        Locale.setDefault(mDefaultLocale);
        mUserActionTester.tearDown();
        mController.setPlayback(null);
        mController.destroy();
        if (mController2 != null) {
            mController2.destroy();
        }
        ReadAloudController.resetReadabilityCacheForTesting();
    }

    @Test
    public void testHideShowPlayer_tabSwitcher() {
        requestAndStartPlayback();
        mLayoutStateObserver.getValue().onStartedShowing(LayoutType.HUB);
        verify(mPlayerCoordinator).hidePlayers();

        mLayoutStateObserver.getValue().onFinishedHiding(LayoutType.HUB);
        verify(mPlayerCoordinator).restorePlayers();
    }

    @Test
    public void testDontHidePlayerWithNoPlayback_tabSwitcherUi() {
        mLayoutStateObserver.getValue().onStartedShowing(LayoutType.HUB);
        verify(mPlayerCoordinator, never()).hidePlayers();

        mLayoutStateObserver.getValue().onFinishedHiding(LayoutType.HUB);
        verify(mPlayerCoordinator, never()).restorePlayers();
    }

    @Test
    public void testHidePlayer_FullScreen() {
        requestAndStartPlayback();

        FullscreenOptions fo = new FullscreenOptions(true, true, INVALID_DISPLAY);
        mFullscreenObserver.getValue().onEnterFullscreen(mTab, fo);
        verify(mPlayerCoordinator).hidePlayers();

        mFullscreenObserver.getValue().onExitFullscreen(mTab);
        verify(mPlayerCoordinator).restorePlayers();
    }

    @Test
    public void testHidePlayer_BottomSheet() {
        requestAndStartPlayback();
        var data = Mockito.mock(PlaybackListener.PlaybackData.class);
        doReturn(PlaybackListener.State.PLAYING).when(data).state();
        mController.onPlaybackDataChanged(data);

        BottomSheetContent content = Mockito.mock(BottomSheetContent.class);
        doReturn(true).when(content).actsAsBrowserControls();

        mBottomSheetObserverCaptor.getValue().onSheetContentChanged(content);

        verify(mPlayback).pause();
        verify(mPlayerCoordinator).hidePlayers();

        mBottomSheetObserverCaptor.getValue().onSheetContentChanged(null);
        verify(mPlayerCoordinator).restorePlayers();
    }

    @Test
    public void testDontHidePlayer_BottomSheet() {
        requestAndStartPlayback();
        var data = Mockito.mock(PlaybackListener.PlaybackData.class);
        doReturn(PlaybackListener.State.PLAYING).when(data).state();
        mController.onPlaybackDataChanged(data);

        BottomSheetContent content = Mockito.mock(BottomSheetContent.class);
        doReturn(false).when(content).actsAsBrowserControls();

        mBottomSheetObserverCaptor.getValue().onSheetContentChanged(content);

        verify(mPlayback, never()).pause();
        verify(mPlayerCoordinator, never()).hidePlayers();
    }

    @Test
    public void testIsAvailable() {
        // test set up: non incognito profile + MSBB Accepted + policy pref returns true
        assertTrue(mController.isAvailable());

        // test returns false when policy pref is false
        when(mPrefService.getBoolean("readaloud.listen_to_this_page_enabled")).thenReturn(false);
        assertFalse(mController.isAvailable());
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testReadAloudNativeEnabled() {
        assertTrue(ReadAloudFeatures.isNativeEnabled());
    }

    @Test
    @DisableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testReadAloudNativeDisabled() {
        assertFalse(ReadAloudFeatures.isNativeEnabled());
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testIsServerSynthesizerEnabled_nativeEnabled() {
        assertTrue(ReadAloudFeatures.isServerSynthesizerEnabled());
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_SERVER_SYNTHESIZER)
    public void testIsServerSynthesizerEnabled_synthesizerEnabled() {
        assertTrue(ReadAloudFeatures.isServerSynthesizerEnabled());
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    @DisableFeatures(ReadAloudFeatures.READ_ALOUD_SERVER_SYNTHESIZER)
    public void testIsServerSynthesizerEnabled_explicitlyDisabled() {
        assertFalse(ReadAloudFeatures.isServerSynthesizerEnabled());
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testCreatePlayback_nativeEnabled_createsNativePlayback() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // Verify Java playback hooks are bypassed when native playback is active.
        verify(mPlaybackHooks, never()).createPlayback(any(), any());
        verify(mPlayerCoordinator)
                .playbackReady(
                        any(NativePlayback.class), eq(PlaybackListener.State.PLAYBACK_CREATION));
        verify(mNativeBridgeNatives).setLanguageCode(any(), eq("en"));
        verify(mNativeBridgeNatives).setVoice(any(), eq("voiceA"));
        verify(mNativeBridgeNatives).play(any(), eq(mWebContents));
    }

    @Test
    public void testOnTextChunked_forwardsToNativePlayback() {
        NativePlayback nativePlayback = Mockito.mock(NativePlayback.class);
        mController.setPlayback(nativePlayback);

        String[] chunks = new String[] {"Paragraph 1", "Paragraph 2"};
        mController.onTextChunked(chunks);

        verify(nativePlayback).onTextChunked(chunks);
    }

    @Test
    public void testOnTextChunked_withActiveTabAndMetadata_initializesHighlighter() {
        NativePlayback nativePlayback = Mockito.mock(NativePlayback.class);
        when(nativePlayback.getMetadata()).thenReturn(mMetadata);
        when(nativePlayback.isHighlightingSupported()).thenReturn(true);
        when(mMetadata.playbackMode()).thenReturn(PlaybackArgs.PlaybackMode.CLASSIC);
        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), true);
        mController.setPlayback(nativePlayback);
        mController.setActivePlaybackTab(mTab);

        String[] chunks = new String[] {"Paragraph 1", "Paragraph 2"};
        mController.onTextChunked(chunks);

        verify(nativePlayback).onTextChunked(chunks);
        verify(mHighlighter).initializeJs(eq(mTab), eq(mMetadata), any(Highlighter.Config.class));
    }

    @Test
    public void testOnTextChunked_nullPlayback_safeNoOp() {
        mController.setPlayback(null);
        mController.onTextChunked(new String[] {"Paragraph"});
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testCreatePlayback_nativeEnabled_defersHighlighterUntilTextChunked() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);
        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), true);

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mHighlighter, never()).initializeJs(any(), any(), any());

        mController.onTextChunked(new String[] {"Paragraph 1", "Paragraph 2"});

        verify(mHighlighter).initializeJs(eq(mTab), any(), any(Highlighter.Config.class));
    }

    @Test
    public void testOnWordHighlightUpdated_nativePlayback_forwardsToNativePlayback() {
        NativePlayback nativePlayback = setUpNativePlaybackWithHighlighter();

        mController.onWordHighlightUpdated(
                /* absoluteStartIndex= */ 12, /* absoluteEndIndex= */ 17);

        verify(nativePlayback)
                .notifyWordHighlightUpdated(
                        /* absoluteStartIndex= */ 12, /* absoluteEndIndex= */ 17);
    }

    @Test
    public void testOnPhraseChanged_nativePlayback_highlightsWord() {
        setUpNativePlaybackWithHighlighter();
        PlaybackListener.PhraseTiming phraseTiming =
                Mockito.mock(PlaybackListener.PhraseTiming.class);

        mController.onPhraseChanged(phraseTiming);

        verify(mHighlighter).highlightText(mGlobalRenderFrameHostId, mTab, phraseTiming);
    }

    @Test
    public void testOnPhraseChanged_highlightingEnabledAfterStart_highlightsNextWord() {
        // Highlighting is off before the text arrives; the highlighter is still set up.
        mController.getHighlightingEnabledSupplier().set(false);
        setUpNativePlaybackWithHighlighter();
        PlaybackListener.PhraseTiming phraseTiming =
                Mockito.mock(PlaybackListener.PhraseTiming.class);
        mController.onPhraseChanged(phraseTiming);
        verify(mHighlighter, never()).highlightText(any(), any(), any());

        mController.getHighlightingEnabledSupplier().set(true);
        mController.onPhraseChanged(phraseTiming);

        verify(mHighlighter).highlightText(mGlobalRenderFrameHostId, mTab, phraseTiming);
    }

    @Test
    public void testOnWordHighlightUpdated_legacyPlayback_doesNotHighlight() {
        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), true);
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlaybackHooks).createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        verify(mHighlighter).initializeJs(eq(mTab), eq(mMetadata), any(Highlighter.Config.class));

        mController.onWordHighlightUpdated(
                /* absoluteStartIndex= */ 12, /* absoluteEndIndex= */ 17);

        verify(mHighlighter, never()).highlightText(any(), any(), any());
    }

    @Test
    public void testOnHighlightingSupported_forwardsToNativePlayback() {
        NativePlayback nativePlayback = Mockito.mock(NativePlayback.class);
        mController.setPlayback(nativePlayback);

        mController.onHighlightingSupported(false);

        verify(nativePlayback).setHighlightingSupported(false);
    }

    @Test
    public void testOnTextChunked_highlightingNotSupported_skipsHighlighterSetup() {
        // Overview playback: the spoken text is a summary that isn't on the page.
        NativePlayback nativePlayback = Mockito.mock(NativePlayback.class);
        when(nativePlayback.getMetadata()).thenReturn(mMetadata);
        when(nativePlayback.isHighlightingSupported()).thenReturn(false);
        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), true);
        mController.setPlayback(nativePlayback);
        mController.setActivePlaybackTab(mTab);

        mController.onTextChunked(new String[] {"Summary 1", "Summary 2"});

        verify(mHighlighter, never()).initializeJs(any(), any(), any());
    }

    @Test
    public void testOnHighlightingSupportedFalse_afterSetUp_clearsHighlights() {
        setUpNativePlaybackWithHighlighter();

        mController.onHighlightingSupported(false);

        verify(mHighlighter).clearHighlights(mGlobalRenderFrameHostId, mTab);
    }

    @Test
    public void testOnHighlightingSupportedTrue_afterSetUp_doesNotClearHighlights() {
        setUpNativePlaybackWithHighlighter();

        mController.onHighlightingSupported(true);

        verify(mHighlighter, never()).clearHighlights(any(), any());
    }

    /** Sets up a native playback whose highlighter was initialized by onTextChunked(). */
    private NativePlayback setUpNativePlaybackWithHighlighter() {
        NativePlayback nativePlayback = Mockito.mock(NativePlayback.class);
        when(nativePlayback.getMetadata()).thenReturn(mMetadata);
        when(nativePlayback.isHighlightingSupported()).thenReturn(true);
        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), true);
        mController.setPlayback(nativePlayback);
        mController.setActivePlaybackTab(mTab);
        mController.onTextChunked(new String[] {"Paragraph 1", "Paragraph 2"});
        verify(mHighlighter).initializeJs(eq(mTab), eq(mMetadata), any(Highlighter.Config.class));
        return nativePlayback;
    }

    @Test
    public void testIsAvailable_offTheRecord() {
        when(mMockProfile.isOffTheRecord()).thenReturn(true);
        assertFalse(mController.isAvailable());
    }

    @Test
    public void testIsAvailable_noMSBB() {
        UnifiedConsentServiceBridge.setUrlKeyedAnonymizedDataCollectionEnabled(false);
        assertFalse(mController.isAvailable());
    }

    @Test
    public void testRestoredPlaybackCreatedAfterDestroy_isReleased() {
        requestAndStartPlayback();
        // Changing the voice releases the playback and requests a new one via RestoreState.
        mController.setVoiceOverrideAndApplyToPlayback(new PlaybackVoice("en", "voice"));
        verify(mPlaybackHooks, times(2)).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        Playback restoredPlayback = Mockito.mock(Playback.class);
        when(restoredPlayback.getMetadata()).thenReturn(mMetadata);

        // The promise callbacks are posted, so they run after destroy().
        mPlaybackCallbackCaptor.getValue().onSuccess(restoredPlayback);
        mController.destroy();
        resolvePromises();

        assertPlaybackReleasedUnused(restoredPlayback);
    }

    @Test
    public void testRestoredPlaybackStoppedBeforeCreation_isReleasedAndClearsRestoringFlag() {
        requestAndStartPlayback();
        mController
                .getTabModelTabObserverforTests()
                .onActivityAttachmentChanged(mTab, /* window= */ null);

        TabModelUtils.selectTabById(mTabModelSelector, mTab.getId(), TabSelectionType.FROM_NEW);
        verify(mPlaybackHooks, times(2)).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        assertTrue(mController.isRestoringPlayer());

        mController.maybeStopPlayback(
                mTab, ReadAloudMetrics.ReasonForStoppingPlayback.MANUAL_CLOSE);
        assertFalse(mController.isRestoringPlayer());

        Playback restoredPlayback = Mockito.mock(Playback.class);
        when(restoredPlayback.getMetadata()).thenReturn(mMetadata);
        mPlaybackCallbackCaptor.getValue().onSuccess(restoredPlayback);
        resolvePromises();

        assertPlaybackReleasedUnused(restoredPlayback);
        assertFalse(mController.isRestoringPlayer());
    }

    @Test
    public void testRestoredPlaybackSupersededByNewTabRequest_isReleasedAndClearsRestoringFlag() {
        requestAndStartPlayback();
        mController
                .getTabModelTabObserverforTests()
                .onActivityAttachmentChanged(mTab, /* window= */ null);

        TabModelUtils.selectTabById(mTabModelSelector, mTab.getId(), TabSelectionType.FROM_NEW);
        verify(mPlaybackHooks, times(2)).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        ReadAloudPlaybackHooks.CreatePlaybackCallback restoreCallback =
                mPlaybackCallbackCaptor.getValue();
        assertTrue(mController.isRestoringPlayer());

        MockTab newTab = mTabModelSelector.addMockTab();
        ReadAloudPlaybackHooks.CreatePlaybackCallback newTabCallback =
                startPendingTabPlayback(newTab, "https://en.wikipedia.org/wiki/Alphabet_Inc.", 3);
        assertFalse(mController.isRestoringPlayer());

        Playback stalePlayback = Mockito.mock(Playback.class);
        when(stalePlayback.getMetadata()).thenReturn(mMetadata);
        restoreCallback.onSuccess(stalePlayback);
        resolvePromises();

        assertPlaybackReleasedUnused(stalePlayback);
        assertFalse(mController.isRestoringPlayer());

        Playback newPlayback = Mockito.mock(Playback.class);
        when(newPlayback.getMetadata()).thenReturn(mMetadata);
        newTabCallback.onSuccess(newPlayback);
        resolvePromises();

        verify(mPlayerCoordinator).playbackReady(eq(newPlayback), anyInt());
        verify(newPlayback).play();
    }

    @Test
    public void testStaleRestoreFailureAfterNewerRestore_keepsRestoringFlag() {
        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));
        mTab.getUserDataHost()
                .setUserData(
                        ReadAloudController.RestoreState.class,
                        new ReadAloudController.RestoreState(mController, mTab, null, true, 0L));

        MockTab tab2 = mTabModelSelector.addMockTab();
        tab2.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));
        tab2.getUserDataHost()
                .setUserData(
                        ReadAloudController.RestoreState.class,
                        new ReadAloudController.RestoreState(mController, tab2, null, true, 0L));

        TabModelUtils.selectTabById(mTabModelSelector, mTab.getId(), TabSelectionType.FROM_NEW);
        verify(mPlaybackHooks, times(1)).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        ReadAloudPlaybackHooks.CreatePlaybackCallback firstRestoreCallback =
                mPlaybackCallbackCaptor.getValue();
        assertTrue(mController.isRestoringPlayer());

        TabModelUtils.selectTabById(mTabModelSelector, tab2.getId(), TabSelectionType.FROM_NEW);
        verify(mPlaybackHooks, times(2)).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        ReadAloudPlaybackHooks.CreatePlaybackCallback secondRestoreCallback =
                mPlaybackCallbackCaptor.getValue();
        assertTrue(mController.isRestoringPlayer());

        firstRestoreCallback.onFailure(new Exception("stale restore failure"));
        resolvePromises();

        assertTrue(mController.isRestoringPlayer());
        verify(mPlayerCoordinator, never()).playbackFailed();

        secondRestoreCallback.onFailure(new Exception("active restore failure"));
        resolvePromises();

        assertFalse(mController.isRestoringPlayer());
        verify(mPlayerCoordinator).playbackFailed();
    }

    @Test
    public void testStaleNativePlayback_isNotReleased() {
        mFakeTranslateBridge.setCurrentLanguage("en");
        ReadAloudPlaybackHooks.CreatePlaybackCallback firstRequest =
                startPendingTabPlayback(mTab, "https://en.wikipedia.org/wiki/Google", 1);

        mController.maybeStopPlayback(
                mTab, ReadAloudMetrics.ReasonForStoppingPlayback.MANUAL_CLOSE);

        NativePlayback staleNativePlayback = Mockito.mock(NativePlayback.class);
        when(staleNativePlayback.getMetadata()).thenReturn(mMetadata);
        firstRequest.onSuccess(staleNativePlayback);
        resolvePromises();

        verify(staleNativePlayback, never()).release();
        verify(staleNativePlayback, never()).play();
        verify(mPlayerCoordinator, never()).playbackReady(eq(staleNativePlayback), anyInt());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    public void testOverviewPlaybackDroppedOnCloseAndDestroy() {
        mController.playOverviewForUrls(
                List.of("https://en.wikipedia.org/wiki/Google"),
                ReadAloudController.Entrypoint.OVERFLOW_MENU);
        resolvePromises();
        verify(mPlaybackHooks, times(1)).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        ReadAloudPlaybackHooks.CreatePlaybackCallback firstCallback =
                mPlaybackCallbackCaptor.getValue();

        mController.onRequestClosePlayers();
        Playback staleOverviewPlayback = Mockito.mock(Playback.class);
        when(staleOverviewPlayback.getMetadata()).thenReturn(mMetadata);
        firstCallback.onSuccess(staleOverviewPlayback);
        resolvePromises();
        assertPlaybackReleasedUnused(staleOverviewPlayback);

        mController.playOverviewForUrls(
                List.of("https://en.wikipedia.org/wiki/Alphabet_Inc."),
                ReadAloudController.Entrypoint.OVERFLOW_MENU);
        resolvePromises();
        verify(mPlaybackHooks, times(2)).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        ReadAloudPlaybackHooks.CreatePlaybackCallback secondCallback =
                mPlaybackCallbackCaptor.getValue();

        mController.destroy();
        secondCallback.onFailure(new Exception("stale overview failure"));
        resolvePromises();
        verify(mPlayerCoordinator, never()).playbackFailed();
    }

    @Test
    public void testVoicePreviewDroppedOnVoiceMenuClosedAndSupersede() {
        requestAndStartPlayback();
        mController.maybeStopPlayback(
                mTab, ReadAloudMetrics.ReasonForStoppingPlayback.MANUAL_CLOSE);
        reset(mPlaybackHooks, mPlayerCoordinator);

        var voice1 = new PlaybackVoice("en", "voice1", "");
        var voice2 = new PlaybackVoice("en", "voice2", "");
        doReturn(List.of(voice1)).when(mPlaybackHooks).getPlaybackVoiceList(any());

        Promise<Playback> firstPreview = mController.previewVoice(voice1);
        verify(mPlaybackHooks, times(1)).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        ReadAloudPlaybackHooks.CreatePlaybackCallback firstCallback =
                mPlaybackCallbackCaptor.getValue();

        mController.onVoiceMenuClosed();
        Playback stalePreview = Mockito.mock(Playback.class);
        firstCallback.onSuccess(stalePreview);
        resolvePromises();
        assertPlaybackReleasedUnused(stalePreview);
        assertTrue(firstPreview.isPending());

        Promise<Playback> secondPreview = mController.previewVoice(voice1);
        verify(mPlaybackHooks, times(2)).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        ReadAloudPlaybackHooks.CreatePlaybackCallback secondCallback =
                mPlaybackCallbackCaptor.getValue();

        doReturn(List.of(voice2)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        Promise<Playback> thirdPreview = mController.previewVoice(voice2);
        verify(mPlaybackHooks, times(3)).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        ReadAloudPlaybackHooks.CreatePlaybackCallback thirdCallback =
                mPlaybackCallbackCaptor.getValue();

        secondCallback.onFailure(new Exception("stale preview failure"));
        resolvePromises();
        assertTrue(secondPreview.isPending());

        Playback activePreview = Mockito.mock(Playback.class);
        thirdCallback.onSuccess(activePreview);
        resolvePromises();
        assertTrue(thirdPreview.isFulfilled());
        verify(activePreview).play();
    }

    @Test
    public void testOnLoadStarted_differentDocument() {
        // start a successful playback
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlaybackHooks).createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        resolvePromises();

        // Load new url
        when(mTab.getUrl()).thenReturn(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));
        mController.getTabModelTabObserverforTests().onLoadStarted(mTab, true);

        verify(mHighlighter).handleTabReloaded(eq(mTab));
        verify(mPlayerCoordinator).dismissPlayers();
    }

    @Test
    public void testOnLoadStarted_sameDocument() {
        // start a successful playback
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlaybackHooks).createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        resolvePromises();

        // Load the same document
        mController.getTabModelTabObserverforTests().onLoadStarted(mTab, false);

        // nothing should happen
        verify(mHighlighter, never()).handleTabReloaded(eq(mTab));
        verify(mPlayerCoordinator, never()).dismissPlayers();
    }

    @Test
    public void testReloadingPage() {
        // Reload tab before any playback starts - tests null checks
        mController.getTabModelTabObserverforTests().onPageLoadStarted(mTab, mTab.getUrl());

        verify(mPlayerCoordinator, never()).dismissPlayers();
        verify(mPlayback, never()).release();

        // now start playing a tab
        requestAndStartPlayback();

        // reload some other tab, playback should keep going
        MockTab newTab = mTabModelSelector.addMockTab();
        newTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));
        mController.getTabModelTabObserverforTests().onUrlUpdated(newTab);

        verify(mPlayerCoordinator, never()).dismissPlayers();
        verify(mPlayback, never()).release();

        // now reload the playing tab, playback should still keep going
        mController.getTabModelTabObserverforTests().onUrlUpdated(mTab);

        verify(mPlayerCoordinator, never()).dismissPlayers();
        verify(mPlayback, never()).release();
    }

    @Test
    public void testOnActivityAttachmentChanged() {
        // change tab attachment before any playback starts - tests null checks
        mController
                .getTabModelTabObserverforTests()
                .onActivityAttachmentChanged(mTab, /* window= */ null);

        verify(mPlayerCoordinator, never()).dismissPlayers();
        verify(mPlayback, never()).release();

        // now start playing a tab
        requestAndStartPlayback();

        // change attachement of some other tab, playback should keep going
        MockTab newTab = mTabModelSelector.addMockTab();
        newTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));
        mController
                .getTabModelTabObserverforTests()
                .onActivityAttachmentChanged(newTab, /* window= */ null);

        verify(mPlayerCoordinator, never()).dismissPlayers();
        verify(mPlayback, never()).release();

        // now detach the playing tab
        mController
                .getTabModelTabObserverforTests()
                .onActivityAttachmentChanged(mTab, /* window= */ null);

        verify(mPlayerCoordinator).dismissPlayers();
        verify(mPlayback).release();
    }

    @Test
    public void testOnActivityAttachmentChanged_saveAndRestoreState() {
        // start playing a tab
        requestAndStartPlayback();

        // now detach the playing tab
        mController
                .getTabModelTabObserverforTests()
                .onActivityAttachmentChanged(mTab, /* window= */ null);

        verify(mPlayerCoordinator).dismissPlayers();
        verify(mPlayback).release();

        // Load a different tab. Playback shouldn't be restored
        // Load the previously playing tab. Saved playback state should be restored.
        Tab tab = mTabModelSelector.addMockTab();
        TabModelUtils.selectTabById(mTabModelSelector, tab.getId(), TabSelectionType.FROM_NEW);

        verify(mPlaybackHooks, times(1)).createPlayback(any(), mPlaybackCallbackCaptor.capture());

        // Load the previously playing tab. Saved playback state should be restored.
        TabModelUtils.selectTabById(mTabModelSelector, mTab.getId(), TabSelectionType.FROM_NEW);
        verify(mPlaybackHooks, times(2)).createPlayback(any(), mPlaybackCallbackCaptor.capture());

        // Loading the same tab should not re-trigger playback
        TabModelUtils.selectTabById(mTabModelSelector, mTab.getId(), TabSelectionType.FROM_NEW);
        verify(mPlaybackHooks, times(2)).createPlayback(any(), mPlaybackCallbackCaptor.capture());
    }

    @Test
    public void testIsRestoringPlayer() {
        assertFalse(mController.isRestoringPlayer());

        // Start playing a tab, detach, restore
        requestAndStartPlayback();
        mController
                .getTabModelTabObserverforTests()
                .onActivityAttachmentChanged(mTab, /* window= */ null);
        verify(mPlayerCoordinator).dismissPlayers();
        verify(mPlayback).release();

        TabModelUtils.selectTabById(mTabModelSelector, mTab.getId(), TabSelectionType.FROM_NEW);
        verify(mPlaybackHooks, times(2)).createPlayback(any(), mPlaybackCallbackCaptor.capture());

        // Player is now being restored
        assertTrue(mController.isRestoringPlayer());

        // Mini player finishes showing, done restoring player
        mController.onMiniPlayerShown();
        assertFalse(mController.isRestoringPlayer());
    }

    @Test
    public void testIsRestoringPlayer_tabNavigatedBeforeRestore_resetsFlag() {
        // Start playing wiki/Google, then detach the tab so its RestoreState is saved.
        requestAndStartPlayback();
        mController
                .getTabModelTabObserverforTests()
                .onActivityAttachmentChanged(mTab, /* window= */ null);

        // The tab navigates to a different page before it is reselected.
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));
        TabModelUtils.selectTabById(mTabModelSelector, mTab.getId(), TabSelectionType.FROM_NEW);
        resolvePromises();

        // Restore was rejected without creating a playback, so the flag must not stay set.
        verify(mPlaybackHooks, times(1)).createPlayback(any(), any());
        assertFalse(mController.isRestoringPlayer());
    }

    @Test
    public void testIsRestoringPlayer_tabNavigatedBeforeRestoreWhilePendingPlayback_staysFalse() {
        mFakeTranslateBridge.setCurrentLanguage("en");
        startPendingTabPlayback(mTab, "https://en.wikipedia.org/wiki/Google", 1);
        assertFalse(mController.isRestoringPlayer());

        MockTab tab2 = mTabModelSelector.addMockTab();
        tab2.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));
        tab2.getUserDataHost()
                .setUserData(
                        ReadAloudController.RestoreState.class,
                        new ReadAloudController.RestoreState(mController, tab2, null, true, 0L));

        tab2.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));
        TabModelUtils.selectTabById(mTabModelSelector, tab2.getId(), TabSelectionType.FROM_NEW);
        assertFalse(mController.isRestoringPlayer());
        resolvePromises();

        assertFalse(mController.isRestoringPlayer());
        verify(mPlayerCoordinator, never()).dismissPlayers();
    }

    @Test
    public void testClosingTab() {
        // Close a tab before any playback starts - tests null checks
        mController.getTabModelTabObserverforTests()
                .willCloseTabs(List.of(mTab), /* isAllTabs= */ false, /* allowUndo= */ false);

        verify(mPlayerCoordinator, never()).dismissPlayers();
        verify(mPlayback, never()).release();

        // now start playing a tab
        requestAndStartPlayback();

        // close some other tab, playback should keep going
        MockTab newTab = mTabModelSelector.addMockTab();
        newTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));
        mController.getTabModelTabObserverforTests()
                .willCloseTabs(List.of(newTab), /* isAllTabs= */ false, /* allowUndo= */ false);

        verify(mPlayerCoordinator, never()).dismissPlayers();
        verify(mPlayback, never()).release();

        // now close the playing tab
        mController.getTabModelTabObserverforTests()
                .willCloseTabs(List.of(mTab), /* isAllTabs= */ false, /* allowUndo= */ false);

        verify(mPlayerCoordinator).dismissPlayers();
        verify(mPlayback).release();
    }

    @Test
    public void testClosingTab_errorUiDismissed() {
        // start a playback with an error
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        mPlaybackCallbackCaptor.getValue().onFailure(new Exception("Very bad error"));
        resolvePromises();

        // Close this tab
        mController.getTabModelTabObserverforTests()
                .willCloseTabs(List.of(mTab), /* isAllTabs= */ false, /* allowUndo= */ false);

        // No playback but error UI should get dismissed
        verify(mPlayerCoordinator).dismissPlayers();
    }

    // Helper function for checkReadabilityOnPageLoad_URLnotReadAloudSupported() to check
    // the provided url is recognized as unreadable
    private void checkURLNotReadAloudSupported(GURL url) {
        mTab.setGurlOverrideForTesting(url);

        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, never())
                .isPageReadable(
                        Mockito.anyString(),
                        Mockito.any(ReadAloudReadabilityHooks.ReadabilityCallback.class));
    }

    @Test
    public void checkReadabilityOnPageLoad_URLnotReadAloudSupported() {
        reset(mHooksImpl);
        checkURLNotReadAloudSupported(new GURL("invalid"));
        checkURLNotReadAloudSupported(GURL.emptyGURL());
        checkURLNotReadAloudSupported(new GURL("chrome://history/"));
        checkURLNotReadAloudSupported(new GURL("about:blank"));
        checkURLNotReadAloudSupported(new GURL("https://www.google.com/search?q=weather"));
        checkURLNotReadAloudSupported(new GURL("https://myaccount.google.com/"));
        checkURLNotReadAloudSupported(new GURL("https://myactivity.google.com/"));
    }

    @Test
    public void checkReadability_TabError() {
        TabTestUtils.setIsShowingErrorPage(mTab, true);
        assertFalse(mController.isReadable(mTab));
        verify(mHooksImpl, never())
                .isPageReadable(
                        Mockito.anyString(),
                        Mockito.any(ReadAloudReadabilityHooks.ReadabilityPerModeCallback.class));
    }

    @Test
    public void checkReadability_success() {
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        assertFalse(mController.isReadable(mTab));

        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));
        assertTrue(mController.isReadable(mTab));
        assertFalse(mController.timepointsSupported(mTab, PlaybackMode.CLASSIC));

        // now check that the second time the same url loads we don't resend a request
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(1))
                .isPageReadable(
                        Mockito.anyString(),
                        Mockito.any(ReadAloudReadabilityHooks.ReadabilityPerModeCallback.class));
    }

    @Test
    public void checkReadability_noMSBB() {
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        assertFalse(mController.isReadable(mTab));

        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));
        UnifiedConsentServiceBridge.setUrlKeyedAnonymizedDataCollectionEnabled(false);
        assertFalse(mController.isReadable(mTab));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testCheckReadability_nativeEnabled() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);

        mController.maybeCheckReadability(mTab);

        verify(mNativeBridgeNatives).checkReadability(any(), eq(sTestGURL));
        verify(mHooksImpl, never())
                .isPageReadable(
                        anyString(),
                        any(ReadAloudReadabilityHooks.ReadabilityPerModeCallback.class));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testCheckReadability_nativeBridgeNotInitialized_doesNotQueuePendingRequest() {
        when(mNativeBridgeNatives.init(any(), any())).thenReturn(null);
        mController.onProfileAvailable(mMockProfile);

        // When the native bridge is uninitialized (pointer == null), checkReadability should not be
        // called and the URL hash should not be stuck in mPendingRequests.
        mController.maybeCheckReadability(mTab);
        verify(mNativeBridgeNatives, never()).checkReadability(any(), any());

        // Re-initializing with a valid native bridge pointer should now allow the request through.
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);
        mController.maybeCheckReadability(mTab);
        verify(mNativeBridgeNatives).checkReadability(any(), eq(sTestGURL));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testOnReadabilityResult_nativeEnabled() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);

        assertFalse(mController.isReadable(mTab));

        mController.onReadabilityResult(sTestGURL, true);

        assertTrue(mController.isReadable(mTab));
        assertEquals(PlaybackMode.CLASSIC, mController.getModeToPlay(mTab));
    }

    @Test
    public void testReadabilityInfo_withOverviewUnsupported_keepsClassicResult() {
        ReadAloudController.ReadabilityInfo info =
                new ReadAloudController.ReadabilityInfo(
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(
                                        /* readable= */ true, /* supportsHighlighting= */ false),
                                PlaybackMode.OVERVIEW,
                                new ReadAloudReadabilityHooks.ReadabilityResult(
                                        /* readable= */ true, /* supportsHighlighting= */ true)),
                        /* responseTimestamp= */ 1234L);

        ReadAloudController.ReadabilityInfo result = info.withOverviewUnsupported();

        assertTrue(result.isReadable(PlaybackMode.CLASSIC));
        assertFalse(result.getTimepointsSupported(PlaybackMode.CLASSIC));
        assertFalse(result.isReadable(PlaybackMode.OVERVIEW));
        assertEquals(1234L, result.getResponseTime());
    }

    @Test
    @EnableFeatures({
        ReadAloudFeatures.READ_ALOUD_NATIVE,
        ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS
    })
    public void testOnPlaybackError_nativeOverview_fallsBackToClassic() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("en");
        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.OVERVIEW.getValue());
        mController.onReadabilityResult(sTestGURL, true);

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mNativeBridgeNatives).setPlaybackMode(any(), eq(PlaybackMode.OVERVIEW.getValue()));
        Runnable readabilityListener = Mockito.mock(Runnable.class);
        mController.addReadabilityUpdateListener(readabilityListener);

        // AI Playback fails on this page (e.g. overview generation failed). Native reports STOPPED
        // before the error (ReadAloudService::HandlePlaybackError).
        mController.onPlaybackStateChanged(PlaybackListener.State.STOPPED);
        mController.onPlaybackError("Overview generation failed");
        resolvePromises();

        // Overview is marked unsupported for this page in the readability cache, Classic is not,
        // and readability listeners are notified.
        ReadAloudController.ReadabilityInfo cachedInfo = mController.getReadabilityInfoForTab(mTab);
        assertNotNull(cachedInfo);
        assertFalse(cachedInfo.isReadable(PlaybackMode.OVERVIEW));
        assertTrue(cachedInfo.isReadable(PlaybackMode.CLASSIC));
        verify(readabilityListener, atLeastOnce()).run();

        // Falls back to Standard Playback and starts playing instead of showing an error.
        verify(mNativeBridgeNatives).setPlaybackMode(any(), eq(PlaybackMode.CLASSIC.getValue()));
        verify(mPlayerCoordinator, times(2))
                .playbackReady(
                        any(NativePlayback.class), eq(PlaybackListener.State.PLAYBACK_CREATION));
        verify(mPlayerCoordinator, never()).playbackFailed();
        // The user's preferred playback mode is left unchanged.
        verify(mPrefService, never()).setInteger(eq("readaloud.playback_mode"), anyInt());
    }

    @Test
    @EnableFeatures({
        ReadAloudFeatures.READ_ALOUD_NATIVE,
        ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS
    })
    public void testOnPlaybackError_classicFallbackFails_showsError() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("en");
        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.OVERVIEW.getValue());
        mController.onReadabilityResult(sTestGURL, true);

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        mController.onPlaybackError("Overview generation failed");
        resolvePromises();

        // The Classic fallback also fails: show the error, no further retries.
        mController.onPlaybackError("Distillation failed");
        resolvePromises();

        verify(mPlayerCoordinator, times(1)).playbackFailed();
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testOnPlaybackError_nativeClassic_doesNotFallBack_showsError() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);
        mController.onReadabilityResult(sTestGURL, true);

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        mController.onPlaybackError("Distillation failed");
        resolvePromises();

        verify(mPlayerCoordinator).playbackFailed();
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testIsReadable_nativeEnabled_languageUnsupported() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);
        mController.onReadabilityResult(sTestGURL, true);
        assertFalse(mController.isReadable(null));

        mFakeTranslateBridge.setCurrentLanguage("en");
        assertTrue(mController.isReadable(mTab));

        // No voices are available for "ko", so entry points should be hidden.
        mFakeTranslateBridge.setCurrentLanguage("ko");
        assertFalse(mController.isReadable(mTab));
        assertEquals(PlaybackMode.UNSPECIFIED, mController.getModeToPlay(mTab));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testIsReadable_nativeEnabled_unsupportedLanguageTranslatedToSupported() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);
        mController.onReadabilityResult(sTestGURL, true);

        mFakeTranslateBridge.setCurrentLanguage("ko");
        assertFalse(mController.isReadable(mTab));

        // Translating the page to a supported language should show entry points.
        mFakeTranslateBridge.setCurrentLanguage("en");
        assertTrue(mController.isReadable(mTab));
        assertEquals(PlaybackMode.CLASSIC, mController.getModeToPlay(mTab));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testOnVoicesAvailable_nativeEnabled_notifiesReadabilityListeners() {
        Runnable listener = Mockito.mock(Runnable.class);
        mController.addReadabilityUpdateListener(listener);

        mController.onVoicesAvailable(
                new String[] {"voiceA"},
                new String[] {"Ruby"},
                new String[] {"en"},
                new String[] {"US"},
                new int[] {PlaybackVoice.Pitch.MID},
                new int[] {PlaybackVoice.Tone.WARM});

        verify(listener).run();
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testIsReadable_nativeEnabled_hebrewMappedToVoiceCatalogCode() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);
        mController.onVoicesAvailable(
                new String[] {"voiceA"},
                new String[] {"Ruby"},
                new String[] {"iw"},
                new String[] {"IL"},
                new int[] {PlaybackVoice.Pitch.MID},
                new int[] {PlaybackVoice.Tone.WARM});
        mController.onReadabilityResult(sTestGURL, true);

        // TranslateBridge reports "he", but the voice catalog uses "iw".
        mFakeTranslateBridge.setCurrentLanguage("he");
        assertTrue(mController.isReadable(mTab));

        mFakeTranslateBridge.setCurrentLanguage("he-IL");
        assertTrue(mController.isReadable(mTab));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testIsReadable_nativeEnabled_voicesArriveAfterReadability() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);
        // Start with an empty voice catalog.
        mController.onVoicesAvailable(
                new String[] {},
                new String[] {},
                new String[] {},
                new String[] {},
                new int[] {},
                new int[] {});
        mFakeTranslateBridge.setCurrentLanguage("en");
        mController.onReadabilityResult(sTestGURL, true);
        assertFalse(mController.isReadable(mTab));

        Runnable listener = Mockito.mock(Runnable.class);
        mController.addReadabilityUpdateListener(listener);
        mController.onVoicesAvailable(
                new String[] {"voiceA"},
                new String[] {"Ruby"},
                new String[] {"en"},
                new String[] {"US"},
                new int[] {PlaybackVoice.Pitch.MID},
                new int[] {PlaybackVoice.Tone.WARM});

        verify(listener).run();
        assertTrue(mController.isReadable(mTab));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testIsAllowed_nativeEnabled() {
        UnifiedConsentServiceBridge.setUrlKeyedAnonymizedDataCollectionEnabled(false);
        assertTrue(ReadAloudFeatures.isAllowed(mMockProfile));

        when(mMockProfile.isOffTheRecord()).thenReturn(true);
        assertFalse(ReadAloudFeatures.isAllowed(mMockProfile));

        when(mMockProfile.isOffTheRecord()).thenReturn(false);
        when(mPrefService.getBoolean(Pref.LISTEN_TO_THIS_PAGE_ENABLED)).thenReturn(false);
        assertFalse(ReadAloudFeatures.isAllowed(mMockProfile));
    }

    @Test
    public void checkReadability_onlyOnePendingRequest() {
        mController.maybeCheckReadability(mTab);
        mController.maybeCheckReadability(mTab);
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(1)).isPageReadable(Mockito.anyString(), mCallbackCaptor.capture());
    }

    @Test
    public void checkReadability_notReadable_resultExpired() {
        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        assertFalse(mController.isReadable(mTab));

        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(false, false)));
        assertFalse(mController.isReadable(mTab));

        // check 1hr1s later for the same url, we should return false and request readability again
        mClock.advanceCurrentTimeMillis(1 * 60 * 60 * 1000 + 1000);

        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(2))
                .isPageReadable(
                        Mockito.anyString(),
                        Mockito.any(ReadAloudReadabilityHooks.ReadabilityPerModeCallback.class));
    }

    @Test
    public void checkReadability_readable_resultExpired() {
        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        assertFalse(mController.isReadable(mTab));

        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));
        assertTrue(mController.isReadable(mTab));

        // check 1hr1s later for the same url, we should remove the record, return false and request
        // readability again
        mClock.advanceCurrentTimeMillis(1 * 60 * 60 * 1000 + 1000);

        assertFalse(mController.isReadable(mTab));
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(2))
                .isPageReadable(
                        Mockito.anyString(),
                        Mockito.any(ReadAloudReadabilityHooks.ReadabilityPerModeCallback.class));
    }

    @Test
    public void checkReadability_failure() {
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        assertFalse(mController.isReadable(mTab));

        mCallbackCaptor
                .getValue()
                .onFailure(sTestGURL.getSpec(), new Throwable("Something went wrong"));
        assertFalse(mController.isReadable(mTab));
        assertFalse(mController.timepointsSupported(mTab, PlaybackMode.CLASSIC));

        // now check that the second time the same url loads we will resend a request
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(2))
                .isPageReadable(
                        Mockito.anyString(),
                        Mockito.any(ReadAloudReadabilityHooks.ReadabilityPerModeCallback.class));
    }

    @Test
    public void checkReadability_emptyURL() {
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        boolean failed = false;
        try {
            mCallbackCaptor
                    .getValue()
                    .onSuccess(
                            "",
                            ImmutableMap.of(
                                    PlaybackMode.CLASSIC,
                                    new ReadAloudReadabilityHooks.ReadabilityResult(true, true)));
        } catch (AssertionError e) {
            failed = true;
        }
        assertTrue(failed);
    }

    @Test
    public void checkReadability_offline() {
        DeviceConditions.setForTesting(
                new DeviceConditions(
                        false, 0, ConnectionType.CONNECTION_NONE, false, false, false));
        assertFalse(mController.isReadable(mTab));
    }

    @Test
    public void testNetworkConnectionTypeChangedNotifiesReadabilityChanged() {
        Runnable runnable = Mockito.mock(Runnable.class);
        mController.addReadabilityUpdateListener(runnable);

        mController.onConnectionTypeChanged(0);
        verify(runnable, times(1)).run();
    }

    @Test
    public void isReadable_cacheSharedBetweenInstances() {
        // Check readability
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        assertFalse(mController.isReadable(mTab));

        // The page is readable, result should be cached.
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));
        assertTrue(mController.isReadable(mTab));
        assertFalse(mController.timepointsSupported(mTab, PlaybackMode.CLASSIC));

        // A second newly created controller should know that the page is readable.
        mController2 = createController();
        assertTrue(mController2.isReadable(mTab));
        assertFalse(mController2.timepointsSupported(mTab, PlaybackMode.CLASSIC));

        // The second controller should not send requests to check the same URL's readability.
        mController2.maybeCheckReadability(mTab);
        // Still only one call.
        verify(mHooksImpl, times(1))
                .isPageReadable(
                        Mockito.anyString(),
                        Mockito.any(ReadAloudReadabilityHooks.ReadabilityPerModeCallback.class));
    }

    @Test
    public void isReadable_languageSupported() {
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());

        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));
        assertTrue(mController.isReadable(mTab));

        // check that URL is supported when the language is set to a supported language
        mFakeTranslateBridge.setCurrentLanguage("en");
        assertTrue(mController.isReadable(mTab));
    }

    @Test
    public void isReadable_resultExpired() {
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl).isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());

        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));
        assertTrue(mController.isReadable(mTab));

        // advance by 1hr
        mClock.advanceCurrentTimeMillis(1 * 60 * 60 * 1000);
        assertTrue(mController.isReadable(mTab));

        // advance by 1s - we're past the 1h limit, the record should be deleted
        mClock.advanceCurrentTimeMillis(1000);
        assertFalse(mController.isReadable(mTab));
        // make sure readability isn't called again
        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
    }

    @Test
    public void isReadable_languageUnsupported() {
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());

        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));
        assertTrue(mController.isReadable(mTab));

        // check that URL isn't supported when the language is set to an unsupported language
        mFakeTranslateBridge.setCurrentLanguage("zz");
        assertFalse(mController.isReadable(mTab));
    }

    @Test
    public void isReadable_hebrewLanguageCodeMappedToIw() {
        when(mHooksImpl.getCompatibleLanguages())
                .thenReturn(new HashSet<>(Arrays.asList("en", "iw")));
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());

        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));

        mFakeTranslateBridge.setCurrentLanguage("he");
        assertTrue(mController.isReadable(mTab));
        assertEquals(PlaybackMode.CLASSIC, mController.getModeToPlay(mTab));

        mFakeTranslateBridge.setCurrentLanguage("he-IL");
        assertTrue(mController.isReadable(mTab));
        assertEquals(PlaybackMode.CLASSIC, mController.getModeToPlay(mTab));
    }

    @Test
    public void testIsReadable_errorCases() {
        assertFalse(mController.isReadable(null));

        when(mTab.getUrl()).thenReturn(null);
        assertFalse(mController.isReadable(mTab));

        when(mTab.getUrl()).thenReturn(sTestGURL);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        doReturn(false).when(mMockProfile).isNativeInitialized();
        assertFalse(mController.isReadable(mTab));

        when(mTab.getUrl()).thenReturn(sTestGURL);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        doReturn(true).when(mMockProfile).isNativeInitialized();
        doReturn(true).when(mTab).isNativePage();
        doReturn(mNativePage).when(mTab).getNativePage();
        doReturn(true).when(mNativePage).isPdf();
        assertFalse(mController.isReadable(mTab));
    }

    @Test
    public void testReactingtoMSBBChange() {
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());

        // Disable MSBB. Sending requests to Google servers no longer allowed but using
        // previous results is ok.
        UnifiedConsentServiceBridge.setUrlKeyedAnonymizedDataCollectionEnabled(false);
        mTab.setGurlOverrideForTesting(JUnitTestGURLs.GOOGLE_URL_CAT);
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(1))
                .isPageReadable(
                        Mockito.anyString(),
                        Mockito.any(ReadAloudReadabilityHooks.ReadabilityPerModeCallback.class));
    }

    @Test
    public void testPlayTab() {
        requestAndStartPlayback();
        verify(mPlayerCoordinator).addObserver(mController);

        // test that previous playback is released when another playback is called
        MockTab newTab = mTabModelSelector.addMockTab();
        newTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));
        newTab.setWebContentsOverrideForTesting(mWebContents);
        mController.playTab(newTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlayback, times(1)).release();
    }

    @Test
    public void testPlayTab_WithGlicActive_Confirm() {
        GlicEnabling.setEnabledForTesting(true);
        when(mActorUiTabController.isActorActive()).thenReturn(true);
        when(mActorUiTabController.showTaskAbortConfirmationDialog(any()))
                .thenAnswer(
                        invocation -> {
                            Callback<Boolean> callback = invocation.getArgument(0);
                            callback.onResult(true);
                            return true;
                        });

        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mActorUiTabController).showTaskAbortConfirmationDialog(any());
        verify(mPlaybackHooks).createPlayback(any(), any());
    }

    @Test
    public void testPlayTab_WithGlicActive_Cancel() {
        GlicEnabling.setEnabledForTesting(true);
        when(mActorUiTabController.isActorActive()).thenReturn(true);
        when(mActorUiTabController.showTaskAbortConfirmationDialog(any())).thenReturn(true);

        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mActorUiTabController).showTaskAbortConfirmationDialog(any());
        verify(mPlaybackHooks, never()).createPlayback(any(), any());
    }

    @Test
    public void testPlayTab_WithGlicActive_Confirm_AfterDestroy() {
        GlicEnabling.setEnabledForTesting(true);
        // Setup: Mock active Glic task and capture dialogue confirm callback
        when(mActorUiTabController.isActorActive()).thenReturn(true);
        when(mActorUiTabController.showTaskAbortConfirmationDialog(mGlicCallbackCaptor.capture()))
                .thenReturn(true);

        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        // Action 1: Call playTab to show the prompt and capture the callback
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // Action 2: Destroy the controller simulating background tab closing
        mController.destroy();

        // Action 3: Trigger the captured callback simulating clicking Confirm on stale prompt
        // dialog
        mGlicCallbackCaptor.getValue().onResult(true);
        resolvePromises();

        // Verification: Assert showTaskAbortConfirmationDialog was called,
        // but verify createPlayback was NEVER called (proving the cancelable wrapper blocked
        // execution successfully after destroy).
        verify(mActorUiTabController).showTaskAbortConfirmationDialog(any());
        verify(mPlaybackHooks, never()).createPlayback(any(), any());
    }

    @Test
    public void testSendPositiveFeedback() {
        requestAndStartPlayback();

        mController.onPositiveFeedback();

        verify(mPlayback)
                .sendFeedback(
                        eq(FeedbackType.POSITIVE),
                        eq(NegativeFeedbackReason.OTHER),
                        Mockito.any(ReadAloudPlaybackHooks.SendFeedbackCallback.class));
    }

    @Test
    public void testSendNegativeFeedback() {
        requestAndStartPlayback();

        mController.onNegativeFeedback(NegativeFeedbackReason.OFFENSIVE);

        verify(mPlayback)
                .sendFeedback(
                        eq(FeedbackType.NEGATIVE),
                        eq(NegativeFeedbackReason.OFFENSIVE),
                        Mockito.any(ReadAloudPlaybackHooks.SendFeedbackCallback.class));
    }

    @Test
    public void testPlayTab_playerClosedDuringLoad() {
        // start a playback with an error
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        mController.onRequestClosePlayers();

        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        resolvePromises();

        verify(mPlayerCoordinator, never())
                .playbackReady(eq(mPlayback), eq(PlaybackListener.State.PLAYING));
    }

    @Test
    public void testKeepScreenOnFlag() {
        // default - don't keep the screen on
        int flags = mActivity.getWindow().getAttributes().flags;
        assertTrue((flags & WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) == 0);

        // play tab
        requestAndStartPlayback();
        verify(mPlayback).addListener(mPlaybackListenerCaptor.capture());
        // update playback data so it isn't null
        var data = Mockito.mock(PlaybackListener.PlaybackData.class);
        doReturn(PlaybackListener.State.PLAYING).when(data).state();
        mPlaybackListenerCaptor.getValue().onPlaybackDataChanged(data);

        // keep the screen on while something is playing
        flags = mActivity.getWindow().getAttributes().flags;
        assertTrue((flags & WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) != 0);

        doReturn(PlaybackListener.State.BUFFERING).when(data).state();
        mPlaybackListenerCaptor.getValue().onPlaybackDataChanged(data);

        // don't keep the screen on if paused/stopped/buffering
        flags = mActivity.getWindow().getAttributes().flags;
        assertTrue((flags & WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) == 0);

        doReturn(PlaybackListener.State.PLAYING).when(data).state();
        mPlaybackListenerCaptor.getValue().onPlaybackDataChanged(data);
        // playing again - keep the screen on
        flags = mActivity.getWindow().getAttributes().flags;
        assertTrue((flags & WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) != 0);

        mController.maybeStopPlayback(
                mTab, ReadAloudMetrics.ReasonForStoppingPlayback.NEW_PLAYBACK_REQUEST);

        // playback stopped, clear the flag, don't keep the screen on
        flags = mActivity.getWindow().getAttributes().flags;
        assertTrue((flags & WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) == 0);
    }

    @Test
    public void testPlayTab_sendsVoiceList() {
        mFakeTranslateBridge.setCurrentLanguage("en");
        doReturn(
                        List.of(
                                new PlaybackVoice("en", "voiceA"),
                                new PlaybackVoice("es", "voiceB"),
                                new PlaybackVoice("fr", "voiceC")))
                .when(mPlaybackHooks)
                .getPlaybackVoiceList(any());
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks, times(1)).initVoices();
        verify(mPlaybackHooks, times(1)).createPlayback(mPlaybackArgsCaptor.capture(), any());

        List<PlaybackVoice> voices = mPlaybackArgsCaptor.getValue().getVoices();
        assertNotNull(voices);
        assertEquals(3, voices.size());
        assertEquals("en", voices.get(0).getLanguage());
        assertEquals("voiceA", voices.get(0).getVoiceId());
        assertEquals("es", voices.get(1).getLanguage());
        assertEquals("voiceB", voices.get(1).getVoiceId());
        assertEquals("fr", voices.get(2).getLanguage());
        assertEquals("voiceC", voices.get(2).getVoiceId());
    }

    @Test
    public void testPlayTab_EmptyUrl() {
        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL(""));
        boolean failed = false;
        try {
            mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        } catch (AssertionError e) {
            failed = true;
        }
        assertTrue(failed);
    }

    @Test
    public void testPlayTab_tabNavigatesBeforePlaybackCreated() {
        // Hold extractDateModified() pending so the tab can navigate during async startup.
        Promise<Long> dateModifiedPromise = new Promise<>();
        when(mExtractor.getDateModified(any())).thenReturn(dateModifiedPromise);
        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // Tab navigates to a different page before playback is created.
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));
        dateModifiedPromise.fulfill(1234567123456L);
        resolvePromises();

        // Nothing else is playing, so the player is dismissed rather than shown in an error state.
        verify(mPlaybackHooks, never()).createPlayback(any(), any());
        verify(mPlayerCoordinator).dismissPlayers();
        verify(mPlayerCoordinator, never()).playbackFailed();
    }

    @Test
    public void testPlayTab_fragmentChangeBeforePlaybackCreated() {
        Promise<Long> dateModifiedPromise = new Promise<>();
        when(mExtractor.getDateModified(any())).thenReturn(dateModifiedPromise);
        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // A same-page fragment change is not a different page; playback should still start.
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google#History"));
        dateModifiedPromise.fulfill(1234567123456L);
        resolvePromises();

        verify(mPlaybackHooks, times(1)).createPlayback(any(), any());
        verify(mPlayerCoordinator, never()).playbackFailed();
    }

    @Test
    public void testPlayTab_otherTabNavigatesBeforePlaybackCreated_keepsActivePlayback() {
        // Tab A is playing.
        requestAndStartPlayback();
        resetPlaybackMocks();

        // Request playback for tab B and hold extractDateModified() pending.
        Promise<Long> dateModifiedPromise = new Promise<>();
        when(mExtractor.getDateModified(any())).thenReturn(dateModifiedPromise);
        MockTab newTab = mTabModelSelector.addMockTab();
        newTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));
        newTab.setWebContentsOverrideForTesting(mWebContents);
        mController.playTab(newTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // Tab B navigates before its playback is created.
        newTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Waymo"));
        dateModifiedPromise.fulfill(1234567123456L);
        resolvePromises();

        // Tab A's playback and the player it owns must be left untouched.
        verify(mPlayback, never()).release();
        verify(mPlaybackHooks, never()).createPlayback(any(), any());
        verify(mPlayerCoordinator, never()).dismissPlayers();
        verify(mPlayerCoordinator, never()).playbackFailed();
    }

    @Test
    public void testPlayTab_foregroundStateForPreviousPage_startsNewPlayback() {
        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));
        var data = Mockito.mock(PlaybackData.class);
        doReturn(5).when(data).paragraphIndex();
        mController.setStateToRestoreOnBringingToForegroundForTests(
                new ReadAloudController.RestoreState(mController, mTab, data, false, 0L));

        // The tab navigates while the saved state is pending (e.g. Chrome was in the background).
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));

        // An explicit request for the current page starts a new playback instead of failing to
        // restore the old one.
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks, times(1)).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals(
                "https://en.wikipedia.org/wiki/Alphabet_Inc.",
                mPlaybackArgsCaptor.getValue().getSource());
        verify(mPlayerCoordinator, never()).dismissPlayers();
        verify(mPlayerCoordinator, never()).playbackFailed();
    }

    @Test
    public void testPlayTranslatedTab_tabLanguageEmpty() {
        Locale.setDefault(FR_FR);

        mFakeTranslateBridge.setIsPageTranslated(true);
        mFakeTranslateBridge.setCurrentLanguage("");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // Without translate bridge reporting a language for the page, fall back to the system
        // language.
        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals("fr", mPlaybackArgsCaptor.getValue().getLanguage());
    }

    @Test
    public void testPlayTranslatedTab_unsupportedLanguage() {
        doReturn(List.of()).when(mPlaybackHooks).getVoicesFor(anyString());
        mFakeTranslateBridge.setCurrentLanguage("zz-ZZ");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks, never()).createPlayback(mPlaybackArgsCaptor.capture(), any());
        verify(mPlayerCoordinator).playbackFailed();
    }

    @Test
    public void testPlayTranslatedTab_tabLanguageUnd() {
        Locale.setDefault(FR_FR);

        mFakeTranslateBridge.setIsPageTranslated(true);
        mFakeTranslateBridge.setCurrentLanguage("und");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // Without translate bridge reporting a language for the page, fall back to the system
        // language.
        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals("fr", mPlaybackArgsCaptor.getValue().getLanguage());
    }

    @Test
    public void testPlayTranslatedTab_legacy_tabLanguageUnd_doesNotFallBackToHtmlLanguage() {
        Locale.setDefault(Locale.US);

        mFakeTranslateBridge.setIsPageTranslated(true);
        mFakeTranslateBridge.setCurrentLanguage("und");
        mFakeTranslateBridge.setHtmlLanguage("es");
        mTab.setGurlOverrideForTesting(new GURL("https://es.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // On legacy Read Aloud, HTML language fallback is disabled to avoid entry point
        // regressions, so "und" falls back to the device locale.
        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals("en", mPlaybackArgsCaptor.getValue().getLanguage());
    }

    @Test
    public void testGetLanguageForNewPlayback_legacyUndDoesNotFallBackToHtmlLanguage() {
        Locale.setDefault(Locale.forLanguageTag("fr-FR"));

        mFakeTranslateBridge.setCurrentLanguage("und");
        mFakeTranslateBridge.setHtmlLanguage("es");

        assertEquals("fr", mController.getLanguageForNewPlayback(mTab));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testGetLanguageForNewPlayback_undFallsBackToHtmlLanguage() {
        Locale.setDefault(Locale.US);

        mFakeTranslateBridge.setCurrentLanguage("und");
        mFakeTranslateBridge.setHtmlLanguage("es");

        assertEquals("es", mController.getLanguageForNewPlayback(mTab));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testGetLanguageForNewPlayback_undWithEnglishHtmlLanguageFallsBackToDeviceLocale() {
        Locale.setDefault(Locale.forLanguageTag("pl-PL"));

        mFakeTranslateBridge.setCurrentLanguage("und");
        mFakeTranslateBridge.setHtmlLanguage("en-US");

        assertEquals("pl", mController.getLanguageForNewPlayback(mTab));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testGetLanguageForNewPlayback_undNormalizesHtmlLanguage() {
        Locale.setDefault(Locale.US);

        mFakeTranslateBridge.setCurrentLanguage("und");
        mFakeTranslateBridge.setHtmlLanguage(" ES_mx ");

        assertEquals("es", mController.getLanguageForNewPlayback(mTab));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void
            testGetLanguageForNewPlayback_undWithMalformedHtmlLanguageFallsBackToDeviceLocale() {
        Locale.setDefault(Locale.forLanguageTag("fr-FR"));
        mFakeTranslateBridge.setCurrentLanguage("und");

        for (String malformed : new String[] {"-", "_", "-es"}) {
            mFakeTranslateBridge.setHtmlLanguage(malformed);
            assertEquals("fr", mController.getLanguageForNewPlayback(mTab));
        }
    }

    @Test
    public void testPlayUntranslatedTab() {
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("fr");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // If page isn't translated, don't send a language and instead let the server decide the
        // language.
        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals(null, mPlaybackArgsCaptor.getValue().getLanguage());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    @SuppressWarnings("unchecked") // Mockito.reset varargs of generic Callback type.
    public void testPlaybackModeSelectionEnabledUpdated() {
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("en");

        when(mMetadata.playbackMode()).thenReturn(PlaybackMode.OVERVIEW);

        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.OVERVIEW.getValue());
        String testUrl = "https://en.wikipedia.org/wiki/Google";
        mTab.setGurlOverrideForTesting(new GURL(testUrl));

        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(
                        eq("https://en.wikipedia.org/wiki/Google"), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        testUrl,
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false),
                                PlaybackMode.OVERVIEW,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));

        NonNullObservableSupplier<PlaybackModeSelectionEnablementStatus> observable =
                mController.getPlaybackModeSelectionEnabled();
        observable.addSyncObserverAndPostIfNonNull(mPlaybackModeSelectionEnabledCallback);

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());

        reset(mPlaybackModeSelectionEnabledCallback);

        onPlaybackSuccess(mPlayback);
        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals(
                ImmutableList.of(PlaybackMode.OVERVIEW, PlaybackMode.CLASSIC),
                mPlaybackArgsCaptor.getValue().getPlaybackModes());
        assertEquals(PlaybackMode.OVERVIEW, mPlaybackArgsCaptor.getValue().getPlaybackMode());

        verify(mPlaybackModeSelectionEnabledCallback)
                .onResult(eq(PlaybackModeSelectionEnablementStatus.MODE_SELECTION_ENABLED));
    }

    @Test
    @DisableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    @SuppressWarnings("unchecked") // Mockito.reset varargs of generic Callback type.
    public void testPlaybackModeSelectionEnabledUpdated_disabledThroughFlag() {
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("en");

        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.OVERVIEW.getValue());
        String testUrl = "https://en.wikipedia.org/wiki/Google";
        mTab.setGurlOverrideForTesting(new GURL(testUrl));

        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(
                        eq("https://en.wikipedia.org/wiki/Google"), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        testUrl,
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false),
                                PlaybackMode.OVERVIEW,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));

        NonNullObservableSupplier<PlaybackModeSelectionEnablementStatus> observable =
                mController.getPlaybackModeSelectionEnabled();
        observable.addSyncObserverAndPostIfNonNull(mPlaybackModeSelectionEnabledCallback);

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());

        reset(mPlaybackModeSelectionEnabledCallback);

        onPlaybackSuccess(mPlayback);
        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals(
                ImmutableList.of(PlaybackMode.CLASSIC),
                mPlaybackArgsCaptor.getValue().getPlaybackModes());
        assertEquals(PlaybackMode.CLASSIC, mPlaybackArgsCaptor.getValue().getPlaybackMode());

        // We cannot assert that there's an update for FEATURE_DISABLED because that's the initial
        // value
        // of the observable
        // and it doesn't really change.
        // Instead, we assert that the state isn't enabled.
        verify(mPlaybackModeSelectionEnabledCallback, never())
                .onResult(eq(PlaybackModeSelectionEnablementStatus.MODE_SELECTION_ENABLED));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    @SuppressWarnings("unchecked") // Mockito.reset varargs of generic Callback type.
    public void testPlaybackModeSelectionEnabledUpdated_disabledThroughLanguage() {
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("fr");

        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.OVERVIEW.getValue());
        String testUrl = "https://en.wikipedia.org/wiki/Google";
        mTab.setGurlOverrideForTesting(new GURL(testUrl));

        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(
                        eq("https://en.wikipedia.org/wiki/Google"), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        testUrl,
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false),
                                PlaybackMode.OVERVIEW,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));

        NonNullObservableSupplier<PlaybackModeSelectionEnablementStatus> observable =
                mController.getPlaybackModeSelectionEnabled();
        observable.addSyncObserverAndPostIfNonNull(mPlaybackModeSelectionEnabledCallback);

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());

        reset(mPlaybackModeSelectionEnabledCallback);

        onPlaybackSuccess(mPlayback);
        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals(
                ImmutableList.of(PlaybackMode.CLASSIC),
                mPlaybackArgsCaptor.getValue().getPlaybackModes());
        assertEquals(PlaybackMode.CLASSIC, mPlaybackArgsCaptor.getValue().getPlaybackMode());

        verify(mPlaybackModeSelectionEnabledCallback)
                .onResult(
                        eq(
                                PlaybackModeSelectionEnablementStatus
                                        .MODE_SELECTION_DISABLED_AO_UNAVAILABLE));

        verify(mPlaybackModeSelectionEnabledCallback, never())
                .onResult(eq(PlaybackModeSelectionEnablementStatus.MODE_SELECTION_ENABLED));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    @SuppressWarnings("unchecked") // Mockito.reset varargs of generic Callback type.
    public void testPlaybackModeSelectionEnabledUpdated_disabledThroughFallbackToClassic() {
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("en");
        // Actual playback mode is classic.
        when(mMetadata.playbackMode()).thenReturn(PlaybackMode.CLASSIC);

        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.OVERVIEW.getValue());

        String testUrl = "https://en.wikipedia.org/wiki/Google";
        mTab.setGurlOverrideForTesting(new GURL(testUrl));

        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(
                        eq("https://en.wikipedia.org/wiki/Google"), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        testUrl,
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false),
                                PlaybackMode.OVERVIEW,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));

        NonNullObservableSupplier<PlaybackModeSelectionEnablementStatus> observable =
                mController.getPlaybackModeSelectionEnabled();
        observable.addSyncObserverAndPostIfNonNull(mPlaybackModeSelectionEnabledCallback);

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());

        reset(mPlaybackModeSelectionEnabledCallback);

        onPlaybackSuccess(mPlayback);

        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals(
                ImmutableList.of(PlaybackMode.OVERVIEW, PlaybackMode.CLASSIC),
                mPlaybackArgsCaptor.getValue().getPlaybackModes());

        verify(mPlaybackModeSelectionEnabledCallback)
                .onResult(
                        eq(
                                PlaybackModeSelectionEnablementStatus
                                        .MODE_SELECTION_DISABLED_AO_UNAVAILABLE));

        verify(mPlaybackModeSelectionEnabledCallback, never())
                .onResult(eq(PlaybackModeSelectionEnablementStatus.MODE_SELECTION_ENABLED));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    @SuppressWarnings("unchecked") // Mockito.reset varargs of generic Callback type.
    public void testPlaybackModeSelectionEnabledUpdated_disabledThroughFallbackToOverview() {
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("en");
        // Actual playback mode is overview.
        when(mMetadata.playbackMode()).thenReturn(PlaybackMode.OVERVIEW);

        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.CLASSIC.getValue());

        String testUrl = "https://en.wikipedia.org/wiki/Google";
        mTab.setGurlOverrideForTesting(new GURL(testUrl));

        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(
                        eq("https://en.wikipedia.org/wiki/Google"), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        testUrl,
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false),
                                PlaybackMode.OVERVIEW,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));

        NonNullObservableSupplier<PlaybackModeSelectionEnablementStatus> observable =
                mController.getPlaybackModeSelectionEnabled();
        observable.addSyncObserverAndPostIfNonNull(mPlaybackModeSelectionEnabledCallback);

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());

        reset(mPlaybackModeSelectionEnabledCallback);

        onPlaybackSuccess(mPlayback);

        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals(
                ImmutableList.of(PlaybackMode.CLASSIC, PlaybackMode.OVERVIEW),
                mPlaybackArgsCaptor.getValue().getPlaybackModes());

        verify(mPlaybackModeSelectionEnabledCallback)
                .onResult(
                        eq(
                                PlaybackModeSelectionEnablementStatus
                                        .MODE_SELECTION_DISABLED_CLASSIC_UNAVAILABLE));

        verify(mPlaybackModeSelectionEnabledCallback, never())
                .onResult(eq(PlaybackModeSelectionEnablementStatus.MODE_SELECTION_ENABLED));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    @SuppressWarnings("unchecked") // Mockito.reset varargs of generic Callback type.
    public void testPlaybackModeSelectionEnabledUpdated_disabledThroughClassicUnsupported() {
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("en");

        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.OVERVIEW.getValue());
        String testUrl = "https://en.wikipedia.org/wiki/Google";
        mTab.setGurlOverrideForTesting(new GURL(testUrl));

        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(
                        eq("https://en.wikipedia.org/wiki/Google"), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        testUrl,
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(false, false),
                                PlaybackMode.OVERVIEW,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));

        NonNullObservableSupplier<PlaybackModeSelectionEnablementStatus> observable =
                mController.getPlaybackModeSelectionEnabled();
        observable.addSyncObserverAndPostIfNonNull(mPlaybackModeSelectionEnabledCallback);

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());

        reset(mPlaybackModeSelectionEnabledCallback);

        onPlaybackSuccess(mPlayback);
        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals(
                ImmutableList.of(PlaybackMode.OVERVIEW),
                mPlaybackArgsCaptor.getValue().getPlaybackModes());
        assertEquals(PlaybackMode.OVERVIEW, mPlaybackArgsCaptor.getValue().getPlaybackMode());

        verify(mPlaybackModeSelectionEnabledCallback)
                .onResult(
                        eq(
                                PlaybackModeSelectionEnablementStatus
                                        .MODE_SELECTION_DISABLED_CLASSIC_UNAVAILABLE));

        verify(mPlaybackModeSelectionEnabledCallback, never())
                .onResult(eq(PlaybackModeSelectionEnablementStatus.MODE_SELECTION_ENABLED));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    public void testPlayTabInOverviewMode() {
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("en");
        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.OVERVIEW.getValue());
        String testUrl = "https://en.wikipedia.org/wiki/Google";
        mTab.setGurlOverrideForTesting(new GURL(testUrl));

        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(
                        eq("https://en.wikipedia.org/wiki/Google"), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        testUrl,
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false),
                                PlaybackMode.OVERVIEW,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals(
                ImmutableList.of(PlaybackMode.OVERVIEW, PlaybackMode.CLASSIC),
                mPlaybackArgsCaptor.getValue().getPlaybackModes());
        assertEquals(PlaybackMode.OVERVIEW, mPlaybackArgsCaptor.getValue().getPlaybackMode());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    public void testNonEnglishTabClassicIsUsed() {
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("fr");
        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.OVERVIEW.getValue());
        String testUrl = "https://en.wikipedia.org/wiki/Google";
        mTab.setGurlOverrideForTesting(new GURL(testUrl));

        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(
                        eq("https://en.wikipedia.org/wiki/Google"), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        testUrl,
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false),
                                PlaybackMode.OVERVIEW,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals(
                ImmutableList.of(PlaybackMode.CLASSIC),
                mPlaybackArgsCaptor.getValue().getPlaybackModes());
        assertEquals(PlaybackMode.CLASSIC, mPlaybackArgsCaptor.getValue().getPlaybackMode());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    public void testPreferenceUnspecifiedOverviewsDefault() {
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("en");
        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.UNSPECIFIED.getValue());
        String testUrl = "https://en.wikipedia.org/wiki/Google";
        mTab.setGurlOverrideForTesting(new GURL(testUrl));

        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(
                        eq("https://en.wikipedia.org/wiki/Google"), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        testUrl,
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false),
                                PlaybackMode.OVERVIEW,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals(
                ImmutableList.of(PlaybackMode.OVERVIEW, PlaybackMode.CLASSIC),
                mPlaybackArgsCaptor.getValue().getPlaybackModes());
        assertEquals(PlaybackMode.OVERVIEW, mPlaybackArgsCaptor.getValue().getPlaybackMode());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    public void testOverviewsUnreadableFallsbackToClassic() {
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("en");
        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.OVERVIEW.getValue());
        String testUrl = "https://en.wikipedia.org/wiki/Google";
        mTab.setGurlOverrideForTesting(new GURL(testUrl));

        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(
                        eq("https://en.wikipedia.org/wiki/Google"), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        testUrl,
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false),
                                PlaybackMode.OVERVIEW,
                                new ReadAloudReadabilityHooks.ReadabilityResult(false, false)));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks).createPlayback(mPlaybackArgsCaptor.capture(), any());
        assertEquals(
                ImmutableList.of(PlaybackMode.CLASSIC),
                mPlaybackArgsCaptor.getValue().getPlaybackModes());
        assertEquals(PlaybackMode.CLASSIC, mPlaybackArgsCaptor.getValue().getPlaybackMode());
    }

    @Test
    public void testVoicesMatchLanguage_pageTranslated() {
        // translated page should use chrome language
        var voiceEn = new PlaybackVoice("en", "asdf", "");
        var voiceFr = new PlaybackVoice("fr", "asdf", "");
        when(mMetadata.languageCode()).thenReturn("en");
        doReturn(List.of(voiceEn)).when(mPlaybackHooks).getVoicesFor(eq("en"));
        doReturn(List.of(voiceFr)).when(mPlaybackHooks).getVoicesFor(eq("fr"));
        doReturn(List.of(voiceEn, voiceFr)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        mFakeTranslateBridge.setIsPageTranslated(true);
        mFakeTranslateBridge.setCurrentLanguage("fr");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks)
                .createPlayback(mPlaybackArgsCaptor.capture(), mPlaybackCallbackCaptor.capture());
        assertEquals("fr", mPlaybackArgsCaptor.getValue().getLanguage());
        onPlaybackSuccess(mPlayback);
        // Page is in French, voice options should have voices for "fr"
        assertEquals(
                "fr", mController.getCurrentLanguageVoicesSupplier().get().get(0).getLanguage());
    }

    @Test
    public void testVoicesMatchLanguage_pageNotTranslated() {
        // non translated page should use server detected content language
        var voiceEn = new PlaybackVoice("en", "asdf", "");
        var voiceFr = new PlaybackVoice("fr", "asdf", "");
        doReturn(List.of(voiceEn)).when(mPlaybackHooks).getVoicesFor(eq("en"));
        doReturn(List.of(voiceFr)).when(mPlaybackHooks).getVoicesFor(eq("fr"));
        doReturn(List.of(voiceEn, voiceFr)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        when(mMetadata.languageCode()).thenReturn("en");
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("fr");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks)
                .createPlayback(mPlaybackArgsCaptor.capture(), mPlaybackCallbackCaptor.capture());
        assertEquals(null, mPlaybackArgsCaptor.getValue().getLanguage());
        onPlaybackSuccess(mPlayback);

        assertEquals(
                "en", mController.getCurrentLanguageVoicesSupplier().get().get(0).getLanguage());
    }

    @Test
    public void testFailureIfServerLanguageUnsupported() {
        // non translated page should use server detected content language
        var voiceEn = new PlaybackVoice("en", "asdf", "");
        var voiceFr = new PlaybackVoice("fr", "asdf", "");
        doReturn(List.of(voiceEn)).when(mPlaybackHooks).getVoicesFor(eq("en"));
        doReturn(List.of(voiceFr)).when(mPlaybackHooks).getVoicesFor(eq("fr"));
        doReturn(List.of(voiceEn, voiceFr)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        // unsupported
        when(mMetadata.languageCode()).thenReturn("pl");
        mFakeTranslateBridge.setIsPageTranslated(false);
        mFakeTranslateBridge.setCurrentLanguage("fr");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks)
                .createPlayback(mPlaybackArgsCaptor.capture(), mPlaybackCallbackCaptor.capture());
        assertEquals(null, mPlaybackArgsCaptor.getValue().getLanguage());
        onPlaybackSuccess(mPlayback);

        verify(mPlayerCoordinator).playbackFailed();
    }

    @Test
    public void testPlayTab_onFailure() {
        mFakeTranslateBridge.setCurrentLanguage("en");
        GURL gurl = new GURL("https://en.wikipedia.org/wiki/Google");
        mTab.setGurlOverrideForTesting(gurl);
        mController.maybeCheckReadability(mTab);
        // also check that a generic error doesn't invalidate readability result
        verify(mHooksImpl).isPageReadable(eq(gurl.getSpec()), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        gurl.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        assertTrue(mController.isReadable(mTab));
        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        mPlaybackCallbackCaptor.getValue().onFailure(new Throwable());
        resolvePromises();
        verify(mPlayerCoordinator, times(1)).playbackFailed();
        assertTrue(mController.isReadable(mTab));
    }

    @Test
    public void testPlayTab_onFailure_unsupportedLink() {
        mFakeTranslateBridge.setCurrentLanguage("en");
        GURL gurl = new GURL("https://en.wikipedia.org/wiki/Google");
        mTab.setGurlOverrideForTesting(gurl);
        mController.maybeCheckReadability(mTab);
        // also check that a readAloudUnsupported error does invalidate a false positive readability
        // result
        verify(mHooksImpl).isPageReadable(eq(gurl.getSpec()), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        gurl.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));

        assertTrue(mController.isReadable(mTab));
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        mPlaybackCallbackCaptor
                .getValue()
                .onFailure(
                        new ReadAloudUnsupportedException(
                                "message",
                                /* cause= */ null,
                                ReadAloudUnsupportedException.RejectionReason
                                        .UNKNOWN_REJECTION_REASON));
        resolvePromises();
        verify(mPlayerCoordinator, times(1)).playbackFailed();
        assertFalse(mController.isReadable(mTab));
    }

    @Test
    public void testStopPlayback() {
        // Play tab
        requestAndStartPlayback();

        // Stop playback
        mController.maybeStopPlayback(
                mTab, ReadAloudMetrics.ReasonForStoppingPlayback.NEW_PLAYBACK_REQUEST);
        verify(mPlayback).release();

        resetPlaybackMocks();

        // Subsequent playTab() should play without trying to release anything.
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlaybackHooks).createPlayback(any(), any());
        verify(mPlayback, never()).release();
    }

    @Test
    public void testStopPlaybackWhenBackPressingToNewTab() {
        // Play tab
        requestAndStartPlayback();

        // now simulate back press to a new tab page (doesn't trigger new url load)
        when(mTab.getUrl()).thenReturn(new GURL("chrome-native://newtab/"));
        mController.getTabModelTabObserverforTests().onUrlUpdated(mTab);

        verify(mPlayback).release();
    }

    @Test
    public void testDontStopPlayback() {
        // Play tab
        requestAndStartPlayback();

        // now simulate a situation updateUrl was called with the same url as the one playing -
        // nothing should happen
        mController.getTabModelTabObserverforTests().onUrlUpdated(mTab);
        verify(mPlayback, never()).release();

        // now update url from a different, non playing tab. The active playback should be
        // unaffected.
        MockTab tab = mTabModelSelector.addMockTab();
        tab.setWebContentsOverrideForTesting(mWebContents);
        tab.setUrl(new GURL(""));
        mController.getTabModelTabObserverforTests().onUrlUpdated(tab);
        verify(mPlayback, never()).release();
    }

    @Test
    public void highlightsRequested() {
        // set up the highlighter
        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), true);
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        verify(mHighlighter).initializeJs(eq(mTab), eq(mMetadata), any(Highlighter.Config.class));
        // Checks that the pref is read to set up highlighter state
        // hasPrefPath is called twice, once during ReadAloudPrefs.isHighlightingEnabled and during
        // ReadAloudPrefs.setHighlightingEnabled
        verify(mPrefService, times(2)).hasPrefPath(eq(ReadAloudPrefs.HIGHLIGHTING_ENABLED_PATH));

        // trigger highlights
        mController.onPhraseChanged(mPhraseTiming);

        verify(mHighlighter)
                .highlightText(eq(mGlobalRenderFrameHostId), eq(mTab), eq(mPhraseTiming));

        // now disable highlighting - we should not trigger highlights anymore
        mController.getHighlightingEnabledSupplier().set(false);
        // Pref is updated.
        verify(mPrefService).setBoolean(eq(ReadAloudPrefs.HIGHLIGHTING_ENABLED_PATH), eq(false));
        mController.onPhraseChanged(mPhraseTiming);
        verify(mHighlighter, times(1))
                .highlightText(eq(mGlobalRenderFrameHostId), eq(mTab), eq(mPhraseTiming));
    }

    @Test
    public void reloadingTab_highlightsNotCleared() {
        // set up the highlighter
        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), true);
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        verify(mHighlighter).initializeJs(eq(mTab), eq(mMetadata), any(Highlighter.Config.class));

        // Reload tab to a different url.
        mController
                .getTabModelTabObserverforTests()
                .onPageLoadStarted(mTab, new GURL("http://wikipedia.org"));

        verify(mHighlighter, never()).handleTabReloaded(any());
    }

    @Test
    public void stoppingPlaybackClearsHighlighter() {
        // set up the highlighter
        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), true);
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        verify(mHighlighter).initializeJs(eq(mTab), eq(mMetadata), any(Highlighter.Config.class));

        // stopping playback should clear highlighting.
        mController.maybeStopPlayback(
                mTab, ReadAloudMetrics.ReasonForStoppingPlayback.NEW_PLAYBACK_REQUEST);

        verify(mHighlighter).clearHighlights(eq(mGlobalRenderFrameHostId), eq(mTab));
    }

    @Test
    public void testUserDataStrippedFromReadabilityCheck() {
        GURL tabUrl = new GURL("http://user:pass@example.com");
        mTab.setGurlOverrideForTesting(tabUrl);

        mController.maybeCheckReadability(mTab);

        String sanitized = "http://example.com/";
        verify(mHooksImpl, times(1)).isPageReadable(eq(sanitized), mCallbackCaptor.capture());
        assertFalse(mController.isReadable(mTab));

        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sanitized,
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, true)));
        assertTrue(mController.isReadable(mTab));
        assertTrue(mController.timepointsSupported(mTab, PlaybackMode.CLASSIC));
    }

    @Test
    public void testSetHighlighterMode() {
        // highlighter can be null if page doesn't support highlighting,
        // this just test null checkss
        mController.setHighlighterMode(2);
        verify(mHighlighter, never()).handleTabReloaded(mTab);

        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), true);
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());

        onPlaybackSuccess(mPlayback);

        mController.setHighlighterMode(2);
        verify(mHighlighter, times(1)).handleTabReloaded(mTab);

        // only do something if new mode is different
        mController.setHighlighterMode(2);
        verify(mHighlighter, times(1)).handleTabReloaded(mTab);

        mController.setHighlighterMode(1);
        verify(mHighlighter, times(2)).handleTabReloaded(mTab);
    }

    @Test
    public void testSetPlaybackModeAndRestartPlayback() {
        // First play tab.
        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlaybackHooks, times(1))
                .createPlayback(mPlaybackArgsCaptor.capture(), mPlaybackCallbackCaptor.capture());

        onPlaybackSuccess(mPlayback);
        reset(mPlaybackHooks);

        // Mock a playing playback.
        var newVoice = new PlaybackVoice("lang", "NEW VOICE ID");
        doReturn(List.of(newVoice)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        doReturn(List.of(newVoice)).when(mPlaybackHooks).getVoicesFor(anyString());
        var data = Mockito.mock(PlaybackData.class);
        doReturn(99).when(data).paragraphIndex();
        doReturn(PlaybackListener.State.PLAYING).when(data).state();
        mController.onPlaybackDataChanged(data);

        // Set mode and restart.
        mController.setPlaybackModeAndApplyToPlayback(PlaybackMode.OVERVIEW);

        verify(mTracker).notifyEvent(eq("read_aloud_playback_mode_clicked"));

        // Pref is updated.
        verify(mPrefService)
                .setInteger(eq("readaloud.playback_mode"), eq(PlaybackMode.OVERVIEW.getValue()));

        // Playback is stopped.
        verify(mPlayback).release();

        // Playback starts again.
        verify(mPlaybackHooks, times(1))
                .createPlayback(mPlaybackArgsCaptor.capture(), mPlaybackCallbackCaptor.capture());
        assertEquals(
                ImmutableList.of(PlaybackMode.CLASSIC),
                mPlaybackArgsCaptor.getValue().getPlaybackModes());
        assertEquals(PlaybackMode.CLASSIC, mPlaybackArgsCaptor.getValue().getPlaybackMode());

        onPlaybackSuccess(mPlayback);
        verify(mPlayback, times(2)).play();
        verify(mPlayback, never()).seekToParagraph(anyInt(), anyLong());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    public void testPlayOverviewForUrls() {
        resetPlaybackMocks();
        mController.playOverviewForUrls(
                ImmutableList.of("https://en.wikipedia.org/wiki/Google", "https://google.com"),
                ReadAloudController.Entrypoint.OVERFLOW_MENU);
        resolvePromises();
        verify(mPlaybackHooks, times(1))
                .createPlayback(mPlaybackArgsCaptor.capture(), mPlaybackCallbackCaptor.capture());
        assertEquals(
                ImmutableList.of(PlaybackMode.OVERVIEW),
                mPlaybackArgsCaptor.getValue().getPlaybackModes());
        onPlaybackSuccess(mPlayback);
        verify(mPlayerCoordinator, times(1))
                .playbackReady(eq(mPlayback), eq(PlaybackListener.State.PLAYING));
        verify(mPlayback, times(1)).play();
        assertEquals(2, mController.getNumberOfUrlsForTest());
        assertEquals(0, mController.getCurrentUrlIndexForTest());

        // Navigate to the next one.
        mController.moveToNext();
        assertEquals(1, mController.getCurrentUrlIndexForTest());

        // No action if trying to move beyond the last one.
        mController.moveToNext();
        assertEquals(1, mController.getCurrentUrlIndexForTest());

        // Navigate to the previous one.
        mController.moveToPrevious();
        assertEquals(0, mController.getCurrentUrlIndexForTest());

        // No action if trying to move before the first one.
        mController.moveToPrevious();
        assertEquals(0, mController.getCurrentUrlIndexForTest());
    }

    @Test
    public void testSetVoiceAndRestartPlayback() {
        // Voices setup
        var oldVoice = new PlaybackVoice("lang", "OLD VOICE ID");
        doReturn(List.of(oldVoice)).when(mPlaybackHooks).getPlaybackVoiceList(any());

        // First play tab.
        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // Verify the original voice list.
        verify(mPlaybackHooks, times(1))
                .createPlayback(mPlaybackArgsCaptor.capture(), mPlaybackCallbackCaptor.capture());
        List<PlaybackVoice> gotVoices = mPlaybackArgsCaptor.getValue().getVoices();
        assertEquals(1, gotVoices.size());
        assertEquals("OLD VOICE ID", gotVoices.get(0).getVoiceId());
        onPlaybackSuccess(mPlayback);

        reset(mPlaybackHooks);

        // Set the new voice.
        var newVoice = new PlaybackVoice("lang", "NEW VOICE ID");
        doReturn(List.of(newVoice)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        doReturn(List.of(newVoice)).when(mPlaybackHooks).getVoicesFor(anyString());
        var data = Mockito.mock(PlaybackData.class);
        doReturn(99).when(data).paragraphIndex();
        doReturn(PlaybackListener.State.PLAYING).when(data).state();
        mController.onPlaybackDataChanged(data);
        mController.setVoiceOverrideAndApplyToPlayback(newVoice);

        // Pref is updated.
        verify(mReadAloudPrefsNatives).setVoice(eq(mPrefService), eq("lang"), eq("NEW VOICE ID"));

        // Playback is stopped.
        verify(mPlayback).release();
        doReturn(List.of(newVoice)).when(mPlaybackHooks).getVoicesFor(anyString());

        // Playback starts again with new voice and original paragraph index.
        verify(mPlaybackHooks, times(1))
                .createPlayback(mPlaybackArgsCaptor.capture(), mPlaybackCallbackCaptor.capture());
        gotVoices = mPlaybackArgsCaptor.getValue().getVoices();
        assertEquals(1, gotVoices.size());
        assertEquals("NEW VOICE ID", gotVoices.get(0).getVoiceId());

        onPlaybackSuccess(mPlayback);
        verify(mPlayback, times(2)).play();
        verify(mPlayback).seekToParagraph(eq(99), eq(0L));
    }

    @Test
    public void testSetVoiceWhilePaused() {
        // Play tab.
        requestAndStartPlayback();
        verify(mPlayback).addListener(mPlaybackListenerCaptor.capture());

        resetPlaybackMocks();

        // Pause at paragraph 99.
        var data = Mockito.mock(PlaybackListener.PlaybackData.class);
        doReturn(PlaybackListener.State.PAUSED).when(data).state();
        doReturn(99).when(data).paragraphIndex();
        mPlaybackListenerCaptor.getValue().onPlaybackDataChanged(data);

        // Change voice setting.
        var newVoice = new PlaybackVoice("lang", "NEW VOICE ID", "description");
        doReturn(List.of(newVoice)).when(mPlaybackHooks).getVoicesFor(anyString());
        doReturn(List.of(newVoice)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        mController.setVoiceOverrideAndApplyToPlayback(newVoice);

        // Tab audio should be loaded with the new voice but it should not be playing.
        verify(mPlaybackHooks)
                .createPlayback(mPlaybackArgsCaptor.capture(), mPlaybackCallbackCaptor.capture());
        var voices = mPlaybackArgsCaptor.getValue().getVoices();
        assertEquals(1, voices.size());
        assertEquals("NEW VOICE ID", voices.get(0).getVoiceId());

        onPlaybackSuccess(mPlayback);
        verify(mPlayback, never()).play();
        verify(mPlayback).seekToParagraph(eq(99), eq(0L));
    }

    @Test
    public void testPreviewVoice_whilePlaying_success() {
        // Play tab.
        requestAndStartPlayback();

        reset(mPlaybackHooks);

        // Preview a voice.
        var voice = new PlaybackVoice("en", "asdf", "");
        doReturn(List.of(voice)).when(mPlaybackHooks).getVoicesFor(anyString());
        doReturn(List.of(voice)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        mController.previewVoice(voice);

        // Tab playback should stop.
        verify(mPlayback).release();
        reset(mPlayerCoordinator);
        reset(mPlayback);

        // Preview playback requested.
        verify(mPlaybackHooks)
                .createPlayback(mPlaybackArgsCaptor.capture(), mPlaybackCallbackCaptor.capture());
        reset(mPlaybackHooks);

        // Check preview playback args.
        PlaybackArgs args = mPlaybackArgsCaptor.getValue();
        assertNotNull(args);
        assertEquals("en", args.getLanguage());
        assertNotNull(args.getVoices());
        assertEquals(1, args.getVoices().size());
        assertEquals("en", args.getVoices().get(0).getLanguage());
        assertEquals("asdf", args.getVoices().get(0).getVoiceId());

        // Preview playback succeeds.
        Playback previewPlayback = Mockito.mock(Playback.class);
        onPlaybackSuccess(previewPlayback);
        verify(previewPlayback).play();
        verify(previewPlayback).addListener(mPlaybackListenerCaptor.capture());
        assertNotNull(mPlaybackListenerCaptor.getValue());

        // Preview finishes playing.
        var data = Mockito.mock(PlaybackListener.PlaybackData.class);
        doReturn(PlaybackListener.State.STOPPED).when(data).state();
        mPlaybackListenerCaptor.getValue().onPlaybackDataChanged(data);

        verify(previewPlayback).release();
    }

    @Test
    public void testPreviewVoice_whilePlaying_failure() {
        // Play tab.
        requestAndStartPlayback();

        reset(mPlaybackHooks);

        // Preview a voice.
        var voice = new PlaybackVoice("en", "asdf", "");
        doReturn(List.of(voice)).when(mPlaybackHooks).getVoicesFor(anyString());
        doReturn(List.of(voice)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        mController.previewVoice(voice);

        verify(mPlaybackHooks)
                .createPlayback(mPlaybackArgsCaptor.capture(), mPlaybackCallbackCaptor.capture());
        reset(mPlaybackHooks);

        // Preview fails. Nothing to verify here yet.
        mPlaybackCallbackCaptor.getValue().onFailure(new Throwable());
        resolvePromises();
    }

    @Test
    public void testPreviewVoice_previewDuringPreview() {
        // Play tab.
        requestAndStartPlayback();

        reset(mPlaybackHooks);

        // Preview a voice.
        var voice = new PlaybackVoice("en", "asdf", "");
        doReturn(List.of(voice)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        doReturn(List.of(voice)).when(mPlaybackHooks).getVoicesFor(anyString());
        mController.previewVoice(voice);

        verify(mPlaybackHooks).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        Playback previewPlayback = Mockito.mock(Playback.class);
        onPlaybackSuccess(previewPlayback);
        reset(mPlaybackHooks);

        // Start another preview.
        doReturn(List.of(voice)).when(mPlaybackHooks).getVoicesFor(anyString());
        mController.previewVoice(new PlaybackVoice("en", "abcd", ""));
        // Preview playback should be stopped and cleaned up.
        verify(previewPlayback).release();
        reset(previewPlayback);
        verify(mPlaybackHooks).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        reset(mPlaybackHooks);
        onPlaybackSuccess(previewPlayback);
        verify(previewPlayback).addListener(mPlaybackListenerCaptor.capture());

        // Preview finishes playing.
        var data = Mockito.mock(PlaybackListener.PlaybackData.class);
        doReturn(PlaybackListener.State.STOPPED).when(data).state();
        mPlaybackListenerCaptor.getValue().onPlaybackDataChanged(data);

        verify(previewPlayback).release();
    }

    @Test
    public void testPreviewVoice_closeVoiceMenu() {
        // Set up playback and restorable state.
        requestAndStartPlayback();
        verify(mPlayback).play();
        resetPlaybackMocks();

        var data = Mockito.mock(PlaybackListener.PlaybackData.class);
        doReturn(PlaybackListener.State.STOPPED).when(data).state();
        doReturn(99).when(data).paragraphIndex();
        mController.onPlaybackDataChanged(data);

        // Preview a voice.
        var voice = new PlaybackVoice("en", "asdf", "");
        doReturn(List.of(voice)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        mController.previewVoice(voice);

        verify(mPlaybackHooks).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        Playback previewPlayback = Mockito.mock(Playback.class);
        onPlaybackSuccess(previewPlayback);
        resetPlaybackMocks();

        // Closing the voice menu should stop the preview.
        mController.onVoiceMenuClosed();
        verify(previewPlayback).release();

        // Tab audio should be loaded and played. Position should be restored.
        verify(mPlaybackHooks)
                .createPlayback(mPlaybackArgsCaptor.capture(), mPlaybackCallbackCaptor.capture());
        assertEquals(1234567123456L, mPlaybackArgsCaptor.getValue().getDateModifiedMsSinceEpoch());
        onPlaybackSuccess(mPlayback);
        // Don't play, because original state was STOPPED.
        verify(mPlayback, never()).play();
        verify(mPlayback).seekToParagraph(eq(99), eq(0L));
    }

    @Test
    public void testPreviewVoice_closeVoiceMenu_tabNavigated() {
        requestAndStartPlayback();
        resetPlaybackMocks();

        // Preview a voice, which pauses tab playback and saves state to restore.
        var voice = new PlaybackVoice("en", "asdf", "");
        doReturn(List.of(voice)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        mController.previewVoice(voice);
        verify(mPlaybackHooks).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        Playback previewPlayback = Mockito.mock(Playback.class);
        onPlaybackSuccess(previewPlayback);
        resetPlaybackMocks();

        // Tab navigates to a different page while the voice menu is open.
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));

        // Closing the voice menu must not restore playback on the new page.
        mController.onVoiceMenuClosed();
        verify(previewPlayback).release();
        verify(mPlaybackHooks, never()).createPlayback(any(), any());
        verify(mPlayerCoordinator).dismissPlayers();
        verify(mPlayerCoordinator, never()).playbackFailed();
    }

    @Test
    public void testPreviewVoice_closeVoiceMenu_fragmentChange() {
        requestAndStartPlayback();
        resetPlaybackMocks();

        var voice = new PlaybackVoice("en", "asdf", "");
        doReturn(List.of(voice)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        mController.previewVoice(voice);
        verify(mPlaybackHooks).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        Playback previewPlayback = Mockito.mock(Playback.class);
        onPlaybackSuccess(previewPlayback);
        resetPlaybackMocks();

        // A same-page fragment change should still restore playback.
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google#History"));

        mController.onVoiceMenuClosed();
        verify(previewPlayback).release();
        verify(mPlaybackHooks, times(1)).createPlayback(any(), any());
        verify(mPlayerCoordinator, never()).playbackFailed();
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testPreviewVoice_nativeEnabled() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);

        var voice = new PlaybackVoice("en", "voice_ruby", "");
        Promise<Playback> promise = mController.previewVoice(voice);
        resolvePromises();

        // Verify native bridge is used instead of legacy hooks.
        verify(mPlaybackHooks, never()).createPlayback(any(), any());
        verify(mNativeBridgeNatives)
                .previewVoice(
                        any(),
                        eq("voice_ruby"),
                        eq(mActivity.getString(R.string.readaloud_voice_preview_message)));

        assertTrue(promise.isFulfilled());
        Playback previewPlayback = promise.getResult();
        assertNotNull(previewPlayback);
        assertTrue(previewPlayback instanceof NativeVoicePreviewPlayback);
        assertEquals(
                PlaybackListener.State.BUFFERING,
                ((NativeVoicePreviewPlayback) previewPlayback).getState());

        // Simulate native transition to PLAYING.
        mController.onVoicePreviewPlaybackStateChanged(
                "voice_ruby", PlaybackListener.State.PLAYING);
        assertEquals(
                PlaybackListener.State.PLAYING,
                ((NativeVoicePreviewPlayback) previewPlayback).getState());

        // Stale callback for another voice should be ignored.
        mController.onVoicePreviewPlaybackStateChanged(
                "other_voice", PlaybackListener.State.STOPPED);
        assertEquals(
                PlaybackListener.State.PLAYING,
                ((NativeVoicePreviewPlayback) previewPlayback).getState());

        // Simulate native transition to STOPPED (preview finished).
        mController.onVoicePreviewPlaybackStateChanged("", PlaybackListener.State.STOPPED);
        assertEquals(
                PlaybackListener.State.STOPPED,
                ((NativeVoicePreviewPlayback) previewPlayback).getState());
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testPreviewVoice_localizesPreviewMessageToVoiceLanguage() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);

        String italianPreviewMessage =
                "Ecco le voci che puoi scegliere per la lettura ad alta voce delle pagine web. Se"
                        + " ti piace questa voce e vuoi che continui a utilizzarla, tocca il suo"
                        + " nome.";
        mController.previewVoice(new PlaybackVoice("it", "voice_it", ""));
        resolvePromises();
        verify(mNativeBridgeNatives).previewVoice(any(), eq("voice_it"), eq(italianPreviewMessage));

        String indonesianPreviewMessage =
                "Berikut suara yang dapat dipilih untuk membacakan halaman web Anda. Jika Anda"
                        + " suka suara ini dan ingin terus menggunakannya, cukup ketuk nama suara"
                        + " tersebut.";
        mController.previewVoice(new PlaybackVoice("id", "voice_id", ""));
        resolvePromises();
        verify(mNativeBridgeNatives).stopVoicePreview(any());
        verify(mNativeBridgeNatives)
                .previewVoice(any(), eq("voice_id"), eq(indonesianPreviewMessage));

        // Region subtags are ignored.
        mController.previewVoice(new PlaybackVoice("it-IT", "voice_it_it", ""));
        resolvePromises();
        verify(mNativeBridgeNatives)
                .previewVoice(any(), eq("voice_it_it"), eq(italianPreviewMessage));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testPreviewVoice_fallsBackToDefaultMessageOnMissingOrUnsupportedLanguage() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);

        String defaultPreviewMessage =
                mActivity.getString(R.string.readaloud_voice_preview_message);

        // 1. Empty language.
        mController.previewVoice(new PlaybackVoice("", "voice_empty_lang", ""));
        resolvePromises();
        verify(mNativeBridgeNatives)
                .previewVoice(any(), eq("voice_empty_lang"), eq(defaultPreviewMessage));

        // 2. Null language.
        mController.previewVoice(new PlaybackVoice(null, "voice_null_lang", ""));
        resolvePromises();
        verify(mNativeBridgeNatives)
                .previewVoice(any(), eq("voice_null_lang"), eq(defaultPreviewMessage));

        // 3. Language without a bundled translation.
        mController.previewVoice(new PlaybackVoice("ko", "voice_ko", ""));
        resolvePromises();
        verify(mNativeBridgeNatives).previewVoice(any(), eq("voice_ko"), eq(defaultPreviewMessage));
    }

    /** Activity whose UI-language voice preview message is not English. */
    public static class NonEnglishUiTestActivity extends AppCompatActivity {
        static final String UI_PREVIEW_MESSAGE = "Non-English UI preview message";
        private Resources mResources;

        @Override
        public Resources getResources() {
            if (mResources == null) {
                mResources = Mockito.spy(super.getResources());
                doReturn(UI_PREVIEW_MESSAGE)
                        .when(mResources)
                        .getString(R.string.readaloud_voice_preview_message);
            }
            return mResources;
        }
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testPreviewVoice_englishVoiceUsesEnglishMessageWithNonEnglishUi() {
        NonEnglishUiTestActivity testActivity =
                Robolectric.buildActivity(NonEnglishUiTestActivity.class).setup().get();
        testActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mActivity = testActivity;

        mController.destroy();
        mController = createController();
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);

        // The UI-language message is not English.
        assertEquals(
                NonEnglishUiTestActivity.UI_PREVIEW_MESSAGE,
                mActivity.getString(R.string.readaloud_voice_preview_message));

        String englishPreviewMessage =
                "Here are the voices you can pick for reading out your web pages. If you like this"
                        + " voice and want me to keep using it just tap the voice name.";
        mController.previewVoice(new PlaybackVoice("en", "voice_en", ""));
        resolvePromises();
        verify(mNativeBridgeNatives).previewVoice(any(), eq("voice_en"), eq(englishPreviewMessage));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testSetVoiceAndRestartPlayback_nativeEnabled() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);

        var voiceB =
                new PlaybackVoice(
                        "en",
                        "US",
                        "voiceB",
                        "River",
                        PlaybackVoice.Pitch.MID,
                        PlaybackVoice.Tone.CALM);
        mController.onVoicesAvailable(
                new String[] {"voiceA", "voiceB"},
                new String[] {"Ruby", "River"},
                new String[] {"en", "en"},
                new String[] {"US", "US"},
                new int[] {PlaybackVoice.Pitch.MID, PlaybackVoice.Pitch.MID},
                new int[] {PlaybackVoice.Tone.WARM, PlaybackVoice.Tone.CALM});

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mNativeBridgeNatives).setVoice(any(), eq("voiceA"));
        verify(mNativeBridgeNatives).play(any(), eq(mWebContents));

        // Simulate active playback before switching voice.
        mController.onPlaybackStateChanged(PlaybackListener.State.PLAYING);

        MockPrefServiceHelper.setVoices(mReadAloudPrefsNatives, Map.of("en", "voiceB"));
        mController.setVoiceOverrideAndApplyToPlayback(voiceB);
        resolvePromises();

        verify(mReadAloudPrefsNatives).setVoice(eq(mPrefService), eq("en"), eq("voiceB"));
        assertEquals("voiceB", mController.getVoiceIdSupplier().get());
        verify(mNativeBridgeNatives).stop(any());
        verify(mNativeBridgeNatives).setVoice(any(), eq("voiceB"));
        verify(mNativeBridgeNatives, times(2)).play(any(), eq(mWebContents));
    }

    /** Starts a native playback reading "bar": chunk 1, offset 4 of "Hello world Foo bar". */
    private void startNativePlaybackReadingWord() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);
        mController.onVoicesAvailable(
                new String[] {"voiceA", "voiceB"},
                new String[] {"Ruby", "River"},
                new String[] {"en", "en"},
                new String[] {"US", "US"},
                new int[] {PlaybackVoice.Pitch.MID, PlaybackVoice.Pitch.MID},
                new int[] {PlaybackVoice.Tone.WARM, PlaybackVoice.Tone.CALM});

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        mController.onTextChunked(new String[] {"Hello world", "Foo bar"});
        mController.onWordHighlightUpdated(
                /* absoluteStartIndex= */ 16, /* absoluteEndIndex= */ 19);
        mController.onPlaybackStateChanged(PlaybackListener.State.PLAYING);
        verify(mNativeBridgeNatives).play(any(), eq(mWebContents));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testSetVoice_nativeEnabled_resumesFromCurrentWord() {
        startNativePlaybackReadingWord();

        MockPrefServiceHelper.setVoices(mReadAloudPrefsNatives, Map.of("en", "voiceB"));
        mController.setVoiceOverrideAndApplyToPlayback(new PlaybackVoice("en", "voiceB", ""));
        resolvePromises();

        // The new session resumes from the same word instead of the beginning.
        verify(mNativeBridgeNatives, times(2)).play(any(), eq(mWebContents));
        verify(mNativeBridgeNatives).seekToWord(any(), eq(1), eq(4));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testPreviewThenCloseVoiceMenu_nativeEnabled_resumesFromCurrentWord() {
        startNativePlaybackReadingWord();

        // Previewing stops the tab playback; selecting a voice must not restart it yet.
        mController.previewVoice(new PlaybackVoice("en", "voiceB", ""));
        resolvePromises();
        MockPrefServiceHelper.setVoices(mReadAloudPrefsNatives, Map.of("en", "voiceB"));
        mController.setVoiceOverrideAndApplyToPlayback(new PlaybackVoice("en", "voiceB", ""));
        resolvePromises();
        verify(mNativeBridgeNatives, times(1)).play(any(), eq(mWebContents));
        verify(mNativeBridgeNatives, never()).seekToWord(any(), anyInt(), anyInt());

        // Closing the menu restores the tab playback from the same word.
        mController.onVoiceMenuClosed();
        resolvePromises();
        verify(mNativeBridgeNatives, times(2)).play(any(), eq(mWebContents));
        verify(mNativeBridgeNatives).seekToWord(any(), eq(1), eq(4));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testOnActivityAttachmentChanged_nativeEnabled_resumesFromCurrentWord() {
        startNativePlaybackReadingWord();
        // Detaching stops the playback. The saved state must not pick up the stopped state.
        Mockito.doAnswer(
                        invocation -> {
                            mController.onPlaybackStateChanged(PlaybackListener.State.STOPPED);
                            return null;
                        })
                .when(mNativeBridgeNatives)
                .stop(any());

        mController
                .getTabModelTabObserverforTests()
                .onActivityAttachmentChanged(mTab, /* window= */ null);
        TabModelUtils.selectTabById(mTabModelSelector, mTab.getId(), TabSelectionType.FROM_NEW);
        resolvePromises();

        // The playback restored after reparenting keeps playing from the same word.
        verify(mNativeBridgeNatives, times(2)).play(any(), eq(mWebContents));
        verify(mNativeBridgeNatives).seekToWord(any(), eq(1), eq(4));
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testSetPlaybackMode_nativeEnabled_restartsFromBeginning() {
        startNativePlaybackReadingWord();

        mController.setPlaybackModeAndApplyToPlayback(PlaybackMode.OVERVIEW);
        resolvePromises();

        // A playback mode change restarts without restoring the position.
        verify(mNativeBridgeNatives, times(2)).play(any(), eq(mWebContents));
        verify(mNativeBridgeNatives, never()).seekToWord(any(), anyInt(), anyInt());
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testOnVoicesAvailable_populatesCatalogAndUpdatesVoiceMenu_nativeEnabled() {
        when(mNativeBridgeNatives.init(any(), any()))
                .thenAnswer(invocation -> JniRawPtr.createForTesting(12345L));
        mController.onProfileAvailable(mMockProfile);
        verify(mNativeBridgeNatives).initVoices(any());

        MockPrefServiceHelper.setVoices(
                mReadAloudPrefsNatives, Map.of("en", "en-GB-Chirp3-HD-Fern"));

        mController.onVoicesAvailable(
                new String[] {
                    "en-US-Chirp3-HD-Ruby", "en-GB-Chirp3-HD-Fern", "es-ES-Chirp3-HD-Marina"
                },
                new String[] {"Ruby", "Fern", "Marina"},
                new String[] {"en", "en", "es"},
                new String[] {"US", "GB", "ES"},
                new int[] {
                    PlaybackVoice.Pitch.MID, PlaybackVoice.Pitch.LOW, PlaybackVoice.Pitch.MID
                },
                new int[] {
                    PlaybackVoice.Tone.WARM, PlaybackVoice.Tone.CALM, PlaybackVoice.Tone.BRIGHT
                });

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        List<PlaybackVoice> enVoices = mController.getCurrentLanguageVoicesSupplier().get();
        assertNotNull(enVoices);
        assertEquals(2, enVoices.size());
        assertEquals("en", enVoices.get(0).getLanguage());
        assertEquals("US", enVoices.get(0).getAccentRegionCode());
        assertEquals("en-US-Chirp3-HD-Ruby", enVoices.get(0).getVoiceId());
        assertEquals("Ruby", enVoices.get(0).getDisplayName());
        assertEquals(PlaybackVoice.Pitch.MID, enVoices.get(0).getPitch());
        assertEquals(PlaybackVoice.Tone.WARM, enVoices.get(0).getTone());
        assertEquals("en", enVoices.get(1).getLanguage());
        assertEquals("GB", enVoices.get(1).getAccentRegionCode());
        assertEquals("en-GB-Chirp3-HD-Fern", enVoices.get(1).getVoiceId());
        assertEquals("Fern", enVoices.get(1).getDisplayName());
        assertEquals(PlaybackVoice.Pitch.LOW, enVoices.get(1).getPitch());
        assertEquals(PlaybackVoice.Tone.CALM, enVoices.get(1).getTone());
        assertEquals("en-GB-Chirp3-HD-Fern", mController.getVoiceIdSupplier().get());
    }

    @Test
    public void testOnPlaybackError_irrecoverable() {
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        // Confirm tab is tracked for playback.
        assertEquals(mTab, mController.getActivePlaybackTabSupplier().get());

        mController.onPlaybackError("Distillation failed");

        // Verify UI is transitioned to error state.
        verify(mPlayerCoordinator).playbackFailed();
        // Verify active playback tab state is cleared.
        assertNull(mController.getActivePlaybackTabSupplier().get());
    }

    @Test
    public void testRestorePlaybackState_whileLoading() {
        // Request playback but don't succeed yet.
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlaybackHooks).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        resetPlaybackMocks();

        // User changes voices before the first playback is ready.
        mController.setVoiceOverrideAndApplyToPlayback(new PlaybackVoice("en", "1234", ""));
        // TODO(b/315028038): If changing voice during loading is possible, then we
        // should instead cancel the first request and request again.
        verify(mPlaybackHooks, never()).createPlayback(any(), any());
    }

    @Test
    public void testRestorePlaybackState_previewThenChangeVoice() {
        // When previewing a voice, tab playback should only be restored when closing
        // the menu. This test makes sure it doesn't start up early when a voice is
        // selected.

        // Set up playback and restorable state.
        requestAndStartPlayback();
        verify(mPlayback).play();

        resetPlaybackMocks();
        var data = Mockito.mock(PlaybackListener.PlaybackData.class);
        doReturn(PlaybackListener.State.PLAYING).when(data).state();
        doReturn(99).when(data).paragraphIndex();
        mController.onPlaybackDataChanged(data);

        // Preview voice.
        var voice = new PlaybackVoice("en", "asdf", "");
        doReturn(List.of(voice)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        mController.previewVoice(voice);
        verify(mPlaybackHooks).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        resetPlaybackMocks();
        Playback previewPlayback = Mockito.mock(Playback.class);
        onPlaybackSuccess(previewPlayback);

        // Select a voice. Tab shouldn't start playing.
        mController.setVoiceOverrideAndApplyToPlayback(new PlaybackVoice("en", "1234", ""));
        verify(mPlaybackHooks, never()).createPlayback(any(), any());

        // Close the menu. Now the tab should resume playback.
        mController.onVoiceMenuClosed();
        verify(mPlaybackHooks).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        verify(mPlayback).play();
        verify(mPlayback).seekToParagraph(eq(99), eq(0L));
    }

    @Test
    public void testTranslationListenerRegistration() {
        // Play tab.
        requestAndStartPlayback();

        // One observer should be registered on the playing tab to stop playback if translated, and
        // one is registered regardless of playback for refreshing the entrypoint.
        assertEquals(2, mFakeTranslateBridge.getObserverCount());

        // stopping playback should unregister the listener that stops playback
        mController.maybeStopPlayback(
                mTab, ReadAloudMetrics.ReasonForStoppingPlayback.NEW_PLAYBACK_REQUEST);
        assertEquals(1, mFakeTranslateBridge.getObserverCount());
    }

    @Test
    public void testTranslationListenerRegistration_nullWebContents() {
        assertEquals(1, mFakeTranslateBridge.getObserverCount());

        // Play tab.
        when(mTab.getWebContents()).thenReturn(null);
        requestAndStartPlayback();

        assertEquals(1, mFakeTranslateBridge.getObserverCount());

        mController.maybeStopPlayback(
                mTab, ReadAloudMetrics.ReasonForStoppingPlayback.NEW_PLAYBACK_REQUEST);
        assertEquals(1, mFakeTranslateBridge.getObserverCount());
    }

    @Test
    public void testTranslationListenersUnregisteredOnTabDestroyed() {
        // Play tab.
        requestAndStartPlayback();
        // One observer should be registered on the playing tab to stop playback if translated, and
        // one is registered regardless of playback for refreshing the entrypoint.
        assertEquals(2, mFakeTranslateBridge.getObserverCount());

        // Both should be removed if the tab is destroyed.
        mController.getTabModelTabObserverforTests().onDestroyed(mTab);
        assertEquals(0, mFakeTranslateBridge.getObserverCount());
    }

    @Test
    public void testTranslationListenerRegisteredOnPageLoad() {
        // Listener should be registered already because onTabSelected() is called when
        // TabModelTabObserver is created.
        assertEquals(1, mFakeTranslateBridge.getObserverCount());

        // Destroying tab should remove the observer.
        mController.getTabModelTabObserverforTests().onDestroyed(mTab);
        assertEquals(0, mFakeTranslateBridge.getObserverCount());

        // Do not register in onPageLoadStarted()!
        mController.getTabModelTabObserverforTests().onPageLoadStarted(mTab, sTestGURL);
        assertEquals(0, mFakeTranslateBridge.getObserverCount());

        // Instead register in onContentChanged().
        mController.getTabModelTabObserverforTests().onContentChanged(mTab);
        assertEquals(1, mFakeTranslateBridge.getObserverCount());
    }

    @Test
    public void testTranslationListenersUnregistered_nullWebContents() {
        assertEquals(1, mFakeTranslateBridge.getObserverCount());

        // If tab has null web contents, we should still remove the observer from whatever
        // WebContents it was added to.
        doReturn(null).when(mTab).getWebContents();
        mController.getTabModelTabObserverforTests().onDestroyed(mTab);
        assertEquals(0, mFakeTranslateBridge.getObserverCount());
    }

    @Test
    public void testTranslationListener_tabWebContentsChanged() {
        // An observer is added during ReadAloudController creation through onTabSelected().
        assertEquals(1, mFakeTranslateBridge.getObserverCount(mWebContents));

        // Simulate WebContents changing.
        WebContents otherWebContents = Mockito.mock(WebContents.class);
        mTab.setWebContentsOverrideForTesting(otherWebContents);
        mController.getTabModelTabObserverforTests().onContentChanged(mTab);

        // Observer should have been removed from old WebContents and added to the new one.
        assertEquals(0, mFakeTranslateBridge.getObserverCount(mWebContents));
        assertEquals(1, mFakeTranslateBridge.getObserverCount(otherWebContents));
    }

    @Test
    public void testTranslationListener_unsupportedURLTabSelected() {
        // An observer is added during ReadAloudController creation through onTabSelected().
        assertEquals(1, mFakeTranslateBridge.getObserverCount(mWebContents));

        // Select a different tab with an invalid URL.
        WebContents otherWebContents = Mockito.mock(WebContents.class);
        MockTab tab = mTabModelSelector.addMockTab();
        tab.setWebContentsOverrideForTesting(otherWebContents);
        tab.setUrl(new GURL(""));
        mController.getTabModelTabObserverforTests().onTabSelected(tab);

        // The observer should have been removed from the original WebContents. No need to observe
        // translation on the new tab since it's not readable: the observer will be added on
        // onContentChanged() if the user navigates to a readable page.
        assertEquals(0, mFakeTranslateBridge.getObserverCount(mWebContents));
        assertEquals(0, mFakeTranslateBridge.getObserverCount(otherWebContents));
    }

    @Test
    public void testTranslationListener_playingTabWebContentsChanged() {
        // An observer is added during ReadAloudController creation through onTabSelected().
        assertEquals(1, mFakeTranslateBridge.getObserverCount(mWebContents));

        // Play tab.
        requestAndStartPlayback();
        assertEquals(2, mFakeTranslateBridge.getObserverCount(mWebContents));

        // Switching WebContents of playing tab should remove the "playing tab" translation observer
        // and the "current tab" translation observer since mTab was also the currently selected
        // tab.
        WebContents otherWebContents = Mockito.mock(WebContents.class);
        mTab.setWebContentsOverrideForTesting(otherWebContents);
        mController.getTabModelTabObserverforTests().onContentChanged(mTab);
        assertEquals(0, mFakeTranslateBridge.getObserverCount(mWebContents));
    }

    @Test
    public void testTranslationListener_onTabSelected() {
        // An observer is added during ReadAloudController creation through onTabSelected().
        assertEquals(1, mFakeTranslateBridge.getObserverCount(mWebContents));

        // Select a different tab with a valid URL.
        WebContents otherWebContents = Mockito.mock(WebContents.class);
        MockTab tab = mTabModelSelector.addMockTab();
        tab.setWebContentsOverrideForTesting(otherWebContents);
        tab.setUrl(new GURL("https://some.cool.website/"));
        mController.getTabModelTabObserverforTests().onTabSelected(tab);

        // The observer should have been removed from the original WebContents and the new tab's
        // WebContents should be observed.
        assertEquals(0, mFakeTranslateBridge.getObserverCount(mWebContents));
        assertEquals(1, mFakeTranslateBridge.getObserverCount(otherWebContents));
    }

    @Test
    public void testTranslationListenersRemovedWhenControllerDestroyed() {
        // An observer is added during ReadAloudController creation through onTabSelected().
        assertEquals(1, mFakeTranslateBridge.getObserverCount(mWebContents));

        // Play tab.
        requestAndStartPlayback();
        assertEquals(2, mFakeTranslateBridge.getObserverCount(mWebContents));

        mController.destroy();
        assertEquals(0, mFakeTranslateBridge.getObserverCount(mWebContents));
    }

    @Test
    public void testIsPageTranslated_nullWebContent() {
        mFakeTranslateBridge.setIsPageTranslated(true);

        when(mTab.getWebContents()).thenReturn(null);
        assertFalse(mController.isTranslated(mTab));
    }

    @Test
    public void testIsPageTranslated() {
        mFakeTranslateBridge.setIsPageTranslated(true);
        assertTrue(mController.isTranslated(mTab));
    }

    @Test
    public void testIsTranslatedChangedStopsPlayback() {
        // Play tab.
        requestAndStartPlayback();

        // Trigger isTranslated state changed. Playback should stop.
        mController
                .getTranslationObserverForTest()
                .onIsPageTranslatedChanged(mTab.getWebContents());
        verify(mPlayback).release();
    }

    @Test
    public void testSuccessfulTranslationStopsPlayback() {
        // Play tab.
        requestAndStartPlayback();

        // Finish translating (status code 0 means "no error"). Playback should stop.
        mController.getTranslationObserverForTest().onPageTranslated("en", "es", 0);
        verify(mPlayback).release();
    }

    @Test
    public void testFailedTranslationDoesNotStopPlayback() {
        // Play tab.
        requestAndStartPlayback();

        // Fail to translate (status code 1). Playback should not stop.
        mController.getTranslationObserverForTest().onPageTranslated("en", "es", 1);
        verify(mPlayback, never()).release();
    }

    @Test
    public void testPageTranslatedNotifiesReadabilityChanged() {
        Runnable runnable = Mockito.mock(Runnable.class);
        mController.addReadabilityUpdateListener(runnable);

        var translationObserver = mController.getCurrentTabTranslationObserverForTest();
        translationObserver.onPageTranslated("en", "es", 1);
        verify(runnable, times(1)).run();

        translationObserver.onIsPageTranslatedChanged(null);
        verify(runnable, times(2)).run();
    }

    @Test
    public void testStoppingAnyPlayback() {
        // Play tab.
        requestAndStartPlayback();
        verify(mPlayback).play();

        // request to stop any playback
        mController.maybeStopPlayback(
                null, ReadAloudMetrics.ReasonForStoppingPlayback.NEW_PLAYBACK_REQUEST);
        verify(mPlayback).release();
        verify(mPlayerCoordinator).dismissPlayers();
    }

    @Test
    public void testIsHighlightingSupported_noPlayback() {
        mFakeTranslateBridge.setIsPageTranslated(false);

        assertFalse(mController.isHighlightingSupported(PlaybackMode.UNSPECIFIED));
    }

    @Test
    public void testIsHighlightingSupported_pageTranslated() {
        mFakeTranslateBridge.setIsPageTranslated(true);
        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), true);
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        assertFalse(mController.isHighlightingSupported(PlaybackMode.UNSPECIFIED));
    }

    @Test
    public void testIsHighlightingSupported_notSupported() {
        mFakeTranslateBridge.setIsPageTranslated(false);
        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), false);
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        assertFalse(mController.isHighlightingSupported(PlaybackMode.UNSPECIFIED));
    }

    @Test
    public void testIsHighlightingSupported_supported() {
        mFakeTranslateBridge.setIsPageTranslated(false);
        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), true);
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        assertTrue(mController.isHighlightingSupported(PlaybackMode.UNSPECIFIED));
    }

    @Test
    public void testReadabilitySupplier() {
        String testUrl = "https://en.wikipedia.org/wiki/Google";

        Runnable runnable = Mockito.mock(Runnable.class);
        mController.addReadabilityUpdateListener(runnable);
        mTab.setGurlOverrideForTesting(new GURL(testUrl));
        mController.maybeCheckReadability(mTab);

        verify(mHooksImpl, times(1)).isPageReadable(eq(testUrl), mCallbackCaptor.capture());

        mCallbackCaptor
                .getValue()
                .onSuccess(
                        testUrl,
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));
        verify(runnable).run();
    }

    @Test
    public void testMetricRecorded_isReadable() {
        final String histogramName = ReadAloudMetrics.IS_READABLE;

        var histogram = HistogramWatcher.newSingleRecordWatcher(histogramName, true);
        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));
        histogram.assertExpected();

        histogram = HistogramWatcher.newSingleRecordWatcher(histogramName, false);
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(false, false)));
        histogram.assertExpected();
    }

    @Test
    public void testMetricRecorded_readabilitySuccessful() {
        final String histogramName = ReadAloudMetrics.READABILITY_SUCCESS;

        var histogram = HistogramWatcher.newSingleRecordWatcher(histogramName, true);
        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));
        histogram.assertExpected();

        histogram = HistogramWatcher.newSingleRecordWatcher(histogramName, false);
        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onFailure(sTestGURL.getSpec(), new Throwable("Something went wrong"));
        histogram.assertExpected();
    }

    @Test
    public void testMetricRecorded_serverReadability() {
        final String histogramName = ReadAloudMetrics.READABILITY_SERVER_SIDE;

        var histogram = HistogramWatcher.newSingleRecordWatcher(histogramName, true);
        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl).isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));
        histogram.assertExpected();

        histogram = HistogramWatcher.newSingleRecordWatcher(histogramName, false);
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(false, false)));
        histogram.assertExpected();

        // nothing should be emitted on error
        histogram = HistogramWatcher.newBuilder().expectNoRecords(histogramName).build();
        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        mCallbackCaptor
                .getValue()
                .onFailure(sTestGURL.getSpec(), new Throwable("Something went wrong"));
        histogram.assertExpected();
    }

    @Test
    public void testBackgroundPlaybackContinuesWhenActivityPaused() {
        // Play tab.
        requestAndStartPlayback();
        // set progress
        var data = Mockito.mock(PlaybackData.class);

        doReturn(2).when(data).paragraphIndex();
        doReturn(1000000L).when(data).positionInParagraphNanos();
        mController.onPlaybackDataChanged(data);

        // App is backgrounded with the screen on. Playback should continue if the flag is on.
        setIsScreenOnAndUnlocked(true);
        mController.onApplicationStateChange(ApplicationState.HAS_PAUSED_ACTIVITIES);
        verify(mPlayback, never()).release();
        // also the screen is still on, don't notify about screen state change
        verify(mPlayerCoordinator, never()).onScreenStatusChanged(anyBoolean());

        // now turn the screen off.
        setIsScreenOnAndUnlocked(false);
        mController.onApplicationStateChange(ApplicationState.HAS_STOPPED_ACTIVITIES);
        verify(mPlayback, never()).release();
        // also the screen is still on, don't notify about screen state change
        verify(mPlayerCoordinator).onScreenStatusChanged(true);
    }

    @Test
    public void testBackgroundPlayback_doesntCrashWhenNoPlayer() throws NullPointerException {
        setIsScreenOnAndUnlocked(false);
        mController.onApplicationStateChange(ApplicationState.HAS_STOPPED_ACTIVITIES);
    }

    @Test
    public void testPlaybackWhenAppStops_screenOff() {
        // Play tab.
        requestAndStartPlayback();
        // set progress
        var data = Mockito.mock(PlaybackData.class);

        doReturn(2).when(data).paragraphIndex();
        doReturn(1000000L).when(data).positionInParagraphNanos();
        mController.onPlaybackDataChanged(data);

        // App is backgrounded when the screen is off. Playback should keep playing.
        setIsScreenOnAndUnlocked(false);
        mController.onApplicationStateChange(ApplicationState.HAS_STOPPED_ACTIVITIES);
        verify(mPlayback, never()).release();
    }

    private void setIsScreenOnAndUnlocked(boolean isScreenOnAndUnlocked) {
        DeviceConditions deviceConditions =
                new DeviceConditions(
                        /* powerConnected= */ false,
                        /* batteryPercentage= */ 75,
                        ConnectionType.CONNECTION_UNKNOWN,
                        /* powerSaveOn= */ false,
                        /* activeNetworkMetered= */ false,
                        isScreenOnAndUnlocked);
        DeviceConditions.setForTesting(deviceConditions);
    }

    @Test
    public void testPlaybackResumesWhenActivityResumes_backgroundPlaybackEnabled() {
        // Play tab.
        requestAndStartPlayback();
        // set progress
        var data = Mockito.mock(PlaybackData.class);

        doReturn(2).when(data).paragraphIndex();
        doReturn(1000000L).when(data).positionInParagraphNanos();
        mController.onPlaybackDataChanged(data);

        // App is backgrounded with the screen on. Playback should not stop.
        setIsScreenOnAndUnlocked(true);
        mController.onApplicationStateChange(ApplicationState.HAS_STOPPED_ACTIVITIES);
        resetPlaybackMocks();

        // Activity goes back in foreground. Nothing should be restored; playback was never stopped
        // in the first place.
        mController.onActivityStateChange(mActivity, ActivityState.RESUMED);
        verifyNoInteractions(mPlayback);
        verifyNoInteractions(mPlaybackHooks);
    }

    @Test
    public void testMetricRecorded_eligibility() {
        final String histogramName = ReadAloudMetrics.IS_USER_ELIGIBLE;

        var histogram = HistogramWatcher.newSingleRecordWatcher(histogramName, true);
        mController.onProfileAvailable(mMockProfile);
        histogram.assertExpected();

        histogram = HistogramWatcher.newSingleRecordWatcher(histogramName, false);
        when(mPrefService.getBoolean("readaloud.listen_to_this_page_enabled")).thenReturn(false);
        mController.onProfileAvailable(mMockProfile);
        histogram.assertExpected();
    }

    @Test
    public void testMetricRecorded_ineligibilityReason() {
        final String histogramName = ReadAloudMetrics.INELIGIBILITY_REASON;

        var histogram =
                HistogramWatcher.newSingleRecordWatcher(
                        histogramName, IneligibilityReason.POLICY_DISABLED);
        when(mPrefService.getBoolean("readaloud.listen_to_this_page_enabled")).thenReturn(false);
        mController.onProfileAvailable(mMockProfile);
        histogram.assertExpected();
        when(mPrefService.getBoolean("readaloud.listen_to_this_page_enabled")).thenReturn(true);

        histogram =
                HistogramWatcher.newSingleRecordWatcher(
                        histogramName, IneligibilityReason.DEFAULT_SEARCH_ENGINE_GOOGLE_FALSE);
        doReturn(SearchEngineType.SEARCH_ENGINE_OTHER)
                .when(mTemplateUrlService)
                .getSearchEngineTypeFromTemplateUrl(anyString());
        mController.onProfileAvailable(mMockProfile);
        histogram.assertExpected();
    }

    @Test
    public void testMetricRecorded_isPlaybackCreationSuccessful_True() {
        final String histogramName = ReadAloudMetrics.IS_TAB_PLAYBACK_CREATION_SUCCESSFUL;

        var histogram = HistogramWatcher.newSingleRecordWatcher(histogramName, true);
        requestAndStartPlayback();
        histogram.assertExpected();
    }

    @Test
    public void testMetricRecorded_isPlaybackCreationSuccessful_False() {
        final String histogramName = ReadAloudMetrics.IS_TAB_PLAYBACK_CREATION_SUCCESSFUL;

        var histogram = HistogramWatcher.newSingleRecordWatcher(histogramName, false);
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlaybackHooks).createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        mPlaybackCallbackCaptor.getValue().onFailure(new Exception("Very bad error"));
        resolvePromises();
        histogram.assertExpected();
    }

    @Test
    public void testMetricRecorded_playbackWithoutReadabilityCheck() {
        final String histogramName = ReadAloudMetrics.TAB_PLAYBACK_WITHOUT_READABILITY_CHECK_ERROR;
        var histogram =
                HistogramWatcher.newSingleRecordWatcher(
                        histogramName, ReadAloudController.Entrypoint.OVERFLOW_MENU);

        mController.playTab(mTab, ReadAloudController.Entrypoint.OVERFLOW_MENU);
        histogram.assertExpected();
    }

    @Test
    public void testMetricRecorded_playbackSuccess() {
        final String histogramName = ReadAloudMetrics.TAB_PLAYBACK_CREATION_SUCCESS;
        var histogram =
                HistogramWatcher.newSingleRecordWatcher(
                        histogramName, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);

        requestAndStartPlayback();

        histogram.assertExpected();
    }

    @Test
    public void testMetricRecorded_playbackFailure() {
        final String histogramName = ReadAloudMetrics.TAB_PLAYBACK_CREATION_FAILURE;
        var histogram =
                HistogramWatcher.newSingleRecordWatcher(
                        histogramName, ReadAloudController.Entrypoint.OVERFLOW_MENU);
        // Play tab to set up playbackhooks
        mController.playTab(mTab, ReadAloudController.Entrypoint.OVERFLOW_MENU);
        resolvePromises();
        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        mPlaybackCallbackCaptor.getValue().onFailure(new Exception("Very bad error"));
        resolvePromises();

        histogram.assertExpected();
    }

    @Test
    public void testMetricNotRecorded_isPlaybackCreationSuccessful() {
        final String histogramName = ReadAloudMetrics.IS_TAB_PLAYBACK_CREATION_SUCCESSFUL;
        var histogram = HistogramWatcher.newBuilder().expectNoRecords(histogramName).build();

        // Play tab to set up playbackhooks
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // Preview a voice.
        var voice = new PlaybackVoice("en", "asdf", "");
        doReturn(List.of(voice)).when(mPlaybackHooks).getVoicesFor(anyString());
        doReturn(List.of(voice)).when(mPlaybackHooks).getPlaybackVoiceList(any());
        mController.previewVoice(voice);

        histogram.assertExpected();
    }

    @Test
    public void testMetricRecorded_playbackStarted() {
        final String actionName = "ReadAloud.PlaybackStarted";
        ReadAloudMetrics.recordPlaybackStarted();
        assertThat(mUserActionTester.getActions(), hasItems(actionName));
    }

    @Test
    public void testMetricRecorded_highlightingEnabledOnStartup() {
        mHighlightingEnabledOnStartupHistogram.assertExpected();
    }

    @Test
    public void testMetricRecorded_highlightingSupported_true() {
        final String histogramName = "ReadAloud.HighlightingSupported";
        var histogram = HistogramWatcher.newSingleRecordWatcher(histogramName, true);

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());

        mFakeTranslateBridge.setIsPageTranslated(false);
        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), true);
        onPlaybackSuccess(mPlayback);

        histogram.assertExpected();
    }

    @Test
    public void testMetricRecorded_highlightingSupported_false() {
        final String histogramName = "ReadAloud.HighlightingSupported";
        var histogram = HistogramWatcher.newSingleRecordWatcher(histogramName, false);

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());

        mFakeTranslateBridge.setIsPageTranslated(false);
        mController.setTimepointsSupportedForTest(mTab.getUrl().getSpec(), false);
        onPlaybackSuccess(mPlayback);

        histogram.assertExpected();
    }

    @Test
    public void testNavigateToPlayingTab() {
        // Play tab.
        requestAndStartPlayback();

        MockTab newTab = mTabModelSelector.addMockTab();
        mTabModelSelector
                .getModel(false)
                .setIndex(
                        mTabModelSelector.getModel(false).indexOf(newTab),
                        TabSelectionType.FROM_USER);
        // check that we switched to new tab
        assertEquals(mTabModelSelector.getCurrentTab(), newTab);

        // navigate
        mController.navigateToPlayingTab();

        // should switch back to original one
        assertEquals(mTabModelSelector.getCurrentTab(), mTab);

        // navigate
        mController.navigateToPlayingTab();

        // should still be on the playing tab
        assertEquals(mTabModelSelector.getCurrentTab(), mTab);
    }

    @Test
    public void testDestroy() {
        // Play tab
        requestAndStartPlayback();

        // Destroy should clean up playback, UI, synthetic trials, and more
        mController.destroy();
        verify(mPlayback).release();
        verify(mPlayerCoordinator).destroy();
    }

    @Test
    public void testMaybeShowPlayer() {
        // no playback, request is a no op
        mController.maybeShowPlayer();

        verify(mPlayerCoordinator, never()).restorePlayers();

        requestAndStartPlayback();
        mController.maybeShowPlayer();

        verify(mPlayerCoordinator).restorePlayers();
    }

    @Test
    public void testMaybeShowPlayer_suppressedByFullscreen() {
        requestAndStartPlayback();

        FullscreenOptions fo = new FullscreenOptions(true, true, INVALID_DISPLAY);
        mFullscreenObserver.getValue().onEnterFullscreen(mTab, fo);

        reset(mPlayerCoordinator);
        mController.maybeShowPlayer();
        verify(mPlayerCoordinator, never()).restorePlayers();

        mFullscreenObserver.getValue().onExitFullscreen(mTab);
        verify(mPlayerCoordinator).restorePlayers();
    }

    @Test
    public void testMaybeShowPlayer_suppressedByTabSwitcher() {
        requestAndStartPlayback();

        mLayoutStateObserver.getValue().onStartedShowing(LayoutType.HUB);

        reset(mPlayerCoordinator);
        mController.maybeShowPlayer();
        verify(mPlayerCoordinator, never()).restorePlayers();

        mLayoutStateObserver.getValue().onFinishedHiding(LayoutType.HUB);
        verify(mPlayerCoordinator).restorePlayers();
    }

    @Test
    public void testMaybeShowPlayer_suppressedByBottomSheet() {
        requestAndStartPlayback();

        BottomSheetContent content = Mockito.mock(BottomSheetContent.class);
        doReturn(true).when(content).actsAsBrowserControls();

        mBottomSheetObserverCaptor.getValue().onSheetContentChanged(content);

        reset(mPlayerCoordinator);
        mController.maybeShowPlayer();
        verify(mPlayerCoordinator, never()).restorePlayers();

        mBottomSheetObserverCaptor.getValue().onSheetContentChanged(null);
        verify(mPlayerCoordinator).restorePlayers();
    }

    @Test
    public void testMaybeShowPlayer_suppressedByKeyboard() {
        requestAndStartPlayback();

        mController.onKeyboardInsetChanged(100);

        reset(mPlayerCoordinator);
        mController.maybeShowPlayer();
        verify(mPlayerCoordinator, never()).restorePlayers();

        mController.onKeyboardInsetChanged(0);
        verify(mPlayerCoordinator).restorePlayers();
    }

    @Test
    public void testMaybeHideMiniPlayer() {
        // no playback, request is a no op
        mController.maybeHidePlayer();

        verify(mPlayerCoordinator, never()).hidePlayers();

        requestAndStartPlayback();
        mController.maybeHidePlayer();

        verify(mPlayerCoordinator).hidePlayers();
    }

    @Test
    public void testPauseAndHideOnIncognitoTabSelected() {
        requestAndStartPlayback();

        Tab tab = mTabModelSelector.addMockIncognitoTab();
        TabModelUtils.selectTabById(mTabModelSelector, tab.getId(), TabSelectionType.FROM_NEW);

        verify(mPlayback).pause();
        verify(mPlayerCoordinator).hidePlayers();
    }

    @Test
    public void testRestorePlayerOnReturnFromIncognitoTab() {
        requestAndStartPlayback();
        reset(mPlayback);

        Tab tab = mTabModelSelector.addMockIncognitoTab();
        TabModelUtils.selectTabById(mTabModelSelector, tab.getId(), TabSelectionType.FROM_NEW);

        verify(mPlayback).pause();
        verify(mPlayerCoordinator).hidePlayers();

        TabModelUtils.selectTabById(mTabModelSelector, mTab.getId(), TabSelectionType.FROM_USER);
        verify(mPlayback, never()).play();
        verify(mPlayerCoordinator).restorePlayers();
    }

    @Test
    public void testCrossActivityPlayback_stopBackgroundPlayback() {
        // Play in Chrome, then play in CCT. Chrome playback should stop only when CCT plays.

        // Create a second instance of ReadAloudController to simulate other app's CCT.
        mController2 = createController();

        // Play in Chrome. requestAndStartPlayback() verifies playback started.
        requestAndStartPlayback();

        resetPlaybackMocks();

        // Simulate backgrounding the activity, and the entire app. Playback should not stop.
        mController.onActivityStateChange(mActivity, ActivityState.STOPPED);
        mController.onApplicationStateChange(ApplicationState.HAS_STOPPED_ACTIVITIES);
        verifyNoInteractions(mPlayback);

        // Play in CCT.
        var histogram =
                HistogramWatcher.newSingleRecordWatcher(
                        ReadAloudMetrics.REASON_FOR_STOPPING_PLAYBACK,
                        ReadAloudMetrics.ReasonForStoppingPlayback.EXTERNAL_PLAYBACK_REQUEST);
        mController2.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // Chrome playback should stop. Reason should be recorded as EXTERNAL_PLAYBACK_REQUEST.
        verify(mPlayback).release();
        histogram.assertExpected();

        // CCT playback should start.
        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        verify(mPlayerCoordinator, times(1))
                .playbackReady(eq(mPlayback), eq(PlaybackListener.State.PLAYING));
    }

    @Test
    public void testCrossActivityPlayback_canRestoreIfSameTab() {
        // Play in Chrome, play in CCT, then request playback for original tab in Chrome. Playback
        // should be restored.

        // Create a second instance of ReadAloudController to simulate other app's CCT.
        mController2 = createController();

        // Play in Chrome. requestAndStartPlayback() verifies playback started.
        requestAndStartPlayback();

        // Simulate some progress.
        var data = Mockito.mock(PlaybackData.class);
        doReturn(2).when(data).paragraphIndex();
        doReturn(1000000L).when(data).positionInParagraphNanos();
        mController.onPlaybackDataChanged(data);

        resetPlaybackMocks();

        // Play in CCT.
        mController2.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlayerCoordinator).setPlayerRestorable(true);

        // Chrome playback should stop.
        verify(mPlayback).release();

        // CCT playback should start.
        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        verify(mPlayerCoordinator, times(1))
                .playbackReady(eq(mPlayback), eq(PlaybackListener.State.PLAYING));

        resetPlaybackMocks();

        // Return to Chrome. CCT playback should not stop.
        mController.onActivityStateChange(mActivity, ActivityState.RESUMED);
        verifyNoInteractions(mPlayback);

        // Tap an entrypoint on the same tab in Chrome. CCT should stop playing and playback should
        // be restored (paused).
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        // Release CCT playback
        verify(mPlayback).release();
        // Simulate successful playback creation.
        verify(mPlaybackHooks).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        // Progress should be restored and play should not have been called.
        verify(mPlayback).seekToParagraph(2, 1000000L);
        verify(mPlayback, never()).play();
    }

    @Test
    public void testRestorePlayback() {
        // Play in Chrome, play in CCT, then request to restore playback for original Chrome.
        // Playback
        // should be restored.

        // Create a second instance of ReadAloudController to simulate other app's CCT.
        mController2 = createController();

        // Play in Chrome. requestAndStartPlayback() verifies playback started.
        requestAndStartPlayback();

        // Simulate some progress.
        var data = Mockito.mock(PlaybackData.class);
        doReturn(2).when(data).paragraphIndex();
        doReturn(1000000L).when(data).positionInParagraphNanos();
        mController.onPlaybackDataChanged(data);

        resetPlaybackMocks();

        // Play in CCT.
        mController2.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // Chrome playback should stop.
        verify(mPlayback).release();

        // CCT playback should start.
        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        verify(mPlayerCoordinator, times(1))
                .playbackReady(eq(mPlayback), eq(PlaybackListener.State.PLAYING));

        resetPlaybackMocks();

        // Return to Chrome. CCT playback should not stop.
        mController.onActivityStateChange(mActivity, ActivityState.RESUMED);
        verifyNoInteractions(mPlayback);

        // Request to restore playback. Called by the PlayerMediator when the play pause button is
        // clicked on a UI without playback.
        mController.restorePlayback();
        // Simulate successful playback creation.
        verify(mPlaybackHooks).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        // Progress should be restored and play should not have been called.
        verify(mPlayback).seekToParagraph(2, 1000000L);
        verify(mPlayback, never()).play();
    }

    @Test
    public void testCrossActivityPlayback_doNotRestoreIfDifferentTab() {
        // Play in Chrome, play in CCT, then request playback for a different tab in Chrome. A new
        // playback should start and the old one should not be restored.

        // Create a second instance of ReadAloudController to simulate other app's CCT.
        mController2 = createController();

        // Play in Chrome. requestAndStartPlayback() verifies playback started.
        requestAndStartPlayback();

        // Simulate some progress.
        var data = Mockito.mock(PlaybackData.class);
        doReturn(2).when(data).paragraphIndex();
        doReturn(1000000L).when(data).positionInParagraphNanos();
        mController.onPlaybackDataChanged(data);

        resetPlaybackMocks();

        // Play in CCT.
        mController2.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        // Chrome playback should stop.
        verify(mPlayback).release();

        // CCT playback should start.
        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        verify(mPlayerCoordinator, times(1))
                .playbackReady(eq(mPlayback), eq(PlaybackListener.State.PLAYING));

        resetPlaybackMocks();

        // Return to Chrome. CCT playback should not stop.
        mController.onActivityStateChange(mActivity, ActivityState.RESUMED);
        verifyNoInteractions(mPlayback);

        // Tap an entrypoint on a different tab in Chrome.
        MockTab tab = mTabModelSelector.addMockTab();
        tab.setGurlOverrideForTesting(sTestGURL);
        tab.setWebContentsOverrideForTesting(mWebContents);
        mController.playTab(tab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        // CCT playback was released
        verify(mPlayback).release();
        // Simulate successful playback creation and make sure playback starts.
        verify(mPlaybackHooks).createPlayback(any(), mPlaybackCallbackCaptor.capture());
        onPlaybackSuccess(mPlayback);
        verify(mPlayback).play();

        // Make sure saved state was not restored and was instead cleared.
        verify(mPlayback, never()).seekToParagraph(eq(2), eq(1000000L));
        resetPlaybackMocks();
        mController.onActivityStateChange(mActivity, ActivityState.RESUMED);
        verifyNoInteractions(mPlaybackHooks);
        verifyNoInteractions(mPlayback);
    }

    // TODO(b/322052505): This test won't be necessary if we keep track of profile changes.
    @Test
    public void testNoRequestsIfProfileDestroyed() {
        reset(mHooksImpl);
        doReturn(false).when(mMockProfile).isNativeInitialized();
        mController = createController();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        // Check readability.
        mController.maybeCheckReadability(mTab);
        // No readability request should be made.
        verify(mHooksImpl, never())
                .isPageReadable(
                        any(), any(ReadAloudReadabilityHooks.ReadabilityPerModeCallback.class));

        // Try playing the tab.
        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        // No playback request should be made.
        verify(mPlaybackHooks, never()).createPlayback(any(), any());
    }

    @Test
    public void testPause_notPlayingTab() {
        mController.pause();
        // Not currently playing, so nothing should happen.
        verify(mPlayback, never()).pause();
    }

    @Test
    public void testPause_alreadyStopped() {
        requestAndStartPlayback();
        var data = Mockito.mock(PlaybackListener.PlaybackData.class);
        doReturn(PlaybackListener.State.STOPPED).when(data).state();
        mController.onPlaybackDataChanged(data);

        mController.pause();
        // Not currently playing, so nothing should happen.
        verify(mPlayback, never()).pause();
    }

    @Test
    public void testPause() {
        requestAndStartPlayback();
        var data = Mockito.mock(PlaybackListener.PlaybackData.class);
        doReturn(PlaybackListener.State.PLAYING).when(data).state();
        mController.onPlaybackDataChanged(data);

        mController.pause();
        verify(mPlayback).pause();
    }

    @Test
    public void testMaybePauseForOutgoingIntent_pause() {
        // Play.
        requestAndStartPlayback();
        var data = Mockito.mock(PlaybackListener.PlaybackData.class);
        doReturn(PlaybackListener.State.PLAYING).when(data).state();
        mController.onPlaybackDataChanged(data);

        // Simulate select-to-speak context menu click. Playback should pause.
        Intent intent = new Intent();
        intent.setAction(Intent.ACTION_PROCESS_TEXT);
        mController.maybePauseForOutgoingIntent(intent);
        verify(mPlayback).pause();
    }

    @Test
    public void testMaybePauseForOutgoingIntent_noPause() {
        // Play.
        requestAndStartPlayback();
        var data = Mockito.mock(PlaybackListener.PlaybackData.class);
        doReturn(PlaybackListener.State.PLAYING).when(data).state();
        mController.onPlaybackDataChanged(data);

        // Simulate some unimportant context menu click. Playback should not pause.
        Intent intent = new Intent();
        intent.setAction(Intent.ACTION_DEFINE);
        mController.maybePauseForOutgoingIntent(intent);
        verify(mPlayback, never()).pause();
    }

    @Test
    public void testPlayTabWithDateExtraction() {
        requestAndStartPlayback();
        verify(mPlayerCoordinator).addObserver(mController);

        verify(mPlaybackHooks, times(1)).createPlayback(mPlaybackArgsCaptor.capture(), any());

        assertEquals(1234567123456L, mPlaybackArgsCaptor.getValue().getDateModifiedMsSinceEpoch());
    }

    @Test
    public void testLogDateExtraction_hasDateModified() {
        mFakeTranslateBridge.setCurrentLanguage("en");
        var histogram = HistogramWatcher.newSingleRecordWatcher("ReadAloud.HasDateModified", true);
        requestAndStartPlayback();
        histogram.assertExpected();
    }

    @Test
    public void testLogDateExtraction_noDateModified() {
        mFakeTranslateBridge.setCurrentLanguage("en");
        var failedPromise = new Promise<Long>();
        when(mExtractor.getDateModified(any())).thenReturn(failedPromise);
        failedPromise.reject(new Exception(""));

        var histogram = HistogramWatcher.newSingleRecordWatcher("ReadAloud.HasDateModified", false);
        requestAndStartPlayback();
        histogram.assertExpected();
    }

    @Test
    public void testIsPlayingCurrentTab() {
        // should be false at first since currentlyPlayingTab is null
        assertFalse(mController.isPlayingCurrentTab());
        // set to playing tab
        requestAndStartPlayback();
        assertTrue(mController.isPlayingCurrentTab());
        // should be false after switching to a non playing tab
        MockTab newTab = mTabModelSelector.addMockTab();
        mTabModelSelector
                .getModel(false)
                .setIndex(
                        mTabModelSelector.getModel(false).indexOf(newTab),
                        TabSelectionType.FROM_USER);
        assertFalse(mController.isPlayingCurrentTab());
        // switch back to current tab
        mTabModelSelector
                .getModel(false)
                .setIndex(
                        mTabModelSelector.getModel(false).indexOf(mTab),
                        TabSelectionType.FROM_USER);
        assertTrue(mController.isPlayingCurrentTab());
        // back to null after stopping playback
        mController.maybeStopPlayback(
                mTab, ReadAloudMetrics.ReasonForStoppingPlayback.NEW_PLAYBACK_REQUEST);
        assertFalse(mController.isPlayingCurrentTab());
    }

    @Test
    public void testTapToSeek() {
        // play tab
        requestAndStartPlayback();
        verify(mPlayback).addListener(mPlaybackListenerCaptor.capture());
        // update playback data so it isn't null
        var data = Mockito.mock(PlaybackListener.PlaybackData.class);
        doReturn(PlaybackListener.State.PLAYING).when(data).state();
        mPlaybackListenerCaptor.getValue().onPlaybackDataChanged(data);
        var histogram =
                HistogramWatcher.newSingleRecordWatcher(ReadAloudMetrics.TAP_TO_SEEK_TIME, 12);
        when(mMetadata.fullText())
                .thenAnswer(
                        invocation -> {
                            mClock.advanceCurrentTimeMillis(12);
                            return "the quick brown fox jumps over the lazy dog";
                        });
        PlaybackTextPart p =
                new PlaybackTextPart() {
                    @Override
                    public int getOffset() {
                        return 0;
                    }

                    @Override
                    public int getType() {
                        return PlaybackTextType.TEXT_TYPE_UNSPECIFIED;
                    }

                    @Override
                    public int getParagraphIndex() {
                        return -1;
                    }

                    @Override
                    public int getLength() {
                        return -1;
                    }
                };
        PlaybackTextPart[] paragraphs = new PlaybackTextPart[] {p};
        when(mMetadata.paragraphs()).thenReturn(paragraphs);
        mController.tapToSeek("the quick brown fox", 4, 9);
        verify(mPlayback, times(1)).seekToWord(0, 4);
        histogram.assertExpected();
    }

    @Test
    public void testTapToSeek_differentTab() {
        // play tab
        requestAndStartPlayback();
        // switch tabs
        MockTab newTab = mTabModelSelector.addMockTab();
        mTabModelSelector
                .getModel(false)
                .setIndex(
                        mTabModelSelector.getModel(false).indexOf(newTab),
                        TabSelectionType.FROM_USER);
        // shouldn't seek
        mController.tapToSeek("the quick brown fox", 4, 9);
        verify(mPlayback, never()).seekToWord(0, 8);
    }

    @Test
    public void testDidFirstVisuallyNonEmptyPaint() {
        GURL gurl = new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc.");
        when(mTab.getUrl()).thenReturn(gurl);
        mController.getTabModelTabObserverforTests().didFirstVisuallyNonEmptyPaint(mTab);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verify(mHooksImpl)
                .isPageReadable(
                        eq(gurl.getPossiblyInvalidSpec()),
                        any(ReadAloudReadabilityHooks.ReadabilityPerModeCallback.class));
    }

    @Test
    public void testOnTabSelected() {
        MockTab tab = mTabModelSelector.addMockTab();

        // should do nothing on empty url
        tab.setUrl(new GURL(""));
        mController.getTabModelTabObserverforTests().onTabSelected(tab);
        verify(tab, never()).getUserDataHost();

        // should get user data for actual urls
        tab.setUrl(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));
        mController.getTabModelTabObserverforTests().onTabSelected(tab);
        verify(tab, times(1)).getUserDataHost();
    }

    @Test
    public void testTimepointsSupported_emptyUrl() {
        // if somehow an empty url sneaks into timepoints supported
        mController.setTimepointsSupportedForTest("", true);
        when(mTab.getUrl()).thenReturn(new GURL(""));
        // a tab with an empty url should not be supported
        assertFalse(mController.timepointsSupported(mTab, PlaybackMode.CLASSIC));
    }

    @Test
    public void testEmptyUrlReadability() {
        // grab the callback
        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        // if somehow an empty url sneaks into the readability maps
        boolean failed = false;
        try {
            mCallbackCaptor
                    .getValue()
                    .onSuccess(
                            "",
                            ImmutableMap.of(
                                    PlaybackMode.CLASSIC,
                                    new ReadAloudReadabilityHooks.ReadabilityResult(true, true)));
        } catch (AssertionError e) {
            failed = true;
        }
        assertTrue(failed);
        when(mTab.getUrl()).thenReturn(new GURL(""));
        // empty urls should not be returned as readable
        assertFalse(mController.isReadable(mTab));
    }

    @Test
    public void testMetricRecorded_EmptyUrlPlayback() {
        final String histogramName = ReadAloudMetrics.EMPTY_URL_PLAYBACK;
        var histogram =
                HistogramWatcher.newSingleRecordWatcher(
                        histogramName, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);

        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL(""));

        boolean failed = false;
        try {
            mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        } catch (AssertionError e) {
            failed = true;
        }
        assertTrue(failed);
        histogram.assertExpected();
    }

    @Test
    public void testMetricRecorded_EmptyUrlPlayback_RestoreState() {
        final String histogramName = ReadAloudMetrics.EMPTY_URL_PLAYBACK;
        var histogram =
                HistogramWatcher.newSingleRecordWatcher(
                        histogramName, ReadAloudController.Entrypoint.RESTORED_PLAYBACK);

        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));
        var data = Mockito.mock(PlaybackData.class);
        ReadAloudController.RestoreState restoreState =
                new ReadAloudController.RestoreState(mController, mTab, data, false, 0L);
        mController.setStateToRestoreOnBringingToForegroundForTests(restoreState);
        // for some reason the tab url goes null
        mTab.setGurlOverrideForTesting(new GURL(""));
        boolean failed = false;
        try {
            restoreState.restore(mController);
        } catch (AssertionError e) {
            failed = true;
        }
        assertTrue(failed);
        histogram.assertExpected();
    }

    @Test
    public void testNoReadabilityUpdateAfterDestroy() {
        Runnable readabilityObserver = Mockito.mock(Runnable.class);
        mController.addReadabilityUpdateListener(readabilityObserver);

        // Check readability
        mController.maybeCheckReadability(mTab);
        verify(mHooksImpl, times(1))
                .isPageReadable(eq(sTestGURL.getSpec()), mCallbackCaptor.capture());
        assertFalse(mController.isReadable(mTab));

        // Simulate response coming back after ReadAloudController being destroyed.
        mController.destroy();
        mCallbackCaptor
                .getValue()
                .onSuccess(
                        sTestGURL.getSpec(),
                        ImmutableMap.of(
                                PlaybackMode.CLASSIC,
                                new ReadAloudReadabilityHooks.ReadabilityResult(true, false)));

        verify(readabilityObserver, never()).run();
    }

    @Test
    public void testReasonForStoppingPlaybackLogged() {
        final String histogramName = ReadAloudMetrics.REASON_FOR_STOPPING_PLAYBACK;
        var histogram =
                HistogramWatcher.newSingleRecordWatcher(
                        histogramName, ReadAloudMetrics.ReasonForStoppingPlayback.MANUAL_CLOSE);
        requestAndStartPlayback();

        mController.maybeStopPlayback(
                mTab, ReadAloudMetrics.ReasonForStoppingPlayback.MANUAL_CLOSE);

        histogram.assertExpected();
    }

    @Test
    @DisableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    public void testGetPlaybackModesForNewPlayback_audioOverviewsNotAllowed() {
        assertEquals(
                ImmutableList.of(PlaybackMode.CLASSIC),
                mController.getPlaybackModesForNewPlayback(ALL_SUPPORTED, "en"));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    public void testGetPlaybackModesForNewPlayback_languageUnsupportedForOverview() {
        assertEquals(
                ImmutableList.of(PlaybackMode.CLASSIC),
                mController.getPlaybackModesForNewPlayback(ALL_SUPPORTED, "fr"));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    public void testGetPlaybackModesForNewPlayback_overviewAndClassicWithOverviewDefault() {
        assertEquals(
                ImmutableList.of(PlaybackMode.OVERVIEW, PlaybackMode.CLASSIC),
                mController.getPlaybackModesForNewPlayback(ALL_SUPPORTED, "en"));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    public void testGetPlaybackModesForNewPlayback_overviewAndClassicWithClassicPreference() {
        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.CLASSIC.getValue());
        assertEquals(
                ImmutableList.of(PlaybackMode.CLASSIC, PlaybackMode.OVERVIEW),
                mController.getPlaybackModesForNewPlayback(ALL_SUPPORTED, "en"));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.READALOUD_AUDIO_OVERVIEWS})
    public void testGetPlaybackModesForNewPlayback_classicPreferenceButUnsupported() {
        when(mPrefService.getInteger("readaloud.playback_mode"))
                .thenReturn(PlaybackMode.CLASSIC.getValue());
        assertEquals(
                ImmutableList.of(PlaybackMode.OVERVIEW),
                mController.getPlaybackModesForNewPlayback(OVERVIEW_ONLY_SUPPORTED, "en"));
    }

    @Test
    @EnableFeatures({ReadAloudFeatures.READ_ALOUD_NATIVE})
    public void testPlayTab_nativeEnabled_showsOptInWhenNotOptedIn_accept() {
        ModalDialogManager modalDialogManager = Mockito.mock(ModalDialogManager.class);
        when(mActivityWindowAndroid.getModalDialogManager()).thenReturn(modalDialogManager);
        when(mPrefService.hasPrefPath("readaloud.opted_in")).thenReturn(false);

        mController.destroy();
        mController = createController();
        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);

        @SuppressWarnings("unchecked")
        ArgumentCaptor<Callback<Boolean>> optInCallbackCaptor =
                ArgumentCaptor.forClass(Callback.class);
        verify(mPlayerCoordinator)
                .showOptInDialog(eq(modalDialogManager), optInCallbackCaptor.capture());
        verify(mPlayerCoordinator, never()).playTabRequested(any());

        // Accept the Opt-in dialog.
        optInCallbackCaptor.getValue().onResult(true);
        resolvePromises();

        verify(mPrefService).setBoolean(eq("readaloud.opted_in"), eq(true));
        verify(mPlayerCoordinator).playTabRequested(any());
    }

    @Test
    @EnableFeatures({ReadAloudFeatures.READ_ALOUD_NATIVE})
    public void testPlayTab_nativeEnabled_tabNavigatesWhileOptInShowing() {
        ModalDialogManager modalDialogManager = Mockito.mock(ModalDialogManager.class);
        when(mActivityWindowAndroid.getModalDialogManager()).thenReturn(modalDialogManager);
        when(mPrefService.hasPrefPath("readaloud.opted_in")).thenReturn(false);

        mController.destroy();
        mController = createController();
        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);

        @SuppressWarnings("unchecked")
        ArgumentCaptor<Callback<Boolean>> optInCallbackCaptor =
                ArgumentCaptor.forClass(Callback.class);
        verify(mPlayerCoordinator)
                .showOptInDialog(eq(modalDialogManager), optInCallbackCaptor.capture());

        // The tab navigates while the opt-in dialog is showing.
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Alphabet_Inc."));

        // Accepting opts in, but must not start playback on the new page.
        optInCallbackCaptor.getValue().onResult(true);
        resolvePromises();

        verify(mPrefService).setBoolean(eq("readaloud.opted_in"), eq(true));
        verify(mPlayerCoordinator, never()).playTabRequested(any());
        verify(mPlayerCoordinator).dismissPlayers();
    }

    @Test
    @EnableFeatures({ReadAloudFeatures.READ_ALOUD_NATIVE})
    public void testPlayTab_nativeEnabled_showsOptInWhenNotOptedIn_decline() {
        ModalDialogManager modalDialogManager = Mockito.mock(ModalDialogManager.class);
        when(mActivityWindowAndroid.getModalDialogManager()).thenReturn(modalDialogManager);
        when(mPrefService.hasPrefPath("readaloud.opted_in")).thenReturn(false);

        mController.destroy();
        mController = createController();
        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);

        @SuppressWarnings("unchecked")
        ArgumentCaptor<Callback<Boolean>> optInCallbackCaptor =
                ArgumentCaptor.forClass(Callback.class);
        verify(mPlayerCoordinator)
                .showOptInDialog(eq(modalDialogManager), optInCallbackCaptor.capture());

        // Decline the Opt-in dialog.
        optInCallbackCaptor.getValue().onResult(false);

        verify(mPrefService, never()).setBoolean(eq("readaloud.opted_in"), eq(true));
        verify(mPlayerCoordinator, never()).playTabRequested(any());
    }

    @Test
    @EnableFeatures({ReadAloudFeatures.READ_ALOUD_NATIVE})
    public void testPlayTab_nativeEnabled_optInAcceptedAfterTabClosed_dismissesPlayers() {
        ModalDialogManager modalDialogManager = Mockito.mock(ModalDialogManager.class);
        when(mActivityWindowAndroid.getModalDialogManager()).thenReturn(modalDialogManager);
        when(mPrefService.hasPrefPath("readaloud.opted_in")).thenReturn(false);

        mController.destroy();
        mController = createController();
        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));

        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);

        @SuppressWarnings("unchecked")
        ArgumentCaptor<Callback<Boolean>> optInCallbackCaptor =
                ArgumentCaptor.forClass(Callback.class);
        verify(mPlayerCoordinator)
                .showOptInDialog(eq(modalDialogManager), optInCallbackCaptor.capture());

        // Simulate the tab closing/destroying while the modal dialog is showing.
        reset(mPlayerCoordinator);
        mTab.destroy();

        // Accept the Opt-in dialog after the tab was destroyed.
        optInCallbackCaptor.getValue().onResult(true);

        verify(mPrefService).setBoolean(eq("readaloud.opted_in"), eq(true));
        verify(mPlayerCoordinator).dismissPlayers();
        verify(mPlayerCoordinator, never()).playTabRequested(any());
    }

    private void requestAndStartPlayback() {
        mFakeTranslateBridge.setCurrentLanguage("en");
        mTab.setGurlOverrideForTesting(new GURL("https://en.wikipedia.org/wiki/Google"));
        mController.playTab(mTab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();

        verify(mPlaybackHooks, times(1))
                .createPlayback(Mockito.any(), mPlaybackCallbackCaptor.capture());

        onPlaybackSuccess(mPlayback);
        verify(mPlayerCoordinator, times(1))
                .playbackReady(eq(mPlayback), eq(PlaybackListener.State.PLAYING));
    }

    private ReadAloudPlaybackHooks.CreatePlaybackCallback startPendingTabPlayback(
            MockTab tab, String url, int expectedCreateCount) {
        tab.setGurlOverrideForTesting(new GURL(url));
        mController.playTab(tab, ReadAloudController.Entrypoint.MAGIC_TOOLBAR);
        resolvePromises();
        verify(mPlaybackHooks, times(expectedCreateCount))
                .createPlayback(any(), mPlaybackCallbackCaptor.capture());
        return mPlaybackCallbackCaptor.getValue();
    }

    private void assertPlaybackReleasedUnused(Playback playback) {
        verify(playback).release();
        verify(playback, never()).addListener(any());
        verify(playback, never()).play();
        verify(mPlayerCoordinator, never()).playbackReady(eq(playback), anyInt());
    }

    private void onPlaybackSuccess(Playback playback) {
        mPlaybackCallbackCaptor.getValue().onSuccess(playback);
        resolvePromises();
    }

    private static void resolvePromises() {
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
    }
}
