// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.feed;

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
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType.CHROME_COLOR;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType.IMAGE_FROM_DISK;

import android.app.Activity;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Point;
import android.graphics.drawable.ColorDrawable;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import android.widget.FrameLayout;

import androidx.annotation.ColorInt;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import org.jni_zero.JniUniquePtr;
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
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.DeviceInfo;
import org.chromium.base.LocaleUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.feed.componentinterfaces.SurfaceCoordinator;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.magic_stack.ModuleRegistry;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.policy.NtpCustomizationPolicyManager;
import org.chromium.chrome.browser.ntp_customization.theme.NtpBackgroundImageCoordinator;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorFromHexInfo;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.BackgroundImageInfo;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataCustomizedColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataUploadImage;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.PlatformType;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManagerImpl;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.xsurface.HybridListRenderer;
import org.chromium.chrome.browser.xsurface.ProcessScope;
import org.chromium.chrome.browser.xsurface.feed.FeedLaunchReliabilityLogger;
import org.chromium.chrome.browser.xsurface.feed.FeedLaunchReliabilityLogger.SurfaceType;
import org.chromium.chrome.browser.xsurface.feed.FeedSurfaceScope;
import org.chromium.chrome.browser.xsurface.feed.FeedSurfaceScopeDependencyProvider;
import org.chromium.chrome.browser.xsurface.feed.ResourceFetcher;
import org.chromium.chrome.browser.xsurface_provider.XSurfaceProcessScopeProvider;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feed.proto.wire.ReliabilityLoggingEnums.DiscoverLaunchResult;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.util.List;
import java.util.Locale;
import java.util.function.Supplier;

