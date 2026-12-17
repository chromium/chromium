// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.multiwindow.MultiWindowTestUtils.enableMultiInstance;

import android.app.Activity;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.Build.VERSION_CODES;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewStructure;
import android.view.ViewStub;

import androidx.annotation.ColorInt;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.CallbackUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.TimeUtils;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.compositor.LayerTitleCache;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerHost;
import org.chromium.chrome.browser.compositor.layouts.LayoutRenderHost;
import org.chromium.chrome.browser.compositor.layouts.LayoutUpdateHost;
import org.chromium.chrome.browser.compositor.layouts.eventfilter.AreaMotionEventFilter;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelper.LeadingButtonDelegate;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelperManager.TabModelStartupInfo;
import org.chromium.chrome.browser.compositor.overlays.strip.TabLoadTracker.TabLoadTrackerCallback;
import org.chromium.chrome.browser.compositor.scene_layer.TabStripSceneLayer;
import org.chromium.chrome.browser.compositor.scene_layer.TabStripSceneLayerJni;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.init.ActivityProfileProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.layouts.animation.CompositorAnimationHandler;
import org.chromium.chrome.browser.layouts.components.VirtualView;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowModeStateDispatcher;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObscuringHandler;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.ActionConfirmationManager;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorTabObserver;
import org.chromium.chrome.browser.tabstrip.StripVisibilityState;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.browser.toolbar.top.ToolbarControlContainer;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.chrome.browser.ui.system.StatusBarColorController;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.desktop_windowing.AppHeaderState;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.ServiceStatus;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tabs.TabAlert;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.EventForwarder;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.dragdrop.DragAndDropDelegate;
import org.chromium.ui.resources.ResourceManager;

