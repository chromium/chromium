// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabbed_mode;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.graphics.Color;
import android.os.Looper;
import android.view.View;
import android.view.ViewStub;
import android.widget.FrameLayout;

import androidx.appcompat.app.AppCompatActivity;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Spy;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadow.api.Shadow;
import org.robolectric.shadows.ShadowContextImpl;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.BaseSwitches;
import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.base.CommandLine;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.DeferredStartupHandler;
import org.chromium.chrome.browser.app.metrics.LaunchCauseMetrics.LaunchCause;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.ImmersiveModeMetrics;
import org.chromium.chrome.browser.fullscreen.ImmersiveModeMetrics.ImmersiveModeEntryMethod;
import org.chromium.chrome.browser.fullscreen.ImmersiveModeMetrics.ImmersiveModeExitReason;
import org.chromium.chrome.browser.gesturenav.BackActionDelegate.ActionType;
import org.chromium.chrome.browser.history.IncognitoHistoryDisclaimerCoordinator;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.ActivityResultWithNativeObserver;
import org.chromium.chrome.browser.lifecycle.PauseResumeWithNativeObserver;
import org.chromium.chrome.browser.messages.MessageContainerCoordinator;
import org.chromium.chrome.browser.multiwindow.MultiWindowModeStateDispatcher;
import org.chromium.chrome.browser.multiwindow.MultiWindowTestUtils;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.net.connectivitydetector.ConnectivityDetector;
import org.chromium.chrome.browser.offlinepages.indicator.OfflineIndicatorControllerV2;
import org.chromium.chrome.browser.omaha.UpdateMenuItemHelper;
import org.chromium.chrome.browser.omaha.inline.InAppUpdateController;
import org.chromium.chrome.browser.omaha.inline.InAppUpdateDiscoveryEvent;
import org.chromium.chrome.browser.omaha.inline.InAppUpdateRestartScheduler;
import org.chromium.chrome.browser.pdf.PdfPage;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.reader_mode.ReaderModeBottomSheetManager;
import org.chromium.chrome.browser.status_indicator.StatusIndicatorCoordinator;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabAssociatedApp;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherBackPressHandlerManager;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabsActionDelegate;
import org.chromium.chrome.browser.toolbar.ToolbarIntentMetadata;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.browser.ui.RootUiCoordinator;
import org.chromium.chrome.browser.ui.appmenu.AppMenuBlocker;
import org.chromium.chrome.browser.ui.appmenu.AppMenuCoordinator;
import org.chromium.chrome.browser.ui.appmenu.AppMenuDelegate;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.browser.ui.bottombar.BottomBarHostManager;
import org.chromium.chrome.browser.ui.edge_to_edge.TopInsetProvider;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.chrome.browser.ui.system.StatusBarColorController.StatusBarColorProvider;
import org.chromium.components.browser_ui.accessibility.PageZoomBarCoordinator;
import org.chromium.components.browser_ui.adaptive_ui.AdaptiveUiController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.components.browser_ui.widget.loading.LoadingFullscreenCoordinator;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.textbubble.TextBubble;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.ukm.UkmRecorder;
import org.chromium.components.ukm.UkmRecorderJni;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.net.NetworkChangeNotifier;
import org.chromium.ui.base.ActivityKeyboardVisibilityDelegate;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.edge_to_edge.EdgeToEdgeManager;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.JUnitTestGURLs;