/** Tests for {@link FeedSurfaceCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({ChromeFeatureList.FEED_CONTAINMENT})
public class FeedSurfaceCoordinatorTest {
    private static final @SurfaceType int SURFACE_TYPE = SurfaceType.NEW_TAB_PAGE;
    private static final long SURFACE_CREATION_TIME_NS = 1234L;
    private static final String FILE_ID_HASH = "fileIdHash";

    private BackgroundImageInfo mBackgroundImageInfo;
    private Bitmap mBitmap;

    @Mock private NtpBackgroundImageCoordinator mBackgroundImageCoordinator;

    private static class TestLifecycleManager extends FeedSurfaceLifecycleManager {
        public TestLifecycleManager(Activity activity, FeedSurfaceCoordinator coordinator) {
            super(activity, coordinator);
        }

        @Override
        public boolean canShow() {
            return true;
        }
    }

    private static class TestSurfaceDelegate implements FeedSurfaceDelegate {
        @Override
        public FeedSurfaceLifecycleManager createStreamLifecycleManager(
                Activity activity, SurfaceCoordinator coordinator, Profile profile) {
            TestLifecycleManager lifecycleManager =
                    new TestLifecycleManager(activity, (FeedSurfaceCoordinator) coordinator);
            return lifecycleManager;
        }

        @Override
        public void sendMotionEventForInputTracking(MotionEvent ev) {}

        @Override
        public boolean onInterceptTouchEvent(MotionEvent e) {
            return false;
        }
    }

    private FeedSurfaceCoordinator mCoordinator;

    private Activity mActivity;
    private RecyclerView mRecyclerView;
    private LinearLayoutManager mLayoutManager;

    // Mocked Direct dependencies.
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private SnapScrollHelper mSnapHelper;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private Supplier<ShareDelegate> mShareDelegateSupplier;
    @Mock private FeedActionDelegate mFeedActionDelegate;

    // Mocked JNI.
    @Mock private FeedSurfaceRendererBridge.Natives mFeedSurfaceRendererBridgeJniMock;

    @Mock private FeedServiceBridge.Natives mFeedServiceBridgeJniMock;
    @Mock private FeedProcessScopeDependencyProvider.Natives mProcessScopeJniMock;
    @Mock private FeedSurfaceScopeDependencyProviderImpl.Natives mSurfaceScopeJniMock;
    @Mock private FeedReliabilityLoggingBridge.Natives mFeedReliabilityLoggingBridgeJniMock;
    @Mock private UserPrefs.Natives mUserPrefsJniMock;

    // Mocked xSurface setup.
    @Mock private ProcessScope mProcessScope;
    @Mock private FeedSurfaceScope mSurfaceScope;
    @Mock private HybridListRenderer mRenderer;
    @Captor private ArgumentCaptor<FeedListContentManager> mContentManagerCaptor;

    // Mocked indirect dependencies.
    @Mock private Profile mProfileMock;
    @Mock private IdentityServicesProvider mIdentityService;
    @Mock private SigninManager mSigninManager;
    @Mock private IdentityManager mIdentityManager;
    @Mock private PrefChangeRegistrar mPrefChangeRegistrar;
    @Mock private PrefService mPrefService;
    @Mock private TemplateUrlService mUrlService;
    @Mock private RecyclerView.Adapter<?> mAdapter;
    @Mock private FeedLaunchReliabilityLogger mLaunchReliabilityLogger;
    @Mock private PrivacyPreferencesManagerImpl mPrivacyPreferencesManager;
    @Mock private Tracker mTracker;
    @Mock private ScrollableContainerDelegate mScrollableContainerDelegate;
    @Mock private EdgeToEdgeController mEdgeToEdgeController;
    @Mock private ModuleRegistry mModuleRegistry;
    @Captor private ArgumentCaptor<EdgeToEdgePadAdjuster> mEdgePadAdjusterCaptor;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    private final SettableNonNullObservableSupplier<Integer> mTabStripHeightSupplier =
            ObservableSuppliers.createNonNull(0);
    private FeedSurfaceMediator mMediatorSpy;
    private int mTabStripHeight;
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier =
            ObservableSuppliers.createMonotonic();

    @Before
    @SuppressWarnings("DirectInvocationOnMock")
    public void setUp() {
        Configuration config = new Configuration();
        config.setLocale(new Locale("en", "US"));
        LocaleUtils.setDefaultLocalesFromConfiguration(config);

        mActivity = Robolectric.buildActivity(Activity.class).get();
        mLayoutManager = new LinearLayoutManager(mActivity);
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        FeedSurfaceRendererBridgeJni.setInstanceForTesting(mFeedSurfaceRendererBridgeJniMock);
        when(mFeedSurfaceRendererBridgeJniMock.init(any(), any(), anyInt(), any()))
                .thenAnswer(inv -> JniUniquePtr.createForTesting(1L));
        FeedServiceBridgeJni.setInstanceForTesting(mFeedServiceBridgeJniMock);
        FeedProcessScopeDependencyProviderJni.setInstanceForTesting(mProcessScopeJniMock);
        FeedSurfaceScopeDependencyProviderImplJni.setInstanceForTesting(mSurfaceScopeJniMock);
        FeedReliabilityLoggingBridgeJni.setInstanceForTesting(mFeedReliabilityLoggingBridgeJniMock);
        when(mFeedReliabilityLoggingBridgeJniMock.init(any()))
                .thenAnswer(inv -> JniUniquePtr.createForTesting(1L));
        UserPrefsJni.setInstanceForTesting(mUserPrefsJniMock);

        when(mFeedServiceBridgeJniMock.getLoadMoreTriggerLookahead()).thenReturn(5);

        // Profile/identity service set up.
        ProfileManager.setLastUsedProfileForTesting(mProfileMock);
        IdentityServicesProvider.setInstanceForTests(mIdentityService);
        when(mIdentityService.getSigninManager(any(Profile.class))).thenReturn(mSigninManager);
        when(mIdentityService.getIdentityManager(any(Profile.class))).thenReturn(mIdentityManager);
        when(mSigninManager.getIdentityManager()).thenReturn(mIdentityManager);

        // Preferences to enable feed.
        FeedSurfaceMediator.setPrefForTest(mPrefChangeRegistrar, mPrefService);
        FeedFeatures.setFakePrefsForTest(mPrefService);
        // We want to make the feed service bridge ignore the ablation flag.
        when(mFeedServiceBridgeJniMock.isEnabled(mProfileMock))
                .thenAnswer(invocation -> mPrefService.getBoolean(Pref.ENABLE_SNIPPETS));
        when(mPrefService.getBoolean(Pref.ENABLE_SNIPPETS)).thenReturn(true);
        when(mPrefService.getBoolean(Pref.ARTICLES_LIST_VISIBLE)).thenReturn(true);
        when(mPrefService.getBoolean(Pref.ENABLE_SNIPPETS_BY_DSE)).thenReturn(true);
        TemplateUrlServiceFactory.setInstanceForTesting(mUrlService);
        when(mPrivacyPreferencesManager.isMetricsReportingEnabled()).thenReturn(true);
        when(mUserPrefsJniMock.get(any(Profile.class))).thenReturn(mPrefService);

        // Resources set up.

        mRecyclerView = new RecyclerView(mActivity);
        mRecyclerView.setAdapter(mAdapter);

        XSurfaceProcessScopeProvider.setProcessScopeForTesting(mProcessScope);

        when(mProcessScope.obtainFeedSurfaceScope(any(FeedSurfaceScopeDependencyProvider.class)))
                .thenReturn(mSurfaceScope);
        when(mSurfaceScope.provideListRenderer()).thenReturn(mRenderer);
        when(mSurfaceScope.getLaunchReliabilityLogger()).thenReturn(mLaunchReliabilityLogger);
        TrackerFactory.setTrackerForTests(mTracker);

        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.CREATED);

        mTabStripHeight = mActivity.getResources().getDimensionPixelSize(R.dimen.tab_strip_height);
        mTabStripHeightSupplier.set(mTabStripHeight);

        mCoordinator = createCoordinator(mRecyclerView);

        mRecyclerView.setLayoutManager(mLayoutManager);

        mMediatorSpy = Mockito.spy(mCoordinator.getMediatorForTesting());
        mCoordinator.setMediatorForTesting(mMediatorSpy);

        // Print logs to stdout.

        mBitmap = Bitmap.createBitmap(100, 100, Bitmap.Config.ARGB_8888);
        mBackgroundImageInfo =
                new BackgroundImageInfo(new Matrix(), new Matrix(), new Point(), new Point());
    }

    @After
    public void tearDown() {
        if (mCoordinator != null) {
            mCoordinator.destroy();
        }
        FeedSurfaceTracker.resetForTesting();
        FeedSurfaceMediator.setPrefForTest(null, null);
    }

    @Test
    public void testInactiveInitially() {
        assertEquals(false, mCoordinator.isActive());
        assertEquals(false, hasStreamBound());
    }

    @Test
    public void testActivate_startupNotCalled() {
        mCoordinator.onSurfaceOpened();

        // Calling to open the surface should not work because startup is not called.
        assertEquals(false, mCoordinator.isActive());
        assertEquals(false, hasStreamBound());
    }

    @Test
    public void testActivate_startupCalled() {
        FeedSurfaceTracker.getForProfile(mProfileMock).startup();

        // Startup should activate the coordinator and bind the feed.
        assertEquals(true, mCoordinator.isActive());
        assertEquals(true, hasStreamBound());
    }

    @Test
    public void testToggleSurfaceOpened() {
        FeedSurfaceTracker.getForProfile(mProfileMock).startup();
        mCoordinator.onSurfaceClosed();

        // Coordinator should be inactive because we closed the surface. Feed is unbound.
        assertEquals(false, mCoordinator.isActive());
        assertEquals(false, hasStreamBound());
    }

    @Test
    public void testDisableReliabilityLogging_metricsReportingDisabled() {
        reset(mLaunchReliabilityLogger);
        mCoordinator.destroy();

        when(mPrivacyPreferencesManager.isMetricsReportingEnabled()).thenReturn(false);
        mCoordinator = createCoordinator(mRecyclerView);

        verify(mLaunchReliabilityLogger, never()).logUiStarting(anyInt(), anyLong());
    }

    @Test
    public void testLogUiStarting() {
        verify(mLaunchReliabilityLogger, times(1))
                .logUiStarting(SURFACE_TYPE, SURFACE_CREATION_TIME_NS);
    }

    @Test
    public void testActivityPaused() {
        when(mLaunchReliabilityLogger.isLaunchInProgress()).thenReturn(true);
        mCoordinator.onActivityPaused();
        verify(mLaunchReliabilityLogger, times(1))
                .logLaunchFinished(anyLong(), eq(DiscoverLaunchResult.FRAGMENT_PAUSED.getNumber()));
    }

    @Test
    public void testActivityResumed() {
        mCoordinator.onActivityResumed();
        verify(mLaunchReliabilityLogger, times(1)).cancelPendingFinished();
    }

    @Test
    public void testOmniboxFocused() {
        when(mLaunchReliabilityLogger.isLaunchInProgress()).thenReturn(true);
        mCoordinator.getReliabilityLogger().onOmniboxFocused();
        verify(mLaunchReliabilityLogger, times(1))
                .pendingFinished(anyLong(), eq(DiscoverLaunchResult.SEARCH_BOX_TAPPED.getNumber()));
    }

    @Test
    public void testVoiceSearch() {
        when(mLaunchReliabilityLogger.isLaunchInProgress()).thenReturn(true);
        mCoordinator.getReliabilityLogger().onVoiceSearch();
        verify(mLaunchReliabilityLogger, times(1))
                .pendingFinished(
                        anyLong(), eq(DiscoverLaunchResult.VOICE_SEARCH_TAPPED.getNumber()));
    }

    @Test
    public void testUrlFocusChange() {
        when(mLaunchReliabilityLogger.isLaunchInProgress()).thenReturn(true);
        mCoordinator.getReliabilityLogger().onUrlFocusChange(/* hasFocus= */ true);
        verify(mLaunchReliabilityLogger, never()).cancelPendingFinished();

        mCoordinator.getReliabilityLogger().onUrlFocusChange(/* hasFocus= */ false);
        verify(mLaunchReliabilityLogger, times(1)).cancelPendingFinished();
    }

    @Test
    public void testSetupHeaders_feedOn() {
        mCoordinator.setupHeaders(true);
        // Item count contains: feed header only
        assertEquals(1, mContentManagerCaptor.getValue().getItemCount());
    }

    @Test
    public void testSetupHeaders_feedOff() {
        mCoordinator.setupHeaders(false);
        // Item count contains: nothing, since ntp header is null
        assertEquals(0, mContentManagerCaptor.getValue().getItemCount());
    }

    @Test
    public void testNonSwipeRefresh() {
        mCoordinator.nonSwipeRefresh();
        verify(mMediatorSpy).manualRefresh(any());
        verify(mLaunchReliabilityLogger, times(1)).logManualRefresh(anyLong());
    }

    @Test
    public void testOnRefresh() {
        mCoordinator.onRefresh();
        verify(mMediatorSpy).manualRefresh(any());
        verify(mLaunchReliabilityLogger, times(1)).logManualRefresh(anyLong());
    }

    @Test
    public void testReload() {
        mCoordinator.reload();
        verify(mMediatorSpy).manualRefresh(any());
        verify(mLaunchReliabilityLogger, times(1)).logManualRefresh(anyLong());
    }

    @Test
    public void testSetUpLaunchReliabilityLogger() {
        reset(mLaunchReliabilityLogger);
        mCoordinator.destroy();
        when(mPrivacyPreferencesManager.isMetricsReportingEnabled()).thenReturn(true);
        mCoordinator = createCoordinator(mRecyclerView);

        verify(mLaunchReliabilityLogger, times(1))
                .logUiStarting(SURFACE_TYPE, SURFACE_CREATION_TIME_NS);
    }

    @Test
    public void testTabStripHeightChangeCallback() {
        assertEquals(
                "Top padding of root view should be updated when tab strip height changes.",
                mTabStripHeight,
                mCoordinator.getRootViewForTesting().getPaddingTop());
    }

    @Test
    public void testEdgeToEdge() {
        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);
        verify(mEdgeToEdgeController).registerAdjuster(mEdgePadAdjusterCaptor.capture());

        mEdgePadAdjusterCaptor.getValue().overrideBottomInset(100);
        assertFalse(
                "Recycler view should clip to padding when edge to edge.",
                mCoordinator.getRecyclerView().getClipToPadding());
        assertEquals(
                "Padding is different.", 100, mCoordinator.getRecyclerView().getPaddingBottom());

        mEdgePadAdjusterCaptor.getValue().overrideBottomInset(0);
        assertTrue(
                "Recycler view should no longer clip to padding when not drawing to edge.",
                mCoordinator.getRecyclerView().getClipToPadding());
        assertEquals(
                "Padding should be reset.", 0, mCoordinator.getRecyclerView().getPaddingBottom());
    }

    @Test
    public void testSetBackground_withImageFromDisk_delegatesToView() {
        mCoordinator.setBackgroundImageCoordinatorForTesting(mBackgroundImageCoordinator);
        NtpCustomizationConfigManager configManager = NtpCustomizationConfigManager.getInstance();
        configManager.setBackgroundTypeForTesting(CHROME_COLOR);

        NtpBackgroundDataUploadImage uploadImageData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        mBackgroundImageInfo,
                        mBitmap,
                        /* primaryColor= */ null,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        configManager.onBackgroundDataChanged(mActivity, uploadImageData);

        // Verifies the coordinator delegates the setBackground call to the custom view.
        verify(mBackgroundImageCoordinator)
                .setBackground(eq(mBitmap), eq(mBackgroundImageInfo), eq(IMAGE_FROM_DISK));
        configManager.resetForTesting();
    }

    @Test
    public void testSetBackground_withColor_setsBackgroundColor() {
        mCoordinator.setBackgroundImageCoordinatorForTesting(mBackgroundImageCoordinator);
        NtpCustomizationConfigManager configManager = NtpCustomizationConfigManager.getInstance();
        @ColorInt int backgroundColor = Color.BLUE;
        NtpBackgroundDataCustomizedColor colorData =
                new NtpBackgroundDataCustomizedColor(
                        PlatformType.ANDROID,
                        new NtpThemeColorFromHexInfo(backgroundColor, Color.RED));
        configManager.onBackgroundDataChanged(mActivity, colorData);

        assertEquals(backgroundColor, ((ColorDrawable) mRecyclerView.getBackground()).getColor());
        verify(mBackgroundImageCoordinator).clearBackground();
        configManager.resetForTesting();
    }

    @Test
    public void testSetBackground_disabledByPolicy() {
        assertNotNull(mCoordinator.getNtpBackgroundImageCoordinatorForTesting());
        mCoordinator.destroy();

        NtpCustomizationPolicyManager policyManager = mock(NtpCustomizationPolicyManager.class);
        NtpCustomizationPolicyManager.setInstanceForTesting(policyManager);
        when(policyManager.isNtpCustomBackgroundEnabled()).thenReturn(false);

        mCoordinator = createCoordinator(mRecyclerView);
        assertNull(mCoordinator.getNtpBackgroundImageCoordinatorForTesting());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testNtpCustomizationButtonCreated() {
        assertNotNull(
                "NTP customization button should be created.",
                mCoordinator.getNtpCustomizationButtonForTesting());
    }

    @Test
    public void testDestroy() {
        mCoordinator.onSurfaceOpened();
        mCoordinator.setBackgroundImageCoordinatorForTesting(mBackgroundImageCoordinator);
        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);
        verify(mEdgeToEdgeController).registerAdjuster(any());

        // Observer is added in FeedSurfaceCoordinator constructor.
        assertEquals(1, mTabStripHeightSupplier.getObserverCount());
        assertNotNull(mRecyclerView.getItemAnimator());
        assertEquals(1, mContentManagerCaptor.getValue().getItemCount());

        mCoordinator.destroy();

        verify(mMediatorSpy).destroy();
        verify(mRenderer).unbind();
        verify(mBackgroundImageCoordinator).destroy();
        verify(mFeedActionDelegate).destroy();
        verify(mEdgeToEdgeController).unregisterAdjuster(any());
        assertEquals(0, mContentManagerCaptor.getValue().getItemCount());
        assertFalse(
                FeedSurfaceTracker.getForProfile(mProfileMock)
                        .mCoordinators
                        .contains(mCoordinator));
        assertEquals(0, mTabStripHeightSupplier.getObserverCount());
        assertNull(mRecyclerView.getItemAnimator());
        assertEquals(0, mCoordinator.getRootViewForTesting().getChildCount());

        mCoordinator = null;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.WIDE_SCREEN_FEED_FOR_FOLDABLES)
    public void testOnSurfaceOpened_wideScreenStateChanged() {
        DeviceInfo.setIsFoldableForTesting(true);
        when(mPrefService.getBoolean(Pref.FEED_PREVIOUS_WIDESCREEN_STATE)).thenReturn(false);

        FeedSurfaceTracker.getForProfile(mProfileMock).startup();

        verify(mMediatorSpy).manualRefresh(any());
        verify(mPrefService).setBoolean(Pref.FEED_PREVIOUS_WIDESCREEN_STATE, true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.WIDE_SCREEN_FEED_FOR_FOLDABLES)
    public void testOnSurfaceOpened_wideScreenStateNotChanged() {
        DeviceInfo.setIsFoldableForTesting(true);
        when(mPrefService.getBoolean(Pref.FEED_PREVIOUS_WIDESCREEN_STATE)).thenReturn(true);

        FeedSurfaceTracker.getForProfile(mProfileMock).startup();

        verify(mMediatorSpy, never()).manualRefresh(any());
        verify(mPrefService, never())
                .setBoolean(eq(Pref.FEED_PREVIOUS_WIDESCREEN_STATE), anyBoolean());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.WIDE_SCREEN_FEED_FOR_FOLDABLES)
    public void testOnSurfaceOpened_wideScreenStateChanged_featureDisabled() {
        DeviceInfo.setIsFoldableForTesting(true);
        when(mPrefService.getBoolean(Pref.FEED_PREVIOUS_WIDESCREEN_STATE)).thenReturn(true);

        FeedSurfaceTracker.getForProfile(mProfileMock).startup();

        verify(mMediatorSpy).manualRefresh(any());
        verify(mPrefService).setBoolean(Pref.FEED_PREVIOUS_WIDESCREEN_STATE, false);
    }

    @Test
    public void testDestroy_WithSwipeRefreshLayout() {
        mCoordinator.destroy();

        FeedSwipeRefreshLayout swipeRefreshLayout =
                FeedSwipeRefreshLayout.create(mActivity, View.NO_ID);
        mCoordinator =
                new FeedSurfaceCoordinator(
                        mActivity,
                        mSnackbarManager,
                        mWindowAndroid,
                        mSnapHelper,
                        /* ntpHeader= */ null,
                        /* toolbarHeight= */ 10,
                        false,
                        new TestSurfaceDelegate(),
                        mProfileMock,
                        mBottomSheetController,
                        mShareDelegateSupplier,
                        mScrollableContainerDelegate,
                        mPrivacyPreferencesManager,
                        SupplierUtils.ofNull(),
                        SURFACE_CREATION_TIME_NS,
                        swipeRefreshLayout,
                        /* overScrollDisabled= */ false,
                        () -> mFeedActionDelegate,
                        mTabStripHeightSupplier,
                        mEdgeToEdgeSupplier,
                        mModuleRegistry);

        swipeRefreshLayout.enableSwipe(/* scrollableContainerDelegate= */ null);
        swipeRefreshLayout.setRefreshing(true);
        assertTrue(swipeRefreshLayout.isEnabled());
        assertTrue(swipeRefreshLayout.isRefreshing());
        assertTrue(swipeRefreshLayout.getRefreshListenersForTesting().hasObserver(mCoordinator));

        mCoordinator.destroy();

        assertFalse(swipeRefreshLayout.getRefreshListenersForTesting().hasObserver(mCoordinator));
        assertFalse(swipeRefreshLayout.isRefreshing());
        assertFalse(swipeRefreshLayout.isEnabled());

        mCoordinator = null;
    }

    @Test
    public void testRootViewFocusabilityAndTapRequestsFocus() {
        FrameLayout rootView = mCoordinator.getRootViewForTesting();
        assertTrue(rootView.isFocusable());
        assertTrue(rootView.isFocusableInTouchMode());
        assertFalse(rootView.getDefaultFocusHighlightEnabled());

        View otherView = new View(mActivity);
        otherView.setFocusableInTouchMode(true);
        rootView.addView(otherView);
        otherView.requestFocus();
        assertTrue(otherView.isFocused());
        assertFalse(rootView.isFocused());

        long downTime = SystemClock.uptimeMillis();
        MotionEvent downEvent =
                MotionEvent.obtain(
                        /* downTime= */ downTime,
                        /* eventTime= */ downTime,
                        /* action= */ MotionEvent.ACTION_DOWN,
                        /* x= */ 100f,
                        /* y= */ 100f,
                        /* metaState= */ 0);
        rootView.dispatchTouchEvent(downEvent);
        assertTrue(rootView.isFocused());
        assertFalse(otherView.isFocused());
        downEvent.recycle();
    }

    @Test
    public void testHasDrawnFrame() {
        assertFalse(mCoordinator.hasDrawnFrame());
        mCoordinator.getView().draw(new Canvas());
        assertTrue(mCoordinator.hasDrawnFrame());
    }

    @Test
    public void testProcessViewActionUsesCoordinatorProfile() {
        ProfileManager.setLastUsedProfileForTesting(mock(Profile.class));
        ArgumentCaptor<FeedSurfaceScopeDependencyProvider> dependencyProviderCaptor =
                ArgumentCaptor.forClass(FeedSurfaceScopeDependencyProvider.class);
        verify(mProcessScope, Mockito.atLeastOnce())
                .obtainFeedSurfaceScope(dependencyProviderCaptor.capture());
        byte[] actionData = new byte[] {1, 2, 3};

        dependencyProviderCaptor
                .getValue()
                .processViewAction(
                        actionData,
                        new FeedLoggingParameters(
                                /* clientInstanceId= */ "instance-id",
                                /* accountName= */ "account",
                                /* loggingEnabled= */ true,
                                /* viewActionsEnabled= */ true,
                                /* rootEventId= */ new byte[] {5}));

        verify(mProcessScopeJniMock).processViewAction(eq(mProfileMock), eq(actionData), any());
    }

    @Test
    public void testAsyncDataFetcherUsesCoordinatorProfile() {
        ProfileManager.setLastUsedProfileForTesting(mock(Profile.class));
        ArgumentCaptor<FeedSurfaceScopeDependencyProvider> dependencyProviderCaptor =
                ArgumentCaptor.forClass(FeedSurfaceScopeDependencyProvider.class);
        verify(mProcessScope, Mockito.atLeastOnce())
                .obtainFeedSurfaceScope(dependencyProviderCaptor.capture());
        ResourceFetcher.Request request = new ResourceFetcher.Request();
        request.uri = "https://example.com/feed";
        request.method = "GET";
        request.headers = List.of();

        dependencyProviderCaptor.getValue().getAsyncDataFetcher().fetch(request, response -> {});
        ShadowLooper.runUiThreadTasks();

        verify(mSurfaceScopeJniMock)
                .fetchResource(
                        eq(mProfileMock),
                        eq(new GURL("https://example.com/feed")),
                        eq("GET"),
                        any(),
                        isNull(),
                        any());
    }

    @Test
    public void testIsSignedInUsesCoordinatorProfile() {
        ProfileManager.setLastUsedProfileForTesting(mock(Profile.class));
        when(mFeedServiceBridgeJniMock.isSignedIn(mProfileMock)).thenReturn(true);

        assertTrue(mCoordinator.isSignedIn());
        verify(mFeedServiceBridgeJniMock).isSignedIn(mProfileMock);
    }

    @Test
    public void testFeedFeaturesIsFeedEnabledUsesProvidedProfile() {
        Profile otherProfile = mock(Profile.class);
        ProfileManager.setLastUsedProfileForTesting(mProfileMock);
        when(mFeedServiceBridgeJniMock.isEnabled(otherProfile)).thenReturn(true);

        assertTrue(FeedFeatures.isFeedEnabled(otherProfile));
        verify(mFeedServiceBridgeJniMock).isEnabled(otherProfile);
    }

    @Test
    public void testStartupScopedToProfile() {
        Profile otherProfile = mock(Profile.class);
        SurfaceCoordinator otherCoordinator = mock(SurfaceCoordinator.class);
        FeedSurfaceTracker otherTracker = FeedSurfaceTracker.getForProfile(otherProfile);
        FeedSurfaceTracker tracker = FeedSurfaceTracker.getForProfile(mProfileMock);
        otherTracker.trackSurface(otherCoordinator);
        try {
            otherTracker.startup();
            // Calling startup again for the same profile should be a no-op.
            otherTracker.startup();

            verify(mFeedServiceBridgeJniMock, times(1)).startup(otherProfile);
            verify(mFeedServiceBridgeJniMock, never()).startup(mProfileMock);
            verify(otherCoordinator, times(1)).onSurfaceOpened();
            mCoordinator.onSurfaceOpened();
            assertFalse(mCoordinator.isActive());

            tracker.startup();

            verify(mFeedServiceBridgeJniMock, times(1)).startup(mProfileMock);
            assertTrue(mCoordinator.isActive());
            verify(otherCoordinator, times(1)).onSurfaceOpened();
        } finally {
            otherTracker.untrackSurface(otherCoordinator);
        }
    }

    @Test
    public void testClearAllScopedToProfile() {
        Profile otherProfile = mock(Profile.class);
        SurfaceCoordinator otherCoordinator = mock(SurfaceCoordinator.class);
        when(otherCoordinator.isActive()).thenReturn(true);
        FeedSurfaceTracker otherTracker = FeedSurfaceTracker.getForProfile(otherProfile);
        otherTracker.trackSurface(otherCoordinator);
        try {
            FeedSurfaceTracker.getForProfile(mProfileMock).startup();
            assertTrue(mCoordinator.isActive());
            clearInvocations(mMediatorSpy);

            FeedServiceBridge.clearAll(otherProfile);

            verify(otherCoordinator).onSurfaceClosed();
            verify(otherCoordinator).onSurfaceOpened();
            verify(mProcessScope).resetAccount();
            verify(mMediatorSpy, never()).onSurfaceClosed();
            verify(mMediatorSpy, never()).onSurfaceOpened();
            assertTrue(mCoordinator.isActive());
        } finally {
            otherTracker.untrackSurface(otherCoordinator);
        }
    }

    private boolean hasStreamBound() {
        if (mCoordinator.getMediatorForTesting().getCurrentStreamForTesting() == null) {
            return false;
        }
        return ((FeedStream) mCoordinator.getMediatorForTesting().getCurrentStreamForTesting())
                .isBound();
    }

    private FeedSurfaceCoordinator createCoordinator(RecyclerView recyclerview) {
        when(mRenderer.bind(mContentManagerCaptor.capture(), isNull(), anyInt()))
                .thenReturn(recyclerview);
        doReturn(mAdapter).when(mRenderer).getAdapter();
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
        return new FeedSurfaceCoordinator(
                mActivity,
                mSnackbarManager,
                mWindowAndroid,
                mSnapHelper,
                null,
                0,
                false,
                new TestSurfaceDelegate(),
                mProfileMock,
                mBottomSheetController,
                mShareDelegateSupplier,
                mScrollableContainerDelegate,
                mPrivacyPreferencesManager,
                () -> {
                    return null;
                },
                SURFACE_CREATION_TIME_NS,
                null,
                false,
                () -> mFeedActionDelegate,
                mTabStripHeightSupplier,
                mEdgeToEdgeSupplier,
                mModuleRegistry);
    }
}