import java.lang.ref.WeakReference;
import java.time.Duration;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** Tests for {@link StripLayoutHelperManager}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(qualifiers = "sw600dp")
@DisableFeatures({
    ChromeFeatureList.ANDROID_NEW_TAB_BUTTON_TABSTRIP_WEB_UI,
    ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW,
    ChromeFeatureList.DATA_SHARING,
    ChromeFeatureList.GLIC,
    ChromeFeatureList.TAB_STRIP_STOP_SPINNER_ON_LOAD_STOP
})
public class StripLayoutHelperManagerTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private TabStripSceneLayer.Natives mTabStripSceneMock;
    @Mock private TabUnderlineManager.Natives mTabUnderlineManagerNatives;
    @Mock private TabStripSceneLayer mTabStripTreeProvider;
    @Mock private LayerTitleCache mLayerTitleCache;
    @Mock private LayoutManagerHost mManagerHost;
    @Mock private LayoutUpdateHost mUpdateHost;
    @Mock private LayoutRenderHost mRenderHost;
    @Mock private ActivityLifecycleDispatcher mLifecycleDispatcher;
    @Mock private MultiInstanceManager mMultiInstanceManager;
    @Mock private MultiInstanceOrchestrator mMultiInstanceOrchestrator;
    @Mock private DragAndDropDelegate mDragDropDelegate;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private TabCreatorManager mTabCreatorManager;
    @Mock private TabModel mStandardTabModel;
    @Mock private Profile mProfile;
    @Mock private Tab mSelectedTab;
    @Mock private StripLayoutTab mHoveredStripTab;
    @Mock private BrowserControlsStateProvider mBrowserControlStateProvider;
    @Mock private ActivityWindowAndroid mWindowAndroid;
    @Mock private ToolbarManager mToolbarManager;
    @Mock private StatusBarColorController mStatusBarColorController;
    @Mock private DesktopWindowStateManager mDesktopWindowStateManager;
    @Mock private MultiWindowModeStateDispatcher mMultiWindowModeStateDispatcher;
    @Mock private ActionConfirmationManager mActionConfirmationManager;
    @Mock private DataSharingTabManager mDataSharingTabManager;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private ShareDelegate mShareDelegate;
    @Mock private CollaborationService mCollaborationService;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabContentManager mTabContentManager;
    @Mock private ServiceStatus mServiceStatus;
    @Mock private Tracker mTracker;
    @Mock private ResourceManager mResourceManager;
    @Mock private BackPressManager mBackPressManager;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private GlicKeyedService mGlicKeyedService;
    @Mock private TabBookmarker mTabBookmarker;
    @Mock private TabObscuringHandler mTabObscuringHandler;
    @Mock private LeadingButtonDelegate mLeadingButtonDelegate;
    @Mock private ActivityResultTracker mActivityResultTracker;
    @Mock private ActorKeyedService mActorKeyedService;
    @Mock private PrefService mPrefService;
    @Mock private PrefChangeRegistrar mPrefChangeRegistrar;
    @Mock private UserPrefs.Natives mUserPrefsJniMock;
    @Mock private NtbWebUiCoordinator.Natives mNtbWebUiCoordinatorJniMock;
    @Mock private WebContents mWebContents;
    @Mock private EventForwarder mEventForwarder;
    @Mock private MenuOrKeyboardActionController mMenuOrKeyboardActionController;
    @Mock private StripLayoutHelper mNormalHelper;
    @Mock private StripLayoutTrailingButtonsCoordinator mTrailingButtonsCoordinator;
    @Mock private Tab mUndoTab;
    @Mock private Tab mNewTab;
    private final OneshotSupplierImpl<SideUiStateProvider> mSideUiStateProviderSupplier =
            new OneshotSupplierImpl<>();

    private final SettableMonotonicObservableSupplier<LayerTitleCache> mLayerTitleCacheSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableMonotonicObservableSupplier<TabModel> mTabModelSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableMonotonicObservableSupplier<TabContentManager>
            mTabContentManagerSupplier = ObservableSuppliers.createMonotonic();
    private StripLayoutHelperManager mStripLayoutHelperManager;
    private Activity mActivity;
    private ToolbarControlContainer mControlContainer;
    private ViewStub mTabHoverCardViewStub;
    private ViewStub mTabGroupHoverCardViewStub;
    private SettableMonotonicObservableSupplier<TabModelStartupInfo> mTabModelStartupInfoSupplier;
    private SettableNonNullObservableSupplier<Integer> mTabStripHeightSupplier;
    private int mToolbarPrimaryColor;
    private static final float SCREEN_WIDTH = 800.f;
    private static final float SCREEN_HEIGHT = 1600.f;
    private static final float VISIBLE_VIEWPORT_Y = 200.f;
    private static final int ORIENTATION = 2;
    private static final int TAB_STRIP_HEIGHT_PX = 40;
    private static final int FADE_TRANSITION_DURATION_MS = 200;
    private static final int FIRST_TAB_ID = 1;
    private static final int SECOND_TAB_ID = 2;

    private JniUniquePtr<NtbWebUiCoordinator.NativeTabStripNtbWebUiHost> mNtbWebUiNativePtr;

    @Before
    public void beforeTest() {
        GlicEnabling.setEnabledForTesting(ChromeFeatureList.isEnabled(ChromeFeatureList.GLIC));
        ActorKeyedServiceFactory.setForTesting(mActorKeyedService);
        when(mActorKeyedService.getActiveTasks()).thenReturn(Collections.emptyList());
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        TabStripSceneLayerJni.setInstanceForTesting(mTabStripSceneMock);
        TabUnderlineManagerJni.setInstanceForTesting(mTabUnderlineManagerNatives);
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        TabStripSceneLayer.setTestFlag(true);

        UserPrefsJni.setInstanceForTesting(mUserPrefsJniMock);
        when(mUserPrefsJniMock.get(mProfile)).thenReturn(mPrefService);
        when(mPrefService.createPrefChangeRegistrar()).thenReturn(mPrefChangeRegistrar);
        mNtbWebUiNativePtr = JniUniquePtr.createForTesting(1L);
        NtbWebUiCoordinatorJni.setInstanceForTesting(mNtbWebUiCoordinatorJniMock);
        when(mNtbWebUiCoordinatorJniMock.init(any(), any(), anyLong()))
                .thenReturn(mNtbWebUiNativePtr);
        when(mNtbWebUiCoordinatorJniMock.getWebContents(mNtbWebUiNativePtr))
                .thenReturn(mWebContents);
        when(mWebContents.getEventForwarder()).thenReturn(mEventForwarder);

        mLayerTitleCacheSupplier.set(mLayerTitleCache);
        mTabContentManagerSupplier.set(mTabContentManager);
        mTabModelSupplier.set(mStandardTabModel);

        mControlContainer = new ToolbarControlContainer(mActivity, null);
        mTabHoverCardViewStub = new ViewStub(mActivity);
        mTabGroupHoverCardViewStub = new ViewStub(mActivity);
        when(mToolbarManager.getStatusBarColorController()).thenReturn(mStatusBarColorController);
        when(mDesktopWindowStateManager.isInUnfocusedDesktopWindow()).thenReturn(false);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(new UnownedUserDataHost());
        when(mUpdateHost.getAnimationHandler())
                .thenReturn(new CompositorAnimationHandler(CallbackUtils.emptyRunnable()));
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        CollaborationServiceFactory.setForTesting(mCollaborationService);
        when(mCollaborationService.getServiceStatus()).thenReturn(mServiceStatus);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(false);
        when(mRenderHost.getResourceManager()).thenReturn(mResourceManager);

        initializeTest();
        CompositorAnimationHandler.setTestingMode(true);
    }

    @After
    public void tearDown() {
        if (mStripLayoutHelperManager != null) {
            mStripLayoutHelperManager.destroy();
        }
        mNtbWebUiNativePtr.destroy();
        TabStripSceneLayer.setTestFlag(false);
        CompositorAnimationHandler.setTestingMode(false);
        DeviceInfo.resetIsDesktopForTesting();
        ProfileManager.resetForTesting();
    }

    private void initializeTest() {
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mStandardTabModel);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mStandardTabModel);
        when(mTabModelSelector.getCurrentTabModelSupplier()).thenReturn(mTabModelSupplier);
        when(mStandardTabModel.getProfile()).thenReturn(mProfile);
        when(mStandardTabModel.getNativeSessionId()).thenReturn(1);

        mTabModelStartupInfoSupplier = ObservableSuppliers.createMonotonic();

        mTabStripHeightSupplier = ObservableSuppliers.createNonNull(TAB_STRIP_HEIGHT_PX);
        mToolbarPrimaryColor = SemanticColorUtils.getToolbarBackgroundPrimary(mActivity);
        when(mToolbarManager.getTabStripHeightSupplier()).thenReturn(mTabStripHeightSupplier);
        when(mToolbarManager.getPrimaryColor()).thenReturn(mToolbarPrimaryColor);
        TrackerFactory.setTrackerForTests(mTracker);

        mStripLayoutHelperManager = createStripLayoutHelperManager();
        ShadowLooper.idleMainLooper();
        mStripLayoutHelperManager.setTabStripTreeProviderForTesting(mTabStripTreeProvider);
        mStripLayoutHelperManager.setTabModelSelector(mTabModelSelector, mTabCreatorManager);
        mStripLayoutHelperManager.setIsTabStripHiddenByHeightTransition(false);
    }

    private StripLayoutHelperManager createStripLayoutHelperManager() {
        return new StripLayoutHelperManager(
                mActivity,
                mManagerHost,
                mUpdateHost,
                mRenderHost,
                mLayerTitleCacheSupplier,
                mTabModelStartupInfoSupplier,
                mLifecycleDispatcher,
                mMultiInstanceManager,
                mDragDropDelegate,
                mControlContainer,
                mTabHoverCardViewStub,
                mTabGroupHoverCardViewStub,
                mTabContentManagerSupplier,
                mBrowserControlStateProvider,
                mWindowAndroid,
                mToolbarManager,
                mDesktopWindowStateManager,
                mMultiWindowModeStateDispatcher,
                mActionConfirmationManager,
                mDataSharingTabManager,
                mBottomSheetController,
                ObservableSuppliers.createMonotonic(mShareDelegate),
                () -> mTabBookmarker,
                /* xrSpaceModeObservableSupplier= */ null,
                mBackPressManager,
                mSnackbarManager,
                mActivityResultTracker,
                (preventClose, invocationSource) -> {},
                mLeadingButtonDelegate,
                mSideUiStateProviderSupplier,
                mTabObscuringHandler,
                /* canActivateTabLayoutToggleMenuSupplier= */ null,
                mMenuOrKeyboardActionController,
                /* activityCreationUptimeMs= */ 0L,
                () -> mTabWindowManager);
    }

    @Test
    public void testGetBackgroundColor_ActivityFocusChange_NotInDesktopWindow() {
        when(mDesktopWindowStateManager.getAppHeaderState()).thenReturn(new AppHeaderState());
        assertEquals(
                "Initial strip background color is incorrect.",
                SemanticColorUtils.getColorSurfaceContainerHighest(mActivity),
                mStripLayoutHelperManager.getBackgroundColor());
        clearInvocations(mRenderHost);
        // Assume the current activity lost focus.
        mStripLayoutHelperManager.onTopResumedActivityChanged(false);
        assertEquals(
                "Strip background color should not be updated when activity focus state changes"
                        + " while not in desktop window.",
                SemanticColorUtils.getColorSurfaceContainerHighest(mActivity),
                mStripLayoutHelperManager.getBackgroundColor());
        verify(mRenderHost, never()).requestRender();
    }

    @Test
    @Config(sdk = 30)
    public void testGetBackgroundColor_ActivityFocusChange_LightTheme() {
        doTestBackgroundColorOnActivityFocusChange(
                /* isNightMode= */ false, /* isIncognito= */ false);
    }

    @Test
    @Config(qualifiers = "night", sdk = 30)
    public void testGetBackgroundColor_ActivityFocusChange_DarkTheme() {
        doTestBackgroundColorOnActivityFocusChange(
                /* isNightMode= */ true, /* isIncognito= */ false);
    }

    @Test
    @Config(sdk = 30)
    public void testGetBackgroundColor_ActivityFocusChange_Incognito() {
        mStripLayoutHelperManager.setIsIncognitoForTesting(true);
        doTestBackgroundColorOnActivityFocusChange(
                /* isNightMode= */ false, /* isIncognito= */ true);
    }

    private void doTestBackgroundColorOnActivityFocusChange(
            boolean isNightMode, boolean isIncognito) {
        var appHeaderState = Mockito.mock(AppHeaderState.class);
        doReturn(true).when(appHeaderState).isInDesktopWindow();
        when(mDesktopWindowStateManager.getAppHeaderState()).thenReturn(appHeaderState);
        @ColorInt int focusedColor = SemanticColorUtils.getColorSurfaceContainerHighest(mActivity);
        @ColorInt
        int unfocusedColor =
                isNightMode
                        ? SemanticColorUtils.getColorSurfaceContainerLow(mActivity)
                        : SemanticColorUtils.getColorSurfaceContainer(mActivity);

        if (isIncognito) {
            focusedColor = mActivity.getColor(R.color.tab_strip_tablet_bg_incognito);
            unfocusedColor = mActivity.getColor(R.color.tab_strip_tablet_bg_unfocused_incognito);
        }

        // Initially use the default tab strip background.
        assertEquals(
                "Initial strip background color is incorrect.",
                focusedColor,
                mStripLayoutHelperManager.getBackgroundColor());
        clearInvocations(mRenderHost);
        // Assume the current activity lost focus.
        mStripLayoutHelperManager.onTopResumedActivityChanged(false);
        assertEquals(
                "Strip background color should be updated when activity focus state changes to"
                        + " false.",
                unfocusedColor,
                mStripLayoutHelperManager.getBackgroundColor());
        verify(mRenderHost).requestRender();
        clearInvocations(mRenderHost);
        // Assume the current activity gained focus.
        mStripLayoutHelperManager.onTopResumedActivityChanged(true);
        assertEquals(
                "Strip background color should be updated when activity focus state changes to"
                        + " true.",
                focusedColor,
                mStripLayoutHelperManager.getBackgroundColor());
        verify(mRenderHost).requestRender();
    }

    @Test
    public void testGetBackgroundColor_ActivityStartsInUnfocusedDesktopWindow() {
        // Assume that the app starts in an unfocused desktop window.
        var appHeaderState =
                new AppHeaderState(new Rect(), new Rect(), /* isInDesktopWindow= */ true);
        when(mDesktopWindowStateManager.getAppHeaderState()).thenReturn(appHeaderState);
        when(mDesktopWindowStateManager.isInUnfocusedDesktopWindow()).thenReturn(true);
        initializeTest();

        @ColorInt
        int unfocusedLightThemeColor = SemanticColorUtils.getColorSurfaceContainer(mActivity);
        assertEquals(
                "Strip background color is incorrect.",
                unfocusedLightThemeColor,
                mStripLayoutHelperManager.getBackgroundColor());
    }

    @Test
    public void testOnBackgroundColorChanged() {
        initializeTest();

        mStripLayoutHelperManager.onAppHeaderStateChanged(new AppHeaderState());

        int normalColor = TabUiThemeUtil.getTabStripBackgroundColor(mActivity, false);
        verify(mDesktopWindowStateManager).onBackgroundColorChanged(normalColor);

        Mockito.reset(mDesktopWindowStateManager);
        mStripLayoutHelperManager.setIsIncognitoForTesting(true);
        mStripLayoutHelperManager.onAppHeaderStateChanged(new AppHeaderState());

        int incognitoColor = TabUiThemeUtil.getTabStripBackgroundColor(mActivity, true);
        verify(mDesktopWindowStateManager).onBackgroundColorChanged(incognitoColor);
    }

    @Test
    public void testButtonIconColor_DisableButtonStyle() {
        // Verify button icon color after disabling button style.
        assertEquals(
                "Unexpected incognito button color.",
                mActivity.getColorStateList(R.color.default_icon_color_tint_list).getDefaultColor(),
                mStripLayoutHelperManager.getModelSelectorButton().getTint());
    }

    @Test
    public void testSetTabModelStartupInfo() {
        // Setup
        int expectedStandardCount = 5;
        int expectedIncognitoCount = 0;
        int expectedStandardActiveTabIndex = 2;
        int expectedIncognitoActiveTabIndex = Tab.INVALID_TAB_ID;
        boolean expectedStandardCreatedTabOnStartup = false;
        boolean expectedIncognitoCreatedTabOnStartup = false;
        TabModelStartupInfo startupInfo =
                new TabModelStartupInfo(
                        expectedStandardCount,
                        expectedIncognitoCount,
                        expectedStandardActiveTabIndex,
                        expectedIncognitoActiveTabIndex,
                        expectedStandardCreatedTabOnStartup,
                        expectedIncognitoCreatedTabOnStartup);
        mTabModelStartupInfoSupplier.set(startupInfo);

        // Verify
        StripLayoutHelper standardHelper = mStripLayoutHelperManager.getStripLayoutHelper(false);
        assertEquals(
                "Unexpected standard tab count.",
                expectedStandardCount,
                standardHelper.getTabCountOnStartupForTesting());
        assertEquals(
                "Unexpected standard active tab index.",
                expectedStandardActiveTabIndex,
                standardHelper.getActiveTabIndexOnStartupForTesting());
        assertEquals(
                "Unexpected standard tab created on startup value",
                expectedStandardCreatedTabOnStartup,
                standardHelper.getCreatedTabOnStartupForTesting());

        StripLayoutHelper incognitoHelper = mStripLayoutHelperManager.getStripLayoutHelper(true);
        assertEquals(
                "Unexpected incognito tab count.",
                expectedIncognitoCount,
                incognitoHelper.getTabCountOnStartupForTesting());
        assertEquals(
                "Unexpected incognito active tab index.",
                expectedIncognitoActiveTabIndex,
                incognitoHelper.getActiveTabIndexOnStartupForTesting());
        assertEquals(
                "Unexpected incognito tab created on startup value",
                expectedIncognitoCreatedTabOnStartup,
                incognitoHelper.getCreatedTabOnStartupForTesting());
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    @Config(sdk = 30)
    public void testGetUpdatedSceneOverlayTree() {
        // Update the paddings.
        int leftPadding = 10;
        int rightPadding = 20;
        int topPaddingPx = 5;
        var appHeaderState =
                new AppHeaderState(
                        new Rect(0, 0, (int) SCREEN_WIDTH, (int) SCREEN_HEIGHT),
                        new Rect(
                                leftPadding,
                                0,
                                (int) (SCREEN_WIDTH - rightPadding),
                                TAB_STRIP_HEIGHT_PX + topPaddingPx),
                        true);
        mStripLayoutHelperManager.onAppHeaderStateChanged(appHeaderState);
        mStripLayoutHelperManager.onHeightChanged(
                TAB_STRIP_HEIGHT_PX + topPaddingPx, topPaddingPx, /* applyScrimOverlay= */ true);
        mStripLayoutHelperManager.onHeightTransitionFinished(true);

        // Invoke the method.
        mStripLayoutHelperManager.getUpdatedSceneOverlayTree(
                new RectF(), new RectF(), mResourceManager);

        // Verify the call to #pushAndUpdateStrip.
        verify(mTabStripTreeProvider)
                .pushAndUpdateStrip(
                        eq(mStripLayoutHelperManager),
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        eq(0f),
                        anyInt(),
                        anyFloat(),
                        eq((float) leftPadding),
                        eq((float) rightPadding),
                        eq((float) topPaddingPx));
    }

    @Test
    @Config(sdk = VERSION_CODES.R)
    public void testDragDropInstances_Success() {
        enableMultiInstance();
        initializeTest();
        assertNotNull(
                "Tab drag source should be set.",
                mStripLayoutHelperManager.getTabStripDragHandlerForTesting());
    }

    @Test
    @Config(sdk = BaseRobolectricTestRunner.MIN_SDK)
    public void testDragDropInstances_MultiInstanceNotEnabled_ReturnsNull() {
        initializeTest();
        assertNull(
                "Tab drag source should not be set.",
                mStripLayoutHelperManager.getTabStripDragHandlerForTesting());
    }

    @Test
    @Config(sdk = VERSION_CODES.S)
    public void testGetDragListener() {
        enableMultiInstance();
        initializeTest();
        assertNotNull("DragListener should be set.", mStripLayoutHelperManager.getDragListener());
    }

    @Test
    public void testGetFadeTransitionThresholdDp() {
        // Base Tablet threshold: 2 * minTabWidth(108) - tabOverlap(28) + newTabButton(48) = 236dp.
        int expectedThresholdDp = 236;
        assertEquals(expectedThresholdDp, mStripLayoutHelperManager.getFadeTransitionThresholdDp());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testGetFadeTransitionThresholdDp_TabSearchEnabled() {
        // Base (236) + Tab Search Button (48) = 284
        int expectedThresholdDp = 284;
        assertEquals(expectedThresholdDp, mStripLayoutHelperManager.getFadeTransitionThresholdDp());
    }

    @Test
    public void testGetFadeTransitionThresholdDp_DesktopDensity() {
        DeviceInfo.setIsDesktopForTesting(true);
        initializeTest();
        // Base Desktop threshold: 2 * minTabWidth(68) - tabOverlap(28) + newTabButton(32) = 140dp.
        int expectedThresholdDp = 140;
        assertEquals(expectedThresholdDp, mStripLayoutHelperManager.getFadeTransitionThresholdDp());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testGetFadeTransitionThresholdDp_DesktopDensity_TabSearchEnabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        initializeTest();
        // Base (140) + Tab Search Button (32) = 172
        int expectedThresholdDp = 172;
        assertEquals(expectedThresholdDp, mStripLayoutHelperManager.getFadeTransitionThresholdDp());
    }

    @Test
    public void testGetVirtualViews() {
        List<VirtualView> views = new ArrayList<>();
        mStripLayoutHelperManager.getVirtualViews(views);
        assertFalse("Views are not empty during regular mode.", views.isEmpty());
    }

    @Test
    public void testGetVirtualViews_TabSwitcher() {
        List<VirtualView> views = new ArrayList<>();
        mStripLayoutHelperManager.getTabSwitcherObserver().onFinishedShowing(LayoutType.HUB);
        mStripLayoutHelperManager.getVirtualViews(views);
        assertTrue("Views are empty when tab switcher is showing.", views.isEmpty());

        mStripLayoutHelperManager.getTabSwitcherObserver().onStartedHiding(LayoutType.HUB);
        mStripLayoutHelperManager.getVirtualViews(views);
        assertFalse("Views are not empty after tab switcher is hiding.", views.isEmpty());
    }

    @Test
    public void testGetVirtualViews_BrowserControlsOffset() {
        List<VirtualView> views = new ArrayList<>();
        doReturn(-1).when(mBrowserControlStateProvider).getTopControlOffset();
        mStripLayoutHelperManager.getVirtualViews(views);
        assertTrue("Views empty when browser controls partially visible.", views.isEmpty());
    }

    @Test
    public void testGetVirtualViews_TabStripHeightTransition() {
        List<VirtualView> views = new ArrayList<>();
        mStripLayoutHelperManager.setIsTabStripHiddenByHeightTransition(true);
        mStripLayoutHelperManager.getVirtualViews(views);
        assertTrue("Views are empty when tab strip hidden.", views.isEmpty());
        verify(mStatusBarColorController).setTabStripHiddenOnTablet(true);

        mStripLayoutHelperManager.setIsTabStripHiddenByHeightTransition(false);
        mStripLayoutHelperManager.onHeightChanged(40, 0, /* applyScrimOverlay= */ true);
        mStripLayoutHelperManager.getVirtualViews(views);
        assertTrue("Views are empty during tab strip transition.", views.isEmpty());
        // Invoked twice by #setIsTabStripHiddenByHeightTransition(), once in init and once here,
        // and once by #onHeightChanged().
        verify(mStatusBarColorController, times(3)).setTabStripHiddenOnTablet(false);

        mStripLayoutHelperManager.onHeightTransitionFinished(true);
        mStripLayoutHelperManager.getVirtualViews(views);
        assertFalse("Views are not empty after tab strip transition.", views.isEmpty());
    }

    @Test
    public void testCalculateScrimOpacityDuringTransition_Show() {
        // Test hide->show transition with simulated values.
        mStripLayoutHelperManager.onHeightChanged(
                TAB_STRIP_HEIGHT_PX, 0, /* applyScrimOverlay= */ true);
        float actual = mStripLayoutHelperManager.calculateScrimOpacityDuringHeightTransition(20f);
        float expected =
                StripLayoutHelperManager.TAB_STRIP_TRANSITION_INTERPOLATOR.getInterpolation(0.5f);
        assertEquals(expected, actual, 0f);
        actual = mStripLayoutHelperManager.calculateScrimOpacityDuringHeightTransition(30f);
        expected =
                StripLayoutHelperManager.TAB_STRIP_TRANSITION_INTERPOLATOR.getInterpolation(0.25f);
        assertEquals(expected, actual, 0f);
        // If an unexpected source happened to update the compositor frame during strip transition
        // when the yOffset=0, ignore this update.
        actual = mStripLayoutHelperManager.calculateScrimOpacityDuringHeightTransition(0f);
        assertEquals(expected, actual, 0f);
        mStripLayoutHelperManager.onHeightTransitionFinished(true);
    }

    @Test
    public void testCalculateScrimOpacityDuringTransition_Hide() {
        // Test show->hide transition with simulated values.
        mStripLayoutHelperManager.onHeightChanged(0, 0, /* applyScrimOverlay= */ true);
        float actual = mStripLayoutHelperManager.calculateScrimOpacityDuringHeightTransition(30f);
        float expected =
                StripLayoutHelperManager.TAB_STRIP_TRANSITION_INTERPOLATOR.getInterpolation(0.25f);
        assertEquals(expected, actual, 0f);
        actual = mStripLayoutHelperManager.calculateScrimOpacityDuringHeightTransition(20f);
        expected =
                StripLayoutHelperManager.TAB_STRIP_TRANSITION_INTERPOLATOR.getInterpolation(0.5f);
        assertEquals(expected, actual, 0f);
        // If an unexpected source happened to update the compositor frame during strip transition
        // when the yOffset=-10, ignore this update.
        actual = mStripLayoutHelperManager.calculateScrimOpacityDuringHeightTransition(30f);
        assertEquals(expected, actual, 0f);
        mStripLayoutHelperManager.onHeightTransitionFinished(true);
    }

    @Test
    public void testTouchEventsIgnoredOnPaddings() {
        // Update the size and paddings.
        int leftPadding = 10;
        int rightPadding = 20;
        int topPadding = 5;
        int newHeight = TAB_STRIP_HEIGHT_PX + topPadding;
        var appHeaderState =
                new AppHeaderState(
                        new Rect(0, 0, (int) SCREEN_WIDTH, (int) SCREEN_HEIGHT),
                        new Rect(
                                leftPadding,
                                0,
                                (int) (SCREEN_WIDTH - rightPadding),
                                TAB_STRIP_HEIGHT_PX),
                        true);
        mStripLayoutHelperManager.onAppHeaderStateChanged(appHeaderState);
        mStripLayoutHelperManager.onHeightChanged(
                newHeight, topPadding, /* applyScrimOverlay= */ true);
        mStripLayoutHelperManager.onHeightTransitionFinished(true);
        mStripLayoutHelperManager.onSizeChanged(
                SCREEN_WIDTH, SCREEN_HEIGHT, VISIBLE_VIEWPORT_Y, ORIENTATION);

        float yCenterOfStrip = newHeight / 2f;
        assertTrue(
                "Event on margins should be handled.",
                motionEventHandled(leftPadding, yCenterOfStrip));

        // Verify side padding events.
        // Standard (Left-Click) -> Ignored (falls through to window resize)
        assertFalse(
                "Event on left padding (standard) should not be handled.",
                motionEventHandled(leftPadding - 1, yCenterOfStrip));
        assertFalse(
                "Event on right padding (standard) should not be handled.",
                motionEventHandled(SCREEN_WIDTH - rightPadding + 1, yCenterOfStrip));

        // Secondary (Right-Click) -> Handled (Context Menu)
        assertTrue(
                "Event on left padding (secondary) should be handled.",
                motionEventHandledWithSecondaryButton(leftPadding - 1, yCenterOfStrip));
        assertTrue(
                "Event on right padding (secondary) should be handled.",
                motionEventHandledWithSecondaryButton(
                        SCREEN_WIDTH - rightPadding + 1, yCenterOfStrip));
    }

    @Test
    @Config(sdk = 30)
    public void testTopPadding() {
        int topPadding = 10;
        mStripLayoutHelperManager.onHeightChanged(
                TAB_STRIP_HEIGHT_PX + topPadding, topPadding, /* applyScrimOverlay= */ true);
        mStripLayoutHelperManager.onHeightTransitionFinished(true);
        mStripLayoutHelperManager.onSizeChanged(
                SCREEN_WIDTH, SCREEN_HEIGHT, VISIBLE_VIEWPORT_Y, ORIENTATION);

        assertFalse(
                "Event on top padding should not be handled.",
                motionEventHandled(SCREEN_WIDTH / 2, 0));
        assertFalse(
                "Event on top padding should not be handled.",
                motionEventHandled(SCREEN_WIDTH / 2, topPadding - 1));
        assertTrue(
                "Secondary button event on top padding should be handled.",
                motionEventHandledWithSecondaryButton(SCREEN_WIDTH / 2, 0));
        assertTrue(
                "Event should be handled below top padding.",
                motionEventHandled(SCREEN_WIDTH / 2, topPadding));
        assertTrue(
                "Ensure top padding increase the entire height",
                motionEventHandled(SCREEN_WIDTH / 2, topPadding + TAB_STRIP_HEIGHT_PX - 1));

        // topBound(5) = msbOffsetY(3) + topPadding(10) - touchSlop(8)
        // bottomBound(53) = msbOffsetY(3) + topPadding(10) + msbHeight(32) + touchSlop(8)
        assertEquals(
                "Touch target top bound for MSB is incorrect.",
                5,
                mStripLayoutHelperManager.getModelSelectorButton().getTouchTargetBounds().top,
                0f);
        assertEquals(
                "Touch target bottom bound for MSB is incorrect.",
                53,
                mStripLayoutHelperManager.getModelSelectorButton().getTouchTargetBounds().bottom,
                0f);
    }

    @Test
    @Config(sdk = 30)
    public void testUpdateTouchableAreas_WithModelSelectorButton_StripVisible() {
        doTestUpdateTouchableAreas_WithModelSelectorButton(/* showStrip= */ true);
    }

    @Test
    @Config(sdk = 30)
    public void testUpdateTouchableAreas_WithModelSelectorButton_StripInvisible() {
        doTestUpdateTouchableAreas_WithModelSelectorButton(/* showStrip= */ false);
    }

    private void doTestUpdateTouchableAreas_WithModelSelectorButton(boolean showStrip) {
        int leftPadding = 10;
        int rightPadding = 20;
        int topPadding = 5;
        var appHeaderState =
                new AppHeaderState(
                        new Rect(0, 0, (int) SCREEN_WIDTH, (int) SCREEN_HEIGHT),
                        new Rect(
                                leftPadding,
                                0,
                                (int) (SCREEN_WIDTH - rightPadding),
                                TAB_STRIP_HEIGHT_PX + topPadding),
                        true);

        // Ensure incognito icon is showing.
        when(mStandardTabModel.getCount()).thenReturn(1);
        mStripLayoutHelperManager.getModelSelectorButton().setVisible(true);

        mStripLayoutHelperManager.onSizeChanged(
                SCREEN_WIDTH, SCREEN_HEIGHT, VISIBLE_VIEWPORT_Y, ORIENTATION);
        mStripLayoutHelperManager.onAppHeaderStateChanged(appHeaderState);
        mStripLayoutHelperManager.onHeightChanged(
                TAB_STRIP_HEIGHT_PX + topPadding, topPadding, /* applyScrimOverlay= */ true);
        mStripLayoutHelperManager.onHeightTransitionFinished(true);

        float newOpacity = showStrip ? 0f : 1f;
        mStripLayoutHelperManager.onFadeTransitionRequested(
                newOpacity, FADE_TRANSITION_DURATION_MS);

        mStripLayoutHelperManager.updateOverlay(0, 0);

        List<Rect> exclusionRects = mControlContainer.getSystemGestureExclusionRects();

        if (showStrip) {
            assertEquals("Number of exclusion rects is wrong.", 2, exclusionRects.size());

            Rect rect = exclusionRects.get(0);
            assertEquals("rect.top should be the top padding of the strip.", topPadding, rect.top);
            assertEquals(
                    "rect.bottom should be the height of the strip.",
                    TAB_STRIP_HEIGHT_PX + topPadding,
                    rect.bottom);

            Rect rect2 = exclusionRects.get(1);
            // Left: 732 = width(800) - rightPadding(20) - modelSelectorWidth(32) - endPadding(8) -
            // clickSlop(8)
            // Top: 5 = max(topPadding(5) , topPadding(5) + modelSelectorYOffset(3) -
            // clickSlop(8)))
            // Right: 780 =  width(800) - rightPadding(20) - endPadding(8) + clickSlop(8)
            // Bottom: 45 = min(height(45),  topPadding(5) + modelSelectorHeight(32) +
            // clickSlop(8))
            assertEquals(
                    "2nd rect should represent model selector button.",
                    new Rect(732, 5, 780, 45),
                    rect2);
        } else {
            assertEquals("Number of exclusion rects is wrong.", 1, exclusionRects.size());

            Rect rect = exclusionRects.get(0);
            assertEquals("rect.left should be 0.", 0, rect.left);
            assertEquals("rect.top should be 0.", 0, rect.top);
            assertEquals("rect.right should be 0.", 0, rect.right);
            assertEquals("rect.bottom should be 0.", 0, rect.bottom);
        }
    }

    @Test
    @Config(sdk = 30)
    public void testUpdateTouchableAreas_NoModelSelectorButton() {
        int leftPadding = 10;
        int rightPadding = 20;
        int topPadding = 5;
        var appHeaderState =
                new AppHeaderState(
                        new Rect(0, 0, (int) SCREEN_WIDTH, (int) SCREEN_HEIGHT),
                        new Rect(
                                leftPadding,
                                0,
                                (int) (SCREEN_WIDTH - rightPadding),
                                TAB_STRIP_HEIGHT_PX + topPadding),
                        true);

        // Ensure incognito icon is NOT showing.
        mStripLayoutHelperManager.getModelSelectorButton().setVisible(false);

        mStripLayoutHelperManager.onSizeChanged(
                SCREEN_WIDTH, SCREEN_HEIGHT, VISIBLE_VIEWPORT_Y, ORIENTATION);
        mStripLayoutHelperManager.onAppHeaderStateChanged(appHeaderState);
        mStripLayoutHelperManager.onHeightChanged(
                TAB_STRIP_HEIGHT_PX + topPadding, topPadding, /* applyScrimOverlay= */ true);
        mStripLayoutHelperManager.onHeightTransitionFinished(true);
        mStripLayoutHelperManager.updateOverlay(0, 0);

        List<Rect> exclusionRects = mControlContainer.getSystemGestureExclusionRects();
        assertEquals("Number of exclusion rects is wrong.", 1, exclusionRects.size());

        Rect rect = exclusionRects.get(0);
        assertEquals("rect.top should be the top padding of the strip.", topPadding, rect.top);
        assertEquals(
                "rect.bottom should be the height of the strip.",
                TAB_STRIP_HEIGHT_PX + topPadding,
                rect.bottom);
    }

    @Test
    @Config(sdk = 30)
    public void testUpdateTouchableAreas_WithNewTabButton() {
        int leftPadding = 10;
        int rightPadding = 20;
        int topPadding = 5;
        var appHeaderState =
                new AppHeaderState(
                        new Rect(0, 0, (int) SCREEN_WIDTH, (int) SCREEN_HEIGHT),
                        new Rect(
                                leftPadding,
                                0,
                                (int) (SCREEN_WIDTH - rightPadding),
                                TAB_STRIP_HEIGHT_PX + topPadding),
                        true);

        // Set startup info with 1 tab, which should make the new tab button visible.
        TabModelStartupInfo startupInfo = new TabModelStartupInfo(1, 0, 0, -1, false, false);
        mTabModelStartupInfoSupplier.set(startupInfo);

        // Ensure incognito icon is NOT showing.
        mStripLayoutHelperManager.getModelSelectorButton().setVisible(false);

        mStripLayoutHelperManager.onSizeChanged(
                SCREEN_WIDTH, SCREEN_HEIGHT, VISIBLE_VIEWPORT_Y, ORIENTATION);
        mStripLayoutHelperManager.onAppHeaderStateChanged(appHeaderState);
        mStripLayoutHelperManager.onHeightChanged(
                TAB_STRIP_HEIGHT_PX + topPadding, topPadding, /* applyScrimOverlay= */ true);
        mStripLayoutHelperManager.onHeightTransitionFinished(true);
        mStripLayoutHelperManager.updateOverlay(0, 0);

        List<Rect> exclusionRects = mControlContainer.getSystemGestureExclusionRects();
        assertEquals("Number of exclusion rects is wrong.", 2, exclusionRects.size());

        Rect rect = exclusionRects.get(0);
        assertEquals("rect.top should be the top padding of the strip.", topPadding, rect.top);
        assertEquals(
                "rect.bottom should be the height of the strip.",
                TAB_STRIP_HEIGHT_PX + topPadding,
                rect.bottom);

        Rect ntbRect = exclusionRects.get(1);
        // The NTB touch target is calculated based on its draw position, expanded by click slop,
        // and then offset by the top padding.
        // Expected drawX for NTB with one tab is ~271dp.
        // Left: 271 (drawX) - 8 (clickSlop) = 263
        // Top: 3 (drawY) + 5 (topPadding) - 8 (clickSlop) = 0
        // Right: 271 (drawX) + 32 (width) + 8 (clickSlop) = 311
        // Bottom: 3 (drawY) + 5 (topPadding) + 32 (height) + 8 (clickSlop) = 48
        assertEquals(
                "2nd rect should represent new tab button.", new Rect(263, 0, 311, 48), ntbRect);
    }

    @Test
    @Config(sdk = 30)
    public void testResizeDesktopWindow() {
        // Initially resize the window to hide the strip by triggering the fade transition.
        resizeDesktopWindowAndTriggerFadeTransition(/* showStrip= */ false);
        // Simulate a size change that keeps the strip invisible without re-triggering the fade
        // transition.
        mStripLayoutHelperManager.onSizeChanged(
                SCREEN_WIDTH - 1, SCREEN_HEIGHT, VISIBLE_VIEWPORT_Y, ORIENTATION);
        // Verify that a motion event on the strip is still not handled.
        assertFalse(
                "Strip motion event should not be handled.",
                motionEventHandled(SCREEN_WIDTH / 2, TAB_STRIP_HEIGHT_PX / 2f));

        // Resize the window to show the strip by triggering the fade transition.
        resizeDesktopWindowAndTriggerFadeTransition(/* showStrip= */ true);
        // Simulate a size change that keeps the strip visible without re-triggering the fade
        // transition.
        mStripLayoutHelperManager.onSizeChanged(
                SCREEN_WIDTH + 1, SCREEN_HEIGHT, VISIBLE_VIEWPORT_Y, ORIENTATION);
        // Verify that a motion event on the strip is still handled.
        assertTrue(
                "Strip motion event should be handled.",
                motionEventHandled(SCREEN_WIDTH / 2, TAB_STRIP_HEIGHT_PX / 2f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testIncognitoSwitcherDisabled() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        initializeTest();
        assertNull(
                "Incognto switcher button should not be created.",
                mStripLayoutHelperManager.getModelSelectorButton());
    }

    @Test
    @Config(sdk = 30)
    public void testSimultaneousHeightAndFadeTransitions() {
        // Initially open a desktop window with a visible strip.
        resizeDesktopWindowAndTriggerFadeTransition(/* showStrip= */ true);
        // Simulate a size change that requires a top padding update while making the strip
        // invisible. This would trigger both the height and fade transitions, with the fade
        // transition impacting the strip visibility.
        int newTopPadding = 3;
        mStripLayoutHelperManager.onFadeTransitionRequested(1f, 0);
        mStripLayoutHelperManager.onHeightChanged(
                TAB_STRIP_HEIGHT_PX + newTopPadding, newTopPadding, /* applyScrimOverlay= */ false);
        mStripLayoutHelperManager.onHeightTransitionFinished(true);

        // Verify strip height.
        assertEquals(
                "Strip height is incorrect.",
                TAB_STRIP_HEIGHT_PX + newTopPadding,
                mStripLayoutHelperManager.getHeight(),
                0f);
        // Verify the strip visibility.
        assertEquals(
                "Strip visibility is incorrect.",
                StripVisibilityState.HIDDEN_BY_FADE,
                (int) mStripLayoutHelperManager.getStripVisibilityStateSupplier().get());
        // Verify that a motion event on the strip is not handled.
        assertFalse(
                "Strip motion event should not be handled.",
                motionEventHandled(SCREEN_WIDTH / 2, TAB_STRIP_HEIGHT_PX / 2f));
    }

    @Test
    public void testStatusBarColorUpdateInFadeTransition() {
        // Simulate a fade transition to hide the strip.
        mStripLayoutHelperManager.onFadeTransitionRequested(1f, 0);
        // Verify the strip visibility.
        assertEquals(
                "Strip visibility is incorrect.",
                StripVisibilityState.HIDDEN_BY_FADE,
                (int) mStripLayoutHelperManager.getStripVisibilityStateSupplier().get());
        // Verify StatusBarColorController method invocations during the transition.
        InOrder hideTransition = Mockito.inOrder(mStatusBarColorController);
        hideTransition.verify(mStatusBarColorController).setTabStripHiddenOnTablet(true);
        hideTransition
                .verify(mStatusBarColorController)
                .setTabStripColorOverlay(mToolbarPrimaryColor, 1f);

        // Simulate a fade transition to show the strip.
        mStripLayoutHelperManager.onFadeTransitionRequested(0f, 0);
        // Verify StatusBarColorController method invocations during the transition.
        InOrder showTransition = Mockito.inOrder(mStatusBarColorController);
        showTransition.verify(mStatusBarColorController).setTabStripHiddenOnTablet(false);
        showTransition
                .verify(mStatusBarColorController)
                .setTabStripColorOverlay(mToolbarPrimaryColor, 0f);
    }

    @Test
    public void testHeightTransitionAcrossWindowingModes() {
        // Simulate a height transition to hide the strip.
        mStripLayoutHelperManager.onHeightChanged(0, 0, /* applyScrimOverlay= */ true);
        mStripLayoutHelperManager.onHeightTransitionFinished(true);
        // Verify the strip visibility.
        assertNotEquals(
                "StripVisibilityState.HIDDEN_BY_HEIGHT_TRANSITION should be set.",
                0,
                StripVisibilityState.HIDDEN_BY_HEIGHT_TRANSITION
                        & mStripLayoutHelperManager.getStripVisibilityStateSupplier().get());

        // Simulate a switch to a small desktop window.
        int topPadding = 5;
        mStripLayoutHelperManager.onHeightChanged(
                TAB_STRIP_HEIGHT_PX + topPadding, topPadding, /* applyScrimOverlay= */ false);
        mStripLayoutHelperManager.onHeightTransitionFinished(true);
        mStripLayoutHelperManager.onFadeTransitionRequested(1f, 0);

        // Verify the strip visibility.
        assertEquals(
                "StripVisibilityState.HIDDEN_BY_HEIGHT_TRANSITION should be unset.",
                0,
                StripVisibilityState.HIDDEN_BY_HEIGHT_TRANSITION
                        & mStripLayoutHelperManager.getStripVisibilityStateSupplier().get());
        assertNotEquals(
                "StripVisibilityState.HIDDEN_BY_FADE should be set.",
                0,
                StripVisibilityState.HIDDEN_BY_FADE
                        & mStripLayoutHelperManager.getStripVisibilityStateSupplier().get());
    }

    @Test
    public void testFadeTransitionAcrossWindowingModes() {
        // Simulate a fade transition to hide the strip.
        mStripLayoutHelperManager.onFadeTransitionRequested(1f, 0);
        // Verify the strip visibility.
        assertNotEquals(
                "StripVisibilityState.HIDDEN_BY_FADE should be set.",
                0,
                StripVisibilityState.HIDDEN_BY_FADE
                        & mStripLayoutHelperManager.getStripVisibilityStateSupplier().get());

        // Simulate switching out of desktop windowing mode.
        mStripLayoutHelperManager.onHeightChanged(
                TAB_STRIP_HEIGHT_PX, 0, /* applyScrimOverlay= */ true);
        mStripLayoutHelperManager.onHeightTransitionFinished(true);
        // Verify the strip visibility.
        assertEquals(
                "Strip visibility is incorrect.",
                0,
                (int) mStripLayoutHelperManager.getStripVisibilityStateSupplier().get());
        assertEquals(
                "StripVisibilityState.HIDDEN_BY_HEIGHT_TRANSITION should be unset.",
                0,
                StripVisibilityState.HIDDEN_BY_HEIGHT_TRANSITION
                        & mStripLayoutHelperManager.getStripVisibilityStateSupplier().get());
        assertEquals(
                "StripVisibilityState.HIDDEN_BY_FADE should be unset.",
                0,
                StripVisibilityState.HIDDEN_BY_FADE
                        & mStripLayoutHelperManager.getStripVisibilityStateSupplier().get());
    }

    private void resizeDesktopWindowAndTriggerFadeTransition(boolean showStrip) {
        int leftPadding = 10;
        int rightPadding = 20;
        int topPadding = 5;
        // Simulate the |mTopPadding| update when switching to a desktop window.
        mStripLayoutHelperManager.onHeightChanged(
                TAB_STRIP_HEIGHT_PX + topPadding, topPadding, /* applyScrimOverlay= */ false);
        mStripLayoutHelperManager.onHeightTransitionFinished(true);
        // Simulate a window size change in a desktop window.
        var appHeaderState =
                new AppHeaderState(
                        new Rect(0, 0, (int) SCREEN_WIDTH, (int) SCREEN_HEIGHT),
                        new Rect(
                                leftPadding,
                                0,
                                (int) (SCREEN_WIDTH - rightPadding),
                                TAB_STRIP_HEIGHT_PX + topPadding),
                        true);
        float newOpacity = showStrip ? 0f : 1f;
        mStripLayoutHelperManager.onAppHeaderStateChanged(appHeaderState);
        mStripLayoutHelperManager.onSizeChanged(
                SCREEN_WIDTH, SCREEN_HEIGHT, VISIBLE_VIEWPORT_Y, ORIENTATION);
        mStripLayoutHelperManager.onFadeTransitionRequested(newOpacity, 0);

        var expectedVisibilityState =
                showStrip ? StripVisibilityState.VISIBLE : StripVisibilityState.HIDDEN_BY_FADE;
        assertEquals(
                "Strip visibility after fade transition is incorrect.",
                expectedVisibilityState,
                (int) mStripLayoutHelperManager.getStripVisibilityStateSupplier().get());
        // Verify that the correct rect is set in the motion event filter.
        RectF motionEventFilterArea =
                ((AreaMotionEventFilter) mStripLayoutHelperManager.getEventFilter())
                        .getEventAreaForTesting();
        // Motion event area should be an empty rect on an invisible strip.
        var expectedMotionEventArea =
                showStrip
                        ? new RectF(
                                leftPadding,
                                topPadding,
                                SCREEN_WIDTH - rightPadding,
                                TAB_STRIP_HEIGHT_PX + topPadding)
                        : new RectF();
        assertEquals(
                "Motion event filter area is incorrect.",
                expectedMotionEventArea,
                motionEventFilterArea);
        var yCenterOfStrip = TAB_STRIP_HEIGHT_PX / 2;
        // Verify that a motion event is handled or not, based on the strip visibility state.
        assertEquals(
                "Strip motion event handling based on strip visibility state is incorrect.",
                showStrip,
                motionEventHandled(leftPadding, yCenterOfStrip));
    }

    private boolean motionEventHandled(float x, float y) {
        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, x, y, 0);
        return mStripLayoutHelperManager.getEventFilter().onInterceptTouchEvent(event, false);
    }

    private boolean motionEventHandledWithSecondaryButton(float x, float y) {
        MotionEvent event = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, x, y, 0);
        event.setButtonState(MotionEvent.BUTTON_SECONDARY);
        return mStripLayoutHelperManager.getEventFilter().onInterceptTouchEvent(event, false);
    }

    @Test
    public void testPushAndUpdateStrip() {
        mTabStripHeightSupplier.set(0);
        mStripLayoutHelperManager.onHeightChanged(0, 0, true);

        // The offset is corrected to be 0, while the scrim is not 0.
        doReturn(-10).when(mBrowserControlStateProvider).getTopControlOffset();
        mStripLayoutHelperManager.onLayerYOffsetChanged(0, TAB_STRIP_HEIGHT_PX - 10);
        mStripLayoutHelperManager.getUpdatedSceneOverlayTree(
                new RectF(), new RectF(), mResourceManager);

        ArgumentCaptor<Float> scrimOpacityCaptor = ArgumentCaptor.forClass(Float.class);
        verify(mTabStripTreeProvider)
                .pushAndUpdateStrip(
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        /* yOffset= */ eq(0f),
                        anyInt(),
                        /* scrimOpacity= */ scrimOpacityCaptor.capture(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());
        float scrimOpacity = scrimOpacityCaptor.getValue();
        assertNotEquals("Scrim should not have 0 opacity.", 0f, scrimOpacity, 0.01f);
        clearInvocations(mTabStripTreeProvider);

        // Even when top control offset changed, as long as no new onLayerYOffsetChanged is not
        // called, scrim opacity should not change.
        doReturn(-10).when(mBrowserControlStateProvider).getTopControlOffset();
        mStripLayoutHelperManager.getUpdatedSceneOverlayTree(
                new RectF(), new RectF(), mResourceManager);
        verify(mTabStripTreeProvider)
                .pushAndUpdateStrip(
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        /* yOffset= */ eq(0f),
                        anyInt(),
                        /* scrimOpacity= */ scrimOpacityCaptor.capture(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());
        assertEquals(
                "The scrim opacity should not change.",
                scrimOpacity,
                scrimOpacityCaptor.getValue(),
                0.01f);
    }

    @Test
    public void testOnLayerYOffsetChanged_RequestsRenderWithoutDirectPush() {
        mStripLayoutHelperManager.getUpdatedSceneOverlayTree(
                new RectF(), new RectF(), mResourceManager);
        clearInvocations(mRenderHost, mTabStripTreeProvider);
        float density = mActivity.getResources().getDisplayMetrics().density;

        // When showing and offset changes, requestRender() is called without pushing directly.
        mStripLayoutHelperManager.onLayerYOffsetChanged(-10, TAB_STRIP_HEIGHT_PX);
        verify(mRenderHost).requestRender();
        verify(mTabStripTreeProvider, never())
                .pushAndUpdateStrip(
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        anyFloat(),
                        anyInt(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());

        // Subsequent getUpdatedSceneOverlayTree() pushes the recorded yOffset.
        mStripLayoutHelperManager.getUpdatedSceneOverlayTree(
                new RectF(), new RectF(), mResourceManager);
        verify(mTabStripTreeProvider)
                .pushAndUpdateStrip(
                        any(),
                        any(),
                        any(),
                        eq(mResourceManager),
                        any(),
                        any(),
                        /* yOffset= */ eq(-10f / density),
                        anyInt(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());

        // Same (yOffset, visibleHeight) does not request another render.
        clearInvocations(mRenderHost, mTabStripTreeProvider);
        mStripLayoutHelperManager.onLayerYOffsetChanged(-10, TAB_STRIP_HEIGHT_PX);
        verify(mRenderHost, never()).requestRender();

        // When obscured, offset changes record the offset without requesting render.
        mStripLayoutHelperManager.setStripVisibilityState(
                StripVisibilityState.OBSCURED, /* clear= */ false);
        mStripLayoutHelperManager.onLayerYOffsetChanged(-20, TAB_STRIP_HEIGHT_PX);
        verify(mRenderHost, never()).requestRender();

        // After clearing OBSCURED, getUpdatedSceneOverlayTree() pushes the recorded offset.
        mStripLayoutHelperManager.setStripVisibilityState(
                StripVisibilityState.OBSCURED, /* clear= */ true);
        mStripLayoutHelperManager.getUpdatedSceneOverlayTree(
                new RectF(), new RectF(), mResourceManager);
        verify(mTabStripTreeProvider)
                .pushAndUpdateStrip(
                        any(),
                        any(),
                        any(),
                        eq(mResourceManager),
                        any(),
                        any(),
                        /* yOffset= */ eq(-20f / density),
                        anyInt(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());
    }

    @Test
    public void testLoadingStateChanged_toDifferentDocument() throws Exception {
        // Setup: Create a tab and a corresponding StripLayoutTab.
        Tab tab = mock(Tab.class);
        int tabId = 1;
        when(tab.getId()).thenReturn(tabId);
        when(tab.isOffTheRecord()).thenReturn(false);

        StripLayoutHelper standardHelper = mStripLayoutHelperManager.getStripLayoutHelper(false);
        var callback = mock(TabLoadTrackerCallback.class);
        StripLayoutTab stripTab =
                new StripLayoutTab(
                        mActivity,
                        tabId,
                        null,
                        null,
                        null,
                        null,
                        callback,
                        mUpdateHost,
                        false,
                        false,
                        /* alertState= */ TabAlert.NONE);

        standardHelper.setStripLayoutTabsForTesting(new StripLayoutTab[] {stripTab});

        TabModelSelectorTabObserver observer =
                mStripLayoutHelperManager.getTabModelSelectorTabObserverForTesting();

        // Verify initial state.
        assertFalse("Tab should not be loading initially.", stripTab.isLoading());

        // 1. Test onLoadStarted with toDifferentDocument = false (always ignored).
        observer.onLoadStarted(tab, false);
        assertFalse(
                "Tab should not start loading for same-document navigation.", stripTab.isLoading());

        // 2. Test onLoadStarted with toDifferentDocument = true (should trigger).
        observer.onLoadStarted(tab, true);
        assertTrue(
                "Tab should start loading for different-document navigation.",
                stripTab.isLoading());

        // 3. Test onLoadStopped with toDifferentDocument = false (ignored when fix is disabled,
        // stops loading when fix is enabled or on desktop).
        observer.onLoadStopped(tab, false);
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.TAB_STRIP_STOP_SPINNER_ON_LOAD_STOP)
                || DeviceInfo.isDesktop()) {
            // Advance clock and run delayed tasks to allow TabLoadTracker's 100ms delay to expire.
            ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
            assertFalse(
                    "Tab should stop loading after same-document stop when fix is enabled.",
                    stripTab.isLoading());
        } else {
            assertTrue(
                    "Tab should still be loading after same-document stop when fix is disabled.",
                    stripTab.isLoading());

            // 4. Test onLoadStopped with toDifferentDocument = true (should trigger).
            observer.onLoadStopped(tab, true);
            // Advance clock and run delayed tasks to allow TabLoadTracker's 100ms delay to expire.
            ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
            assertFalse(
                    "Tab should stop loading after different-document stop.", stripTab.isLoading());
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_STRIP_STOP_SPINNER_ON_LOAD_STOP)
    public void testLoadingStateChanged_spinnerFix() throws Exception {
        // Setup: Create a tab and a corresponding StripLayoutTab.
        Tab tab = mock(Tab.class);
        int tabId = 1;
        when(tab.getId()).thenReturn(tabId);
        when(tab.isOffTheRecord()).thenReturn(false);

        StripLayoutHelper standardHelper = mStripLayoutHelperManager.getStripLayoutHelper(false);
        var callback = mock(TabLoadTrackerCallback.class);
        StripLayoutTab stripTab =
                new StripLayoutTab(
                        mActivity,
                        tabId,
                        null,
                        null,
                        null,
                        null,
                        callback,
                        mUpdateHost,
                        false,
                        false,
                        /* alertState= */ TabAlert.NONE);

        standardHelper.setStripLayoutTabsForTesting(new StripLayoutTab[] {stripTab});

        TabModelSelectorTabObserver observer =
                mStripLayoutHelperManager.getTabModelSelectorTabObserverForTesting();

        // 1. Test onLoadProgressChanged at 1.0f stops loading.
        observer.onLoadStarted(tab, true);
        assertTrue(stripTab.isLoading());
        observer.onLoadProgressChanged(tab, 1.0f);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertFalse(stripTab.isLoading());

        // 2. Test onPageLoadFailed stops loading.
        observer.onLoadStarted(tab, true);
        assertTrue(stripTab.isLoading());
        observer.onPageLoadFailed(tab, -1);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertFalse(stripTab.isLoading());

        // 3. Test onDocumentLoadedInPrimaryMainFrame stops loading.
        observer.onLoadStarted(tab, true);
        assertTrue(stripTab.isLoading());
        observer.onDocumentLoadedInPrimaryMainFrame(tab);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertFalse(stripTab.isLoading());

        // 4. Test same-document navigations never show the spinner (b/562909544).
        clearInvocations(callback);
        observer.onLoadStarted(tab, false);
        assertFalse("Same-document navigation should not show the spinner.", stripTab.isLoading());
        observer.onLoadStopped(tab, false);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertFalse(stripTab.isLoading());
        verify(callback, never()).loadStateChanged(tabId);
    }

    @Test
    public void testUpdateObscured() {
        List<VirtualView> views = new ArrayList<>();
        mStripLayoutHelperManager.getVirtualViews(views);
        assertFalse("Should have virtual views initially", views.isEmpty());

        mStripLayoutHelperManager.updateObscured(
                /* obscureTabContent= */ false, /* obscureToolbar= */ true);

        views.clear();
        mStripLayoutHelperManager.getVirtualViews(views);
        assertTrue("Should have no virtual views when obscured", views.isEmpty());

        mStripLayoutHelperManager.updateObscured(
                /* obscureTabContent= */ false, /* obscureToolbar= */ false);

        views.clear();
        mStripLayoutHelperManager.getVirtualViews(views);
        assertFalse("Should have virtual views again after unobscured", views.isEmpty());
    }

    @Test
    public void testUrlTextChangeClearsHoverState() {
        var activeLayoutHelper = mStripLayoutHelperManager.getActiveStripLayoutHelper();
        activeLayoutHelper.setLastHoveredTabForTesting(mHoveredStripTab);
        assertNotNull(
                "Last hovered tab should be set initially.",
                activeLayoutHelper.getLastHoveredTab());

        mStripLayoutHelperManager.simulateUrlTextChangeForTesting("test");

        assertNull(
                "Last hovered tab should be cleared on URL text change.",
                activeLayoutHelper.getLastHoveredTab());
    }

    @Test
    public void testControlsOffsetChanged_UpdatesStripVisibilityStateAndEventFilterArea() {
        mStripLayoutHelperManager.onSizeChanged(
                SCREEN_WIDTH, SCREEN_HEIGHT, VISIBLE_VIEWPORT_Y, ORIENTATION);
        assertTrue(
                "Strip motion event should be handled when controls are fully visible.",
                motionEventHandled(SCREEN_WIDTH / 2, TAB_STRIP_HEIGHT_PX / 2f));
        assertEquals(
                "Strip should be visible initially.",
                StripVisibilityState.VISIBLE,
                (int) mStripLayoutHelperManager.getStripVisibilityStateSupplier().get());

        var browserControlsObserver =
                mStripLayoutHelperManager.getBrowserControlsObserverForTesting();
        assertNotNull("Browser controls observer should be registered.", browserControlsObserver);

        // Scroll top controls off-screen (topOffset < 0).
        browserControlsObserver.onControlsOffsetChanged(
                /* topOffset= */ -10,
                /* topControlsMinHeightOffset= */ 0,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ 0,
                /* bottomControlsMinHeightOffset= */ 0,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ false,
                /* isVisibilityForced= */ false);

        assertEquals(
                "Strip should be marked as HIDDEN_BY_SCROLL.",
                StripVisibilityState.HIDDEN_BY_SCROLL,
                mStripLayoutHelperManager.getStripVisibilityStateSupplier().get()
                        & StripVisibilityState.HIDDEN_BY_SCROLL);
        assertFalse(
                "Strip motion event should not be handled when controls are scrolled off.",
                motionEventHandled(SCREEN_WIDTH / 2, TAB_STRIP_HEIGHT_PX / 2f));

        // Scroll top controls back on-screen (topOffset == 0) without lifting touch.
        browserControlsObserver.onControlsOffsetChanged(
                /* topOffset= */ 0,
                /* topControlsMinHeightOffset= */ 0,
                /* topControlsMinHeightChanged= */ false,
                /* bottomOffset= */ 0,
                /* bottomControlsMinHeightOffset= */ 0,
                /* bottomControlsMinHeightChanged= */ false,
                /* requestNewFrame= */ false,
                /* isVisibilityForced= */ false);

        assertEquals(
                "Strip HIDDEN_BY_SCROLL should be cleared.",
                0,
                mStripLayoutHelperManager.getStripVisibilityStateSupplier().get()
                        & StripVisibilityState.HIDDEN_BY_SCROLL);
        assertEquals(
                "Strip should be fully VISIBLE.",
                StripVisibilityState.VISIBLE,
                (int) mStripLayoutHelperManager.getStripVisibilityStateSupplier().get());
        assertTrue(
                "Strip motion event should be handled when controls are scrolled back on.",
                motionEventHandled(SCREEN_WIDTH / 2, TAB_STRIP_HEIGHT_PX / 2f));
    }

    @Test
    public void testUpdateTrailingButtonsOnTabAddAndRemove() {
        MockTabModel tabModel = new MockTabModel(mProfile, /* delegate= */ null);
        when(mTabModelSelector.getModels()).thenReturn(List.of(tabModel));
        mStripLayoutHelperManager.destroy();
        initializeTest();
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(tabModel);

        StripLayoutTrailingButtonsCoordinator trailingButtonsCoordinator =
                mock(StripLayoutTrailingButtonsCoordinator.class);
        mStripLayoutHelperManager.setTrailingButtonsCoordinatorForTesting(
                trailingButtonsCoordinator);

        // Adding the first tab to an empty model should update the trailing buttons.
        Tab tab = tabModel.addTab(FIRST_TAB_ID);
        verify(trailingButtonsCoordinator).updateTrailingButtons();

        // Adding subsequent tabs should not trigger another trailing button update.
        clearInvocations(trailingButtonsCoordinator);
        tabModel.addTab(SECOND_TAB_ID);
        verify(trailingButtonsCoordinator, never()).updateTrailingButtons();

        // Closing a tab should update the trailing buttons.
        tabModel.removeTab(tab);
        verify(trailingButtonsCoordinator).updateTrailingButtons();
    }

    private void setUpSpiedManagerForTabModelTest(
            TabModel regularModel,
            TabModel otrModel,
            TabModel currentModel,
            @Nullable StripLayoutHelper incognitoHelper) {
        mStripLayoutHelperManager.destroy();

        when(mTabModelSelector.getModels())
                .thenReturn(
                        regularModel == otrModel
                                ? List.of(regularModel)
                                : List.of(regularModel, otrModel));
        when(mTabModelSelector.getModel(false)).thenReturn(regularModel);
        when(mTabModelSelector.getModel(true)).thenReturn(otrModel);
        when(mTabModelSelector.getCurrentModel()).thenReturn(currentModel);

        mStripLayoutHelperManager = spy(createStripLayoutHelperManager());
        doReturn(mNormalHelper).when(mStripLayoutHelperManager).getStripLayoutHelper(false);
        if (incognitoHelper != null) {
            doReturn(incognitoHelper).when(mStripLayoutHelperManager).getStripLayoutHelper(true);
        }
        mStripLayoutHelperManager.setTrailingButtonsCoordinatorForTesting(
                mTrailingButtonsCoordinator);
        ShadowLooper.idleMainLooper();
        mStripLayoutHelperManager.setTabStripTreeProviderForTesting(mTabStripTreeProvider);
        mStripLayoutHelperManager.setTabModelSelector(mTabModelSelector, mTabCreatorManager);
        mStripLayoutHelperManager.setIsTabStripHiddenByHeightTransition(false);
    }

    @Test
    public void testDidAddTab_ClosureCancelledForUndoClosure() {
        MockTabModel tabModel = new MockTabModel(mProfile, /* delegate= */ null);
        setUpSpiedManagerForTabModelTest(tabModel, tabModel, tabModel, /* incognitoHelper= */ null);

        when(mUndoTab.getId()).thenReturn(FIRST_TAB_ID);
        when(mUndoTab.isOffTheRecord()).thenReturn(false);
        tabModel.addTab(
                mUndoTab,
                TabModel.INVALID_TAB_INDEX,
                TabLaunchType.FROM_UNDO_CLOSURE,
                TabCreationState.LIVE_IN_FOREGROUND);
        verify(mNormalHelper)
                .tabCreated(
                        anyLong(),
                        eq(FIRST_TAB_ID),
                        /* selected= */ eq(false),
                        /* closureCancelled= */ eq(true),
                        /* onStartup= */ eq(false));

        when(mNewTab.getId()).thenReturn(SECOND_TAB_ID);
        when(mNewTab.isOffTheRecord()).thenReturn(false);
        tabModel.addTab(
                mNewTab,
                TabModel.INVALID_TAB_INDEX,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_FOREGROUND);
        verify(mNormalHelper)
                .tabCreated(
                        anyLong(),
                        eq(SECOND_TAB_ID),
                        /* selected= */ eq(false),
                        /* closureCancelled= */ eq(false),
                        /* onStartup= */ eq(false));
    }

    @Test
    public void testDidAddTab_NonIncognitoOtrTab_RoutesToOtrHelperAndModel() {
        MockTabModel regularTabModel = new MockTabModel(mProfile, /* delegate= */ null);
        MockTabModel otrTabModel = new MockTabModel(mProfile, /* delegate= */ null);
        StripLayoutHelper incognitoHelper = mock(StripLayoutHelper.class);
        setUpSpiedManagerForTabModelTest(
                regularTabModel, otrTabModel, otrTabModel, incognitoHelper);
        clearInvocations(mTrailingButtonsCoordinator);

        when(mNewTab.getId()).thenReturn(FIRST_TAB_ID);
        when(mNewTab.isOffTheRecord()).thenReturn(true);
        otrTabModel.addTab(
                mNewTab,
                TabModel.INVALID_TAB_INDEX,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_FOREGROUND);

        verify(incognitoHelper)
                .tabCreated(
                        anyLong(),
                        eq(FIRST_TAB_ID),
                        /* selected= */ eq(false),
                        /* closureCancelled= */ eq(false),
                        /* onStartup= */ eq(false));
        verify(mNormalHelper, never())
                .tabCreated(anyLong(), anyInt(), anyBoolean(), anyBoolean(), anyBoolean());
        verify(mTrailingButtonsCoordinator).updateTrailingButtons();
    }

    private MockTabModel setUpTabModelForSelectionTest(boolean tabStateInitialized) {
        MockTabModel tabModel = new MockTabModel(mProfile, /* delegate= */ null);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(tabStateInitialized);
        setUpSpiedManagerForTabModelTest(tabModel, tabModel, tabModel, /* incognitoHelper= */ null);

        when(mUndoTab.getId()).thenReturn(FIRST_TAB_ID);
        when(mUndoTab.isOffTheRecord()).thenReturn(false);
        when(mNewTab.getId()).thenReturn(SECOND_TAB_ID);
        when(mNewTab.isOffTheRecord()).thenReturn(false);
        tabModel.addTab(
                mUndoTab,
                TabModel.INVALID_TAB_INDEX,
                TabLaunchType.FROM_UNDO_CLOSURE,
                TabCreationState.LIVE_IN_FOREGROUND);
        tabModel.addTab(
                mNewTab,
                TabModel.INVALID_TAB_INDEX,
                TabLaunchType.FROM_UNDO_CLOSURE,
                TabCreationState.LIVE_IN_BACKGROUND);
        clearInvocations(mTrailingButtonsCoordinator);
        return tabModel;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testDidSelectTab_UpdatesTrailingButtonsWhenSelectedFromNoTab() {
        MockTabModel tabModel = setUpTabModelForSelectionTest(/* tabStateInitialized= */ false);

        // Before tab state initialization, selecting from no tab should not update trailing
        // buttons (onTabStateInitialized handles startup).
        tabModel.setIndex(0, TabSelectionType.FROM_UNDO);
        verify(mTrailingButtonsCoordinator, never()).updateTrailingButtons();

        // After tab state initialization, transitioning from no tab to a tab updates trailing
        // buttons so buttons depending on getCurrentTab() (e.g. Glic) are restored.
        tabModel.setIndex(TabModel.INVALID_TAB_INDEX, TabSelectionType.FROM_CLOSE);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        tabModel.setIndex(0, TabSelectionType.FROM_UNDO);
        verify(mTrailingButtonsCoordinator).updateTrailingButtons();

        // Switching between two valid tabs does not trigger an extra update.
        clearInvocations(mTrailingButtonsCoordinator);
        tabModel.setIndex(1, TabSelectionType.FROM_USER);
        verify(mTrailingButtonsCoordinator, never()).updateTrailingButtons();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testDidSelectTab_DoesNotUpdateTrailingButtonsWhenReworkDisabled() {
        MockTabModel tabModel = setUpTabModelForSelectionTest(/* tabStateInitialized= */ true);

        tabModel.setIndex(0, TabSelectionType.FROM_UNDO);
        verify(mTrailingButtonsCoordinator, never()).updateTrailingButtons();
    }

    @Test
    public void testHandleMenuOrKeyboardAction() {
        verify(mMenuOrKeyboardActionController)
                .registerMenuOrKeyboardActionHandler(mStripLayoutHelperManager);

        StripLayoutHelper activeStripLayoutHelper = mock(StripLayoutHelper.class);
        StripLayoutTrailingButtonsCoordinator trailingButtonsCoordinator =
                mock(StripLayoutTrailingButtonsCoordinator.class);
        mStripLayoutHelperManager.setTrailingButtonsCoordinatorForTesting(
                trailingButtonsCoordinator);
        StripLayoutHelperManager spyManager = Mockito.spy(mStripLayoutHelperManager);
        doReturn(activeStripLayoutHelper).when(spyManager).getActiveStripLayoutHelper();

        // 1. Open context menu handled by active StripLayoutHelper.
        when(activeStripLayoutHelper.openKeyboardFocusedContextMenu()).thenReturn(true);
        assertTrue(
                spyManager.handleMenuOrKeyboardAction(
                        R.id.open_tab_strip_context_menu, /* fromMenu= */ false));
        verify(activeStripLayoutHelper).openKeyboardFocusedContextMenu();
        verify(trailingButtonsCoordinator, never()).openKeyboardFocusedContextMenu(any());

        // 2. Open context menu falls back to trailing buttons coordinator.
        when(activeStripLayoutHelper.openKeyboardFocusedContextMenu()).thenReturn(false);
        when(trailingButtonsCoordinator.openKeyboardFocusedContextMenu(mActivity)).thenReturn(true);
        assertTrue(
                spyManager.handleMenuOrKeyboardAction(
                        R.id.open_tab_strip_context_menu, /* fromMenu= */ false));
        verify(trailingButtonsCoordinator).openKeyboardFocusedContextMenu(mActivity);

        // 3. Reorder item left.
        when(activeStripLayoutHelper.moveSelectedStripView(/* toLeft= */ true)).thenReturn(true);
        assertTrue(
                spyManager.handleMenuOrKeyboardAction(
                        R.id.reorder_tab_strip_item_left, /* fromMenu= */ false));
        verify(activeStripLayoutHelper).moveSelectedStripView(/* toLeft= */ true);

        // 4. Reorder item right.
        when(activeStripLayoutHelper.moveSelectedStripView(/* toLeft= */ false)).thenReturn(true);
        assertTrue(
                spyManager.handleMenuOrKeyboardAction(
                        R.id.reorder_tab_strip_item_right, /* fromMenu= */ false));
        verify(activeStripLayoutHelper).moveSelectedStripView(/* toLeft= */ false);

        // 5. Toggle multiselect.
        when(activeStripLayoutHelper.multiselectKeyboardFocusedItem()).thenReturn(true);
        assertTrue(
                spyManager.handleMenuOrKeyboardAction(
                        R.id.toggle_tab_strip_multiselect, /* fromMenu= */ false));
        verify(activeStripLayoutHelper).multiselectKeyboardFocusedItem();

        // 6. Unhandled action returns false.
        assertFalse(
                spyManager.handleMenuOrKeyboardAction(R.id.focus_toolbar, /* fromMenu= */ false));

        // 7. Destroy unregisters handler.
        mStripLayoutHelperManager.destroy();
        verify(mMenuOrKeyboardActionController)
                .unregisterMenuOrKeyboardActionHandler(mStripLayoutHelperManager);
        mStripLayoutHelperManager = null;
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_NEW_TAB_BUTTON_TABSTRIP_WEB_UI,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void testNtbWebUiCoordinator_Lifecycle() {
        mStripLayoutHelperManager.destroy();
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);

        ActivityProfileProvider profileProviderSupplier =
                new ActivityProfileProvider(mLifecycleDispatcher, /* profileToken= */ null);
        WebUiPreloadManager.maybePreload(
                mLifecycleDispatcher,
                mWindowAndroid,
                profileProviderSupplier,
                SupportedProfileType.REGULAR,
                /* isTablet= */ true,
                123L);
        verify(mNtbWebUiCoordinatorJniMock, never()).init(any(), any(), anyLong());

        ProfileManager.setLastUsedProfileForTesting(mProfile);
        verify(mNtbWebUiCoordinatorJniMock).init(any(), eq(mProfile), eq(123L));
        verify(mNtbWebUiCoordinatorJniMock, never()).setTabModel(any(), anyInt());
        // The prewarmed WebUI starts loading only once the WebContents is attached to the window.
        InOrder loadOrder = Mockito.inOrder(mNtbWebUiCoordinatorJniMock, mWebContents);
        loadOrder.verify(mNtbWebUiCoordinatorJniMock).init(any(), eq(mProfile), eq(123L));
        loadOrder.verify(mWebContents).setDelegates(any(), any(), any(), any(), any());
        loadOrder.verify(mNtbWebUiCoordinatorJniMock).startLoad(mNtbWebUiNativePtr);
        assertEquals(0, mControlContainer.getChildCount());

        initializeTest();

        NtbWebUiCoordinator coordinator =
                mStripLayoutHelperManager.getNtbWebUiCoordinatorForTesting();
        verify(mNtbWebUiCoordinatorJniMock).init(eq(coordinator), eq(mProfile), eq(123L));
        verify(mNtbWebUiCoordinatorJniMock).setTabModel(mNtbWebUiNativePtr, 1);
        assertEquals(mNtbWebUiNativePtr, mStripLayoutHelperManager.getNtbWebUiNativePtr());
        assertEquals(1, mControlContainer.getChildCount());
        assertTrue(AccessibilityState.getListeners().contains(coordinator));

        // The input view suppresses accessibility and autofill virtual structures so framework
        // scans do not touch `WebContents` or initialize `WebContentsAccessibilityImpl`.
        clearInvocations(mWebContents);
        View inputView = mControlContainer.getChildAt(0);
        assertEquals(
                View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS,
                inputView.getImportantForAccessibility());
        assertEquals(
                View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS,
                inputView.getImportantForAutofill());
        assertNull(inputView.getAccessibilityNodeProvider());
        inputView.onProvideVirtualStructure(mock(ViewStructure.class));
        inputView.onProvideAutofillVirtualStructure(mock(ViewStructure.class), 0);
        verifyNoInteractions(mWebContents);

        mStripLayoutHelperManager.destroy();
        assertNull(mStripLayoutHelperManager.getNtbWebUiNativePtr());
        assertEquals(0, mControlContainer.getChildCount());
        assertFalse(AccessibilityState.getListeners().contains(coordinator));
    }

    @Test
    public void testSetProfileOnSceneLayer_NativeNewTabButton() {
        // initializeTest() in beforeTest() already set the TabModelSelector with the WebUI new tab
        // button disabled.
        assertNull(mStripLayoutHelperManager.getNtbWebUiNativePtr());
        verify(mTabStripTreeProvider).setProfile(mProfile);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_NEW_TAB_BUTTON_TABSTRIP_WEB_UI,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void testSetProfileOnSceneLayer_NotCalledWithNtbWebUi() {
        mStripLayoutHelperManager.destroy();
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        clearInvocations(mTabStripTreeProvider);
        initializeTest();

        assertEquals(mNtbWebUiNativePtr, mStripLayoutHelperManager.getNtbWebUiNativePtr());
        verify(mTabStripTreeProvider, never()).setProfile(any());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_NEW_TAB_BUTTON_TABSTRIP_WEB_UI,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void testNtbWebUiCoordinator_UpdateBounds() {
        mStripLayoutHelperManager.destroy();
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        initializeTest();

        assertEquals(1, mControlContainer.getChildCount());
        View inputView = mControlContainer.getChildAt(0);
        assertEquals(View.GONE, inputView.getVisibility());

        mStripLayoutHelperManager.onSizeChanged(
                SCREEN_WIDTH, SCREEN_HEIGHT, VISIBLE_VIEWPORT_Y, ORIENTATION);
        mStripLayoutHelperManager.getUpdatedSceneOverlayTree(
                new RectF(), new RectF(), mResourceManager);

        // Compare the native compositor new tab button's touch target bounds (converted from dp to
        // px) against the WebUI inputView's location and dimensions, as well as the origin and size
        // forwarded to EventForwarder and the native WebUI host.
        RectF touchTarget = mStripLayoutHelperManager.getNewTabButton().getTouchTargetBounds();
        var metrics = inputView.getResources().getDisplayMetrics();
        int expectedXPx = ViewUtils.dpToPx(metrics, touchTarget.left);
        int expectedYPx = ViewUtils.dpToPx(metrics, touchTarget.top);
        int expectedWidthPx = ViewUtils.dpToPx(metrics, touchTarget.width());
        int expectedHeightPx = ViewUtils.dpToPx(metrics, touchTarget.height());
        int stripHeightPx = ViewUtils.dpToPx(metrics, mStripLayoutHelperManager.getHeight());
        int expectedInputHeightPx = Math.min(expectedHeightPx, stripHeightPx - expectedYPx);

        assertEquals(View.VISIBLE, inputView.getVisibility());
        assertEquals(expectedXPx, inputView.getTranslationX(), 0f);
        assertEquals(expectedYPx, inputView.getTranslationY(), 0f);
        assertEquals(expectedWidthPx, inputView.getLayoutParams().width);
        assertEquals(expectedInputHeightPx, inputView.getLayoutParams().height);
        verify(mEventForwarder).setContainerViewOriginInCompositorSurface(expectedXPx, expectedYPx);
        verify(mNtbWebUiCoordinatorJniMock)
                .resize(mNtbWebUiNativePtr, expectedWidthPx, expectedHeightPx);

        // Updating the scene tree again without changing button dimensions should not re-trigger
        // native resize.
        mStripLayoutHelperManager.getUpdatedSceneOverlayTree(
                new RectF(), new RectF(), mResourceManager);
        verify(mNtbWebUiCoordinatorJniMock, times(1))
                .resize(eq(mNtbWebUiNativePtr), anyInt(), anyInt());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_NEW_TAB_BUTTON_TABSTRIP_WEB_UI,
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW
    })
    public void testNtbWebUiCoordinator_RecordsInteractionToNewTab() {
        mStripLayoutHelperManager.destroy();
        clearInvocations(mTabModelSelector);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        initializeTest();

        ArgumentCaptor<TabModelObserver> observerCaptor =
                ArgumentCaptor.forClass(TabModelObserver.class);
        verify(mTabModelSelector).addObserverToAllModels(observerCaptor.capture());
        TabModelObserver observer = observerCaptor.getValue();

        NtbWebUiCoordinator coordinator =
                mStripLayoutHelperManager.getNtbWebUiCoordinatorForTesting();
        assertNotNull(coordinator);
        coordinator.onInputInteraction(TimeUtils.uptimeMillis());

        // Non-UI tab creations do not consume the interaction timestamp or record the metric.
        try (HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.TabStrip.NewTabButton.InteractionToNewTab")
                        .build()) {
            observer.didAddTab(
                    mSelectedTab,
                    TabLaunchType.FROM_LINK,
                    TabCreationState.LIVE_IN_FOREGROUND,
                    /* markedForSelection= */ true);
        }

        // FROM_CHROME_UI consumes the interaction timestamp and records the metric once.
        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabStrip.NewTabButton.InteractionToNewTab")) {
            observer.didAddTab(
                    mSelectedTab,
                    TabLaunchType.FROM_CHROME_UI,
                    TabCreationState.LIVE_IN_FOREGROUND,
                    /* markedForSelection= */ true);
        }

        // Subsequent FROM_CHROME_UI tab creations without a new interaction do not record again.
        try (HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.TabStrip.NewTabButton.InteractionToNewTab")
                        .build()) {
            observer.didAddTab(
                    mSelectedTab,
                    TabLaunchType.FROM_CHROME_UI,
                    TabCreationState.LIVE_IN_FOREGROUND,
                    /* markedForSelection= */ true);
        }
    }

    @Test
    public void testNativeNewTabButton_RecordsInteractionToNewTab() {
        mStripLayoutHelperManager.destroy();
        clearInvocations(mTabModelSelector);
        TabCreator tabCreator = mock(TabCreator.class);
        when(mTabCreatorManager.getTabCreator(false)).thenReturn(tabCreator);
        initializeTest();
        mStripLayoutHelperManager.onSizeChanged(
                SCREEN_WIDTH, SCREEN_HEIGHT, VISIBLE_VIEWPORT_Y, ORIENTATION);

        ArgumentCaptor<TabModelObserver> observerCaptor =
                ArgumentCaptor.forClass(TabModelObserver.class);
        verify(mTabModelSelector).addObserverToAllModels(observerCaptor.capture());
        TabModelObserver observer = observerCaptor.getValue();

        RectF ntbBounds = mStripLayoutHelperManager.getNewTabButton().getTouchTargetBounds();
        float density = mActivity.getResources().getDisplayMetrics().density;
        float xPx = ntbBounds.centerX() * density;
        float yPx = ntbBounds.centerY() * density;

        // Simulate input queueing delay between the MotionEvent timestamp and dispatch on the UI
        // thread to verify the histogram measures from MotionEvent.getEventTime().
        ShadowSystemClock.advanceBy(Duration.ofMillis(100));
        long eventTimeMs = TimeUtils.uptimeMillis();
        ShadowSystemClock.advanceBy(Duration.ofMillis(42));
        MotionEvent downEvent =
                MotionEvent.obtain(
                        eventTimeMs - 10L, eventTimeMs - 10L, MotionEvent.ACTION_DOWN, xPx, yPx, 0);
        MotionEvent upEvent =
                MotionEvent.obtain(
                        eventTimeMs - 10L, eventTimeMs, MotionEvent.ACTION_UP, xPx, yPx, 0);
        mStripLayoutHelperManager.getEventFilter().onTouchEvent(downEvent);
        mStripLayoutHelperManager.getEventFilter().onTouchEvent(upEvent);

        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabStrip.NewTabButton.InteractionToNewTab", 42)) {
            observer.didAddTab(
                    mSelectedTab,
                    TabLaunchType.FROM_CHROME_UI,
                    TabCreationState.LIVE_IN_FOREGROUND,
                    /* markedForSelection= */ true);
        }

        // Press followed by onUpOrCancel also uses the provided event timestamp.
        long upEventTimeMs = TimeUtils.uptimeMillis();
        ShadowSystemClock.advanceBy(Duration.ofMillis(15));
        StripLayoutHelper activeHelper = mStripLayoutHelperManager.getActiveStripLayoutHelper();
        activeHelper.onDown(ntbBounds.centerX(), ntbBounds.centerY(), 0);
        activeHelper.onUpOrCancel(upEventTimeMs);
        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabStrip.NewTabButton.InteractionToNewTab", 15)) {
            observer.didAddTab(
                    mSelectedTab,
                    TabLaunchType.FROM_CHROME_UI,
                    TabCreationState.LIVE_IN_FOREGROUND,
                    /* markedForSelection= */ true);
        }

        // Activations without a valid event timestamp do not record the metric.
        mStripLayoutHelperManager.simulateClick(ntbBounds.centerX(), ntbBounds.centerY(), 0, 0);
        try (HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.TabStrip.NewTabButton.InteractionToNewTab")
                        .build()) {
            observer.didAddTab(
                    mSelectedTab,
                    TabLaunchType.FROM_CHROME_UI,
                    TabCreationState.LIVE_IN_FOREGROUND,
                    /* markedForSelection= */ true);
        }
    }

    @Test
    public void testOnTitleAndFaviconUpdated_DispatchesSplitCacheUpdates() {
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.isIncognito()).thenReturn(false);
        when(mLayerTitleCache.getUpdatedTitleOnly(eq(tab), any())).thenReturn("Updated Title");

        TabModelSelectorTabObserver observer =
                mStripLayoutHelperManager.getTabModelSelectorTabObserverForTesting();
        observer.onTitleUpdated(tab);
        verify(mLayerTitleCache).getUpdatedTitleOnly(eq(tab), any());
        verify(mLayerTitleCache, never()).getUpdatedTitle(any(), any());
        verify(mLayerTitleCache, never()).updateFavicon(any(), any());

        observer.onFaviconUpdated(tab, null, null);
        verify(mLayerTitleCache).updateFavicon(eq(tab), any());
        verify(mLayerTitleCache, never()).getUpdatedTitle(any(), any());
    }
}