import java.lang.ref.WeakReference;
import java.util.Collections;
import java.util.Set;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for {@link TabbedRootUiCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabbedRootUiCoordinatorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BrowserControlsManager mBrowserControlsManager;
    @Mock private ActivityWindowAndroid mWindowAndroid;
    @Mock private ActivityResultTracker mActivityResultTracker;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private MultiWindowModeStateDispatcher mMultiWindowModeStateDispatcher;
    @Mock private MenuOrKeyboardActionController mMenuOrKeyboardActionController;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private AppMenuBlocker mAppMenuBlocker;
    @Mock private FullscreenManager mFullscreenManager;
    @Mock private TopInsetProvider mTopInsetProvider;
    @Mock private AppMenuDelegate mAppMenuDelegate;
    @Mock private StatusBarColorProvider mStatusBarColorProvider;
    @Mock private IntentRequestTracker mIntentRequestTracker;
    @Mock private InsetObserver mInsetObserver;
    @Mock private BackPressManager mBackPressManager;
    @Mock private EdgeToEdgeManager mEdgeToEdgeManager;
    @Mock private VerticalTabsActionDelegate mVerticalTabsActionDelegate;
    @Mock private ScrimManager mScrimManager;
    @Mock private Profile mOriginalProfile;
    @Mock private Profile mCurrentProfile;
    @Mock private UpdateMenuItemHelper mUpdateMenuItemHelper;
    @Mock private InAppUpdateController mMockInAppUpdateController;
    @Mock private DeferredStartupHandler mDeferredStartupHandler;
    @Mock private Tracker mTracker;
    @Mock private MockTab mTab;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private TabCreator mTabCreator;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJni;
    @Mock private UserPrefs.Natives mUserPrefsJni;
    @Mock private PrefService mPrefService;
    @Mock private ManagedBottomSheetController mBottomSheetController;
    @Mock private ToolbarManager mToolbarManager;
    @Mock private LayoutStateProvider mLayoutStateProvider;
    @Mock private MessageContainerCoordinator mMessageContainerCoordinator;
    @Mock private AppMenuCoordinator mAppMenuCoordinator;
    @Mock private AppMenuHandler mAppMenuHandler;
    @Mock private ActivityKeyboardVisibilityDelegate mKeyboardVisibilityDelegate;
    @Mock private PdfPage mPdfPage;
    @Mock private WebContents mWebContents;
    @Mock private UkmRecorder.Natives mUkmRecorderJniMock;
    @Mock private FaviconHelper.Natives mFaviconHelperJni;
    @Mock private PageZoomBarCoordinator mPageZoomBarCoordinator;

    @Captor private ArgumentCaptor<Runnable> mRunnableCaptor;
    @Captor private ArgumentCaptor<Callback<Boolean>> mBooleanCallbackCaptor;
    @Captor private ArgumentCaptor<TabGroupSyncService.Observer> mTabGroupSyncObserverCaptor;
    @Spy private Callback<Boolean> mSyncReadyCallback;
    @Spy private Callback<Boolean> mPostSyncReadyCallback;

    private AppCompatActivity mActivity;
    private TestTabbedRootUiCoordinator mCoordinator;
    private final ActivityTabProvider mActivityTabProvider = new ActivityTabProvider();

    private final SettableMonotonicObservableSupplier<Profile> mProfileSupplier =
            ObservableSuppliers.createMonotonic();
    private SettableMonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier;
    private OneshotSupplierImpl<ToolbarIntentMetadata> mIntentMetadataOneshotSupplier;
    private OneshotSupplierImpl<LayoutStateProvider> mLayoutStateProviderSupplier;
    private final AtomicBoolean mIsWarmOnResume = new AtomicBoolean(true);
    private boolean mIsInOverviewMode;

    @Before
    public void setUp() {
        ActivityController<TestActivity> activityController =
                Robolectric.buildActivity(TestActivity.class);
        activityController.get().setTheme(R.style.Theme_BrowserUI_DayNight);
        mActivity = activityController.create().get();

        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(new UnownedUserDataHost());
        // Lenient because Adaptive UI only reads the context when its flag is on, and
        // Chrome-branded builds ignore the flag's defaultValueInTests.
        lenient().when(mWindowAndroid.getContext()).thenReturn(new WeakReference<>(mActivity));
        when(mBrowserControlsManager.getBrowserVisibilityDelegate())
                .thenReturn(
                        new BrowserStateBrowserControlsVisibilityDelegate(
                                ObservableSuppliers.alwaysFalse()));
        when(mFullscreenManager.getPersistentFullscreenModeSupplier())
                .thenReturn(ObservableSuppliers.alwaysFalse());

        DeferredStartupHandler.setInstanceForTests(mDeferredStartupHandler);
        UpdateMenuItemHelper.setInstanceForTesting(mUpdateMenuItemHelper);
        TrackerFactory.setTrackerForTests(mTracker);

        mProfileSupplier.set(mCurrentProfile);
        mTabModelSelectorSupplier = ObservableSuppliers.createMonotonic();
        mCoordinator =
                createCoordinator(/* bottomBarHostManager= */ null, mTabModelSelectorSupplier);
        mCoordinator.setScrimManagerForTesting(mScrimManager);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_HISTORY)
    public void testIncognitoHistoryDisclaimerCoordinator_lifecycleAndDesktopGate() {
        DeviceInfo.setIsDesktopForTesting(false);
        mCoordinator.maybeInitIncognitoHistoryDisclaimerCoordinator();
        assertNull(IncognitoHistoryDisclaimerCoordinator.getForWindowForTesting(mWindowAndroid));

        DeviceInfo.setIsDesktopForTesting(true);
        mCoordinator.maybeInitIncognitoHistoryDisclaimerCoordinator();
        assertNotNull(IncognitoHistoryDisclaimerCoordinator.getForWindowForTesting(mWindowAndroid));

        mCoordinator.onDestroy();
        assertNull(IncognitoHistoryDisclaimerCoordinator.getForWindowForTesting(mWindowAndroid));
    }

    /**
     * The loading fullscreen coordinator is created lazily on the first call to {@link
     * TabbedRootUiCoordinator#getLoadingFullscreenCoordinator()}. Its only client, the
     * collaboration controller delegate factory, can run after the coordinator was destroyed, and
     * the coordinator must not be resurrected then because {@link RootUiCoordinator#onDestroy()}
     * clears the activity reference.
     */
    @Test
    public void testGetLoadingFullscreenCoordinatorAfterDestroy() {
        AtomicInteger inflateCount = attachLoadingStub();

        mCoordinator.onDestroy();

        assertNull(mCoordinator.getLoadingFullscreenCoordinator());
        assertEquals(0, inflateCount.get());
    }

    /**
     * Once created, {@link TabbedRootUiCoordinator#onDestroy()} tears down the loading fullscreen
     * coordinator and clears the activity so later requests withhold it rather than inflating the
     * spent view stub again.
     */
    @Test
    public void testGetLoadingFullscreenCoordinatorAfterDestroy_alreadyCreated() {
        attachLoadingStub();
        assertNotNull(mCoordinator.getLoadingFullscreenCoordinator());

        mCoordinator.onDestroy();

        assertNull(mCoordinator.getLoadingFullscreenCoordinator());
    }

    /**
     * The loading fullscreen coordinator is created at most once: the loading view stub is consumed
     * by the first inflation, so every later call must hand back the existing instance instead of
     * inflating the stub a second time.
     */
    @Test
    public void testGetLoadingFullscreenCoordinator_cachesResultAfterFirstCreation() {
        AtomicInteger inflateCount = attachLoadingStub();

        LoadingFullscreenCoordinator first = mCoordinator.getLoadingFullscreenCoordinator();
        LoadingFullscreenCoordinator second = mCoordinator.getLoadingFullscreenCoordinator();

        assertNotNull(first);
        assertSame(first, second);
        assertEquals(1, inflateCount.get());
    }

    @Test
    public void testInAppUpdate_handleMenuOrKeyboardAction_updateMenuId_delegatesToHelper() {
        when(mCurrentProfile.getOriginalProfile()).thenReturn(mOriginalProfile);
        mCoordinator.setInAppUpdateControllerForTesting(mMockInAppUpdateController);

        boolean handled =
                mCoordinator.handleMenuOrKeyboardAction(R.id.update_menu_id, /* fromMenu= */ true);

        assertTrue(handled);
        verify(mCurrentProfile).getOriginalProfile();
        verify(mUpdateMenuItemHelper).onMenuItemClicked(mActivity, mMockInAppUpdateController);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void
            testInAppUpdate_initObserversAndScheduleDeferredStartup_registersObserversAndAddsDeferredTask() {
        InAppUpdateRestartScheduler mockScheduler = mock(InAppUpdateRestartScheduler.class);
        InAppUpdateRestartScheduler.setInstanceForTesting(mockScheduler);

        mCoordinator.scheduleInAppUpdateDeferredStartup();

        assertNotNull(mCoordinator.getActivityResultObserverForTesting());
        assertNotNull(mCoordinator.getResumeObserverForTesting());
        verify(mActivityLifecycleDispatcher)
                .register(mCoordinator.getActivityResultObserverForTesting());
        verify(mActivityLifecycleDispatcher).register(mCoordinator.getResumeObserverForTesting());
        verify(mDeferredStartupHandler).addDeferredTask(mRunnableCaptor.capture());

        // Deferred task execution starts scheduler.
        mRunnableCaptor.getValue().run();
        verify(mockScheduler).start();

        // Verify idempotency: a second call does not queue another deferred task.
        clearInvocations(mDeferredStartupHandler);
        mCoordinator.scheduleInAppUpdateDeferredStartup();
        verify(mDeferredStartupHandler, never()).addDeferredTask(any());
    }

    @Test
    public void testInAppUpdate_activityResultObserver_forwardsResultToController() {
        mCoordinator.setInAppUpdateControllerForTesting(mMockInAppUpdateController);
        ActivityResultWithNativeObserver observer =
                mCoordinator.getActivityResultObserverForTesting();
        assertNotNull(observer);

        // Matching request code forwards to controller.
        observer.onActivityResultWithNative(
                InAppUpdateController.REQUEST_CODE_IN_APP_UPDATE, Activity.RESULT_OK, null);
        verify(mMockInAppUpdateController)
                .handleActivityResult(
                        InAppUpdateController.REQUEST_CODE_IN_APP_UPDATE, Activity.RESULT_OK);

        // Unrelated request code does not forward.
        observer.onActivityResultWithNative(99999, Activity.RESULT_CANCELED, null);
        verify(mMockInAppUpdateController, never()).handleActivityResult(eq(99999), anyInt());
    }

    @Test
    public void testInAppUpdate_resumeObserver_resumesWarmOnly() {
        mCoordinator.setInAppUpdateControllerForTesting(mMockInAppUpdateController);
        PauseResumeWithNativeObserver observer = mCoordinator.getResumeObserverForTesting();
        assertNotNull(observer);

        // When cold/not warm on resume, controller.onResume() is not called.
        mIsWarmOnResume.set(false);
        observer.onResumeWithNative();
        verify(mMockInAppUpdateController, never()).onResume();

        // When warm on resume, controller.onResume() is called.
        mIsWarmOnResume.set(true);
        observer.onResumeWithNative();
        verify(mMockInAppUpdateController).onResume();
    }

    @Test
    public void testInAppUpdate_destroy_unregistersObserversAndCleansUpController() {
        mCoordinator.setInAppUpdateControllerForTesting(mMockInAppUpdateController);
        ActivityResultWithNativeObserver activityResultObserver =
                mCoordinator.getActivityResultObserverForTesting();
        PauseResumeWithNativeObserver resumeObserver = mCoordinator.getResumeObserverForTesting();
        assertNotNull(activityResultObserver);
        assertNotNull(resumeObserver);

        mCoordinator.onDestroy();

        verify(mActivityLifecycleDispatcher).unregister(activityResultObserver);
        verify(mActivityLifecycleDispatcher).unregister(resumeObserver);
        verify(mMockInAppUpdateController).destroy();
        assertNull(mCoordinator.getInAppUpdateControllerForTesting());
        assertNull(mCoordinator.getActivityResultObserverForTesting());
        assertNull(mCoordinator.getResumeObserverForTesting());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testInAppUpdate_featureDisabled_noControllerCreated() {
        mCoordinator.scheduleInAppUpdateDeferredStartup();

        assertNull(mCoordinator.getInAppUpdateControllerForTesting());
        verify(mDeferredStartupHandler, never()).addDeferredTask(any());

        ActivityResultWithNativeObserver observer =
                mCoordinator.getActivityResultObserverForTesting();
        assertNotNull(observer);
        observer.onActivityResultWithNative(
                InAppUpdateController.REQUEST_CODE_IN_APP_UPDATE, Activity.RESULT_OK, null);
        assertNull(mCoordinator.getInAppUpdateControllerForTesting());

        PauseResumeWithNativeObserver resumeObserver = mCoordinator.getResumeObserverForTesting();
        assertNotNull(resumeObserver);
        resumeObserver.onResumeWithNative();
        assertNull(mCoordinator.getInAppUpdateControllerForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testInAppUpdate_deferredStartupAfterDestroy_doesNotRunOrResurrectController() {
        InAppUpdateRestartScheduler mockScheduler = mock(InAppUpdateRestartScheduler.class);
        InAppUpdateRestartScheduler.setInstanceForTesting(mockScheduler);

        mCoordinator.scheduleInAppUpdateDeferredStartup();
        verify(mDeferredStartupHandler).addDeferredTask(mRunnableCaptor.capture());

        // Simulate coordinator destruction before deferred startup task executes.
        mCoordinator.onDestroy();

        // The task is canceled when the coordinator is destroyed, so running it afterwards does
        // nothing: no scheduler start, no exception and no new controller. This covers the
        // post-destroy behavior only. Whether the queued task still keeps the coordinator
        // reachable is covered by LeakCanary in instrumentation tests.
        mRunnableCaptor.getValue().run();
        verify(mockScheduler, never()).start();
        assertNull(mCoordinator.getInAppUpdateControllerForTesting());

        // A destroyed coordinator does not queue the task again.
        clearInvocations(mDeferredStartupHandler);
        mCoordinator.scheduleInAppUpdateDeferredStartup();
        verify(mDeferredStartupHandler, never()).addDeferredTask(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testInAppUpdate_scheduleAfterDestroy_doesNotQueueTask() {
        // Covers a coordinator that is destroyed before the startup check was ever scheduled. Its
        // CallbackController is destroyed by then and asserts if asked to wrap a new task.
        mCoordinator.onDestroy();

        mCoordinator.scheduleInAppUpdateDeferredStartup();
        verify(mDeferredStartupHandler, never()).addDeferredTask(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testInAppUpdate_scheduleWhenFinishing_doesNotQueueTask() {
        mActivity.finish();

        mCoordinator.scheduleInAppUpdateDeferredStartup();
        verify(mDeferredStartupHandler, never()).addDeferredTask(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void testGetOrCreateInAppUpdateController_afterDestroy_returnsNull() {
        mCoordinator.onDestroy();
        assertNull(mCoordinator.getOrCreateInAppUpdateController());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_UPDATE_FLOW)
    public void
            testGetOrCreateInAppUpdateController_whenActivityFinishingOrDestroyed_returnsNull() {
        // Active activity creates controller.
        assertNotNull(mCoordinator.getOrCreateInAppUpdateController());

        // When finishing, returns null and does not resurrect if cleared.
        mCoordinator.setInAppUpdateControllerForTesting(null);
        mActivity.finish();
        assertNull(mCoordinator.getOrCreateInAppUpdateController());
    }

    private void setClearInAppUpdateDiscoveryUiState() {
        setClearInAppUpdateDiscoveryUiState(
                new ToolbarIntentMetadata(
                        /* isMainIntentFromLauncher= */ true, /* isIntentWithEffect= */ false),
                /* setTabModelSelector= */ true);
    }

    private void setClearInAppUpdateDiscoveryUiState(
            @Nullable ToolbarIntentMetadata intentMetadata, boolean setTabModelSelector) {
        if (intentMetadata != null) {
            mIntentMetadataOneshotSupplier.set(intentMetadata);
        }
        FirstRunStatus.setFirstRunFlowComplete(true);
        FirstRunStatus.setFirstRunTriggeredForTesting(false);
        lenient().when(mModalDialogManager.isShowing()).thenReturn(false);
        mCoordinator.setBottomSheetControllerOverride(mBottomSheetController);
        lenient().when(mBottomSheetController.getSheetState()).thenReturn(SheetState.HIDDEN);
        mCoordinator.setToolbarManagerOverride(mToolbarManager);
        lenient().when(mToolbarManager.isUrlBarFocused()).thenReturn(false);
        mLayoutStateProviderSupplier.set(mLayoutStateProvider);
        ShadowLooper.idleMainLooper();
        lenient().when(mLayoutStateProvider.isLayoutVisible(LayoutType.BROWSING)).thenReturn(true);
        if (setTabModelSelector) {
            mTabModelSelectorSupplier.set(mTabModelSelector);
            lenient().when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);
        }
        mCoordinator.setMessageContainerCoordinatorOverride(mMessageContainerCoordinator);
        lenient().when(mMessageContainerCoordinator.isVisible()).thenReturn(false);
        lenient().when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(false);
        lenient()
                .when(mWindowAndroid.getKeyboardDelegate())
                .thenReturn(mKeyboardVisibilityDelegate);
        lenient().when(mKeyboardVisibilityDelegate.isKeyboardVisible(any())).thenReturn(false);
    }

    @Test
    public void testGetInAppUpdateDiscoverySkipReason_clearState_returnsNull() {
        setClearInAppUpdateDiscoveryUiState();
        assertNull(mCoordinator.getInAppUpdateDiscoverySkipReason());

        // SheetState.NONE and null MessageContainerCoordinator are also clear.
        when(mBottomSheetController.getSheetState()).thenReturn(SheetState.NONE);
        mCoordinator.setMessageContainerCoordinatorOverride(null);
        assertNull(mCoordinator.getInAppUpdateDiscoverySkipReason());
    }

    @Test
    public void testGetInAppUpdateDiscoverySkipReason_externalIntentOrUnresolvedMetadata_skips() {
        setClearInAppUpdateDiscoveryUiState(
                /* intentMetadata= */ null, /* setTabModelSelector= */ true);

        // Unresolved intent metadata fails closed.
        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_EXTERNAL_INTENT),
                mCoordinator.getInAppUpdateDiscoverySkipReason());

        // External launch with actionable URL skips discovery.
        mIntentMetadataOneshotSupplier.set(
                new ToolbarIntentMetadata(
                        /* isMainIntentFromLauncher= */ false, /* isIntentWithEffect= */ true));
        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_EXTERNAL_INTENT),
                mCoordinator.getInAppUpdateDiscoverySkipReason());
    }

    @Test
    public void testGetInAppUpdateDiscoverySkipReason_firstRunIncompleteOrTriggered_skips() {
        setClearInAppUpdateDiscoveryUiState();

        // First Run not yet complete.
        FirstRunStatus.setFirstRunFlowComplete(false);
        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI),
                mCoordinator.getInAppUpdateDiscoverySkipReason());
        FirstRunStatus.setFirstRunFlowComplete(true);

        // First Run triggered during this browser session.
        FirstRunStatus.setFirstRunTriggeredForTesting(true);
        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI),
                mCoordinator.getInAppUpdateDiscoverySkipReason());
        FirstRunStatus.setFirstRunTriggeredForTesting(false);
        assertNull(mCoordinator.getInAppUpdateDiscoverySkipReason());
    }

    @Test
    public void testGetInAppUpdateDiscoverySkipReason_incognitoOrNullTabModelSelector_skips() {
        setClearInAppUpdateDiscoveryUiState(
                new ToolbarIntentMetadata(
                        /* isMainIntentFromLauncher= */ true, /* isIntentWithEffect= */ false),
                /* setTabModelSelector= */ false);

        // Unresolved TabModelSelector fails closed.
        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_INCOGNITO),
                mCoordinator.getInAppUpdateDiscoverySkipReason());

        mTabModelSelectorSupplier.set(mTabModelSelector);
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(true);
        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_INCOGNITO),
                mCoordinator.getInAppUpdateDiscoverySkipReason());
    }

    @Test
    public void testGetInAppUpdateDiscoverySkipReason_omniboxFocused_skips() {
        setClearInAppUpdateDiscoveryUiState();
        when(mToolbarManager.isUrlBarFocused()).thenReturn(true);

        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_OMNIBOX_FOCUSED),
                mCoordinator.getInAppUpdateDiscoverySkipReason());
    }

    @Test
    public void testGetInAppUpdateDiscoverySkipReason_nonBrowsingLayout_skips() {
        setClearInAppUpdateDiscoveryUiState();

        // Null layout state provider fails closed.
        mCoordinator.setLayoutStateProviderOverride(null);
        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_NON_BROWSING_LAYOUT),
                mCoordinator.getInAppUpdateDiscoverySkipReason());

        // Non-browsing layout (e.g. tab switcher) skips discovery.
        mCoordinator.setLayoutStateProviderOverride(mLayoutStateProvider);
        when(mLayoutStateProvider.isLayoutVisible(LayoutType.BROWSING)).thenReturn(false);
        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_NON_BROWSING_LAYOUT),
                mCoordinator.getInAppUpdateDiscoverySkipReason());
    }

    @Test
    public void testGetInAppUpdateDiscoverySkipReason_competingUi_skips() {
        setClearInAppUpdateDiscoveryUiState();

        // Active modal dialog.
        when(mModalDialogManager.isShowing()).thenReturn(true);
        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI),
                mCoordinator.getInAppUpdateDiscoverySkipReason());
        when(mModalDialogManager.isShowing()).thenReturn(false);

        // Open bottom sheet in any visible state.
        for (int state : new int[] {SheetState.PEEK, SheetState.HALF, SheetState.FULL}) {
            when(mBottomSheetController.getSheetState()).thenReturn(state);
            assertEquals(
                    Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI),
                    mCoordinator.getInAppUpdateDiscoverySkipReason());
        }
        when(mBottomSheetController.getSheetState()).thenReturn(SheetState.HIDDEN);

        // Visible Chrome Message banner.
        when(mMessageContainerCoordinator.isVisible()).thenReturn(true);
        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI),
                mCoordinator.getInAppUpdateDiscoverySkipReason());
        when(mMessageContainerCoordinator.isVisible()).thenReturn(false);

        // Open 3-dot app menu.
        mCoordinator.setAppMenuCoordinatorOverride(mAppMenuCoordinator);
        when(mAppMenuCoordinator.getAppMenuHandler()).thenReturn(mAppMenuHandler);
        when(mAppMenuHandler.isAppMenuShowing()).thenReturn(true);
        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI),
                mCoordinator.getInAppUpdateDiscoverySkipReason());
        when(mAppMenuHandler.isAppMenuShowing()).thenReturn(false);

        // Persistent fullscreen mode (e.g. fullscreen video).
        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(true);
        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI),
                mCoordinator.getInAppUpdateDiscoverySkipReason());
        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(false);

        // Soft keyboard visible (e.g. web form IME input).
        when(mKeyboardVisibilityDelegate.isKeyboardVisible(any())).thenReturn(true);
        assertEquals(
                Integer.valueOf(InAppUpdateDiscoveryEvent.SKIPPED_COMPETING_UI),
                mCoordinator.getInAppUpdateDiscoverySkipReason());
        when(mKeyboardVisibilityDelegate.isKeyboardVisible(any())).thenReturn(false);
        assertNull(mCoordinator.getInAppUpdateDiscoverySkipReason());
    }

    @Test
    public void testGetBackActionTypeForNonNavigableTab() {
        // 1. When mBackButtonShouldCloseTabFn returns false (e.g. destroyed tab or confirmation
        // required), returns EXIT_APP_ONLY without querying TabAssociatedApp / UserDataHost.
        Tab blockedTab = mock(Tab.class);
        when(blockedTab.isClosing()).thenReturn(false);
        assertEquals(
                ActionType.EXIT_APP_ONLY,
                mCoordinator.getBackActionTypeForNonNavigableTab(blockedTab));
        verify(blockedTab, never()).getUserDataHost();

        // 2. Tab from launcher shortcut when mBackButtonShouldCloseTabFn returns true ->
        // EXIT_APP_AND_CLOSE_TAB.
        Tab shortcutTab = mock(Tab.class);
        when(shortcutTab.isClosing()).thenReturn(true);
        when(shortcutTab.getLaunchType()).thenReturn(TabLaunchType.FROM_LAUNCHER_SHORTCUT);
        assertEquals(
                ActionType.EXIT_APP_AND_CLOSE_TAB,
                mCoordinator.getBackActionTypeForNonNavigableTab(shortcutTab));

        // 3. Tab opened from external app when mBackButtonShouldCloseTabFn returns true ->
        // EXIT_APP_AND_CLOSE_TAB.
        Tab externalTab = mock(Tab.class);
        UserDataHost externalUserDataHost = new UserDataHost();
        when(externalTab.isClosing()).thenReturn(true);
        when(externalTab.getUserDataHost()).thenReturn(externalUserDataHost);
        when(externalTab.getLaunchType()).thenReturn(TabLaunchType.FROM_EXTERNAL_APP);
        TabAssociatedApp.from(externalTab).setAppId("com.example.external");
        assertEquals(
                ActionType.EXIT_APP_AND_CLOSE_TAB,
                mCoordinator.getBackActionTypeForNonNavigableTab(externalTab));

        // 4. Regular closeable tab (e.g. FROM_LINK) -> CLOSE_TAB.
        Tab linkTab = mock(Tab.class);
        when(linkTab.isClosing()).thenReturn(true);
        when(linkTab.getLaunchType()).thenReturn(TabLaunchType.FROM_LINK);
        assertEquals(
                ActionType.CLOSE_TAB, mCoordinator.getBackActionTypeForNonNavigableTab(linkTab));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ADAPTIVE_UI_TRANSITIONS)
    public void testAdaptiveUiController_attachedWhileAlive() {
        mCoordinator.onPreInflationStartup();
        assertNotNull(AdaptiveUiController.from(mWindowAndroid));

        mCoordinator.onDestroy();
        assertNull(AdaptiveUiController.from(mWindowAndroid));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_ADAPTIVE_UI_TRANSITIONS)
    public void testAdaptiveUiController_absentWhenFlagDisabled() {
        mCoordinator.onPreInflationStartup();
        assertNull(AdaptiveUiController.from(mWindowAndroid));

        mCoordinator.onDestroy();
    }

    @Test
    public void testGetTabGroupSyncReadySupplier_deferredUntilStartupSyncInitialized() {
        setUpTabGroupSyncEnabled();

        TabbedRootUiCoordinator coordinator =
                createCoordinator(
                        /* bottomBarHostManager= */ null,
                        ObservableSuppliers.createNonNull(mTabModelSelector));
        coordinator.getTabGroupSyncReadySupplier().runSyncOrOnAvailable(mSyncReadyCallback);
        verify(mSyncReadyCallback, never()).onResult(any());

        coordinator.initTabGroupSyncController(mOriginalProfile);
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        verify(mSyncReadyCallback, never()).onResult(any());
        assertNull(coordinator.getTabGroupSyncReadySupplier().get());

        mTabGroupSyncObserverCaptor.getAllValues().get(0).onInitialized();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertTrue(Boolean.TRUE.equals(coordinator.getTabGroupSyncReadySupplier().get()));
        verify(mSyncReadyCallback).onResult(true);

        coordinator.getTabGroupSyncReadySupplier().runSyncOrOnAvailable(mPostSyncReadyCallback);
        verify(mPostSyncReadyCallback).onResult(true);
    }

    @Test
    public void testGetTabGroupSyncReadySupplier_syncDisabled_fulfilledAfterSetup() {
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJni);
        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mOriginalProfile)).thenReturn(false);
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);

        TabbedRootUiCoordinator coordinator =
                createCoordinator(
                        /* bottomBarHostManager= */ null,
                        ObservableSuppliers.createNonNull(mTabModelSelector));
        coordinator.getTabGroupSyncReadySupplier().runSyncOrOnAvailable(mSyncReadyCallback);
        verify(mSyncReadyCallback, never()).onResult(any());

        coordinator.initTabGroupSyncController(mOriginalProfile);
        assertTrue(Boolean.TRUE.equals(coordinator.getTabGroupSyncReadySupplier().get()));
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        verify(mSyncReadyCallback).onResult(true);

        coordinator.getTabGroupSyncReadySupplier().runSyncOrOnAvailable(mPostSyncReadyCallback);
        verify(mPostSyncReadyCallback).onResult(true);
    }

    @Test
    public void testGetTabGroupSyncReadySupplier_notFulfilledWhenDestroyedBeforeSyncInit() {
        setUpTabGroupSyncEnabled();

        TabbedRootUiCoordinator coordinator =
                createCoordinator(
                        /* bottomBarHostManager= */ null,
                        ObservableSuppliers.createNonNull(mTabModelSelector));
        coordinator.getTabGroupSyncReadySupplier().runSyncOrOnAvailable(mSyncReadyCallback);
        coordinator.initTabGroupSyncController(mOriginalProfile);

        mTabGroupSyncObserverCaptor.getAllValues().get(0).onInitialized();
        coordinator.onDestroy();
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        assertNull(coordinator.getTabGroupSyncReadySupplier().get());
        verify(mSyncReadyCallback, never()).onResult(any());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true"
    })
    public void testHasTabGroupsForIph_zeroGroups_returnsFalse() {
        TabbedRootUiCoordinator coordinator = setUpHasTabGroupsForIphTest();
        assertFalse(coordinator.hasTabGroupsForIph(mOriginalProfile));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true"
    })
    public void testHasTabGroupsForIph_withSyncedGroup_returnsTrue() {
        TabbedRootUiCoordinator coordinator = setUpHasTabGroupsForIphTest();
        SavedTabGroup group = new SavedTabGroup();
        group.syncId = "sync1";
        group.savedTabs.add(new SavedTabGroupTab());
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"sync1"});
        when(mTabGroupSyncService.getGroup("sync1")).thenReturn(group);

        assertTrue(coordinator.hasTabGroupsForIph(mOriginalProfile));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true"
    })
    public void testHasTabGroupsForIph_withLocalGroup_returnsTrue() {
        TabbedRootUiCoordinator coordinator = setUpHasTabGroupsForIphTest();
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(TabGroupId.generateNew()));

        assertTrue(coordinator.hasTabGroupsForIph(mOriginalProfile));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true"
    })
    public void testHasTabGroupsForIph_incognitoOrDisabled_returnsFalse() {
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJni);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        TabbedRootUiCoordinator coordinator =
                createCoordinator(/* bottomBarHostManager= */ null, mTabModelSelectorSupplier);

        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mOriginalProfile)).thenReturn(true);
        assertFalse(coordinator.hasTabGroupsForIph(mOriginalProfile));

        mTabModelSelectorSupplier.set(mTabModelSelector);
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);
        when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of(TabGroupId.generateNew()));
        assertTrue(coordinator.hasTabGroupsForIph(mOriginalProfile));

        when(mOriginalProfile.isOffTheRecord()).thenReturn(true);
        assertFalse(coordinator.hasTabGroupsForIph(mOriginalProfile));
        when(mOriginalProfile.isOffTheRecord()).thenReturn(false);
        assertTrue(coordinator.hasTabGroupsForIph(mOriginalProfile));

        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mOriginalProfile)).thenReturn(false);
        assertFalse(coordinator.hasTabGroupsForIph(mOriginalProfile));
    }

    @Test
    public void testGetPreviewBitmap_incognitoSelected_usesOriginalProfile() {
        when(mCurrentProfile.getOriginalProfile()).thenReturn(mOriginalProfile);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.url = JUnitTestGURLs.URL_1;
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.collaborationId = "collaboration-id";
        savedTabGroup.savedTabs.add(savedTab);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"sync-id"});
        when(mTabGroupSyncService.getGroup("sync-id")).thenReturn(savedTabGroup);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJni);
        // Non-zero so that FaviconHelper#destroy() passes its assert.
        when(mFaviconHelperJni.init()).thenReturn(1L);

        AtomicBoolean called = new AtomicBoolean();
        mCoordinator
                .createDataSharingTabGroupsDelegate()
                .getPreviewBitmap("collaboration-id", /* size= */ 0, _ -> called.set(true));
        ShadowLooper.idleMainLooper();

        assertTrue(called.get());
        verify(mOriginalProfile).isOffTheRecord();
        verify(mCurrentProfile, never()).isOffTheRecord();
        verify(mFaviconHelperJni)
                .getForeignFaviconImageForURL(
                        anyLong(),
                        eq(mOriginalProfile),
                        eq(JUnitTestGURLs.URL_1),
                        anyInt(),
                        anyBoolean(),
                        any());
    }

    private TabbedRootUiCoordinator setUpHasTabGroupsForIphTest() {
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJni);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mOriginalProfile)).thenReturn(true);
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        lenient().when(mTabModel.getAllTabGroupIds()).thenReturn(Set.of());
        lenient().when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);
        mTabModelSelectorSupplier.set(mTabModelSelector);
        return createCoordinator(/* bottomBarHostManager= */ null, mTabModelSelectorSupplier);
    }

    private void setUpTabGroupSyncEnabled() {
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJni);
        UserPrefsJni.setInstanceForTesting(mUserPrefsJni);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mOriginalProfile)).thenReturn(true);
        when(mUserPrefsJni.get(mOriginalProfile)).thenReturn(mPrefService);
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(mTabModel));
        when(mTabModel.getTabCreator()).thenReturn(mTabCreator);
        when(mTabModel.iterator()).thenAnswer(inv -> Collections.emptyIterator());
        doNothing().when(mTabGroupSyncService).addObserver(mTabGroupSyncObserverCaptor.capture());
    }

    private class TestTabbedRootUiCoordinator extends TabbedRootUiCoordinator {
        private @Nullable ManagedBottomSheetController mBottomSheetControllerOverride;

        TestTabbedRootUiCoordinator(
                @Nullable BottomBarHostManager bottomBarHostManager,
                MonotonicObservableSupplier<TabModelSelector> tabModelSelectorSupplier) {
            super(
                    TabbedRootUiCoordinatorUnitTest.this.mActivity,
                    /* onOmniboxFocusChangedListener= */ null,
                    /* shareDelegateSupplier= */ ObservableSuppliers.alwaysNull(),
                    TabbedRootUiCoordinatorUnitTest.this.mActivityTabProvider,
                    TabbedRootUiCoordinatorUnitTest.this.mProfileSupplier,
                    /* bookmarkModelSupplier= */ ObservableSuppliers.alwaysNull(),
                    /* tabBookmarkerSupplier= */ ObservableSuppliers.alwaysNull(),
                    tabModelSelectorSupplier,
                    /* tabSwitcherSupplier= */ new OneshotSupplierImpl<>(),
                    /* incognitoTabSwitcherSupplier= */ new OneshotSupplierImpl<>(),
                    /* hubManagerSupplier= */ new OneshotSupplierImpl<>(),
                    TabbedRootUiCoordinatorUnitTest.this.mIntentMetadataOneshotSupplier,
                    mLayoutStateProviderSupplier,
                    TabbedRootUiCoordinatorUnitTest.this.mBrowserControlsManager,
                    TabbedRootUiCoordinatorUnitTest.this.mWindowAndroid,
                    TabbedRootUiCoordinatorUnitTest.this.mActivityResultTracker,
                    /* chromeAndroidTaskSupplier= */ new OneshotSupplierImpl<>(),
                    TabbedRootUiCoordinatorUnitTest.this.mActivityLifecycleDispatcher,
                    TabbedRootUiCoordinatorUnitTest.this.mMultiWindowModeStateDispatcher,
                    /* layoutManagerSupplier= */ ObservableSuppliers.alwaysNull(),
                    mMenuOrKeyboardActionController,
                    /* activityThemeColorSupplier= */ () -> Color.TRANSPARENT,
                    ObservableSuppliers.createNonNull(mModalDialogManager),
                    mAppMenuBlocker,
                    /* supportsAppMenuSupplier= */ () -> true,
                    /* tabCreatorManagerSupplier= */ ObservableSuppliers.alwaysNull(),
                    TabbedRootUiCoordinatorUnitTest.this.mFullscreenManager,
                    /* compositorViewHolderSupplier= */ ObservableSuppliers.alwaysNull(),
                    /* tabContentManagerSupplier= */ ObservableSuppliers.alwaysNull(),
                    /* snackbarManagerSupplier= */ ObservableSuppliers.alwaysNull(),
                    /* edgeToEdgeSupplier= */ ObservableSuppliers.createMonotonic(),
                    mTopInsetProvider,
                    /* systemBarColorHelperSupplier= */ new OneshotSupplierImpl<>(),
                    /* topScalpColorHelperSupplier= */ new OneshotSupplierImpl<>(),
                    ActivityType.TABBED,
                    /* isInOverviewModeSupplier= */ () -> mIsInOverviewMode,
                    mAppMenuDelegate,
                    mStatusBarColorProvider,
                    /* ephemeralTabCoordinatorSupplier= */ ObservableSuppliers.createMonotonic(),
                    mIntentRequestTracker,
                    mInsetObserver,
                    /* backButtonShouldCloseTabFn= */ Tab::isClosing,
                    /* sendToBackground= */ CallbackUtils.emptyCallback(),
                    /* initializeUiWithIncognitoColors= */ false,
                    TabbedRootUiCoordinatorUnitTest.this.mBackPressManager,
                    new TabSwitcherBackPressHandlerManager(),
                    /* savedInstanceState= */ null,
                    /* persistentState= */ null,
                    /* multiInstanceManager= */ null,
                    /* manualFillingComponentSupplier= */ ObservableSuppliers.alwaysNull(),
                    TabbedRootUiCoordinatorUnitTest.this.mEdgeToEdgeManager,
                    /* bookmarkManagerOpenerSupplier= */ ObservableSuppliers.alwaysNull(),
                    /* xrSpaceModeObservableSupplier= */ ObservableSuppliers.alwaysFalse(),
                    /* inactivityTrackerSupplier= */ new OneshotSupplierImpl<>(),
                    bottomBarHostManager,
                    mVerticalTabsActionDelegate,
                    /* urlBarVisibleSupplier= */ () -> false,
                    /* onTabLayoutAvailable= */ CallbackUtils.emptyRunnable(),
                    mIsWarmOnResume::get,
                    () -> LaunchCause.MAIN_LAUNCHER_ICON);
        }

        void setBottomSheetControllerOverride(
                @Nullable ManagedBottomSheetController bottomSheetController) {
            mBottomSheetControllerOverride = bottomSheetController;
        }

        void setToolbarManagerOverride(@Nullable ToolbarManager toolbarManager) {
            mToolbarManager = toolbarManager;
        }

        void setLayoutStateProviderOverride(@Nullable LayoutStateProvider layoutStateProvider) {
            mLayoutStateProvider = layoutStateProvider;
        }

        void setMessageContainerCoordinatorOverride(
                @Nullable MessageContainerCoordinator messageContainerCoordinator) {
            mMessageContainerCoordinator = messageContainerCoordinator;
        }

        void setAppMenuCoordinatorOverride(AppMenuCoordinator appMenuCoordinator) {
            mAppMenuCoordinator = appMenuCoordinator;
        }

        @Override
        public @Nullable ManagedBottomSheetController getBottomSheetController() {
            return mBottomSheetControllerOverride != null
                    ? mBottomSheetControllerOverride
                    : super.getBottomSheetController();
        }
    }

    private TestTabbedRootUiCoordinator createCoordinator(
            @Nullable BottomBarHostManager bottomBarHostManager,
            MonotonicObservableSupplier<TabModelSelector> tabModelSelectorSupplier) {
        mIntentMetadataOneshotSupplier = new OneshotSupplierImpl<>();
        mLayoutStateProviderSupplier = new OneshotSupplierImpl<>();
        return new TestTabbedRootUiCoordinator(bottomBarHostManager, tabModelSelectorSupplier);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testActionRegistry_nullHostManager_settingEnabled_noRegistry() {
        when(mOriginalProfile.getOriginalProfile()).thenReturn(mOriginalProfile);
        when(mOriginalProfile.getBaseName()).thenReturn("Default");
        BottomBarConfigUtils.setBottomBarUserEnabled(mOriginalProfile, true);
        mCoordinator =
                createCoordinator(
                        /* bottomBarHostManager= */ null, ObservableSuppliers.alwaysNull());

        assertNull(mCoordinator.getActionRegistryForTesting());
    }

    @Test
    public void testInitReaderModeBottomSheetManager_usesTopUiThemeColorProvider() {
        mCoordinator.onPreInflationStartup();

        ReaderModeBottomSheetManager readerModeBottomSheetManager =
                mCoordinator.initReaderModeBottomSheetManagerForTesting();

        assertNotNull(readerModeBottomSheetManager);
        assertSame(
                mCoordinator.getTopUiThemeColorProvider(),
                readerModeBottomSheetManager.getThemeColorProviderForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testHandleMenuOrKeyboardAction_fullscreenButton_recordsEntryMethod() {
        when(mTab.getContext()).thenReturn(mActivity);
        when(mTab.getUserDataHost()).thenReturn(new UserDataHost());
        mActivityTabProvider.setForTesting(mTab);

        // 1. Entering Browser immersive mode from the 3-dot menu fullscreen button records
        // APP_MENU_FULLSCREEN_BUTTON.
        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(false);
        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ImmersiveModeMetrics.HISTOGRAM_ENTRY_METHOD,
                        ImmersiveModeEntryMethod.APP_MENU_FULLSCREEN_BUTTON)) {
            assertTrue(
                    mCoordinator.handleMenuOrKeyboardAction(
                            R.id.fullscreen_button, /* fromMenu= */ true));
        }

        // 2. Entering Browser immersive mode from keyboard shortcut records KEYBOARD_SHORTCUT.
        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ImmersiveModeMetrics.HISTOGRAM_ENTRY_METHOD,
                        ImmersiveModeEntryMethod.KEYBOARD_SHORTCUT)) {
            assertTrue(
                    mCoordinator.handleMenuOrKeyboardAction(
                            R.id.fullscreen_button, /* fromMenu= */ false));
        }

        // 3. Toggling out of an already active Browser immersive mode session via keyboard
        // shortcut does not record EntryMethod and sets KEYBOARD_SHORTCUT as the pending exit
        // reason.
        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(true);
        try (HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(ImmersiveModeMetrics.HISTOGRAM_ENTRY_METHOD)
                        .build()) {
            assertTrue(
                    mCoordinator.handleMenuOrKeyboardAction(
                            R.id.fullscreen_button, /* fromMenu= */ false));
        }
        verify(mFullscreenManager)
                .setPendingBrowserImmersiveExitReasonIfUnset(
                        ImmersiveModeExitReason.KEYBOARD_SHORTCUT);
        verify(mFullscreenManager).clearPendingBrowserImmersiveExitReason();

        // 4. Toggling out via the 3-dot menu button (fromMenu = true) does not record EntryMethod
        // and does not attribute KEYBOARD_SHORTCUT as the exit reason.
        clearInvocations(mFullscreenManager);
        try (HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(ImmersiveModeMetrics.HISTOGRAM_ENTRY_METHOD)
                        .build()) {
            assertTrue(
                    mCoordinator.handleMenuOrKeyboardAction(
                            R.id.fullscreen_button, /* fromMenu= */ true));
        }
        verify(mFullscreenManager, never())
                .setPendingBrowserImmersiveExitReasonIfUnset(
                        ImmersiveModeExitReason.KEYBOARD_SHORTCUT);
        verify(mFullscreenManager, never()).clearPendingBrowserImmersiveExitReason();
    }

    @Test
    public void testHandleMenuOrKeyboardAction_findInPage_pdfPage_recordsMetrics() {
        UkmRecorderJni.setInstanceForTesting(mUkmRecorderJniMock);
        setActiveTab();
        when(mTab.getNativePage()).thenReturn(mPdfPage);
        when(mPdfPage.isPdf()).thenReturn(true);

        UserActionTester userActionTester = new UserActionTester();
        try {
            when(mPdfPage.findInPage()).thenReturn(false);
            assertFalse(
                    mCoordinator.handleMenuOrKeyboardAction(
                            R.id.find_in_page_id, /* fromMenu= */ true));
            assertEquals(0, userActionTester.getActionCount("MobileMenuFindInPage"));
            verify(mUkmRecorderJniMock, never())
                    .recordEventWithMultipleMetrics(any(), any(), any());

            when(mPdfPage.findInPage()).thenReturn(true);
            assertTrue(
                    mCoordinator.handleMenuOrKeyboardAction(
                            R.id.find_in_page_id, /* fromMenu= */ true));
            assertEquals(1, userActionTester.getActionCount("MobileMenuFindInPage"));
            verify(mUkmRecorderJniMock, never())
                    .recordEventWithMultipleMetrics(any(), any(), any());

            when(mTab.getWebContents()).thenReturn(mWebContents);
            assertTrue(
                    mCoordinator.handleMenuOrKeyboardAction(
                            R.id.find_in_page_id, /* fromMenu= */ true));
            assertEquals(2, userActionTester.getActionCount("MobileMenuFindInPage"));
            verify(mUkmRecorderJniMock)
                    .recordEventWithMultipleMetrics(
                            eq(mWebContents), eq("MobileMenu.FindInPage"), any());

            assertTrue(
                    mCoordinator.handleMenuOrKeyboardAction(
                            R.id.find_in_page_id, /* fromMenu= */ false));
            assertEquals(1, userActionTester.getActionCount("MobileShortcutFindInPage"));
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void testHandleMenuOrKeyboardAction_pageZoom_returnsTrue() {
        setActiveTab();
        when(mTab.getProfile()).thenReturn(mCurrentProfile);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mCoordinator.setPageZoomBarCoordinatorForTesting(mPageZoomBarCoordinator);

        assertTrue(
                mCoordinator.handleMenuOrKeyboardAction(R.id.page_zoom_id, /* fromMenu= */ true));
        verify(mTracker).notifyEvent(EventConstants.PAGE_ZOOM_OPENED);
        verify(mPageZoomBarCoordinator).show(mWebContents);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.KEYBOARD_ESC_BACK_NAVIGATION,
        UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS
    })
    public void testHandleMenuOrKeyboardAction_escKey_dismissesOverlayBeforeStoppingLoad() {
        setActiveTab();
        when(mTab.isLoading()).thenReturn(true);

        // Overlay handled by BackPressManager takes precedence over stopping the load.
        when(mBackPressManager.processEscapeKeyEvent()).thenReturn(true);
        assertTrue(mCoordinator.handleMenuOrKeyboardAction(R.id.esc_key, /* fromMenu= */ false));
        verify(mTab, never()).stopLoading();

        // Once no overlay handles Escape, fall back to stopping the loading tab.
        when(mBackPressManager.processEscapeKeyEvent()).thenReturn(null);
        assertTrue(mCoordinator.handleMenuOrKeyboardAction(R.id.esc_key, /* fromMenu= */ false));
        verify(mTab).stopLoading();

        clearInvocations(mTab);
        when(mBackPressManager.processEscapeKeyEvent()).thenReturn(false);
        assertTrue(mCoordinator.handleMenuOrKeyboardAction(R.id.esc_key, /* fromMenu= */ false));
        verify(mTab).stopLoading();

        // Not loading or null tab should not consume Escape.
        clearInvocations(mTab);
        when(mTab.isLoading()).thenReturn(false);
        assertFalse(mCoordinator.handleMenuOrKeyboardAction(R.id.esc_key, /* fromMenu= */ false));
        verify(mTab, never()).stopLoading();

        mActivityTabProvider.setForTesting(null);
        assertFalse(mCoordinator.handleMenuOrKeyboardAction(R.id.esc_key, /* fromMenu= */ false));
        verify(mTab, never()).stopLoading();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.KEYBOARD_ESC_BACK_NAVIGATION)
    @EnableFeatures(UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS)
    public void testHandleMenuOrKeyboardAction_escKey_escBackNavDisabled_stopsLoadingTab() {
        setActiveTab();
        when(mTab.isLoading()).thenReturn(true);

        assertTrue(mCoordinator.handleMenuOrKeyboardAction(R.id.esc_key, /* fromMenu= */ false));
        verify(mBackPressManager, never()).processEscapeKeyEvent();
        verify(mTab).stopLoading();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.KEYBOARD_ESC_BACK_NAVIGATION)
    @DisableFeatures(UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS)
    public void testHandleMenuOrKeyboardAction_escKey_unifiedShortcutsDisabled_doesNotStopLoad() {
        setActiveTab();
        lenient().when(mTab.isLoading()).thenReturn(true);
        when(mBackPressManager.processEscapeKeyEvent()).thenReturn(null);

        assertFalse(mCoordinator.handleMenuOrKeyboardAction(R.id.esc_key, /* fromMenu= */ false));
        verify(mBackPressManager).processEscapeKeyEvent();
        verify(mTab, never()).stopLoading();
    }

    private void setActiveTab() {
        when(mTab.getContext()).thenReturn(mActivity);
        when(mTab.getUserDataHost()).thenReturn(new UserDataHost());
        mActivityTabProvider.setForTesting(mTab);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testApplicationLabel_usesCachedApplicationInfoWhenFlagEnabled() {
        setUpDistinctApplicationLabels("Cached Label", "Queried Label");

        mCoordinator =
                createCoordinator(
                        /* bottomBarHostManager= */ null, ObservableSuppliers.alwaysNull());

        assertEquals("Cached Label", mCoordinator.getApplicationLabelForTesting());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testApplicationLabel_queriesPackageManagerWhenFlagDisabled() {
        setUpDistinctApplicationLabels("Cached Label", "Queried Label");

        mCoordinator =
                createCoordinator(
                        /* bottomBarHostManager= */ null, ObservableSuppliers.alwaysNull());

        assertEquals("Queried Label", mCoordinator.getApplicationLabelForTesting());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testApplicationLabel_fallsBackToAppNameOnNameNotFoundWhenFlagDisabled() {
        Shadows.shadowOf(mActivity.getPackageManager()).removePackage(mActivity.getPackageName());

        mCoordinator =
                createCoordinator(
                        /* bottomBarHostManager= */ null, ObservableSuppliers.alwaysNull());

        assertEquals(
                mActivity.getResources().getString(R.string.app_name),
                mCoordinator.getApplicationLabelForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void testMaybeShowMultiInstanceIph_recentTabs_skipsWhenTrackerBlocks() {
        ActivityManager mockActivityManager = setUpMultiInstanceIphTest(/* closedCount= */ 1);

        mCoordinator.maybeShowMultiInstanceIph(
                mOriginalProfile, new View(mActivity), mAppMenuHandler);

        verify(mTracker)
                .wouldTriggerHelpUi(
                        FeatureConstants.RECENT_TABS, new FeatureProperties(UiFormat.UNKNOWN));
        verify(mTracker, never()).wouldTriggerHelpUi(eq(FeatureConstants.INSTANCE_SWITCHER), any());
        verify(mockActivityManager, never()).getAppTasks();
        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    @DisableFeatures({
        ChromeFeatureList.SUBMENUS_IN_APP_MENU,
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    public void testMaybeShowMultiInstanceIph_recentTabs_triggersWhenAllowed() {
        setUpMultiInstanceIphTest(/* closedCount= */ 1);
        when(mOriginalProfile.getOriginalProfile()).thenReturn(mOriginalProfile);
        when(mTracker.wouldTriggerHelpUi(
                        FeatureConstants.RECENT_TABS, new FeatureProperties(UiFormat.UNKNOWN)))
                .thenReturn(true);

        mCoordinator.maybeShowMultiInstanceIph(
                mOriginalProfile, new View(mActivity), mAppMenuHandler);

        verify(mTracker, never()).wouldTriggerHelpUi(eq(FeatureConstants.INSTANCE_SWITCHER), any());
        verify(mTracker).addOnInitializedCallback(mBooleanCallbackCaptor.capture());
        mBooleanCallbackCaptor.getValue().onResult(true);
        verify(mTracker).shouldTriggerHelpUi(FeatureConstants.RECENT_TABS);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void testMaybeShowMultiInstanceIph_instanceSwitcher_skipsWhenTrackerBlocks() {
        DeviceInfo.setIsDesktopForTesting(false);
        ActivityManager mockActivityManager = setUpMultiInstanceIphTest(/* closedCount= */ 2);

        mCoordinator.maybeShowMultiInstanceIph(
                mOriginalProfile, new View(mActivity), mAppMenuHandler);

        verify(mTracker)
                .wouldTriggerHelpUi(
                        FeatureConstants.INSTANCE_SWITCHER,
                        new FeatureProperties(UiFormat.UNKNOWN));
        verify(mTracker, never()).wouldTriggerHelpUi(eq(FeatureConstants.RECENT_TABS), any());
        verify(mockActivityManager, never()).getAppTasks();
        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void testMaybeShowMultiInstanceIph_instanceSwitcher_triggersWhenAllowed() {
        DeviceInfo.setIsDesktopForTesting(false);
        setUpMultiInstanceIphTest(/* closedCount= */ 2);
        when(mOriginalProfile.getOriginalProfile()).thenReturn(mOriginalProfile);
        when(mTracker.wouldTriggerHelpUi(
                        FeatureConstants.INSTANCE_SWITCHER,
                        new FeatureProperties(UiFormat.UNKNOWN)))
                .thenReturn(true);

        mCoordinator.maybeShowMultiInstanceIph(
                mOriginalProfile, new View(mActivity), mAppMenuHandler);

        verify(mTracker, never()).wouldTriggerHelpUi(eq(FeatureConstants.RECENT_TABS), any());
        verify(mTracker).addOnInitializedCallback(mBooleanCallbackCaptor.capture());
        mBooleanCallbackCaptor.getValue().onResult(true);
        verify(mTracker).shouldTriggerHelpUi(FeatureConstants.INSTANCE_SWITCHER);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void testMaybeShowMultiInstanceIph_skipsWhenFinishing() {
        ActivityManager mockActivityManager = setUpMultiInstanceIphTest(/* closedCount= */ 1);
        mActivity.finish();

        mCoordinator.maybeShowMultiInstanceIph(
                mOriginalProfile, new View(mActivity), mAppMenuHandler);

        verify(mTracker, never()).wouldTriggerHelpUi(any(), any());
        verify(mockActivityManager, never()).getAppTasks();
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_tabletLffSubmenus_triggers() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verifyTabGroupSyncAppMenuIphTriggeredAndDismissed();
    }

    @Test
    @Config(qualifiers = "sw320dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU
    })
    public void testMaybeShowTabGroupSyncAppMenuIph_forcedSubmenus_triggers() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verifyTabGroupSyncAppMenuIphTriggeredAndDismissed();
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_finishingActivity_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);
        mActivity.finish();

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_nullCurrentTab_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);
        mActivityTabProvider.setForTesting(null);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF})
    @DisableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS,
        ChromeFeatureList.SUBMENUS_IN_APP_MENU
    })
    public void testMaybeShowTabGroupSyncAppMenuIph_crossWindowDisabled_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/false",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_remoteGroupOperationsDisabled_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw320dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_phoneFormFactor_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true"
    })
    @DisableFeatures({
        ChromeFeatureList.SUBMENUS_IN_APP_MENU,
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    public void testMaybeShowTabGroupSyncAppMenuIph_submenusDisabled_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_tabGroupSyncDisabled_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);
        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mOriginalProfile)).thenReturn(false);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_incognitoTab_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);
        when(mTab.isIncognitoBranded()).thenReturn(true);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_offTheRecordTab_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);
        when(mTab.isOffTheRecord()).thenReturn(true);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_offTheRecordProfile_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);
        when(mOriginalProfile.isOffTheRecord()).thenReturn(true);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_inOverviewMode_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);
        mIsInOverviewMode = true;

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_appMenuShowing_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ true);
        when(mAppMenuHandler.isAppMenuShowing()).thenReturn(true);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_zeroGroups_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ true, /* hasTabGroups= */ false);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_deferredUntilTabGroupSyncReady_triggers() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ false, /* hasTabGroups= */ true);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);
        verify(mTracker, never()).addOnInitializedCallback(any());

        mTabGroupSyncObserverCaptor.getValue().onInitialized();
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verifyTabGroupSyncAppMenuIphTriggeredAndDismissed();
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_deferredZeroGroups_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ false, /* hasTabGroups= */ false);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);
        verify(mTracker, never()).addOnInitializedCallback(any());

        mTabGroupSyncObserverCaptor.getValue().onInitialized();
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_destroyedBeforeSyncReady_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ false, /* hasTabGroups= */ true);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);
        verify(mTracker, never()).addOnInitializedCallback(any());

        mTabGroupSyncObserverCaptor.getValue().onInitialized();
        mCoordinator.onDestroy();
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({
        ChromeFeatureList.CROSS_WINDOW_TAB_GROUP_OPERATIONS + ":remote_group_operations/true",
        ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF
    })
    @DisableFeatures({ChromeFeatureList.SUBMENUS_IN_APP_MENU})
    public void testMaybeShowTabGroupSyncAppMenuIph_finishingBeforeSyncReady_skips() {
        View menuButtonView =
                setUpTabGroupSyncAppMenuIphTest(/* syncReady= */ false, /* hasTabGroups= */ true);

        mCoordinator.maybeShowTabGroupSyncAppMenuIph(
                mOriginalProfile, menuButtonView, mAppMenuHandler);
        verify(mTracker, never()).addOnInitializedCallback(any());

        mActivity.finish();
        mTabGroupSyncObserverCaptor.getValue().onInitialized();
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verify(mTracker, never()).addOnInitializedCallback(any());
    }

    @Test
    public void testMaybeInitOfflineIndicatorController_respectsCommandLineSwitches() {
        NetworkChangeNotifier.init();
        ResettersForTesting.register(() -> NetworkChangeNotifier.resetInstanceForTests(null));
        ConnectivityDetector.Delegate connectivityDelegate =
                mock(ConnectivityDetector.Delegate.class);
        when(connectivityDelegate.inferConnectionStateFromSystem())
                .thenReturn(ConnectivityDetector.ConnectionState.VALIDATED);
        ConnectivityDetector.setDelegateForTesting(connectivityDelegate);
        StatusIndicatorCoordinator statusIndicatorCoordinator =
                mock(StatusIndicatorCoordinator.class);

        assertOfflineIndicatorSkippedWithSwitch(
                statusIndicatorCoordinator,
                ContentSwitches.FORCE_ONLINE_CONNECTION_STATE_FOR_INDICATOR,
                null);
        assertOfflineIndicatorSkippedWithSwitch(
                statusIndicatorCoordinator, BaseSwitches.ENABLE_BENCHMARKING, null);
        assertOfflineIndicatorSkippedWithSwitch(
                statusIndicatorCoordinator,
                BaseSwitches.ENABLE_BENCHMARKING,
                "enable-field-trial-config");

        mCoordinator.maybeInitOfflineIndicatorController(
                statusIndicatorCoordinator, ObservableSuppliers.createNonNull(false));
        OfflineIndicatorControllerV2 controller =
                mCoordinator.getOfflineIndicatorControllerForTesting();
        try {
            assertNotNull(controller);
        } finally {
            if (controller != null) {
                controller.destroy();
            }
        }
    }

    private void assertOfflineIndicatorSkippedWithSwitch(
            StatusIndicatorCoordinator statusIndicatorCoordinator,
            String switchName,
            @Nullable String value) {
        CommandLine commandLine = CommandLine.getInstance();
        if (value == null) {
            commandLine.appendSwitch(switchName);
        } else {
            commandLine.appendSwitchWithValue(switchName, value);
        }
        try {
            mCoordinator.maybeInitOfflineIndicatorController(
                    statusIndicatorCoordinator, ObservableSuppliers.createNonNull(false));
            assertNull(mCoordinator.getOfflineIndicatorControllerForTesting());
        } finally {
            commandLine.removeSwitch(switchName);
        }
    }

    private ActivityManager setUpMultiInstanceIphTest(int closedCount) {
        // Drain posted startup tasks (including waitForTrackerInit()) before asserting on mTracker.
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        clearInvocations(mTracker);
        ActivityManager mockActivityManager = mock(ActivityManager.class);
        ShadowContextImpl shadowAppContext =
                Shadow.extract(RuntimeEnvironment.getApplication().getBaseContext());
        Object originalActivityManager =
                RuntimeEnvironment.getApplication().getSystemService(Context.ACTIVITY_SERVICE);
        shadowAppContext.setSystemService(Context.ACTIVITY_SERVICE, mockActivityManager);
        ResettersForTesting.register(
                () ->
                        shadowAppContext.setSystemService(
                                Context.ACTIVITY_SERVICE, originalActivityManager));
        MultiWindowTestUtils.enableMultiInstance();
        MultiWindowTestUtils.resetInstanceInfo();
        ResettersForTesting.register(MultiWindowTestUtils::resetInstanceInfo);
        for (int i = 0; i < closedCount; i++) {
            MultiWindowTestUtils.createInstance(
                    i, "https://example.com", /* tabCount= */ 2, MultiWindowUtils.INVALID_TASK_ID);
        }
        return mockActivityManager;
    }

    private View setUpTabGroupSyncAppMenuIphTest(boolean syncReady, boolean hasTabGroups) {
        DeviceInfo.setIsFoldableForTesting(false);
        // Drain posted startup tasks (including waitForTrackerInit()) before asserting on mTracker.
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        clearInvocations(mTracker);
        TextBubble.setSkipShowCheckForTesting(true);

        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJni);
        UserPrefsJni.setInstanceForTesting(mUserPrefsJni);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);

        mTabModelSelectorSupplier.set(mTabModelSelector);
        setActiveTab();

        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mOriginalProfile)).thenReturn(true);
        when(mUserPrefsJni.get(mOriginalProfile)).thenReturn(mPrefService);
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(mTabModel));
        when(mTabModel.getTabCreator()).thenReturn(mTabCreator);
        when(mTabModel.iterator()).thenAnswer(inv -> Collections.emptyIterator());
        doNothing().when(mTabGroupSyncService).addObserver(mTabGroupSyncObserverCaptor.capture());

        lenient().when(mOriginalProfile.isOffTheRecord()).thenReturn(false);
        lenient().when(mOriginalProfile.getOriginalProfile()).thenReturn(mOriginalProfile);
        lenient().when(mTab.isOffTheRecord()).thenReturn(false);
        lenient().when(mTab.isIncognitoBranded()).thenReturn(false);
        lenient().when(mAppMenuHandler.isAppMenuShowing()).thenReturn(false);
        lenient()
                .when(mTabModel.getAllTabGroupIds())
                .thenReturn(hasTabGroups ? Set.of(TabGroupId.generateNew()) : Set.of());
        lenient().when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);

        mCoordinator.initTabGroupSyncController(mOriginalProfile);
        if (syncReady) {
            mTabGroupSyncObserverCaptor.getValue().onInitialized();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
        }
        return new View(mActivity);
    }

    private void verifyTabGroupSyncAppMenuIphTriggeredAndDismissed() {
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SYNC_APP_MENU_FEATURE))
                .thenReturn(true);

        verify(mTracker).addOnInitializedCallback(mBooleanCallbackCaptor.capture());
        mBooleanCallbackCaptor.getValue().onResult(true);

        verify(mTracker).shouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SYNC_APP_MENU_FEATURE);
        verify(mAppMenuHandler).setMenuHighlight(R.id.tab_groups_parent_menu_id);
        assertEquals(1, TextBubble.getTextBubbleSetForTesting().size());

        TextBubble bubble = TextBubble.getTextBubbleSetForTesting().iterator().next();
        bubble.onDismissForTesting(/* byInsideTouch= */ false);
        Shadows.shadowOf(Looper.getMainLooper()).runToEndOfTasks();

        verify(mTracker).dismissed(FeatureConstants.TAB_GROUP_SYNC_APP_MENU_FEATURE);
        verify(mAppMenuHandler).clearMenuHighlight();
        assertTrue(TextBubble.getTextBubbleSetForTesting().isEmpty());
    }

    private AtomicInteger attachLoadingStub() {
        FrameLayout root = new FrameLayout(mActivity);
        ViewStub loadingStub = new ViewStub(mActivity);
        loadingStub.setId(R.id.loading_stub);
        AtomicInteger inflateCount = new AtomicInteger();
        loadingStub.setOnInflateListener((_, _) -> inflateCount.incrementAndGet());
        root.addView(loadingStub);
        mActivity.setContentView(root);
        return inflateCount;
    }

    private void setUpDistinctApplicationLabels(String cachedLabel, String queriedLabel) {
        mActivity.getApplicationInfo().nonLocalizedLabel = cachedLabel;

        ApplicationInfo queriedAppInfo = new ApplicationInfo(mActivity.getApplicationInfo());
        queriedAppInfo.nonLocalizedLabel = queriedLabel;
        PackageInfo packageInfo = new PackageInfo();
        packageInfo.packageName = mActivity.getPackageName();
        packageInfo.applicationInfo = queriedAppInfo;
        Shadows.shadowOf(mActivity.getPackageManager()).installPackage(packageInfo);
    }
}
