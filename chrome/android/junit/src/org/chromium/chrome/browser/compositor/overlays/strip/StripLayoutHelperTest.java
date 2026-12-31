// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.instanceOf;
import static org.hamcrest.Matchers.not;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyList;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.MAX_TAB_WIDTH_DP;
import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.PINNED_TAB_WIDTH_DP;
import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.TAB_GROUP_BOTTOM_INDICATOR_WIDTH_OFFSET;
import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.TAB_OVERLAP_WIDTH_DP;
import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.UNSET_TAB_GROUP_TITLE;
import static org.chromium.components.data_sharing.SharedGroupTestHelper.GROUP_MEMBER1;
import static org.chromium.components.data_sharing.SharedGroupTestHelper.GROUP_MEMBER2;

import android.animation.Animator;
import android.app.Activity;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.PointF;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.Build;
import android.util.DisplayMetrics;
import android.view.ContextThemeWrapper;
import android.view.HapticFeedbackConstants;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.TextView;

import androidx.annotation.Nullable;
import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;

import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.MathUtils;
import org.chromium.base.Token;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.collaboration.messaging.MessagingBackendServiceFactory;
import org.chromium.chrome.browser.compositor.LayerTitleCache;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerHost;
import org.chromium.chrome.browser.compositor.layouts.LayoutRenderHost;
import org.chromium.chrome.browser.compositor.layouts.LayoutUpdateHost;
import org.chromium.chrome.browser.compositor.layouts.components.CompositorButton;
import org.chromium.chrome.browser.compositor.layouts.components.CompositorButton.ButtonType;
import org.chromium.chrome.browser.compositor.layouts.components.CompositorButton.TooltipHandler;
import org.chromium.chrome.browser.compositor.layouts.components.TintedCompositorButton;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutHelper.LeadingButtonDelegate;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutView.ClosingState;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutView.StripLayoutViewOnClickHandler;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutView.StripLayoutViewOnKeyboardFocusHandler;
import org.chromium.chrome.browser.compositor.overlays.strip.TabStripIphController.IphType;
import org.chromium.chrome.browser.compositor.overlays.strip.reorder.ReorderDelegate;
import org.chromium.chrome.browser.compositor.overlays.strip.reorder.ReorderDelegate.ReorderType;
import org.chromium.chrome.browser.compositor.overlays.strip.reorder.TabStripDragHandler;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.dragdrop.ChromeDropDataAndroid;
import org.chromium.chrome.browser.dragdrop.ChromeTabDropDataAndroid;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.layouts.SceneOverlay;
import org.chromium.chrome.browser.layouts.animation.CompositorAnimationHandler;
import org.chromium.chrome.browser.layouts.components.VirtualView;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowTestUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridge;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridgeJni;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.SplitViewPosition;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.ActionConfirmationManager;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.SplitTabData;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver.DidRemoveTabGroupReason;
import org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelActionListener;
import org.chromium.chrome.browser.tabmodel.TabModelActionListener.DialogType;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.chrome.browser.tabmodel.TabUngrouper;
import org.chromium.chrome.browser.tasks.tab_management.HoverCardView;
import org.chromium.chrome.browser.tasks.tab_management.TabDragHandlerBase;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupHoverCardView;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupListBottomSheetCoordinatorFactory;
import org.chromium.chrome.browser.tasks.tab_management.TabHoverCardView;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.widget.ActionConfirmationResult;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.ServiceStatus;
import org.chromium.components.collaboration.messaging.MessageAttribution;
import org.chromium.components.collaboration.messaging.MessagingBackendService;
import org.chromium.components.collaboration.messaging.PersistentMessage;
import org.chromium.components.collaboration.messaging.PersistentNotificationType;
import org.chromium.components.collaboration.messaging.TabGroupMessageMetadata;
import org.chromium.components.collaboration.messaging.TabMessageMetadata;
import org.chromium.components.data_sharing.DataSharingService;
import org.chromium.components.data_sharing.DataSharingUIDelegate;
import org.chromium.components.data_sharing.SharedGroupTestHelper;
import org.chromium.components.data_sharing.configs.DataSharingAvatarBitmapConfig;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabLayout;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.components.tabs.TabAlert;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.dragdrop.DragDropGlobalState;
import org.chromium.ui.util.MotionEventUtils;
import org.chromium.ui.widget.RectProvider;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.stream.IntStream;

/** Tests for {@link StripLayoutHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(qualifiers = "sw600dp")
@DisableFeatures({
    ChromeFeatureList.DATA_SHARING,
    ChromeFeatureList.GLIC,
    ChromeFeatureList.TASK_MANAGER_CLANK,
    TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS,
    ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU
})
public class StripLayoutHelperTest {
    private static final TabGroupId TAB_GROUP_ID_1 = TabGroupId.generateNew();
    private static final TabGroupId TAB_GROUP_ID_2 = TabGroupId.generateNew();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private SceneOverlay mSceneOverlay;
    @Mock private LayoutManagerHost mManagerHost;
    @Mock private LayoutUpdateHost mUpdateHost;
    @Mock private LayoutRenderHost mRenderHost;
    @Mock private TabUngrouper mTabUngrouper;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabContentManager mTabContentManager;
    @Mock private Profile mProfile;
    @Mock private StripLayoutViewOnClickHandler mClickHandler;
    @Mock private TooltipHandler mTooltipHandler;
    @Mock private StripLayoutViewOnKeyboardFocusHandler mKeyboardFocusHandler;
    @Mock private TabStripDragHandler mTabStripDragHandler;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private LayerTitleCache mLayerTitleCache;
    @Mock private ActionConfirmationManager mActionConfirmationManager;
    @Mock private TabGroupContextMenuCoordinator mTabGroupContextMenuCoordinator;
    @Mock private DataSharingTabManager mDataSharingTabManager;
    @Mock private TabContextMenuCoordinator mTabContextMenuCoordinator;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private MultiInstanceManager mMultiInstanceManager;
    @Mock private MultiInstanceOrchestrator mMultiInstanceOrchestrator;
    @Mock private ShareDelegate mShareDelegate;
    @Mock private TabGroupListBottomSheetCoordinatorFactory mBottomSheetCoordinatorFactory;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private Tab mTab;
    @Mock private TabCreator mTabCreator;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private DataSharingService mDataSharingService;
    @Mock private CollaborationService mCollaborationService;
    @Mock private MessagingBackendService mMessagingBackendService;
    @Mock private ServiceStatus mServiceStatus;
    @Mock private DataSharingUIDelegate mDataSharingUiDelegate;
    @Mock private Bitmap mAvatarBitmap;
    @Mock TabStripIphController mController;
    @Mock private TabStripContextMenuCoordinator mTabStripContextMenuCoordinator;
    @Mock private TabUnderlineManager.Natives mTabUnderlineMock;
    @Mock private TabBookmarker mTabBookmarker;
    @Mock private ActivityResultTracker mActivityResultTracker;
    @Mock private SendTabToSelfAndroidBridge.Natives mSendTabToSelfAndroidBridgeNatives;
    @Mock private LeadingButtonDelegate mLeadingButtonDelegate;
    @Mock private Tracker mTracker;
    @Mock private ReorderDelegate mReorderDelegate;

    @Captor private ArgumentCaptor<DataSharingService.Observer> mSharingObserverCaptor;
    @Captor private ArgumentCaptor<TabModelActionListener> mTabModelActionListenerCaptor;
    @Captor private ArgumentCaptor<Callback<TabClosureParams>> mTabRemoverCallbackCaptor;
    @Captor private ArgumentCaptor<List<Tab>> mTabListCaptor;
    @Captor private ArgumentCaptor<List<Animator>> mAnimationListCaptor;
    @Captor private ArgumentCaptor<StripLayoutView> mStripLayoutViewCaptor;

    private Activity mActivity;
    private Context mContext;
    private View mInteractingTabView;
    private View mControlContainer;
    private TabHoverCardView mTabHoverCardView;
    private TabGroupHoverCardView mTabGroupHoverCardView;
    private SharedGroupTestHelper mSharedGroupTestHelper;

    // TODO(crbug.com/369736293): Verify usages and remove duplicate implementations of
    // `TestTabModel` for tab model.
    private final TestTabModel mModel = spy(new TestTabModel());
    private final TestTabRemover mTabRemover = spy(new TestTabRemover());
    private StripLayoutHelper mStripLayoutHelper;
    private UserActionTester mUserActionTester;
    private boolean mIncognito;
    private static final String[] TEST_TAB_TITLES = {"Tab 1", "Tab 2", "Tab 3", "", null};
    private static final String EXPECTED_TAB = "The view should be a tab.";
    private static final String EXPECTED_TITLE = "The view should be a title.";
    private static final String EXPECTED_NON_TITLE = "The view should not be a title.";
    private static final String IDENTIFIER = "Tab";
    private static final String IDENTIFIER_SELECTED = "Selected Tab";
    private static final String INCOGNITO_IDENTIFIER = "Incognito Tab";
    private static final String INCOGNITO_IDENTIFIER_SELECTED = "Selected Incognito Tab";
    private static final float STRIP_WIDTH = 800.f;
    private static final float STRIP_WIDTH_LANDSCAPE = 1200.f;
    private static final float STRIP_HEIGHT = 40.f;
    private static final float TAB_WIDTH_1 = 140.f;
    private static final float TAB_WIDTH_SMALL = 108.f;
    private static final float TAB_WIDTH_MEDIUM = 156.f;
    private static final long TIMESTAMP = 5000;
    private static final float NEW_TAB_BTN_X_RTL = 100.f;
    private static final float NEW_TAB_BTN_X = 700.f;
    private static final float NEW_TAB_BTN_Y = 1400.f;
    private static final float NEW_TAB_BTN_WIDTH = 100.f;
    private static final float NEW_TAB_BTN_HEIGHT = 100.f;
    private static final float PADDING_LEFT = 10.f;
    private static final float PADDING_RIGHT = 20.f;
    private static final float PADDING_TOP = 20.f;
    private static final float LONG_PRESS_X = 150.f;
    private static final float LONG_PRESS_Y = 0.f;
    private static final PointF DRAG_START_POINT = new PointF(70f, 20f);
    private static final float EPSILON = 0.001f;
    private static final String COLLABORATION_ID1 = "A";
    private static final String SYNC_ID1 = "B";
    private static final GURL URL = new GURL("http://example.com");

    /** Reset the environment before each test. */
    @Before
    public void beforeTest() {
        GlicEnabling.setEnabledForTesting(ChromeFeatureList.isEnabled(ChromeFeatureList.GLIC));
        when(mModel.isTabInTabGroup(any())).thenReturn(false);
        when(mModel.getTabUngrouper()).thenReturn(mTabUngrouper);
        when(mModel.getTabGroupTitle(any(TabGroupId.class))).thenReturn(UNSET_TAB_GROUP_TITLE);

        mModel.setTabRemover(mTabRemover);
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);

        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mInteractingTabView = new View(mActivity);
        mControlContainer = new View(mActivity);
        mActivity.setContentView(mControlContainer);
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        CompositorAnimationHandler.setTestingMode(true);
        when(mUpdateHost.getAnimationHandler())
                .thenReturn(new CompositorAnimationHandler(CallbackUtils.emptyRunnable()));
        when(mModel.getProfile()).thenReturn(mProfile);
        DataSharingServiceFactory.setForTesting(mDataSharingService);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        CollaborationServiceFactory.setForTesting(mCollaborationService);
        MessagingBackendServiceFactory.setForTesting(mMessagingBackendService);
        when(mCollaborationService.getServiceStatus()).thenReturn(mServiceStatus);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(false);
        when(mDataSharingService.getUiDelegate()).thenReturn(mDataSharingUiDelegate);
        mSharedGroupTestHelper = new SharedGroupTestHelper(mCollaborationService);

        TabUnderlineManagerJni.setInstanceForTesting(mTabUnderlineMock);
        SendTabToSelfAndroidBridgeJni.setInstanceForTesting(mSendTabToSelfAndroidBridgeNatives);
        TrackerFactory.setTrackerForTests(mTracker);
    }

    @After
    public void tearDown() {
        TrackerFactory.setTrackerForTests(null);
        CompositorAnimationHandler.setTestingMode(false);
        if (mStripLayoutHelper != null) {
            mStripLayoutHelper.setTabAtPositionForTesting(null);
            mStripLayoutHelper.setRunningAnimatorForTesting(null);
            mStripLayoutHelper.destroyTabContextMenuForTesting();
        }
        mTabStripDragHandler = null;
        if (mUserActionTester != null) {
            mUserActionTester.tearDown();
            mUserActionTester = null;
        }
        DeviceInfo.resetIsDesktopForTesting();
        DragDropGlobalState.clearForTesting();
    }

    /**
     * Test method for {@link StripLayoutHelper#getVirtualViews(List<VirtualView>)}.
     *
     * <p>Checks that it returns the correct order of tabs, including correct content.
     */
    @Test
    @Feature({"Accessibility"})
    public void testSimpleTabOrder() {
        initializeTest(/* tabIndex= */ 0);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        assertTabStripAndOrder(getExpectedAccessibilityDescriptions(0));
    }

    @Test
    public void testFadeWidths_Ltr() {
        doTestFadeWidths(/* rtl= */ false);
    }

    @Test
    public void testFadeWidths_Rtl() {
        doTestFadeWidths(/* rtl= */ true);
    }

    @Test
    public void testFadeWidths_Ltr_WithButtons() {
        // End fade: 32 (NTB) + 16 (glic) + 32 (MSB) + 2*8 (padding) + 32 (long gradient) = 128
        doTestFadeWidthsWithButtons(
                /* rtl= */ false,
                /* trailingButtonsTouchTargetSize= */ 48f,
                /* expectedEndOpaque= */ 96f);
    }

    @Test
    public void testFadeWidths_Rtl_WithButtons() {
        // End fade: 32 (NTB) + 10 (glic) + 20 (MSB) + 2*8 (padding) + 32 (long gradient) = 110
        doTestFadeWidthsWithButtons(
                /* rtl= */ true,
                /* trailingButtonsTouchTargetSize= */ 30f,
                /* expectedEndOpaque= */ 78f);
    }

    private void doTestFadeWidths(boolean rtl) {
        // Setup
        initializeTest(rtl, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 5);

        // Verify start fade.
        float expectedStartGradient = StripLayoutHelper.NO_BUTTON_FADE_GRADIENT_WIDTH_DP;
        float expectedStartOpaque = StripLayoutHelper.NO_BUTTON_FADE_OPAQUE_WIDTH_DP;
        assertFadeWidths(/* leftFade= */ !rtl, expectedStartGradient, expectedStartOpaque);

        // Verify end fade.
        float expectedEndGradient = StripLayoutHelper.BUTTON_FADE_GRADIENT_SHORT_WIDTH_DP;
        // End fade: 32 (NTB) + 2*8 (padding) + 24 (short gradient) = 72
        float expectedEndOpaque = 48;
        assertFadeWidths(/* leftFade= */ rtl, expectedEndGradient, expectedEndOpaque);
    }

    private void doTestFadeWidthsWithButtons(
            boolean rtl, float trailingButtonsTouchTargetSize, float expectedEndOpaque) {
        // Setup
        initializeTest(rtl, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 5);
        mStripLayoutHelper.updateEndMarginForStripButtons(trailingButtonsTouchTargetSize);

        // Verify end fade.
        float expectedEndGradient = StripLayoutHelper.BUTTON_FADE_GRADIENT_LONG_WIDTH_DP;
        assertFadeWidths(/* leftFade= */ rtl, expectedEndGradient, expectedEndOpaque);
    }

    /**
     * Asserts the gradient, opaque and total widths of either the left or the right fade. The
     * expected total width is the sum of the expected gradient and opaque widths.
     */
    private void assertFadeWidths(boolean leftFade, float expectedGradient, float expectedOpaque) {
        String side = leftFade ? "Left" : "Right";
        assertEquals(
                side + " fade gradient width is incorrect.",
                expectedGradient,
                leftFade
                        ? mStripLayoutHelper.getLeftFadeGradientWidth()
                        : mStripLayoutHelper.getRightFadeGradientWidth(),
                EPSILON);
        assertEquals(
                side + " fade opaque width is incorrect.",
                expectedOpaque,
                leftFade
                        ? mStripLayoutHelper.getLeftFadeOpaqueWidth()
                        : mStripLayoutHelper.getRightFadeOpaqueWidth(),
                EPSILON);
        assertEquals(
                side + " fade width is incorrect.",
                expectedGradient + expectedOpaque,
                leftFade
                        ? mStripLayoutHelper.getLeftFadeWidthForTesting()
                        : mStripLayoutHelper.getRightFadeWidthForTesting(),
                EPSILON);
    }

    /**
     * Test method for {@link StripLayoutHelper#getVirtualViews(List<VirtualView>)}.
     *
     * <p>Checks that it returns the correct order of tabs, even when a tab except the first one is
     * selected.
     */
    @Test
    @Feature({"Accessibility"})
    public void testTabOrderWithIndex() {
        initializeTest(/* tabIndex= */ 1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        // Tabs should be in left to right order regardless of index
        assertTabStripAndOrder(getExpectedAccessibilityDescriptions(1));
    }

    /**
     * Test method for {@link StripLayoutHelper#getVirtualViews(List<VirtualView>)}.
     *
     * <p>Checks that it returns the correct order of tabs, even in RTL mode.
     */
    @Test
    @Feature({"Accessibility"})
    public void testTabOrderRtl() {
        initializeTest(
                /* rtl= */ true, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 5);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        // Tabs should be in linear order even in RTL.
        // Android will take care of reversing it.
        assertTabStripAndOrder(getExpectedAccessibilityDescriptions(0));
    }

    /**
     * Test method for {@link StripLayoutHelper#getVirtualViews(List<VirtualView>)}.
     *
     * <p>Checks that it returns the correct order of tabs, even in incognito mode.
     */
    @Test
    @Feature({"Accessibility"})
    public void testIncognitoAccessibilityDescriptions() {
        initializeTest(
                /* rtl= */ false, /* incognito= */ true, /* tabIndex= */ 0, /* numTabs= */ 5);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        assertTabStripAndOrder(getExpectedAccessibilityDescriptions(0));
    }

    @Test
    @Feature({"Accessibility"})
    public void testAccessibilityDescriptions_GroupIndicator_OneTab() {
        // Setup and group first tab.
        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 1, TAB_GROUP_ID_1);

        // Verify.
        String expectedDescription = "1 tab tab group - Tab 1 - Expanded";
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(
                "First should be a group title.",
                views[0],
                instanceOf(StripLayoutGroupTitle.class));
        assertEquals(
                "A11y description for group title was wrong.",
                expectedDescription,
                views[0].getAccessibilityDescription());
    }

    @Test
    @Feature({"Accessibility"})
    public void testAccessibilityDescriptions_GroupIndicator_MultipleTabs() {
        // Setup and group first three tabs.
        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 3, TAB_GROUP_ID_1);

        // Verify.
        String expectedDescription = "3 tabs tab group - Tab 1 and 2 other tabs - Expanded";
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(
                "First should be a group title.",
                views[0],
                instanceOf(StripLayoutGroupTitle.class));
        assertEquals(
                "A11y description for group title was wrong.",
                expectedDescription,
                views[0].getAccessibilityDescription());
    }

    @Test
    @Feature({"Accessibility"})
    public void testAccessibilityDescriptions_GroupIndicator_MultipleTabs_NamedGroup() {
        // Setup and group first three tabs. Name the group.
        when(mModel.getTabGroupTitle(TAB_GROUP_ID_1)).thenReturn("Group name");
        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 3, TAB_GROUP_ID_1);

        // Verify.
        String expectedDescription = "Group name tab group - Tab 1 and 2 other tabs - Expanded";
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(
                "First should be a group title.",
                views[0],
                instanceOf(StripLayoutGroupTitle.class));
        assertEquals(
                "A11y description for group title was wrong.",
                expectedDescription,
                views[0].getAccessibilityDescription());
    }

    @Test
    @Feature({"Accessibility"})
    public void testAccessibilityDescriptions_GroupIndicator_SharedGroup_OneTab() {
        // Setup and group first tab.
        initializeTest(/* tabIndex= */ 0);

        // Create collaboration group.
        StripLayoutGroupTitle groupTitle =
                createCollaborationGroup(
                        /* multipleCollaborators= */ true,
                        /* duringStripBuild= */ false,
                        /* start= */ 0,
                        /* end= */ 1,
                        TAB_GROUP_ID_1);

        // Verify.
        String expectedDescription = "Shared 1 tab tab group - Tab 1 - Expanded";
        assertEquals(
                "A11y description for group title was wrong.",
                expectedDescription,
                groupTitle.getAccessibilityDescription());
    }

    @Test
    @Feature({"Accessibility"})
    public void testAccessibilityDescriptions_GroupIndicator_SharedGroup_MultipleTabs() {
        // Setup and group first three tabs.
        initializeTest(/* tabIndex= */ 0);

        // Create collaboration group.
        StripLayoutGroupTitle groupTitle =
                createCollaborationGroup(
                        /* multipleCollaborators= */ true,
                        /* duringStripBuild= */ false,
                        /* start= */ 0,
                        /* end= */ 3,
                        TAB_GROUP_ID_1);

        // Verify.
        String expectedDescription = "Shared 3 tabs tab group - Tab 1 and 2 other tabs - Expanded";
        assertEquals(
                "A11y description for group title was wrong.",
                expectedDescription,
                groupTitle.getAccessibilityDescription());
    }

    @Test
    @Feature({"Accessibility"})
    public void testAccessibilityDescriptions_GroupIndicator_SharedGroup_MultipleTabs_NamedGroup() {
        // Setup and group first three tabs. Name the group.
        when(mModel.getTabGroupTitle(TAB_GROUP_ID_1)).thenReturn("Group name");
        initializeTest(/* tabIndex= */ 0);

        // Create collaboration group.
        StripLayoutGroupTitle groupTitle =
                createCollaborationGroup(
                        /* multipleCollaborators= */ true,
                        /* duringStripBuild= */ false,
                        /* start= */ 0,
                        /* end= */ 3,
                        TAB_GROUP_ID_1);

        // Verify.
        String expectedDescription =
                "Shared Group name tab group - Tab 1 and 2 other tabs - Expanded";
        assertEquals(
                "A11y description for group title was wrong.",
                expectedDescription,
                groupTitle.getAccessibilityDescription());
    }

    @Test
    @Feature({"Accessibility"})
    public void testAccessibilityDescriptions_GroupIndicator_SharedGroup_Notification() {
        // Setup and group first three tabs. Name the group.
        when(mModel.getTabGroupTitle(TAB_GROUP_ID_1)).thenReturn("Group name");
        initializeTest(/* tabIndex= */ 0);

        // Create collaboration group and show notification bubble on group title.
        StripLayoutGroupTitle groupTitle =
                createCollaborationGroup(
                        /* multipleCollaborators= */ true,
                        /* duringStripBuild= */ false,
                        /* start= */ 0,
                        /* end= */ 3,
                        TAB_GROUP_ID_1);
        int tabId = mModel.getTabAt(0).getId();
        mStripLayoutHelper.collapseTabGroupForTesting(groupTitle, /* isCollapsed= */ true);
        Set<Integer> tabIds = new HashSet<>(Collections.singleton(tabId));
        mStripLayoutHelper.updateTabStripNotificationBubble(tabIds, /* hasUpdate= */ true);

        // Verify.
        String expectedDescription =
                "Shared Group name tab group with new activity - Tab 1 and 2 other tabs -"
                        + " Collapsed";
        assertEquals(
                "A11y description for group title was wrong.",
                expectedDescription,
                groupTitle.getAccessibilityDescription());
    }

    @Test
    @Feature({"Accessibility"})
    public void testAccessibilityDescriptions_TabWithUpdate_SharedGroup_Notification() {
        // Setup and group first three tabs. Name the group.
        when(mModel.getTabGroupTitle(TAB_GROUP_ID_1)).thenReturn("Group name");
        initializeTest(/* tabIndex= */ 0);

        // Create collaboration group and show notification bubble on group title.
        createCollaborationGroup(
                /* multipleCollaborators= */ true,
                /* duringStripBuild= */ false,
                /* start= */ 0,
                /* end= */ 3,
                TAB_GROUP_ID_1);
        int tabId = mModel.getTabAt(0).getId();
        Set<Integer> tabIds = new HashSet<>(Collections.singleton(tabId));
        mStripLayoutHelper.updateTabStripNotificationBubble(tabIds, /* hasUpdate= */ true);

        // Verify.
        String expectedDescription = "Tab 1, New or Updated Tab";
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertEquals(
                "A11y description for updated tab was wrong.",
                expectedDescription,
                views[1].getAccessibilityDescription());
    }

    @Test
    public void testResizeStripOnTabClose_DoNotAnimateIfNotMoving() {
        final int numTabs = 10;
        initializeTest(/* tabIndex= */ 0, numTabs);
        // Trigger a size change so the strip layout tab heights and widths get set.
        resizeStrip(STRIP_WIDTH);
        // Set the initial scroll offset to trigger an update to draw X positions.
        mStripLayoutHelper.setScrollOffsetForTesting(0);

        final StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        // Somewhat arbitrary, just pick a tab with an index in (0, numTabs).
        final int closeTabIndex = 8;

        final List<Animator> animationList = closeTabAndCaptureAnimations(closeTabIndex);
        // Only the tabs that come after the closed tab should have to move and get animations
        // created.
        final int expectedAnimationCount = numTabs - closeTabIndex - 1;
        assertEquals(expectedAnimationCount, animationList.size());
    }

    @Test
    public void
            testResizeStripOnTabClose_DoNotAnimateIfNotVisible_OutsideVisibleBounds_ToTheRight() {
        final int numTabs = 50;
        initializeTest(/* tabIndex= */ 0, numTabs);
        // Trigger a size change so the strip layout tab heights and widths get set.
        resizeStrip(STRIP_WIDTH);
        // Set the initial scroll offset to trigger an update to draw X positions.
        mStripLayoutHelper.setScrollOffsetForTesting(0);

        final StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        // Pick a tab that will be well outside of the visible bounds to the right.
        final int closeTabIndex = 40;
        assertTrue(
                "Tab getting closed should be outside of the visible bounds",
                tabs[closeTabIndex].getDrawX()
                        > mStripLayoutHelper.getFullyVisibleRightUnpinnedBound());

        final List<Animator> animationList = closeTabAndCaptureAnimations(closeTabIndex);
        assertEquals("There should 1 animation for the closing tab.", 1, animationList.size());
    }

    @Test
    public void
            testResizeStripOnTabClose_DoNotAnimateIfNotVisible_OutsideVisibleBounds_ToTheLeft() {
        final int numTabs = 50;
        initializeTest(/* tabIndex= */ 0, numTabs);
        // Trigger a size change so the strip layout tab heights and widths get set.
        resizeStrip(STRIP_WIDTH);
        // Set the initial scroll offset to trigger an update to draw X positions.
        mStripLayoutHelper.setScrollOffsetForTesting(-1000);

        final StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();

        // Pick a tab that will be outside the visible bounds to the left.
        final int closeTabIndex = 5;

        assertTrue(
                "Tab getting closed should be outside of the visible bounds",
                tabs[closeTabIndex].getDrawX() + tabs[closeTabIndex].getWidth()
                        < mStripLayoutHelper.getFullyVisibleLeftUnpinnedBound());

        final List<Animator> animationList = closeTabAndCaptureAnimations(closeTabIndex);
        assertEquals("There should be 1 animations for the closing tab.", 1, animationList.size());
    }

    @Test
    public void testResizeStripOnTabClose_AnimateTab_MovingIntoVisibleBounds() {
        final int numTabs = 50;
        initializeTest(/* tabIndex= */ 0, numTabs);
        // Trigger a size change so the strip layout tab heights and widths get set.
        resizeStrip(STRIP_WIDTH);
        // Set the initial scroll offset to trigger an update to draw X positions.
        mStripLayoutHelper.setScrollOffsetForTesting(0);

        final StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();

        final int firstNotVisibleIndex =
                IntStream.range(0, tabs.length)
                        .filter(
                                i ->
                                        tabs[i].getDrawX()
                                                > mStripLayoutHelper
                                                        .getFullyVisibleRightUnpinnedBound())
                        .findFirst()
                        .getAsInt();

        final int closeTabIndex = firstNotVisibleIndex - 1;
        assertTrue(
                "Tab getting closed should be inside of the visible bounds",
                tabs[closeTabIndex].getDrawX()
                        <= mStripLayoutHelper.getFullyVisibleRightUnpinnedBound());

        final List<Animator> animationList = closeTabAndCaptureAnimations(closeTabIndex);
        assertEquals(
                "There should be one animation for the tab moving into the visible bounds",
                1,
                animationList.size());
    }

    @Test
    public void testComputeAndUpdateTabWidth_DontAnimateIfSizeNotChanging() {
        // Create a high number of tabs to ensure they're already at the minimum size
        final int numTabs = 50;
        initializeTest(/* tabIndex= */ 0, numTabs);
        // Trigger a size change so the strip layout tab heights and widths get set.
        resizeStrip(STRIP_WIDTH);
        // Set the initial scroll offset to trigger an update to draw X positions.
        mStripLayoutHelper.setScrollOffsetForTesting(0);

        assertEquals(
                "Tabs should be at minimum width for this test to be valid",
                StripLayoutUtils.getMinTabWidthDp(),
                mStripLayoutHelper.getUnpinnedTabWidth(),
                EPSILON);

        final StripLayoutHelper stripLayoutHelperSpy = spy(mStripLayoutHelper);
        mModel.addTab("New tab");
        stripLayoutHelperSpy.tabCreated(
                TIMESTAMP, mModel.getTabAt(mModel.getCount() - 1).getId(), true, false, false);

        verify(stripLayoutHelperSpy).startAnimations(mAnimationListCaptor.capture(), any());
        final List<Animator> animationList = mAnimationListCaptor.getValue();
        assertEquals(
                "There should be one animation for the newly created tab width",
                1,
                animationList.size());
    }

    @Test
    public void testPushPlaceholdersForTabs_AlertState() {
        // Create StripLayoutHelper with startup info to create placeholders.
        mStripLayoutHelper = createStripLayoutHelper(false, false);
        mStripLayoutHelper.setTabModelStartupInfo(1, 0, false);

        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertEquals(1, stripTabs.length);
        assertTrue("Tab should be a placeholder.", stripTabs[0].getIsPlaceholder());
        assertEquals(
                "Placeholder alert state should be NONE.",
                TabAlert.NONE,
                stripTabs[0].getAlertState());

        // Add a tab with alert state to the tab model and update the tab model in the strip.
        MockTabModel tabModel = new MockTabModel(mProfile, null);
        MockTab tabWithAlert = new MockTab(0, mProfile);
        tabWithAlert.onAlertStateChanged(TabAlert.MEDIA_RECORDING);
        tabModel.addTab(
                tabWithAlert, 0, TabLaunchType.FROM_RESTORE, TabCreationState.FROZEN_ON_RESTORE);
        tabModel.setIndex(0, TabSelectionType.FROM_NEW);
        tabModel.setActive(true);
        mStripLayoutHelper.setTabModel(tabModel, mTabCreator, false);

        // StripLayoutTab should have updated the former placeholder's alert state.
        stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertEquals(1, stripTabs.length);
        assertEquals(
                "Alert state should be propagated to the former placeholder.",
                TabAlert.MEDIA_RECORDING,
                stripTabs[0].getAlertState());
        assertFalse("Tab should no longer be a placeholder.", stripTabs[0].getIsPlaceholder());
    }

    @Test
    public void testOnAlertStateChanged_ActorAlert() {
        // Initialize with 2 tabs.
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 2);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();

        Tab tab0 = mModel.getTabAt(0);

        // Initially alert state should be NONE.
        assertEquals("Initial alert state should be NONE.", TabAlert.NONE, tabs[0].getAlertState());

        // Update to ACTOR_WAITING_ON_USER.
        mStripLayoutHelper.onAlertStateChanged(tab0, TabAlert.ACTOR_WAITING_ON_USER);
        assertEquals(
                "Alert state should be ACTOR_WAITING_ON_USER.",
                TabAlert.ACTOR_WAITING_ON_USER,
                tabs[0].getAlertState());

        // Update to NONE.
        mStripLayoutHelper.onAlertStateChanged(tab0, TabAlert.NONE);
        assertEquals("Alert state should be NONE.", TabAlert.NONE, tabs[0].getAlertState());
    }

    @Test
    public void testRebuildStripTabs_AlertState() {
        // Initialize with 2 tabs.
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 2);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();

        // Update alert state for tabs.
        Tab tab0 = mModel.getTabAt(0);
        Tab tab1 = mModel.getTabAt(1);
        when(tab0.getAlertState()).thenReturn(TabAlert.AUDIO_PLAYING);
        when(tab1.getAlertState()).thenReturn(TabAlert.MEDIA_RECORDING);
        mStripLayoutHelper.onAlertStateChanged(tab0, tab0.getAlertState());
        mStripLayoutHelper.onAlertStateChanged(tab1, tab1.getAlertState());

        // Verify initial state.
        assertEquals(TabAlert.AUDIO_PLAYING, tabs[0].getAlertState());
        assertEquals(TabAlert.MEDIA_RECORDING, tabs[1].getAlertState());

        // Force rebuild.
        mStripLayoutHelper.setStripLayoutTabsForTesting(new StripLayoutTab[0]);
        mStripLayoutHelper.rebuildStripTabsForTesting();

        // Verify the StripLayoutTabs are new instances.
        StripLayoutTab[] newTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertNotEquals(tabs[0], newTabs[0]);
        assertNotEquals(tabs[1], newTabs[1]);

        // Verify alert state is persistent.
        assertEquals(
                "Alert state should be preserved.",
                TabAlert.AUDIO_PLAYING,
                newTabs[0].getAlertState());
        assertEquals(
                "Alert state should be preserved.",
                TabAlert.MEDIA_RECORDING,
                newTabs[1].getAlertState());
    }

    @Test
    public void testAllTabsClosed() {
        initializeTest(/* tabIndex= */ 0);
        assertTrue(
                mStripLayoutHelper.getStripLayoutTabsForTesting().length == TEST_TAB_TITLES.length);

        // Close all tabs
        mModel.getTabRemover()
                .closeTabs(TabClosureParams.closeAllTabs().build(), /* allowDialog= */ false);

        // Notify strip of tab closure
        mStripLayoutHelper.willCloseTabs(List.of(), /* isAllTabs= */ true, /* allowUndo= */ false);

        // Verify strip has no tabs.
        assertTrue(mStripLayoutHelper.getStripLayoutTabsForTesting().length == 0);
    }

    @Test
    public void testQueueAnimationsForNonStripClosures() {
        // Disable testing mode so we can queue animations. Initialize and group first two tabs.
        CompositorAnimationHandler.setTestingMode(/* enabled= */ false);
        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 2, TAB_GROUP_ID_1);

        // Notify tab closures and verify state.
        List<Tab> closingTabs = new ArrayList<>();
        closingTabs.add(mModel.getTabAt(0));
        closingTabs.add(mModel.getTabAt(1));
        mModel.closeTabs(TabClosureParams.closeTabs(closingTabs).build());
        mStripLayoutHelper.multipleTabsClosed(closingTabs);
        int numClosingTabs = mStripLayoutHelper.getClosingTabsForTesting().size();
        assertEquals("Should have two closing tabs.", 2, numClosingTabs);

        // Notify group removal and verify state.
        when(mModel.isTabInTabGroup(any())).thenReturn(false);
        mStripLayoutHelper
                .getTabGroupObserverForTesting()
                .didRemoveTabGroup(TAB_GROUP_ID_1, DidRemoveTabGroupReason.CLOSE);
        int numClosingGroupTitles = mStripLayoutHelper.getClosingGroupTitlesForTesting().size();
        assertEquals("Should have one closing group title.", 1, numClosingGroupTitles);

        // Verify no animations have started yet.
        assertNull(
                "Animations should not yet be started.",
                mStripLayoutHelper.getRunningAnimatorForTesting());

        // Update layout. Verify the queued animations have been started, and the views have not yet
        // been removed.
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        assertNotNull(
                "Animations should now be started.",
                mStripLayoutHelper.getRunningAnimatorForTesting());
        assertEquals(
                "Closed views should still be present while the animations are running.",
                6,
                mStripLayoutHelper.getStripLayoutViewsForTesting().length);

        // Finish animations, then verify the closing views have been removed.
        mStripLayoutHelper.finishAnimations();
        assertEquals(
                "Closed views should no longer be present.",
                3,
                mStripLayoutHelper.getStripLayoutViewsForTesting().length);
    }

    @Test
    public void testQueueAnimationsForNonStripClosures_Unselected() {
        // Disable testing mode so we can queue animations. Initialize and group first two tabs.
        CompositorAnimationHandler.setTestingMode(/* enabled= */ false);
        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 2, TAB_GROUP_ID_1);
        mStripLayoutHelper.tabModelSelected(/* selected= */ false);
        StripLayoutTab[] initialTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();

        // Notify tab closures and verify state.
        List<Tab> closingTabs = new ArrayList<>();
        closingTabs.add(mModel.getTabAt(0));
        closingTabs.add(mModel.getTabAt(1));
        mModel.closeTabs(TabClosureParams.closeTabs(closingTabs).build());
        mStripLayoutHelper.multipleTabsClosed(closingTabs);
        int numClosingTabs = mStripLayoutHelper.getClosingTabsForTesting().size();
        assertEquals("Should have no closing tabs.", 0, numClosingTabs);
        assertTrue("Closed tab 0 should be dying.", initialTabs[0].isDying());
        assertTrue("Closed tab 1 should be dying.", initialTabs[1].isDying());

        // Notify group removal and verify state.
        when(mModel.isTabInTabGroup(any())).thenReturn(false);
        mStripLayoutHelper
                .getTabGroupObserverForTesting()
                .didRemoveTabGroup(TAB_GROUP_ID_1, DidRemoveTabGroupReason.CLOSE);
        int numClosingGroupTitles = mStripLayoutHelper.getClosingGroupTitlesForTesting().size();
        assertEquals("Should have no closing group titles.", 0, numClosingGroupTitles);

        // Verify no animations have started.
        assertNull(
                "Animations should not yet be started.",
                mStripLayoutHelper.getRunningAnimatorForTesting());

        // Update layout. Verify the queued animations have still not started, since this model is
        // not showing.
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        mStripLayoutHelper.rebuildStripViews();
        assertNull(
                "Animations should still not yet be started.",
                mStripLayoutHelper.getRunningAnimatorForTesting());
        assertEquals(
                "Closed views should be removed already.",
                3,
                mStripLayoutHelper.getStripLayoutViewsForTesting().length);
    }

    @Test
    public void testQueueAnimationsForNonStripClosures_ClearedOnFinishAnimations() {
        // Disable testing mode so we can queue animations.
        CompositorAnimationHandler.setTestingMode(/* enabled= */ false);
        initializeTest(/* tabIndex= */ 0);

        // Notify tab closures and verify state.
        List<Tab> closingTabs = new ArrayList<>();
        closingTabs.add(mModel.getTabAt(0));
        closingTabs.add(mModel.getTabAt(1));
        mModel.closeTabs(TabClosureParams.closeTabs(closingTabs).build());
        mStripLayoutHelper.multipleTabsClosed(closingTabs);

        // Verify no animations have started yet and closed views are still present.
        assertNull(
                "Animations should not yet be started.",
                mStripLayoutHelper.getRunningAnimatorForTesting());
        assertEquals(
                "Closed views should still be present.",
                5,
                mStripLayoutHelper.getStripLayoutViewsForTesting().length);

        // Manually finish animations. Verify the closed views have been removed.
        mStripLayoutHelper.finishAnimations();
        assertEquals(
                "Closed views should no longer be present.",
                3,
                mStripLayoutHelper.getStripLayoutViewsForTesting().length);

        // Update layout. Verify the queued animations did not start, as they were cleared by the
        // previous #finishAnimations call.
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        assertNull(
                "Animations should still not be started.",
                mStripLayoutHelper.getRunningAnimatorForTesting());
    }

    private void startRunningCloseAnimationForTab(int index) {
        List<Tab> closingTabs = List.of(mModel.getTabAt(index));
        mModel.closeTabs(TabClosureParams.closeTabs(closingTabs).build());
        mStripLayoutHelper.multipleTabsClosed(closingTabs);
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        Animator runningAnimator = mStripLayoutHelper.getRunningAnimatorForTesting();
        assertNotNull("Close animation should have started.", runningAnimator);
        assertTrue("Close animation should be running.", runningAnimator.isRunning());
    }

    @Test
    public void testTabMoved_DuringRunningCloseAnimation_FinishesCloseAnimations() {
        CompositorAnimationHandler.setTestingMode(/* enabled= */ false);
        initializeTest(/* tabIndex= */ 2);
        resizeStrip(STRIP_WIDTH);

        // Close tab 0 and start its close animation so mCloseAnimationsRequested is false while
        // tab 0 remains in mStripTabs.
        startRunningCloseAnimationForTab(/* index= */ 0);
        assertEquals(5, mStripLayoutHelper.getStripLayoutTabsForTesting().length);

        // Moving another tab must flush the running close animation before rebuilding views.
        mStripLayoutHelper.tabMoved(/* id= */ 1, /* oldIndex= */ 0, /* newIndex= */ 2);
        assertTrue(mStripLayoutHelper.getClosingTabsForTesting().isEmpty());
        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertEquals(4, stripTabs.length);
        assertEquals(1, stripTabs[2].getTabId());
    }

    @Test
    public void testGroupIdToHideSupplier_DuringRunningCloseAnimation_SkipsRebuild() {
        CompositorAnimationHandler.setTestingMode(/* enabled= */ false);
        initializeTest(/* tabIndex= */ 2);
        resizeStrip(STRIP_WIDTH);
        groupTabs(0, 2, TAB_GROUP_ID_1);

        // Close tab 0 and start its close animation so mCloseAnimationsRequested is false while
        // tab 0 remains in mStripTabs.
        startRunningCloseAnimationForTab(/* index= */ 0);
        assertEquals(6, mStripLayoutHelper.getStripLayoutViewsForTesting().length);

        // Updating mGroupIdToHideSupplier while close animations are running must skip rebuilding
        // strip views until the close animation finishes.
        mStripLayoutHelper.getGroupIdToHideSupplierForTesting().set(TAB_GROUP_ID_1);
        assertEquals(6, mStripLayoutHelper.getStripLayoutViewsForTesting().length);

        // Finishing animations removes tab 0 and hides TAB_GROUP_ID_1's group title (4 tabs left).
        mStripLayoutHelper.finishAnimations();
        assertTrue(mStripLayoutHelper.getClosingTabsForTesting().isEmpty());
        assertEquals(4, mStripLayoutHelper.getStripLayoutViewsForTesting().length);
    }

    @Test
    public void testReorderDragAndAutoScroll_DuringCloseAnimation_FinishesCloseAnimations() {
        CompositorAnimationHandler.setTestingMode(/* enabled= */ false);
        initializeTest(/* tabIndex= */ 2);
        resizeStrip(STRIP_WIDTH);
        mStripLayoutHelper.setReorderDelegateForTesting(mReorderDelegate);

        // 1. Auto-scroll during a running close animation flushes it before updating reorder.
        startRunningCloseAnimationForTab(/* index= */ 0);
        assertEquals(5, mStripLayoutHelper.getStripLayoutTabsForTesting().length);
        when(mReorderDelegate.getInReorderMode()).thenReturn(true);
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        verify(mReorderDelegate)
                .updateReorderPositionAutoScroll(
                        any(),
                        any(),
                        argThat(tabs -> tabs.length == 4),
                        eq(TIMESTAMP),
                        anyFloat(),
                        anyFloat());
        assertTrue(mStripLayoutHelper.getClosingTabsForTesting().isEmpty());

        // 2. Dragging during a running close animation flushes it before updating reorder.
        when(mReorderDelegate.getInReorderMode()).thenReturn(false);
        startRunningCloseAnimationForTab(/* index= */ 0);
        assertEquals(4, mStripLayoutHelper.getStripLayoutTabsForTesting().length);
        when(mReorderDelegate.getInReorderMode()).thenReturn(true);
        mStripLayoutHelper.drag(100f, 100f, 10f);
        verify(mReorderDelegate)
                .updateReorderPosition(
                        any(),
                        any(),
                        argThat(tabs -> tabs.length == 3),
                        eq(100f),
                        eq(10f),
                        eq(ReorderType.DRAG_WITHIN_STRIP));
        assertTrue(mStripLayoutHelper.getClosingTabsForTesting().isEmpty());
    }

    @Test
    public void testMoveSelectedStripView_DuringRunningCloseAnimation_FinishesCloseAnimations() {
        CompositorAnimationHandler.setTestingMode(/* enabled= */ false);
        initializeTest(/* tabIndex= */ 2);
        resizeStrip(STRIP_WIDTH);
        mStripLayoutHelper.setReorderDelegateForTesting(mReorderDelegate);

        // Close tab 0 and start its close animation while tab 2 is keyboard-focused.
        StripLayoutTab focusedTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[2];
        focusedTab.setKeyboardFocused(true);
        startRunningCloseAnimationForTab(/* index= */ 0);
        assertEquals(5, mStripLayoutHelper.getStripLayoutTabsForTesting().length);

        // Reordering via keyboard must flush the running close animation before reading mStripTabs.
        assertTrue(mStripLayoutHelper.moveSelectedStripView(/* toLeft= */ true));
        verify(mReorderDelegate)
                .reorderViewInDirection(
                        any(),
                        any(),
                        any(),
                        argThat(tabs -> tabs.length == 4),
                        eq(focusedTab),
                        eq(true));
        assertTrue(mStripLayoutHelper.getClosingTabsForTesting().isEmpty());
    }

    @Test
    @Feature("Pinned Tabs")
    public void testTabSelected_Pinned_HideCloseBtn() {
        StripLayoutTab[] tabs =
                initializeCloseButtonTest(
                        /* rtl= */ false, /* incognito= */ true, /* selectedIndex= */ 3);

        // Pin the third tab.
        when(tabs[3].getIsPinned()).thenReturn(true);
        // Non-last tab not overlapping strip fade:
        // drawX(530) + tabWidth(140 - 28) < width(800) - offsetXRight(20) - longRightFadeWidth(136)
        selectTabAtDrawX(tabs, 3, 530.f);

        // Close btn is hidden on the selected tab, because its pinned. Close btn is hidden for the
        // rest of tabs.
        verifyCloseButtonVisibility(tabs, 3, /* selectedTabShowsCloseButton= */ false);
    }

    @Test
    public void testTabSelected_SelectedNonLastTab_ShowCloseBtn() {
        StripLayoutTab[] tabs =
                initializeCloseButtonTest(
                        /* rtl= */ false, /* incognito= */ true, /* selectedIndex= */ 3);

        // Non-last tab not overlapping strip fade:
        // drawX(530) + tabWidth(140 - 28) < width(800) - offsetXRight(20) - longRightFadeWidth(136)
        selectTabAtDrawX(tabs, 3, 530.f);

        // Close btn is visible on the selected tab. Close btn is hidden for the rest of tabs.
        verifyCloseButtonVisibility(tabs, 3, /* selectedTabShowsCloseButton= */ true);
    }

    @Test
    public void testTabSelected_SelectedNonLastTab_HideCloseBtn() {
        StripLayoutTab[] tabs =
                initializeCloseButtonTest(
                        /* rtl= */ false, /* incognito= */ true, /* selectedIndex= */ 3);

        // Non-last tab overlapping strip fade:
        // drawX(600) + tabWidth(140 - 28) > width(800) - offsetXRight(20) - longRightFadeWidth(136)
        selectTabAtDrawX(tabs, 3, 600.f);

        // Close btn is hidden on the selected tab. Close btn is hidden for the rest of tabs as
        // well.
        verifyCloseButtonVisibility(tabs, 3, /* selectedTabShowsCloseButton= */ false);
    }

    @Test
    public void testTabSelected_SelectedLastTab_ShowCloseBtn() {
        StripLayoutTab[] tabs =
                initializeCloseButtonTest(
                        /* rtl= */ false, /* incognito= */ true, /* selectedIndex= */ 4);
        mStripLayoutHelper.getNewTabButton().setDrawX(NEW_TAB_BTN_X);

        // Last tab not overlapping NTB:
        // drawX(550) > NTB_X(700) + tabOverlapWidth(28) - tabWidth(140)
        selectTabAtDrawX(tabs, 4, 550.f);

        // Close btn is visible on the selected last tab. Close button is hidden for the rest of
        // tabs.
        verifyCloseButtonVisibility(tabs, 4, /* selectedTabShowsCloseButton= */ true);
    }

    @Test
    public void testTabSelected_SelectedLastTab_HideCloseBtn() {
        StripLayoutTab[] tabs =
                initializeCloseButtonTest(
                        /* rtl= */ false, /* incognito= */ true, /* selectedIndex= */ 4);
        mStripLayoutHelper.getNewTabButton().setDrawX(NEW_TAB_BTN_X);

        // Last tab overlapping NTB (within PADDING_LEFT(10) of NTB_X so double-counting left
        // padding would miss the overlap):
        // drawX(595) > NTB_X(700) + tabOverlapWidth(28) - tabWidth(140)
        selectTabAtDrawX(tabs, 4, 595.f);

        // Close btn is hidden on the selected last tab. Close button is hidden for the rest of
        // tabs.
        verifyCloseButtonVisibility(tabs, 4, /* selectedTabShowsCloseButton= */ false);
    }

    @Test
    public void testTabSelected_SelectedNonLastTab_NoModelSelBtn_HideCloseBtn() {
        StripLayoutTab[] tabs =
                initializeCloseButtonTest(
                        /* rtl= */ false, /* incognito= */ false, /* selectedIndex= */ 3);

        // Non-last tab overlapping strip fade:
        // drawX(630) + tabWidth(140 - 28) > width(800) - offsetXRight(20) -
        // mediumRightFadeWidth(72)
        selectTabAtDrawX(tabs, 3, 630.f);

        // Close button is hidden for selected tab. Close button is hidden for the rest of tabs as
        // well.
        verifyCloseButtonVisibility(tabs, 3, /* selectedTabShowsCloseButton= */ false);
    }

    @Test
    public void testTabSelected_SelectedNonLastTab_NoModelSelBtn_ShowCloseBtn() {
        StripLayoutTab[] tabs =
                initializeCloseButtonTest(
                        /* rtl= */ false, /* incognito= */ false, /* selectedIndex= */ 3);

        // Non-last tab not overlapping strip fade:
        // drawX(580) + tabWidth(140 - 28) > width(800) - offsetXRight(20) -
        // mediumRightFadeWidth(72)
        selectTabAtDrawX(tabs, 3, 580.f);

        // Close button is visible for selected tab. Close button is hidden for the rest of tabs.
        verifyCloseButtonVisibility(tabs, 3, /* selectedTabShowsCloseButton= */ true);
    }

    @Test
    public void testTabSelected_SelectedLastTab_Rtl_HideCloseBtn() {
        StripLayoutTab[] tabs =
                initializeCloseButtonTest(
                        /* rtl= */ true, /* incognito= */ false, /* selectedIndex= */ 4);
        mStripLayoutHelper.getNewTabButton().setDrawX(NEW_TAB_BTN_X_RTL);

        // Last tab overlapping NTB:
        // drawX(100) + tabOverlapWidth(28) < NTB_X(100) + NTB_WIDTH(100)
        selectTabAtDrawX(tabs, 4, 100.f);

        // Close button is hidden for the selected last tab. Close button is hidden for the rest of
        // tabs as well.
        verifyCloseButtonVisibility(tabs, 4, /* selectedTabShowsCloseButton= */ false);
    }

    @Test
    public void testTabSelected_SelectedLastTab_Rtl_ShowCloseBtn() {
        StripLayoutTab[] tabs =
                initializeCloseButtonTest(
                        /* rtl= */ true, /* incognito= */ false, /* selectedIndex= */ 4);
        // Simulate RTL desktop windowing left padding larger than TAB_OVERLAP_WIDTH_DP (28dp).
        mStripLayoutHelper.onSizeChanged(
                STRIP_WIDTH,
                STRIP_HEIGHT,
                /* orientationChanged= */ false,
                TIMESTAMP,
                /* leftPadding= */ 100.f,
                PADDING_RIGHT,
                /* topPadding= */ 0f);
        mStripLayoutHelper.getNewTabButton().setDrawX(NEW_TAB_BTN_X_RTL);

        // Last tab not overlapping NTB:
        // drawX(200) + tabOverlapWidth(28) > NTB_X(100) + NTB_WIDTH(100)
        selectTabAtDrawX(tabs, 4, 200.f);

        // Close button is visible for selected last tab. Close button is hidden for the rest of
        // tabs.
        verifyCloseButtonVisibility(tabs, 4, /* selectedTabShowsCloseButton= */ true);
    }

    @Test
    public void testTabSelected_SelectedNonLastTab_Rtl_HideCloseBtn() {
        StripLayoutTab[] tabs =
                initializeCloseButtonTest(
                        /* rtl= */ true, /* incognito= */ false, /* selectedIndex= */ 3);

        // Non-last tab overlapping strip fade:
        // drawX(50) + tabOverlapWidth(28) < offsetXRight(20) + mediumRightFadeWidth(72)
        selectTabAtDrawX(tabs, 3, 50.f);

        // Close btn is hidden for selected tab. Close btn is hidden for all the rest of tabs as
        // well.
        verifyCloseButtonVisibility(tabs, 3, /* selectedTabShowsCloseButton= */ false);
    }

    @Test
    public void testTabSelected_SelectedNonLastTab_Rtl_ShowCloseBtn() {
        StripLayoutTab[] tabs =
                initializeCloseButtonTest(
                        /* rtl= */ true, /* incognito= */ false, /* selectedIndex= */ 3);
        mStripLayoutHelper.getNewTabButton().setDrawX(NEW_TAB_BTN_X_RTL);

        // Non-last tab not overlapping strip fade:
        // drawX(70) + tabOverlapWidth(28) > offsetXRight(20) + mediumRightFadeWidth(72)
        selectTabAtDrawX(tabs, 3, 70.f);

        // Close button is visible for the selected tab. Close button is hidden for the rest of
        // tabs.
        verifyCloseButtonVisibility(tabs, 3, /* selectedTabShowsCloseButton= */ true);
    }

    /**
     * Initializes the strip with 5 mocked tabs of width {@link #TAB_WIDTH_1} on a strip of the
     * default width, for the tab selection close button tests.
     */
    private StripLayoutTab[] initializeCloseButtonTest(
            boolean rtl, boolean incognito, int selectedIndex) {
        initializeTest(rtl, incognito, selectedIndex, /* numTabs= */ 5);
        StripLayoutTab[] tabs = getMockedStripLayoutTabs(TAB_WIDTH_1);
        resizeStrip(STRIP_WIDTH);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);
        return tabs;
    }

    /** Places the tab at {@code index} at {@code drawX}, marks it selected, and selects it. */
    private void selectTabAtDrawX(StripLayoutTab[] tabs, int index, float drawX) {
        when(tabs[index].getDrawX()).thenReturn(drawX);
        when(tabs[index].getIsActivated()).thenReturn(true);
        mStripLayoutHelper.tabSelected(TIMESTAMP, index, Tab.INVALID_TAB_ID);
    }

    /**
     * Verifies that the close button is hidden on every tab, except on the selected tab when {@code
     * selectedTabShowsCloseButton} is true.
     */
    private void verifyCloseButtonVisibility(
            StripLayoutTab[] tabs, int selectedIndex, boolean selectedTabShowsCloseButton) {
        for (int i = 0; i < tabs.length; i++) {
            verify(tabs[i])
                    .setCanShowCloseButton(
                            i == selectedIndex && selectedTabShowsCloseButton, false);
        }
    }

    @Test
    public void testUpdateDividers_WithTabSelected() {
        // Setup with 5 tabs. Select tab 2.
        initializeTest(/* tabIndex= */ 2);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        // group 2nd and 3rd tab.
        groupTabs(1, 3, TAB_GROUP_ID_1);

        // Trigger update to set divider values.
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Verify start dividers.
        assertFalse(
                "First start divider should always be hidden.", tabs[0].isStartDividerVisible());
        assertFalse(
                "Start divider is next to group indicator and should be hidden.",
                tabs[1].isStartDividerVisible());
        assertFalse(
                "Start divider is for selected tab and should be hidden.",
                tabs[2].isStartDividerVisible());
        assertFalse(
                "Start divider is adjacent to selected tab and should be hidden.",
                tabs[3].isStartDividerVisible());
        assertTrue("Start divider should be visible.", tabs[4].isStartDividerVisible());

        // Verify end dividers.
        assertTrue(
                "End divider is next to group indicator should be visible.",
                tabs[0].isEndDividerVisible());
        assertFalse("End divider should be hidden.", tabs[1].isEndDividerVisible());
        assertFalse("End divider should be hidden.", tabs[2].isEndDividerVisible());
        assertFalse("End divider should be hidden.", tabs[3].isEndDividerVisible());
        assertTrue("End divider should be visible.", tabs[4].isEndDividerVisible());
    }

    @Test
    public void testUpdateForegroundTabContainers() {
        // Setup with 5 tabs. Select tab 2.
        initializeTest(/* tabIndex= */ 2);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();

        // Trigger update to set foreground container visibility.
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Verify tabs 2 and 3's dividers are hidden due to selection.
        float hiddenOpacity = StripLayoutTabDelegate.TAB_OPACITY_HIDDEN;
        float visibleOpacity = StripLayoutTabDelegate.TAB_OPACITY_VISIBLE;
        assertEquals(
                "Tab is not selected and container should not be visible.",
                hiddenOpacity,
                tabs[0].getContainerOpacity(),
                EPSILON);
        assertEquals(
                "Tab is not selected and container should not be visible.",
                hiddenOpacity,
                tabs[1].getContainerOpacity(),
                EPSILON);
        assertEquals(
                "Tab is selected and container should be visible.",
                visibleOpacity,
                tabs[2].getContainerOpacity(),
                EPSILON);
        assertEquals(
                "Tab is not selected and container should not be visible.",
                hiddenOpacity,
                tabs[3].getContainerOpacity(),
                EPSILON);
        assertEquals(
                "Tab is not selected and container should not be visible.",
                hiddenOpacity,
                tabs[4].getContainerOpacity(),
                EPSILON);
    }

    @Test
    public void testNewTabButtonYPosition_Folio() {
        int tabCount = 4;
        initializeTest(/* tabIndex= */ 3, tabCount);
        resizeStrip(STRIP_WIDTH);

        // Set New tab button position.
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Verify new tab button y-position.
        assertEquals(
                "New tab button y-position is not as expected",
                3.f,
                mStripLayoutHelper.getNewTabButton().getDrawY(),
                EPSILON);
    }

    @Test
    public void testNewTabButtonXPosition() {
        // Setup
        int tabCount = 1;
        initializeTest(/* tabIndex= */ 0, tabCount);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        // Verify new tab button position.
        // tabWidth(237) + tabOverLapWidth(28) - ntbOffsetTowardsTabs(4) + offsetXLeft(10) = 271
        assertEquals(
                "New tab button x-position is not as expected",
                271.f,
                mStripLayoutHelper.getNewTabButton().getDrawX(),
                EPSILON);
        // rightBound(247) = tabWidth(237) + tabOverLapWidth(28) + offsetXLeft(10)
        assertEquals(
                "TouchableRect does not match. Right size should match last tab's right edge.",
                new RectF(PADDING_LEFT, 0, 275.f, STRIP_HEIGHT),
                mStripLayoutHelper.getTouchableRect());
    }

    @Test
    public void testNewTabButtonXPosition_TabStripFull() {
        // Setup
        int tabCount = 5;
        initializeTest(/* tabIndex= */ 0, tabCount);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        // Verify new tab button position.
        // stripWidth(800) - offsetXRight(20) - stripEndPadding(8) - NtbWidth(32) = 740
        assertEquals(
                "New tab button x-position is not as expected",
                740.f,
                mStripLayoutHelper.getNewTabButton().getDrawX(),
                EPSILON);
        assertEquals(
                "TouchableRect does not match. Strip is full, touch size should match tab bounds.",
                new RectF(PADDING_LEFT, 0, 740.f, STRIP_HEIGHT),
                mStripLayoutHelper.getTouchableRect());
    }

    @Test
    public void testNewTabButtonXPosition_Rtl() {
        int tabCount = 1;
        initializeTest(/* rtl= */ true, /* incognito= */ false, /* tabIndex= */ 0, tabCount);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        // Verify new tab button position.
        // stripWidth(800) - offsetXRight(20) - tabWidth(237) - tabOverLapWidth(28) - NtbWidth(32) +
        // ntbOffsetTowardsTabs(4) = 487
        assertEquals(
                "New tab button x-position is not as expected",
                487,
                mStripLayoutHelper.getNewTabButton().getDrawX(),
                EPSILON);
        // visualLeftBound(543) = stripWidth(800) - PADDING_RIGHT(20) - tabWidth(237)
        // touchableLeftBound(515) = visualLeftBound(543) - TAB_OVERLAP_WIDTH_DP(28)
        assertEquals(
                "TouchableRect does not match. Left side should be extended by tab overlap.",
                new RectF(515.f, 0, STRIP_WIDTH - PADDING_RIGHT, STRIP_HEIGHT),
                mStripLayoutHelper.getTouchableRect());
    }

    @Test
    public void testNewTabButtonXPosition_TabStripFull_Rtl() {
        // Setup
        int tabCount = 5;
        initializeTest(/* rtl= */ true, /* incognito= */ false, /* tabIndex= */ 0, tabCount);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        // Verify new tab button position.
        // offsetXLeft(10) + buttonEndPadding(8) = 28.
        assertEquals(
                "New tab button x-position is not as expected",
                18.f,
                mStripLayoutHelper.getNewTabButton().getDrawX(),
                EPSILON);
        // ntbX(18) + ntbWidth(32) = 50. TouchableRect excludes the New Tab Button.
        assertEquals(
                "TouchableRect does not match. Strip is full, touch size should match tab bounds.",
                new RectF(50.f, 0, STRIP_WIDTH - PADDING_RIGHT, STRIP_HEIGHT),
                mStripLayoutHelper.getTouchableRect());
    }

    @Test
    public void testNewTabButtonStyle_ButtonStyleDisabled() {
        int tabCount = 1;
        initializeTest(/* tabIndex= */ 0, tabCount);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        assertEquals(
                "Unexpected incognito button color.",
                mContext.getColorStateList(R.color.default_icon_color_tint_list).getDefaultColor(),
                ((TintedCompositorButton) mStripLayoutHelper.getNewTabButton()).getTint());
    }

    @Test
    public void testNewTabButtonHoverHighlightProperties() {
        // Setup
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        // Verify new tab button hover highlight default tint.
        TintedCompositorButton ntb = mStripLayoutHelper.getNewTabButton();

        ntb.setHovered(true);
        int defaultNtbHoverBackgroundTint =
                mActivity.getColor(R.color.tab_strip_button_bg_hover_tint);
        assertEquals(
                "New tab button hover highlight default tint is not as expected",
                defaultNtbHoverBackgroundTint,
                ntb.getBackgroundTint());

        // Verify new tab button hover highlight pressed tint.
        ntb.setHovered(false);
        ntb.setPressed(true, true);
        int pressedNtbHoverBackgroundTint =
                mActivity.getColor(R.color.tab_strip_button_bg_peripheral_pressed_tint);
        assertEquals(
                "New tab button hover highlight pressed tint is not as expected",
                pressedNtbHoverBackgroundTint,
                ntb.getBackgroundTint());
    }

    @Test
    public void testNewTabButtonHoverHighlightProperties_Incognito() {
        // Setup
        initializeTest(
                /* rtl= */ false, /* incognito= */ true, /* tabIndex= */ 0, /* numTabs= */ 1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        // Verify new tab button hover highlight default tint.
        TintedCompositorButton ntb = mStripLayoutHelper.getNewTabButton();

        // Verify new tab button incognito hover highlight default tint.
        ntb.setHovered(true);
        int defaultNtbHoverBackgroundIncognitoTint =
                mActivity.getColor(R.color.tab_strip_button_bg_incognito_hover_tint);
        assertEquals(
                "New tab button hover highlight default tint is not as expected",
                defaultNtbHoverBackgroundIncognitoTint,
                ntb.getBackgroundTint());

        // Verify new tab button incognito hover highlight pressed tint.
        ntb.setHovered(false);
        ntb.setPressed(true, true);
        int hoverBackgroundPressedIncognitoColor =
                mActivity.getColor(R.color.tab_strip_button_bg_incognito_peripheral_pressed_tint);
        assertEquals(
                "New tab button hover highlight pressed tint is not as expected",
                hoverBackgroundPressedIncognitoColor,
                ntb.getBackgroundTint());
    }

    @Test
    public void testNewTabButtonHoverEnter() {
        // Setup
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        // Verify new tab button is hovered.
        int x = (int) mStripLayoutHelper.getNewTabButton().getDrawX();
        mStripLayoutHelper.onHoverEnter(
                x + 1, 0, false); // mouse position within NTB range(32dp width + 12dp click slop).
        assertTrue(
                "New tab button should be hovered",
                mStripLayoutHelper.getNewTabButton().isHovered());

        // Verify new tab button is NOT hovered
        mStripLayoutHelper.onHoverEnter(
                x + 45, 0, false); // mouse position out of NTB range(32dp width + 12dp click slop).
        assertFalse(
                "New tab button should NOT be hovered",
                mStripLayoutHelper.getNewTabButton().isHovered());
    }

    @Test
    public void testNewTabButtonHoverOnDown() {
        // Setup
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 1);

        // Verify new tab button is in pressed state, not hover state, when clicked from mouse.
        mStripLayoutHelper.onDown(mStripLayoutHelper.getNewTabButton().getDrawX() + 1, 0, 1);
        assertFalse(
                "New tab button should not be hovered",
                mStripLayoutHelper.getNewTabButton().isHovered());
        assertTrue(
                "New tab button should be pressed from mouse",
                mStripLayoutHelper.getNewTabButton().isPressedFromMouse());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonVisibility_FlagEnabled() {
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        TintedCompositorButton button = mStripLayoutHelper.getTabSearchButton();
        assertNotNull("Tab Search button should be initialized", button);
        assertTrue("Tab Search button should be visible", button.isVisible());
        assertEquals(
                "Tab Search button width should be 40dp on tablet",
                40.f,
                button.getWidth(),
                EPSILON);
        assertEquals("Tab Search button height should be 32dp", 32.f, button.getHeight(), EPSILON);
        assertEquals(
                "Tab Search button should use tablet background drawable",
                R.drawable.bg_square_rounded_tab_strip_button_tablet,
                button.getBackgroundResourceId());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonVisibility_FlagDisabled() {
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        TintedCompositorButton button = mStripLayoutHelper.getTabSearchButton();
        assertNotNull("Tab Search button should be initialized", button);
        assertFalse("Tab Search button should be invisible", button.isVisible());
        assertEquals(
                "Tab Search button width should be 0dp",
                0.f,
                mStripLayoutHelper.getTabSearchButton().getWidth(),
                EPSILON);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonHoverHighlightProperties() {
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        TintedCompositorButton button = mStripLayoutHelper.getTabSearchButton();

        // Verify tab search button default background tint.
        int defaultBackgroundTint =
                mContext.getColorStateList(R.color.tab_strip_tsb_bg_tint_list).getDefaultColor();
        assertEquals(
                "Tab Search button default background tint is not as expected",
                defaultBackgroundTint,
                button.getBackgroundTint());

        // Verify tab search button hover highlight default tint.
        button.setHovered(true);
        int defaultHoverBackgroundTint = mActivity.getColor(R.color.tab_strip_button_bg_hover_tint);
        assertEquals(
                "Tab Search button hover highlight default tint is not as expected",
                defaultHoverBackgroundTint,
                button.getBackgroundTint());

        // Verify tab search button hover highlight pressed tint.
        button.setHovered(false);
        button.setPressed(true, true);
        int pressedHoverBackgroundTint =
                mActivity.getColor(R.color.tab_strip_button_bg_peripheral_pressed_tint);
        assertEquals(
                "Tab Search button hover highlight pressed tint is not as expected",
                pressedHoverBackgroundTint,
                button.getBackgroundTint());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonHoverHighlightProperties_Incognito() {
        initializeTest(
                /* rtl= */ false, /* incognito= */ true, /* tabIndex= */ 0, /* numTabs= */ 1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        TintedCompositorButton button = mStripLayoutHelper.getTabSearchButton();

        // Verify tab search button default background tint.
        int defaultBackgroundTint =
                mContext.getColorStateList(R.color.tab_strip_tsb_bg_incognito_tint_list)
                        .getDefaultColor();
        assertEquals(
                "Tab Search button default background tint is not as expected",
                defaultBackgroundTint,
                button.getBackgroundTint());

        // Verify tab search button incognito hover highlight default tint.
        button.setHovered(true);
        int defaultHoverBackgroundIncognitoTint =
                mActivity.getColor(R.color.tab_strip_button_bg_incognito_hover_tint);
        assertEquals(
                "Tab Search button hover highlight default tint is not as expected",
                defaultHoverBackgroundIncognitoTint,
                button.getBackgroundTint());

        // Verify tab search button incognito hover highlight pressed tint.
        button.setHovered(false);
        button.setPressed(true, true);
        int hoverBackgroundPressedIncognitoColor =
                mActivity.getColor(R.color.tab_strip_button_bg_incognito_peripheral_pressed_tint);
        assertEquals(
                "Tab Search button hover highlight pressed tint is not as expected",
                hoverBackgroundPressedIncognitoColor,
                button.getBackgroundTint());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testSetCompositorButtonsVisible_TabSearchButtonExcluded() {
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        // Verify initial state.
        TintedCompositorButton tabSearchButton = mStripLayoutHelper.getTabSearchButton();
        CompositorButton newTabButton = mStripLayoutHelper.getNewTabButton();
        assertEquals(
                "Initial tab search button opacity should be 1.f",
                1.f,
                tabSearchButton.getOpacity(),
                EPSILON);
        assertEquals(
                "Initial new tab button opacity should be 1.f",
                1.f,
                newTabButton.getOpacity(),
                EPSILON);

        // Hide compositor buttons.
        mStripLayoutHelper.setCompositorButtonsVisible(false);

        // Verify new tab button opacity is animated/set to 0.f.
        assertEquals(
                "New tab button opacity should be 0.f", 0.f, newTabButton.getOpacity(), EPSILON);
        // Verify tab search button is excluded and stays at 1.f.
        assertEquals(
                "Tab search button opacity should remain 1.f",
                1.f,
                tabSearchButton.getOpacity(),
                EPSILON);

        // Show compositor buttons.
        mStripLayoutHelper.setCompositorButtonsVisible(true);

        // Verify new tab button opacity is animated/set to 1.f.
        assertEquals(
                "New tab button opacity should be 1.f", 1.f, newTabButton.getOpacity(), EPSILON);
        // Verify tab search button opacity remains 1.f.
        assertEquals(
                "Tab search button opacity should remain 1.f",
                1.f,
                tabSearchButton.getOpacity(),
                EPSILON);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonFadeAndMargins_Ltr() {
        doTestTabSearchButtonFadeAndMargins(/* rtl= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonFadeAndMargins_Rtl() {
        doTestTabSearchButtonFadeAndMargins(/* rtl= */ true);
    }

    private void doTestTabSearchButtonFadeAndMargins(boolean rtl) {
        // Setup with Tab Search Button enabled
        initializeTest(rtl, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 5);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        // Verify mReservedStartMargin is 34.f: the drawn button ends at 44dp, and the first tab's
        // container starts 16dp (folio foot) after the tab, 6dp from the button.
        assertEquals(
                "Reserved start margin should be 34.f",
                34.f,
                mStripLayoutHelper.getReservedStartMarginForTesting(),
                EPSILON);

        // Verify start fade opaque width: buttonTouchTargetSize (48) + mButtonSideFadePadding (8)
        assertEquals(
                (rtl ? "Right" : "Left") + " fade opaque width should be 56.f",
                56.f,
                rtl
                        ? mStripLayoutHelper.getRightFadeOpaqueWidth()
                        : mStripLayoutHelper.getLeftFadeOpaqueWidth(),
                EPSILON);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonSizingAndTouchTarget_Tablet_Ltr() {
        doTestTabSearchButtonSizingAndTouchTarget(/* rtl= */ false, /* desktop= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonSizingAndTouchTarget_Tablet_Rtl() {
        doTestTabSearchButtonSizingAndTouchTarget(/* rtl= */ true, /* desktop= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonSizingAndTouchTarget_Desktop_Ltr() {
        doTestTabSearchButtonSizingAndTouchTarget(/* rtl= */ false, /* desktop= */ true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonSizingAndTouchTarget_Desktop_Rtl() {
        doTestTabSearchButtonSizingAndTouchTarget(/* rtl= */ true, /* desktop= */ true);
    }

    /**
     * On tablets the 40dp x 32dp button is centered in a 48dp slot at the start of the strip and
     * its touch target is the whole slot, the full strip height. On desktop the 32dp x 32dp button
     * is inset 6dp from the start of the strip and is its own touch target. The first tab follows
     * the button with the same gap on both densities.
     */
    private void doTestTabSearchButtonSizingAndTouchTarget(boolean rtl, boolean desktop) {
        if (desktop) {
            DeviceInfo.setIsDesktopForTesting(true);
            mActivity.getTheme().applyStyle(R.style.ThemeOverlay_BrowserUI_DesktopDensity, true);
            mActivity
                    .getTheme()
                    .applyStyle(R.style.ThemeOverlay_BrowserUI_DesktopDensity_TabStrip, true);
        }
        initializeTest(rtl, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 5);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        float buttonWidth = desktop ? 32.f : 40.f;
        float slotWidth = desktop ? 32.f : 48.f;
        float startOffset = desktop ? 6.f : 0.f;
        float slotStart =
                rtl
                        ? STRIP_WIDTH - PADDING_RIGHT - startOffset - slotWidth
                        : PADDING_LEFT + startOffset;
        TintedCompositorButton button = mStripLayoutHelper.getTabSearchButton();
        assertEquals(slotStart + (slotWidth - buttonWidth) / 2.f, button.getDrawX(), EPSILON);
        assertEquals(2.f, button.getDrawY(), EPSILON);
        assertEquals(buttonWidth, button.getWidth(), EPSILON);
        assertEquals(32.f, button.getHeight(), EPSILON);
        assertEquals(
                desktop
                        ? R.drawable.bg_square_rounded_tab_strip_button
                        : R.drawable.bg_square_rounded_tab_strip_button_tablet,
                button.getBackgroundResourceId());

        RectF target = new RectF();
        button.getTouchTarget(target);
        assertEquals(
                desktop
                        ? new RectF(slotStart, 2.f, slotStart + 32.f, 34.f)
                        : new RectF(slotStart, 0.f, slotStart + 48.f, 40.f),
                target);
        assertTrue(button.checkClickedOrHovered(target.left, target.top));
        assertTrue(button.checkClickedOrHovered(target.right - 0.1f, target.bottom - 0.1f));
        assertFalse(button.checkClickedOrHovered(target.left - 0.1f, target.centerY()));
        assertFalse(button.checkClickedOrHovered(target.right + 0.1f, target.centerY()));

        // The first tab's container starts 6dp after the drawn button. Its touch target, which
        // starts with its container, does not overlap the button's: on tablets the button's target
        // extends 4dp past the drawn button, leaving 2dp; on desktop it is the drawn button, so
        // 6dp.
        assertEquals(
                desktop ? 28.f : 34.f,
                mStripLayoutHelper.getReservedStartMarginForTesting(),
                EPSILON);
        assertEquals(
                desktop ? 46.f : 56.f,
                rtl
                        ? mStripLayoutHelper.getRightFadeOpaqueWidth()
                        : mStripLayoutHelper.getLeftFadeOpaqueWidth(),
                EPSILON);
        RectF firstTabTarget =
                mStripLayoutHelper.getStripLayoutTabsForTesting()[0].getTouchTargetBounds();
        float touchGap = desktop ? 6.f : 2.f;
        if (rtl) {
            assertEquals(target.left - touchGap, firstTabTarget.right, EPSILON);
        } else {
            assertEquals(target.right + touchGap, firstTabTarget.left, EPSILON);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonSizingAndTouchTarget_Desktop_Fullscreen_Ltr() {
        doTestTabSearchButtonDesktopWithPadding(
                /* rtl= */ false,
                /* leftPadding= */ 0.f,
                /* rightPadding= */ 0.f,
                /* topPadding= */ 0.f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonSizingAndTouchTarget_Desktop_Fullscreen_Rtl() {
        doTestTabSearchButtonDesktopWithPadding(
                /* rtl= */ true,
                /* leftPadding= */ 0.f,
                /* rightPadding= */ 0.f,
                /* topPadding= */ 0.f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonSizingAndTouchTarget_Desktop_WithPadding_Ltr() {
        doTestTabSearchButtonDesktopWithPadding(
                /* rtl= */ false,
                /* leftPadding= */ 10.f,
                /* rightPadding= */ 20.f,
                /* topPadding= */ 12.f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonSizingAndTouchTarget_Desktop_WithPadding_Rtl() {
        doTestTabSearchButtonDesktopWithPadding(
                /* rtl= */ true,
                /* leftPadding= */ 10.f,
                /* rightPadding= */ 20.f,
                /* topPadding= */ 12.f);
    }

    private void doTestTabSearchButtonDesktopWithPadding(
            boolean rtl, float leftPadding, float rightPadding, float topPadding) {
        DeviceInfo.setIsDesktopForTesting(true);
        mActivity.getTheme().applyStyle(R.style.ThemeOverlay_BrowserUI_DesktopDensity, true);
        mActivity
                .getTheme()
                .applyStyle(R.style.ThemeOverlay_BrowserUI_DesktopDensity_TabStrip, true);
        initializeTest(rtl, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 5);
        mStripLayoutHelper.onSizeChanged(
                STRIP_WIDTH,
                STRIP_HEIGHT,
                /* orientationChanged= */ false,
                TIMESTAMP,
                leftPadding,
                rightPadding,
                topPadding);
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        float expectedDrawX = rtl ? STRIP_WIDTH - rightPadding - 6.f - 32.f : leftPadding + 6.f;
        TintedCompositorButton button = mStripLayoutHelper.getTabSearchButton();
        assertEquals(expectedDrawX, button.getDrawX(), EPSILON);

        RectF touchTarget = new RectF();
        button.getTouchTarget(touchTarget);
        assertEquals(
                new RectF(expectedDrawX, topPadding + 2.f, expectedDrawX + 32.f, topPadding + 34.f),
                touchTarget);
        assertEquals(28.f, mStripLayoutHelper.getReservedStartMarginForTesting(), EPSILON);
        assertEquals(
                46.f,
                rtl
                        ? mStripLayoutHelper.getRightFadeOpaqueWidth()
                        : mStripLayoutHelper.getLeftFadeOpaqueWidth(),
                EPSILON);

        RectF firstTabTarget =
                mStripLayoutHelper.getStripLayoutTabsForTesting()[0].getTouchTargetBounds();
        if (rtl) {
            assertEquals(touchTarget.left - 6.f, firstTabTarget.right, EPSILON);
        } else {
            assertEquals(touchTarget.right + 6.f, firstTabTarget.left, EPSILON);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButtonSizingAndTouchTarget_Tablet_WithPadding() {
        initializeTest(
                /* rtl= */ false, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 5);
        float leftPadding = 10.f;
        float topPadding = 12.f;
        // As in StripLayoutHelperManager, the height is the scrollable strip's, excluding the top
        // padding.
        mStripLayoutHelper.onSizeChanged(
                STRIP_WIDTH,
                STRIP_HEIGHT,
                /* orientationChanged= */ false,
                TIMESTAMP,
                leftPadding,
                /* rightPadding= */ 0.f,
                topPadding);

        TintedCompositorButton button = mStripLayoutHelper.getTabSearchButton();
        assertEquals(leftPadding + 4.f, button.getDrawX(), EPSILON);

        RectF touchTarget = new RectF();
        button.getTouchTarget(touchTarget);
        assertEquals(leftPadding, touchTarget.left, EPSILON);
        assertEquals(topPadding, touchTarget.top, EPSILON);
        assertEquals(leftPadding + 48.f, touchTarget.right, EPSILON);
        assertEquals(topPadding + 40.f, touchTarget.bottom, EPSILON);
    }

    @Test
    public void testCloseButtonHoverHighlightProperties() {
        // Setup
        initializeTest(/* tabIndex= */ 2);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        TintedCompositorButton closeButton = tabs[0].getCloseButton();

        // Verify close button hover highlight resource id.
        assertEquals(
                "Close button hover highlight is not as expected",
                R.drawable.tab_close_button_bg_24dp,
                tabs[0].getCloseButton().getBackgroundResourceId());

        // Verify the non-hover background tint for the close button. It should always be
        // transparent, as no background should be applied when it is not being hovered over.
        assertEquals(
                "Close button non-hover background tint is not as expected",
                Color.TRANSPARENT,
                closeButton.getBackgroundTint());

        // Verify close button hover highlight default tint.
        closeButton.setHovered(true);

        int defaultCloseButtonHoverBackgroundTint =
                mActivity.getColor(R.color.tab_strip_button_bg_hover_tint);
        assertEquals(
                "Close button hover highlight default tint is not as expected",
                defaultCloseButtonHoverBackgroundTint,
                closeButton.getBackgroundTint());

        // Verify close button hover highlight pressed tint.
        closeButton.setHovered(false);
        closeButton.setPressed(true, true);
        int pressedCloseButtonHoverBackgroundTint =
                mActivity.getColor(R.color.tab_strip_button_bg_peripheral_pressed_tint);
        assertEquals(
                "Close button hover highlight pressed tint is not as expected",
                pressedCloseButtonHoverBackgroundTint,
                closeButton.getBackgroundTint());
    }

    @Test
    public void testCloseButtonHoverHighlightProperties_Incognito() {
        // Setup
        initializeTest(
                /* rtl= */ false, /* incognito= */ true, /* tabIndex= */ 2, /* numTabs= */ 5);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        TintedCompositorButton closeButton = tabs[0].getCloseButton();

        // Verify close button incognito hover highlight default tint.
        closeButton.setHovered(true);
        int defaultNtbHoverBackgroundIncognitoTint =
                mActivity.getColor(R.color.tab_strip_button_bg_incognito_hover_tint);
        assertEquals(
                "Close button hover highlight default tint is not as expected",
                defaultNtbHoverBackgroundIncognitoTint,
                closeButton.getBackgroundTint());

        // Verify close button incognito hover highlight pressed tint.
        closeButton.setHovered(false);
        closeButton.setPressed(true, true);
        int hoverBackgroundPressedIncognitoColor =
                mActivity.getColor(R.color.tab_strip_button_bg_incognito_peripheral_pressed_tint);
        assertEquals(
                "Close button hover highlight pressed tint is not as expected",
                hoverBackgroundPressedIncognitoColor,
                closeButton.getBackgroundTint());
    }

    @Test
    public void testCloseButtonHoverEnter() {
        // Setup
        initializeTest(/* tabIndex= */ 2);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        StripLayoutTab tab = spy(tabs[0]);
        TintedCompositorButton closeButton =
                new TintedCompositorButton(
                        mContext,
                        false,
                        ButtonType.TAB_CLOSE,
                        tab,
                        24.f,
                        24.f,
                        mTooltipHandler,
                        mClickHandler,
                        mKeyboardFocusHandler,
                        R.drawable.ic_tab_close_tabstrip_24dp,
                        R.drawable.tab_close_button_bg_24dp,
                        0f);
        closeButton.setOpacity(1.f);
        int x = (int) closeButton.getDrawX();
        int y = (int) closeButton.getDrawY();
        mStripLayoutHelper.setTabAtPositionForTesting(tab);
        tab.setCloseButtonForTesting(closeButton);
        tab.setShowingCloseButtonForTesting(true);

        // Verify close button is hovered on.
        mStripLayoutHelper.onHoverEnter(
                x + 1, y + 1,
                false); // mouse position within close button range(24dp width + 12dp click slop)
        assertTrue("Close button should be hovered", tab.isCloseHovered());

        // Verify close button is NOT hovered on.
        mStripLayoutHelper.onHoverEnter(
                x + 37, y,
                false); // mouse position out of close button range(24dp width + 12dp click slop).
        assertFalse("Close button should NOT be hovered on", tab.isCloseHovered());
    }

    @Test
    public void testCloseButtonHoverOnDown() {
        // Setup
        initializeTest(/* tabIndex= */ 2);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        mStripLayoutHelper.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);
        TintedCompositorButton closeButton =
                mStripLayoutHelper.getStripLayoutTabsForTesting()[0].getCloseButton();
        float x = closeButton.getDrawX();
        float y = closeButton.getDrawY();

        // Verify close button is in pressed state, not hover state, when clicked from mouse.
        mStripLayoutHelper.onDown(x + 1, y + 1, 1);
        assertFalse("Close button should not be hovered", closeButton.isHovered());
        assertTrue("Close button should be pressed from mouse", closeButton.isPressedFromMouse());

        // Verify close button is not in hover state or press state when long-pressed.
        mStripLayoutHelper.onLongPress(x + 1, y + 1);
        assertFalse("Close button should NOT be hovered", closeButton.isHovered());
        assertFalse("Close button should NOT be pressed", closeButton.isPressed());
    }

    @Test
    public void testCloseButtonProperties_OnDesktop_MinTabWidth() {
        doTestCloseButtonProperties_OnDesktop_MinTabWidth(/* rtl= */ false);
    }

    @Test
    public void testCloseButtonProperties_OnDesktop_MinTabWidth_Rtl() {
        doTestCloseButtonProperties_OnDesktop_MinTabWidth(/* rtl= */ true);
    }

    private void doTestCloseButtonProperties_OnDesktop_MinTabWidth(boolean rtl) {
        DeviceInfo.setIsDesktopForTesting(true);
        mActivity.getTheme().applyStyle(R.style.ThemeOverlay_BrowserUI_DesktopDensity, true);
        mActivity
                .getTheme()
                .applyStyle(R.style.ThemeOverlay_BrowserUI_DesktopDensity_TabStrip, true);
        initializeTest(rtl, /* incognito= */ false, /* tabIndex= */ 1, /* numTabs= */ 5);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        StripLayoutTab tab = tabs[0];

        // Set tab width to minimum width on Desktop (68dp)
        float minTabWidth = 68f;
        tab.setWidth(minTabWidth);

        // Force layout update to compute the close button state and position
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        TintedCompositorButton closeButton = tab.getCloseButton();

        // On desktop, close button size is 20dp x 20dp
        float closeButtonWidth = closeButton.getWidth();
        float closeButtonHeight = closeButton.getHeight();
        assertEquals(
                "Close button width on desktop should be 20dp", 20f, closeButtonWidth, EPSILON);
        assertEquals(
                "Close button height on desktop should be 20dp", 20f, closeButtonHeight, EPSILON);

        // Close button padding should be 5dp on desktop
        assertEquals(
                "Close button padding on desktop should be 5dp",
                5f,
                StripLayoutTab.getCloseButtonPadding(),
                EPSILON);

        // Close button should be centered horizontally inside the 68dp-wide tab (in both LTR and
        // RTL): Expected X-offset = (68 - 20) / 2 = 24dp (relative to tab draw X)
        float relativeCloseX = closeButton.getDrawX() - tab.getDrawX();
        assertEquals(
                "Close button should be horizontally centered" + (rtl ? " in RTL" : ""),
                24f,
                relativeCloseX,
                EPSILON);

        // Expected Y-offset = CLOSE_BUTTON_OFFSET_Y_DESKTOP_DP = 9dp (relative to tab draw Y)
        float relativeCloseY = closeButton.getDrawY() - tab.getDrawY();
        assertEquals(
                "Close button vertical offset on desktop should be 9dp",
                9f,
                relativeCloseY,
                EPSILON);
    }

    @Test
    public void testScrollOffset_OnResume_StartOnLeft_SelectedRightmostTab() {
        // Arrange: Initialize tabs with tenth tab selected and MSB visible (long fade).
        initializeTest(
                /* rtl= */ false, /* incognito= */ true, /* tabIndex= */ 9, /* numTabs= */ 12);
        mStripLayoutHelper.setIsFirstLayoutPassForTesting(false);
        float scrollOffsetBefore = mStripLayoutHelper.getScrollOffset();
        StripLayoutTab selectedTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[9];

        // Set screen width to 800dp and scroll selected tab to view.
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        mStripLayoutHelper.scrollTabToView(TIMESTAMP, false);
        // Complete animations
        mStripLayoutHelper.finishScrollForTesting();

        // optimalEndDelta =
        // stripWidth(800) - PADDING_RIGHT(20) - rightFade(136) - selectedTab.idealX -
        // mCachedTabWidth(108)
        // expectedOffset = scrollOffsetBefore + optimalEndDelta
        float expectedOffset =
                scrollOffsetBefore
                        + STRIP_WIDTH
                        - PADDING_RIGHT
                        - mStripLayoutHelper.getRightFadeWidthForTesting()
                        - selectedTab.getIdealX()
                        - 108;
        assertEquals(expectedOffset, mStripLayoutHelper.getScrollOffset(), EPSILON);
    }

    @Test
    public void testScrollOffset_OnResume_StartOnLeft_NoModelSelBtn_SelectedRightmostTab() {
        // Arrange: Initialize tabs with tenth tab selected and MSB not visible (medium fade).
        initializeTest(/* tabIndex= */ 9, /* numTabs= */ 12);
        mStripLayoutHelper.setIsFirstLayoutPassForTesting(false);
        float scrollOffsetBefore = mStripLayoutHelper.getScrollOffset();
        StripLayoutTab selectedTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[9];

        // Set screen width to 800dp and scroll selected tab to view.
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        mStripLayoutHelper.scrollTabToView(TIMESTAMP, false);
        // Complete scroll to update offset.
        mStripLayoutHelper.finishScrollForTesting();

        // optimalEndDelta =
        // stripWidth(800) - PADDING_RIGHT(20) - rightFade(72) - selectedTab.idealX -
        // mCachedTabWidth(108)
        // expectedOffset = scrollOffsetBefore + optimalEndDelta
        float expectedOffset =
                scrollOffsetBefore
                        + STRIP_WIDTH
                        - PADDING_RIGHT
                        - mStripLayoutHelper.getRightFadeWidthForTesting()
                        - selectedTab.getIdealX()
                        - 108;
        assertEquals(expectedOffset, mStripLayoutHelper.getScrollOffset(), EPSILON);
    }

    @Test
    public void testScrollOffset_OnResume_StartOnRight_SelectedLeftmostTab() {
        // Arrange: Initialize tabs with first tab selected.
        initializeTest(
                /* rtl= */ false, /* incognito= */ true, /* tabIndex= */ 0, /* numTabs= */ 10);

        // Set screen width to 800dp and scroll selected tab to view.
        resizeStrip(STRIP_WIDTH);
        mStripLayoutHelper.scrollTabToView(TIMESTAMP, false);

        // optimalStart = leftFade(60) + leftPadding(10) - (index(0) * tabWidth(108-28))
        int expectedFinalX = 70;
        assertEquals(expectedFinalX, mStripLayoutHelper.getScrollerForTesting().getFinalX());
    }

    @Test
    public void testScrollOffset_OnOrientationChange_SelectedTabVisible() {
        // Arrange: Initialize tabs with last tab selected.
        initializeTest(/* tabIndex= */ 9, /* numTabs= */ 10);
        StripLayoutTab[] tabs = getMockedStripLayoutTabs(TAB_WIDTH_SMALL, 150.f, 10);
        when(tabs[9].isVisible()).thenReturn(true);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);
        StripLayoutTab selectedTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[9];

        // Set screen width to 1200 to start.
        resizeStrip(STRIP_WIDTH_LANDSCAPE);

        // Assert: finalX value before orientation change.
        int initialFinalX = 0;
        assertEquals(initialFinalX, mStripLayoutHelper.getScrollerForTesting().getFinalX());

        // Act: change orientation.
        // drawX: tabWidth(108-28) * 9
        when(tabs[9].getDrawX()).thenReturn(720.f);
        when(tabs[9].getIdealX()).thenReturn(720.f);
        mStripLayoutHelper.onSizeChanged(
                STRIP_WIDTH, STRIP_HEIGHT, true, TIMESTAMP, PADDING_LEFT, PADDING_RIGHT, 0f);

        // Assert: finalX value after orientation change.
        // stripWidth(800) - PADDING_RIGHT(20) - rightFade(72) - selectedTab.idealX -
        // mCachedTabWidth(108)
        float expectedFinalX =
                STRIP_WIDTH
                        - PADDING_RIGHT
                        - mStripLayoutHelper.getRightFadeWidthForTesting()
                        - selectedTab.getIdealX()
                        - 108;
        assertEquals(
                expectedFinalX, mStripLayoutHelper.getScrollerForTesting().getFinalX(), EPSILON);
    }

    @Test
    public void testScrollOffset_OnOrientationChange_SelectedTabNotVisible() {
        // Arrange: Initialize tabs with last tab selected.
        initializeTest(/* tabIndex= */ 9, /* numTabs= */ 10);
        StripLayoutTab[] tabs = getMockedStripLayoutTabs(TAB_WIDTH_MEDIUM, 150.f, 10);
        when(tabs[9].isVisible()).thenReturn(false);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);

        // Set screen width to 1200 to start
        resizeStrip(STRIP_WIDTH_LANDSCAPE);

        // Assert: finalX value before orientation change.
        int initialFinalX = 0;
        assertEquals(initialFinalX, mStripLayoutHelper.getScrollerForTesting().getFinalX());

        // Act: change orientation.
        when(tabs[9].getDrawX()).thenReturn(-1.f);
        mStripLayoutHelper.onSizeChanged(
                STRIP_WIDTH, STRIP_HEIGHT, true, TIMESTAMP, PADDING_LEFT, PADDING_RIGHT, 0f);

        // Assert: finalX value remains the same on orientation change.
        assertEquals(initialFinalX, mStripLayoutHelper.getScrollerForTesting().getFinalX());
    }

    @Test
    public void testTabSelected_AfterTabClose_SkipsAutoScroll() {
        initializeTest(
                /* rtl= */ false, /* incognito= */ true, /* tabIndex= */ 3, /* numTabs= */ 5);
        StripLayoutTab[] tabs = getMockedStripLayoutTabs(TAB_WIDTH_MEDIUM);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);
        // Set initial scroller position to 1000.
        mStripLayoutHelper.getScrollerForTesting().setFinalX(1000);

        // Act: close a non selected tab.
        mStripLayoutHelper.handleCloseButtonClick(
                tabs[1], MotionEventUtils.MOTION_EVENT_BUTTON_NONE);

        // Assert: scroller position is not modified.
        assertEquals(1000, mStripLayoutHelper.getScrollerForTesting().getFinalX());
    }

    @Test
    public void testTabSelected_AfterSelectedTabClose_SkipsAutoScroll() {
        initializeTest(
                /* rtl= */ false, /* incognito= */ true, /* tabIndex= */ 3, /* numTabs= */ 5);
        StripLayoutTab[] tabs = getMockedStripLayoutTabs(TAB_WIDTH_MEDIUM);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);
        // Set initial scroller position to 1000.
        mStripLayoutHelper.getScrollerForTesting().setFinalX(1000);

        // Act: close the selected tab.
        mStripLayoutHelper.handleCloseButtonClick(
                tabs[3], MotionEventUtils.MOTION_EVENT_BUTTON_NONE);

        // Assert: scroller position is not modified.
        assertEquals(1000, mStripLayoutHelper.getScrollerForTesting().getFinalX());
    }

    @Test
    public void testScroll_onKeyboardFocus() {
        // Arrange: Initialize tabs with last tab selected.
        initializeTest(
                /* rtl= */ false, /* incognito= */ true, /* tabIndex= */ 11, /* numTabs= */ 12);

        // Set screen width to 800dp and scroll selected tab to view.
        resizeStrip(STRIP_WIDTH);
        StripLayoutTab tabToFocus = mStripLayoutHelper.getStripLayoutTabsForTesting()[0];

        // Set keyboard focus state of the last tab, as if we focus looped around.
        tabToFocus.setKeyboardFocused(true);

        // Complete animations.
        mStripLayoutHelper.finishScrollForTesting();

        assertEquals(0.0, mStripLayoutHelper.getScrollOffset(), EPSILON);
    }

    @Test
    public void testTabCreated_Animation() {
        // Initialize with default amount of tabs. Clear any animations.
        initializeTest(/* tabIndex= */ 3);
        mStripLayoutHelper.finishAnimationsAndPushTabUpdates();
        assertNull(
                "Animation should not be running.",
                mStripLayoutHelper.getRunningAnimatorForTesting());

        // Act: Create new tab in model and trigger update in tab strip.
        mModel.addTab("new tab");
        mStripLayoutHelper.tabCreated(TIMESTAMP, 5, true, false, false);

        // Assert: Animation is running.
        assertNotNull(
                "Animation should running.", mStripLayoutHelper.getRunningAnimatorForTesting());
    }

    @Test
    public void testTabCreated_RestoredTab_SkipsAutoscroll() {
        initializeTest(
                /* rtl= */ false, /* incognito= */ true, /* tabIndex= */ 3, /* numTabs= */ 5);
        StripLayoutTab[] tabs = getMockedStripLayoutTabs(TAB_WIDTH_MEDIUM);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);
        resizeStrip(STRIP_WIDTH);
        // Set initial scroller position to 1200.
        mStripLayoutHelper.getScrollerForTesting().setFinalX((int) STRIP_WIDTH_LANDSCAPE);

        // Act: Tab was restored after undoing a tab closure.
        boolean closureCancelled = true;
        mModel.addTab("new tab");
        mStripLayoutHelper.tabCreated(TIMESTAMP, 5, false, closureCancelled, false);

        // Assert: scroller position is not modified.
        assertEquals(1200, mStripLayoutHelper.getScrollerForTesting().getFinalX());
    }

    @Test
    public void testTabCreated_NonRestoredTab_Autoscrolls() {
        testTabCreated_NonRestoredTab_Autoscrolls(/* isRtl= */ false);
    }

    @Test
    public void testTabCreated_NonRestoredTab_Autoscrolls_Rtl() {
        testTabCreated_NonRestoredTab_Autoscrolls(/* isRtl= */ true);
    }

    private void testTabCreated_NonRestoredTab_Autoscrolls(boolean isRtl) {
        initializeTest(isRtl, /* incognito= */ true, /* tabIndex= */ 3, /* numTabs= */ 5);
        StripLayoutTab[] tabs = getMockedStripLayoutTabs(TAB_WIDTH_MEDIUM);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);
        resizeStrip(STRIP_WIDTH);
        // Set initial scroller position to 1200.
        mStripLayoutHelper.getScrollerForTesting().setFinalX((int) STRIP_WIDTH_LANDSCAPE);

        // Act: Tab was not restored after undoing a tab closure.
        boolean closureCancelled = false;
        mModel.addTab("new tab");
        mStripLayoutHelper.tabCreated(TIMESTAMP, 5, false, closureCancelled, false);

        // Assert: scroller position is modified.
        assertNotEquals(1200, mStripLayoutHelper.getScrollerForTesting().getFinalX());
    }

    @Test
    public void testTabCreated_BringSelectedTabToVisibleArea_StartupRestoredUnselectedTab() {
        testTabCreated_BringSelectedTabToVisibleArea_StartupRestoredUnselectedTab(
                /* isRtl= */ false);
    }

    @Test
    public void testTabCreated_BringSelectedTabToVisibleArea_StartupRestoredUnselectedTab_Rtl() {
        testTabCreated_BringSelectedTabToVisibleArea_StartupRestoredUnselectedTab(
                /* isRtl= */ true);
    }

    private void testTabCreated_BringSelectedTabToVisibleArea_StartupRestoredUnselectedTab(
            boolean isRtl) {
        // Setup:
        int selectedTabIndex = 1;
        initializeTest(isRtl, /* incognito= */ false, selectedTabIndex, /* numTabs= */ 11);
        resizeStrip(STRIP_WIDTH);

        // Set initial scroller position to -500 under ScrollDelegate's dynamic coordinate system
        // (not the static window coordinate system), which means:
        // * For LTR layouts: scroll the tab strip to the left by 500dp.
        // * For RTL layouts: scroll the tab strip to the right by 500dp.
        // In both cases, the selected tab (selectedTabIndex) should not be visible, which means:
        // * For LTR layouts: the selected tab's ideal X is to the left of the window's left edge.
        // * For RTL layouts: the selected tab's ideal X is to the right of the window's right edge.
        mStripLayoutHelper.setScrollOffsetForTesting(-500);
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // mStripLayoutHelper.getScrollOffset() returns a vector under ScrollDelegate's dynamic
        // coordinate system, so we need to convert it to the static window coordinate system for
        // consistency in the test.
        float scrollOffsetBefore =
                MathUtils.flipSignIf(mStripLayoutHelper.getScrollOffset(), isRtl);
        StripLayoutTab selectedTab =
                mStripLayoutHelper.getStripLayoutTabsForTesting()[selectedTabIndex];

        // Act: Tab was restored during startup.
        mModel.addTab("new tab");
        mStripLayoutHelper.tabCreated(
                TIMESTAMP, 12, /* selected= */ false, false, /* onStartup= */ true);

        // Assert: We don't scroll to the newly created tab because the selected tab is not visible,
        // so we should scroll to the selected tab.
        // First, calculate the expected scroll offset under the static window coordinate system.
        float expectedScrollOffset;
        if (isRtl) {
            // Width reserved on the right side of the window.
            float reservedWidthRight =
                    PADDING_RIGHT + mStripLayoutHelper.getRightFadeWidthForTesting();

            // The setup moved the selected tab beyond the window's right edge. To make the tab
            // visible, we should scroll the tab strip to the left, i.e., "scrollDelta" below should
            // be negative.
            float expectedTabX = STRIP_WIDTH - reservedWidthRight - selectedTab.getWidth();
            float scrollDelta = expectedTabX - selectedTab.getIdealX();
            expectedScrollOffset = scrollOffsetBefore + scrollDelta;
        } else {
            // Width reserved on the left side of the window.
            // This is also the expected X position for the tab to be visible.
            float reservedWidthLeft =
                    PADDING_LEFT + mStripLayoutHelper.getLeftFadeWidthForTesting();

            // The setup moved the selected tab beyond the window's left edge. To make the tab
            // visible, we should scroll the tab to the right, i.e., "scrollDelta" below should be
            // positive.
            float scrollDelta = reservedWidthLeft - selectedTab.getIdealX();
            expectedScrollOffset = scrollOffsetBefore + scrollDelta;
        }

        // mStripLayoutHelper.getScrollOffset() returns a vector under ScrollDelegate's dynamic
        // coordinate system, so we need to convert it to the static window coordinate system for
        // consistency in the test.
        float actualScrollOffset =
                MathUtils.flipSignIf(mStripLayoutHelper.getScrollOffset(), isRtl);
        assertEquals(
                "We should scroll to the selected tab",
                expectedScrollOffset,
                actualScrollOffset,
                EPSILON);
    }

    @Test
    public void testTabCreated_SelectedNewTab_Autoscrolls_Rtl() {
        initializeTest(
                /* rtl= */ true, /* incognito= */ false, /* tabIndex= */ 9, /* numTabs= */ 10);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        mStripLayoutHelper.finishAnimationsAndPushTabUpdates();
        mStripLayoutHelper.finishScrollForTesting();
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Create a new selected tab at the end of the full strip in RTL.
        mModel.addTab("new tab");
        int newTabId = mModel.getTabAt(10).getId();
        mModel.setIndex(10);
        mStripLayoutHelper.tabCreated(
                TIMESTAMP,
                newTabId,
                /* selected= */ true,
                /* closureCancelled= */ false,
                /* onStartup= */ false);
        mStripLayoutHelper.finishAnimationsAndPushTabUpdates();
        mStripLayoutHelper.finishScrollForTesting();
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        StripLayoutTab newStripTab = mStripLayoutHelper.findTabById(newTabId);
        assertEquals(
                "We should scroll to the new selected tab at the end of the strip in RTL.",
                mStripLayoutHelper.getScrollOffsetLimitForTesting(),
                mStripLayoutHelper.getScrollOffset(),
                EPSILON);
        assertTrue("New selected tab in RTL should be visible.", newStripTab.isVisible());
    }

    @Test
    public void testTabClosureCancelled_SelectsTab() {
        initializeTest(/* tabIndex= */ 1);

        // Fake cancelling a tab closure for a previously selected tab.
        mModel.addTab("Closure-cancelled tab");
        mModel.setIndex(5);
        mStripLayoutHelper.tabClosureCancelled(TIMESTAMP, /* id= */ 5);

        // Verify the closure-cancelled tab is selected.
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertTrue("Expected the closure-cancelled tab to be activated.", tabs[5].getIsActivated());
    }

    @Test
    public void testTabMoved() {
        initializeTest(/* tabIndex= */ 0);

        // Initial order: [0, 1, 2, 3, 4].
        // 1. Move tab 1 rightward by 1 position (1 -> 2). Expected order: [0, 2, 1, 3, 4].
        mStripLayoutHelper.tabMoved(/* id= */ 1, /* oldIndex= */ 1, /* newIndex= */ 2);
        assertStripTabIds(0, 2, 1, 3, 4);

        // 2. Move tab 2 rightward by multiple positions (1 -> 4). Expected order: [0, 1, 3, 4, 2].
        mStripLayoutHelper.tabMoved(/* id= */ 2, /* oldIndex= */ 1, /* newIndex= */ 4);
        assertStripTabIds(0, 1, 3, 4, 2);

        // 3. Move tab 4 leftward by 1 position (3 -> 2). Expected order: [0, 1, 4, 3, 2].
        mStripLayoutHelper.tabMoved(/* id= */ 4, /* oldIndex= */ 3, /* newIndex= */ 2);
        assertStripTabIds(0, 1, 4, 3, 2);

        // 4. Move tab 2 leftward by multiple positions (4 -> 0). Expected order: [2, 0, 1, 4, 3].
        mStripLayoutHelper.tabMoved(/* id= */ 2, /* oldIndex= */ 4, /* newIndex= */ 0);
        assertStripTabIds(2, 0, 1, 4, 3);
    }

    private void assertStripTabIds(int... expectedTabIds) {
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertEquals("Unexpected number of strip tabs.", expectedTabIds.length, tabs.length);
        for (int i = 0; i < expectedTabIds.length; i++) {
            assertEquals(
                    "Unexpected tab ID at index " + i + ".", expectedTabIds[i], tabs[i].getTabId());
        }
    }

    @Test
    public void testOnDown_OnNewTabButton() {
        // Initialize.
        initializeTest(/* tabIndex= */ 0);

        // Set new tab button location and dimensions.
        mStripLayoutHelper.getNewTabButton().setDrawX(NEW_TAB_BTN_X);
        mStripLayoutHelper.getNewTabButton().setDrawY(NEW_TAB_BTN_Y);
        mStripLayoutHelper.getNewTabButton().setWidth(NEW_TAB_BTN_WIDTH);
        mStripLayoutHelper.getNewTabButton().setHeight(NEW_TAB_BTN_HEIGHT);

        // Press down on new tab button.
        // CenterX = getX() + (getWidth() / 2) = 700 + (100 / 2) = 750
        // CenterY = getY() + (getHeight() / 2) = 1400 + (100 / 2) = 1450
        mStripLayoutHelper.onDown(750f, 1450f, 0);

        // Verify.
        assertTrue(
                "New tab button should be pressed.",
                mStripLayoutHelper.getNewTabButton().isPressed());
        assertFalse(
                "Should not start reorder mode when pressing down on new tab button.",
                mStripLayoutHelper.getInReorderModeForTesting());
    }

    @Test
    public void testOnDown_OnTab() {
        // Initialize.
        StripLayoutTab[] tabs = initializeTestWithMockedTabs();

        // Press down on second tab.
        when(tabs[1].checkCloseHitTest(anyFloat(), anyFloat())).thenReturn(false);
        mStripLayoutHelper.setTabAtPositionForTesting(tabs[1]);
        mStripLayoutHelper.onDown(150f, 0f, 0);

        // Verify.
        assertFalse(
                "New tab button should not be pressed.",
                mStripLayoutHelper.getNewTabButton().isPressed());
        assertNull(
                "No tab was clicked by mouse.",
                mStripLayoutHelper.getDelayedReorderViewForTesting());
        assertFalse(
                "Should not start reorder mode when pressing down on tab without mouse.",
                mStripLayoutHelper.getInReorderModeForTesting());
        verify(tabs[1], never()).setClosePressed(anyBoolean(), anyInt());
    }

    @Test
    public void testOnDownAndDrag_OnTab_WithMouse() {
        // Initialize.
        StripLayoutTab[] tabs = initializeTestWithMockedTabs();

        // Press down on second tab with mouse followed by drag.
        when(tabs[1].checkCloseHitTest(anyFloat(), anyFloat())).thenReturn(false);
        mStripLayoutHelper.setTabAtPositionForTesting(tabs[1]);
        mStripLayoutHelper.onDown(DRAG_START_POINT.x, 0, MotionEvent.BUTTON_PRIMARY);
        mStripLayoutHelper.drag(DRAG_START_POINT.x, DRAG_START_POINT.y, 30f);

        // Verify.
        assertEquals(
                "Second tab should be interacting tab.",
                tabs[1],
                mStripLayoutHelper.getInteractingTabForTesting());
        assertTrue(
                "Should start reorder mode when dragging on pressed on tab with mouse.",
                mStripLayoutHelper.getInReorderModeForTesting());
        verify(mTabStripDragHandler)
                .startTabDragAction(
                        mControlContainer,
                        mModel.getTabAt(1),
                        DRAG_START_POINT,
                        tabs[1].getDrawX(),
                        tabs[1].getWidth());
    }

    @Test
    public void testOnDown_OnTabCloseButton() {
        // Initialize.
        StripLayoutTab[] tabs = initializeTestWithMockedTabs();

        // Press down on second tab's close button.
        when(tabs[1].checkCloseHitTest(anyFloat(), anyFloat())).thenReturn(true);
        mStripLayoutHelper.setTabAtPositionForTesting(tabs[1]);
        mStripLayoutHelper.onDown(150f, 0f, 0);

        // Verify.
        assertFalse(
                "New tab button should not be pressed.",
                mStripLayoutHelper.getNewTabButton().isPressed());
        assertNull(
                "No tab was clicked by mouse.",
                mStripLayoutHelper.getDelayedReorderViewForTesting());
        assertFalse(
                "Should not start reorder mode from close button.",
                mStripLayoutHelper.getInReorderModeForTesting());
        verify(tabs[1]).setClosePressed(eq(true), eq(0));
    }

    @Test
    public void testOnDown_OnTabCloseButton_WithMouse() {
        // Initialize.
        StripLayoutTab[] tabs = initializeTestWithMockedTabs();

        // Press down on second tab's close button with mouse.
        when(tabs[1].checkCloseHitTest(anyFloat(), anyFloat())).thenReturn(true);
        mStripLayoutHelper.setTabAtPositionForTesting(tabs[1]);
        mStripLayoutHelper.onDown(150f, 0f, MotionEvent.BUTTON_PRIMARY);

        // Verify.
        assertFalse(
                "New tab button should not be pressed.",
                mStripLayoutHelper.getNewTabButton().isPressed());
        assertNull(
                "No tab was clicked by mouse.",
                mStripLayoutHelper.getDelayedReorderViewForTesting());
        assertFalse(
                "Should not start reorder mode from close button.",
                mStripLayoutHelper.getInReorderModeForTesting());
        verify(tabs[1]).setClosePressed(eq(true), eq(MotionEvent.BUTTON_PRIMARY));
    }

    @Test
    public void testOnLongPress_ResetsCloseButtonPressedState() {
        // Initialize.
        StripLayoutTab[] tabs = initializeTestWithMockedTabs();

        // Press down on second tab's close button with mouse.
        when(tabs[1].checkCloseHitTest(anyFloat(), anyFloat())).thenReturn(true);
        when(tabs[1].getClosePressed()).thenReturn(true);
        mStripLayoutHelper.setTabAtPositionForTesting(tabs[1]);
        mStripLayoutHelper.onDown(150f, 0f, MotionEvent.BUTTON_PRIMARY);

        // Verify it is pressed.
        verify(tabs[1]).setClosePressed(eq(true), eq(MotionEvent.BUTTON_PRIMARY));

        // Long press.
        mStripLayoutHelper.onLongPress(150f, 0f);

        // Verify it is reset.
        verify(tabs[1]).setClosePressed(eq(false), eq(MotionEventUtils.MOTION_EVENT_BUTTON_NONE));
    }

    @Test
    public void testOnUpOrCancel_ResetsCloseButtonPressedState() {
        // Initialize.
        StripLayoutTab[] tabs = initializeTestWithMockedTabs();

        // Press down on second tab's close button with mouse.
        when(tabs[1].checkCloseHitTest(anyFloat(), anyFloat())).thenReturn(true);
        when(tabs[1].getClosePressed()).thenReturn(true);
        mStripLayoutHelper.setTabAtPositionForTesting(tabs[1]);
        mStripLayoutHelper.onDown(150f, 0f, MotionEvent.BUTTON_PRIMARY);

        // Verify it is pressed.
        verify(tabs[1]).setClosePressed(eq(true), eq(MotionEvent.BUTTON_PRIMARY));

        // Release.
        mStripLayoutHelper.onUpOrCancel(TIMESTAMP);

        // Verify it is reset.
        verify(tabs[1]).setClosePressed(eq(false), eq(MotionEventUtils.MOTION_EVENT_BUTTON_NONE));
    }

    @Test
    public void testOnUpOrCancel_OnNewTabButton_RecordsUserAction() {
        mUserActionTester = new UserActionTester();
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.getNewTabButton().setPressed(true, /* fromMousePrimaryButton= */ false);

        mStripLayoutHelper.onUpOrCancel(TIMESTAMP);

        assertFalse(mStripLayoutHelper.getNewTabButton().isPressed());
        verify(mTabCreator).launchNtp(anyInt());
        assertEquals(1, mUserActionTester.getActionCount("MobileToolbarNewTab"));
    }

    @Test
    public void testOnDown_WhileScrolling() {
        // Initialize and assert scroller is finished.
        StripLayoutTab[] tabs = initializeTestWithMockedTabs();
        assertTrue(
                "Scroller should be finished right after initializing.",
                mStripLayoutHelper.getScrollerForTesting().isFinished());

        // Start scroll and assert scroller is not finished.
        mStripLayoutHelper.getScrollerForTesting().startScroll(0, 0, 0, 0, TIMESTAMP, 1000);
        assertFalse(
                "Scroller should not be finished after starting scroll.",
                mStripLayoutHelper.getScrollerForTesting().isFinished());

        // Press down on second tab and assert scroller is finished.
        mStripLayoutHelper.setTabAtPositionForTesting(tabs[1]);
        mStripLayoutHelper.onDown(150f, 0f, 0);
        assertFalse(
                "New tab button should not be pressed.",
                mStripLayoutHelper.getNewTabButton().isPressed());
        assertFalse(
                "Should not start reorder mode when pressing down down on strip to stop scroll.",
                mStripLayoutHelper.getInReorderModeForTesting());
        assertTrue(
                "Scroller should be force finished after pressing down on strip.",
                mStripLayoutHelper.getScrollerForTesting().isFinished());
    }

    @Test
    public void testOnLongPress_OnTab_StartReorder() {
        // Setup
        var tabs = initializeTestWithMockedTabs();
        setupForIndividualTabContextMenu();
        mStripLayoutHelper.setReorderDelegateForTesting(mReorderDelegate);
        mStripLayoutHelper.onTabStateInitialized();
        float dragDistance = 40f; // Greater than INITIATE_REORDER_DRAG_THRESHOLD

        // Act
        onLongPress_OnTab(tabs);

        mStripLayoutHelper.drag(LONG_PRESS_X + dragDistance, LONG_PRESS_Y, dragDistance);

        // Verify we start reorder mode.
        verify(mReorderDelegate)
                .startReorderMode(
                        any(),
                        any(),
                        any(),
                        eq(mStripLayoutHelper.getTabAtPosition(LONG_PRESS_X)),
                        eq(new PointF(LONG_PRESS_X, LONG_PRESS_Y)),
                        eq(ReorderType.START_DRAG_DROP));
    }

    @Test
    public void testOnLongPress_OnTab_NoReorder() {
        // Setup
        var tabs = initializeTestWithMockedTabs();
        mStripLayoutHelper.setReorderDelegateForTesting(mReorderDelegate);
        mStripLayoutHelper.onTabStateInitialized();
        setupForIndividualTabContextMenu();

        // Act
        onLongPress_OnTab(tabs);

        // Verify we start reorder mode.
        verify(mReorderDelegate, never())
                .startReorderMode(any(), any(), any(), any(), any(), anyInt());
    }

    /**
     * Starts a within-strip reorder on the tab at {@code index} and returns the view that the
     * {@link ReorderDelegate} was actually asked to reorder, which is not necessarily the tab that
     * was dragged. {@code mReorderDelegate} must already be installed via {@code
     * setReorderDelegateForTesting}.
     */
    private StripLayoutView startReorderAtIndexAndCaptureInteractingView(int index) {
        mStripLayoutHelper.startReorderModeAtIndexForTesting(index);

        verify(mReorderDelegate)
                .startReorderMode(
                        any(),
                        any(),
                        any(),
                        mStripLayoutViewCaptor.capture(),
                        any(),
                        eq(ReorderType.DRAG_WITHIN_STRIP));
        return mStripLayoutViewCaptor.getValue();
    }

    @Test
    public void testStartReorder_LastTabInGroup_ReordersGroupInstead() {
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.setReorderDelegateForTesting(mReorderDelegate);
        // Tab 0 is the sole member of its group, so dragging it out would dissolve the group.
        groupTabs(0, 1, TAB_GROUP_ID_1);

        StripLayoutView interactingView =
                startReorderAtIndexAndCaptureInteractingView(/* index= */ 0);

        assertThat(
                "Dragging the last tab in a group should reorder the group, not the tab.",
                interactingView,
                instanceOf(StripLayoutGroupTitle.class));
        assertEquals(
                "Should reorder the group that the dragged tab belongs to.",
                TAB_GROUP_ID_1,
                ((StripLayoutGroupTitle) interactingView).getTabGroupId());
    }

    @Test
    public void testStartReorder_DragDrop_LastTabInGroup_ReordersGroupInstead() {
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.setReorderDelegateForTesting(mReorderDelegate);
        // Tab 0 is the sole member of its group, so dragging it out would dissolve the group.
        groupTabs(0, 1, TAB_GROUP_ID_1);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();

        mStripLayoutHelper.startDragAndDropTabForTesting(tabs[0], DRAG_START_POINT);

        verify(mReorderDelegate)
                .startReorderMode(
                        any(),
                        any(),
                        any(),
                        mStripLayoutViewCaptor.capture(),
                        any(),
                        eq(ReorderType.START_DRAG_DROP));
        StripLayoutView interactingView = mStripLayoutViewCaptor.getValue();
        assertThat(
                "Dragging the last tab in a group via drag and drop should drag the group.",
                interactingView,
                instanceOf(StripLayoutGroupTitle.class));
        assertEquals(
                "Should drag the group that the dragged tab belongs to.",
                TAB_GROUP_ID_1,
                ((StripLayoutGroupTitle) interactingView).getTabGroupId());
    }

    @Test
    public void testStartReorder_LastTabInGroup_MultiSelected_ReordersTab() {
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.setReorderDelegateForTesting(mReorderDelegate);
        // Tab 0 is the sole member of its group, so it would normally be reordered as a group.
        groupTabs(0, 1, TAB_GROUP_ID_1);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        StripLayoutTab draggedTab = tabs[0];
        // Multi-select the dragged tab alongside another tab.
        mModel.setTabsMultiSelected(Set.of(tabs[0].getTabId(), tabs[1].getTabId()), true);

        StripLayoutView interactingView =
                startReorderAtIndexAndCaptureInteractingView(/* index= */ 0);

        assertEquals(
                "A multi-selected tab should be reordered as a tab, even if it is the last tab in"
                        + " its group.",
                draggedTab,
                interactingView);
    }

    @Test
    public void testStartReorder_LastTabInGroup_OnlySelectedTab_ReordersGroupInstead() {
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.setReorderDelegateForTesting(mReorderDelegate);
        // Tab 0 is the sole member of its group, so dragging it out would dissolve the group.
        groupTabs(0, 1, TAB_GROUP_ID_1);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        // The dragged tab is the only selected tab. This is the boundary case for the
        // multi-selection size check, and should not change the group reorder behavior.
        mModel.setTabsMultiSelected(Set.of(tabs[0].getTabId()), true);

        StripLayoutView interactingView =
                startReorderAtIndexAndCaptureInteractingView(/* index= */ 0);

        assertThat(
                "A solely selected last tab in a group should still reorder the group.",
                interactingView,
                instanceOf(StripLayoutGroupTitle.class));
        assertEquals(
                "Should reorder the group that the dragged tab belongs to.",
                TAB_GROUP_ID_1,
                ((StripLayoutGroupTitle) interactingView).getTabGroupId());
    }

    @Test
    public void testStartReorder_NotLastTabInGroup_ReordersTab() {
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.setReorderDelegateForTesting(mReorderDelegate);
        // Tabs 0 and 1 share a group, so the group survives tab 0 being dragged out. This is the
        // boundary case for the group size check.
        groupTabs(0, 2, TAB_GROUP_ID_1);
        StripLayoutTab draggedTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[0];

        StripLayoutView interactingView =
                startReorderAtIndexAndCaptureInteractingView(/* index= */ 0);

        assertEquals(
                "A grouped tab with siblings should still be reordered as a tab.",
                draggedTab,
                interactingView);
    }

    @Test
    public void testStartReorder_UngroupedTab_ReordersTab() {
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.setReorderDelegateForTesting(mReorderDelegate);
        StripLayoutTab draggedTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[0];

        StripLayoutView interactingView =
                startReorderAtIndexAndCaptureInteractingView(/* index= */ 0);

        assertEquals("An ungrouped tab should be reordered as a tab.", draggedTab, interactingView);
    }

    @Test
    public void testStartReorder_DyingTab_NoReorder() {
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.setReorderDelegateForTesting(mReorderDelegate);
        StripLayoutTab[] tabs = getMockedStripLayoutTabs(150f);
        when(tabs[0].isDying()).thenReturn(true);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);

        mStripLayoutHelper.startReorderModeAtIndexForTesting(/* index= */ 0);

        verify(mReorderDelegate, never())
                .startReorderMode(any(), any(), any(), any(), any(), anyInt());
    }

    @Test
    @Feature("Tab Context Menu")
    public void testOnLongPress_OnTab_FeaturesEnabled() {
        var tabs = initializeTestWithMockedTabs();
        setupForIndividualTabContextMenu();
        // Long press on tab
        onLongPress_OnTab(tabs);
        // Verify we performed haptic feedback for a long-press.
        assertEquals(
                HapticFeedbackConstants.LONG_PRESS,
                Shadows.shadowOf(mControlContainer).lastHapticFeedbackPerformed());
        ArgumentCaptor<RectProvider> rectProviderArgumentCaptor =
                ArgumentCaptor.forClass(RectProvider.class);
        // Verify tab context menu is showing.
        List<Integer> expectedTabIds = Collections.singletonList(tabs[1].getTabId());
        verify(mTabContextMenuCoordinator)
                .showMenu(
                        rectProviderArgumentCaptor.capture(),
                        argThat(anchorInfo -> anchorInfo.getAllTabIds().equals(expectedTabIds)),
                        eq(false));
        // Verify anchorView coordinates.
        StripLayoutView view = mStripLayoutHelper.getViewAtPositionX(10f, true);
        assertThat(view, instanceOf(StripLayoutTab.class));
        Rect expectedRect = new Rect();
        view.getAnchorRect(expectedRect);
        Rect actualRect = rectProviderArgumentCaptor.getValue().getRect();
        assertEquals("Anchor view for menu is positioned incorrectly", expectedRect, actualRect);
    }

    @Test
    @Feature("Tab Context Menu")
    public void testOnLongPress_OnTab_WithTopPadding_AndScreenDensity() {
        DisplayMetrics displayMetrics = mContext.getResources().getDisplayMetrics();
        float densityBeforeTest = displayMetrics.density;
        float densityForTest = 2.0f;
        displayMetrics.density = densityForTest;

        var tabs = initializeTestWithMockedTabs();
        setupForIndividualTabContextMenu();
        mStripLayoutHelper.onSizeChanged(
                STRIP_WIDTH,
                STRIP_HEIGHT,
                false,
                TIMESTAMP,
                PADDING_LEFT,
                PADDING_RIGHT,
                PADDING_TOP);
        // Long press on tab.
        onLongPress_OnTab(tabs);
        // Set this up to capture rectProvider.
        ArgumentCaptor<RectProvider> rectProviderArgumentCaptor =
                ArgumentCaptor.forClass(RectProvider.class);
        // Verify tab context menu is showing.
        verify(mTabContextMenuCoordinator)
                .showMenu(rectProviderArgumentCaptor.capture(), any(), eq(false));
        // Verify anchorView coordinates.
        StripLayoutView view = mStripLayoutHelper.getViewAtPositionX(10f, true);
        assertThat(view, instanceOf(StripLayoutTab.class));
        Rect expectedRect = new Rect();
        view.getAnchorRect(expectedRect);
        expectedRect.offset(0, Math.round(densityForTest * PADDING_TOP));
        Rect actualRect = rectProviderArgumentCaptor.getValue().getRect();
        assertEquals(
                "Anchor view for menu should take into account top padding and screen density",
                expectedRect,
                actualRect);

        displayMetrics.density = densityBeforeTest; // Clean up.
    }

    @Test
    @Feature("Tab Context Menu")
    public void testOnLongPress_OnTab_UsesControlContainerLocation() {
        // Setup
        var tabs = initializeTestWithMockedTabs();
        setupForIndividualTabContextMenu();

        // Lay out mControlContainer at a specific location so getLocationInWindow returns it.
        int hostX = 100;
        int hostY = 200;
        mControlContainer.layout(hostX, hostY, hostX + 100, hostY + 100);

        // Long press on tab.
        onLongPress_OnTab(tabs);

        ArgumentCaptor<RectProvider> rectProviderArgumentCaptor =
                ArgumentCaptor.forClass(RectProvider.class);
        verify(mTabContextMenuCoordinator)
                .showMenu(rectProviderArgumentCaptor.capture(), any(), eq(false));

        // Verify anchorView coordinates are offset by controlContainer's location.
        StripLayoutView view = mStripLayoutHelper.getViewAtPositionX(10f, true);
        assertThat(view, instanceOf(StripLayoutTab.class));
        Rect expectedRect = new Rect();
        view.getAnchorRect(expectedRect);
        expectedRect.offset(hostX, hostY);

        Rect actualRect = rectProviderArgumentCaptor.getValue().getRect();
        assertEquals(
                "Anchor view for menu should be offset by controlContainer's location",
                expectedRect,
                actualRect);
    }

    @Test
    @Feature("Tab Context Menu")
    public void testShowTabContextMenu_VerticalTabsIphHighlight() {
        var tabs = initializeTestWithMockedTabs();
        setupForIndividualTabContextMenu();

        // 1. Secondary click (right-click) while Vertical Tabs IPH is showing should highlight.
        when(mController.isVerticalTabsIphShowing()).thenReturn(true);
        mStripLayoutHelper.setTabAtPositionForTesting(tabs[1]);
        mStripLayoutHelper.click(TIMESTAMP, 10f, 0f, MotionEvent.BUTTON_SECONDARY, 0);
        verify(mTabContextMenuCoordinator).showMenu(any(), any(), eq(true));

        // 2. Long-press where IPH is showing onDown, then dismissed before onLongPress, should
        // still highlight.
        mStripLayoutHelper.onDown(LONG_PRESS_X, LONG_PRESS_Y, 0);
        when(mController.isVerticalTabsIphShowing()).thenReturn(false);
        onLongPress_OnTab(tabs);
        verify(mTabContextMenuCoordinator, times(2)).showMenu(any(), any(), eq(true));

        // 3. If gesture ends (onUpOrCancel) without opening the menu,
        // mWasVerticalTabsIphShowingOnDown
        // is reset so a subsequent context menu trigger does not highlight.
        when(mController.isVerticalTabsIphShowing()).thenReturn(true);
        // Saves mWasVerticalTabsIphShowingOnDown = true.
        mStripLayoutHelper.onDown(LONG_PRESS_X, LONG_PRESS_Y, 0);
        when(mController.isVerticalTabsIphShowing()).thenReturn(false);
        // Sets mWasVerticalTabsIphShowingOnDown = false;
        mStripLayoutHelper.onUpOrCancel(TIMESTAMP);
        // Does not call onDown.
        mStripLayoutHelper.click(TIMESTAMP, 10f, 0f, MotionEvent.BUTTON_SECONDARY, 0);
        verify(mTabContextMenuCoordinator).showMenu(any(), any(), eq(false));
    }

    @Test
    @Feature("Tab Context Menu")
    public void testTabContextMenu_PreventsHovercard() {
        // Setup.
        initializeTabHoverTest();
        mStripLayoutHelper.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);
        when(mTabContextMenuCoordinator.isMenuShowing()).thenReturn(true);

        // Now try to hover on the tab.
        mStripLayoutHelper.updateLastHoveredView(
                mStripLayoutHelper.getStripLayoutTabsForTesting()[0]);

        assertEquals(View.GONE, mTabHoverCardView.getVisibility());
    }

    @Test
    @Feature("Tab Group Context Menu")
    public void testTabGroupContextMenu_PreventsHovercard() {
        // Setup.
        initializeTabHoverTest();
        mStripLayoutHelper.setTabGroupContextMenuCoordinatorForTesting(
                mTabGroupContextMenuCoordinator);
        when(mTabGroupContextMenuCoordinator.isMenuShowing()).thenReturn(true);

        // Now try to hover on the tab.
        mStripLayoutHelper.updateLastHoveredView(
                mStripLayoutHelper.getStripLayoutTabsForTesting()[0]);

        assertEquals(View.GONE, mTabHoverCardView.getVisibility());
    }

    @Test
    @Feature("Tab Context Menu")
    public void testBottomSheet_constructedWithoutDestroyHide() {
        var tabs = initializeTestWithMockedTabs();
        when(mProfile.isOffTheRecord()).thenReturn(true);
        when(mModel.getTabById(tabs[0].getTabId()).getUrl()).thenReturn(URL);

        // Initialize the menu.
        mStripLayoutHelper.showTabContextMenuForTesting(
                Collections.singletonList(tabs[0].getTabId()), tabs[0]);

        verify(mBottomSheetCoordinatorFactory, times(1))
                .create(
                        eq(mActivity),
                        eq(mProfile),
                        any(),
                        any(),
                        eq(mModel),
                        eq(mBottomSheetController),
                        eq(true),
                        eq(false),
                        eq(mWindowAndroid),
                        any());
    }

    /** Sets up tabModel and menu coordinator. */
    private void setupForContextMenu() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
    }

    private void setupForGroupContextMenu() {
        setupForContextMenu();
        mStripLayoutHelper.setTabGroupContextMenuCoordinatorForTesting(
                mTabGroupContextMenuCoordinator);
    }

    private void setupForIndividualTabContextMenu() {
        setupForContextMenu();
        when(mModel.getTabById(anyInt())).thenReturn(mTab);
        when(mTab.getUrl()).thenReturn(URL);
        mStripLayoutHelper.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);
    }

    @Test
    @Feature("Tab Group Context Menu")
    public void testOnLongPress_OnGroupTitle() {
        // Initialize.
        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 1, TAB_GROUP_ID_1);
        StripLayoutTab[] tabs = getMockedStripLayoutTabs(TAB_WIDTH_1);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);
        // NTB is after group indicator and tabs.
        resizeStrip(STRIP_WIDTH);
        mStripLayoutHelper.getNewTabButton().setDrawX(TAB_WIDTH_1 + tabs.length * TAB_WIDTH_1);
        setupForGroupContextMenu();

        // Long press on group title.
        mStripLayoutHelper.onLongPress(10f, 0f);
        // Verify we performed haptic feedback for a long-press.
        assertEquals(
                HapticFeedbackConstants.LONG_PRESS,
                Shadows.shadowOf(mControlContainer).lastHapticFeedbackPerformed());
        ArgumentCaptor<RectProvider> rectProviderArgumentCaptor =
                ArgumentCaptor.forClass(RectProvider.class);
        // Verify tab group context menu is showing.
        verify(mTabGroupContextMenuCoordinator)
                .showMenu(rectProviderArgumentCaptor.capture(), any());
        // Verify anchorView coordinates.
        StripLayoutView view = mStripLayoutHelper.getViewAtPositionX(10f, true);
        assertThat(view, instanceOf(StripLayoutGroupTitle.class));
        StripLayoutGroupTitle titleView = (StripLayoutGroupTitle) view;
        Rect expectedRect =
                new Rect(
                        Math.round(titleView.getPaddedX()),
                        Math.round(titleView.getDrawY()),
                        Math.round(titleView.getPaddedX() + titleView.getPaddedWidth()),
                        Math.round(titleView.getDrawY() + titleView.getHeight()));
        Rect actualRect = rectProviderArgumentCaptor.getValue().getRect();
        assertEquals("Anchor view for menu is positioned incorrectly", expectedRect, actualRect);
    }

    @Test
    @Feature("Tab Group Context Menu")
    public void testDragToScroll_WithoutContextMenu() {
        // Initialize.
        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 1, TAB_GROUP_ID_1);
        setupForGroupContextMenu();

        // Verify drag without context menu starts a scroll.
        mStripLayoutHelper.drag(/* x= */ 10f, /* y= */ 10f, /* deltaX= */ 10f);
        assertTrue(
                "Scroll should be in progress.",
                mStripLayoutHelper.getIsStripScrollInProgressForTesting());
    }

    @Test
    @Feature("Tab Group Context Menu")
    public void testDragToScroll_WithContextMenu() {
        // Initialize.
        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 1, TAB_GROUP_ID_1);
        setupForGroupContextMenu();

        // Long press on group title and verify drag with context menu does not start a scroll.
        when(mTabGroupContextMenuCoordinator.isMenuShowing()).thenReturn(true);
        mStripLayoutHelper.drag(/* x= */ 10f, /* y= */ 10f, /* deltaX= */ 10f);
        assertFalse(
                "Scroll should not be in progress.",
                mStripLayoutHelper.getIsStripScrollInProgressForTesting());
    }

    @Test
    @Feature("Tab Group Context Menu")
    public void testDrag_DismissContextMenu() {
        // Initialize.
        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 1, TAB_GROUP_ID_1);
        setupForGroupContextMenu();
        // NTB is after group indicator and tabs.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        mStripLayoutHelper.getNewTabButton().setDrawX(views.length * views[0].getWidth());

        // Long press on group title and verify drag with context menu does not start a scroll.
        // Long press on group title.
        mStripLayoutHelper.onLongPress(10f, 0f);
        verify(mTabGroupContextMenuCoordinator).showMenu(any(), any());
        when(mTabGroupContextMenuCoordinator.isMenuShowing()).thenReturn(true);
        mStripLayoutHelper.drag(/* x= */ 60f, /* y= */ 10f, /* deltaX= */ 50f);
        verify(mTabGroupContextMenuCoordinator).dismiss();
    }

    @Test
    public void testDyingGroupTitleReplaced() {
        // Initialize.
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 2);
        groupTabs(0, 2, TAB_GROUP_ID_1);
        StripLayoutView[] viewsBefore = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutGroupTitle oldGroupTitle = (StripLayoutGroupTitle) viewsBefore[0];

        // Close the tabs and group.
        mStripLayoutHelper
                .getTabGroupObserverForTesting()
                .willCloseTabGroup(TAB_GROUP_ID_1, /* isHiding= */ false);
        assertTrue(oldGroupTitle.isClosing());
        assertFalse(oldGroupTitle.isDying());

        List<Tab> closingTabs = new ArrayList<>();
        closingTabs.add(mModel.getTabAt(1));
        closingTabs.add(mModel.getTabAt(0));
        mModel.closeTabs(TabClosureParams.closeTabs(closingTabs).build());
        mStripLayoutHelper.multipleTabsClosed(closingTabs);
        mStripLayoutHelper
                .getTabGroupObserverForTesting()
                .didRemoveTabGroup(TAB_GROUP_ID_1, DidRemoveTabGroupReason.CLOSE);

        // Finish animations, as is done in the TabModelObserver.
        mStripLayoutHelper.finishAnimations();

        assertTrue(oldGroupTitle.isDying());

        // Restore tabs state for undo.
        mModel.addTab("Tab 1");
        mModel.addTab("Tab 2");
        when(mModel.isTabInTabGroup(any())).thenReturn(true);
        List<Tab> relatedTabs = new ArrayList<>();
        relatedTabs.add(mModel.getTabAt(0));
        relatedTabs.add(mModel.getTabAt(1));
        when(mModel.getTabsInGroup(TAB_GROUP_ID_1)).thenReturn(relatedTabs);
        when(mModel.getTabAt(0).getTabGroupId()).thenReturn(TAB_GROUP_ID_1);
        when(mModel.getTabAt(1).getTabGroupId()).thenReturn(TAB_GROUP_ID_1);

        // Call closure cancelled.
        mStripLayoutHelper.tabClosureCancelled(TIMESTAMP, mModel.getTabAt(0).getId());

        StripLayoutView[] viewsAfter = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(viewsAfter[0], instanceOf(StripLayoutGroupTitle.class));
        StripLayoutGroupTitle newGroupTitle = (StripLayoutGroupTitle) viewsAfter[0];

        assertNotEquals(oldGroupTitle, newGroupTitle);
        assertFalse(newGroupTitle.isDying());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testOnLongPress_WithDragDrop_OnTab() {
        var tabs = initializeTestWithMockedTabs();
        setupForIndividualTabContextMenu();
        setTabStripDragHandlerMock();
        mStripLayoutHelper.onTabStateInitialized();
        onLongPress_OnTab(tabs);
        float dragDistance = 40f; // Greater than INITIATE_REORDER_DRAG_THRESHOLD
        mStripLayoutHelper.drag(LONG_PRESS_X + dragDistance, LONG_PRESS_Y, dragDistance);
        // Verify drag invoked
        verify(mTabStripDragHandler)
                .startTabDragAction(any(), any(), any(), anyFloat(), anyFloat());
    }

    private StripLayoutTab[] initializeTestWithMockedTabs() {
        initializeTest(/* tabIndex= */ 0);

        StripLayoutTab[] tabs = getMockedStripLayoutTabs(150f);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);
        return tabs;
    }

    private void onLongPress_OnTab(StripLayoutTab[] tabs) {
        // Long press on second tab.
        when(tabs[1].checkCloseHitTest(anyFloat(), anyFloat())).thenReturn(false);
        mStripLayoutHelper.setTabAtPositionForTesting(tabs[1]);
        mStripLayoutHelper.onLongPress(LONG_PRESS_X, LONG_PRESS_Y);
    }

    @Test
    public void testDrag_updateReorderPosition() {
        // Mock 5 tabs.
        initializeTest(/* tabIndex= */ 0);

        // Enter reorder mode and drag.
        mStripLayoutHelper.setReorderDelegateForTesting(mReorderDelegate);
        when(mReorderDelegate.getInReorderMode()).thenReturn(true);
        float dragDistance = 100.f;
        float endX = 50.f + dragDistance;
        mStripLayoutHelper.drag(endX, 0f, dragDistance);

        // Verify we update reorder position.
        verify(mReorderDelegate)
                .updateReorderPosition(
                        any(),
                        any(),
                        any(),
                        eq(endX),
                        eq(dragDistance),
                        eq(ReorderType.DRAG_WITHIN_STRIP));
    }

    @Test
    public void testOnLongPress_OnCloseButton() {
        // Initialize.
        StripLayoutTab[] tabs = initializeTestWithMockedTabs();
        mStripLayoutHelper.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);

        // Mock tab's view.
        View tabView = new View(mActivity);
        tabView.setLayoutParams(new MarginLayoutParams(150, 50));
        when(mModel.getTabAt(1).getView()).thenReturn(tabView);

        // Long press on second tab's close button.
        TintedCompositorButton closeButton = mock(TintedCompositorButton.class);
        when(tabs[1].checkCloseHitTest(anyFloat(), anyFloat())).thenReturn(true);
        when(tabs[1].getCloseButton()).thenReturn(closeButton);
        when(closeButton.getParentView()).thenReturn(tabs[1]);
        when(closeButton.getType()).thenReturn(ButtonType.TAB_CLOSE);
        when(closeButton.handleLongClick())
                .thenAnswer(
                        inv -> {
                            mStripLayoutHelper.onLongClick(closeButton);
                            return true;
                        });
        mStripLayoutHelper.setTabAtPositionForTesting(tabs[1]);
        mStripLayoutHelper.onLongPress(150f, 0f);

        // Verify that we show the tab context menu.
        assertFalse(
                "Should not be in reorder mode after long press on tab close button.",
                mStripLayoutHelper.getInReorderModeForTesting());
        verify(mTabContextMenuCoordinator).showMenu(any(), any(), eq(false));
    }

    @Test
    public void testOnLongPress_OffTab() {
        setupDragDropState();
        onLongPress_OffTab();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testOnLongPress_WithDragDrop_OffTab() {
        // Extra setup for DragDrop
        setTabStripDragHandlerMock();

        onLongPress_OffTab();
        // verify tab drag not invoked.
        verifyNoInteractions(mTabStripDragHandler);
    }

    private void onLongPress_OffTab() {
        // Initialize.
        initializeTest(/* tabIndex= */ 0);
        // Set internal state for height, width and paddings.
        mStripLayoutHelper.onSizeChanged(STRIP_WIDTH, STRIP_HEIGHT, false, 0, 0, 0, 0);
        StripLayoutTab[] tabs = getMockedStripLayoutTabs(150f);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);
        mStripLayoutHelper.setTabStripContextMenuCoordinatorForTesting(
                mTabStripContextMenuCoordinator);

        // Long press past the last tab.
        int x = (int) STRIP_WIDTH - 10;
        int y = 0;
        mStripLayoutHelper.setTabAtPositionForTesting(null);
        mStripLayoutHelper.onLongPress(x, y);

        assertFalse(
                "Should not be in reorder mode after long press on empty space on tab strip.",
                mStripLayoutHelper.getInReorderModeForTesting());

        // Verify that we show the strip context menu.
        var rectProviderCaptor = ArgumentCaptor.forClass(RectProvider.class);
        verify(mTabStripContextMenuCoordinator)
                .showMenu(rectProviderCaptor.capture(), eq(mIncognito), any());
        Rect rect = rectProviderCaptor.getValue().getRect();
        int tabWidthPx =
                Math.round(
                        mStripLayoutHelper.getUnpinnedTabWidth()
                                * mContext.getResources().getDisplayMetrics().density);
        assertEquals(new Rect(x, y, x + tabWidthPx, y), rect);
    }

    @Test
    public void testRightClickOnEmptyStripSpaceShowsStripContextMenu() {
        // Initialize.
        initializeTest(/* tabIndex= */ 0);
        // Set internal state for height, width and paddings.
        mStripLayoutHelper.onSizeChanged(STRIP_WIDTH, STRIP_HEIGHT, false, 0, 0, 0, 0);
        StripLayoutTab[] tabs = getMockedStripLayoutTabs(150f);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);
        mStripLayoutHelper.setTabStripContextMenuCoordinatorForTesting(
                mTabStripContextMenuCoordinator);

        // Right-click on the empty strip space.
        int x = (int) STRIP_WIDTH - 10;
        int y = 0;
        mStripLayoutHelper.click(0, x, y, MotionEvent.BUTTON_SECONDARY, 0);

        // Verify that we show the strip context menu.
        var rectProviderCaptor = ArgumentCaptor.forClass(RectProvider.class);
        verify(mTabStripContextMenuCoordinator)
                .showMenu(rectProviderCaptor.capture(), eq(mIncognito), any());
        Rect rect = rectProviderCaptor.getValue().getRect();
        int tabWidthPx =
                Math.round(
                        mStripLayoutHelper.getUnpinnedTabWidth()
                                * mContext.getResources().getDisplayMetrics().density);
        assertEquals(new Rect(x, y, x + tabWidthPx, y), rect);
    }

    @Test
    public void testOnLongPress_OnNewTabButton() {
        // Initialize.
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.onSizeChanged(STRIP_WIDTH, STRIP_HEIGHT, false, 0, 0, 0, 0);
        mStripLayoutHelper.updateLayout(0);
        mStripLayoutHelper.setTabStripContextMenuCoordinatorForTesting(
                mTabStripContextMenuCoordinator);

        TintedCompositorButton ntb = mStripLayoutHelper.getNewTabButton();
        int x = Math.round(ntb.getDrawX() + 1);
        int y = Math.round(ntb.getDrawY() + 1);
        mStripLayoutHelper.onDown(x, y, 0);
        assertTrue("New tab button should be pressed on down.", ntb.isPressed());

        mStripLayoutHelper.onLongPress(x, y);
        assertFalse("New tab button should not remain pressed on long press.", ntb.isPressed());

        var rectProviderCaptor = ArgumentCaptor.forClass(RectProvider.class);
        verify(mTabStripContextMenuCoordinator)
                .showMenu(rectProviderCaptor.capture(), eq(mIncognito), any());
        Rect rect = rectProviderCaptor.getValue().getRect();
        int tabWidthPx =
                Math.round(
                        mStripLayoutHelper.getUnpinnedTabWidth()
                                * mContext.getResources().getDisplayMetrics().density);
        assertEquals(new Rect(x, y, x + tabWidthPx, y), rect);
    }

    @Test
    public void testNewTabButtonLongClick_ShowsStripContextMenu() {
        // Initialize.
        initializeTest(/* tabIndex= */ 0);
        float topPadding = 10f;
        mStripLayoutHelper.onSizeChanged(STRIP_WIDTH, STRIP_HEIGHT, false, 0, 0, 0, topPadding);
        mStripLayoutHelper.updateLayout(0);
        mStripLayoutHelper.setTabStripContextMenuCoordinatorForTesting(
                mTabStripContextMenuCoordinator);

        TintedCompositorButton ntb = mStripLayoutHelper.getNewTabButton();
        assertTrue(
                "New tab button should support long click action for accessibility.",
                ntb.hasLongClickAction());
        assertTrue("Handling long click on new tab button should succeed.", ntb.handleLongClick());

        var rectProviderCaptor = ArgumentCaptor.forClass(RectProvider.class);
        verify(mTabStripContextMenuCoordinator)
                .showMenu(rectProviderCaptor.capture(), eq(mIncognito), any());
        Rect rect = rectProviderCaptor.getValue().getRect();
        int x = Math.round(ntb.getDrawX());
        int y = Math.round(ntb.getDrawY() + topPadding);
        int tabWidthPx =
                Math.round(
                        mStripLayoutHelper.getUnpinnedTabWidth()
                                * mContext.getResources().getDisplayMetrics().density);
        assertEquals(new Rect(x, y, x + tabWidthPx, y), rect);
    }

    @Test
    public void testTabOutline_SelectedTabInGroup_Show() {
        // Initialize 5 tabs and make 2 tab groups each containing 2 tabs.
        initializeTest(/* tabIndex= */ 0);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);
        groupTabs(0, 2, TAB_GROUP_ID_1);
        groupTabs(2, 4, TAB_GROUP_ID_2);

        // Test tab outline should show for selected tab in group.
        assertTrue(
                "Tab outline should show for selected tab in group",
                mStripLayoutHelper.shouldShowTabOutline(tabs[0]));

        // Test tab outline should not show for the rest of tabs.
        assertFalse(
                "Tab outline should not show.", mStripLayoutHelper.shouldShowTabOutline(tabs[1]));
        assertFalse(
                "Tab outline should not show.", mStripLayoutHelper.shouldShowTabOutline(tabs[2]));
        assertFalse(
                "Tab outline should not show.", mStripLayoutHelper.shouldShowTabOutline(tabs[3]));
        assertFalse(
                "Tab outline should not show.", mStripLayoutHelper.shouldShowTabOutline(tabs[4]));
    }

    @Test
    public void testTabOutline_ReorderMode_NotShow() {
        // Mock 5 tabs and make 2 tab groups each containing 2 tabs.
        initializeTest(/* tabIndex= */ 0);
        StripLayoutTab[] tabs = getMockedStripLayoutTabs(TAB_WIDTH_1, 150f, 5);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);
        groupTabs(0, 2, TAB_GROUP_ID_1);
        groupTabs(2, 4, TAB_GROUP_ID_2);

        // Enter reorder mode.
        mStripLayoutHelper.setInReorderModeForTesting(true);

        // Test tab outline should not show for selected tab in group when enter reorder mode.
        assertFalse(
                "Tab outline should not show.", mStripLayoutHelper.shouldShowTabOutline(tabs[0]));

        // Test tab outline should not show for the rest of tabs.
        assertFalse(
                "Tab outline should not show.", mStripLayoutHelper.shouldShowTabOutline(tabs[1]));
        assertFalse(
                "Tab outline should not show.", mStripLayoutHelper.shouldShowTabOutline(tabs[2]));
        assertFalse(
                "Tab outline should not show.", mStripLayoutHelper.shouldShowTabOutline(tabs[3]));
        assertFalse(
                "Tab outline should not show.", mStripLayoutHelper.shouldShowTabOutline(tabs[4]));
    }

    @Test
    public void testBottomIndicatorWidthAfterTabResize_UngroupedTabClosed() {
        // Arrange
        int tabCount = 6;
        initializeTest(/* tabIndex= */ 3, tabCount);
        groupTabs(0, 2, TAB_GROUP_ID_1);

        // Assert: first view should be group title.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_TITLE, views[0], instanceOf(StripLayoutGroupTitle.class));
        StripLayoutGroupTitle groupTitle = ((StripLayoutGroupTitle) views[0]);

        // Update layout and set up animation.
        resizeStrip(STRIP_WIDTH);
        setupForAnimations();
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Check initial bottom indicator width.
        float expectedStartWidth =
                calculateExpectedBottomIndicatorWidth(
                        mStripLayoutHelper.getUnpinnedTabWidth(), 2, groupTitle);
        assertEquals(
                "Unexpected bottom indicator width before resize.",
                expectedStartWidth,
                groupTitle.getBottomIndicatorWidth(),
                0.1f);

        // Act: Fake the tab closure.
        closeTabAt(/* index= */ 2);

        // availableSize = width(800) - NTB(32) - endPadding(8) - offsetXLeft(10) - offsetXRight(20)
        // - groupTitleWidth(46) - titleOverlapWidth(4) = 680.
        // ExpectedWidth = (availableSize(680) + 4 * overlap(28)) / 5 = 160
        float expectedWidthAfterResize = 160.f;
        StripLayoutTab[] updatedTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        for (int i = 0; i < updatedTabs.length; i++) {
            StripLayoutTab stripTab = updatedTabs[i];
            assertEquals(
                    "Unexpected tab width after resize.",
                    expectedWidthAfterResize,
                    stripTab.getWidth(),
                    0.1f);
        }

        // Check bottom indicator end width.
        float expectedEndWidth =
                calculateExpectedBottomIndicatorWidth(expectedWidthAfterResize, 2, groupTitle);
        assertEquals(
                "Unexpected bottom indicator width after resize.",
                expectedEndWidth,
                groupTitle.getBottomIndicatorWidth(),
                0.1f);
    }

    @Test
    public void testBottomIndicatorWidthAfterTabResize_GroupedTabClosed() {
        // Arrange
        int tabCount = 6;
        initializeTest(/* tabIndex= */ 0, tabCount);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        groupTabs(0, 2, TAB_GROUP_ID_1);

        // Assert: first view should be a GroupTitle.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_TITLE, views[0], instanceOf(StripLayoutGroupTitle.class));
        StripLayoutGroupTitle groupTitle = ((StripLayoutGroupTitle) views[0]);

        resizeStrip(STRIP_WIDTH);

        // Check initial bottom indicator width.
        float expectedStartWidth =
                calculateExpectedBottomIndicatorWidth(
                        mStripLayoutHelper.getUnpinnedTabWidth(), 2, groupTitle);
        assertEquals(
                "Unexpected bottom indicator width before resize.",
                expectedStartWidth,
                groupTitle.getBottomIndicatorWidth(),
                0.1f);

        setupForAnimations();
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Act: Close tab and remove from group.
        when(mModel.getTabCountForGroup(groupTitle.getTabGroupId())).thenReturn(1);
        closeTabAt(/* index= */ 0);

        // availableSize = width(800) - NTB(32) - endPadding(8) - offsetXLeft(10) - offsetXRight(20)
        // - groupTitleWidth(46) - titleOverlapWidth(4) = 680
        // ExpectedWidth = (availableSize(680) + 4 * overlap(28)) / 5  = 160
        float expectedWidth = 160.f;
        StripLayoutTab[] updatedTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        for (int i = 0; i < updatedTabs.length; i++) {
            StripLayoutTab stripTab = updatedTabs[i];
            assertEquals(
                    "Unexpected tab width after resize.", expectedWidth, stripTab.getWidth(), 0.1f);
        }

        // Check bottom indicator end width.
        float expectedEndWidth =
                calculateExpectedBottomIndicatorWidth(expectedWidth, 1, groupTitle);
        assertEquals(
                "Unexpected bottom indicator width after resize.",
                expectedEndWidth,
                groupTitle.getBottomIndicatorWidth(),
                0.1f);
    }

    @Test
    public void testBottomIndicatorWidth_CollapseAndExpand() {
        // Mock 5 tabs, group first 3 tabs as group1 and group the rest as group2.
        initializeTest(/* tabIndex= */ 0);
        resizeStrip(STRIP_WIDTH);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        groupTabs(0, 3, TAB_GROUP_ID_1);
        groupTabs(3, 5, TAB_GROUP_ID_2);

        // Assert: the first and fourth view should be group title.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_TITLE, views[0], instanceOf(StripLayoutGroupTitle.class));
        assertThat(EXPECTED_TITLE, views[4], instanceOf(StripLayoutGroupTitle.class));
        StripLayoutGroupTitle groupTitle1 = ((StripLayoutGroupTitle) views[0]);
        StripLayoutGroupTitle groupTitle2 = ((StripLayoutGroupTitle) views[4]);

        // Calculate tab and bottom indicator initial width.
        float initialTabWidth = tabs[0].getWidth();
        float expectedStartWidth1 =
                calculateExpectedBottomIndicatorWidth(initialTabWidth, 3, groupTitle1);
        float expectedStartWidth2 =
                calculateExpectedBottomIndicatorWidth(initialTabWidth, 2, groupTitle1);

        // Assert: bottom indicator start width as usual.
        assertEquals(
                "Group 1 bottom indicator start width is incorrect",
                expectedStartWidth1,
                groupTitle1.getBottomIndicatorWidth(),
                EPSILON);
        assertEquals(
                "Group 2 bottom indicator start width is incorrect",
                expectedStartWidth2,
                groupTitle2.getBottomIndicatorWidth(),
                EPSILON);

        // Click to collapse the first tab group.
        mStripLayoutHelper.collapseTabGroupForTesting((StripLayoutGroupTitle) views[0], true);

        // Assert: check bottom indicator end width for the 1st tab group should be 0.
        assertEquals(
                "Bottom indicator end width is incorrect",
                0.f,
                groupTitle1.getBottomIndicatorWidth(),
                EPSILON);

        // Assert: check bottom indicator end width for the 2nd tab group should been adjusted to
        // match the new tab width after collapse, since there are only 2 active tabs on strip, tab
        // width should become the max width.
        assertEquals(
                "Bottom indicator end width is incorrect",
                calculateExpectedBottomIndicatorWidth(265.f, 2, groupTitle2),
                groupTitle2.getBottomIndicatorWidth(),
                EPSILON);

        // Click to expand the first tab group.
        mStripLayoutHelper.collapseTabGroupForTesting((StripLayoutGroupTitle) views[0], false);

        // Assert: check bottom indicator end width for the 1st tab group has been expanded to the
        // initial length.
        assertEquals(
                "Bottom indicator end width is incorrect",
                expectedStartWidth1,
                groupTitle1.getBottomIndicatorWidth(),
                EPSILON);

        // Assert: check bottom indicator end width for the 2st tab group has been adjusted to the
        // initial length.
        assertEquals(
                "Bottom indicator end width is incorrect",
                expectedStartWidth2,
                groupTitle2.getBottomIndicatorWidth(),
                EPSILON);
    }

    @Test
    public void testCollapsedGroupSpacing() {
        // Initialize with 3 tabs: Tab 0, Tab 1, Tab 2.
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 3);
        resizeStrip(STRIP_WIDTH);

        // Group Tab 1 (the middle tab).
        groupTabs(1, 2, TAB_GROUP_ID_1);

        // Collapse the tab group.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(views[1], instanceOf(StripLayoutGroupTitle.class));
        StripLayoutGroupTitle groupTitle = (StripLayoutGroupTitle) views[1];
        mStripLayoutHelper.collapseTabGroupForTesting(groupTitle, true);

        // Force positions to be recomputed.
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // The views are now: [Tab 0, GroupTitle, Collapsed Tab 1, Tab 2].
        StripLayoutTab tab0 = (StripLayoutTab) views[0];
        StripLayoutTab tab2 = (StripLayoutTab) views[3];

        // Spacing on the left of groupTitle: the distance from tab0's flat end to the start of
        // groupTitle's bubble.
        // tab0's flat end = tab0.getIdealX() + tab0.getWidth() - 16.f (FOLIO_FOOT_LENGTH_DP)
        // groupTitle's bubble start = groupTitle.getPaddedX()
        float leftSpacing = groupTitle.getPaddedX() - (tab0.getIdealX() + tab0.getWidth() - 16.f);

        // Spacing on the right of groupTitle: the distance from the end of groupTitle's bubble to
        // tab2's flat start.
        // groupTitle's bubble end = groupTitle.getPaddedX() + groupTitle.getPaddedWidth()
        // tab2's flat start = tab2.getIdealX() + 16.f (FOLIO_FOOT_LENGTH_DP)
        float rightSpacing =
                (tab2.getIdealX() + 16.f) - (groupTitle.getPaddedX() + groupTitle.getPaddedWidth());

        // Assert: left and right spacings of the collapsed group should be equal / even.
        assertEquals(
                "Left and right visual spacing of a collapsed group should be even.",
                leftSpacing,
                rightSpacing,
                EPSILON);
    }

    private float calculateExpectedBottomIndicatorWidth(
            float tabWidth, float tabCount, StripLayoutGroupTitle groupTitle) {
        // (tabWidth - tabOverlap(28.f)) * tabCount + groupTitleWidth -
        //      bottomIndicatorWidthOffset(27.f).
        return (tabWidth - TAB_OVERLAP_WIDTH_DP) * tabCount
                + groupTitle.getWidth()
                - TAB_GROUP_BOTTOM_INDICATOR_WIDTH_OFFSET;
    }

    // Note that the testTabGroupDeleteDialog_* tests only cover the behaviors relevant to the
    // tab strip. Tests for much of the internals and dialog flows themselves are in
    // StripTabModelActionListenerUnitTest, TabRemoverImplUnitTest, and TabUngrouperImplUnitTest.
    @Test
    public void testTabGroupDeleteDialog_Close_Collaboration() {
        StripLayoutTab[] tabs = clickCloseOnLoneGroupedTab();

        mTabModelActionListenerCaptor
                .getValue()
                .willPerformActionOrShowDialog(
                        DialogType.COLLABORATION, /* willSkipDialog= */ false);

        // Group title doesn't need to hide as close is immediate.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_TITLE, views[0], instanceOf(StripLayoutGroupTitle.class));
        assertFalse("Tab should not be closing yet", tabs[0].isDying());
        continuePendingTabClosure(tabs[0]);
        forceClosePreparedTabs();
        assertTrue("Tab should be closing", tabs[0].isDying());

        // No further view assertions are required as the state don't have changed.

        // Outcome here doesn't matter as it is delegated to the collaboration/sync system to either
        // close or keep the group.
        mTabModelActionListenerCaptor
                .getValue()
                .onConfirmationDialogResult(
                        DialogType.COLLABORATION, ActionConfirmationResult.CONFIRMATION_POSITIVE);
    }

    @Test
    public void testTabGroupDeleteDialog_Close_Sync_ImmediateContinue() {
        StripLayoutTab[] tabs = clickCloseOnLoneGroupedTab();

        mTabModelActionListenerCaptor
                .getValue()
                .willPerformActionOrShowDialog(DialogType.SYNC, /* willSkipDialog= */ true);

        // Group title doesn't need to hide as close is immediate.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_TITLE, views[0], instanceOf(StripLayoutGroupTitle.class));
        assertFalse("Tab should not be closing yet", tabs[0].isDying());

        // Simulate the continuation of the operation.
        continuePendingTabClosure(tabs[0]);
        mTabModelActionListenerCaptor
                .getValue()
                .onConfirmationDialogResult(
                        DialogType.SYNC, ActionConfirmationResult.IMMEDIATE_CONTINUE);
        forceClosePreparedTabs();
        assertTrue("Tab should be closing", tabs[0].isDying());
    }

    @Test
    public void testTabGroupDeleteDialog_Close_Sync_Positive() {
        StripLayoutTab[] tabs = clickCloseOnLoneGroupedTab();

        mTabModelActionListenerCaptor
                .getValue()
                .willPerformActionOrShowDialog(DialogType.SYNC, /* willSkipDialog= */ false);

        // Verify group title is temporarily disappeared from the tab strip.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_NON_TITLE, views[0], not(instanceOf(StripLayoutGroupTitle.class)));
        assertFalse("Tab should not be closing yet", tabs[0].isDying());

        // Simulate the operation interrupted by the dialog being continued.
        continuePendingTabClosure(tabs[0]);
        mTabModelActionListenerCaptor
                .getValue()
                .onConfirmationDialogResult(
                        DialogType.SYNC, ActionConfirmationResult.CONFIRMATION_POSITIVE);
        forceClosePreparedTabs();
        assertTrue("Tab should be closing", tabs[0].isDying());
    }

    @Test
    public void testTabGroupDeleteDialog_Close_Sync_Negative() {
        StripLayoutTab[] tabs = clickCloseOnLoneGroupedTab();

        mTabModelActionListenerCaptor
                .getValue()
                .willPerformActionOrShowDialog(DialogType.SYNC, /* willSkipDialog= */ false);

        // Verify group title is temporarily disappeared from the tab strip.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_NON_TITLE, views[0], not(instanceOf(StripLayoutGroupTitle.class)));

        // Simulate the operation interrupted by the dialog being stopped.
        mTabModelActionListenerCaptor
                .getValue()
                .onConfirmationDialogResult(
                        DialogType.SYNC, ActionConfirmationResult.CONFIRMATION_NEGATIVE);
        assertFalse("Tab should not be closing", tabs[0].isDying());

        // Verify group title is restored.
        views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_TITLE, views[0], instanceOf(StripLayoutGroupTitle.class));
    }

    @Test
    public void testCloseButtonClick_IncognitoGroupedTab_NoActionListener() {
        mTabRemover.mForceCloseOnPrepared = false;
        initializeTest(
                /* rtl= */ false, /* incognito= */ true, /* tabIndex= */ 0, /* numTabs= */ 5);
        resizeStrip(STRIP_WIDTH);
        groupTabs(0, 1, TAB_GROUP_ID_1);
        mStripLayoutHelper.setTabModel(mModel, mTabCreator, false);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();

        mStripLayoutHelper.handleCloseButtonClick(
                tabs[0], MotionEventUtils.MOTION_EVENT_BUTTON_NONE);
        verify(mTabRemover)
                .prepareCloseTabs(
                        argThat(params -> params.tabs.get(0).getId() == tabs[0].getTabId()),
                        /* allowDialog= */ eq(true),
                        isNull(),
                        any());
    }

    /**
     * Groups the first tab on its own, clicks its close button, and captures the resulting {@link
     * TabModelActionListener} and {@link TabRemover} callback.
     *
     * @return The strip's tabs.
     */
    private StripLayoutTab[] clickCloseOnLoneGroupedTab() {
        // Set up resources for testing tab group delete dialog.
        mTabRemover.mForceCloseOnPrepared = false;
        setupTabGroup(0, 1, TAB_GROUP_ID_1);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();

        // Close the first tab.
        mStripLayoutHelper.handleCloseButtonClick(
                tabs[0], MotionEventUtils.MOTION_EVENT_BUTTON_NONE);
        verify(mTabRemover)
                .prepareCloseTabs(
                        argThat(params -> params.tabs.get(0).getId() == tabs[0].getTabId()),
                        /* allowDialog= */ eq(true),
                        mTabModelActionListenerCaptor.capture(),
                        mTabRemoverCallbackCaptor.capture());
        return tabs;
    }

    /** Continues the closure of {@code tab} that was paused by the {@link TabRemover}. */
    private void continuePendingTabClosure(StripLayoutTab tab) {
        mTabRemoverCallbackCaptor
                .getValue()
                .onResult(
                        TabClosureParams.closeTab(mModel.getTabById(tab.getTabId()))
                                .allowUndo(true)
                                .build());
    }

    /** Force closes the tabs prepared by the {@link TabRemover} and notifies the strip. */
    private void forceClosePreparedTabs() {
        mTabRemover.forceCloseTabs(mTabRemover.mLastParamsForPrepareCloseTabs);
        mStripLayoutHelper.multipleTabsClosed(mTabRemover.mLastParamsForForceCloseTabs.tabs);
    }

    private void setupTabGroup(int groupStartIndex, int groupEndIndex, TabGroupId tabGroupId) {
        // Mock 5 tabs. Group tab from start to endIndex.
        initializeTest(/* tabIndex= */ 0);
        resizeStrip(STRIP_WIDTH);
        groupTabs(groupStartIndex, groupEndIndex, tabGroupId);
        mStripLayoutHelper.setTabModel(mModel, mTabCreator, false);

        // Assert: View should be group title.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_TITLE, views[groupStartIndex], instanceOf(StripLayoutGroupTitle.class));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.DATA_SHARING})
    public void testSharedGroupNotificationBubbleShowAndHide_CollapsedGroup() {
        // Initialize shared tab group and collapse group.
        StripLayoutGroupTitle groupTitle =
                createCollaborationGroup(
                        /* multipleCollaborators= */ true,
                        /* duringStripBuild= */ false,
                        /* start= */ 0,
                        /* end= */ 2,
                        TAB_GROUP_ID_1);
        mStripLayoutHelper.collapseTabGroupForTesting(groupTitle, /* isCollapsed= */ true);

        int tabId = mModel.getTabAt(0).getId();
        int secondTabId = mModel.getTabAt(1).getId();

        // Update both tabs in the collapsed group.
        Set<Integer> tabIds = new HashSet<>(Arrays.asList(tabId, secondTabId));
        mStripLayoutHelper.updateTabStripNotificationBubble(tabIds, /* hasUpdate= */ true);

        // Verify group title and tab bubbles should show.
        assertTrue(
                "Notification bubble on group title should show.",
                groupTitle.getNotificationBubbleShown());
        verify(mLayerTitleCache).updateTabBubble(tabId, /* showBubble= */ true);
        verify(mLayerTitleCache).updateTabBubble(secondTabId, /* showBubble= */ true);

        // Hiding only one dirty tab should keep the collapsed group notification bubble visible.
        mStripLayoutHelper.updateTabStripNotificationBubble(
                Collections.singleton(tabId), /* hasUpdate= */ false);
        assertTrue(
                "Notification bubble on group title should stay shown while another tab is dirty.",
                groupTitle.getNotificationBubbleShown());
        verify(mLayerTitleCache).updateTabBubble(tabId, /* showBubble= */ false);

        // Hiding the last dirty tab should hide the collapsed group notification bubble.
        mStripLayoutHelper.updateTabStripNotificationBubble(
                Collections.singleton(secondTabId), /* hasUpdate= */ false);
        assertFalse(
                "Notification bubble on group title should hide.",
                groupTitle.getNotificationBubbleShown());
        verify(mLayerTitleCache).updateTabBubble(secondTabId, /* showBubble= */ false);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.DATA_SHARING})
    public void testSharedGroupNotificationBubbleShowAndHide_ExpandedGroup() {
        // Initialize shared tab group.
        StripLayoutGroupTitle groupTitle =
                createCollaborationGroup(
                        /* multipleCollaborators= */ true,
                        /* duringStripBuild= */ false,
                        /* start= */ 0,
                        /* end= */ 1,
                        TAB_GROUP_ID_1);

        int tabId = mModel.getTabAt(0).getId();

        // The root tab is updated from message backend service.
        Set<Integer> tabIds = new HashSet<>(Collections.singleton(tabId));
        mStripLayoutHelper.updateTabStripNotificationBubble(tabIds, /* hasUpdate= */ true);

        // Verify only the tab bubble should show.
        assertFalse(
                "Notification bubble on group title should hide.",
                groupTitle.getNotificationBubbleShown());
        verify(mLayerTitleCache).updateTabBubble(tabId, /* showBubble= */ true);

        // Verify tab bubble should hide when update is removed.
        mStripLayoutHelper.updateTabStripNotificationBubble(tabIds, /* hasUpdate= */ false);
        assertFalse(
                "Notification bubble on group title should hide.",
                groupTitle.getNotificationBubbleShown());
        verify(mLayerTitleCache).updateTabBubble(tabId, /* showBubble= */ false);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.DATA_SHARING})
    public void testSharedGroupNotificationBubble_ShownViaTabBubbler() {
        int tabId = 0;
        mockDirtyTabMessage(tabId, TAB_GROUP_ID_1);

        StripLayoutGroupTitle groupTitle =
                createCollaborationGroup(
                        /* multipleCollaborators= */ true,
                        /* duringStripBuild= */ false,
                        /* start= */ 0,
                        /* end= */ 1,
                        TAB_GROUP_ID_1);
        assertEquals(tabId, mModel.getTabAt(0).getId());

        verify(mMessagingBackendService)
                .getMessagesForGroup(any(), eq(PersistentNotificationType.DIRTY_TAB));
        verify(mLayerTitleCache).updateTabBubble(tabId, /* showBubble= */ true);
        verify(mUpdateHost, atLeastOnce()).requestUpdate();

        // Subsequent updateLayout() / updateStrip() frames should not invoke TabBubbler.showAll()
        // or re-trigger requestUpdate().
        clearInvocations(mMessagingBackendService, mLayerTitleCache);
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        verify(mMessagingBackendService, never()).getMessagesForGroup(any(), anyInt());

        clearInvocations(mUpdateHost, mLayerTitleCache, mMessagingBackendService);
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        verify(mMessagingBackendService, never()).getMessagesForGroup(any(), anyInt());
        verify(mUpdateHost, never()).requestUpdate();
        verify(mLayerTitleCache, never()).updateTabBubble(anyInt(), anyBoolean());

        // Rebuilding strip views refreshes bubbles without re-triggering requestUpdate() on no-ops.
        clearInvocations(mUpdateHost, mLayerTitleCache, mMessagingBackendService);
        mStripLayoutHelper.rebuildStripViews();
        verify(mMessagingBackendService)
                .getMessagesForGroup(any(), eq(PersistentNotificationType.DIRTY_TAB));
        verify(mUpdateHost, never()).requestUpdate();
        verify(mLayerTitleCache, never()).updateTabBubble(anyInt(), anyBoolean());

        // Collapsing an expanded group with a dirty tab should show the group notification bubble,
        // and expanding should clear it.
        mStripLayoutHelper
                .getTabGroupObserverForTesting()
                .didChangeTabGroupCollapsed(
                        TAB_GROUP_ID_1, /* isCollapsed= */ true, /* animate= */ false);
        assertTrue(
                "Group notification bubble should show when collapsing with a dirty tab.",
                groupTitle.getNotificationBubbleShown());
        mStripLayoutHelper
                .getTabGroupObserverForTesting()
                .didChangeTabGroupCollapsed(
                        TAB_GROUP_ID_1, /* isCollapsed= */ false, /* animate= */ false);
        assertFalse(
                "Group notification bubble should clear when expanding.",
                groupTitle.getNotificationBubbleShown());

        // Collapsing with animate=true should preserve the tab resize animation rather than
        // snapping live tab widths before animating.
        CompositorAnimationHandler.setTestingMode(/* enabled= */ false);
        StripLayoutTab ungroupedTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[1];
        float widthBeforeCollapse = ungroupedTab.getWidth();
        mStripLayoutHelper
                .getTabGroupObserverForTesting()
                .didChangeTabGroupCollapsed(
                        TAB_GROUP_ID_1, /* isCollapsed= */ true, /* animate= */ true);
        assertTrue(
                "Group notification bubble should show when collapsing with a dirty tab.",
                groupTitle.getNotificationBubbleShown());
        assertNotNull(
                "Collapse resize animation should be running.",
                mStripLayoutHelper.getRunningAnimatorForTesting());
        assertEquals(
                "Ungrouped tab width should not snap before collapse animation runs.",
                widthBeforeCollapse,
                ungroupedTab.getWidth(),
                EPSILON);
        mStripLayoutHelper.finishAnimations();
        float widthAfterCollapse = ungroupedTab.getWidth();
        assertTrue(
                "Ungrouped tab width should expand after collapse animation finishes.",
                widthAfterCollapse > widthBeforeCollapse);

        // Expanding with animate=true should clear the group bubble without snapping live tab
        // widths before animating.
        mStripLayoutHelper
                .getTabGroupObserverForTesting()
                .didChangeTabGroupCollapsed(
                        TAB_GROUP_ID_1, /* isCollapsed= */ false, /* animate= */ true);
        assertFalse(
                "Group notification bubble should clear when expanding.",
                groupTitle.getNotificationBubbleShown());
        assertNotNull(
                "Expand resize animation should be running.",
                mStripLayoutHelper.getRunningAnimatorForTesting());
        assertEquals(
                "Ungrouped tab width should not snap before expand animation runs.",
                widthAfterCollapse,
                ungroupedTab.getWidth(),
                EPSILON);
        mStripLayoutHelper.finishAnimations();
        assertTrue(
                "Ungrouped tab width should shrink after expand animation finishes.",
                ungroupedTab.getWidth() < widthAfterCollapse);

        // Teardown should destroy and clear TabBubbler on strip group titles.
        mStripLayoutHelper.destroy();
        assertNull(
                "Notification bubbler should be cleared on strip teardown.",
                groupTitle.getTabBubbler());
        verify(mMessagingBackendService).removePersistentMessageObserver(any());
        verify(mDataSharingService).removeObserver(mSharingObserverCaptor.getValue());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.DATA_SHARING})
    public void testSharedGroupNotificationBubble_LateLayerTitleCacheAndCloseAllTabs() {
        when(mServiceStatus.isAllowedToJoin()).thenReturn(true);
        mStripLayoutHelper = createStripLayoutHelper(/* rtl= */ false, /* incognito= */ false);
        mModel.addTab("Tab 0");
        mModel.addTab("Tab 1");
        mModel.setIndex(1);
        groupTabs(0, 2, TAB_GROUP_ID_1);
        SavedTabGroup savedTabGroup = setupTabGroupSync(TAB_GROUP_ID_1);
        savedTabGroup.collaborationId = COLLABORATION_ID1;
        mSharedGroupTestHelper.mockGetGroupData(COLLABORATION_ID1, GROUP_MEMBER1, GROUP_MEMBER2);

        int tabId = mModel.getTabAt(0).getId();
        mockDirtyTabMessage(tabId, TAB_GROUP_ID_1);

        // setTabModel() + onTabStateInitialized() before setLayerTitleCache() should still sync
        // tab bubbles once LayerTitleCache is set.
        mStripLayoutHelper.setTabModel(mModel, mTabCreator, /* tabStateInitialized= */ false);
        mStripLayoutHelper.onTabStateInitialized();
        verify(mLayerTitleCache, never()).updateTabBubble(anyInt(), anyBoolean());
        mStripLayoutHelper.setLayerTitleCache(mLayerTitleCache);
        verify(mLayerTitleCache).updateTabBubble(tabId, /* showBubble= */ true);

        // Closing all tabs should destroy TabBubbler and clear group titles.
        StripLayoutGroupTitle groupTitle = mStripLayoutHelper.findGroupTitle(TAB_GROUP_ID_1);
        assertNotNull(groupTitle);
        assertNotNull(groupTitle.getTabBubbler());
        mModel.closeTabs(TabClosureParams.closeAllTabs().build());
        mStripLayoutHelper.willCloseAllTabs();
        assertNull(
                "Notification bubbler should be cleared when all tabs close.",
                groupTitle.getTabBubbler());
        assertEquals(0, mStripLayoutHelper.getStripLayoutViewsForTesting().length);
        assertNull(mStripLayoutHelper.findGroupTitle(TAB_GROUP_ID_1));
        verify(mMessagingBackendService).removePersistentMessageObserver(any());
        verify(mDataSharingService).addObserver(mSharingObserverCaptor.capture());
        verify(mDataSharingService).removeObserver(mSharingObserverCaptor.getValue());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DATA_SHARING)
    public void testSharedGroupStateDuringStripBuild_OnlyOneCollaborator_AvatarShow() {
        // Initialize shared tab group with only one collaborator during strip build.
        StripLayoutGroupTitle groupTitle =
                createCollaborationGroup(
                        /* multipleCollaborators= */ false,
                        /* duringStripBuild= */ true,
                        /* start= */ 0,
                        /* end= */ 1,
                        TAB_GROUP_ID_1);

        // Verify group shared and avatar resources are present when only one collaborator.
        verifySharedGroupState(groupTitle, true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DATA_SHARING)
    public void testSharedGroupStateDuringStripBuild_MultipleCollaborators_AvatarShow() {
        // Initialize shared tab group with multiple collaborators during strip build.
        StripLayoutGroupTitle groupTitle =
                createCollaborationGroup(
                        /* multipleCollaborators= */ true,
                        /* duringStripBuild= */ true,
                        /* start= */ 0,
                        /* end= */ 1,
                        TAB_GROUP_ID_1);

        // Verify group shared state is updated and avatar resource is initialized.
        verifySharedGroupState(groupTitle, true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DATA_SHARING)
    public void testSharedGroupStateOnGroupAdded_OnlyOneCollaborator_AvatarShow() {
        // Group shared but no other collaborator joined yet.
        StripLayoutGroupTitle groupTitle =
                createCollaborationGroup(
                        /* multipleCollaborators= */ false,
                        /* duringStripBuild= */ false,
                        /* start= */ 0,
                        /* end= */ 1,
                        TAB_GROUP_ID_1);

        // Verify group shared and avatar resources are present when only one collaborator.
        verifySharedGroupState(groupTitle, true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DATA_SHARING)
    public void testSharedGroupStateOnGroupChanged_OnlyOneCollaborator_AvatarShow() {
        // Group shared with multiple collaborators.
        StripLayoutGroupTitle groupTitle =
                createCollaborationGroup(
                        /* multipleCollaborators= */ true,
                        /* duringStripBuild= */ false,
                        /* start= */ 0,
                        /* end= */ 1,
                        TAB_GROUP_ID_1);

        // Verify group shared state is updated and avatar resource is initialized.
        verifySharedGroupState(groupTitle, true);

        // Group changed that only one collaborator remains.
        mSharingObserverCaptor
                .getValue()
                .onGroupChanged(
                        SharedGroupTestHelper.newGroupData(
                                COLLABORATION_ID1, SharedGroupTestHelper.GROUP_MEMBER1));

        // Verify group shared and avatar resources are present when only one collaborator.
        verifySharedGroupState(groupTitle, true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DATA_SHARING)
    public void testSharedGroupStateOnGroupChanged_MultipleCollaborators_AvatarShow() {
        // Group shared but no other collaborator joined yet.
        StripLayoutGroupTitle groupTitle =
                createCollaborationGroup(
                        /* multipleCollaborators= */ false,
                        /* duringStripBuild= */ false,
                        /* start= */ 0,
                        /* end= */ 1,
                        TAB_GROUP_ID_1);

        // Verify group shared and avatar resources are present when only one collaborator.
        verifySharedGroupState(groupTitle, true);

        // Populate face pile during SharedImageTilesCoordinator#updateCollaborationId.
        mSharedGroupTestHelper.mockGetGroupData(COLLABORATION_ID1, GROUP_MEMBER1, GROUP_MEMBER2);

        // Group changed that shared with multiple collaborators.
        mSharingObserverCaptor
                .getValue()
                .onGroupChanged(
                        SharedGroupTestHelper.newGroupData(
                                COLLABORATION_ID1,
                                SharedGroupTestHelper.GROUP_MEMBER1,
                                SharedGroupTestHelper.GROUP_MEMBER2));
        // 2 members + 1 member for single case.
        loadAvatarBitmap(3);

        // Verify group shared state is updated and avatar resource is initialized.
        verifySharedGroupState(groupTitle, true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DATA_SHARING)
    public void testSharedGroupStateOnGroupRemoved_AvatarNotShow() {
        StripLayoutGroupTitle groupTitle =
                createCollaborationGroup(
                        /* multipleCollaborators= */ true,
                        /* duringStripBuild= */ false,
                        /* start= */ 0,
                        /* end= */ 1,
                        TAB_GROUP_ID_1);

        // Verify group shared state is updated and avatar resource is initialized.
        verifySharedGroupState(groupTitle, true);

        // Show active tab and collapsed group notification bubbles before unsharing.
        int tabId = mModel.getTabAt(0).getId();
        mStripLayoutHelper.collapseTabGroupForTesting(groupTitle, /* isCollapsed= */ true);
        mStripLayoutHelper.updateTabStripNotificationBubble(
                Collections.singleton(tabId), /* hasUpdate= */ true);
        StripLayoutTab stripTab = mStripLayoutHelper.findTabById(tabId);
        assertNotNull(stripTab);
        assertTrue(groupTitle.getNotificationBubbleShown());
        assertTrue(stripTab.getNotificationBubbleShown());

        // Group removed after sync already cleared the group.
        when(mTabGroupSyncService.getGroup(new LocalTabGroupId(TAB_GROUP_ID_1))).thenReturn(null);
        mSharingObserverCaptor.getValue().onGroupRemoved(COLLABORATION_ID1);

        // Verify group unshared, avatar resources, and notification bubbles are cleared.
        verifySharedGroupState(groupTitle, false);
        assertFalse(
                "Group notification bubble should clear on unshare.",
                groupTitle.getNotificationBubbleShown());
        assertFalse(
                "Tab notification bubble should clear on unshare.",
                stripTab.getNotificationBubbleShown());
        verify(mLayerTitleCache).updateTabBubble(tabId, /* showBubble= */ false);
        verify(mMessagingBackendService).removePersistentMessageObserver(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DATA_SHARING)
    public void testSharedGroupObserver_DestroyedWhenGroupRemovedFromStrip() {
        createCollaborationGroup(
                /* multipleCollaborators= */ true,
                /* duringStripBuild= */ false,
                /* start= */ 0,
                /* end= */ 1,
                TAB_GROUP_ID_1);

        Tab tab = mModel.getTabAt(0);
        when(mModel.isTabInTabGroup(eq(tab))).thenReturn(false);
        when(tab.getTabGroupId()).thenReturn(null);
        when(mModel.containsTabGroup(TAB_GROUP_ID_1)).thenReturn(false);
        mStripLayoutHelper.rebuildStripViews();

        verify(mDataSharingService).removeObserver(mSharingObserverCaptor.getValue());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DATA_SHARING)
    public void testSharedGroupState_PreExistingGroupOnSetTabModelInitialized() {
        when(mServiceStatus.isAllowedToJoin()).thenReturn(true);
        mStripLayoutHelper = createStripLayoutHelper(/* rtl= */ false, /* incognito= */ false);
        mModel.addTab("Tab 0");
        mModel.addTab("Tab 1");
        mModel.setIndex(0);
        groupTabs(0, 1, TAB_GROUP_ID_1);
        SavedTabGroup savedTabGroup = setupTabGroupSync(TAB_GROUP_ID_1);
        savedTabGroup.collaborationId = COLLABORATION_ID1;
        mSharedGroupTestHelper.mockGetGroupData(COLLABORATION_ID1, GROUP_MEMBER1, GROUP_MEMBER2);

        mStripLayoutHelper.setTabModel(mModel, mTabCreator, /* tabStateInitialized= */ true);
        loadAvatarBitmap(2);
        StripLayoutGroupTitle groupTitle = mStripLayoutHelper.findGroupTitle(TAB_GROUP_ID_1);
        assertNotNull(groupTitle);
        verifySharedGroupState(groupTitle, true);
    }

    @Test
    public void testTabSelectionStateSet_whenTabModelSet() {
        mStripLayoutHelper = spy(createStripLayoutHelper(/* rtl= */ false, /* incognito= */ false));
        mModel.setIndex(0);
        when(mModel.getTabAt(0)).thenReturn(mTab);
        int tabId = 100;
        when(mTab.getId()).thenReturn(tabId);
        mStripLayoutHelper.setTabModel(mModel, mTabCreator, true);
        verify(mStripLayoutHelper, times(1))
                .tabSelected(anyLong(), eq(tabId), eq(Tab.INVALID_TAB_ID));
    }

    @Test
    public void testTabSelectionStateSet_whenTabStateInitialized() {
        mStripLayoutHelper = spy(createStripLayoutHelper(/* rtl= */ false, /* incognito= */ false));
        mModel.setIndex(0);
        when(mModel.getTabAt(0)).thenReturn(mTab);
        int tabId = 100;
        when(mTab.getId()).thenReturn(tabId);
        mStripLayoutHelper.setTabModel(mModel, mTabCreator, true);
        verify(mStripLayoutHelper, times(1))
                .tabSelected(anyLong(), eq(tabId), eq(Tab.INVALID_TAB_ID));
        mStripLayoutHelper.onTabStateInitialized();
        verify(mStripLayoutHelper, times(2))
                .tabSelected(anyLong(), eq(tabId), eq(Tab.INVALID_TAB_ID));
    }

    private void mockDirtyTabMessage(int tabId, TabGroupId tabGroupId) {
        PersistentMessage message = new PersistentMessage();
        message.type = PersistentNotificationType.DIRTY_TAB;
        message.attribution = new MessageAttribution();
        message.attribution.tabMetadata = new TabMessageMetadata();
        message.attribution.tabMetadata.localTabId = tabId;
        message.attribution.tabGroupMetadata = new TabGroupMessageMetadata();
        message.attribution.tabGroupMetadata.localTabGroupId = new LocalTabGroupId(tabGroupId);
        when(mMessagingBackendService.getMessagesForGroup(
                        any(), eq(PersistentNotificationType.DIRTY_TAB)))
                .thenReturn(List.of(message));
    }

    private SavedTabGroup setupTabGroupSync(TabGroupId tabGroupId) {
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.localId = new LocalTabGroupId(tabGroupId);
        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        SavedTabGroupTab savedTab2 = new SavedTabGroupTab();
        savedTabGroup.savedTabs = Arrays.asList(new SavedTabGroupTab[] {savedTab, savedTab2});
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {SYNC_ID1});
        when(mTabGroupSyncService.getGroup(SYNC_ID1)).thenReturn(savedTabGroup);
        when(mTabGroupSyncService.getGroup(savedTabGroup.localId)).thenReturn(savedTabGroup);
        when(mTabGroupSyncService.isRemoteDevice(any())).thenReturn(true);
        return savedTabGroup;
    }

    private StripLayoutGroupTitle createCollaborationGroup(
            boolean multipleCollaborators,
            boolean duringStripBuild,
            int start,
            int end,
            TabGroupId tabGroupId) {
        // Mock 5 tabs.
        when(mServiceStatus.isAllowedToJoin()).thenReturn(true);
        initializeTest(/* tabIndex= */ 3);
        resizeStrip(STRIP_WIDTH);
        if (multipleCollaborators) {
            mSharedGroupTestHelper.mockGetGroupData(
                    COLLABORATION_ID1, GROUP_MEMBER1, GROUP_MEMBER2);
        } else {
            mSharedGroupTestHelper.mockGetGroupData(COLLABORATION_ID1, GROUP_MEMBER1);
        }

        // Group the tabs and setup the tab group sync state.
        SavedTabGroup savedTabGroup = null;
        if (duringStripBuild) {
            // Do this before grouping the tabs for the case of building the strip to ensure we
            // emulate the state when building correctly.
            savedTabGroup = setupTabGroupSync(tabGroupId);
            savedTabGroup.collaborationId = COLLABORATION_ID1;
            groupTabs(start, end, tabGroupId);
        } else {
            groupTabs(start, end, tabGroupId);
            savedTabGroup = setupTabGroupSync(tabGroupId);
        }
        verify(mDataSharingService).addObserver(mSharingObserverCaptor.capture());

        // Verify group title is present.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_TITLE, views[0], instanceOf(StripLayoutGroupTitle.class));
        StripLayoutGroupTitle groupTitle = ((StripLayoutGroupTitle) views[0]);
        @TabGroupColorId int color = TabGroupColorId.GREY;
        groupTitle.updateTint(color);

        if (multipleCollaborators) {
            if (!duringStripBuild) {
                // Collaboration group added through Data sharing observer.
                savedTabGroup.collaborationId = COLLABORATION_ID1;
                mSharingObserverCaptor
                        .getValue()
                        .onGroupAdded(
                                SharedGroupTestHelper.newGroupData(
                                        COLLABORATION_ID1,
                                        SharedGroupTestHelper.GROUP_MEMBER1,
                                        SharedGroupTestHelper.GROUP_MEMBER2));
            }
            loadAvatarBitmap(2);
        } else {
            if (!duringStripBuild) {
                // Collaboration group added through Data sharing observer.
                savedTabGroup.collaborationId = COLLABORATION_ID1;
                mSharingObserverCaptor
                        .getValue()
                        .onGroupAdded(
                                SharedGroupTestHelper.newGroupData(
                                        COLLABORATION_ID1, SharedGroupTestHelper.GROUP_MEMBER1));
            }
            loadAvatarBitmap(1);
        }
        return groupTitle;
    }

    private void loadAvatarBitmap(int callCount) {
        ArgumentCaptor<DataSharingAvatarBitmapConfig> configCaptor =
                ArgumentCaptor.forClass(DataSharingAvatarBitmapConfig.class);
        verify(mDataSharingUiDelegate, times(callCount)).getAvatarBitmap(configCaptor.capture());
        for (var item : configCaptor.getAllValues()) {
            item.getDataSharingAvatarCallback().onAvatarLoaded(mAvatarBitmap);
        }
    }

    private void verifySharedGroupState(StripLayoutGroupTitle groupTitle, boolean shouldShare) {
        if (shouldShare) {
            assertTrue("Group should be shared.", groupTitle.isGroupShared());
            assertNotNull(
                    "SharedImageTilesCoordinator for shared group should be initialized",
                    groupTitle.getSharedImageTilesCoordinatorForTesting());
            assertNotNull(
                    "Avatar resource for shared group should be initialized",
                    groupTitle.getAvatarResourceForTesting());
            assertNotNull(
                    "Notification bubbler for shared group should be initialized",
                    groupTitle.getTabBubbler());
        } else {
            assertFalse("Group should be unshared.", groupTitle.isGroupShared());
            assertNull(
                    "SharedImageTilesCoordinator for shared group should be cleared",
                    groupTitle.getSharedImageTilesCoordinatorForTesting());
            assertNull(
                    "Avatar resource for shared group should be cleared",
                    groupTitle.getAvatarResourceForTesting());
            assertNull(
                    "Notification bubbler for shared group should be cleared",
                    groupTitle.getTabBubbler());
        }
    }

    @Test
    public void testTabClosed() {
        // Initialize with 10 tabs.
        int tabCount = 10;
        setupForAnimations();
        initializeTest(/* tabIndex= */ 0, tabCount);
        resizeStrip(STRIP_WIDTH);

        // Remove tab from model and verify that the tab strip has not yet updated.
        int closedTabId = 1;
        int expectedNumTabs = tabCount;
        Tab tab = mModel.getTabAt(closedTabId);
        mModel.getTabRemover()
                .closeTabs(TabClosureParams.closeTab(tab).build(), /* allowDialog= */ false);
        assertEquals(
                "Tab strip should not yet have changed.",
                expectedNumTabs,
                mStripLayoutHelper.getStripLayoutTabsForTesting().length);

        // Trigger update and verify the tab strip matches the tab model.
        expectedNumTabs = 9;
        mStripLayoutHelper.tabClosed(tab);
        mStripLayoutHelper.finishAnimations();
        assertEquals(
                "Tab strip should match tab model.",
                expectedNumTabs,
                mStripLayoutHelper.getStripLayoutTabsForTesting().length);
        verify(mUpdateHost, times(6)).requestUpdate();
        verify(mUpdateHost, times(4)).requestUpdate(any());
    }

    @Test
    public void testTabClosing_OnlyOneTabOpen_CloseButtonClickedWithTouchInput_AllowUndo() {
        testUndoDuringTabClosing(
                /* tabCount= */ 1,
                MotionEventUtils.MOTION_EVENT_BUTTON_NONE,
                /* shouldAllowUndo= */ true);
    }

    @Test
    public void
            testTabClosing_OnlyOneTabOpen_CloseButtonClickedWithPeripheralButton_DisallowUndo() {
        testUndoDuringTabClosing(
                /* tabCount= */ 1, MotionEvent.BUTTON_PRIMARY, /* shouldAllowUndo= */ false);
    }

    @Test
    public void testTabClosing_MultipleTabsOpen_CloseButtonClickedWithTouchInput_AllowUndo() {
        testUndoDuringTabClosing(
                /* tabCount= */ 15,
                MotionEventUtils.MOTION_EVENT_BUTTON_NONE,
                /* shouldAllowUndo= */ true);
    }

    @Test
    public void
            testTabClosing_MultipleTabsOpen_CloseButtonClickedWithPeripheralButton_DisallowUndo() {
        testUndoDuringTabClosing(
                /* tabCount= */ 15, MotionEvent.BUTTON_PRIMARY, /* shouldAllowUndo= */ false);
    }

    /**
     * Tests the "allowUndo" behavior during {@link
     * StripLayoutHelper#handleCloseButtonClick(StripLayoutTab, int)}.
     *
     * @param tabCount number of tabs to set up.
     * @param motionEventButtonState parameter for {@link
     *     StripLayoutHelper#handleCloseButtonClick(StripLayoutTab, int)}
     * @param shouldAllowUndo whether to allow undo tab closure; this is a field in {@link
     *     TabClosureParams} for {@link TabRemover}.
     */
    private void testUndoDuringTabClosing(
            int tabCount, int motionEventButtonState, boolean shouldAllowUndo) {
        // Setup
        int selectedTabIndex = tabCount - 1;
        initializeTest(selectedTabIndex, tabCount);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        resizeStrip(STRIP_WIDTH);
        setupForAnimations();
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Act
        mStripLayoutHelper.handleCloseButtonClick(tabs[selectedTabIndex], motionEventButtonState);
        mStripLayoutHelper.finishAnimations(); // end the closing animation

        // Assert
        assertNotNull(mTabRemover.mLastParamsForPrepareCloseTabs);
        assertEquals(shouldAllowUndo, mTabRemover.mLastParamsForPrepareCloseTabs.allowUndo);
        assertNotNull(mTabRemover.mLastParamsForForceCloseTabs);
        assertEquals(shouldAllowUndo, mTabRemover.mLastParamsForForceCloseTabs.allowUndo);
    }

    @Test
    public void testTabClosing_UpdateDrawProperties_NoTabResize() {
        float expectedDrawX = 10.f; // offsetXLeft(10)
        doTestTabClosingUpdateDrawProperties(
                /* tabCount= */ 15, /* closingIndex= */ 14, expectedDrawX, TAB_WIDTH_SMALL);
    }

    @Test
    public void testTabClosing_UpdateDrawProperties_TabResize() {
        float expectedDrawX = 10.f; // offsetXLeft(10)
        // availableSize = width(800) - NTB(32) - endPadding(8) - offsetXLeft(10) - offsetXRight(20)
        // = 730
        // expectedWidth = (availableSize(730) + 2 * overlap(28)) / 3  = 262
        float expectedWidth = 262.f;
        doTestTabClosingUpdateDrawProperties(
                /* tabCount= */ 4, /* closingIndex= */ 2, expectedDrawX, expectedWidth);
    }

    private void doTestTabClosingUpdateDrawProperties(
            int tabCount, int closingIndex, float expectedDrawX, float expectedWidth) {
        // Arrange
        initializeTest(/* tabIndex= */ 3, tabCount);
        resizeStrip(STRIP_WIDTH);
        setupForAnimations();

        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Act: Fake the tab closure.
        closeTabAt(closingIndex);

        // Assert: Tab is closed.
        int expectedTabCount = tabCount - 1;
        assertEquals(expectedTabCount, mStripLayoutHelper.getStripLayoutTabsForTesting().length);

        // Assert: Animations completed. The tab width and drawX may have changed.
        StripLayoutTab[] updatedTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        for (int i = 0; i < updatedTabs.length; i++) {
            StripLayoutTab stripTab = updatedTabs[i];
            assertEquals("Unexpected tab width.", expectedWidth, stripTab.getWidth(), EPSILON);
            assertEquals("Unexpected tab position.", expectedDrawX, stripTab.getDrawX(), EPSILON);
            expectedDrawX += (expectedWidth - TAB_OVERLAP_WIDTH_DP);
        }
    }

    @Test
    public void testTabClosingClearsTabHoverState() {
        initializeTabHoverTest();
        var tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();

        // Hover on tabs[2], and close it.
        int index = 2;
        mStripLayoutHelper.updateLastHoveredView(tabs[index]);
        assertEquals(View.VISIBLE, mTabHoverCardView.getVisibility());

        // Fake the tab closure.
        closeTabAt(index);

        assertEquals(View.GONE, mTabHoverCardView.getVisibility());
    }

    private void verifyPendingMouseTabClosure(boolean expectedPendingMouseTabClosure) {
        assertEquals(
                "Unexpected pending mouse tab closure state.",
                expectedPendingMouseTabClosure,
                mStripLayoutHelper.getPendingMouseTabClosureForTesting());
    }

    @Test
    public void testPendingMouseTabClosure_SetOnClose() {
        // Initialize.
        initializeTest(/* tabIndex= */ 0);

        // Fake a closure from mouse click.
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        mStripLayoutHelper.handleCloseButtonClick(tabs[0], MotionEvent.BUTTON_PRIMARY);

        // Verify state is set.
        verifyPendingMouseTabClosure(/* expectedPendingMouseTabClosure= */ true);
    }

    @Test
    public void testPendingMouseTabClosure_SetOnClose_TertiaryButton() {
        // Initialize.
        initializeTest(/* tabIndex= */ 0);

        // Fake a closure from middle-click / 3-finger click.
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        mStripLayoutHelper.handleCloseButtonClick(tabs[0], MotionEvent.BUTTON_TERTIARY);

        // Verify state is set.
        verifyPendingMouseTabClosure(/* expectedPendingMouseTabClosure= */ true);
    }

    @Test
    public void testPendingMouseTabClosure_ClearOnTabClosure() {
        // Initialize and mark a pending a mouse tab closure.
        setupForAnimations();
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.setPendingMouseTabClosureForTesting(true);

        // Fake a tab closure.
        closeTabAt(/* index= */ 0);

        // Verify state is cleared.
        verifyPendingMouseTabClosure(/* expectedPendingMouseTabClosure= */ false);
    }

    @Test
    public void testHandleCloseButtonClick_TabMissingFromModel() {
        initializeTest(/* tabIndex= */ 0);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        when(mModel.getTabById(tabs[0].getTabId())).thenReturn(null);

        mStripLayoutHelper.handleCloseButtonClick(tabs[0], MotionEvent.BUTTON_PRIMARY);

        verify(mTabRemover, never()).closeTabs(any(), anyBoolean(), any());
        verifyPendingMouseTabClosure(/* expectedPendingMouseTabClosure= */ false);
    }

    @Test
    public void testTabClosed_DuringRunningCloseAnimation_MarksTabDying() {
        CompositorAnimationHandler.setTestingMode(/* enabled= */ false);
        initializeTest(/* tabIndex= */ 0);
        resizeStrip(STRIP_WIDTH);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        Tab firstTab = mModel.getTabAt(0);
        Tab secondTab = mModel.getTabAt(1);
        StripLayoutTab secondStripTab = tabs[1];

        // Start a close animation for the first tab.
        mModel.closeTabs(TabClosureParams.closeTab(firstTab).build());
        mStripLayoutHelper.tabClosed(firstTab);
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        Animator runningAnimator = mStripLayoutHelper.getRunningAnimatorForTesting();
        assertNotNull(runningAnimator);
        assertTrue(runningAnimator.isRunning());

        // Close a second tab while the first close animation is still running.
        mModel.closeTabs(TabClosureParams.closeTab(secondTab).build());
        mStripLayoutHelper.tabClosed(secondTab);

        // Even though the removed view leaves the strip, cached accessibility views check
        // isDying().
        assertTrue(secondStripTab.isDying());
    }

    @Test
    public void testPendingMouseTabClosure_SuppressResize() {
        // Initialize and mark a pending a mouse tab closure.
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.onSizeChanged(STRIP_WIDTH, STRIP_HEIGHT, false, TIMESTAMP, 0, 0, 0);
        mStripLayoutHelper.setPendingMouseTabClosureForTesting(true);

        // Attempt a resize.
        mStripLayoutHelper.resizeTabStrip(/* tabToAnimate= */ null, /* tabAddedAnimation= */ false);

        // Verify resize was suppressed.
        verifyPendingMouseTabClosure(/* expectedPendingMouseTabClosure= */ true);
        assertNull(
                "Resize animation should not be running.",
                mStripLayoutHelper.getRunningAnimatorForTesting());
    }

    @Test
    public void testPendingMouseTabClosure_ResizeOnHoverExit_InTabStrip() {
        // Initialize and mark a pending a mouse tab closure.
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.onSizeChanged(STRIP_WIDTH, STRIP_HEIGHT, false, TIMESTAMP, 0, 0, 0);
        mStripLayoutHelper.setPendingMouseTabClosureForTesting(true);

        // Notify a hover exit event occurred in the tab strip.
        mStripLayoutHelper.onHoverExit(/* inTabStrip= */ true);

        // Verify suppressed resize state was not cleared.
        verifyPendingMouseTabClosure(/* expectedPendingMouseTabClosure= */ true);
        assertNull(
                "Resize animation should not be running.",
                mStripLayoutHelper.getRunningAnimatorForTesting());
    }

    @Test
    public void testPendingMouseTabClosure_ResizeOnHoverExit_NotInTabStrip() {
        // Initialize and mark a pending a mouse tab closure.
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.onSizeChanged(STRIP_WIDTH, STRIP_HEIGHT, false, TIMESTAMP, 0, 0, 0);
        mStripLayoutHelper.setPendingMouseTabClosureForTesting(true);

        // Notify a hover exit event occurred outside the tab strip.
        mStripLayoutHelper.onHoverExit(/* inTabStrip= */ false);

        // Verify suppressed resize state was cleared.
        verifyPendingMouseTabClosure(/* expectedPendingMouseTabClosure= */ false);
        assertNotNull(
                "Resize animation should be running.",
                mStripLayoutHelper.getRunningAnimatorForTesting());
    }

    @Test
    public void testChangingModelClearsTabHoverState() {
        // Initialize hover card, then hover on a tab.
        initializeTabHoverTest();
        mStripLayoutHelper.updateLastHoveredView(
                mStripLayoutHelper.getStripLayoutTabsForTesting()[0]);
        assertEquals(View.VISIBLE, mTabHoverCardView.getVisibility());

        // Now switch to a different tab model.
        mStripLayoutHelper.tabModelSelected(false);

        // Assert that the hover card view is closed and the last hovered tab is null.
        assertEquals(View.GONE, mTabHoverCardView.getVisibility());
        assertNull(mStripLayoutHelper.getLastHoveredTab());
    }

    @Test
    public void testClickingClearsTabHoverState() {
        // Initialize hover card, then hover on a tab.
        initializeTabHoverTest();
        StripLayoutTab hoveredTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[0];
        mStripLayoutHelper.updateLastHoveredView(hoveredTab);
        assertEquals(View.VISIBLE, mTabHoverCardView.getVisibility());

        // Now click on the tab that's originating the hovercard.
        mStripLayoutHelper.click(1000L, hoveredTab.getDrawX() + 1, hoveredTab.getDrawY() + 1, 0, 0);

        // Assert that the hover card view is closed and the last hovered tab is null.
        assertEquals(View.GONE, mTabHoverCardView.getVisibility());
        assertNull(mStripLayoutHelper.getLastHoveredTab());
    }

    @Test
    public void testRightClickingClearsTabHoverState() {
        // Initialize hover card, then hover on a tab.
        initializeTabHoverTest();
        StripLayoutTab hoveredTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[0];
        mStripLayoutHelper.updateLastHoveredView(hoveredTab);
        assertEquals(View.VISIBLE, mTabHoverCardView.getVisibility());

        // Set up things necessary for right-click.
        setupForIndividualTabContextMenu();

        // Now right-click on the tab that's originating the hovercard.
        mStripLayoutHelper.click(
                1000L,
                hoveredTab.getDrawX() + 1,
                hoveredTab.getDrawY() + 1,
                MotionEvent.BUTTON_SECONDARY,
                0);

        // Assert that the hover card view is closed and the last hovered tab is null.
        assertEquals(View.GONE, mTabHoverCardView.getVisibility());
        assertNull(mStripLayoutHelper.getLastHoveredTab());
    }

    @Test
    public void testFlingLeft() {
        // Arrange
        initializeTest(/* tabIndex= */ 11, /* numTabs= */ 12);
        // Disable the padding as changing the visible width change the existing expected fling
        // distance.
        mStripLayoutHelper.onSizeChanged(STRIP_WIDTH, STRIP_HEIGHT, false, TIMESTAMP, 0, 0, 0);
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        mStripLayoutHelper.setScrollOffsetForTesting(-150);

        // Act: Perform a fling and update layout.
        float velocityX = -7000f;
        // The velocityX value is used to calculate the scroller.finalX value.
        mStripLayoutHelper.fling(TIMESTAMP, velocityX);
        // This will use the scroller.finalX value to update the scrollOffset. The timestamp
        // value here will determine the fling duration and affects the final offset value.
        mStripLayoutHelper.updateLayout(TIMESTAMP + 10);

        // Assert: Final scrollOffset.
        // The calculation of this value is done using the velocity. The velocity along a friction
        // constant is used to calculate deceleration and distance. That together with the animation
        // duration determines the final scroll offset position.
        float expectedOffset = -220.f;
        assertEquals(
                "Unexpected scroll offset.",
                expectedOffset,
                mStripLayoutHelper.getScrollOffset(),
                0.0);
    }

    @Test
    public void testFlingRight() {
        // Arrange
        initializeTest(/* tabIndex= */ 10, /* numTabs= */ 11);
        // Disable the padding as changing the visible width change the existing expected fling
        // distance.
        mStripLayoutHelper.onSizeChanged(STRIP_WIDTH, STRIP_HEIGHT, false, TIMESTAMP, 0, 0, 0);
        // When updateLayout is called for the first time, bringActiveTabToVisibleArea() method is
        // invoked. That also affects the scrollOffset value. So we call updateLayout before
        // performing a fling so that bringActiveTabToVisibleArea() isn't called after the fling.
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        mStripLayoutHelper.setScrollOffsetForTesting(-150);

        // Act: Perform a fling and update layout.
        float velocity = 5000f;
        // The velocityX value is used to calculate the scroller.finalX value.
        mStripLayoutHelper.fling(TIMESTAMP, velocity);
        // This will use the scroller.finalX value to update the scrollOffset. The timestamp
        // value here will determine the fling duration and affects the final offset value.
        mStripLayoutHelper.updateLayout(TIMESTAMP + 20);

        // Assert: Final scrollOffset.
        // The calculation of this value is done using the velocity. The velocity along a friction
        // constant is used to calculate deceleration and distance. That together with the animation
        // duration determines the final scroll offset position.
        float expectedOffset = -48.f;
        assertEquals(
                "Unexpected scroll offset.",
                expectedOffset,
                mStripLayoutHelper.getScrollOffset(),
                0.0);
    }

    @Test
    @Feature("Tab Group Context Menu")
    public void testFling_WithContextMenu() {
        // Arrange
        initializeTest(/* tabIndex= */ 10, /* numTabs= */ 11);
        groupTabs(0, 1, TAB_GROUP_ID_1);
        setupForGroupContextMenu();
        when(mTabGroupContextMenuCoordinator.isMenuShowing()).thenReturn(true);
        // Disable the padding as changing the visible width change the existing expected fling
        // distance.
        mStripLayoutHelper.onSizeChanged(STRIP_WIDTH, STRIP_HEIGHT, false, TIMESTAMP, 0, 0, 0);
        // When updateLayout is called for the first time, bringActiveTabToVisibleArea() method is
        // invoked. That also affects the scrollOffset value. So we call updateLayout before
        // performing a fling so that bringActiveTabToVisibleArea() isn't called after the fling.
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Set initial scroll offset.
        float initialScrollOffset = -150;
        mStripLayoutHelper.setScrollOffsetForTesting(initialScrollOffset);

        // Act: Perform a fling and update layout.
        float velocity = 5000f;
        // The velocityX value is used to calculate the scroller.finalX value.
        mStripLayoutHelper.fling(TIMESTAMP, velocity);
        // This will use the scroller.finalX value to update the scrollOffset. The timestamp
        // value here will determine the fling duration and affects the final offset value.
        mStripLayoutHelper.updateLayout(TIMESTAMP + 20);

        // Assert: Final scrollOffset. Should not have moved as context menu is showing.
        assertEquals(
                "Unexpected scroll offset.",
                initialScrollOffset,
                mStripLayoutHelper.getScrollOffset(),
                0.0);
    }

    @Test
    public void testDrag_UpdatesScrollOffset_ScrollingStrip() {
        // Arrange
        initializeTest(/* tabIndex= */ 13, /* numTabs= */ 14);
        resizeStrip(STRIP_WIDTH);
        // When updateLayout is called for the first time, bringActiveTabToVisibleArea() method is
        // invoked. That also affects the scrollOffset value. So we call updateLayout before
        // performing a fling so that bringActiveTabToVisibleArea() isn't called after the fling.
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        mStripLayoutHelper.setScrollOffsetForTesting(-150);

        // Act: Drag and update layout.
        float dragDeltaX = -200.f;
        mStripLayoutHelper.drag(374.74f, 24.276f, dragDeltaX);

        float expectedOffset = -350; // mScrollOffset + dragDeltaX = -200 - 150 = -350
        // Assert scroll offset position.
        assertEquals(
                "Unexpected scroll offset.",
                expectedOffset,
                mStripLayoutHelper.getScrollOffset(),
                0.0);
        // Reorder mode is disabled for scrolling strip.
        assertFalse(mStripLayoutHelper.getInReorderModeForTesting());
    }

    @Test
    public void testPlaceholderStripLayout_NoTabModel() {
        // Create StripLayoutHelper and mark that after tabs finish restoring, there will be five
        // tabs, where the third tab will be the active tab.
        mStripLayoutHelper = createStripLayoutHelper(false, false);
        mStripLayoutHelper.setTabModelStartupInfo(5, 2, false);

        // Verify there are 5 placeholders.
        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertTrue("Tab at position 0 should be a placeholder.", stripTabs[0].getIsPlaceholder());
        assertTrue("Tab at position 1 should be a placeholder.", stripTabs[1].getIsPlaceholder());
        assertTrue("Tab at position 2 should be a placeholder.", stripTabs[2].getIsPlaceholder());
        assertTrue("Tab at position 3 should be a placeholder.", stripTabs[3].getIsPlaceholder());
        assertTrue("Tab at position 4 should be a placeholder.", stripTabs[4].getIsPlaceholder());
    }

    @Test
    public void testPlaceholderStripLayout_PrepareOnSetTabModel() {
        // Create StripLayoutHelper and mark that after tabs finish restoring, there will be five
        // tabs, where the third tab will be the active tab.
        mStripLayoutHelper = createStripLayoutHelper(false, false);
        mStripLayoutHelper.setTabModelStartupInfo(5, 2, false);

        // Mock a tab model and set it in the StripLayoutHelper.
        int expectedActiveTabId = 0;
        MockTabModel tabModel = new MockTabModel(mProfile, null);
        tabModel.addTab(expectedActiveTabId);
        tabModel.setIndex(0, TabSelectionType.FROM_NEW);
        tabModel.setActive(true);
        mStripLayoutHelper.setTabModel(tabModel, mTabCreator, false);

        // Verify that the real and placeholder strip tabs were generated in the correct indices.
        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertTrue("Tab at position 0 should be a placeholder.", stripTabs[0].getIsPlaceholder());
        assertTrue("Tab at position 1 should be a placeholder.", stripTabs[1].getIsPlaceholder());
        assertFalse(
                "Tab at position 2 should not be a placeholder.", stripTabs[2].getIsPlaceholder());
        assertEquals(
                "Tab at position 2 should be the same from the mock.",
                expectedActiveTabId,
                stripTabs[2].getTabId());
        assertTrue("Tab at position 3 should be a placeholder.", stripTabs[3].getIsPlaceholder());
        assertTrue("Tab at position 4 should be a placeholder.", stripTabs[4].getIsPlaceholder());
    }

    @Test
    public void testPlaceholderStripLayout_PrepareOnSetTabModelInfo() {
        // Create StripLayoutHelper and mock a tab model and set it in the StripLayoutHelper.
        int expectedActiveTabId = 0;
        MockTabModel tabModel = new MockTabModel(mProfile, null);
        tabModel.addTab(expectedActiveTabId);
        tabModel.setIndex(0, TabSelectionType.FROM_NEW);
        tabModel.setActive(true);
        mStripLayoutHelper = createStripLayoutHelper(false, false);
        mStripLayoutHelper.setTabModel(tabModel, mTabCreator, false);

        // Verify that there are no placeholders yet.
        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertEquals("There should be no placeholders yet.", 0, stripTabs.length);

        // Mark that after tabs finish restoring, there will be five tabs, where the third tab will
        // be the active tab.
        mStripLayoutHelper.setTabModelStartupInfo(5, 2, false);

        // Verify that the real and placeholder strip tabs were generated in the correct indices.
        stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertTrue("Tab at position 0 should be a placeholder.", stripTabs[0].getIsPlaceholder());
        assertTrue("Tab at position 1 should be a placeholder.", stripTabs[1].getIsPlaceholder());
        assertFalse(
                "Tab at position 2 should not be a placeholder.", stripTabs[2].getIsPlaceholder());
        assertEquals(
                "Tab at position 2 should be the same from the mock.",
                expectedActiveTabId,
                stripTabs[2].getTabId());
        assertTrue("Tab at position 3 should be a placeholder.", stripTabs[3].getIsPlaceholder());
        assertTrue("Tab at position 4 should be a placeholder.", stripTabs[4].getIsPlaceholder());
    }

    @Test
    public void testPlaceholderStripLayout_TabCreated() {
        // Create StripLayoutHelper and mark that after tabs finish restoring, there will be five
        // tabs, where the third tab will be the active tab.
        mStripLayoutHelper = createStripLayoutHelper(false, false);
        mStripLayoutHelper.setTabModelStartupInfo(5, 2, false);

        // Mock a tab model and set it in the StripLayoutHelper.
        int expectedActiveTabId = 0;
        MockTabModel tabModel = new MockTabModel(mProfile, null);
        tabModel.addTab(expectedActiveTabId);
        tabModel.setIndex(0, TabSelectionType.FROM_NEW);
        tabModel.setActive(true);
        mStripLayoutHelper.setTabModel(tabModel, mTabCreator, false);

        // Mark that a tab was restored.
        int expectedRestoredTabId = 1;
        tabModel.addTab(
                new MockTab(expectedRestoredTabId, mProfile),
                0,
                TabLaunchType.FROM_RESTORE,
                TabCreationState.FROZEN_ON_RESTORE);
        mStripLayoutHelper.tabCreated(TIMESTAMP, expectedRestoredTabId, false, false, true);

        // Verify that the third (active) and first tab are real.
        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertFalse(
                "Tab at position 0 should not be a placeholder.", stripTabs[0].getIsPlaceholder());
        assertEquals(
                "Tab at position 0 should be the same from the mock.",
                expectedRestoredTabId,
                stripTabs[0].getTabId());
        assertTrue("Tab at position 1 should be a placeholder.", stripTabs[1].getIsPlaceholder());
        assertFalse(
                "Tab at position 2 should not be a placeholder.", stripTabs[2].getIsPlaceholder());
        assertEquals(
                "Tab at position 2 should be the same from the mock.",
                expectedActiveTabId,
                stripTabs[2].getTabId());
        assertTrue("Tab at position 3 should be a placeholder.", stripTabs[3].getIsPlaceholder());
        assertTrue("Tab at position 4 should be a placeholder.", stripTabs[4].getIsPlaceholder());
    }

    @Test
    public void testPlaceholderStripLayout_OnTabStateInitialized() {
        // Create StripLayoutHelper and mark that after tabs finish restoring, there will be five
        // tabs, where the third tab will be the active tab.
        mStripLayoutHelper = createStripLayoutHelper(false, false);
        mStripLayoutHelper.setTabModelStartupInfo(5, 2, false);

        // Mock a tab model and set it in the StripLayoutHelper.
        MockTabModel tabModel = new MockTabModel(mProfile, null);
        tabModel.setActive(true);
        mStripLayoutHelper.setTabModel(tabModel, mTabCreator, false);

        // Verify there are placeholders.
        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertTrue("Tab at position 0 should be a placeholder.", stripTabs[0].getIsPlaceholder());
        assertTrue("Tab at position 1 should be a placeholder.", stripTabs[1].getIsPlaceholder());
        assertTrue("Tab at position 2 should be a placeholder.", stripTabs[2].getIsPlaceholder());
        assertTrue("Tab at position 3 should be a placeholder.", stripTabs[3].getIsPlaceholder());
        assertTrue("Tab at position 4 should be a placeholder.", stripTabs[4].getIsPlaceholder());

        // Add the remaining tabs and mark that the tab state is finished initializing.
        tabModel.addTab(0);
        tabModel.addTab(1);
        tabModel.addTab(2);
        tabModel.addTab(3);
        tabModel.addTab(4);
        tabModel.setIndex(2, TabSelectionType.FROM_NEW);
        mStripLayoutHelper.onTabStateInitialized();

        // Verify the placeholders have been replaced.
        stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertFalse(
                "Tab at position 0 should not be a placeholder.", stripTabs[0].getIsPlaceholder());
        assertFalse(
                "Tab at position 1 should not be a placeholder.", stripTabs[1].getIsPlaceholder());
        assertFalse(
                "Tab at position 2 should not be a placeholder.", stripTabs[2].getIsPlaceholder());
        assertFalse(
                "Tab at position 3 should not be a placeholder.", stripTabs[3].getIsPlaceholder());
        assertFalse(
                "Tab at position 4 should not be a placeholder.", stripTabs[4].getIsPlaceholder());
    }

    @Test
    public void testPlaceholderStripLayout_ReorderBeforeTabStateInitialized() {
        // Setup drag drop state.
        setupDragDropState();

        // Create StripLayoutHelper and mark that after tabs finish restoring, there will be five
        // tabs, where the third tab will be the active tab.
        mStripLayoutHelper = createStripLayoutHelper(false, false);
        mStripLayoutHelper.setTabModelStartupInfo(5, 2, false);

        // Attempt to start a reorder and verify that we don't start it.
        mStripLayoutHelper.startReorderModeAtIndexForTesting(0);
        assertFalse(
                "Should not start reorder mode before tab restore finishes.",
                mStripLayoutHelper.getInReorderModeForTesting());
    }

    @Test
    public void testPlaceholderStripLayout_DragBeforeTabStateInitialized() {
        // Create StripLayoutHelper and mark that after tabs finish restoring, there will be five
        // tabs, where the third tab will be the active tab.
        mStripLayoutHelper = createStripLayoutHelper(false, false);
        mStripLayoutHelper.setTabModelStartupInfo(5, 2, false);

        // Attempt to start a drag and drop and verify that we don't start it.
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        mStripLayoutHelper.startDragAndDropTabForTesting(tabs[2], DRAG_START_POINT);
        verify(mTabStripDragHandler, never())
                .startTabDragAction(any(), any(), any(), anyFloat(), anyFloat());
    }

    @Test
    public void testPlaceholderStripLayout_ScrollOnStartup() {
        // Create StripLayoutHelper and mark that after tabs finish restoring, there will be 20
        // tabs, where the last tab will be the active tab.
        mStripLayoutHelper = createStripLayoutHelper(false, false);
        mStripLayoutHelper.setTabModelStartupInfo(20, 19, false);
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Mock a tab model and set it in the StripLayoutHelper.
        MockTabModel tabModel = new MockTabModel(mProfile, null);
        tabModel.setActive(true);
        mStripLayoutHelper.setTabModel(tabModel, mTabCreator, false);
        assertEquals("Offset should be 0.", 0, mStripLayoutHelper.getScrollOffset(), EPSILON);

        // Set size.
        resizeStrip(STRIP_WIDTH);
        assertNotEquals(
                "Offset should have changed.", 0, mStripLayoutHelper.getScrollOffset(), EPSILON);
    }

    @Test
    public void testPlaceholderStripLayout_CreatedTabOnStartup() {
        // Create StripLayoutHelper and mark that after tabs finish restoring, there will be five
        // tabs, where the third tab will be the active tab.
        mStripLayoutHelper = createStripLayoutHelper(false, false);
        mStripLayoutHelper.setTabModelStartupInfo(5, 2, true);

        // Mock a tab model and set it in the StripLayoutHelper.
        int expectedCreatedTabId = 4;
        MockTabModel tabModel = new MockTabModel(mProfile, null);
        tabModel.addTab(expectedCreatedTabId);
        tabModel.setIndex(0, TabSelectionType.FROM_NEW);
        tabModel.setActive(true);
        mStripLayoutHelper.setTabModel(tabModel, mTabCreator, false);

        // Verify that the fifth (tab created from "intent") is real.
        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertTrue("Tab at position 0 should be a placeholder.", stripTabs[0].getIsPlaceholder());
        assertTrue("Tab at position 1 should be a placeholder.", stripTabs[1].getIsPlaceholder());
        assertTrue("Tab at position 2 should be a placeholder.", stripTabs[2].getIsPlaceholder());
        assertTrue("Tab at position 3 should be a placeholder.", stripTabs[3].getIsPlaceholder());
        assertFalse(
                "Tab at position 4 should not be a placeholder.", stripTabs[4].getIsPlaceholder());
        assertEquals(
                "Tab at position 4 should be the same from the mock.",
                expectedCreatedTabId,
                stripTabs[4].getTabId());
    }

    @Test
    public void testPlaceholderStripLayout_MoreModelTabsThanPlaceholders() {
        mStripLayoutHelper = createStripLayoutHelper(false, false);
        mStripLayoutHelper.setTabModelStartupInfo(
                /* tabCountOnStartup= */ 2,
                /* activeTabIndexOnStartup= */ 0,
                /* createdTabOnStartup= */ false);

        MockTabModel tabModel = new MockTabModel(mProfile, null);
        tabModel.addTab(0);
        tabModel.addTab(1);
        tabModel.addTab(2);
        tabModel.setIndex(0, TabSelectionType.FROM_NEW);
        tabModel.setActive(true);

        mStripLayoutHelper.setTabModel(tabModel, mTabCreator, /* tabStateInitialized= */ false);

        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertEquals(2, stripTabs.length);
        assertFalse(stripTabs[0].getIsPlaceholder());
        assertFalse(stripTabs[1].getIsPlaceholder());
        assertEquals(0, stripTabs[0].getTabId());
        assertEquals(1, stripTabs[1].getTabId());

        mStripLayoutHelper.onTabStateInitialized();
        assertEquals(3, mStripLayoutHelper.getStripLayoutTabsForTesting().length);
    }

    @Test
    public void testPlaceholderStripLayout_MoreModelTabsThanPlaceholders_CreatedTabOnStartup() {
        mStripLayoutHelper = createStripLayoutHelper(false, false);
        mStripLayoutHelper.setTabModelStartupInfo(
                /* tabCountOnStartup= */ 2,
                /* activeTabIndexOnStartup= */ 0,
                /* createdTabOnStartup= */ true);

        MockTabModel tabModel = new MockTabModel(mProfile, null);
        tabModel.addTab(0);
        tabModel.addTab(1);
        tabModel.addTab(2);
        tabModel.addTab(3);
        tabModel.setIndex(3, TabSelectionType.FROM_NEW);
        tabModel.setActive(true);

        mStripLayoutHelper.setTabModel(tabModel, mTabCreator, /* tabStateInitialized= */ false);

        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertEquals(2, stripTabs.length);
        assertFalse(stripTabs[0].getIsPlaceholder());
        assertFalse(stripTabs[1].getIsPlaceholder());
        assertEquals(0, stripTabs[0].getTabId());
        assertEquals(3, stripTabs[1].getTabId());

        mStripLayoutHelper.onTabStateInitialized();
        assertEquals(4, mStripLayoutHelper.getStripLayoutTabsForTesting().length);
    }

    private void setupForAnimations() {
        // Update layout when updateHost.requestUpdate is called.
        doAnswer(
                        invocation -> {
                            mStripLayoutHelper.updateLayout(TIMESTAMP);
                            return null;
                        })
                .when(mUpdateHost)
                .requestUpdate();
    }

    private void initializeTest(boolean rtl, boolean incognito, int tabIndex, int numTabs) {
        mStripLayoutHelper = createStripLayoutHelper(rtl, incognito);
        mIncognito = incognito;

        for (int i = 0; i < numTabs; i++) {
            mModel.addTab(numTabs <= TEST_TAB_TITLES.length ? TEST_TAB_TITLES[i] : "Tab " + i);
            when(mModel.getTabAt(i).isHidden()).thenReturn(tabIndex != i);
            when(mModel.getTabAt(i).getView()).thenReturn(mInteractingTabView);
        }
        mModel.setIndex(tabIndex);
        mStripLayoutHelper.tabModelSelected(/* selected= */ true);
        when(mController.wouldTriggerIph(anyInt())).thenReturn(true);
        mStripLayoutHelper.setLayerTitleCache(mLayerTitleCache);
        mStripLayoutHelper.setTabModel(mModel, mTabCreator, true);
        mStripLayoutHelper.tabSelected(0, tabIndex, 0);
        // Flush UI updated
    }

    private void initializeTest(int tabIndex) {
        initializeTest(/* rtl= */ false, /* incognito= */ false, tabIndex, /* numTabs= */ 5);
    }

    private void initializeTest(int tabIndex, int numTabs) {
        initializeTest(/* rtl= */ false, /* incognito= */ false, tabIndex, numTabs);
    }

    /** Sizes the strip to the given width, using the default height and paddings. */
    private void resizeStrip(float width) {
        mStripLayoutHelper.onSizeChanged(
                width,
                STRIP_HEIGHT,
                /* orientationChanged= */ false,
                TIMESTAMP,
                PADDING_LEFT,
                PADDING_RIGHT,
                /* topPadding= */ 0f);
    }

    /** Same as {@link #resizeStrip(float)}, followed by a layout update. */
    private void resizeStripAndUpdateLayout(float width) {
        resizeStrip(width);
        mStripLayoutHelper.updateLayout(TIMESTAMP);
    }

    private void assertTabStripAndOrder(String[] expectedAccessibilityDescriptions) {
        // Each tab has a "close button", and there is one additional "new tab" button
        final int expectedNumberOfViews = 2 * expectedAccessibilityDescriptions.length + 1;

        final List<VirtualView> views = new ArrayList<>();
        mStripLayoutHelper.getVirtualViews(views);
        assertEquals(expectedNumberOfViews, views.size());

        // Tab titles
        for (int i = 0; i < expectedNumberOfViews - 1; i++) {
            final String expectedDescription =
                    i % 2 == 0
                            ? expectedAccessibilityDescriptions[i / 2]
                            : String.format("Close %1$s tab", TEST_TAB_TITLES[i / 2]);
            assertEquals(expectedDescription, views.get(i).getAccessibilityDescription());
        }

        assertEquals(
                mActivity
                        .getResources()
                        .getString(
                                mIncognito
                                        ? R.string.accessibility_toolbar_btn_new_incognito_tab
                                        : R.string.accessibility_toolbar_btn_new_tab),
                views.get(views.size() - 1).getAccessibilityDescription());
    }

    private StripLayoutHelper createStripLayoutHelper(boolean rtl, boolean incognito) {
        LocalizationUtils.setRtlForTesting(rtl);
        StripLayoutHelper helper =
                new StripLayoutHelper(
                        mActivity,
                        mSceneOverlay,
                        new StripLayoutHelper.TrailingButtonDelegate() {
                            @Override
                            public boolean isMenuShowing() {
                                return false;
                            }

                            @Override
                            public void dismissContextMenu() {}

                            @Override
                            public void fadeCompositorButtons(boolean fade) {}

                            @Override
                            public boolean isGlicButtonVisible() {
                                return false;
                            }

                            @Override
                            public boolean isGlicUiVisible() {
                                return false;
                            }

                            @Override
                            public TintedCompositorButton getGlicButton() {
                                return null;
                            }
                        },
                        mLeadingButtonDelegate,
                        mManagerHost,
                        mUpdateHost,
                        mRenderHost,
                        incognito,
                        mTabStripDragHandler,
                        mControlContainer,
                        mWindowAndroid,
                        incognito ? null : mActionConfirmationManager,
                        mDataSharingTabManager,
                        /* tabStripVisibleSupplier= */ SupplierUtils.alwaysTrue(),
                        mBottomSheetController,
                        mMultiInstanceManager,
                        ObservableSuppliers.createMonotonic(mShareDelegate),
                        () -> mTabBookmarker,
                        mBottomSheetCoordinatorFactory,
                        mSnackbarManager,
                        mActivityResultTracker,
                        /* canActivateTabLayoutToggleMenuSupplier= */ null);
        // Inject the test IPH controller so that setTabModel doesn't try to construct a real one
        // (which would call into TrackerFactory native).
        helper.setTabStripIphControllerForTesting(mController);
        return helper;
    }

    private String[] getExpectedAccessibilityDescriptions(int tabIndex) {
        final String[] expectedAccessibilityDescriptions = new String[TEST_TAB_TITLES.length];
        for (int i = 0; i < TEST_TAB_TITLES.length; i++) {
            final boolean isHidden = (i != tabIndex);
            String suffix;
            if (mIncognito) {
                suffix = isHidden ? INCOGNITO_IDENTIFIER : INCOGNITO_IDENTIFIER_SELECTED;
            } else {
                suffix = isHidden ? IDENTIFIER : IDENTIFIER_SELECTED;
            }
            String expectedDescription = "";
            expectedDescription += TEST_TAB_TITLES[i] + ", ";
            expectedAccessibilityDescriptions[i] = expectedDescription + suffix;
        }
        return expectedAccessibilityDescriptions;
    }

    private StripLayoutTab[] getMockedStripLayoutTabs(float tabWidth, float drawX, int numTabs) {
        StripLayoutTab[] tabs = new StripLayoutTab[mModel.getCount()];

        final float delta = tabWidth - TAB_OVERLAP_WIDTH_DP;
        for (int i = 0; i < numTabs; i++) {
            final StripLayoutTab tab = mockStripTab(i, tabWidth, drawX + i * delta);
            tabs[i] = tab;
        }

        return tabs;
    }

    private StripLayoutTab[] getMockedStripLayoutTabs(float tabWidth) {
        return getMockedStripLayoutTabs(tabWidth, 0.f, 5);
    }

    private StripLayoutTab mockStripTab(int id, float tabWidth, float drawX) {
        StripLayoutTab tab = mock(StripLayoutTab.class);
        when(tab.getWidth()).thenReturn(tabWidth);
        when(tab.getTabId()).thenReturn(id);
        when(tab.getDrawX()).thenReturn(drawX);
        when(tab.handleLongClick())
                .thenAnswer(
                        inv -> {
                            mStripLayoutHelper.onLongClick(tab);
                            return true;
                        });
        return tab;
    }

    /**
     * Mock that the sequence of tabs from startIndex to endIndex are part of that same tab group.
     *
     * @param startIndex The index where we start including tabs in the group (inclusive).
     * @param endIndex The index where we stop including tabs in the group (exclusive).
     */
    private void groupTabs(int startIndex, int endIndex, TabGroupId tabGroupId) {
        int numTabs = endIndex - startIndex;
        List<Tab> relatedTabs = new ArrayList<>();
        for (int i = startIndex; i < endIndex; i++) {
            Tab tab = mModel.getTabAt(i);
            when(mModel.isTabInTabGroup(eq(tab))).thenReturn(true);
            when(mModel.getIndexOfTabInGroup(tab)).thenReturn(i - startIndex);
            when(tab.getTabGroupId()).thenReturn(tabGroupId);
            relatedTabs.add(tab);
        }
        when(mModel.containsTabGroup(tabGroupId)).thenReturn(true);
        when(mModel.getTabCountForGroup(eq(tabGroupId))).thenReturn(numTabs);
        when(mModel.getTabsInGroup(eq(tabGroupId))).thenReturn(relatedTabs);

        mStripLayoutHelper.updateGroupTextAndSharedState(tabGroupId);
        mStripLayoutHelper.rebuildStripViews();
        mStripLayoutHelper.finishAnimations();
    }

    private void setTabStripDragHandlerMock() {
        when(mTabStripDragHandler.startTabDragAction(any(), any(), any(), anyFloat(), anyFloat()))
                .thenReturn(true);
        MultiWindowTestUtils.enableMultiInstance();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testDrag_AllowMovingTabOutOfStripLayout_SetActiveTab() {
        // Setup with 10 tabs and select tab 5.
        setTabStripDragHandlerMock();
        initializeTest(/* tabIndex= */ 5, /* numTabs= */ 10);
        StripLayoutTab[] tabs = getMockedStripLayoutTabs(TAB_WIDTH_1, 150f, 10);
        mStripLayoutHelper.setStripLayoutTabsForTesting(tabs);
        mStripLayoutHelper.tabSelected(1, 5, 0);
        // Trigger update to set foreground container visibility.
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        StripLayoutTab theClickedTab = tabs[5];

        // Clean active tab environment and ensure.
        mStripLayoutHelper.stopReorderMode(false);
        assertFalse(
                "Reorder should not be in progress.",
                mStripLayoutHelper.getInReorderModeForTesting());

        // Act and verify.
        mStripLayoutHelper.startDragAndDropTabForTesting(theClickedTab, DRAG_START_POINT);

        verify(mTabStripDragHandler, times(1))
                .startTabDragAction(any(), any(), any(), anyFloat(), anyFloat());
        assertTrue(
                "Drag action should initiate reorder.",
                mStripLayoutHelper.getInReorderModeForTesting());
        assertTrue(
                "Dragged Tab should match selected tab during drag action.",
                mStripLayoutHelper.getReorderDelegateForTesting().getInteractingTabForTesting()
                        == theClickedTab);
        mStripLayoutHelper.stopReorderMode(false);
        assertFalse(
                "Reorder should not be in progress.",
                mStripLayoutHelper.getInReorderModeForTesting());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testDrag_DragOntoSourceStrip() {
        // Setup and mark the active clicked tab.
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.setReorderDelegateForTesting(mReorderDelegate);
        when(mReorderDelegate.getInReorderMode()).thenReturn(true);

        // Drag tab back onto strip.
        mStripLayoutHelper.handleDragEnter(0f, 0f, true, false);

        // Verify we continue reorder.
        verify(mReorderDelegate)
                .updateReorderPosition(
                        any(),
                        any(),
                        any(),
                        anyFloat(),
                        anyFloat(),
                        eq(ReorderType.DRAG_ONTO_STRIP));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testDrag_DragOutOfSourceStrip() {
        // Setup and start drag.
        initializeTest(/* tabIndex= */ 1);
        setTabStripDragHandlerMock();
        setupDragDropState();
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        StripLayoutTab draggedTab = tabs[1];
        mStripLayoutHelper.startDragAndDropTabForTesting(draggedTab, DRAG_START_POINT);
        resizeStrip(STRIP_WIDTH);

        // Drag tab out of strip.
        mStripLayoutHelper.setTabAtPositionForTesting(draggedTab);
        mStripLayoutHelper.handleDragEnter(0f, 0f, true, false);
        mStripLayoutHelper.handleDragExit(true, false);
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Verify 3rd, 4th and 5th tab's start divider is visible.
        assertFalse("Start divider should be hidden.", tabs[0].isStartDividerVisible());
        assertFalse("DraggedTab divider should be hidden.", draggedTab.isStartDividerVisible());
        assertTrue(
                "Tab after draggedTab start divider should be visible.",
                tabs[2].isStartDividerVisible());
        assertTrue("Start divider should be visible.", tabs[3].isStartDividerVisible());
        assertTrue("Start divider should be visible.", tabs[4].isStartDividerVisible());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testDragExit_afterOnlyDraggedTabRemoved() {
        // Start dragging the only tab before the source strip gets a drag enter event.
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 1);
        setTabStripDragHandlerMock();
        setupDragDropState();
        StripLayoutTab draggedTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[0];
        mStripLayoutHelper.startDragAndDropTabForTesting(draggedTab, DRAG_START_POINT);

        // The tab is reparented to another window, then the posted #onDragExit runs.
        Tab tab = mModel.getTabAt(0);
        mModel.closeTabs(TabClosureParams.closeTabs(List.of(tab)).build());
        mStripLayoutHelper.tabClosed(tab);
        mStripLayoutHelper.handleDragExit(
                /* isSourceStrip= */ true, /* draggedTabIncognito= */ false);

        assertEquals(0, mStripLayoutHelper.getStripLayoutTabsForTesting().length);
    }

    @Test
    @Feature("Pinned Tabs")
    public void testGetTabIndexForTabDrop_DropPinnedTabOverUnpinnedTab() {
        // Setup with 3 tabs.
        initializeTest(/* tabIndex= */ 1, /* numTabs= */ 3);
        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);

        // First half of second tab:
        // tabWidth(265) - overlapWidth(28) + inset(16) to +halfTabWidth(132.5) = 253 to 385.5
        int expectedIndex = 0;
        float dropX = 300.f;
        assertEquals(
                "Should prepare to drop at index 0.",
                expectedIndex,
                mStripLayoutHelper.getTabIndexForTabDrop(dropX, /* isPinned= */ true));
    }

    @Test
    @Feature("Pinned Tabs")
    public void testGetTabIndexForTabDrop_DropUnpinnedTabOverPinnedTab() {
        // Setup with 3 tabs.
        initializeTest(/* tabIndex= */ 1, /* numTabs= */ 3);
        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);

        // Pin first two tabs
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        tabs[0].setIsPinned(true);
        tabs[1].setIsPinned(true);

        // First half of second tab:
        // tabWidth(265) - overlapWidth(28) + inset(16) to +halfTabWidth(132.5) = 253 to 385.5
        int expectedIndex = 2;
        float dropX = 300.f;
        assertEquals(
                "Should prepare to drop at index 2.",
                expectedIndex,
                mStripLayoutHelper.getTabIndexForTabDrop(dropX, /* isPinned= */ false));
    }

    @Test
    @Feature("Pinned Tabs")
    public void testGetTabIndexForTabDrop_DropPinnedTabOverPinnedTab() {
        // Setup with 3 tabs.
        initializeTest(/* tabIndex= */ 1, /* numTabs= */ 3);
        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);

        // Pin first two tabs
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        tabs[0].setIsPinned(true);
        tabs[1].setIsPinned(true);

        // First half of second tab:
        // tabWidth(265) - overlapWidth(28) + inset(16) to +halfTabWidth(132.5) = 253 to 385.5
        int expectedIndex = 1;
        float dropX = 290.f;
        assertEquals(
                "Should prepare to drop at index 1.",
                expectedIndex,
                mStripLayoutHelper.getTabIndexForTabDrop(dropX, /* isPinned= */ true));
    }

    @Test
    public void testGetTabIndexForTabDrop_FirstHalfOfTab() {
        // Setup with 3 tabs.
        initializeTest(/* tabIndex= */ 1, /* numTabs= */ 3);
        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);

        // First half of second tab:
        // tabWidth(265) - overlapWidth(28) + inset(16) to +halfTabWidth(132.5) = 253 to 385.5
        int expectedIndex = 1;
        float dropX = 300.f;
        assertEquals(
                "Should prepare to drop at index 1.",
                expectedIndex,
                mStripLayoutHelper.getTabIndexForTabDrop(dropX, /* isPinned= */ false));
    }

    @Test
    public void testGetTabIndexForTabDrop_SecondHalfOfTab() {
        // Setup with 3 tabs.
        initializeTest(/* tabIndex= */ 1, /* numTabs= */ 3);
        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);

        // First half of second tab:
        // tabWidth(265) - overlapWidth(28) + inset(16) to +halfTabWidth(132.5) = 253 to 385.5
        int expectedIndex = 2;
        float dropX = 400.f;
        assertEquals(
                "Should prepare to drop at index 2.",
                expectedIndex,
                mStripLayoutHelper.getTabIndexForTabDrop(dropX, /* isPinned= */ false));
    }

    @Test
    public void testGetTabIndexForTabDrop_FirstHalfOfCollapsedGroupTitle() {
        // Setup with 3 tabs, make two groups and collapse both groups.
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 3);
        groupTabs(0, 1, TAB_GROUP_ID_1);
        groupTabs(1, 2, TAB_GROUP_ID_2);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();

        StripLayoutGroupTitle groupTitle1 = (StripLayoutGroupTitle) views[0];
        StripLayoutGroupTitle groupTitle2 = (StripLayoutGroupTitle) views[2];
        StripLayoutTab collapsedTab1 = (StripLayoutTab) views[1];
        StripLayoutTab collapsedTab2 = (StripLayoutTab) views[3];
        groupTitle1.setCollapsed(true);
        groupTitle2.setCollapsed(true);
        collapsedTab1.setCollapsed(true);
        collapsedTab2.setCollapsed(true);
        collapsedTab1.setWidth(TAB_OVERLAP_WIDTH_DP);
        collapsedTab2.setWidth(TAB_OVERLAP_WIDTH_DP);

        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);

        // First half of the group title in 2nd position:
        // firstGroupTitleRightEdge(68) - groupTitleOverlapWidth(4) + 0 to halfGroupTitleWidth(23) =
        // 64 to 87.
        int expectedIndex = 1;
        float dropX = 80.f;
        assertEquals(
                "Should prepare to drop at index 1.",
                expectedIndex,
                mStripLayoutHelper.getTabIndexForTabDrop(dropX, /* isPinned= */ false));
    }

    @Test
    public void testGetTabIndexForTabDrop_SecondHalfOfCollapsedGroupTitle() {
        // Setup with 3 tabs, make two groups and collapse both groups.
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 3);
        groupTabs(0, 1, TAB_GROUP_ID_1);
        groupTabs(1, 2, TAB_GROUP_ID_2);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutGroupTitle groupTitle1 = (StripLayoutGroupTitle) views[0];
        StripLayoutGroupTitle groupTitle2 = (StripLayoutGroupTitle) views[2];
        StripLayoutTab collapsedTab1 = (StripLayoutTab) views[1];
        StripLayoutTab collapsedTab2 = (StripLayoutTab) views[3];
        groupTitle1.setCollapsed(true);
        groupTitle2.setCollapsed(true);
        collapsedTab1.setCollapsed(true);
        collapsedTab2.setCollapsed(true);
        collapsedTab1.setWidth(TAB_OVERLAP_WIDTH_DP);
        collapsedTab2.setWidth(TAB_OVERLAP_WIDTH_DP);

        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);

        // First half of the group title in 2nd position:
        // firstGroupTitleRightEdge(68) - groupTitleOverlapWidth(4) + 0 to halfGroupTitleWidth(23) =
        // 64 to 87.
        int expectedIndex = 2;
        float dropX = 100.f;
        assertEquals(
                "Should prepare to drop at index 2.",
                expectedIndex,
                mStripLayoutHelper.getTabIndexForTabDrop(dropX, /* isPinned= */ false));
    }

    @Test
    public void testGetTabIndexForTabDrop_OnStartGap() {
        // Setup with 3 tabs.
        setupDragDropState();
        initializeTest(/* tabIndex= */ 1, /* numTabs= */ 3);
        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);

        // Prepare for tab drop.
        mStripLayoutHelper.handleDragEnter(0.f, 0.f, false, false);
        // Start gap will be tabWidth(265) / 2 = 132.5
        mStripLayoutHelper.setScrollOffsetForTesting(-132);

        // Last tab ends at:
        // 3 * (tabWidth(265) - overlapWidth(28)) = 711
        int expectedIndex = 0;
        float dropX = 50;
        assertEquals(
                "Should prepare to drop at index 0.",
                expectedIndex,
                mStripLayoutHelper.getTabIndexForTabDrop(dropX, /* isPinned= */ false));
    }

    @Test
    public void testGetTabIndexForTabDrop_OnEndGap() {
        // Setup with 3 tabs.
        initializeTest(/* tabIndex= */ 1, /* numTabs= */ 3);
        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);

        // Last tab ends at:
        // 3 * (tabWidth(265) - overlapWidth(28)) = 711
        int expectedIndex = 3;
        float dropX = 750;
        assertEquals(
                "Should prepare to drop at index 3.",
                expectedIndex,
                mStripLayoutHelper.getTabIndexForTabDrop(dropX, /* isPinned= */ false));
    }

    @Test
    public void testHandleDragEnter() {
        // Setup with 5 tabs.
        setupDragDropState();
        initializeTest(/* tabIndex= */ 1);
        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);
        // Group 2nd and 3rd tab.
        groupTabs(1, 3, TAB_GROUP_ID_1);

        // Prepare for tab drop.
        mStripLayoutHelper.handleDragEnter(0.f, 0.f, false, false);

        // Verify.
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertTrue("Should be in reorder mode.", mStripLayoutHelper.getInReorderModeForTesting());
        assertEquals(
                "Should not be tab margin after tab 0.", 0, tabs[0].getTrailingMargin(), EPSILON);
        assertEquals(
                "Should not be tab margin after tab 1.", 0, tabs[1].getTrailingMargin(), EPSILON);
        assertEquals(
                "Should not be tab margin after tab 2.", 0, tabs[2].getTrailingMargin(), EPSILON);
        assertEquals(
                "Should not be tab margin after tab 3.", 0, tabs[3].getTrailingMargin(), EPSILON);
        assertNotEquals(
                "Should be tab margin after tab 4.", 0, tabs[4].getTrailingMargin(), EPSILON);

        assertEquals(
                "TouchableRect does not match. Touch size should match the strip during drag.",
                new RectF(PADDING_LEFT, 0, STRIP_WIDTH_LANDSCAPE - PADDING_RIGHT, STRIP_HEIGHT),
                mStripLayoutHelper.getTouchableRect());
    }

    @Test
    public void testDestinationStripForTabDrop_DifferentIncognitoState() {
        // Setup with 3 tabs.
        boolean isIncognito = false;
        initializeTest(/* rtl= */ false, isIncognito, /* tabIndex= */ 1, /* numTabs= */ 3);
        resizeStrip(STRIP_WIDTH);

        // Prepare and verify no interaction.
        mStripLayoutHelper.handleDragEnter(0.f, 0.f, false, !isIncognito);
        assertFalse(
                "Shouldn't start reorder when dragged tab Incognito state is different.",
                mStripLayoutHelper.getInReorderModeForTesting());

        // Drag and verify no interaction.
        float expectedOffset = mStripLayoutHelper.getScrollOffset();
        mStripLayoutHelper.handleDragWithin(PADDING_LEFT, 0.f, 50.f, !isIncognito);
        assertEquals(
                "Shouldn't have scrolled when dragged tab Incognito is different.",
                expectedOffset,
                mStripLayoutHelper.getScrollOffset(),
                EPSILON);

        // Set reorder mode for testing, then clear for tab drop and verify no interaction.
        mStripLayoutHelper.setInReorderModeForTesting(true);
        mStripLayoutHelper.handleDragExit(false, !isIncognito);
        assertTrue(
                "Shouldn't stop reorder when dragged tab Incognito state is different.",
                mStripLayoutHelper.getInReorderModeForTesting());
    }

    @Test
    public void testRebuildNonTabViews() {
        // Initialize with 10 tabs. Group tabs 2 through 3. Group tabs 5 through 8.
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 10);
        resizeStrip(STRIP_WIDTH);
        groupTabs(1, 3, TAB_GROUP_ID_1);
        groupTabs(4, 8, TAB_GROUP_ID_2);

        // Verify.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertEquals("Should be 12 views (10 tabs and 2 titles).", 12, views.length);
        assertThat(EXPECTED_TAB, views[0], instanceOf(StripLayoutTab.class));
        assertThat(EXPECTED_TITLE, views[1], instanceOf(StripLayoutGroupTitle.class));
        assertThat(EXPECTED_TAB, views[2], instanceOf(StripLayoutTab.class));
        assertThat(EXPECTED_TAB, views[3], instanceOf(StripLayoutTab.class));
        assertThat(EXPECTED_TAB, views[4], instanceOf(StripLayoutTab.class));
        assertThat(EXPECTED_TITLE, views[5], instanceOf(StripLayoutGroupTitle.class));
        assertThat(EXPECTED_TAB, views[6], instanceOf(StripLayoutTab.class));
        assertThat(EXPECTED_TAB, views[7], instanceOf(StripLayoutTab.class));
        assertThat(EXPECTED_TAB, views[8], instanceOf(StripLayoutTab.class));
        assertThat(EXPECTED_TAB, views[9], instanceOf(StripLayoutTab.class));
        assertThat(EXPECTED_TAB, views[10], instanceOf(StripLayoutTab.class));
        assertThat(EXPECTED_TAB, views[11], instanceOf(StripLayoutTab.class));

        // verify bottom indicator width.
        float tabWidth = views[0].getWidth() - TAB_OVERLAP_WIDTH_DP;
        float expectedWidth1 =
                views[1].getWidth() + tabWidth * 2 - TAB_GROUP_BOTTOM_INDICATOR_WIDTH_OFFSET;
        float expectedWidth2 =
                views[5].getWidth() + tabWidth * 4 - TAB_GROUP_BOTTOM_INDICATOR_WIDTH_OFFSET;
        assertEquals(
                expectedWidth1, ((StripLayoutGroupTitle) views[1]).getBottomIndicatorWidth(), 0.f);
        assertEquals(
                expectedWidth2, ((StripLayoutGroupTitle) views[5]).getBottomIndicatorWidth(), 0.f);
    }

    @Test
    public void testRebuildStripViews_WithGroupIdToHideWithoutMatchingTab_ClearsInvalidState() {
        initializeTest(/* tabIndex= */ 0);

        // Fake that the tab group ID exists without a matching Tab.
        when(mModel.containsTabGroup(TAB_GROUP_ID_1)).thenReturn(true);

        // Set nonexistent group ID to hide.
        mStripLayoutHelper.getGroupIdToHideSupplierForTesting().set(TAB_GROUP_ID_1);

        // Verify the invalid state is automatically cleared.
        assertNull(
                "The invalid tab group ID to hide should have been cleared.",
                mStripLayoutHelper.getGroupIdToHideSupplierForTesting().get());
    }

    @Test
    public void testRebuildStripViews_WithNonExistentGroupIdToHide_Asserts() {
        initializeTest(/* tabIndex= */ 0);

        // Fake that there's a matching Tab for the group ID, but that the group ID doesn't exist in
        // the model.
        groupTabs(0, 1, TAB_GROUP_ID_1);
        when(mModel.containsTabGroup(TAB_GROUP_ID_1)).thenReturn(false);

        // Set nonexistent group ID to hide and verify an AssertionError is thrown.
        assertThrows(
                "Expected assert to be triggered with invalid group ID to hide.",
                AssertionError.class,
                () -> mStripLayoutHelper.getGroupIdToHideSupplierForTesting().set(TAB_GROUP_ID_1));
    }

    @Test
    public void testRebuildStripViews_WithNonContiguousTabGroup_Asserts() {
        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 1, TAB_GROUP_ID_1);

        // Make the tab group non-contiguous and verify an AssertionError is thrown.
        assertThrows(
                "Expected assert to be triggered with a non-contiguous tab group.",
                AssertionError.class,
                () -> groupTabs(3, 4, TAB_GROUP_ID_1));
    }

    @Test
    public void testHandleGroupTitleClick_Collapse() {
        mUserActionTester = new UserActionTester();
        // Initialize with 4 tabs. Group first three tabs.
        initializeTest(/* tabIndex= */ 3, /* numTabs= */ 4);
        resizeStrip(STRIP_WIDTH);
        groupTabs(0, 3, TAB_GROUP_ID_1);

        // Fake a click on the group indicator.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        mStripLayoutHelper.onClick(
                TIMESTAMP, views[0], MotionEventUtils.MOTION_EVENT_BUTTON_NONE, 0);

        // Verify the proper event was sent to the TabModel and user action was recorded.
        verify(mModel)
                .setTabGroupCollapsed(TAB_GROUP_ID_1, /* isCollapsed= */ true, /* animate= */ true);
        assertEquals(1, mUserActionTester.getActionCount("Android.TabStrip.TabGroupCollapsed"));
        assertEquals(0, mUserActionTester.getActionCount("Android.TabStrip.TabGroupExpanded"));
    }

    @Test
    public void testHandleGroupTitleClick_Expand() {
        mUserActionTester = new UserActionTester();
        // Initialize with 4 tabs. Group first three tabs.
        initializeTest(/* tabIndex= */ 3, /* numTabs= */ 4);
        resizeStrip(STRIP_WIDTH);
        groupTabs(0, 3, TAB_GROUP_ID_1);

        // Mark the group as collapsed. Fake a click on the group indicator.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        mStripLayoutHelper.collapseTabGroupForTesting((StripLayoutGroupTitle) views[0], true);
        when(mModel.getTabGroupCollapsed(TAB_GROUP_ID_1)).thenReturn(true);
        mStripLayoutHelper.onClick(
                TIMESTAMP, views[0], MotionEventUtils.MOTION_EVENT_BUTTON_NONE, 0);

        // Verify the proper event was sent to the TabModel and user action was recorded.
        verify(mModel)
                .setTabGroupCollapsed(
                        TAB_GROUP_ID_1, /* isCollapsed= */ false, /* animate= */ true);
        assertEquals(1, mUserActionTester.getActionCount("Android.TabStrip.TabGroupExpanded"));
        assertEquals(0, mUserActionTester.getActionCount("Android.TabStrip.TabGroupCollapsed"));
    }

    @Test
    public void testSecondaryClick() {
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 4);
        // Update layout to set view draw properties
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Group all tabs
        groupTabs(0, 3, TAB_GROUP_ID_1);
        mStripLayoutHelper.setTabGroupContextMenuCoordinatorForTesting(
                mTabGroupContextMenuCoordinator);
        mStripLayoutHelper.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);
        StripLayoutView[] stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // Secondary click on group indicator - show menu.
        float viewMidX =
                stripViews[0].getTouchTargetBounds().left
                        + (stripViews[0].getTouchTargetBounds().right
                                        - stripViews[0].getTouchTargetBounds().left)
                                / 2;
        mStripLayoutHelper.click(TIMESTAMP, viewMidX, 0, MotionEvent.BUTTON_SECONDARY, 0);
        verify(mTabGroupContextMenuCoordinator).showMenu(any(), any());

        // Secondary click on tab - show menu.
        viewMidX =
                stripViews[1].getTouchTargetBounds().left
                        + (stripViews[1].getTouchTargetBounds().right
                                        - stripViews[1].getTouchTargetBounds().left)
                                / 2;
        mStripLayoutHelper.click(TIMESTAMP, viewMidX, 0, MotionEvent.BUTTON_SECONDARY, 0);
        verify(mTabContextMenuCoordinator).showMenu(any(), any(), eq(false));

        // Secondary click on tab close - show menu.
        // Mock tab's view.
        View tabView = new View(mActivity);
        tabView.setLayoutParams(new MarginLayoutParams(150, 50));
        when(mModel.getTabAt(0).getView()).thenReturn(tabView);
        CompositorButton tabCloseButton = ((StripLayoutTab) stripViews[1]).getCloseButton();
        viewMidX =
                tabCloseButton.getTouchTargetBounds().left
                        + (tabCloseButton.getTouchTargetBounds().right
                                        - tabCloseButton.getTouchTargetBounds().left)
                                / 2;
        mStripLayoutHelper.click(TIMESTAMP, viewMidX, 0, MotionEvent.BUTTON_SECONDARY, 0);
        verify(mTabContextMenuCoordinator, times(2)).showMenu(any(), any(), eq(false));
    }

    @Test
    public void testUpdateTabGroupCollapsed_Collapse() {
        // Initialize with 4 tabs. Group first three tabs.
        initializeTest(/* tabIndex= */ 3, /* numTabs= */ 4);
        resizeStrip(STRIP_WIDTH);
        groupTabs(0, 3, TAB_GROUP_ID_1);

        // Verify initial dimensions.
        // availableSize = width(800) - NTB(32) - endPadding(8) - offsetXLeft(10) - offsetXRight(20)
        // - groupTitleWidth(46) - titleOverlapWidth(4) = 680.
        // tabWidth = (availableSize(680) + 3 * overlap(28)) / 4 = 193.f
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        float initialTabWidth = 193.f;
        assertEquals("Tab width is incorrect.", initialTabWidth, views[1].getWidth(), EPSILON);
        assertEquals("Tab width is incorrect.", initialTabWidth, views[2].getWidth(), EPSILON);
        assertEquals("Tab width is incorrect.", initialTabWidth, views[3].getWidth(), EPSILON);
        assertEquals("Tab width is incorrect.", initialTabWidth, views[4].getWidth(), EPSILON);

        // Collapse the group.
        mStripLayoutHelper.collapseTabGroupForTesting((StripLayoutGroupTitle) views[0], true);

        // Verify final dimensions.
        float collapsedWidth = TAB_OVERLAP_WIDTH_DP;
        float endTabWidth = MAX_TAB_WIDTH_DP;
        assertEquals("Tab width is incorrect.", collapsedWidth, views[1].getWidth(), EPSILON);
        assertEquals("Tab width is incorrect.", collapsedWidth, views[2].getWidth(), EPSILON);
        assertEquals("Tab width is incorrect.", collapsedWidth, views[3].getWidth(), EPSILON);
        assertEquals("Tab width is incorrect.", endTabWidth, views[4].getWidth(), EPSILON);
    }

    @Test
    public void testUpdateTabGroupCollapsed_Expand() {
        // Initialize with 4 tabs. Group first three tabs.
        initializeTest(/* tabIndex= */ 3, /* numTabs= */ 4);
        resizeStrip(STRIP_WIDTH);
        groupTabs(0, 3, TAB_GROUP_ID_1);

        // Collapse the group.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        mStripLayoutHelper.collapseTabGroupForTesting((StripLayoutGroupTitle) views[0], true);

        // Verify initial dimensions.
        float collapsedWidth = TAB_OVERLAP_WIDTH_DP;
        float initialTabWidth = MAX_TAB_WIDTH_DP;
        assertEquals("Tab width is incorrect.", collapsedWidth, views[1].getWidth(), EPSILON);
        assertEquals("Tab width is incorrect.", collapsedWidth, views[2].getWidth(), EPSILON);
        assertEquals("Tab width is incorrect.", collapsedWidth, views[3].getWidth(), EPSILON);
        assertEquals("Tab width is incorrect.", initialTabWidth, views[4].getWidth(), EPSILON);

        // Fake a click on the tab group to expand.
        mStripLayoutHelper.collapseTabGroupForTesting((StripLayoutGroupTitle) views[0], false);

        // Verify final dimensions.
        // availableSize = width(800) - NTB(32) - endPadding(8) - offsetXLeft(10) - offsetXRight(20)
        // - groupTitleWidth(46) - titleOverlapWidth(4) = 680.
        // tabWidth = (availableSize(680) + 3 * overlap(28)) / 4 = 193.f
        float endTabWidth = 193.f;
        assertEquals("Tab width is incorrect.", endTabWidth, views[1].getWidth(), EPSILON);
        assertEquals("Tab width is incorrect.", endTabWidth, views[2].getWidth(), EPSILON);
        assertEquals("Tab width is incorrect.", endTabWidth, views[3].getWidth(), EPSILON);
        assertEquals("Tab width is incorrect.", endTabWidth, views[4].getWidth(), EPSILON);
    }

    @Test
    public void testSelectedTabCollapse_MiddleGroup_PrevTabSelected() {
        // Initialize with 5 tabs. Group last two tabs.
        initializeTest(/* tabIndex= */ 3);
        resizeStrip(STRIP_WIDTH);
        groupTabs(3, 5, TAB_GROUP_ID_1);

        // Assert: the 4th tab is selected.
        assertEquals(
                "The active tab is incorrect.", 3, mStripLayoutHelper.getActiveStripTabIndex());

        // Assert: the fourth view should be group title.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_TITLE, views[3], instanceOf(StripLayoutGroupTitle.class));

        // Click to collapse the first tab group.
        mStripLayoutHelper.collapseTabGroupForTesting((StripLayoutGroupTitle) views[3], true);

        // Assert: the previous tab is selected as there is no expanded tab towards the end.
        assertEquals(
                "The active tab is incorrect.", 2, mStripLayoutHelper.getActiveStripTabIndex());
    }

    @Test
    public void testSelectedTabCollapse_StartGroup_NextTabSelected() {
        // Initialize with 5 tabs. Group first three tabs.
        initializeTest(/* tabIndex= */ 1);
        resizeStrip(STRIP_WIDTH);
        groupTabs(0, 3, TAB_GROUP_ID_1);

        // Assert: the 2nd tab is selected.
        assertEquals(
                "The active tab is incorrect.", 1, mStripLayoutHelper.getActiveStripTabIndex());

        // Assert: the first view should be group title.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_TITLE, views[0], instanceOf(StripLayoutGroupTitle.class));

        // Click to collapse the first tab group.
        mStripLayoutHelper.collapseTabGroupForTesting((StripLayoutGroupTitle) views[0], true);

        // Assert: the fourth tab is selected.
        assertEquals(
                "The active tab is incorrect.", 3, mStripLayoutHelper.getActiveStripTabIndex());
    }

    @Test
    public void testCollapseSelectedTab_EndGroup_PrevTabSelected() {
        // Initialize with 5 tabs. Group last two tabs.
        initializeTest(/* tabIndex= */ 3);
        resizeStrip(STRIP_WIDTH);
        groupTabs(3, 5, TAB_GROUP_ID_1);

        // Assert: the 4th tab is selected.
        assertEquals(
                "The active tab is incorrect.", 3, mStripLayoutHelper.getActiveStripTabIndex());

        // Assert: the fourth view should be group title.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_TITLE, views[3], instanceOf(StripLayoutGroupTitle.class));

        // Click to collapse the first tab group.
        mStripLayoutHelper.collapseTabGroupForTesting((StripLayoutGroupTitle) views[3], true);

        // Assert: the previous tab is selected as there is no expanded tab towards the end.
        assertEquals(
                "The active tab is incorrect.", 2, mStripLayoutHelper.getActiveStripTabIndex());
    }

    @Test
    public void testCollapseSelectedTab_OpenNtp() {
        // Initialize with 5 tabs. Group all five tabs.
        initializeTest(/* tabIndex= */ 3);
        resizeStrip(STRIP_WIDTH);
        groupTabs(0, 5, TAB_GROUP_ID_1);

        // Assert: the 4th tab is selected.
        assertEquals(
                "The active tab is incorrect.", 3, mStripLayoutHelper.getActiveStripTabIndex());

        // Assert: the first view should be group title.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertThat(EXPECTED_TITLE, views[0], instanceOf(StripLayoutGroupTitle.class));

        // Click to collapse the first tab group.
        mStripLayoutHelper.collapseTabGroupForTesting((StripLayoutGroupTitle) views[0], true);

        // Verify: Ntp opened since there is no expanded tab on strip.
        verify(mTabCreator).launchNtp(anyInt());
    }

    private void testTabCreated_InCollapsedGroup(boolean selected) {
        // Group first two tabs and collapse.
        initializeTest(/* tabIndex= */ 3);
        groupTabs(0, 2, TAB_GROUP_ID_1);
        when(mModel.getTabGroupCollapsed(TAB_GROUP_ID_1)).thenReturn(true);
        doAnswer(
                        invocation -> {
                            when(mModel.getTabGroupCollapsed(TAB_GROUP_ID_1)).thenReturn(false);
                            return null;
                        })
                .when(mModel)
                .setTabGroupCollapsed(
                        TAB_GROUP_ID_1, /* isCollapsed= */ false, /* animate= */ false);

        // Create a tab in the collapsed group.
        int tabId = 5;
        mModel.addTab("new tab");
        Tab tab = mModel.getTabById(tabId);
        when(tab.getTabGroupId()).thenReturn(TAB_GROUP_ID_1);
        mStripLayoutHelper.tabCreated(
                TIMESTAMP, tabId, selected, /* closureCancelled= */ false, /* onStartup= */ false);

        // Verify we only auto-expand if selected.
        verify(mModel, times(selected ? 1 : 0))
                .setTabGroupCollapsed(
                        TAB_GROUP_ID_1, /* isCollapsed= */ false, /* animate= */ false);
    }

    @Test
    public void testTabCreated_InCollapsedGroup_Selected() {
        testTabCreated_InCollapsedGroup(/* selected= */ true);
    }

    @Test
    public void testTabCreated_InCollapsedGroup_NotSelected() {
        testTabCreated_InCollapsedGroup(/* selected= */ false);
    }

    @Test
    public void testExpandGroupOnGtsExit_Autoscrolls() {
        // Initialize strip with multiple tabs so strip is scrollable.
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 10);
        mStripLayoutHelper.onSizeChanged(
                STRIP_WIDTH, STRIP_HEIGHT, false, TIMESTAMP, PADDING_LEFT, PADDING_RIGHT, 0f);
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        mStripLayoutHelper.finishAnimationsAndPushTabUpdates();

        // Group tabs near the end (tabs 7, 8, 9) and collapse the group.
        groupTabs(7, 10, TAB_GROUP_ID_1);
        StripLayoutGroupTitle groupTitle = mStripLayoutHelper.findGroupTitle(TAB_GROUP_ID_1);
        assertNotNull(groupTitle);
        mStripLayoutHelper.collapseTabGroupForTesting(groupTitle, true);
        when(mModel.getTabGroupCollapsed(TAB_GROUP_ID_1)).thenReturn(true);
        doAnswer(
                        invocation -> {
                            when(mModel.getTabGroupCollapsed(TAB_GROUP_ID_1)).thenReturn(false);
                            mStripLayoutHelper.collapseTabGroupForTesting(groupTitle, false);
                            return null;
                        })
                .when(mModel)
                .setTabGroupCollapsed(
                        TAB_GROUP_ID_1, /* isCollapsed= */ false, /* animate= */ false);

        // Scroll strip to start so the collapsed group is towards or past the right edge.
        mStripLayoutHelper.setScrollOffsetForTesting(0f);
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        mStripLayoutHelper.finishAnimationsAndPushTabUpdates();

        int targetTabId = mModel.getTabAt(9).getId();
        mModel.setIndex(9);
        float scrollOffsetBefore = mStripLayoutHelper.getScrollOffset();

        // Trigger expand on GTS exit.
        mStripLayoutHelper.expandGroupOnGtsExit();

        mStripLayoutHelper.finishAnimationsAndPushTabUpdates();
        mStripLayoutHelper.finishScrollForTesting();
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Verify the strip auto-scrolled to reveal the selected tab in the expanded group.
        StripLayoutTab selectedStripTab = mStripLayoutHelper.findTabById(targetTabId);
        assertNotNull(selectedStripTab);
        assertNotEquals(
                "Scroll offset should change to bring the selected tab in the group into view.",
                scrollOffsetBefore,
                mStripLayoutHelper.getScrollOffset(),
                EPSILON);
        assertTrue(
                "Selected tab in expanded group should be visible.", selectedStripTab.isVisible());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.DATA_SHARING})
    public void testTabGroupSyncIph_GroupTitleBubbleIph_ShowSequentially() {
        // Setup tab strip and group the first tab group.
        setupTabGroup(1, 2, TAB_GROUP_ID_1);

        // group the second tab group.
        groupTabs(3, 5, TAB_GROUP_ID_2);

        // Get the group titles of both groups.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutGroupTitle groupTitle1 = (StripLayoutGroupTitle) views[1];
        StripLayoutGroupTitle groupTitle2 = (StripLayoutGroupTitle) views[4];

        // Show notification on collapsed group title of the first group.
        groupTitle1.setCollapsed(true);
        int tabId = mModel.getTabAt(1).getId();
        Set<Integer> tabIds = new HashSet<>(Arrays.asList(tabId));
        mStripLayoutHelper.updateTabStripNotificationBubble(tabIds, /* hasUpdate= */ true);

        // Sync both group and share the first group.
        SavedTabGroup savedTabGroup = setupTabGroupSync(mModel.getTabAt(1).getTabGroupId());
        savedTabGroup.collaborationId = COLLABORATION_ID1;
        setupTabGroupSync(mModel.getTabAt(4).getTabGroupId());
        mStripLayoutHelper.rebuildStripViews();

        // Trigger show iph the first time.
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        // Verify tab group sync iph is first displayed.
        verify(mController)
                .showIphOnTabStrip(
                        eq(groupTitle2),
                        eq(null),
                        any(),
                        eq(IphType.TAB_GROUP_SYNC),
                        anyFloat(),
                        eq(false));

        // Trigger show iph the second time.
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        // Verify iph on tab bubble is displayed.
        verify(mController)
                .showIphOnTabStrip(
                        eq(groupTitle1),
                        eq(null),
                        any(),
                        eq(IphType.GROUP_TITLE_NOTIFICATION_BUBBLE),
                        anyFloat(),
                        eq(false));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.DATA_SHARING})
    public void testTabGroupSyncIph_TabBubbleIph_ShowSequentially() {
        // Setup tab strip and group the first tab group.
        setupTabGroup(0, 2, TAB_GROUP_ID_1);

        // group the second tab group.
        groupTabs(3, 5, TAB_GROUP_ID_2);

        // Get the group titles of both groups.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutGroupTitle groupTitle1 = (StripLayoutGroupTitle) views[0];
        StripLayoutGroupTitle groupTitle2 = (StripLayoutGroupTitle) views[4];

        // Show notification bubble on the second tab of the first group.
        groupTitle1.setCollapsed(false);
        int tabId = mModel.getTabAt(1).getId();
        StripLayoutTab tab = (StripLayoutTab) views[2];
        Set<Integer> tabIds = new HashSet<>(Arrays.asList(tabId));
        mStripLayoutHelper.updateTabStripNotificationBubble(tabIds, /* hasUpdate= */ true);

        // Sync both group and share the first group.
        SavedTabGroup savedTabGroup = setupTabGroupSync(mModel.getTabAt(0).getTabGroupId());
        savedTabGroup.collaborationId = COLLABORATION_ID1;
        setupTabGroupSync(mModel.getTabAt(4).getTabGroupId());
        mStripLayoutHelper.rebuildStripViews();

        // Trigger show iph the first time.
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        // Verify tab group sync iph is first displayed.
        verify(mController)
                .showIphOnTabStrip(
                        eq(groupTitle2),
                        eq(null),
                        any(),
                        eq(IphType.TAB_GROUP_SYNC),
                        anyFloat(),
                        eq(false));

        // Trigger show iph the second time.
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        // Verify iph on tab bubble is displayed.
        verify(mController)
                .showIphOnTabStrip(
                        eq(groupTitle1),
                        eq(tab),
                        any(),
                        eq(IphType.TAB_NOTIFICATION_BUBBLE),
                        anyFloat(),
                        eq(false));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.DATA_SHARING})
    public void testTabGroupSyncIph_NotShowForCollaboration() {
        // Setup tab strip and group the first tab group.
        setupTabGroup(3, 5, TAB_GROUP_ID_1);

        // Get the group title.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutGroupTitle groupTitle = (StripLayoutGroupTitle) views[3];

        // Share the tab group and rebuild strip.
        SavedTabGroup savedTabGroup = setupTabGroupSync(mModel.getTabAt(4).getTabGroupId());
        savedTabGroup.collaborationId = COLLABORATION_ID1;
        mStripLayoutHelper.rebuildStripViews();
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Verify tab group sync iph is not shown due to collaboration.
        verify(mController, never())
                .showIphOnTabStrip(
                        eq(groupTitle),
                        eq(null),
                        any(),
                        eq(IphType.TAB_GROUP_SYNC),
                        anyFloat(),
                        eq(false));
    }

    @Test
    public void testTabGroupSyncIph_DismissOnOrientationChanged() {
        // Setup tab group and Tab Group Sync iph.
        setupTabGroup(4, 5, TAB_GROUP_ID_1);
        mStripLayoutHelper.setLastSyncedGroupIdForTesting(
                mModel.getTabAt(mModel.getCount() - 1).getTabGroupId());
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutGroupTitle groupTitle = ((StripLayoutGroupTitle) views[4]);

        // Trigger show iph.
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Verify iph is displayed at the correct horizontal position.
        verify(mController)
                .showIphOnTabStrip(
                        eq(groupTitle),
                        eq(null),
                        any(),
                        eq(IphType.TAB_GROUP_SYNC),
                        anyFloat(),
                        eq(false));

        // Change orientation.
        mStripLayoutHelper.onSizeChanged(
                STRIP_HEIGHT, STRIP_WIDTH, false, TIMESTAMP, PADDING_LEFT, PADDING_RIGHT, 0f);

        // Verify iph text bubble is dismissed on screen size change.
        verify(mController, times(2)).dismissTextBubble();
    }

    @Test
    public void testTabTearingXrIph() {
        DeviceInfo.setIsXrForTesting(true);
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 1);
        resizeStrip(STRIP_WIDTH);

        // Create a new tab.
        mModel.addTab("new tab");
        mStripLayoutHelper.tabCreated(TIMESTAMP, 1, true, false, false);

        // Trigger show iph.
        mStripLayoutHelper.finishAnimations();
        mStripLayoutHelper.finishScrollForTesting();
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Verify iph is displayed at the correct horizontal position.
        verify(mController)
                .showIphOnTabStrip(
                        eq(null),
                        notNull(),
                        any(),
                        eq(IphType.TAB_TEARING_XR),
                        anyFloat(),
                        eq(true));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    public void testVerticalTabsPromoIph() {
        initializeTest(/* tabIndex= */ 1, /* numTabs= */ 2);
        resizeStrip(STRIP_WIDTH);

        // Mock tracker wouldTriggerIph to return true.
        when(mController.wouldTriggerIph(eq(IphType.VERTICAL_TABS_PROMO))).thenReturn(true);

        // Select tab to queue Vertical Tabs IPH.
        mStripLayoutHelper.tabSelected(TIMESTAMP, 1, 0);

        // Run layout pass (completes animations/scroll and runs queue).
        mStripLayoutHelper.finishAnimations();
        mStripLayoutHelper.finishScrollForTesting();
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Verify the Vertical Tabs IPH was requested.
        verify(mController)
                .showIphOnTabStrip(
                        eq(null),
                        notNull(),
                        any(),
                        eq(IphType.VERTICAL_TABS_PROMO),
                        anyFloat(),
                        eq(false));
    }

    @Test
    public void testUpdateLastHoveredTab() {
        // Assume tab0 is selected, tab1 is hovered on.
        initializeTabHoverTest();
        var hoveredTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[1];
        mStripLayoutHelper.updateLastHoveredView(hoveredTab);
        assertEquals(
                "Last hovered tab is not set.", hoveredTab, mStripLayoutHelper.getLastHoveredTab());
        float[] position1 =
                StripLayoutUtils.getHoverCardPosition(
                        mTabHoverCardView,
                        false,
                        hoveredTab.getDrawX(),
                        hoveredTab.getWidth(),
                        STRIP_HEIGHT,
                        0f);
        assertEquals(View.VISIBLE, mTabHoverCardView.getVisibility());
        TextView titleView = mTabHoverCardView.findViewById(R.id.title);
        assertEquals(mModel.getTabAt(1).getTitle(), titleView.getText());
        assertEquals(position1[0], mTabHoverCardView.getX(), EPSILON);
        assertEquals(position1[1], mTabHoverCardView.getY(), EPSILON);
        assertEquals(
                "Tab container opacity is incorrect.",
                StripLayoutTabDelegate.TAB_OPACITY_VISIBLE,
                hoveredTab.getContainerOpacity(),
                0.0);
    }

    @Test
    public void testUpdateLastHoveredTab_ActiveTab_NoHoverCard() {
        // Assume 4th tab is selected.
        initializeTabHoverTest();
        var hoveredTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[3];
        mStripLayoutHelper.updateLastHoveredView(hoveredTab);
        assertEquals(View.GONE, mTabHoverCardView.getVisibility());
    }

    @Test
    public void testUpdateLastHoveredTab_NonZeroStripTopPadding() {
        // Assume tab0 is selected, tab1 is hovered on.
        initializeTabHoverTest();

        // Apply top padding to the strip.
        mStripLayoutHelper.onSizeChanged(
                STRIP_WIDTH,
                STRIP_HEIGHT,
                false,
                TIMESTAMP,
                PADDING_LEFT,
                PADDING_RIGHT,
                PADDING_TOP);

        var hoveredTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[1];
        mStripLayoutHelper.updateLastHoveredView(hoveredTab);
        assertEquals(
                "Last hovered tab is not set.", hoveredTab, mStripLayoutHelper.getLastHoveredTab());
        float[] position2 =
                StripLayoutUtils.getHoverCardPosition(
                        mTabHoverCardView,
                        false,
                        hoveredTab.getDrawX(),
                        hoveredTab.getWidth(),
                        STRIP_HEIGHT,
                        PADDING_TOP);
        assertEquals(View.VISIBLE, mTabHoverCardView.getVisibility());
        TextView titleView = mTabHoverCardView.findViewById(R.id.title);
        assertEquals(mModel.getTabAt(1).getTitle(), titleView.getText());
        assertEquals(position2[0], mTabHoverCardView.getX(), EPSILON);
        assertEquals(position2[1], mTabHoverCardView.getY(), EPSILON);
        assertEquals(
                "Tab container opacity is incorrect.",
                StripLayoutTabDelegate.TAB_OPACITY_VISIBLE,
                hoveredTab.getContainerOpacity(),
                0.0);
    }

    @Test
    public void testUpdateLastHoveredTab_animationRunning() {
        initializeTabHoverTest();
        var hoveredTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[1];

        // Assume that animations are running.
        var animator = mock(Animator.class);
        when(animator.isRunning()).thenReturn(true);
        mStripLayoutHelper.setRunningAnimatorForTesting(animator);
        mStripLayoutHelper.updateLastHoveredView(hoveredTab);
        assertEquals(View.GONE, mTabHoverCardView.getVisibility());
    }

    @Test
    public void testIsViewCompletelyHidden() {
        initializeTabHoverTest();
        groupTabs(0, 2, TAB_GROUP_ID_1);
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        var hoveredTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[1];

        // Set simulated hovered StripLayoutTab drawX and width to assume a position beyond the left
        // fade.
        hoveredTab.setDrawX(-50.0f);
        hoveredTab.setWidth(
                mStripLayoutHelper.getLeftFadeWidthForTesting() - 1 - hoveredTab.getDrawX());
        assertTrue(
                "Tab should be considered hidden for hover state.",
                mStripLayoutHelper.isViewCompletelyHidden(hoveredTab));

        // Set simulated hovered StripLayoutTab drawX to assume a position beyond the right fade.
        hoveredTab.setDrawX(STRIP_WIDTH - mStripLayoutHelper.getRightFadeWidthForTesting() + 1);
        assertTrue(
                "Tab should be considered hidden for hover state.",
                mStripLayoutHelper.isViewCompletelyHidden(hoveredTab));

        StripLayoutGroupTitle groupTitle = mStripLayoutHelper.findGroupTitle(TAB_GROUP_ID_1);
        assertNotNull(groupTitle);
        assertFalse(
                "Visible group title at strip start should not be considered hidden.",
                mStripLayoutHelper.isViewCompletelyHidden(groupTitle));

        float startMargin = groupTitle.getPaddedX() - groupTitle.getDrawX();
        groupTitle.setDrawX(
                mStripLayoutHelper.getVisibleLeftBound()
                        - startMargin
                        - groupTitle.getPaddedWidth());
        assertTrue(
                "Group title beyond left visible bound should be considered hidden.",
                mStripLayoutHelper.isViewCompletelyHidden(groupTitle));

        groupTitle.setDrawX(mStripLayoutHelper.getVisibleRightBound() - startMargin);
        assertTrue(
                "Group title beyond right visible bound should be considered hidden.",
                mStripLayoutHelper.isViewCompletelyHidden(groupTitle));
    }

    @Test
    public void testUpdateLastHoveredGroupTitle() {
        initializeTabHoverTest();
        groupTabs(0, 2, TAB_GROUP_ID_1);
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        StripLayoutGroupTitle groupTitle = mStripLayoutHelper.findGroupTitle(TAB_GROUP_ID_1);
        assertNotNull(groupTitle);

        mStripLayoutHelper.updateLastHoveredView(groupTitle);
        assertEquals(
                "Last hovered group title is not set.",
                groupTitle,
                mStripLayoutHelper.getLastHoveredGroupTitleForTesting());
        float[] position =
                StripLayoutUtils.getHoverCardPosition(
                        mTabGroupHoverCardView,
                        /* isActiveTab= */ true,
                        groupTitle.getPaddedX(),
                        groupTitle.getPaddedWidth(),
                        STRIP_HEIGHT,
                        0f);
        assertEquals(View.VISIBLE, mTabGroupHoverCardView.getVisibility());
        TextView titleView = mTabGroupHoverCardView.findViewById(R.id.group_title);
        assertEquals(TabGroupTitleUtils.getDefaultTitle(mContext, 2), titleView.getText());
        assertEquals(position[0], mTabGroupHoverCardView.getX(), EPSILON);
        assertEquals(position[1], mTabGroupHoverCardView.getY(), EPSILON);
    }

    @Test
    public void testUpdateLastHoveredGroupTitle_NonZeroStripTopPadding() {
        initializeTabHoverTest();
        groupTabs(0, 2, TAB_GROUP_ID_1);
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        StripLayoutGroupTitle groupTitle = mStripLayoutHelper.findGroupTitle(TAB_GROUP_ID_1);
        assertNotNull(groupTitle);

        mStripLayoutHelper.onSizeChanged(
                STRIP_WIDTH,
                STRIP_HEIGHT,
                false,
                TIMESTAMP,
                PADDING_LEFT,
                PADDING_RIGHT,
                PADDING_TOP);

        mStripLayoutHelper.updateLastHoveredView(groupTitle);
        float[] position =
                StripLayoutUtils.getHoverCardPosition(
                        mTabGroupHoverCardView,
                        /* isActiveTab= */ true,
                        groupTitle.getPaddedX(),
                        groupTitle.getPaddedWidth(),
                        STRIP_HEIGHT,
                        PADDING_TOP);
        assertEquals(View.VISIBLE, mTabGroupHoverCardView.getVisibility());
        assertEquals(position[0], mTabGroupHoverCardView.getX(), EPSILON);
        assertEquals(position[1], mTabGroupHoverCardView.getY(), EPSILON);
    }

    @Test
    public void testOnHoverEnterAndMove_TabAndGroupTitleTransition() {
        initializeTabHoverTest();
        groupTabs(0, 2, TAB_GROUP_ID_1);
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        StripLayoutGroupTitle groupTitle = mStripLayoutHelper.findGroupTitle(TAB_GROUP_ID_1);
        StripLayoutTab tab1 = mStripLayoutHelper.getStripLayoutTabsForTesting()[1];
        assertNotNull(groupTitle);

        // Hover enter on the group title.
        float groupCenterX = groupTitle.getPaddedX() + groupTitle.getPaddedWidth() / 2f;
        mStripLayoutHelper.onHoverEnter(groupCenterX, STRIP_HEIGHT / 2f, false);
        assertEquals(groupTitle, mStripLayoutHelper.getLastHoveredGroupTitleForTesting());
        assertNull(mStripLayoutHelper.getLastHoveredTab());
        assertEquals(View.VISIBLE, mTabGroupHoverCardView.getVisibility());
        assertEquals(View.GONE, mTabHoverCardView.getVisibility());

        // Hover move to an unselected tab (tab1).
        float tab1CenterX = tab1.getDrawX() + tab1.getWidth() / 2f;
        mStripLayoutHelper.onHoverMove(tab1CenterX, STRIP_HEIGHT / 2f, false);
        assertNull(mStripLayoutHelper.getLastHoveredGroupTitleForTesting());
        assertEquals(tab1, mStripLayoutHelper.getLastHoveredTab());
        assertEquals(View.GONE, mTabGroupHoverCardView.getVisibility());
        assertEquals(View.VISIBLE, mTabHoverCardView.getVisibility());

        // Hover exit clears hover state and hides the hover card.
        mStripLayoutHelper.onHoverExit(/* inTabStrip= */ false);
        assertNull(mStripLayoutHelper.getLastHoveredGroupTitleForTesting());
        assertNull(mStripLayoutHelper.getLastHoveredTab());
        assertEquals(View.GONE, mTabGroupHoverCardView.getVisibility());
        assertEquals(View.GONE, mTabHoverCardView.getVisibility());
    }

    private void initializeTabHoverTest() {
        initializeTest(/* tabIndex= */ 3, /* numTabs= */ 4);
        resizeStrip(STRIP_WIDTH);
        for (int i = 0; i < mModel.getCount(); i++) {
            when(mModel.getTabAt(i).getUrl()).thenReturn(URL);
        }
        mTabHoverCardView =
                (TabHoverCardView)
                        mActivity
                                .getLayoutInflater()
                                .inflate(R.layout.tab_hover_card_holder, /* root= */ null);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mModel);
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic());
        mTabHoverCardView.initialize(mTabModelSelector, () -> mTabContentManager);
        mStripLayoutHelper.setTabHoverCardView(mTabHoverCardView);
        mTabGroupHoverCardView =
                (TabGroupHoverCardView)
                        mActivity
                                .getLayoutInflater()
                                .inflate(R.layout.tab_group_hover_card_holder, /* root= */ null);
        mTabGroupHoverCardView.initialize(mTabModelSelector);
        mStripLayoutHelper.setTabGroupHoverCardView(mTabGroupHoverCardView);
        // For ease of dp/px calculation.
        mTabHoverCardView.getContext().getResources().getDisplayMetrics().density = 1f;
    }

    @Test
    public void testSetTabModel() {
        // Setup and verify initial state.
        initializeTest(/* tabIndex= */ 0);
        TabGroupObserver observer = mStripLayoutHelper.getTabGroupObserverForTesting();
        verify(mModel).addTabGroupObserver(observer);

        // Set a new TabModel.
        TabModel newModel = mock(TabModel.class);
        mStripLayoutHelper.setTabModel(newModel, mTabCreator, true);

        // Verify the observers have been updated as expected.
        verify(mModel).removeTabGroupObserver(observer);
        verify(newModel).addTabGroupObserver(observer);
    }

    @Test
    public void testSetLayerTitleCache() {
        // Setup. Group 2nd and 3rd tab.
        String expectedTitle = TabGroupTitleUtils.getDefaultTitle(mContext, 2);
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 3, TAB_GROUP_ID_1);

        // Set a new LayerTitleCache.
        LayerTitleCache newTitleCache = mock(LayerTitleCache.class);
        mStripLayoutHelper.setLayerTitleCache(newTitleCache);

        // Verify the observers have been updated as expected.
        verify(newTitleCache).getTitleWidth(eq(false), eq(expectedTitle));
    }

    @Test
    public void testDestroy() {
        // Setup.
        initializeTest(/* tabIndex= */ 0);
        TabGroupObserver observer = mStripLayoutHelper.getTabGroupObserverForTesting();

        // Destroy the instance.
        mStripLayoutHelper.destroy();

        // Verify the observer has been removed as expected.
        verify(mModel).removeTabGroupObserver(observer);
    }

    @Test
    public void testHoverCardDelay() {
        initializeTabHoverTest();

        assertEquals(
                "Hover card delay for min tab is incorrect.",
                HoverCardView.MIN_HOVER_CARD_DELAY_MS,
                mStripLayoutHelper.getHoverCardDelay(TAB_WIDTH_SMALL));
        assertEquals(
                "Hover card delay for width < min tab is incorrect.",
                HoverCardView.MIN_HOVER_CARD_DELAY_MS,
                mStripLayoutHelper.getHoverCardDelay(TAB_WIDTH_SMALL - 1.f));
        assertEquals(
                "Hover card delay for medium tab is incorrect.",
                684,
                mStripLayoutHelper.getHoverCardDelay(TAB_WIDTH_MEDIUM));
        assertEquals(
                "Hover card delay for max tab is incorrect.",
                HoverCardView.MAX_HOVER_CARD_DELAY_MS,
                mStripLayoutHelper.getHoverCardDelay(MAX_TAB_WIDTH_DP));
    }

    @Test
    public void testTabHoverCardViewIsNullMetric() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                StripLayoutHelper
                                        .NULL_TAB_HOVER_CARD_VIEW_SHOW_DELAYED_HISTOGRAM_NAME)
                        .build();

        initializeTabHoverTest();

        // Create calls on the correct states.
        mStripLayoutHelper.updateLastHoveredView(
                mStripLayoutHelper.getStripLayoutTabsForTesting()[0]);
        mStripLayoutHelper.clearHoverState();

        histogramWatcher.assertExpected(
                "Shouldn't record any unexpectedly null mTabHoverCardView calls.");

        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                StripLayoutHelper
                                        .NULL_TAB_HOVER_CARD_VIEW_SHOW_DELAYED_HISTOGRAM_NAME,
                                false)
                        .build();

        // Destroy the instance.
        mStripLayoutHelper.destroy();

        // Create calls on the incorrect states.
        mStripLayoutHelper.updateLastHoveredView(
                mStripLayoutHelper.getStripLayoutTabsForTesting()[0]);

        // Check histograms.
        histogramWatcher.assertExpected(
                "Should record an unexpectedly null mTabHoverCardView during the immediate"
                        + " ShowTabHoverCardView call.");
    }

    @Test
    public void testTouchTargetBoundsOnTopPaddingUpdate() {
        // Setup some tabs and group some.
        initializeTest(/* tabIndex= */ 1);
        resizeStrip(STRIP_WIDTH);
        groupTabs(1, 3, TAB_GROUP_ID_1);

        // Simulate top padding update.
        mStripLayoutHelper.onSizeChanged(
                STRIP_WIDTH,
                STRIP_HEIGHT,
                false,
                TIMESTAMP,
                PADDING_LEFT,
                PADDING_RIGHT,
                PADDING_TOP);

        // Verify touch target bounds of all strip views including tab close buttons and the NTB.
        var stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();
        for (int i = 0; i < stripViews.length; i++) {
            assertEquals(
                    "Touch target top bound for view "
                            + stripViews[i].getAccessibilityDescription()
                            + " is incorrect.",
                    PADDING_TOP,
                    stripViews[i].getTouchTargetBounds().top,
                    0f);
            assertEquals(
                    "Touch target bottom bound for view "
                            + stripViews[i].getAccessibilityDescription()
                            + " is incorrect.",
                    PADDING_TOP + STRIP_HEIGHT,
                    stripViews[i].getTouchTargetBounds().bottom,
                    0f);
            if (stripViews[i] instanceof StripLayoutTab tab) {
                assertEquals(
                        "Touch target top bound for tab's close button is incorrect.",
                        PADDING_TOP,
                        tab.getCloseButton().getTouchTargetBounds().top,
                        0f);
                assertEquals(
                        "Touch target bottom bound for tab's close button is incorrect.",
                        PADDING_TOP + STRIP_HEIGHT,
                        tab.getCloseButton().getTouchTargetBounds().bottom,
                        0f);
            }
        }
        // topBound(15) = ntbOffsetY(3) + topPadding(20) - touchSlop(8)
        // bottomBound(63) = ntbOffsetY(3) + topPadding(20) + ntbHeight(32) + touchSlop(8)
        assertEquals(
                "Touch target top bound for NTB is incorrect.",
                15,
                mStripLayoutHelper.getNewTabButton().getTouchTargetBounds().top,
                0f);
        assertEquals(
                "Touch target bottom bound for NTB is incorrect.",
                63,
                mStripLayoutHelper.getNewTabButton().getTouchTargetBounds().bottom,
                0f);
    }

    @Test
    public void testScroll_VerticalAxis() {
        // verticalAxisScroll below is positive, so scroll to the right towards the last tab,
        // by SCROLL_SPEED_FACTOR.
        testScroll(
                /* horizontalAxisScroll= */ 0.0f,
                /* verticalAxisScroll= */ 2.4f,
                /* isRtl= */ false,
                /* expectedScrollDelta= */ StripLayoutHelper.SCROLL_SPEED_FACTOR);
    }

    @Test
    public void testScroll_VerticalAxis_Rtl() {
        // verticalAxisScroll below is positive, so scroll to the left towards the last tab
        // (RTL layouts), by SCROLL_SPEED_FACTOR.
        testScroll(
                /* horizontalAxisScroll= */ 0.0f,
                /* verticalAxisScroll= */ 2.4f,
                /* isRtl= */ true,
                /* expectedScrollDelta= */ -StripLayoutHelper.SCROLL_SPEED_FACTOR);
    }

    @Test
    public void testScroll_HorizontalAxis() {
        // horizontalAxisScroll below is positive, so scroll to the right by SCROLL_SPEED_FACTOR.
        testScroll(
                /* horizontalAxisScroll= */ 2.4f,
                /* verticalAxisScroll= */ 0.0f,
                /* isRtl= */ false,
                /* expectedScrollDelta= */ StripLayoutHelper.SCROLL_SPEED_FACTOR);
    }

    @Test
    public void testScroll_HorizontalAxis_Rtl() {
        // horizontalAxisScroll below is positive, so scroll to the right by SCROLL_SPEED_FACTOR.
        // Note that this is still true for RTL layouts. We should respect the user's
        // scrolling direction.
        testScroll(
                /* horizontalAxisScroll= */ 2.4f,
                /* verticalAxisScroll= */ 0.0f,
                /* isRtl= */ true,
                /* expectedScrollDelta= */ StripLayoutHelper.SCROLL_SPEED_FACTOR);
    }

    @Test
    public void testScroll_BothVerticalAndHorizontalAxes() {
        // Only honor horizontalAxisScroll, which is positive, so scroll to the right by
        // SCROLL_SPEED_FACTOR.
        testScroll(
                /* horizontalAxisScroll= */ 2.4f,
                /* verticalAxisScroll= */ -2.4f,
                /* isRtl= */ false,
                /* expectedScrollDelta= */ StripLayoutHelper.SCROLL_SPEED_FACTOR);
    }

    @Test
    public void testScroll_BothVerticalAndHorizontalAxes_Rtl() {
        // Only honor horizontalAxisScroll, which is positive, so scroll to the right by
        // SCROLL_SPEED_FACTOR.
        // Note that this is still true for RTL layouts. We should respect the user's
        // scrolling direction.
        testScroll(
                /* horizontalAxisScroll= */ 2.4f,
                /* verticalAxisScroll= */ -2.4f,
                /* isRtl= */ true,
                /* expectedScrollDelta= */ StripLayoutHelper.SCROLL_SPEED_FACTOR);
    }

    @Test
    public void testOpenContextMenu_notApplicable() {
        initializeTest(/* tabIndex= */ 0);
        setupForIndividualTabContextMenu();
        assertFalse(
                "If nothing is keyboard focused, expect context menu to not open",
                mStripLayoutHelper.openKeyboardFocusedContextMenu());
    }

    @Test
    public void testOpenContextMenu_tab() {
        initializeTest(/* tabIndex= */ 0);
        setupForIndividualTabContextMenu();
        StripLayoutTab tabToFocus = mStripLayoutHelper.getStripLayoutTabsForTesting()[0];
        tabToFocus.setKeyboardFocused(true);
        assertTrue(
                "Expected openKeyboardFocusedContextMenu to return true if tab context menu opened",
                mStripLayoutHelper.openKeyboardFocusedContextMenu());
        verify(mTabContextMenuCoordinator, times(1)).showMenu(any(), any(), eq(false));
    }

    @Test
    public void testOpenContextMenu_placeholderTab() {
        mStripLayoutHelper = createStripLayoutHelper(/* rtl= */ false, /* incognito= */ false);
        mStripLayoutHelper.setTabModelStartupInfo(5, 2, false);
        mStripLayoutHelper.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);
        StripLayoutTab placeholderTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[0];
        placeholderTab.setKeyboardFocused(true);

        // Before TabModel is set (mModel == null).
        assertFalse(
                "Context menu should not open before tab model is set.",
                mStripLayoutHelper.openKeyboardFocusedContextMenu());

        // After TabModel is set, placeholder tab still has Tab.INVALID_TAB_ID.
        MockTabModel tabModel = new MockTabModel(mProfile, null);
        tabModel.addTab(/* id= */ 0);
        tabModel.setIndex(0, TabSelectionType.FROM_NEW);
        tabModel.setActive(true);
        mStripLayoutHelper.setTabModel(tabModel, mTabCreator, false);
        placeholderTab = mStripLayoutHelper.getStripLayoutTabsForTesting()[0];
        assertTrue("Tab should be a placeholder.", placeholderTab.getIsPlaceholder());
        placeholderTab.setKeyboardFocused(true);

        assertFalse(
                "Context menu should not open for a placeholder tab.",
                mStripLayoutHelper.openKeyboardFocusedContextMenu());
        verify(mTabContextMenuCoordinator, never()).showMenu(any(), any(), anyBoolean());
    }

    @Test
    public void testOpenContextMenu_dyingOrClosingOrMissingTab() {
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);
        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();

        // Dying strip tab (via long-press and secondary click, since getVirtualViews skips dying
        // tabs).
        stripTabs[0].setClosingState(ClosingState.DYING);
        mStripLayoutHelper.setTabAtPositionForTesting(stripTabs[0]);
        mStripLayoutHelper.onLongPress(LONG_PRESS_X, LONG_PRESS_Y);
        mStripLayoutHelper.click(
                TIMESTAMP, LONG_PRESS_X, LONG_PRESS_Y, MotionEvent.BUTTON_SECONDARY, 0);
        stripTabs[0].setClosingState(ClosingState.NONE);

        // Closing model tab (via keyboard focus and long-press).
        when(mModel.getTabAt(1).isClosing()).thenReturn(true);
        stripTabs[1].setKeyboardFocused(true);
        assertFalse(
                "Context menu should not open for a closing tab.",
                mStripLayoutHelper.openKeyboardFocusedContextMenu());
        mStripLayoutHelper.setTabAtPositionForTesting(stripTabs[1]);
        mStripLayoutHelper.onLongPress(LONG_PRESS_X, LONG_PRESS_Y);
        stripTabs[1].setKeyboardFocused(false);

        // Tab missing from TabModel (via keyboard focus and secondary click).
        when(mModel.getTabById(stripTabs[2].getTabId())).thenReturn(null);
        stripTabs[2].setKeyboardFocused(true);
        assertFalse(
                "Context menu should not open for a tab missing from the model.",
                mStripLayoutHelper.openKeyboardFocusedContextMenu());
        mStripLayoutHelper.setTabAtPositionForTesting(stripTabs[2]);
        mStripLayoutHelper.click(
                TIMESTAMP, LONG_PRESS_X, LONG_PRESS_Y, MotionEvent.BUTTON_SECONDARY, 0);

        verify(mTabContextMenuCoordinator, never()).showMenu(any(), any(), anyBoolean());
        verify(mModel, never()).clearMultiSelection(anyBoolean());
    }

    @Test
    public void testOpenContextMenu_tabGroup() {
        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 1, TAB_GROUP_ID_1);
        setupForGroupContextMenu();
        StripLayoutGroupTitle groupTitle =
                (StripLayoutGroupTitle) mStripLayoutHelper.getStripLayoutViewsForTesting()[0];
        groupTitle.setKeyboardFocused(true);
        assertTrue(
                "Expected openKeyboardFocusedContextMenu to return true if tab context menu opened",
                mStripLayoutHelper.openKeyboardFocusedContextMenu());
        verify(mTabGroupContextMenuCoordinator, times(1)).showMenu(any(), any());
    }

    @Test
    public void testOpenContextMenu_newTabButton() {
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.setTabStripContextMenuCoordinatorForTesting(
                mTabStripContextMenuCoordinator);
        mStripLayoutHelper.getNewTabButton().setKeyboardFocused(true);
        assertTrue(
                "Expected openKeyboardFocusedContextMenu to return true if strip context menu"
                        + " opened",
                mStripLayoutHelper.openKeyboardFocusedContextMenu());
        verify(mTabStripContextMenuCoordinator, times(1)).showMenu(any(), eq(false), any());
    }

    @Test
    public void testTabCreated_HorizontalAnimation() {
        // Initialize with default amount of tabs. Clear any animations.
        initializeTest(/* tabIndex= */ 3);
        mStripLayoutHelper.finishAnimationsAndPushTabUpdates();
        assertNull(
                "Animation should not be running.",
                mStripLayoutHelper.getRunningAnimatorForTesting());

        // Act: Create new tab in model and trigger update in tab strip.
        mModel.addTab("new tab");
        mStripLayoutHelper.tabCreated(TIMESTAMP, 5, true, false, false);
    }

    @Test
    public void testTabClosing_HorizontalAnimation() {
        // Arrange
        int tabCount = 10;
        initializeTest(/* tabIndex= */ 9, tabCount);
        resizeStrip(STRIP_WIDTH);
        setupForAnimations();

        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Act: Fake the tab closure.
        closeTabAt(/* index= */ 9);

        // Assert: Tab is closed.
        int expectedTabCount = 9;
        assertEquals(
                "Unexpected tabs count",
                expectedTabCount,
                mStripLayoutHelper.getStripLayoutTabsForTesting().length);

        // Assert: There should only be one set of animations.
        assertNull(mStripLayoutHelper.getRunningAnimatorForTesting());
    }

    @Test
    public void testMultiSelect_CtrlClick_SelectsAndActivatesTab() {
        initializeTest(/* tabIndex= */ 0);
        // Update layout to set view draw properties
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Arrange
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        StripLayoutView[] stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // Act
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 2),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_CTRL_ON);

        // Verify the clicked tab becomes the active tab.
        verify(mModel).setIndex(eq(2), anyInt());
        // Assert
        assertTrue(
                "Clicked tab should be in the multi-select set.",
                mModel.isTabMultiSelected(tabs[2].getTabId()));
        assertTrue(
                "Previously selected tab should also be in the multi-select set",
                mModel.isTabMultiSelected(tabs[0].getTabId()));
    }

    @Test
    public void testMultiSelect_CtrlClick_TogglesSelection() {
        initializeTest(/* tabIndex= */ 0);
        // Update layout to set view draw properties
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Arrange
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        int clickedTabId = tabs[2].getTabId();
        StripLayoutView[] stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // Act: First click to select a different tab.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 2),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_CTRL_ON);
        assertTrue(
                "Tab should be selected after first Ctrl+Click.",
                mModel.isTabMultiSelected(clickedTabId));

        // Act: Second click to deselect the other tab.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 0),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_CTRL_ON);

        // Assert
        assertFalse(
                "Tab should be deselected after second Ctrl+Click.",
                mModel.isTabMultiSelected(tabs[0].getTabId()));
    }

    @Test
    public void testMultiSelect_ShiftClick_SelectsRange() {
        initializeTest(/* tabIndex= */ 1); // Start with Tab 1 active (this is the anchor).
        // Update layout to set view draw properties
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Arrange
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        StripLayoutView[] stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // Act: Shift+Click Tab 3.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 3),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_SHIFT_ON);

        // Assert: Tabs 1, 2, and 3 should be selected.
        assertEquals(
                "Should be 3 tabs selected in the range.", 3, mModel.getMultiSelectedTabsCount());
        assertTrue("Tab 1 should be selected.", mModel.isTabMultiSelected(tabs[1].getTabId()));
        assertTrue("Tab 2 should be selected.", mModel.isTabMultiSelected(tabs[2].getTabId()));
        assertTrue("Tab 3 should be selected.", mModel.isTabMultiSelected(tabs[3].getTabId()));

        // Verify the clicked tab becomes the active tab.
        verify(mModel).setIndex(eq(3), anyInt());
        // Verify the anchor tab is set to 1, and has not been reset.
        assertEquals(
                "Anchor tab should not change during a Shift+Click sequence.",
                tabs[1].getTabId(),
                mStripLayoutHelper.getAnchorTabIdForTesting());
    }

    @Test
    public void testMultiSelect_ShiftClick_IsDestructive() {
        initializeTest(/* tabIndex= */ 2);
        // Update layout to set view draw properties
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Arrange
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        StripLayoutView[] stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // Act: First, Shift+Click tab 3.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 3),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_SHIFT_ON);
        assertEquals("Initial selection should have 2 tab.", 2, mModel.getMultiSelectedTabsCount());
        assertEquals(
                "Anchor should be tab 2.",
                tabs[2].getTabId(),
                mStripLayoutHelper.getAnchorTabIdForTesting());
        // Verify the clicked tab becomes the active tab.
        verify(mModel).setIndex(eq(3), anyInt());

        // Act: Now, Shift+Click tab 0. This should clear the old selection.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 0),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_SHIFT_ON);

        // Assert: The old selection {3} is gone, and the new range {0, 1, 2} is selected.
        assertEquals(
                "Should be 3 tabs selected in the new range.",
                3,
                mModel.getMultiSelectedTabsCount());
        assertFalse("Tab 3 should not be selected.", mModel.isTabMultiSelected(tabs[3].getTabId()));
        assertTrue("Tab 0 should be selected.", mModel.isTabMultiSelected(tabs[0].getTabId()));
        assertTrue("Tab 1 should be selected.", mModel.isTabMultiSelected(tabs[1].getTabId()));
        assertTrue("Tab 2 should be selected.", mModel.isTabMultiSelected(tabs[2].getTabId()));
        // Verify the clicked tab becomes the active tab.
        verify(mModel).setIndex(eq(0), anyInt());
    }

    @Test
    public void testMultiSelect_ShiftCtrlClick_IsAdditive() {
        initializeTest(/* tabIndex= */ 0);
        // Update layout to set view draw properties
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Arrange
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        StripLayoutView[] stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // Act: First, Ctrl+Click tab 4.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 4),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_CTRL_ON);
        assertTrue("Tab 0 should be selected.", mModel.isTabMultiSelected(tabs[0].getTabId()));
        assertTrue("Tab 4 should be selected.", mModel.isTabMultiSelected(tabs[4].getTabId()));

        // Act: Now, Shift+Ctrl+Click tab 2.
        // This should add the range {2, 3, 4} to the selection {0, 4}.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 2),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_SHIFT_ON | KeyEvent.META_CTRL_ON);

        // Assert: The final selection should be {0, 2, 3, 4}.
        assertEquals(
                "Should be 4 tabs in the final selection.", 4, mModel.getMultiSelectedTabsCount());
        assertTrue(
                "Tab 0 should still be selected.", mModel.isTabMultiSelected(tabs[0].getTabId()));
        assertFalse("Tab 1 should not be selected.", mModel.isTabMultiSelected(tabs[1].getTabId()));
        assertTrue("Tab 2 should be selected.", mModel.isTabMultiSelected(tabs[2].getTabId()));
        assertTrue("Tab 3 should be selected.", mModel.isTabMultiSelected(tabs[3].getTabId()));
        assertTrue("Tab 4 should be selected.", mModel.isTabMultiSelected(tabs[4].getTabId()));
    }

    @Test
    public void testMultiSelect_ShiftClick_AfterExternalTabSwitch_ReanchorsToCurrentTab() {
        initializeTest(/* tabIndex= */ 0);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        StripLayoutView[] stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // Shift+Click tab 1 to select {0, 1} with anchor at tab 0.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 1),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_SHIFT_ON);
        assertEquals(2, mModel.getMultiSelectedTabsCount());
        assertEquals(tabs[0].getTabId(), mStripLayoutHelper.getAnchorTabIdForTesting());

        // External activation of tab 4 clears the multi-selection outside TabMultiSelectHelper.
        mModel.setIndex(4, TabSelectionType.FROM_USER);
        assertEquals(1, mModel.getMultiSelectedTabsCount());

        // A subsequent Shift+Click on tab 3 should re-anchor to tab 4 and select {3, 4}.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 3),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_SHIFT_ON);

        assertEquals(tabs[4].getTabId(), mStripLayoutHelper.getAnchorTabIdForTesting());
        assertEquals(2, mModel.getMultiSelectedTabsCount());
        assertFalse(mModel.isTabMultiSelected(tabs[0].getTabId()));
        assertFalse(mModel.isTabMultiSelected(tabs[1].getTabId()));
        assertFalse(mModel.isTabMultiSelected(tabs[2].getTabId()));
        assertTrue(mModel.isTabMultiSelected(tabs[3].getTabId()));
        assertTrue(mModel.isTabMultiSelected(tabs[4].getTabId()));
    }

    @Test
    public void testMultiSelect_StandardClick_ClearsSelection() {
        initializeTest(/* tabIndex= */ 0);
        // Update layout to set view draw properties
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Arrange
        StripLayoutView[] stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // Act: First, select a few tabs.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 1),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_CTRL_ON);
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 3),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_CTRL_ON);
        assertEquals(
                "Initial selection should have 3 tabs.", 3, mModel.getMultiSelectedTabsCount());

        // Act: Now, perform a standard click on another tab.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 0),
                0,
                MotionEvent.BUTTON_PRIMARY,
                0);

        // The active tab is always considered selected.
        assertEquals(
                "Selection should be empty after a standard click.",
                1,
                mModel.getMultiSelectedTabsCount());
        // Verify the clicked tab becomes the active tab.
        verify(mModel, times(3)).setIndex(anyInt(), anyInt()); // 2 for Ctrl, 1 for standard click
    }

    @Test
    public void testMultiSelect_ShiftClick_ThroughCollapsedGroup_ExpandsGroup() {
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 4, TAB_GROUP_ID_1);
        when(mModel.getTabGroupCollapsed(TAB_GROUP_ID_1)).thenReturn(true);
        // Update layout to set view draw properties
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // Shift+Click a tab across the collapsed group. Anchor is tab 0.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 4),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_SHIFT_ON);

        verify(mModel).setTabGroupCollapsed(eq(TAB_GROUP_ID_1), eq(false), anyBoolean());
    }

    @Test
    public void testMultiSelect_CtrlClick_OnActiveTab_SelectsLeftmost() {
        initializeTest(/* tabIndex= */ 0);
        // Update layout to set view draw properties
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        StripLayoutView[] stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();

        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 4),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_CTRL_ON);
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 2),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_CTRL_ON);
        assertEquals("Initial selection should have 3 tabs", 3, mModel.getMultiSelectedTabsCount());

        // Ctrl+Click the active tab (tab 2) to deselect it.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 2),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_CTRL_ON);

        // The new active tab is the leftmost tab (tab 0) and tab 2 is deselected.
        verify(mModel).setIndex(eq(0), anyInt());
        assertEquals("Final selection should have 2 tabs", 2, mModel.getMultiSelectedTabsCount());
        assertTrue("Tab 0 should be selected.", mModel.isTabMultiSelected(tabs[0].getTabId()));
        assertTrue("Tab 4 should be selected.", mModel.isTabMultiSelected(tabs[4].getTabId()));
    }

    @Test
    public void testMultiSelect_CtrlClick_ResetsAnchorTab() {
        initializeTest(/* tabIndex= */ 1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        StripLayoutView[] stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // Shift+Click Tab 3 to establish an anchor tab (which will be Tab 1).
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 3),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_SHIFT_ON);

        // Anchor should be tab 1.
        assertEquals(
                "Anchor tab should be set after Shift+Click.",
                tabs[1].getTabId(),
                mStripLayoutHelper.getAnchorTabIdForTesting());

        // Ctrl+Click any other tab (Tab 0).
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 0),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_CTRL_ON);

        // The anchor tab should now be reset.
        assertEquals(
                "Anchor tab should be reset after a Ctrl+Click.",
                Tab.INVALID_TAB_ID,
                mStripLayoutHelper.getAnchorTabIdForTesting());
    }

    @Test
    public void testTabContextMenu_MultipleTabsSelected() {
        // Setup
        initializeTest(/* tabIndex= */ 0);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        mStripLayoutHelper.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        StripLayoutView[] stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // Ctrl+Click tab 1 and 3 to multi-select them along with the current tab (0).
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 1),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_CTRL_ON);
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 3),
                0,
                MotionEvent.BUTTON_PRIMARY,
                KeyEvent.META_CTRL_ON);

        // Right-click on one of the selected tabs to open the context menu.
        mStripLayoutHelper.click(
                TIMESTAMP,
                getClickCoordinateForTabAtIndex(stripViews, 1),
                0,
                MotionEvent.BUTTON_SECONDARY,
                0);

        // Verify
        List<Integer> expectedTabIds =
                List.of(tabs[0].getTabId(), tabs[1].getTabId(), tabs[3].getTabId());
        verify(mTabContextMenuCoordinator)
                .showMenu(
                        any(),
                        argThat(anchorInfo -> anchorInfo.getAllTabIds().equals(expectedTabIds)),
                        eq(false));
    }

    @Test
    public void testTabContextMenu_MultipleTabsSelected_WithGroup() {
        // Setup
        initializeTest(/* tabIndex= */ 0);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] stripViews = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutTab tab = (StripLayoutTab) stripViews[4];
        tab.setKeyboardFocused(true);
        // Action: Multiselect the keyboard focused tab.
        mStripLayoutHelper.multiselectKeyboardFocusedItem();
        // Verify
        assertTrue(mModel.isTabMultiSelected(tab.getTabId()));
        // Action : Multiselect the keyboard focused tab again to deselect it.
        mStripLayoutHelper.multiselectKeyboardFocusedItem();
        // Verify
        assertFalse(mModel.isTabMultiSelected(tab.getTabId()));
    }

    // 1. Moving a tab to higher indices, leaving a tab group
    @Test
    public void testKeyboardShortcut_MoveTabToHigherIndex_LeavingGroup() {
        // Setup: 5 tabs, with tabs 1, 2, 3 in a group: 0, [1, 2, 3], 4
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 4, TAB_GROUP_ID_1);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutTab tab = (StripLayoutTab) views[4]; // Tab with ID 3 (skip group indicator)
        tab.setKeyboardFocused(true);

        // Action: Move tab 3 "to the right".
        mStripLayoutHelper.moveSelectedStripView(false);

        // Verify: Tab 3 has left the group but is still at index 3.
        // Original model: 0, [1, 2, 3], 4
        // Expected model: 0, [1, 2], 3, 4
        verify(mTabUngrouper, times(1))
                .ungroupTabs(eq(List.of(mModel.getTabAt(3))), eq(true), eq(true), any());
    }

    // 2. Moving a tab to higher indices, leaving a tab group, when the tab is at the end
    @Test
    public void testKeyboardShortcut_MoveTabToHigherIndex_LeavingGroup_AtEnd() {
        // Setup: 5 tabs, with tabs 2, 3, 4 in a group: 0, 1, [2, 3, 4]
        initializeTest(/* tabIndex= */ 0);
        groupTabs(2, 5, TAB_GROUP_ID_1);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutTab tab = (StripLayoutTab) views[5]; // Tab with ID 4 (skip group indicator)
        tab.setKeyboardFocused(true);

        // Action: Move tab 4 "to the right".
        mStripLayoutHelper.moveSelectedStripView(false);

        // Verify: Tab 3 has left the group but is still at index 3.
        // Original model: 0, 1, [2, 3, 4]
        // Expected model: 0, 1, [2, 3], 4
        verify(mTabUngrouper, times(1))
                .ungroupTabs(eq(List.of(mModel.getTabAt(4))), eq(true), eq(true), any());
        verify(mModel, never()).mergeListOfTabsToExistingGroup(anyList(), any(), any(), anyInt());
        verify(mModel, never()).moveTab(anyInt(), anyInt());
    }

    // 3. Moving a tab to lower indices, joining a tab group
    @Test
    public void testKeyboardShortcut_MoveTabToLowerIndex_JoiningGroup() {
        // Setup: 5 tabs, with tabs 2, 3 in a group: 0, 1, [2, 3], 4
        initializeTest(/* tabIndex= */ 0);
        groupTabs(2, 4, TAB_GROUP_ID_1);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutTab tab = (StripLayoutTab) views[5]; // Tab with ID 4 (skip group indicator)
        tab.setKeyboardFocused(true);

        // Action: Move tab 4 to the left
        mStripLayoutHelper.moveSelectedStripView(true);

        // Verify: Tab 4 has joined the group.
        // Original model: 0, 1, [2, 3], 4
        // Expected model: 0, 1, [2, 3, 4]
        verify(mModel, times(1))
                .mergeListOfTabsToExistingGroup(
                        mTabListCaptor.capture(),
                        eq(TAB_GROUP_ID_1),
                        eq(null),
                        eq(TabGroupMergeNotificationType.DONT_NOTIFY));
        assertTrue(mTabListCaptor.getValue().contains(mModel.getTabById(4)));
        verify(mTabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean(), any());
        verify(mModel, never()).moveTab(anyInt(), anyInt());
    }

    // 4. Moving a tab to higher indices, joining a tab group
    @Test
    public void testKeyboardShortcut_MoveTabToHigherIndex_JoiningGroup() {
        // Setup: 5 tabs, with tabs 2, 3 in a group: 0, 1, [2, 3], 4
        initializeTest(/* tabIndex= */ 0);
        groupTabs(2, 4, TAB_GROUP_ID_1);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutTab tab = (StripLayoutTab) views[1]; // Tab with ID 1
        tab.setKeyboardFocused(true);

        // Action: Move tab 1 to the right, in which case it will cross the group indicator.
        mStripLayoutHelper.moveSelectedStripView(false);

        // Verify: Tab 1 has joined the group.
        // Original model: 0, 1, [2, 3], 4
        // Expected model: 0, [1, 2, 3], 4
        verify(mModel, times(1))
                .mergeListOfTabsToExistingGroup(
                        mTabListCaptor.capture(),
                        eq(TAB_GROUP_ID_1),
                        eq(0),
                        eq(TabGroupMergeNotificationType.DONT_NOTIFY));
        assertTrue(mTabListCaptor.getValue().contains(mModel.getTabById(1)));
        verify(mTabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean(), any());
        verify(mModel, never()).moveTab(anyInt(), anyInt());
    }

    // 5. Moving a tab to lower indices, leaving a tab group, when the tab is at the start
    @Test
    public void testKeyboardShortcut_MoveTabToLowerIndex_LeavingGroup_AtStart() {
        // Setup: 5 tabs, with tabs 0, 1, 2 in a group: [0, 1, 2], 3, 4
        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 3, TAB_GROUP_ID_1);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutTab tab = (StripLayoutTab) views[1]; // Tab with ID 0 (skip group indicator)
        tab.setKeyboardFocused(true);

        // Action: Move tab 1 to the left, in which case it will cross the group indicator
        mStripLayoutHelper.moveSelectedStripView(true);

        // Verify: Tab 1 has left the group and is now at index 0.
        verify(mTabUngrouper, times(1))
                .ungroupTabs(eq(List.of(mModel.getTabAt(0))), eq(false), eq(true), any());
        verify(mModel, never()).mergeListOfTabsToExistingGroup(anyList(), any(), any(), anyInt());
        verify(mModel, never()).moveTab(anyInt(), anyInt());
    }

    // 6. Moving a tab within a tab group
    @Test
    public void testKeyboardShortcut_MoveTab_WithinGroup() {
        // Setup: 5 tabs, with tabs 0, 1, 2 in a group: [0, 1, 2], 3, 4
        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 3, TAB_GROUP_ID_1);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutTab tab = (StripLayoutTab) views[1]; // Tab with ID 0
        tab.setKeyboardFocused(true);

        // Action: Drag tab 0 to the right, where it remains in the group.
        mStripLayoutHelper.moveSelectedStripView(false);

        // Verify: The order within the group has changed.
        verify(mModel, times(1)).moveTab(0, 1);
        verify(mModel, never()).mergeListOfTabsToExistingGroup(anyList(), any(), any(), anyInt());
        verify(mTabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean(), any());
    }

    // 7. Moving a tab but it is not interacting with tab groups
    @Test
    public void testKeyboardShortcut_MoveTab_NoGroupInteraction() {
        // Setup: 5 tabs, all ungrouped.
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutTab tab = (StripLayoutTab) views[1]; // Tab with ID 1
        tab.setKeyboardFocused(true);

        // Action: Move tab 1 to the right.
        mStripLayoutHelper.moveSelectedStripView(false);

        // Verify: The tab order has changed.
        // Original model: 0, 1, 2, 3, 4
        // Expected model: 0, 2, 1, 3, 4
        verify(mModel, times(1)).moveTab(1, 2);
        verify(mModel, never()).mergeListOfTabsToExistingGroup(anyList(), any(), any(), anyInt());
        verify(mTabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean(), any());
    }

    // 8. Moving a tab to the right, past a collapsed tab group
    @Test
    public void testKeyboardShortcut_MoveTab_ToTheRightOfCollapsedGroup() {
        // Setup: 5 tabs, with tabs 1, 2 in a group: 0, [1, 2], 3, 4
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 3, TAB_GROUP_ID_1);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutTab tab = (StripLayoutTab) views[0]; // Tab with ID 0
        tab.setKeyboardFocused(true);
        StripLayoutGroupTitle groupTitle = (StripLayoutGroupTitle) views[1]; // Tab group indicator
        mStripLayoutHelper.collapseTabGroupForTesting(groupTitle, true);

        // Action: Move tab 0 to the right.
        mStripLayoutHelper.moveSelectedStripView(false);

        // Verify: The tab order has changed.
        verify(mModel, times(1)).moveTab(0, 2);
        verify(mModel, never()).mergeListOfTabsToExistingGroup(anyList(), any(), any(), anyInt());
        verify(mTabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean(), any());
    }

    // 9. Moving a tab to the left, past a collapsed tab group
    @Test
    public void testKeyboardShortcut_MoveTab_ToTheLeftOfCollapsedGroup() {
        // Setup: 5 tabs, with tabs 1, 2 in a group: 0, [1, 2], 3, 4
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 3, TAB_GROUP_ID_1);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutTab tab = (StripLayoutTab) views[4]; // Tab with ID 3 (skip group indicator)
        tab.setKeyboardFocused(true);
        StripLayoutGroupTitle groupTitle = (StripLayoutGroupTitle) views[1]; // Tab group indicator
        mStripLayoutHelper.collapseTabGroupForTesting(groupTitle, true);

        // Action: Move tab 3 to the left.
        mStripLayoutHelper.moveSelectedStripView(true);

        // Verify: The tab order has changed.
        verify(mModel, times(1)).moveTab(3, 1);
        verify(mModel, never()).mergeListOfTabsToExistingGroup(anyList(), any(), any(), anyInt());
        verify(mTabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean(), any());
    }

    // 10. Moving a tab group to higher indices, past one tab
    @Test
    public void testKeyboardShortcut_MoveTabGroupToHigherIndex_PastOneTab() {
        // Setup: 5 tabs, with tabs 1, 2 in a group: 0, [1, 2], 3, 4
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 3, TAB_GROUP_ID_1);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutGroupTitle group = (StripLayoutGroupTitle) views[1]; // Group 1
        group.setKeyboardFocused(true);

        // Action: Move Group 1 to the right, past tab 3.
        mStripLayoutHelper.moveSelectedStripView(false);

        // Verify: The group has moved.
        verify(mModel, times(1)).moveGroupToIndex(group.getTabGroupId(), 3);
        verify(mTabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean(), any());
    }

    // 11. Moving a tab group to higher indices, past a tab group
    @Test
    public void testKeyboardShortcut_MoveTabGroupToHigherIndex_PastGroup() {
        // Setup: 4 tabs, Group A (0, 1), Group B (2, 3): [0, 1], [2, 3]
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 4);
        groupTabs(0, 2, TAB_GROUP_ID_1);
        groupTabs(2, 4, TAB_GROUP_ID_2);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutGroupTitle group = (StripLayoutGroupTitle) views[0]; // Group A
        group.setKeyboardFocused(true);

        // Action: Move Group A to the right, past Group B.
        mStripLayoutHelper.moveSelectedStripView(false);

        // Verify: The groups have swapped positions.
        verify(mModel, times(1)).moveGroupToIndex(group.getTabGroupId(), 3);
        verify(mTabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean(), any());
    }

    // 12. Moving a tab group to lower indices, past one tab
    @Test
    public void testKeyboardShortcut_MoveTabGroupToLowerIndex_PastOneTab() {
        // Setup: 5 tabs, with tabs 2, 3 in a group: 0, 1, [2, 3], 4
        initializeTest(/* tabIndex= */ 0);
        groupTabs(2, 4, TAB_GROUP_ID_1);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutGroupTitle group = (StripLayoutGroupTitle) views[2]; // Group 1
        group.setKeyboardFocused(true);

        // Action: Move Group 1 to the left, past tab 1.
        mStripLayoutHelper.moveSelectedStripView(true);

        // Verify: The group has moved.
        verify(mModel, times(1)).moveGroupToIndex(group.getTabGroupId(), 1);
        verify(mTabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean(), any());
    }

    // 13. Moving a tab group to lower indices, past a tab group
    @Test
    public void testKeyboardShortcut_MoveTabGroupToLowerIndex_PastGroup() {
        // Setup: 4 tabs, Group A (0, 1), Group B (2, 3): [0, 1], [2, 3]
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 4);
        groupTabs(0, 2, TAB_GROUP_ID_1);
        groupTabs(2, 4, TAB_GROUP_ID_2);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutGroupTitle group = (StripLayoutGroupTitle) views[3]; // Group B
        group.setKeyboardFocused(true);

        // Action: Move Group B to the left, past Group A.
        mStripLayoutHelper.moveSelectedStripView(true);

        // Verify: The groups have swapped positions.
        verify(mModel, times(1)).moveGroupToIndex(group.getTabGroupId(), 0);
        verify(mTabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean(), any());
    }

    // 14. Moving a tab group to higher indices, past a collapsed tab group
    @Test
    public void testKeyboardShortcut_MoveTabGroupToHigherIndex_PastCollapsedGroup() {
        // Setup: 4 tabs, Group A (0, 1), Group B (2, 3): [0, 1], [2, 3]
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 4);
        groupTabs(0, 2, TAB_GROUP_ID_1);
        groupTabs(2, 4, TAB_GROUP_ID_2);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutGroupTitle group = (StripLayoutGroupTitle) views[0]; // Group A
        mStripLayoutHelper.collapseTabGroupForTesting((StripLayoutGroupTitle) views[3], true);
        group.setKeyboardFocused(true);

        // Action: Move Group A to the right, past Group B.
        mStripLayoutHelper.moveSelectedStripView(false);

        // Verify: The groups have swapped positions.
        verify(mModel, times(1)).moveGroupToIndex(group.getTabGroupId(), 3);
        verify(mTabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean(), any());
    }

    // 15. Moving a tab group to lower indices, past a collapsed tab group
    @Test
    public void testKeyboardShortcut_MoveTabGroupToLowerIndex_PastCollapsedGroup() {
        // Setup: 4 tabs, Group A (0, 1), Group B (2, 3): [0, 1], [2, 3]
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 4);
        groupTabs(0, 2, TAB_GROUP_ID_1);
        groupTabs(2, 4, TAB_GROUP_ID_2);
        mStripLayoutHelper.onTabStateInitialized();

        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutGroupTitle group = (StripLayoutGroupTitle) views[3]; // Group B
        group.setKeyboardFocused(true);
        mStripLayoutHelper.collapseTabGroupForTesting((StripLayoutGroupTitle) views[0], true);

        // Action: Move Group B to the left, past Group A.
        mStripLayoutHelper.moveSelectedStripView(true);

        // Verify: The groups have swapped positions.
        verify(mModel, times(1)).moveGroupToIndex(group.getTabGroupId(), 0);
        verify(mTabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean(), any());
    }

    @Test
    public void testKeyboardShortcut_MoveSelectedStripView_ButtonFocused_ReturnsFalse() {
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.onTabStateInitialized();
        mStripLayoutHelper.getNewTabButton().setKeyboardFocused(true);

        assertFalse(
                "Should not reorder when a button is keyboard focused.",
                mStripLayoutHelper.moveSelectedStripView(/* toLeft= */ true));
    }

    @Test
    public void testKeyboardShortcut_MoveSelectedStripView_UninitializedOrDying_ReturnsFalse() {
        mStripLayoutHelper = createStripLayoutHelper(/* rtl= */ false, /* incognito= */ false);
        mStripLayoutHelper.setTabModelStartupInfo(5, 2, false);
        mStripLayoutHelper.getStripLayoutTabsForTesting()[0].setKeyboardFocused(true);
        assertFalse(
                "Should not reorder before tab model and tab state are initialized.",
                mStripLayoutHelper.moveSelectedStripView(/* toLeft= */ true));

        initializeTest(/* tabIndex= */ 0);
        groupTabs(0, 2, TAB_GROUP_ID_1);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutGroupTitle groupTitle = (StripLayoutGroupTitle) views[0];
        groupTitle.setKeyboardFocused(true);
        groupTitle.setClosingState(ClosingState.DYING);
        assertFalse(
                "Should not reorder a dying group title.",
                mStripLayoutHelper.moveSelectedStripView(/* toLeft= */ true));
    }

    @Test
    public void testReorderAutoScroll_RightGutterWithPinnedTab_RespectsRightBound() {
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 15);
        when(mModel.getTabAt(0).getIsPinned()).thenReturn(true);
        mStripLayoutHelper.setStripLayoutTabsForTesting(new StripLayoutTab[0]);
        mStripLayoutHelper.onTabStateInitialized();
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        float leftBound = mStripLayoutHelper.getFullyVisibleLeftUnpinnedBound();
        float rightBound = mStripLayoutHelper.getFullyVisibleRightUnpinnedBound();
        assertTrue(
                "Expected positive leftBound with pinned tab.",
                leftBound > PADDING_LEFT + PINNED_TAB_WIDTH_DP);

        // Start reorder on an unpinned tab near the right edge and drag right so its right edge is
        // between the buggy bound (rightBound - leftBound - 87.4) and the true bound (rightBound -
        // 87.4).
        mStripLayoutHelper.startReorderModeAtIndexForTesting(7);
        StripLayoutTab tab = mStripLayoutHelper.getStripLayoutTabsForTesting()[7];
        float dragX = mStripLayoutHelper.getLastReorderXForTesting();
        float deltaX = (rightBound - 87.4f - 10f) - (tab.getDrawX() + tab.getWidth());
        dragX += deltaX;
        mStripLayoutHelper.drag(dragX, 0f, deltaX);

        mStripLayoutHelper.updateLayout(TIMESTAMP);
        mStripLayoutHelper.updateLayout(TIMESTAMP + 100);
        mStripLayoutHelper.updateLayout(TIMESTAMP + 150);
        assertTrue(tab.getDrawX() + tab.getWidth() > rightBound - leftBound - 87.4f);
        assertTrue(tab.getDrawX() + tab.getWidth() < rightBound - 87.4f);
        assertEquals(
                "Should not auto-scroll before reaching right gutter.",
                0f,
                mStripLayoutHelper.getScrollOffset(),
                EPSILON);

        // Drag into the true right gutter (> rightBound - 87.4) and verify auto-scroll starts.
        dragX += 20f;
        mStripLayoutHelper.drag(dragX, 0f, 20f);
        mStripLayoutHelper.updateLayout(TIMESTAMP + 200);
        mStripLayoutHelper.updateLayout(TIMESTAMP + 300);
        mStripLayoutHelper.updateLayout(TIMESTAMP + 400);
        assertNotEquals(
                "Should auto-scroll once inside right gutter.",
                0f,
                mStripLayoutHelper.getScrollOffset(),
                EPSILON);
    }

    @Test
    @Feature("Pinned Tabs")
    public void testTabsDrawXAndWidth_PinnedTabs() {
        doTestTabsDrawXAndWidth_PinnedTabs(/* rtl= */ false);
    }

    @Test
    @Feature("Pinned Tabs")
    public void testTabsDrawXAndWidth_PinnedTabs_Rtl() {
        doTestTabsDrawXAndWidth_PinnedTabs(/* rtl= */ true);
    }

    private void doTestTabsDrawXAndWidth_PinnedTabs(boolean rtl) {
        final int numTabs = 5;
        initializeTest(rtl, /* incognito= */ false, /* tabIndex= */ 0, numTabs);

        // Trigger a size change so the strip layout tab heights and widths get set. In RTL, the
        // paddings are swapped so that the visual start padding is still PADDING_LEFT.
        mStripLayoutHelper.onSizeChanged(
                STRIP_WIDTH,
                STRIP_HEIGHT,
                /* orientationChanged= */ false,
                TIMESTAMP,
                rtl ? PADDING_RIGHT : PADDING_LEFT,
                rtl ? PADDING_LEFT : PADDING_RIGHT,
                /* topPadding= */ 0f);

        // Set the initial scroll offset to trigger an update to draw X positions.
        mStripLayoutHelper.setScrollOffsetForTesting(0);

        // Setup tab model and pin first tab.
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        MockTabModel tabModel = new MockTabModel(mProfile, null);
        tabModel.addTab(0);
        tabModel.addTab(1);
        tabModel.addTab(2);
        tabModel.addTab(3);
        tabModel.addTab(4);
        tabModel.setIndex(0, TabSelectionType.FROM_NEW);
        tabModel.setActive(true);
        tabModel.getTabAt(0).setIsPinned(true);
        tabs[0].setIsPinned(true);

        // Trigger an update to re-compute tabs widths.
        mStripLayoutHelper.setTabModel(tabModel, mTabCreator, true);
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // 193.5(tabWidth) = (800(screenWidth) - 10(leftPadding) - 60(rightPadding) -
        // 40(pinnedTabWidth) + (28(overlapWidth) * 3) / 4(numTab).
        float expectedTabWidthWithPinnedTab = 193.5f;

        // Verify the tabs are resized and positioned correctly after pinning.
        for (int i = 0; i < tabs.length; i++) {
            if (i == 0) {
                assertTrue("The tab should be pinned", tabs[i].getIsPinned());
                assertEquals(
                        "The pinned tab's width is incorrect",
                        PINNED_TAB_WIDTH_DP,
                        tabs[i].getWidth(),
                        0.1f);
                assertFalse(
                        "The pinned tab's close button should hide", tabs[i].canShowCloseButton());
            } else {
                assertFalse("The tab should not be pinned", tabs[i].getIsPinned());
                assertEquals(
                        "The tab's width is incorrect",
                        expectedTabWidthWithPinnedTab,
                        tabs[i].getWidth(),
                        0.1f);
                assertTrue(
                        "The unpinned tab's close button should show",
                        tabs[i].canShowCloseButton());
            }
        }
        assertTabsDrawX(tabs, rtl);

        // Unpin first tab and trigger an update.
        tabModel.getTabAt(0).setIsPinned(false);
        tabs[0].setIsPinned(false);
        mStripLayoutHelper.setStripLayoutTabsForTesting(new StripLayoutTab[0]);
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // 168.4(tabWidth) = (800(screenWidth) - 10(leftPadding) - 60(rightPadding) +
        // 28(overlapWidth) * 4) / 5(numTab).
        float expectedWidthNoPinnedTab = 168.4f;

        // Verify the tabs are resized and positioned correctly after unpinning.
        tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        for (StripLayoutTab tab : tabs) {
            assertEquals(
                    "The tab's width is incorrect", expectedWidthNoPinnedTab, tab.getWidth(), 0.1f);
        }
        assertTabsDrawX(tabs, rtl);
    }

    /**
     * Asserts that the given tabs are laid out back-to-back (accounting for tab overlap) starting
     * from the visual start of the strip, based on each tab's width.
     */
    private void assertTabsDrawX(StripLayoutTab[] tabs, boolean rtl) {
        float expectedDrawX =
                rtl ? STRIP_WIDTH - PADDING_LEFT - TAB_OVERLAP_WIDTH_DP : PADDING_LEFT;
        for (StripLayoutTab tab : tabs) {
            float advance = tab.getWidth() - TAB_OVERLAP_WIDTH_DP;
            // In RTL, a tab's draw X is its left edge, which is one advance further from the start.
            if (rtl) expectedDrawX -= advance;
            assertEquals("The tab's drawX is incorrect", expectedDrawX, tab.getDrawX(), 0.1f);
            if (!rtl) expectedDrawX += advance;
        }
    }

    private float getClickCoordinateForTabAtIndex(StripLayoutView[] stripViews, int i) {
        return stripViews[i].getTouchTargetBounds().left
                + (stripViews[i].getTouchTargetBounds().right
                        - stripViews[i].getTouchTargetBounds().left);
    }

    /**
     * Tests {@link StripLayoutHelper#onScroll(float, float)}
     *
     * @param horizontalAxisScroll parameter to pass to {@link StripLayoutHelper#onScroll(float,
     *     float)}
     * @param verticalAxisScroll parameter to pass to {@link StripLayoutHelper#onScroll(float,
     *     float)}
     * @param isRtl whether to test RTL layouts
     * @param expectedScrollDelta a 1-D vector on the X axis under the window coordinate system,
     *     representing the direction and distance the tab strip should be scrolled
     */
    private void testScroll(
            float horizontalAxisScroll,
            float verticalAxisScroll,
            boolean isRtl,
            float expectedScrollDelta) {
        initializeTest(isRtl, /* incognito= */ false, /* tabIndex= */ 2, /* numTabs= */ 22);
        resizeStrip(STRIP_WIDTH);

        // Set initial scroll offset under ScrollDelegate's dynamic coordinate system
        // (not the static window coordinate system), which means:
        // * For LTR layouts: scroll the tab strip to the left by 1000dp.
        // * For RTL layouts: scroll the tab strip to the right by 1000dp.
        mStripLayoutHelper.setScrollOffsetForTesting(-1000);
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // mStripLayoutHelper.getScrollOffset() returns a vector under ScrollDelegate's dynamic
        // coordinate system, so we need to convert it to the static window coordinate system for
        // consistency in the test.
        float originalOffset = MathUtils.flipSignIf(mStripLayoutHelper.getScrollOffset(), isRtl);

        mStripLayoutHelper.onScroll(horizontalAxisScroll, verticalAxisScroll);
        mStripLayoutHelper.finishScrollForTesting();
        mStripLayoutHelper.updateLayout(TIMESTAMP);

        // Assert scroll offset position (under the window coordinate system).
        float expectedOffset = originalOffset + expectedScrollDelta;
        float actualOffset = MathUtils.flipSignIf(mStripLayoutHelper.getScrollOffset(), isRtl);
        assertEquals(
                "StripLayoutHelper scrolled to the wrong offset.",
                expectedOffset,
                actualOffset,
                0.0);
    }

    private void setupDragDropState() {
        ChromeDropDataAndroid dropData =
                new ChromeTabDropDataAndroid.Builder().withTab(mTab).build();
        Token dragToken =
                DragDropGlobalState.store(
                        /* dragSourceInstanceId= */ 1, dropData, /* dragShadowBuilder= */ null);
        TabDragHandlerBase.setDragTokenForTesting(dragToken);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC)
    public void testTabUnderlineManagerObserver() {
        initializeTest(/* tabIndex= */ 0);
        int tabId = mModel.getTabAt(0).getId();

        TabUnderlineManager manager = mStripLayoutHelper.getTabUnderlineManagerForTesting();
        assertNotNull("TabUnderlineManager should be initialized when Glic is enabled", manager);

        // Notify via the manager (simulating native JNI callback).
        manager.setUnderlineState(tabId, /* isUnderlined= */ true);
        assertTrue(
                "Tab should show underline indicator when TabUnderlineManager notifies observer",
                mStripLayoutHelper.getStripLayoutTabsForTesting()[0].isUnderlinedForTesting());

        manager.setUnderlineState(tabId, /* isUnderlined= */ false);
        assertFalse(
                "Tab should not show underline indicator when TabUnderlineManager notifies"
                        + " observer",
                mStripLayoutHelper.getStripLayoutTabsForTesting()[0].isUnderlinedForTesting());
    }

    @Test
    public void testHandleTabSearchClick_InvokesDelegate() {
        initializeTest(/* tabIndex= */ 0);
        mStripLayoutHelper.onClick(
                TIMESTAMP,
                mStripLayoutHelper.getTabSearchButton(),
                MotionEventUtils.MOTION_EVENT_BUTTON_NONE,
                0);
        verify(mLeadingButtonDelegate).onTabSearchClicked();
    }

    private void closeTabAt(int index) {
        closeTabAt(mStripLayoutHelper, index);
    }

    /**
     * Closes the tab at {@code index} through a spy of the strip, and returns the animations that
     * the strip started as a result.
     */
    private List<Animator> closeTabAndCaptureAnimations(int index) {
        final StripLayoutHelper stripLayoutHelperSpy = spy(mStripLayoutHelper);
        closeTabAt(stripLayoutHelperSpy, index);

        final InOrder stripLayoutOrder = inOrder(stripLayoutHelperSpy);
        stripLayoutOrder
                .verify(stripLayoutHelperSpy)
                .startAnimations(mAnimationListCaptor.capture(), any());
        return mAnimationListCaptor.getValue();
    }

    private void closeTabAt(StripLayoutHelper stripLayoutHelper, int index) {
        // Store the closingTab immediately, since it's removed in #handleCloseButtonClick, but used
        // in #tabClosed.
        StripLayoutTab[] tabs = stripLayoutHelper.getStripLayoutTabsForTesting();
        Tab closingTab = mModel.getTabAt(index);

        // Fake the click on the tab's close button.
        stripLayoutHelper.handleCloseButtonClick(
                tabs[index], MotionEventUtils.MOTION_EVENT_BUTTON_NONE);

        // Notify that the tab was removed from the model, then finish animations.
        stripLayoutHelper.tabClosed(closingTab);
        stripLayoutHelper.finishAnimations();
    }

    // Link drag and drop.

    private static float getLinkDropLeadingEdge(StripLayoutView view) {
        return LocalizationUtils.isLayoutRtl()
                ? view.getTouchTargetRight()
                : view.getTouchTargetLeft();
    }

    private static float getLinkDropTrailingEdge(StripLayoutView view) {
        return LocalizationUtils.isLayoutRtl()
                ? view.getTouchTargetLeft()
                : view.getTouchTargetRight();
    }

    /** Returns the x-coordinate at {@code fraction} of the view's width from its leading edge. */
    private static float getLinkDropX(StripLayoutView view, float fraction) {
        float leading = getLinkDropLeadingEdge(view);
        return leading + fraction * (getLinkDropTrailingEdge(view) - leading);
    }

    /** Verifies that a link dropped at {@code xDp} opens in a new tab at {@code expectedIndex}. */
    private void verifyLinkDropInsertsAt(float xDp, int expectedIndex) {
        mStripLayoutHelper.handleLinkDrop(xDp, JUnitTestGURLs.EXAMPLE_URL);

        ArgumentCaptor<LoadUrlParams> captor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mTabCreator)
                .createNewTab(
                        captor.capture(),
                        eq(TabLaunchType.FROM_CHROME_UI),
                        isNull(),
                        eq(expectedIndex));
        assertEquals(JUnitTestGURLs.EXAMPLE_URL.getSpec(), captor.getValue().getUrl());
    }

    @Test
    public void testGetLinkInsertionView_OverTab() {
        doTestGetLinkInsertionViewOverTab(/* rtl= */ false);
    }

    @Test
    public void testGetLinkInsertionView_OverTab_Rtl() {
        doTestGetLinkInsertionViewOverTab(/* rtl= */ true);
    }

    private void doTestGetLinkInsertionViewOverTab(boolean rtl) {
        initializeTest(rtl, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 5);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // The leading half inserts before the tab.
        assertEquals(
                views[2], mStripLayoutHelper.getLinkInsertionView(getLinkDropX(views[2], 0.1f)));
        assertEquals(
                views[2], mStripLayoutHelper.getLinkInsertionView(getLinkDropX(views[2], 0.4f)));

        // The trailing half inserts after the tab.
        assertEquals(
                views[3], mStripLayoutHelper.getLinkInsertionView(getLinkDropX(views[2], 0.6f)));
        assertEquals(
                views[3], mStripLayoutHelper.getLinkInsertionView(getLinkDropX(views[2], 0.9f)));
    }

    @Test
    public void testGetLinkInsertionView_OutsideViews() {
        doTestGetLinkInsertionViewOutsideViews(/* rtl= */ false);
    }

    @Test
    public void testGetLinkInsertionView_OutsideViews_Rtl() {
        doTestGetLinkInsertionViewOutsideViews(/* rtl= */ true);
    }

    private void doTestGetLinkInsertionViewOutsideViews(boolean rtl) {
        initializeTest(rtl, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 5);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        float towardEnd = rtl ? -1f : 1f;

        // Before the first view inserts at the start.
        assertEquals(
                views[0],
                mStripLayoutHelper.getLinkInsertionView(
                        getLinkDropLeadingEdge(views[0]) - towardEnd * 5f));

        // Past the last view inserts at the end.
        assertNull(
                mStripLayoutHelper.getLinkInsertionView(
                        getLinkDropTrailingEdge(views[views.length - 1]) + towardEnd * 20f));
    }

    @Test
    public void testGetLinkInsertionView_ExpandedGroupTitle() {
        doTestGetLinkInsertionViewExpandedGroupTitle(/* rtl= */ false);
    }

    @Test
    public void testGetLinkInsertionView_ExpandedGroupTitle_Rtl() {
        doTestGetLinkInsertionViewExpandedGroupTitle(/* rtl= */ true);
    }

    private void doTestGetLinkInsertionViewExpandedGroupTitle(boolean rtl) {
        initializeTest(rtl, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 5);
        groupTabs(1, 3, TAB_GROUP_ID_1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Views: tab 0, group title, tab 1, tab 2, tab 3, tab 4.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertTrue(views[1] instanceof StripLayoutGroupTitle);

        // The leading half of the title inserts before the group.
        assertEquals(
                views[1], mStripLayoutHelper.getLinkInsertionView(getLinkDropX(views[1], 0.25f)));

        // The trailing half of the title inserts before the group's first tab.
        assertEquals(
                views[2], mStripLayoutHelper.getLinkInsertionView(getLinkDropX(views[1], 0.75f)));
    }

    @Test
    public void testGetLinkInsertionView_ZeroWidthView() {
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 3, TAB_GROUP_ID_1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Views: tab 0, group title, tab 1, tab 2, tab 3, tab 4.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutView title = views[1];
        title.setWidth(0f);

        // A view with no width is skipped, so drops on either side of it insert after it.
        assertEquals(views[2], mStripLayoutHelper.getLinkInsertionView(title.getDrawX() - 1f));
        assertEquals(views[2], mStripLayoutHelper.getLinkInsertionView(title.getDrawX() + 1f));
    }

    @Test
    public void testGetLinkInsertionView_CollapsedGroupTitle() {
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 3, TAB_GROUP_ID_1);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        mStripLayoutHelper.collapseTabGroupForTesting(
                (StripLayoutGroupTitle) views[1], /* isCollapsed= */ true);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Views: tab 0, group title, collapsed tab 1, collapsed tab 2, tab 3, tab 4.
        views = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // The leading half of a collapsed title inserts before the group, and the trailing half
        // inserts after the group.
        assertEquals(
                views[1], mStripLayoutHelper.getLinkInsertionView(getLinkDropX(views[1], 0.25f)));
        assertEquals(
                views[4], mStripLayoutHelper.getLinkInsertionView(getLinkDropX(views[1], 0.75f)));
    }

    @Test
    public void testGetLinkInsertionView_TabsScrolledUnderPinnedTabs() {
        // Use enough tabs for the strip to scroll.
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 20);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        tabs[0].setIsPinned(true);
        // Resize to apply the pinned tab width.
        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);

        // Scroll the unpinned tabs so that only the trailing 40% of tab 1 is visible past the
        // pinned tab.
        float tab1Width = tabs[1].getTouchTargetRight() - tabs[1].getTouchTargetLeft();
        float desiredTab1Left = tabs[0].getTouchTargetRight() - 0.6f * tab1Width;
        mStripLayoutHelper.setScrollOffsetForTesting(
                desiredTab1Left - tabs[1].getTouchTargetLeft());
        assertTrue(tabs[1].getTouchTargetLeft() < tabs[0].getTouchTargetRight());

        // A drop at the end of the pinned tab inserts before tab 1, since the middle of its visible
        // part is past the drop, even though the middle of the whole tab is hidden before it.
        assertEquals(tabs[1], mStripLayoutHelper.getLinkInsertionView(getLinkDropX(tabs[0], 0.9f)));
    }

    @Test
    public void testGetLinkDropTabToLoadInto() {
        doTestGetLinkDropTabToLoadInto(/* rtl= */ false);
    }

    @Test
    public void testGetLinkDropTabToLoadInto_Rtl() {
        doTestGetLinkDropTabToLoadInto(/* rtl= */ true);
    }

    private void doTestGetLinkDropTabToLoadInto(boolean rtl) {
        initializeTest(rtl, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 5);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // The middle half loads into the tab.
        assertEquals(
                views[2],
                mStripLayoutHelper.getLinkDropTabToLoadInto(getLinkDropX(views[2], 0.3f)));
        assertEquals(
                views[2],
                mStripLayoutHelper.getLinkDropTabToLoadInto(getLinkDropX(views[2], 0.7f)));

        // The leading and trailing quarters open a new tab instead.
        assertNull(mStripLayoutHelper.getLinkDropTabToLoadInto(getLinkDropX(views[2], 0.1f)));
        assertNull(mStripLayoutHelper.getLinkDropTabToLoadInto(getLinkDropX(views[2], 0.9f)));
    }

    @Test
    public void testGetLinkDropTabToLoadInto_OverGroupTitle() {
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 3, TAB_GROUP_ID_1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertTrue(views[1] instanceof StripLayoutGroupTitle);

        assertNull(mStripLayoutHelper.getLinkDropTabToLoadInto(getLinkDropX(views[1], 0.5f)));
    }

    @Test
    public void testGetLinkDropTabToLoadInto_PinnedTab() {
        initializeTest(/* tabIndex= */ 0);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        tabs[0].setIsPinned(true);

        // Loading into a pinned tab is allowed.
        assertEquals(
                tabs[0], mStripLayoutHelper.getLinkDropTabToLoadInto(getLinkDropX(tabs[0], 0.5f)));
    }

    @Test
    public void testHandleLinkDrop_LoadsIntoTab() {
        initializeTest(/* tabIndex= */ 0);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        Tab tab = mModel.getTabAt(2);

        mStripLayoutHelper.handleLinkDrop(getLinkDropX(views[2], 0.5f), JUnitTestGURLs.EXAMPLE_URL);

        ArgumentCaptor<LoadUrlParams> captor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(tab).loadUrl(captor.capture());
        assertEquals(JUnitTestGURLs.EXAMPLE_URL.getSpec(), captor.getValue().getUrl());
        assertEquals("The tab should be selected.", 2, mModel.index());
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
    }

    @Test
    public void testHandleLinkDrop_TabMissingFromModel_OpensNewTab() {
        initializeTest(/* tabIndex= */ 0);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        Tab tab = mModel.getTabAt(2);
        when(mModel.getTabById(tabs[2].getTabId())).thenReturn(null);

        // If the tab under the drop isn't in the model, the link opens in a new tab instead.
        verifyLinkDropInsertsAt(getLinkDropX(tabs[2], 0.6f), /* expectedIndex= */ 3);
        verify(tab, never()).loadUrl(any());
    }

    @Test
    public void testHandleLinkDrop_InsertsAtDropPosition() {
        initializeTest(/* tabIndex= */ 0);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();

        verifyLinkDropInsertsAt(getLinkDropX(views[2], 0.1f), /* expectedIndex= */ 2);
    }

    @Test
    public void testHandleLinkDrop_InsertsBeforeGroup() {
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 3, TAB_GROUP_ID_1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // The group title maps to the index of the group's first tab.
        verifyLinkDropInsertsAt(getLinkDropX(views[1], 0.25f), /* expectedIndex= */ 1);
        verify(mModel, never()).mergeListOfTabsToExistingGroup(any(), any(), any(), anyInt());
    }

    @Test
    public void testHandleLinkDrop_JoinsGroupAfterTitle() {
        doTestHandleLinkDropJoinsGroup(
                /* viewIndex= */ 1,
                /* fraction= */ 0.75f,
                /* expectedIndex= */ 1,
                /* expectedIndexInGroup= */ 0);
    }

    @Test
    public void testHandleLinkDrop_JoinsGroupBetweenGroupTabs() {
        doTestHandleLinkDropJoinsGroup(
                /* viewIndex= */ 2,
                /* fraction= */ 0.9f,
                /* expectedIndex= */ 2,
                /* expectedIndexInGroup= */ 1);
    }

    /**
     * Drops a link onto a strip with tabs 1 and 2 grouped, and verifies that the new tab is created
     * at {@code expectedIndex} and joins the group at {@code expectedIndexInGroup}.
     */
    private void doTestHandleLinkDropJoinsGroup(
            int viewIndex, float fraction, int expectedIndex, int expectedIndexInGroup) {
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 3, TAB_GROUP_ID_1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Views: tab 0, group title, tab 1, tab 2, tab 3, tab 4.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        Tab newTab = mock(Tab.class);
        when(mTabCreator.createNewTab(any(), anyInt(), any(), anyInt())).thenReturn(newTab);

        mStripLayoutHelper.handleLinkDrop(
                getLinkDropX(views[viewIndex], fraction), JUnitTestGURLs.EXAMPLE_URL);

        verify(mTabCreator)
                .createNewTab(any(), eq(TabLaunchType.FROM_CHROME_UI), isNull(), eq(expectedIndex));
        verify(mModel)
                .mergeListOfTabsToExistingGroup(
                        eq(Collections.singletonList(newTab)),
                        eq(TAB_GROUP_ID_1),
                        eq(expectedIndexInGroup),
                        eq(TabGroupMergeNotificationType.DONT_NOTIFY));
    }

    @Test
    public void testHandleLinkDrop_TrailingEdgeOfGroupDoesNotJoin() {
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 3, TAB_GROUP_ID_1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Views: tab 0, group title, tab 1, tab 2, tab 3, tab 4.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        when(mTabCreator.createNewTab(any(), anyInt(), any(), anyInt()))
                .thenReturn(mock(Tab.class));

        verifyLinkDropInsertsAt(getLinkDropX(views[3], 0.9f), /* expectedIndex= */ 3);
        verify(mModel, never()).mergeListOfTabsToExistingGroup(any(), any(), any(), anyInt());
    }

    @Test
    public void testHandleLinkDrop_InsertsAtEnd() {
        initializeTest(/* tabIndex= */ 0);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();

        verifyLinkDropInsertsAt(
                getLinkDropTrailingEdge(views[views.length - 1]) + 20f,
                /* expectedIndex= */ mModel.getCount());
    }

    /** Returns the expected drop indicator position for the gap between two adjacent views. */
    private static float getLinkDropGapX(StripLayoutView prev, StripLayoutView next) {
        return (getLinkDropTrailingEdge(prev) + getLinkDropLeadingEdge(next)) / 2f;
    }

    /**
     * Verifies that the drop indicator for a link dragged to {@code xDp} is at {@code expected}.
     */
    private void assertLinkDropIndicatorAt(float expectedXDp, float xDp) {
        mStripLayoutHelper.handleLinkDragWithin(xDp);
        assertTrue(mStripLayoutHelper.isLinkDropIndicatorVisible());
        assertEquals(expectedXDp, mStripLayoutHelper.getLinkDropIndicatorXDp(), EPSILON);
    }

    @Test
    public void testHandleLinkDragWithin_IndicatorPosition() {
        doTestHandleLinkDragWithinIndicatorPosition(/* rtl= */ false);
    }

    @Test
    public void testHandleLinkDragWithin_IndicatorPosition_Rtl() {
        doTestHandleLinkDragWithinIndicatorPosition(/* rtl= */ true);
    }

    private void doTestHandleLinkDragWithinIndicatorPosition(boolean rtl) {
        initializeTest(rtl, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 5);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        StripLayoutView lastView = views[views.length - 1];
        float towardEnd = rtl ? -1f : 1f;

        // Inserting a new tab points at the gap it goes into.
        assertLinkDropIndicatorAt(
                getLinkDropGapX(views[1], views[2]), getLinkDropX(views[2], 0.1f));
        assertLinkDropIndicatorAt(
                getLinkDropGapX(views[2], views[3]), getLinkDropX(views[2], 0.9f));

        // Loading into a tab points at the middle of the tab.
        assertLinkDropIndicatorAt(getLinkDropX(views[2], 0.5f), getLinkDropX(views[2], 0.3f));

        // Inserting at the start or the end points at the edge of the first or last view.
        assertLinkDropIndicatorAt(
                getLinkDropLeadingEdge(views[0]),
                getLinkDropLeadingEdge(views[0]) - towardEnd * 5f);
        assertLinkDropIndicatorAt(
                getLinkDropTrailingEdge(lastView),
                getLinkDropTrailingEdge(lastView) + towardEnd * 20f);
    }

    @Test
    public void testHandleLinkDragWithin_IndicatorAtExpandedGroupTitle() {
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 3, TAB_GROUP_ID_1);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Views: tab 0, group title, tab 1, tab 2, tab 3, tab 4.
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // Before the group, or as the group's first tab.
        assertLinkDropIndicatorAt(
                getLinkDropGapX(views[0], views[1]), getLinkDropX(views[1], 0.25f));
        assertLinkDropIndicatorAt(
                getLinkDropGapX(views[1], views[2]), getLinkDropX(views[1], 0.75f));
    }

    @Test
    public void testHandleLinkDragWithin_IndicatorAtCollapsedGroupTitle() {
        initializeTest(/* tabIndex= */ 0);
        groupTabs(1, 3, TAB_GROUP_ID_1);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        mStripLayoutHelper.collapseTabGroupForTesting(
                (StripLayoutGroupTitle) views[1], /* isCollapsed= */ true);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        // Views: tab 0, group title, collapsed tab 1, collapsed tab 2, tab 3, tab 4.
        views = mStripLayoutHelper.getStripLayoutViewsForTesting();

        // Before or after the collapsed group.
        assertLinkDropIndicatorAt(
                getLinkDropGapX(views[0], views[1]), getLinkDropX(views[1], 0.25f));
        assertLinkDropIndicatorAt(
                getLinkDropGapX(views[1], views[4]), getLinkDropX(views[1], 0.75f));
    }

    @Test
    public void testHandleLinkDragWithin_IndicatorWithTabsScrolledUnderPinnedTabs() {
        doTestHandleLinkDragWithinIndicatorWithTabsScrolledUnderPinnedTabs(/* rtl= */ false);
    }

    @Test
    public void testHandleLinkDragWithin_IndicatorWithTabsScrolledUnderPinnedTabs_Rtl() {
        doTestHandleLinkDragWithinIndicatorWithTabsScrolledUnderPinnedTabs(/* rtl= */ true);
    }

    private void doTestHandleLinkDragWithinIndicatorWithTabsScrolledUnderPinnedTabs(boolean rtl) {
        // Use enough tabs for the strip to scroll.
        initializeTest(rtl, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 20);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutTab[] tabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        tabs[0].setIsPinned(true);
        // Resize to apply the pinned tab width.
        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);
        float towardEnd = rtl ? -1f : 1f;

        // Scroll the unpinned tabs so that tab 1 is fully hidden under the pinned tab, and only the
        // trailing 40% of tab 2 is visible past it. In RTL, the scroll offset moves tabs left.
        float pinnedTabEnd = getLinkDropTrailingEdge(tabs[0]);
        float tab2Width =
                Math.abs(getLinkDropTrailingEdge(tabs[2]) - getLinkDropLeadingEdge(tabs[2]));
        float desiredTab2Leading = pinnedTabEnd - towardEnd * 0.6f * tab2Width;
        mStripLayoutHelper.setScrollOffsetForTesting(
                towardEnd * (desiredTab2Leading - getLinkDropLeadingEdge(tabs[2])));
        assertTrue(
                "Tab 1 should be fully hidden under the pinned tab.",
                towardEnd * (pinnedTabEnd - getLinkDropTrailingEdge(tabs[1])) >= 0f);

        // A drop at the end of the pinned tab inserts before tab 2. The indicator points at the end
        // of the pinned tab, rather than at the hidden gap between tab 1 and tab 2.
        assertLinkDropIndicatorAt(pinnedTabEnd, getLinkDropX(tabs[0], 0.9f));

        // Only the visible part of tab 2, which starts at the end of the pinned tab, is used to
        // find its middle half.
        float visibleTab2Width = Math.abs(getLinkDropTrailingEdge(tabs[2]) - pinnedTabEnd);

        // A drop over the leading quarter of the visible part inserts before tab 2.
        float xDp = pinnedTabEnd + towardEnd * 0.1f * visibleTab2Width;
        assertNull(mStripLayoutHelper.getLinkDropTabToLoadInto(xDp));
        assertLinkDropIndicatorAt(pinnedTabEnd, xDp);

        // A drop over the middle half of the visible part loads into tab 2, and the indicator
        // points at the center of the visible part.
        float visibleTab2Center = pinnedTabEnd + towardEnd * 0.5f * visibleTab2Width;
        for (float fraction : new float[] {0.3f, 0.5f, 0.7f}) {
            xDp = pinnedTabEnd + towardEnd * fraction * visibleTab2Width;
            assertEquals(tabs[2], mStripLayoutHelper.getLinkDropTabToLoadInto(xDp));
            assertLinkDropIndicatorAt(visibleTab2Center, xDp);
        }
    }

    @Test
    public void testHandleLinkDragEvents_UpdatesIndicator() {
        initializeTest(/* tabIndex= */ 0);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        assertFalse(mStripLayoutHelper.isLinkDropIndicatorVisible());
        clearInvocations(mRenderHost);

        // Entering shows the indicator.
        mStripLayoutHelper.handleLinkDragEnter(getLinkDropX(views[2], 0.1f));
        assertTrue(mStripLayoutHelper.isLinkDropIndicatorVisible());
        assertEquals(
                getLinkDropGapX(views[1], views[2]),
                mStripLayoutHelper.getLinkDropIndicatorXDp(),
                EPSILON);
        verify(mRenderHost).requestRender();

        // Moving to a new target moves the indicator.
        assertLinkDropIndicatorAt(getLinkDropX(views[2], 0.5f), getLinkDropX(views[2], 0.5f));
        verify(mRenderHost, times(2)).requestRender();

        // Moving within the same target doesn't request another render.
        mStripLayoutHelper.handleLinkDragWithin(getLinkDropX(views[2], 0.6f));
        verify(mRenderHost, times(2)).requestRender();

        // Exiting hides the indicator.
        mStripLayoutHelper.handleLinkDragExit();
        assertFalse(mStripLayoutHelper.isLinkDropIndicatorVisible());
        verify(mRenderHost, times(3)).requestRender();
    }

    @Test
    public void testHandleLinkDrop_HidesIndicator() {
        initializeTest(/* tabIndex= */ 0);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        float xDp = getLinkDropX(views[2], 0.5f);
        mStripLayoutHelper.handleLinkDragEnter(xDp);
        assertTrue(mStripLayoutHelper.isLinkDropIndicatorVisible());

        mStripLayoutHelper.handleLinkDrop(xDp, JUnitTestGURLs.EXAMPLE_URL);
        assertFalse(mStripLayoutHelper.isLinkDropIndicatorVisible());
    }

    @Test
    public void testTabModelSelected_HidesLinkDropIndicator() {
        initializeTest(/* tabIndex= */ 0);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        StripLayoutView[] views = mStripLayoutHelper.getStripLayoutViewsForTesting();
        mStripLayoutHelper.handleLinkDragEnter(getLinkDropX(views[2], 0.5f));
        assertTrue(mStripLayoutHelper.isLinkDropIndicatorVisible());

        mStripLayoutHelper.tabModelSelected(false);
        assertFalse(mStripLayoutHelper.isLinkDropIndicatorVisible());
    }

    private SplitTabData addSplitTabs(Tab firstTab, Tab secondTab, SplitTabId splitId) {
        SplitTabVisualData visualData =
                new SplitTabVisualData(SplitTabLayout.SIDE_BY_SIDE, /* splitRatio= */ 0.5);
        SplitTabData splitData =
                new SplitTabData(splitId, List.of(firstTab, secondTab), visualData);
        when(firstTab.getSplitTabId()).thenReturn(splitId);
        when(secondTab.getSplitTabId()).thenReturn(splitId);
        when(mModel.getSplitTabData(splitId)).thenReturn(splitData);
        mStripLayoutHelper
                .getTabModelObserverForTesting()
                .onSplitTabAdded(splitId, splitData.tabs, splitData.visualData);
        mStripLayoutHelper.finishAnimations();
        return splitData;
    }

    @Test
    public void testSplitView_OnSplitTabAddedAndRemoved() {
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 4);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        Tab tab1 = mModel.getTabAt(1);
        Tab tab2 = mModel.getTabAt(2);
        SplitTabId splitId = SplitTabId.fromRawToken(new Token(77L, 88L));
        SplitTabData splitData = addSplitTabs(tab1, tab2, splitId);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertEquals(splitId, stripTabs[1].getSplitTabId());
        assertEquals(splitId, stripTabs[2].getSplitTabId());
        assertEquals(SplitViewPosition.START, stripTabs[1].getSplitViewPosition());
        assertEquals(SplitViewPosition.END, stripTabs[2].getSplitViewPosition());
        assertFalse(
                "Inner start divider between Split View panes must be hidden.",
                stripTabs[2].isStartDividerVisible());

        // Unsplit triggered while a pane is closing skips immediate resize animation so the close
        // animation shrinks the closing pane from half-width instead of snapping to full width.
        float splitHalfWidth = stripTabs[1].getWidth();
        stripTabs[1].setClosingState(ClosingState.WILL_CLOSE);
        when(tab1.getSplitTabId()).thenReturn(null);
        when(tab2.getSplitTabId()).thenReturn(null);
        when(mModel.getSplitTabData(splitId)).thenReturn(null);
        mStripLayoutHelper
                .getTabModelObserverForTesting()
                .onSplitTabRemoved(splitId, splitData.tabs);
        assertNull(stripTabs[1].getSplitTabId());
        assertNull(stripTabs[2].getSplitTabId());
        assertEquals(splitHalfWidth, stripTabs[1].getWidth(), EPSILON);
        assertEquals(splitHalfWidth, stripTabs[2].getWidth(), EPSILON);
        stripTabs[1].setClosingState(ClosingState.NONE);

        // Normal unsplit restores full tab widths and inner divider.
        splitData = addSplitTabs(tab1, tab2, splitId);
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        when(tab1.getSplitTabId()).thenReturn(null);
        when(tab2.getSplitTabId()).thenReturn(null);
        when(mModel.getSplitTabData(splitId)).thenReturn(null);
        mStripLayoutHelper
                .getTabModelObserverForTesting()
                .onSplitTabRemoved(splitId, splitData.tabs);
        mStripLayoutHelper.finishAnimations();
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertNull(stripTabs[1].getSplitTabId());
        assertNull(stripTabs[2].getSplitTabId());
        assertEquals(SplitViewPosition.NONE, stripTabs[1].getSplitViewPosition());
        assertEquals(SplitViewPosition.NONE, stripTabs[2].getSplitViewPosition());
        assertTrue(
                "Start divider should be restored after unsplit.",
                stripTabs[2].isStartDividerVisible());
    }

    @Test
    public void testSplitView_PartnerActivationAndHover() {
        initializeTest(/* tabIndex= */ 1, /* numTabs= */ 4);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        Tab tab1 = mModel.getTabAt(1);
        Tab tab2 = mModel.getTabAt(2);
        SplitTabId splitId = SplitTabId.fromRawToken(new Token(78L, 89L));
        SplitTabData splitData = addSplitTabs(tab1, tab2, splitId);
        resizeStripAndUpdateLayout(STRIP_WIDTH);

        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertTrue(stripTabs[1].getIsActivated());
        assertTrue(stripTabs[2].getIsActivated());

        // Switching focus to the partner pane keeps both halves activated.
        mModel.setIndex(2);
        mStripLayoutHelper.tabSelected(TIMESTAMP, tab2.getId(), tab1.getId());
        assertTrue(stripTabs[1].getIsActivated());
        assertTrue(stripTabs[2].getIsActivated());

        // Selecting an outside tab deactivates both halves, and hovering either highlights both
        // while keeping the hovered partner visible across layout passes.
        mModel.setIndex(0);
        mStripLayoutHelper.tabSelected(TIMESTAMP, mModel.getTabAt(0).getId(), tab2.getId());
        resizeStripAndUpdateLayout(STRIP_WIDTH);
        stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertFalse(stripTabs[1].getIsActivated());
        assertFalse(stripTabs[2].getIsActivated());

        mStripLayoutHelper.updateLastHoveredView(stripTabs[1]);
        assertTrue(stripTabs[1].getIsHovered());
        assertTrue(stripTabs[2].getIsHovered());
        mStripLayoutHelper.updateLayout(TIMESTAMP);
        assertTrue(StripLayoutTabDelegate.isTabVisible(stripTabs[2]));

        // Moving hover across the inner seam keeps both halves hovered without dropping to NORMAL.
        stripTabs[1].setCloseHovered(/* closeHovered= */ true);
        mStripLayoutHelper.updateLastHoveredView(stripTabs[2]);
        assertFalse(stripTabs[1].isCloseHovered());
        assertTrue(stripTabs[1].getIsHovered());
        assertTrue(stripTabs[2].getIsHovered());
        assertEquals(StripLayoutTabDelegate.VisualState.HOVERED, stripTabs[1].getVisualState());
        assertEquals(StripLayoutTabDelegate.VisualState.HOVERED, stripTabs[2].getVisualState());

        mStripLayoutHelper.onHoverExit(/* inTabStrip= */ false);
        assertFalse(stripTabs[1].getIsHovered());
        assertFalse(stripTabs[2].getIsHovered());

        // Unsplitting while active deactivates the non-active former partner.
        mModel.setIndex(1);
        mStripLayoutHelper.tabSelected(TIMESTAMP, tab1.getId(), mModel.getTabAt(0).getId());
        assertTrue(stripTabs[1].getIsActivated());
        assertTrue(stripTabs[2].getIsActivated());

        when(tab1.getSplitTabId()).thenReturn(null);
        when(tab2.getSplitTabId()).thenReturn(null);
        when(mModel.getSplitTabData(splitId)).thenReturn(null);
        mStripLayoutHelper
                .getTabModelObserverForTesting()
                .onSplitTabRemoved(splitId, splitData.tabs);
        assertTrue(stripTabs[1].getIsActivated());
        assertFalse(stripTabs[2].getIsActivated());
    }

    @Test
    public void testSplitView_WidthUnderNormalAndCompressedStrip() {
        initializeTest(/* tabIndex= */ 1, /* numTabs= */ 4);

        Tab tab1 = mModel.getTabAt(1);
        Tab tab2 = mModel.getTabAt(2);
        addSplitTabs(tab1, tab2, SplitTabId.fromRawToken(new Token(91L, 92L)));
        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);

        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();

        // Unpinned Split View width matches 1 normal tab at full width (split 50/50).
        float normalTabWidth = stripTabs[0].getWidth();
        float expectedHalfWidth = StripLayoutUtils.getSplitHalfTabWidth(normalTabWidth);
        assertEquals(expectedHalfWidth, stripTabs[1].getWidth(), EPSILON);
        assertEquals(expectedHalfWidth, stripTabs[2].getWidth(), EPSILON);
        float combinedSplitSpan =
                (stripTabs[2].getDrawX() + stripTabs[2].getWidth()) - stripTabs[1].getDrawX();
        assertEquals(normalTabWidth, combinedSplitSpan, EPSILON);

        // Under intermediate compression (split clamps at 2x min width while standalone tabs share
        // remaining width), standalone tabs stay between minTabWidth and minSplitWidth without
        // overflowing the strip.
        float minTabWidth = StripLayoutUtils.getMinTabWidthDp();
        float minSplitWidth = 2f * minTabWidth - TAB_OVERLAP_WIDTH_DP;
        resizeStripAndUpdateLayout(500.f);
        stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertEquals(minTabWidth, stripTabs[1].getWidth(), EPSILON);
        assertEquals(minTabWidth, stripTabs[2].getWidth(), EPSILON);
        assertTrue(stripTabs[0].getWidth() > minTabWidth);
        assertTrue(stripTabs[0].getWidth() < minSplitWidth);
        assertEquals(0f, mStripLayoutHelper.getScrollOffsetLimitForTesting(), EPSILON);

        // Under heavy width compression, both split halves and standalone tabs clamp to min width.
        resizeStripAndUpdateLayout(250.f);
        stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertEquals(minTabWidth, stripTabs[1].getWidth(), EPSILON);
        assertEquals(minTabWidth, stripTabs[2].getWidth(), EPSILON);
        assertEquals(minTabWidth, stripTabs[0].getWidth(), EPSILON);
    }

    @Test
    public void testSplitView_GroupBottomIndicatorAndOutline() {
        initializeTest(/* tabIndex= */ 1, /* numTabs= */ 4);

        Tab tab1 = mModel.getTabAt(1);
        Tab tab2 = mModel.getTabAt(2);
        addSplitTabs(tab1, tab2, SplitTabId.fromRawToken(new Token(93L, 94L)));

        // Place the Split View [tab1, tab2] and normal tab3 inside TAB_GROUP_ID_1.
        groupTabs(/* startIndex= */ 1, /* endIndex= */ 4, TAB_GROUP_ID_1);
        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);

        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertEquals(stripTabs[2], StripLayoutUtils.findSplitPartner(stripTabs, stripTabs[1]));
        // Both halves of an active grouped Split View show the unified outline (clipped at the
        // inner seam in TabHandleLayer), while inactive grouped tabs do not.
        assertTrue(mStripLayoutHelper.shouldShowTabOutline(stripTabs[1]));
        assertTrue(mStripLayoutHelper.shouldShowTabOutline(stripTabs[2]));
        assertFalse(mStripLayoutHelper.shouldShowTabOutline(stripTabs[3]));

        // Group bottom indicator spans 2 tab slots: 1 Split View + 1 standalone grouped tab.
        StripLayoutGroupTitle groupTitle =
                (StripLayoutGroupTitle) mStripLayoutHelper.getStripLayoutViewsForTesting()[1];
        float effectiveNormalWidth = stripTabs[0].getWidth() - TAB_OVERLAP_WIDTH_DP;
        float expectedIndicatorWidth =
                groupTitle.getWidth()
                        + 2f * effectiveNormalWidth
                        - StripLayoutUtils.TAB_GROUP_BOTTOM_INDICATOR_WIDTH_OFFSET;
        assertEquals(expectedIndicatorWidth, groupTitle.getBottomIndicatorWidth(), EPSILON);
    }

    @Test
    public void testSplitView_BringActiveSplitViewFullyIntoViewLtr() {
        verifyBringActiveSplitViewFullyIntoView(/* isRtl= */ false);
    }

    @Test
    public void testSplitView_BringActiveSplitViewFullyIntoViewRtl() {
        verifyBringActiveSplitViewFullyIntoView(/* isRtl= */ true);
    }

    private void verifyBringActiveSplitViewFullyIntoView(boolean isRtl) {
        initializeTest(isRtl, /* incognito= */ false, /* tabIndex= */ 0, /* numTabs= */ 10);
        Tab tab6 = mModel.getTabAt(6);
        Tab tab7 = mModel.getTabAt(7);
        addSplitTabs(tab6, tab7, SplitTabId.fromRawToken(new Token(95L, 96L)));
        resizeStripAndUpdateLayout(400.f);

        // Select the leading pane of the offscreen Split View and advance the scroll animation
        // to verify both halves scroll fully into the visible strip range.
        mModel.setIndex(6);
        mStripLayoutHelper.tabSelected(TIMESTAMP, tab6.getId(), mModel.getTabAt(0).getId());
        mStripLayoutHelper.updateLayout(TIMESTAMP + 1000);

        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        assertTrue(
                "Leading split pane should be visible after selection (rtl=" + isRtl + ").",
                stripTabs[6].isVisible());
        assertTrue(
                "Trailing split pane should be visible after selection (rtl=" + isRtl + ").",
                stripTabs[7].isVisible());
        float leftBound = mStripLayoutHelper.getFullyVisibleLeftUnpinnedBound();
        float rightBound = mStripLayoutHelper.getFullyVisibleRightUnpinnedBound();
        float combinedMinLeft = Math.min(stripTabs[6].getDrawX(), stripTabs[7].getDrawX());
        float combinedMaxRight =
                Math.max(
                        stripTabs[6].getDrawX() + stripTabs[6].getWidth(),
                        stripTabs[7].getDrawX() + stripTabs[7].getWidth());
        assertTrue(
                "Expected combinedMinLeft ("
                        + combinedMinLeft
                        + ") >= leftBound ("
                        + leftBound
                        + ") for rtl="
                        + isRtl,
                combinedMinLeft >= leftBound - EPSILON);
        assertTrue(
                "Expected combinedMaxRight ("
                        + combinedMaxRight
                        + ") <= rightBound ("
                        + rightBound
                        + ") for rtl="
                        + isRtl,
                combinedMaxRight <= rightBound + EPSILON);
    }

    @Test
    public void testSplitView_BlocksReorderWhileSplitViewPresent() {
        initializeTest(/* tabIndex= */ 0, /* numTabs= */ 4);
        Tab tab1 = mModel.getTabAt(1);
        Tab tab2 = mModel.getTabAt(2);
        SplitTabId splitId = SplitTabId.fromRawToken(new Token(99L, 100L));
        addSplitTabs(tab1, tab2, splitId);
        resizeStripAndUpdateLayout(STRIP_WIDTH_LANDSCAPE);

        // Drag-and-drop and within-strip reorder are blocked for both split and regular tabs.
        StripLayoutTab[] stripTabs = mStripLayoutHelper.getStripLayoutTabsForTesting();
        mStripLayoutHelper.startDragAndDropTabForTesting(stripTabs[1], DRAG_START_POINT);
        mStripLayoutHelper.startDragAndDropTabForTesting(stripTabs[0], DRAG_START_POINT);
        mStripLayoutHelper.startReorderModeAtIndexForTesting(/* index= */ 0);
        verify(mTabStripDragHandler, never())
                .startTabDragAction(any(), any(), any(), anyFloat(), anyFloat());
        assertFalse(mStripLayoutHelper.getInReorderModeForTesting());

        // Directional reorder and external drop handling are also blocked while a Split View
        // exists in the model.
        StripLayoutGroupTitle[] groupTitles = new StripLayoutGroupTitle[0];
        mStripLayoutHelper
                .getReorderDelegateForTesting()
                .reorderViewInDirection(
                        mock(StripLayoutTabDelegate.class),
                        mStripLayoutHelper.getStripLayoutViewsForTesting(),
                        groupTitles,
                        stripTabs,
                        stripTabs[0],
                        /* toLeft= */ false);
        verify(mModel, never()).moveTab(anyInt(), anyInt());
        assertFalse(
                mStripLayoutHelper
                        .getReorderDelegateForTesting()
                        .handleDropForExternalView(
                                groupTitles, List.of(tab1.getId()), /* dropIndex= */ 0));

        // Once no Split View remains, reordering works normally again.
        when(tab1.getSplitTabId()).thenReturn(null);
        when(tab2.getSplitTabId()).thenReturn(null);
        when(mModel.getSplitTabData(splitId)).thenReturn(null);
        mStripLayoutHelper.startReorderModeAtIndexForTesting(/* index= */ 0);
        assertTrue(mStripLayoutHelper.getInReorderModeForTesting());
    }

    private class TestTabRemover implements TabRemover {
        @Nullable TabClosureParams mLastParamsForPrepareCloseTabs;
        @Nullable TabClosureParams mLastParamsForForceCloseTabs;

        // May be delayed to verify the dialog callbacks.
        boolean mForceCloseOnPrepared = true;

        @Override
        public void closeTabs(
                TabClosureParams tabClosureParams,
                boolean allowDialog,
                @Nullable TabModelActionListener listener) {
            Callback<TabClosureParams> onPreparedCallback =
                    mForceCloseOnPrepared ? this::forceCloseTabs : CallbackUtils.emptyCallback();
            prepareCloseTabs(tabClosureParams, allowDialog, listener, onPreparedCallback);
        }

        @Override
        public void prepareCloseTabs(
                TabClosureParams tabClosureParams,
                boolean allowDialog,
                @Nullable TabModelActionListener listener,
                Callback<TabClosureParams> onPreparedCallback) {
            onPreparedCallback.onResult(tabClosureParams);
            mLastParamsForPrepareCloseTabs = tabClosureParams;
        }

        @Override
        public void forceCloseTabs(TabClosureParams tabClosureParams) {
            mModel.closeTabs(tabClosureParams);
            mLastParamsForForceCloseTabs = tabClosureParams;
        }

        @Override
        public void removeTab(
                Tab tab, boolean allowDialog, @Nullable TabModelActionListener listener) {
            throw new AssertionError("Not reached.");
        }
    }
}
