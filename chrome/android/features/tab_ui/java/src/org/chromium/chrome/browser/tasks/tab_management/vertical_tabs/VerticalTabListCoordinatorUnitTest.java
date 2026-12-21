// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management.vertical_tabs;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.ClipDescription;
import android.graphics.Canvas;
import android.graphics.Point;
import android.graphics.Rect;
import android.os.SystemClock;
import android.view.DragEvent;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;
import android.widget.FrameLayout;
import android.widget.ImageButton;
import android.widget.ListView;
import android.widget.TextView;

import androidx.annotation.ColorInt;
import androidx.annotation.Px;
import androidx.recyclerview.widget.GridLayoutManager;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.invocation.InvocationOnMock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.DragEventBuilder;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.DeviceInfo;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.Token;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactoryJni;
import org.chromium.chrome.browser.compositor.overlays.strip.TabContextMenuCoordinator;
import org.chromium.chrome.browser.compositor.overlays.strip.TabContextMenuCoordinator.AnchorInfo;
import org.chromium.chrome.browser.compositor.overlays.strip.TabGroupContextMenuCoordinator;
import org.chromium.chrome.browser.compositor.overlays.strip.TabStripContextMenuCoordinator;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.dragdrop.ChromeDropDataAndroid;
import org.chromium.chrome.browser.dragdrop.ChromeTabDropDataAndroid;
import org.chromium.chrome.browser.dragdrop.ChromeTabGroupDropDataAndroid;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridge;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridgeJni;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoBarThrottle;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.tabmodel.TabUngrouper;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tasks.tab_management.TabActionButtonData;
import org.chromium.chrome.browser.tasks.tab_management.TabActionButtonData.TabActionButtonType;
import org.chromium.chrome.browser.tasks.tab_management.TabActionListener;
import org.chromium.chrome.browser.tasks.tab_management.TabDragHandlerBase;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupHoverCardView;
import org.chromium.chrome.browser.tasks.tab_management.TabHoverCardView;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties;
import org.chromium.chrome.browser.tasks.tab_management.TabListRecyclerView;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.TabActionState;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.UiType;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherBackPressHandlerManager;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherDragHandler;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherDragHandler.DragHandlerDelegate;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabItemHoverController.TabHoverListener;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabListProperties.RailCollapseState;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils.WindowWidthBoundary;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.desktop_windowing.AppHeaderState;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.ServiceStatus;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.data_sharing.DataSharingService;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupColorPickerUtils;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.dragdrop.DragDropGlobalState;
import org.chromium.ui.dragdrop.DragDropMetricUtils;
import org.chromium.ui.dragdrop.DragDropMetricUtils.DragDropType;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.widget.RectProvider;
import org.chromium.url.GURL;

import java.lang.ref.WeakReference;
import java.util.AbstractMap;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.function.Supplier;

/** Unit tests for {@link VerticalTabListCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@Features.DisableFeatures({
    ChromeFeatureList.GLIC,
    ChromeFeatureList.DATA_SHARING,
    ChromeFeatureList.DATA_SHARING_JOIN_ONLY,
    ChromeFeatureList.TASK_MANAGER_CLANK,
    TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS,
    ChromeFeatureList.ANIMATED_IMAGE_DRAG_SHADOW,
    ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU
})
@SuppressWarnings("DoNotMock") // TODO(567604165): Remove mocking of Views / Activities
public class VerticalTabListCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private TabModel mIncognitoTabModel;
    @Mock private TabCreator mTabCreator;
    @Mock private Profile mProfile;
    @Mock private FaviconHelper.Natives mFaviconHelperJniMock;
    @Mock private SendTabToSelfAndroidBridge.Natives mSendTabToSelfAndroidBridgeNatives;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private DataSharingService mDataSharingService;
    @Mock private CollaborationService mCollaborationService;
    @Mock private ShoppingService mShoppingService;
    @Mock private ShoppingServiceFactory.Natives mShoppingServiceFactoryJniMock;
    @Captor private ArgumentCaptor<TabModelSelectorObserver> mSelectorObserverCaptor;
    @Captor private ArgumentCaptor<View> mShadowViewCaptor;
    @Captor private ArgumentCaptor<DragHandlerDelegate> mDragHandlerDelegateCaptor;
    @Mock private VerticalTabsActionDelegate mVerticalTabsActionDelegate;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ActivityResultTracker mActivityResultTracker;
    @Mock private MultiInstanceManager mMultiInstanceManager;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private TabStripContextMenuCoordinator mTabStripContextMenuCoordinator;
    @Mock private DesktopWindowStateManager mDesktopWindowStateManager;
    @Mock private TabContextMenuCoordinator mTabContextMenuCoordinator;
    @Mock private ShareDelegate mShareDelegate;
    @Mock private MultiInstanceOrchestrator mMultiInstanceOrchestrator;
    @Mock private DataSharingTabManager mDataSharingTabManager;
    @Mock private TabGroupContextMenuCoordinator mTabGroupContextMenuCoordinator;
    @Mock private TabSwitcherDragHandler mTabSwitcherDragHandler;
    @Mock private UndoBarThrottle mUndoBarThrottle;
    @Mock private KeyboardVisibilityDelegate mKeyboardDelegate;

    @Mock
    private VerticalTabRailCollapseController.RailStateChangeDelegate mMockRailStateChangeDelegate;

    @Mock private ViewStub mTabHoverCardViewStub;
    @Mock private ViewStub mTabGroupHoverCardViewStub;
    @Mock private ViewGroup mHoverCardParent;
    @Mock private Supplier<TabContentManager> mTabContentManagerSupplier;
    @Mock private TabContentManager mTabContentManager;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private BackPressManager mBackPressManager;
    @Mock private TabHoverCardView mTabHoverCardView;
    @Mock private TabGroupHoverCardView mTabGroupHoverCardView;
    @Mock private ServiceStatus mServiceStatus;
    @Mock private TabModel mEmptyTabModel;
    @Mock private TabModel mNewTabModel;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private TabUngrouper mTabUngrouper;
    @Mock private View mMockChildView;
    @Mock private Tab mMockTab1;
    @Mock private Tab mMockTab2;
    @Mock private Tab mMockTab3;
    @Mock private Tab mIncognitoTab;

    private static final int TAB_ID_1 = 1;
    private static final int TAB_ID_2 = 2;
    private static final int TAB_ID_3 = 3;
    private static final int PINNED_TAB_ID = 3;
    private static final int NON_EXISTENT_TAB_ID = 999;
    private static final GURL MOCK_URL = new GURL("https://google.com");
    private static final int TEST_CONTAINER_WIDTH_PX = 800;
    private static final int TEST_CONTAINER_HEIGHT_PX = 1000;
    private static final TabGroupId TAB_GROUP_ID = TabGroupId.generateNew();

    private Activity mActivity;
    private final SettableMonotonicObservableSupplier<ShareDelegate> mShareDelegateSupplier =
            ObservableSuppliers.createMonotonic(mShareDelegate);
    private final SettableMonotonicObservableSupplier<TabModel> mCurrentTabModelSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableNonNullObservableSupplier<Boolean> mIsVerticalTabsActiveSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Integer> mVerticalTabsWidthSupplier =
            ObservableSuppliers.createNonNull(0);
    private final List<TabGroupObserver> mTabGroupObservers = new ArrayList<>();
    private final List<TabModelObserver> mTabModelObservers = new ArrayList<>();

    /** Counts how many times the coordinator asked for a {@link TabSwitcherDragHandler}. */
    private final AtomicInteger mDragHandlerCreationCount = new AtomicInteger();

    private final TabSwitcherBackPressHandlerManager mDragHandlerManager =
            new TabSwitcherBackPressHandlerManager();

    private VerticalTabListCoordinator mCoordinator;
    private VerticalTabRailCollapseController mCollapseController;
    private int mMinPinnedTabGap;
    private int mMinPinnedTabWidth;

    @Before
    public void setUp() {
        PrefService prefService = PrefService.createForTesting();
        // The registered default.
        prefService.setBoolean(Pref.VERTICAL_TABS_EXPAND_ON_HOVER_ENABLED, true);
        UserPrefs.setPrefServiceForTesting(mProfile, prefService);
        DeviceInput.setSupportsPrecisionPointerForTesting(true);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJniMock);
        when(mFaviconHelperJniMock.init()).thenReturn(1L);
        SendTabToSelfAndroidBridgeJni.setInstanceForTesting(mSendTabToSelfAndroidBridgeNatives);
        when(mSendTabToSelfAndroidBridgeNatives.getEntryPointDisplayReason(any(), any()))
                .thenReturn(null);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);
        DataSharingServiceFactory.setForTesting(mDataSharingService);
        CollaborationServiceFactory.setForTesting(mCollaborationService);
        when(mCollaborationService.getServiceStatus()).thenReturn(mServiceStatus);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(false);
        ShoppingServiceFactoryJni.setInstanceForTesting(mShoppingServiceFactoryJniMock);
        when(mShoppingServiceFactoryJniMock.getForProfile(any())).thenReturn(mShoppingService);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);

        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mMinPinnedTabGap =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tab_pinned_item_gap);
        mMinPinnedTabWidth =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.vertical_tab_pinned_item_min_width);
        IncognitoUtils.setEnabledForTesting(true);

        mCurrentTabModelSupplier.set(mTabModel);
        when(mTabModelSelector.getCurrentTabModelSupplier()).thenReturn(mCurrentTabModelSupplier);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mTabModel);
        when(mTabModelSelector.getModels()).thenReturn(List.of(mTabModel, mIncognitoTabModel));
        when(mTabModelSelector.getModel(/* incognito= */ false)).thenReturn(mTabModel);
        when(mTabModelSelector.getModel(/* incognito= */ true)).thenReturn(mIncognitoTabModel);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mTabModel.isTabStateInitialized()).thenReturn(true);
        when(mTabModel.getTabCreator()).thenReturn(mTabCreator);
        when(mTabModel.iterator()).thenReturn(Collections.emptyIterator());
        SettableNonNullObservableSupplier<List<Tab>> emptyForegroundTabs =
                ObservableSuppliers.createNonNull(List.of());
        when(mTabModel.getForegroundTabsSupplier()).thenReturn(emptyForegroundTabs);
        when(mEmptyTabModel.getForegroundTabsSupplier()).thenReturn(emptyForegroundTabs);
        when(mNewTabModel.getForegroundTabsSupplier()).thenReturn(emptyForegroundTabs);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        when(mWindowAndroid.isTopResumedActivity()).thenReturn(true);
        when(mTabContentManagerSupplier.get()).thenReturn(mTabContentManager);
        GlicEnabling.setEnabledForTesting(false);
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardDelegate);

        when(mTabHoverCardViewStub.getParent()).thenReturn(mHoverCardParent);
        when(mTabHoverCardView.getContext()).thenReturn(mActivity);
        doAnswer(
                        invocation -> {
                            ViewStub.OnInflateListener listener = invocation.getArgument(0);
                            if (listener != null) {
                                listener.onInflate(mTabHoverCardViewStub, mTabHoverCardView);
                            }
                            return null;
                        })
                .when(mTabHoverCardViewStub)
                .setOnInflateListener(any());

        when(mTabGroupHoverCardViewStub.getParent()).thenReturn(mHoverCardParent);
        when(mTabGroupHoverCardView.getContext()).thenReturn(mActivity);
        doAnswer(
                        invocation -> {
                            ViewStub.OnInflateListener listener = invocation.getArgument(0);
                            if (listener != null) {
                                listener.onInflate(
                                        mTabGroupHoverCardViewStub, mTabGroupHoverCardView);
                            }
                            return null;
                        })
                .when(mTabGroupHoverCardViewStub)
                .setOnInflateListener(any());

        doAnswer(
                        invocation -> {
                            mTabGroupObservers.add(invocation.getArgument(0));
                            return null;
                        })
                .when(mTabModel)
                .addTabGroupObserver(any(TabGroupObserver.class));

        doAnswer(
                        invocation -> {
                            TabModelObserver observer = invocation.getArgument(0);
                            if (!mTabModelObservers.contains(observer)) {
                                mTabModelObservers.add(observer);
                            }
                            return null;
                        })
                .when(mTabModel)
                .addObserver(any(TabModelObserver.class));

        doAnswer(
                        invocation -> {
                            TabModelObserver observer = invocation.getArgument(0);
                            if (!mTabModelObservers.contains(observer)) {
                                mTabModelObservers.add(observer);
                            }
                            return null;
                        })
                .when(mIncognitoTabModel)
                .addObserver(any(TabModelObserver.class));
    }

    @After
    public void tearDown() {
        MultiInstanceOrchestratorFactory.setInstanceForTesting(null);
    }

    // =============================================================================================
    // Initialization & Lifecycle Tests
    // =============================================================================================

    @Test
    public void testConstructor() {
        doNothing().when(mTabModelSelector).addObserver(mSelectorObserverCaptor.capture());
        createCoordinator();
        assertNotNull(mCoordinator.getView());

        ViewGroup view = (ViewGroup) mCoordinator.getView();
        TabListRecyclerView recyclerView = view.findViewById(R.id.tab_list_recycler_view);
        assertNotNull(recyclerView);
        assertNotNull(recyclerView.getAdapter());
        assertNotNull(recyclerView.getLayoutManager());

        LinearLayoutManager layoutManager = (LinearLayoutManager) recyclerView.getLayoutManager();
        assertEquals(LinearLayoutManager.VERTICAL, layoutManager.getOrientation());

        // Verify the pinned tabs RecyclerView is initialized but hidden when empty.
        TabListRecyclerView pinnedRecyclerView = view.findViewById(R.id.pinned_tabs_recycler_view);
        assertNotNull(pinnedRecyclerView);
        assertNotNull(pinnedRecyclerView.getAdapter());
        assertNotNull(pinnedRecyclerView.getLayoutManager());
        assertEquals(View.GONE, pinnedRecyclerView.getVisibility());

        GridLayoutManager pinnedLayoutManager =
                (GridLayoutManager) pinnedRecyclerView.getLayoutManager();
        assertEquals(
                VerticalPinnedTabListRecyclerView.DEFAULT_GRID_SPAN_COUNT,
                pinnedLayoutManager.getSpanCount());

        assertNotNull(mSelectorObserverCaptor.getValue());
        verify(mTabModelSelector).addObserver(mSelectorObserverCaptor.getValue());
        verify(mBackPressManager)
                .addHandler(
                        eq(mDragHandlerManager),
                        eq(BackPressHandler.Type.CANCEL_TAB_SWITCHER_DRAG));
    }

    @Test
    public void testDoesNotRegisterBackPressHandlerTwice() {
        when(mBackPressManager.has(BackPressHandler.Type.CANCEL_TAB_SWITCHER_DRAG))
                .thenReturn(true);

        createCoordinator();

        verify(mBackPressManager, never())
                .addHandler(any(), eq(BackPressHandler.Type.CANCEL_TAB_SWITCHER_DRAG));
    }

    @Test
    public void testPinnedTabsVisibility() {
        // Set up the tab model with a pinned tab.
        Tab pinnedTab = prepareMockTab(mMockTab1, PINNED_TAB_ID);
        when(pinnedTab.getIsPinned()).thenReturn(true);
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(pinnedTab));
        when(mTabModel.iterator()).thenReturn(List.of(pinnedTab).iterator());
        when(mTabModel.getTabById(PINNED_TAB_ID)).thenReturn(pinnedTab);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getTabAt(0)).thenReturn(pinnedTab);

        createCoordinator();

        // Verify the pinned tabs RecyclerView becomes visible when it contains elements.
        ViewGroup view = (ViewGroup) mCoordinator.getView();
        TabListRecyclerView pinnedRecyclerView = view.findViewById(R.id.pinned_tabs_recycler_view);
        assertNotNull(pinnedRecyclerView);
        assertEquals(View.VISIBLE, pinnedRecyclerView.getVisibility());

        // Swap to an empty tab model.
        when(mEmptyTabModel.getProfile()).thenReturn(mProfile);
        when(mEmptyTabModel.isTabStateInitialized()).thenReturn(true);
        when(mEmptyTabModel.getRepresentativeTabList()).thenReturn(Collections.emptyList());
        when(mEmptyTabModel.iterator()).thenReturn(Collections.emptyIterator());

        mCurrentTabModelSupplier.set(mEmptyTabModel);

        // Verify the pinned tabs RecyclerView becomes hidden when empty.
        assertEquals(View.GONE, pinnedRecyclerView.getVisibility());
    }

    @Test
    public void testConstructor_AddsSpineDecoration() {
        createCoordinator();
        ViewGroup view = (ViewGroup) mCoordinator.getView();
        TabListRecyclerView recyclerView = view.findViewById(R.id.tab_list_recycler_view);
        assertNotNull(recyclerView);

        boolean hasSpineDecoration = false;
        for (int i = 0; i < recyclerView.getItemDecorationCount(); i++) {
            if (recyclerView.getItemDecorationAt(i) instanceof VerticalTabGroupSpineDecoration) {
                hasSpineDecoration = true;
                break;
            }
        }
        assertTrue(
                "VerticalTabGroupSpineDecoration should be added to RecyclerView.",
                hasSpineDecoration);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testConstructor_SpineIgnoresCurrentModel() {
        Tab tab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(tab));
        when(mTabModel.iterator()).thenReturn(List.of(tab).iterator());
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getTabAt(0)).thenReturn(tab);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab);
        createCoordinator();

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        assertEquals(1, recyclerView.getAdapter().getItemCount());
        VerticalTabGroupSpineDecoration spineDecoration = null;
        for (int i = 0; i < recyclerView.getItemDecorationCount(); i++) {
            if (recyclerView.getItemDecorationAt(i)
                    instanceof VerticalTabGroupSpineDecoration decoration) {
                spineDecoration = decoration;
                break;
            }
        }
        assertNotNull(spineDecoration);

        clearInvocations(mTabModelSelector);
        spineDecoration.onDraw(mock(Canvas.class), recyclerView, new RecyclerView.State());
        verify(mTabModelSelector, never()).getCurrentModel();
    }

    @Test
    public void testDestroy() {
        doNothing().when(mTabModelSelector).addObserver(mSelectorObserverCaptor.capture());
        createCoordinator();
        injectCachedMenuCoordinators();

        TabModelSelectorObserver observer = mSelectorObserverCaptor.getValue();
        assertNotNull(observer);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        TabListRecyclerView pinnedRecyclerView =
                mCoordinator.getView().findViewById(R.id.pinned_tabs_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recyclerView.getAdapter();
        SimpleRecyclerViewAdapter pinnedAdapter =
                (SimpleRecyclerViewAdapter) pinnedRecyclerView.getAdapter();

        when(mBackPressManager.has(BackPressHandler.Type.CANCEL_TAB_SWITCHER_DRAG))
                .thenReturn(true);

        mCoordinator.destroy();

        verify(mBackPressManager, never())
                .removeHandler(BackPressHandler.Type.CANCEL_TAB_SWITCHER_DRAG);
        verify(mTabModelSelector).removeObserver(observer);
        verifyCachedMenuCoordinatorsCleared();
        verify(mTabSwitcherDragHandler, times(1)).destroy();
        assertTrue(
                "The drag surfaces must be cleared on destruction.",
                mCoordinator.getDragSurfacesForTesting().isEmpty());
        assertNull(
                "The tab list recycler view adapter must be set to null on destruction.",
                recyclerView.getAdapter());
        assertNull(
                "The pinned tab list recycler view adapter must be set to null on destruction.",
                pinnedRecyclerView.getAdapter());
        assertEquals(0, adapter.getModelList().size());
        assertEquals(0, pinnedAdapter.getModelList().size());
    }

    @Test
    public void testDestroy_RemovesSupplierObserver() {
        createCoordinator();
        TabListRecyclerView recycler =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recycler.getAdapter();

        mCoordinator.destroy();

        when(mNewTabModel.getProfile()).thenReturn(mProfile);
        when(mNewTabModel.isTabStateInitialized()).thenReturn(true);
        Tab newTab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mNewTabModel.getRepresentativeTabList()).thenReturn(List.of(newTab));

        mCurrentTabModelSupplier.set(mNewTabModel);
        assertEquals(0, adapter.getModelList().size());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testDestroy_WithDataProvider_RemovesSupplierObserver() {
        createCoordinator();
        TabListRecyclerView recycler =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recycler.getAdapter();

        mCoordinator.destroy();

        assertFalse(mCurrentTabModelSupplier.hasObservers());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testDestroy_WithDataProvider_DismissesMenusBeforeProvider() {
        createCoordinator();
        injectCachedMenuCoordinators();

        mCoordinator.destroy();

        InOrder teardownOrder = inOrder(mTabGroupContextMenuCoordinator, mTabModel);
        teardownOrder.verify(mTabGroupContextMenuCoordinator).dismiss();
        teardownOrder.verify(mTabGroupContextMenuCoordinator).destroy();
        teardownOrder.verify(mTabModel).removeTabGroupObserver(any());
    }

    @Test
    public void testDragSurfaces_TwoListsConfigured_ReturnsSurfacesInSetupOrder() {
        createCoordinator();
        List<VerticalTabListCoordinator.DragSurface> surfaces =
                mCoordinator.getDragSurfacesForTesting();
        assertEquals(2, surfaces.size());
        assertSame(getMainDragSurface(), surfaces.get(0));
        assertSame(getPinnedDragSurface(), surfaces.get(1));
        assertSame(
                mCoordinator.getMainTouchHelperCallbackForTesting(),
                surfaces.get(0).touchHelperCallback);
        assertSame(
                mCoordinator.getPinnedTouchHelperCallbackForTesting(),
                surfaces.get(1).touchHelperCallback);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testDragSurfaces_MainAndPinnedShareDataProvider() {
        createCoordinator();
        VerticalTabListItemTouchHelperCallback mainCallback =
                mCoordinator.getMainTouchHelperCallbackForTesting();
        VerticalTabListItemTouchHelperCallback pinnedCallback =
                mCoordinator.getPinnedTouchHelperCallbackForTesting();
        assertNotNull(mainCallback);
        assertNotNull(pinnedCallback);
        assertNotNull(mainCallback.getDataProviderForTesting());
        assertSame(
                mainCallback.getDataProviderForTesting(),
                pinnedCallback.getDataProviderForTesting());
    }

    @Test
    public void testDragSurfaces_NoPinnedTabs_StillRegistersBothSurfaces() {
        when(mTabModel.getPinnedTabsCount()).thenReturn(0);
        createCoordinator();
        List<VerticalTabListCoordinator.DragSurface> surfaces =
                mCoordinator.getDragSurfacesForTesting();
        assertEquals(2, surfaces.size());
    }

    // =============================================================================================
    // Touch & Interception Tests
    // =============================================================================================

    @Test
    public void testItemTouchListener_OnInterceptTouchEventOverride() {
        createCoordinator();
        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);

        assertNotNull("RecyclerView should be initialized inside the layout.", recyclerView);

        // Simulate an action down at coordinates (250, 400).
        MotionEvent downEvent = obtainMotionEvent(MotionEvent.ACTION_DOWN, 250f, 400f);

        // Dispatch the touch event directly into the real RecyclerView's touch pipeline.
        boolean intercepted = recyclerView.onInterceptTouchEvent(downEvent);
        assertFalse("Touch interceptor must remain passive.", intercepted);

        Point savedPoint = mCoordinator.getLastTouchPointForTesting();
        assertEquals("X coordinate should be saved.", 250, savedPoint.x);
        assertEquals("Y coordinate should be saved.", 400, savedPoint.y);

        // The tab strip coordinator should not have been instantiated because we have not advanced
        // the shadow looper to reach the long-press (500ms) milestone.
        assertNull(mCoordinator.getTabStripContextMenuCoordinatorForTesting());
    }

    // =============================================================================================
    // Context Menu & Long-Press Tests
    // =============================================================================================

    @Test
    public void testVTEmptySpaceLongPress_LaunchesContextMenu() {
        createCoordinator();
        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);

        assertRecyclerViewLongPressLaunchesEmptySpaceContextMenu(recyclerView);
    }

    @Test
    public void testVTTabListRecyclerView_EmptySpaceRightClick_LaunchesContextMenu() {
        createCoordinator();
        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);

        assertEmptySpaceContextMenuRightClick(recyclerView);
    }

    @Test
    public void testEmptySpaceContextClickListener_OverChildItem_ConsumesWithoutShowingMenu() {
        TabListRecyclerView recyclerViewSpy = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);

        // Position the coordinates over the mock child view.
        mCoordinator.getLastTouchPointForTesting().set(150, 250);
        when(recyclerViewSpy.findChildViewUnder(150f, 250f)).thenReturn(mMockChildView);

        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);

        // Invoke createEmptySpaceContextClickListener with recyclerViewSpy.
        View.OnContextClickListener listener =
                mCoordinator.createEmptySpaceContextClickListenerForTesting(
                        mActivity, recyclerViewSpy);

        boolean consumed = listener.onContextClick(recyclerViewSpy);

        // Verify the event was consumed (returns true) and no context menus of any kind were
        // launched because the mouse is over an actual child, so the context click is already
        // consumed via onInterceptTouchEvent.
        assertTrue("Context click over a tab child item should be consumed.", consumed);
        verify(mTabContextMenuCoordinator, never()).showMenu(any(), any());
        assertNull(
                "Empty space menu must not be launched when click is over a tab item.",
                mCoordinator.getTabStripContextMenuCoordinatorForTesting());
    }

    @Test
    public void testVTHeaderContainerLongPress_LaunchesEmptySpaceContextMenu() {
        createCoordinator();
        // vertical_tab_rail_container.
        ViewGroup container = (ViewGroup) mCoordinator.getView();
        View headerContainer = container.findViewById(R.id.vertical_tab_header_container);
        assertStandardViewLongPressLaunchesMenu(headerContainer);
    }

    @Test
    public void testVTHeaderContainerRightClick_LaunchesEmptySpaceContextMenu() {
        createCoordinator();
        ViewGroup container = (ViewGroup) mCoordinator.getView();
        View headerContainer = container.findViewById(R.id.vertical_tab_header_container);

        assertEmptySpaceContextMenuRightClick(headerContainer);
    }

    @Test
    public void testVTPinnedTabsEmptySpaceLongPress_LaunchesEmptySpaceContextMenu() {
        createCoordinator();
        ViewGroup container = (ViewGroup) mCoordinator.getView();
        TabListRecyclerView pinnedRecyclerView =
                container.findViewById(R.id.pinned_tabs_recycler_view);
        assertRecyclerViewLongPressLaunchesEmptySpaceContextMenu(pinnedRecyclerView);
    }

    @Test
    public void testVTPinnedTabsEmptySpaceRightClick_LaunchesEmptySpaceContextMenu() {
        createCoordinator();
        TabListRecyclerView pinnedRecyclerView =
                mCoordinator.getView().findViewById(R.id.pinned_tabs_recycler_view);

        assertEmptySpaceContextMenuRightClick(pinnedRecyclerView);
    }

    @Test
    public void testVTRootContainerLongPress_LaunchesEmptySpaceContextMenu() {
        createCoordinator();
        ViewGroup container = (ViewGroup) mCoordinator.getView();
        assertStandardViewLongPressLaunchesMenu(container);
    }

    @Test
    public void testVTRootContainerRightClick_LaunchesContextMenu() {
        createCoordinator();
        ViewGroup container = (ViewGroup) mCoordinator.getView();
        assertEmptySpaceContextMenuRightClick(container);
    }

    @Test
    public void testNewTabButtonRightClick_LaunchesEmptySpaceContextMenu() {
        createCoordinator();
        View newTabButton = mCoordinator.getView().findViewById(R.id.new_tab_button);
        assertEmptySpaceContextMenuRightClick(newTabButton);
    }

    @Test
    public void testNewTabButtonLongPress_LaunchesEmptySpaceContextMenu() {
        createCoordinator();
        mActivity.setContentView(mCoordinator.getView());
        View newTabButton = mCoordinator.getView().findViewById(R.id.new_tab_button);
        assertStandardViewLongPressLaunchesMenu(newTabButton);
    }

    @Test
    public void testVTTabSearchButtonTouch_UpdatesLastTouchPointToLocalCoordinates() {
        createCoordinator();
        View tabSearchButton = mCoordinator.getView().findViewById(R.id.tab_search_button);
        assertViewTouchUpdatesLastTouchPoint(tabSearchButton, 30, 35);
    }

    @Test
    public void testCollapseButtonRightClick_DoesNotLaunchEmptySpaceContextMenu() {
        createCoordinator();
        View collapseButton = mCoordinator.getView().findViewById(R.id.collapse_button);
        assertContextClickDoesNotLaunchEmptySpaceContextMenu(collapseButton);
    }

    @Test
    public void testCollapseButtonRightClick_ExpandOnHoverFeatureDisabled_NoMenu() {
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS, "expand_on_hover", false);
        createCoordinator();
        View collapseButton = mCoordinator.getView().findViewById(R.id.collapse_button);

        assertTrue(collapseButton.performContextClick());

        assertNull(mCoordinator.getCollapseButtonContextMenuCoordinatorForTesting());
    }

    @Test
    public void testCollapseButtonRightClick_ExpandOnHoverFeatureEnabled_ShowsMenu() {
        DeviceInfo.setIsDesktopForTesting(true);
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS, "expand_on_hover", true);
        createCoordinator();
        View collapseButton = mCoordinator.getView().findViewById(R.id.collapse_button);

        assertTrue(collapseButton.performContextClick());

        VerticalTabCollapseButtonContextMenuCoordinator menuCoordinator =
                mCoordinator.getCollapseButtonContextMenuCoordinatorForTesting();
        assertNotNull(menuCoordinator);
        assertTrue(menuCoordinator.isMenuShowing());
        assertNull(mCoordinator.getTabStripContextMenuCoordinatorForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testCollapseButtonContextMenu_IgnoresCurrentModel() {
        DeviceInfo.setIsDesktopForTesting(true);
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS, "expand_on_hover", true);
        when(mTabModel.isIncognitoBranded()).thenReturn(true);
        createCoordinator();
        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        View collapseButton = mCoordinator.getView().findViewById(R.id.collapse_button);

        assertTrue(collapseButton.performContextClick());

        VerticalTabCollapseButtonContextMenuCoordinator menuCoordinator =
                mCoordinator.getCollapseButtonContextMenuCoordinatorForTesting();
        assertNotNull(menuCoordinator);
        assertNotNull(menuCoordinator.getPopupWindowForTesting());
        ListView listView =
                menuCoordinator
                        .getPopupWindowForTesting()
                        .getContentView()
                        .findViewById(R.id.tab_group_action_menu_list);
        assertEquals(1, listView.getAdapter().getCount());
        PropertyModel itemModel =
                ((MVCListAdapter.ListItem) listView.getAdapter().getItem(0)).model;
        assertEquals(
                R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light,
                itemModel.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        verify(mEmptyTabModel, never()).isIncognitoBranded();
    }

    @Test
    public void testTabItemInteraction_WithTouchPointLaunchesMenuAtPreciseLocation() {
        TabListRecyclerView recyclerViewSpy = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);

        when(recyclerViewSpy.findChildViewUnder(150f, 250f)).thenReturn(mMockChildView);
        when(recyclerViewSpy.getChildAdapterPosition(mMockChildView)).thenReturn(0);

        // Inject our mock coordinator so we can intercept the rect capture bounds.
        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);

        // Simulate setting the last touch coordinates to a non-zero point.
        mCoordinator.getLastTouchPointForTesting().set(150, 250);

        // Trigger the context menu interaction.
        mCoordinator.handleContextMenuInteractionForTesting(
                mActivity, recyclerViewSpy, /* localX= */ 150f, /* localY= */ 250f);

        // Verify the RectProvider bounds match our 1x1 tight pixel calculation.
        ArgumentCaptor<RectProvider> rectCaptor = ArgumentCaptor.forClass(RectProvider.class);
        ArgumentCaptor<AnchorInfo> anchorInfoCaptor = ArgumentCaptor.forClass(AnchorInfo.class);

        verify(mTabContextMenuCoordinator)
                .showMenu(rectCaptor.capture(), anchorInfoCaptor.capture());

        Rect descriptiveBoundRect = rectCaptor.getValue().getRect();
        assertEquals("Width must be exactly 1 pixel.", 1, descriptiveBoundRect.width());
        assertEquals("Height must be exactly 1 pixel.", 1, descriptiveBoundRect.height());
        assertNotNull(
                "Anchor info parameters must be provided to showMenu.",
                anchorInfoCaptor.getValue());

        if (mCoordinator.getTabContextMenuCoordinatorForTesting() != null) {
            mCoordinator.getTabContextMenuCoordinatorForTesting().dismiss();
        }
    }

    @Test
    public void testTabGroupHeaderInteraction_LaunchesGroupHeaderContextMenu() {
        TabListRecyclerView recyclerViewSpy = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);
        when(mMockTab1.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(mMockTab1));

        assertNull(mCoordinator.getTabGroupContextMenuCoordinatorForTesting());

        // Inject the mock coordinator here before calling #handleContextMenuInteractionForTesting
        // so that we can verify the rect captor later in this test.
        mCoordinator.setTabGroupContextMenuCoordinatorForTesting(mTabGroupContextMenuCoordinator);

        SimpleRecyclerViewAdapter adapter =
                (SimpleRecyclerViewAdapter) recyclerViewSpy.getAdapter();
        PropertyModel groupPropertyModel = adapter.getModelList().get(0).model;
        groupPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);

        assertEquals(
                "The adapter lookup should resolve this list item row layout as a TAB_GROUP type.",
                UiType.TAB_GROUP,
                adapter.getItemViewType(0));

        when(recyclerViewSpy.findChildViewUnder(200f, 150f)).thenReturn(mMockChildView);
        when(recyclerViewSpy.getChildAdapterPosition(mMockChildView)).thenReturn(0);

        boolean handled =
                mCoordinator.handleContextMenuInteractionForTesting(
                        mActivity, recyclerViewSpy, /* localX= */ 200f, /* localY= */ 150f);

        assertTrue(
                "Context gesture interaction on an active group header card should return true.",
                handled);

        ArgumentCaptor<RectProvider> rectCaptor = ArgumentCaptor.forClass(RectProvider.class);
        verify(mTabGroupContextMenuCoordinator).showMenu(rectCaptor.capture(), eq(TAB_GROUP_ID));

        Rect descriptiveBoundRect = rectCaptor.getValue().getRect();
        assertEquals("Width must be exactly 1 pixel.", 1, descriptiveBoundRect.width());
        assertEquals("Height must be exactly 1 pixel.", 1, descriptiveBoundRect.height());

        if (mCoordinator.getTabGroupContextMenuCoordinatorForTesting() != null) {
            // Dismiss/destroy the instantiated context menu tracker to satisfy LifetimeAssert.
            mCoordinator.getTabGroupContextMenuCoordinatorForTesting().destroy();
        }
    }

    @Test
    public void testShowTabGroupHeaderContextMenuForGroupId_Success() {
        Tab tab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(tab.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(tab));
        when(mTabModel.iterator()).thenReturn(List.of(tab).iterator());
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getTabAt(0)).thenReturn(tab);
        when(mTabModel.isTabInTabGroup(tab)).thenReturn(true);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(tab));

        createCoordinator();
        mActivity.setContentView(mCoordinator.getView());
        mCoordinator.setTabGroupContextMenuCoordinatorForTesting(mTabGroupContextMenuCoordinator);

        RecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recyclerView.getAdapter();
        PropertyModel groupPropertyModel = new PropertyModel(TabProperties.ALL_KEYS_VERTICAL_TAB);
        groupPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);
        groupPropertyModel.set(CardProperties.CARD_TYPE, CardProperties.ModelType.TAB_GROUP);
        adapter.getModelList()
                .add(0, new MVCListAdapter.ListItem(UiType.TAB_GROUP, groupPropertyModel));
        measureAndLayoutContainer();

        mCoordinator.showTabGroupHeaderContextMenuForGroupIdForTesting(TAB_GROUP_ID);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabGroupContextMenuCoordinator).showMenu(any(RectProvider.class), eq(TAB_GROUP_ID));

        if (mCoordinator.getTabGroupContextMenuCoordinatorForTesting() != null) {
            mCoordinator.getTabGroupContextMenuCoordinatorForTesting().destroy();
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testShowTabGroupHeaderContextMenuForGroupId_IgnoresCurrentModel() {
        Tab tab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(tab.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(tab));
        when(mTabModel.iterator()).thenReturn(List.of(tab).iterator());
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getTabAt(0)).thenReturn(tab);
        when(mTabModel.isTabInTabGroup(tab)).thenReturn(true);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(tab));

        createCoordinator();
        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        mActivity.setContentView(mCoordinator.getView());
        mCoordinator.setTabGroupContextMenuCoordinatorForTesting(mTabGroupContextMenuCoordinator);

        RecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recyclerView.getAdapter();
        PropertyModel groupPropertyModel = new PropertyModel(TabProperties.ALL_KEYS_VERTICAL_TAB);
        groupPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);
        groupPropertyModel.set(CardProperties.CARD_TYPE, CardProperties.ModelType.TAB_GROUP);
        adapter.getModelList()
                .add(0, new MVCListAdapter.ListItem(UiType.TAB_GROUP, groupPropertyModel));
        measureAndLayoutContainer();

        mCoordinator.showTabGroupHeaderContextMenuForGroupIdForTesting(TAB_GROUP_ID);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabGroupContextMenuCoordinator).showMenu(any(RectProvider.class), eq(TAB_GROUP_ID));
        verify(mEmptyTabModel, never()).getTabsInGroup(any());
    }

    @Test
    public void testTabItemInteraction_LaunchesTabContextMenu() {
        TabListRecyclerView recyclerViewSpy = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);
        assertNull(mCoordinator.getTabContextMenuCoordinatorForTesting());

        // Create a mock View layout box (child of the recycler view) that renders the tab card on
        when(mMockChildView.getWidth()).thenReturn(300);
        when(mMockChildView.getHeight()).thenReturn(100);

        doAnswer(
                        invocation -> {
                            int[] pos = invocation.getArgument(0);
                            pos[0] = 50;
                            pos[1] = 100;
                            return null;
                        })
                .when(mMockChildView)
                .getLocationInWindow(any());

        when(recyclerViewSpy.findChildViewUnder(150f, 250f)).thenReturn(mMockChildView);
        when(recyclerViewSpy.getChildAdapterPosition(mMockChildView)).thenReturn(0);

        // Directly trigger the context interaction mapping.
        boolean handled =
                mCoordinator.handleContextMenuInteractionForTesting(
                        mActivity, recyclerViewSpy, /* localX= */ 150f, /* localY= */ 250f);

        assertTrue("Context gesture interaction on an active tab row should return true.", handled);
        assertNotNull(
                "Long press/right click interaction on a tab item view should launch the"
                        + " TabContextMenuCoordinator.",
                mCoordinator.getTabContextMenuCoordinatorForTesting());

        if (mCoordinator.getTabContextMenuCoordinatorForTesting() != null) {
            // Dismiss/destroy the instantiated context menu tracker to satisfy LifetimeAssert.
            mCoordinator.getTabContextMenuCoordinatorForTesting().dismiss();
        }
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    public void testShowTabItemContextMenu_MultiSelect() {
        TabListRecyclerView recyclerViewSpy = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);

        // Set up multiple selection state on the mock model.
        when(mTabModel.getMultiSelectedTabsCount()).thenReturn(2);
        when(mTabModel.isTabMultiSelected(TAB_ID_1)).thenReturn(true);
        List<Integer> multiSelectedIds = List.of(TAB_ID_1, TAB_ID_2);
        when(mTabModel.getOrderedMultiSelectedTabIds()).thenReturn(multiSelectedIds);

        // Create a mock View layout box for the tab card.
        when(mMockChildView.getWidth()).thenReturn(300);
        when(mMockChildView.getHeight()).thenReturn(100);

        doAnswer(
                        (InvocationOnMock invocation) -> {
                            int[] pos = invocation.getArgument(0);
                            pos[0] = 50;
                            pos[1] = 100;
                            return null;
                        })
                .when(mMockChildView)
                .getLocationInWindow(any());

        when(recyclerViewSpy.findChildViewUnder(150f, 250f)).thenReturn(mMockChildView);
        when(recyclerViewSpy.getChildAdapterPosition(mMockChildView)).thenReturn(0);

        // Inject the mock context menu coordinator to intercept showMenu().
        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);

        // Trigger context menu interaction.
        boolean handled =
                mCoordinator.handleContextMenuInteractionForTesting(
                        mActivity, recyclerViewSpy, /* localX= */ 150f, /* localY= */ 250f);

        assertTrue("Context gesture interaction on an active tab row should return true.", handled);

        // Verify the AnchorInfo passed to the coordinator contains all the selected tab IDs.
        ArgumentCaptor<AnchorInfo> anchorInfoCaptor = ArgumentCaptor.forClass(AnchorInfo.class);
        verify(mTabContextMenuCoordinator)
                .showMenu(any(RectProvider.class), anchorInfoCaptor.capture());

        assertEquals(
                "Anchor info should contain all multi-selected tab IDs.",
                multiSelectedIds,
                anchorInfoCaptor.getValue().getAllTabIds());
        assertEquals(
                "Anchor info anchor ID should match the clicked tab ID.",
                TAB_ID_1,
                anchorInfoCaptor.getValue().getAnchorTabId());

        if (mCoordinator.getTabContextMenuCoordinatorForTesting() != null) {
            mCoordinator.getTabContextMenuCoordinatorForTesting().dismiss();
        }
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    public void testShowTabItemContextMenu_ClosingTab_ReturnsFalse() {
        TabListRecyclerView recyclerViewSpy = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);
        when(mMockTab1.isClosing()).thenReturn(true);
        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);

        when(recyclerViewSpy.findChildViewUnder(150f, 250f)).thenReturn(mMockChildView);
        when(recyclerViewSpy.getChildAdapterPosition(mMockChildView)).thenReturn(0);

        boolean handled =
                mCoordinator.handleContextMenuInteractionForTesting(
                        mActivity, recyclerViewSpy, /* localX= */ 150f, /* localY= */ 250f);

        assertFalse("Context interaction on a closing tab should return false.", handled);
        verify(mTabContextMenuCoordinator, never()).showMenu(any(), any());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    public void testShowTabItemContextMenu_DeletedTab_ReturnsFalse() {
        TabListRecyclerView recyclerViewSpy = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(null);
        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);

        when(recyclerViewSpy.findChildViewUnder(150f, 250f)).thenReturn(mMockChildView);
        when(recyclerViewSpy.getChildAdapterPosition(mMockChildView)).thenReturn(0);

        boolean handled =
                mCoordinator.handleContextMenuInteractionForTesting(
                        mActivity, recyclerViewSpy, /* localX= */ 150f, /* localY= */ 250f);

        assertFalse("Context interaction on a deleted tab should return false.", handled);
        verify(mTabContextMenuCoordinator, never()).showMenu(any(), any());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    public void testShowTabItemContextMenu_InvalidTabId_ReturnsFalse() {
        TabListRecyclerView recyclerViewSpy = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);
        SimpleRecyclerViewAdapter adapter =
                (SimpleRecyclerViewAdapter) recyclerViewSpy.getAdapter();
        adapter.getModelList().get(0).model.set(TabProperties.TAB_ID, Tab.INVALID_TAB_ID);
        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);

        when(recyclerViewSpy.findChildViewUnder(150f, 250f)).thenReturn(mMockChildView);
        when(recyclerViewSpy.getChildAdapterPosition(mMockChildView)).thenReturn(0);

        boolean handled =
                mCoordinator.handleContextMenuInteractionForTesting(
                        mActivity, recyclerViewSpy, /* localX= */ 150f, /* localY= */ 250f);

        assertFalse("Context interaction on an invalid tab ID should return false.", handled);
        verify(mTabContextMenuCoordinator, never()).showMenu(any(), any());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_VERTICAL_TABS,
        ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION
    })
    public void testShowTabItemContextMenu_IgnoresCurrentModel() {
        TabListRecyclerView recyclerViewSpy = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getMultiSelectedTabsCount()).thenReturn(2);
        when(mTabModel.isTabMultiSelected(TAB_ID_1)).thenReturn(true);
        List<Integer> multiSelectedIds = List.of(TAB_ID_1, TAB_ID_2);
        when(mTabModel.getOrderedMultiSelectedTabIds()).thenReturn(multiSelectedIds);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);

        when(recyclerViewSpy.findChildViewUnder(150f, 250f)).thenReturn(mMockChildView);
        when(recyclerViewSpy.getChildAdapterPosition(mMockChildView)).thenReturn(0);

        assertTrue(
                mCoordinator.handleContextMenuInteractionForTesting(
                        mActivity, recyclerViewSpy, /* localX= */ 150f, /* localY= */ 250f));
        ArgumentCaptor<AnchorInfo> anchorInfoCaptor = ArgumentCaptor.forClass(AnchorInfo.class);
        verify(mTabContextMenuCoordinator)
                .showMenu(any(RectProvider.class), anchorInfoCaptor.capture());
        assertEquals(multiSelectedIds, anchorInfoCaptor.getValue().getAllTabIds());
        verify(mEmptyTabModel, never()).getTabById(anyInt());
        verify(mEmptyTabModel, never()).getMultiSelectedTabsCount();
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_VERTICAL_TABS,
        ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION
    })
    public void testShowTabItemContextMenu_DeletedTab_IgnoresCurrentModel() {
        TabListRecyclerView recyclerViewSpy = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(null);
        Tab staleTab = prepareMockTab(mMockTab2, TAB_ID_1);
        when(mEmptyTabModel.getTabById(TAB_ID_1)).thenReturn(staleTab);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);

        when(recyclerViewSpy.findChildViewUnder(150f, 250f)).thenReturn(mMockChildView);
        when(recyclerViewSpy.getChildAdapterPosition(mMockChildView)).thenReturn(0);

        assertFalse(
                mCoordinator.handleContextMenuInteractionForTesting(
                        mActivity, recyclerViewSpy, /* localX= */ 150f, /* localY= */ 250f));
        verify(mTabContextMenuCoordinator, never()).showMenu(any(), any());
        verify(mEmptyTabModel, never()).getTabById(anyInt());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    public void testShowTabGroupHeaderContextMenu_NonExistentGroup_ReturnsFalse() {
        TabListRecyclerView recyclerViewSpy = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);
        mCoordinator.setTabGroupContextMenuCoordinatorForTesting(mTabGroupContextMenuCoordinator);

        SimpleRecyclerViewAdapter adapter =
                (SimpleRecyclerViewAdapter) recyclerViewSpy.getAdapter();
        PropertyModel groupPropertyModel = adapter.getModelList().get(0).model;
        groupPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(Collections.emptyList());

        when(recyclerViewSpy.findChildViewUnder(200f, 150f)).thenReturn(mMockChildView);
        when(recyclerViewSpy.getChildAdapterPosition(mMockChildView)).thenReturn(0);

        boolean handled =
                mCoordinator.handleContextMenuInteractionForTesting(
                        mActivity, recyclerViewSpy, /* localX= */ 200f, /* localY= */ 150f);

        assertFalse(
                "Context interaction on a non-existent tab group should return false.", handled);
        verify(mTabGroupContextMenuCoordinator, never()).showMenu(any(), any());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    public void testShowTabGroupHeaderContextMenu_ClosingGroup_ReturnsFalse() {
        TabListRecyclerView recyclerViewSpy = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);
        mCoordinator.setTabGroupContextMenuCoordinatorForTesting(mTabGroupContextMenuCoordinator);

        SimpleRecyclerViewAdapter adapter =
                (SimpleRecyclerViewAdapter) recyclerViewSpy.getAdapter();
        PropertyModel groupPropertyModel = adapter.getModelList().get(0).model;
        groupPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);

        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mMockTab1.isClosing()).thenReturn(true);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(mMockTab1));

        when(recyclerViewSpy.findChildViewUnder(200f, 150f)).thenReturn(mMockChildView);
        when(recyclerViewSpy.getChildAdapterPosition(mMockChildView)).thenReturn(0);

        boolean handled =
                mCoordinator.handleContextMenuInteractionForTesting(
                        mActivity, recyclerViewSpy, /* localX= */ 200f, /* localY= */ 150f);

        assertFalse("Context interaction on a closing tab group should return false.", handled);
        verify(mTabGroupContextMenuCoordinator, never()).showMenu(any(), any());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_VERTICAL_TABS,
        ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION
    })
    public void testShowTabGroupHeaderContextMenu_IgnoresCurrentModel() {
        TabListRecyclerView recyclerViewSpy = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(mMockTab1));
        mCoordinator.setTabGroupContextMenuCoordinatorForTesting(mTabGroupContextMenuCoordinator);

        SimpleRecyclerViewAdapter adapter =
                (SimpleRecyclerViewAdapter) recyclerViewSpy.getAdapter();
        PropertyModel groupPropertyModel = adapter.getModelList().get(0).model;
        groupPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);

        when(recyclerViewSpy.findChildViewUnder(200f, 150f)).thenReturn(mMockChildView);
        when(recyclerViewSpy.getChildAdapterPosition(mMockChildView)).thenReturn(0);

        assertTrue(
                mCoordinator.handleContextMenuInteractionForTesting(
                        mActivity, recyclerViewSpy, /* localX= */ 200f, /* localY= */ 150f));
        verify(mTabGroupContextMenuCoordinator).showMenu(any(RectProvider.class), eq(TAB_GROUP_ID));
        verify(mEmptyTabModel, never()).getTabsInGroup(any());
    }

    // =============================================================================================
    // Adapter, Selection & Tab Group Expansion Tests
    // =============================================================================================

    @Test
    public void testAdapterInterception() {
        createCoordinator();
        TabListRecyclerView recycler =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recycler.getAdapter();
        assertNotNull(recycler.getLayoutManager());

        PropertyModel reg = new PropertyModel(TabProperties.ALL_KEYS_VERTICAL_TAB);
        PropertyModel pin = new PropertyModel(TabProperties.ALL_KEYS_VERTICAL_TAB);
        PropertyModel group = new PropertyModel(TabProperties.ALL_KEYS_VERTICAL_TAB);
        pin.set(TabProperties.IS_PINNED, true);
        group.set(TabProperties.TAB_GROUP_HEADER_ID, TabGroupId.generateNew());

        assertNotNull(adapter);
        adapter.getModelList().add(new MVCListAdapter.ListItem(UiType.TAB, reg));
        adapter.getModelList().add(new MVCListAdapter.ListItem(UiType.TAB, pin));
        adapter.getModelList().add(new MVCListAdapter.ListItem(UiType.TAB, group));

        assertEquals(UiType.TAB, adapter.getItemViewType(0));
        assertEquals(UiType.PINNED_TAB, adapter.getItemViewType(1));
        assertEquals(UiType.TAB_GROUP, adapter.getItemViewType(2));
    }

    @Test
    public void testToggleTabGroupExpansion_Expand() {
        setupMockTabGroup(TAB_GROUP_ID, List.of(prepareMockTab(mMockTab1, TAB_ID_1)));

        final boolean[] collapsedState = {true};
        doAnswer(invocation -> collapsedState[0])
                .when(mTabModel)
                .getTabGroupCollapsed(any(TabGroupId.class));
        doAnswer(
                        invocation -> {
                            TabGroupId tabGroupId = invocation.getArgument(0);
                            collapsedState[0] = invocation.getArgument(1);
                            for (TabGroupObserver observer : mTabGroupObservers) {
                                observer.didChangeTabGroupCollapsed(
                                        tabGroupId, collapsedState[0], false);
                            }
                            return null;
                        })
                .when(mTabModel)
                .setTabGroupCollapsed(any(TabGroupId.class), anyBoolean(), anyBoolean());

        createCoordinator();
        TabListRecyclerView recycler =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recycler.getAdapter();

        assertEquals(1, adapter.getModelList().size());
        PropertyModel groupModel = adapter.getModelList().get(0).model;
        assertTrue(groupModel.get(TabProperties.IS_COLLAPSED));
        assertNotNull(groupModel.get(TabProperties.TAB_ACTION_BUTTON_DATA));

        // The header listener uses the group ID, so an invalid tab ID (e.g. after the group's
        // first tab closed) still toggles the group.
        groupModel
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(mMockChildView, Tab.INVALID_TAB_ID, /* triggeringMotion= */ null);
        assertFalse(
                "Tab group should be expanded (IS_COLLAPSED = false) after first toggle click.",
                groupModel.get(TabProperties.IS_COLLAPSED));
    }

    @Test
    public void testTabGroupHeaderActionButton_ClickShowsContextMenu() {
        TabGroupId tabGroupId = TabGroupId.generateNew();
        setupMockTabGroup(tabGroupId, List.of(prepareMockTab(mMockTab1, TAB_ID_1)));

        createCoordinator();
        mCoordinator.setTabGroupContextMenuCoordinatorForTesting(mTabGroupContextMenuCoordinator);

        TabListRecyclerView recycler =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recycler.getAdapter();

        PropertyModel groupModel = adapter.getModelList().get(0).model;
        assertTrue(TabProperties.isTabGroupHeader(groupModel));
        TabActionButtonData actionButtonData = groupModel.get(TabProperties.TAB_ACTION_BUTTON_DATA);
        assertNotNull(actionButtonData);
        assertEquals(TabActionButtonType.OVERFLOW, actionButtonData.type);
        assertNotNull(actionButtonData.tabActionListener);

        UserActionTester userActionTester = new UserActionTester();
        View mockButtonView = mock(View.class);
        actionButtonData.tabActionListener.run(
                mockButtonView, TAB_ID_1, /* triggeringMotion= */ null);

        verify(mTabGroupContextMenuCoordinator).showMenu(any(RectProvider.class), eq(tabGroupId));
        assertTrue(
                userActionTester
                        .getActions()
                        .contains("Android.VerticalTabs.GroupHeaderMenuButtonClicked"));
    }

    @Test
    public void testTabGroupHeaderActionButton_SyncId_NoOp() {
        TabGroupId tabGroupId = TabGroupId.generateNew();
        setupMockTabGroup(tabGroupId, List.of(prepareMockTab(mMockTab1, TAB_ID_1)));

        createCoordinator();
        mCoordinator.setTabGroupContextMenuCoordinatorForTesting(mTabGroupContextMenuCoordinator);

        TabListRecyclerView recycler =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recycler.getAdapter();

        PropertyModel groupModel = adapter.getModelList().get(0).model;
        TabActionButtonData actionButtonData = groupModel.get(TabProperties.TAB_ACTION_BUTTON_DATA);
        assertNotNull(actionButtonData);

        View mockButtonView = mock(View.class);
        actionButtonData.tabActionListener.run(
                mockButtonView, "sync_id_123", /* triggeringMotion= */ null);

        verify(mTabGroupContextMenuCoordinator, never()).showMenu(any(), any());
    }

    @Test
    public void testTabGroupHeaderActionButton_NullGroupId_ReturnsNull() {
        Tab tab = prepareMockTab(mMockTab1, TAB_ID_1);
        setupMockTabGroup(TAB_GROUP_ID, List.of(tab));
        when(mTabModel.getTabGroupCollapsed(TAB_GROUP_ID)).thenReturn(true);

        boolean[] ungroupedAfterTitle = {false};
        when(tab.getTabGroupId()).thenAnswer(_ -> ungroupedAfterTitle[0] ? null : TAB_GROUP_ID);
        doAnswer(
                        _ -> {
                            ungroupedAfterTitle[0] = true;
                            return "Group";
                        })
                .when(mTabModel)
                .getTabGroupTitle(TAB_GROUP_ID);

        createCoordinator();
        TabListRecyclerView recycler =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recycler.getAdapter();

        assertEquals(1, adapter.getModelList().size());
        PropertyModel groupModel = adapter.getModelList().get(0).model;
        assertEquals(TAB_GROUP_ID, groupModel.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertNull(groupModel.get(TabProperties.TAB_ACTION_BUTTON_DATA));
        assertNotNull(groupModel.get(TabProperties.TAB_CLICK_LISTENER));
    }

    @Test
    public void testToggleTabGroupExpansion_Collapse() {
        setupMockTabGroup(TAB_GROUP_ID, List.of(prepareMockTab(mMockTab1, TAB_ID_1)));

        final boolean[] collapsedState = {false};
        doAnswer(invocation -> collapsedState[0])
                .when(mTabModel)
                .getTabGroupCollapsed(any(TabGroupId.class));
        doAnswer(
                        invocation -> {
                            TabGroupId tabGroupId = invocation.getArgument(0);
                            collapsedState[0] = invocation.getArgument(1);
                            for (TabGroupObserver observer : mTabGroupObservers) {
                                observer.didChangeTabGroupCollapsed(
                                        tabGroupId, collapsedState[0], false);
                            }
                            return null;
                        })
                .when(mTabModel)
                .setTabGroupCollapsed(any(TabGroupId.class), anyBoolean(), anyBoolean());

        createCoordinator();
        TabListRecyclerView recycler =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recycler.getAdapter();

        assertEquals(2, adapter.getModelList().size());
        PropertyModel groupModel = adapter.getModelList().get(0).model;
        assertFalse(groupModel.get(TabProperties.IS_COLLAPSED));

        groupModel
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(mMockChildView, Tab.INVALID_TAB_ID, /* triggeringMotion= */ null);
        assertTrue(
                "Tab group should be collapsed (IS_COLLAPSED = true) after toggle click from"
                        + " expanded state.",
                groupModel.get(TabProperties.IS_COLLAPSED));
        assertEquals(1, adapter.getModelList().size());
    }

    @Test
    public void testToggleTabGroupExpansion_RegularTabCannotToggle() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(anyInt())).thenReturn(tab1);
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(tab1));
        when(mTabModel.isTabInTabGroup(tab1)).thenReturn(false);

        createCoordinator();
        TabListRecyclerView recycler =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recycler.getAdapter();

        assertEquals(1, adapter.getModelList().size());
        PropertyModel tabModel = adapter.getModelList().get(0).model;

        tabModel.get(TabProperties.TAB_CLICK_LISTENER)
                .run(mMockChildView, TAB_ID_1, /* triggeringMotion= */ null);
        verify(mTabModel, never())
                .setTabGroupCollapsed(any(TabGroupId.class), anyBoolean(), anyBoolean());
        assertFalse(tabModel.get(TabProperties.IS_COLLAPSED));
    }

    @Test
    public void testTabGroupHeaderClick_SyncId_NoOp() {
        setupMockTabGroup(TAB_GROUP_ID, List.of(prepareMockTab(mMockTab1, TAB_ID_1)));

        createCoordinator();
        TabListRecyclerView recycler =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recycler.getAdapter();

        PropertyModel groupModel = adapter.getModelList().get(0).model;
        groupModel
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(mMockChildView, "sync_id_123", /* triggeringMotion= */ null);
        verify(mTabModel, never())
                .setTabGroupCollapsed(any(TabGroupId.class), anyBoolean(), anyBoolean());
    }

    private TabActionListener setupSingleTabAndGetClickListener() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab1);
        when(mTabModel.indexOf(tab1)).thenReturn(0);
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(tab1));
        when(mTabModel.isTabInTabGroup(tab1)).thenReturn(false);
        when(mTabModel.iterator()).thenReturn(List.of(tab1).iterator());

        createCoordinator();
        TabListRecyclerView recycler =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recycler.getAdapter();

        assertEquals(1, adapter.getModelList().size());
        TabActionListener clickListener =
                adapter.getModelList().get(0).model.get(TabProperties.TAB_CLICK_LISTENER);
        assertNotNull("Tab click listener should be bound to model", clickListener);
        return clickListener;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testTabSelection_IgnoresCurrentModel() {
        TabActionListener clickListener = setupSingleTabAndGetClickListener();

        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        when(mTabModelSelector.getModelForTabId(TAB_ID_1)).thenReturn(mEmptyTabModel);
        when(mEmptyTabModel.getTabById(TAB_ID_1)).thenReturn(mMockTab1);
        when(mEmptyTabModel.indexOf(mMockTab1)).thenReturn(0);

        clickListener.run(/* view= */ null, TAB_ID_1, /* triggeringMotion= */ null);

        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);
        verify(mEmptyTabModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testTabSelection_DeletedTab_IgnoresCurrentModel() {
        TabActionListener clickListener = setupSingleTabAndGetClickListener();

        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(null);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        when(mTabModelSelector.getModelForTabId(TAB_ID_1)).thenReturn(mEmptyTabModel);
        when(mEmptyTabModel.getTabById(TAB_ID_1)).thenReturn(mMockTab1);
        when(mEmptyTabModel.indexOf(mMockTab1)).thenReturn(0);

        clickListener.run(/* view= */ null, TAB_ID_1, /* triggeringMotion= */ null);

        verify(mTabModel, never()).setIndex(anyInt(), anyInt());
        verify(mEmptyTabModel, never()).setIndex(anyInt(), anyInt());
    }

    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    @Test
    @DisableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testTabSelection_WithoutDataProvider() {
        TabActionListener clickListener = setupSingleTabAndGetClickListener();

        clickListener.run(/* view= */ null, TAB_ID_1, /* triggeringMotion= */ null);

        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);
        verify(mTabModelSelector, never()).getModelForTabId(anyInt());
    }

    @Test
    public void testTabModelSwap_ResetsTabs() {
        createCoordinator();
        TabListRecyclerView recycler =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recycler.getAdapter();

        when(mNewTabModel.getProfile()).thenReturn(mProfile);
        when(mNewTabModel.isTabStateInitialized()).thenReturn(true);
        Tab newTab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mNewTabModel.getRepresentativeTabList()).thenReturn(List.of(newTab));
        when(mNewTabModel.iterator()).thenReturn(List.of(newTab).iterator());
        when(mNewTabModel.getTabById(TAB_ID_1)).thenReturn(newTab);

        mCurrentTabModelSupplier.set(mNewTabModel);

        assertEquals(1, adapter.getModelList().size());
        assertEquals(TAB_ID_1, adapter.getModelList().get(0).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void testTabModelSwap_ClearsCachedMenuCoordinators() {
        createCoordinator();
        injectCachedMenuCoordinators();

        when(mNewTabModel.getProfile()).thenReturn(mProfile);
        when(mNewTabModel.isTabStateInitialized()).thenReturn(true);
        when(mNewTabModel.iterator()).thenReturn(Collections.emptyIterator());

        mCurrentTabModelSupplier.set(mNewTabModel);

        verifyCachedMenuCoordinatorsCleared();
    }

    @Test
    public void testTabModelSwap_BeforeTabStateInitialized_ClearsCachedMenuCoordinators() {
        createCoordinator();
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);
        injectCachedMenuCoordinators();

        mCurrentTabModelSupplier.set(mNewTabModel);

        verifyCachedMenuCoordinatorsCleared();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testResetWithListOfTabs_ContainerIncognito_IgnoresCurrentModel() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);
        doNothing().when(mTabModelSelector).addObserver(mSelectorObserverCaptor.capture());
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);
        when(mTabModel.isIncognitoBranded()).thenReturn(true);
        createCoordinator();

        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        when(mEmptyTabModel.getProfile()).thenReturn(mProfile);
        when(mEmptyTabModel.isTabStateInitialized()).thenReturn(true);
        when(mEmptyTabModel.getRepresentativeTabList()).thenReturn(Collections.emptyList());
        when(mEmptyTabModel.iterator()).thenReturn(Collections.emptyIterator());

        mSelectorObserverCaptor.getValue().onTabStateInitialized();

        assertTrue(
                mCoordinator
                        .getContainerModelForTesting()
                        .get(VerticalTabListProperties.IS_INCOGNITO));
        verify(mEmptyTabModel, never()).isIncognitoBranded();
    }

    // =============================================================================================
    // Header Controls & Window Layout Tests
    // =============================================================================================

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButton_TabSearchEnabled_OpensTabSearch() {
        DeviceInfo.setIsDesktopForTesting(false);
        clickTabSearchButtonAndVerify(/* expectTabSearch= */ true);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP,
        ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER
    })
    public void testTabSearchButton_TabSearchEnabled_GtsDisabled_OpensTabSearch() {
        DeviceInfo.setIsDesktopForTesting(true);
        clickTabSearchButtonAndVerify(/* expectTabSearch= */ true);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    public void testTabSearchButton_TabSearchDisabled_NonDesktop_OpensHubSearch() {
        DeviceInfo.setIsDesktopForTesting(false);
        clickTabSearchButtonAndVerify(/* expectTabSearch= */ false);
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP,
        ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER
    })
    public void testTabSearchButton_TabSearchDisabled_DesktopGtsEnabled_OpensHubSearch() {
        DeviceInfo.setIsDesktopForTesting(true);
        clickTabSearchButtonAndVerify(/* expectTabSearch= */ false);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TAB_SEARCH_FOR_DESKTOP)
    @EnableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    public void testTabSearchButton_TabSearchDisabled_GtsDisabled_Hidden() {
        DeviceInfo.setIsDesktopForTesting(true);
        View tabSearchButton = createCoordinatorAndGetTabSearchButton();
        assertEquals(View.GONE, tabSearchButton.getVisibility());
        verifyNoInteractions(mVerticalTabsActionDelegate);
    }

    private void clickNewTabButtonAndVerify(boolean expectCommitAllTabClosures) {
        createCoordinator();
        ImageButton newTabButton = mCoordinator.getView().findViewById(R.id.new_tab_button);
        assertNotNull(newTabButton);
        UserActionTester userActionTester = new UserActionTester();
        newTabButton.performClick();
        if (expectCommitAllTabClosures) {
            verify(mTabModel).commitAllTabClosures();
        } else {
            verify(mTabModel, never()).commitAllTabClosures();
        }
        verify(mTabCreator).launchNtp(TabLaunchType.FROM_CHROME_UI);
        assertTrue(userActionTester.getActions().contains("MobileNewTabOpened.VerticalTabs"));
        userActionTester.tearDown();
    }

    @Test
    public void testNewTabButtonClick() {
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        when(mTabModel.isOffTheRecord()).thenReturn(false);
        clickNewTabButtonAndVerify(/* expectCommitAllTabClosures= */ true);
    }

    @Test
    public void testNewTabButtonClick_Incognito() {
        when(mTabModel.isIncognitoBranded()).thenReturn(true);
        when(mTabModel.isOffTheRecord()).thenReturn(true);
        clickNewTabButtonAndVerify(/* expectCommitAllTabClosures= */ false);
    }

    @Test
    public void testNewTabButtonClick_OffTheRecord() {
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        when(mTabModel.isOffTheRecord()).thenReturn(true);
        clickNewTabButtonAndVerify(/* expectCommitAllTabClosures= */ false);
    }

    @Test
    public void testIncognitoButtonClick() {
        when(mIncognitoTabModel.getCount()).thenReturn(1);
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);

        createCoordinator();
        ImageButton incognitoButton =
                mCoordinator.getView().findViewById(R.id.new_incognito_tab_button);
        assertNotNull(incognitoButton);
        UserActionTester userActionTester = new UserActionTester();
        incognitoButton.performClick();
        verify(mTabModelSelector).selectModel(/* incognito= */ true);
        assertTrue(userActionTester.getActions().contains("MobileToolbarModelSelected"));
        userActionTester.tearDown();
    }

    @Test
    public void testIncognitoButtonVisibility_TabletUnder10Inches() {
        when(mIncognitoTabModel.getCount()).thenReturn(1);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);
        IncognitoUtils.setEnabledForTesting(true);
        createCoordinator();
        ImageButton incognitoButton =
                mCoordinator.getView().findViewById(R.id.new_incognito_tab_button);
        assertNotNull(incognitoButton);
        assertEquals(View.VISIBLE, incognitoButton.getVisibility());
    }

    @Test
    public void testIncognitoButtonVisibility_TabletOver10Inches() {
        when(mIncognitoTabModel.getCount()).thenReturn(1);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        IncognitoUtils.setEnabledForTesting(true);
        createCoordinator();
        ImageButton incognitoButton =
                mCoordinator.getView().findViewById(R.id.new_incognito_tab_button);
        assertNotNull(incognitoButton);
        assertEquals(View.GONE, incognitoButton.getVisibility());
    }

    @Test
    public void testIncognitoButtonVisibility_NoIncognitoTabs_Gone() {
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);
        IncognitoUtils.setEnabledForTesting(true);
        createCoordinator();
        ImageButton incognitoButton =
                mCoordinator.getView().findViewById(R.id.new_incognito_tab_button);
        assertNotNull(incognitoButton);
        assertEquals(View.GONE, incognitoButton.getVisibility());
    }

    @Test
    public void testIncognitoButtonVisibility_UpdatesDynamically() {
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);
        IncognitoUtils.setEnabledForTesting(true);
        createCoordinator();
        ImageButton incognitoButton =
                mCoordinator.getView().findViewById(R.id.new_incognito_tab_button);
        assertNotNull(incognitoButton);
        assertEquals(View.GONE, incognitoButton.getVisibility());

        // When an incognito tab is added
        when(mIncognitoTabModel.getCount()).thenReturn(1);
        Tab incognitoTab = mMockTab1;
        for (TabModelObserver observer : mTabModelObservers) {
            observer.didAddTab(
                    incognitoTab,
                    TabLaunchType.FROM_CHROME_UI,
                    TabCreationState.LIVE_IN_FOREGROUND,
                    /* markedForSelection= */ true);
        }
        assertEquals(View.VISIBLE, incognitoButton.getVisibility());

        // When all tabs are closed
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        for (TabModelObserver observer : mTabModelObservers) {
            observer.didRemoveTabForClosure(incognitoTab);
        }
        assertEquals(View.GONE, incognitoButton.getVisibility());
    }

    @Test
    public void testSpacerViewVisibilityInDesktopWindow() {
        // Mock DesktopWindowStateManager to say we are in desktop windowing mode.
        var appHeaderState =
                new AppHeaderState(
                        new Rect(0, 0, 100, 100),
                        new Rect(10, 0, 80, 48),
                        /* isInDesktopWindow= */ true);
        when(mDesktopWindowStateManager.getAppHeaderState()).thenReturn(appHeaderState);

        // Capture AppHeaderObserver.
        ArgumentCaptor<DesktopWindowStateManager.AppHeaderObserver> observerCaptor =
                ArgumentCaptor.forClass(DesktopWindowStateManager.AppHeaderObserver.class);

        createCoordinator();

        verify(mDesktopWindowStateManager).addObserver(observerCaptor.capture());
        var observer = observerCaptor.getValue();
        assertNotNull(observer);

        ViewGroup view = (ViewGroup) mCoordinator.getView();
        View spacer = view.findViewById(R.id.desktop_window_spacer);
        assertNotNull("Spacer view should exist.", spacer);
        assertEquals("Spacer view should be visible.", View.VISIBLE, spacer.getVisibility());
        assertEquals(
                "Spacer height should match app header height.",
                48,
                spacer.getLayoutParams().height);

        // Enter fullscreen / split-screen where caption controls are offset below the status bar.
        var fullscreenAppHeaderState =
                new AppHeaderState(
                        new Rect(0, 0, 100, 100),
                        new Rect(10, 24, 80, 72),
                        /* isInDesktopWindow= */ true);
        when(mDesktopWindowStateManager.getAppHeaderState()).thenReturn(fullscreenAppHeaderState);
        observer.onAppHeaderStateChanged(fullscreenAppHeaderState);

        assertEquals("Spacer view should remain visible.", View.VISIBLE, spacer.getVisibility());
        assertEquals(
                "Spacer height should include status bar offset and caption controls height.",
                72,
                spacer.getLayoutParams().height);

        // Exit desktop window.
        var appHeaderState2 =
                new AppHeaderState(new Rect(0, 0, 100, 100), new Rect(10, 0, 80, 48), false);
        when(mDesktopWindowStateManager.getAppHeaderState()).thenReturn(appHeaderState2);
        observer.onAppHeaderStateChanged(appHeaderState2);

        assertEquals("Spacer view should be hidden.", View.GONE, spacer.getVisibility());
    }

    @Test
    public void testLayoutChange_UpdatesVerticalTabsWidthSupplier() {
        SettableNonNullObservableSupplier<Integer> widthSupplier =
                ObservableSuppliers.createNonNull(0);

        // Pass our custom widthSupplier to the constructor.
        mCollapseController = createCollapseController();
        mCoordinator =
                new VerticalTabListCoordinator(
                        mActivity,
                        mTabModelSelector,
                        mProfile,
                        mVerticalTabsActionDelegate,
                        mWindowAndroid,
                        mActivityResultTracker,
                        mMultiInstanceManager,
                        mSnackbarManager,
                        mDesktopWindowStateManager,
                        mShareDelegateSupplier,
                        mDataSharingTabManager,
                        mIsVerticalTabsActiveSupplier,
                        widthSupplier,
                        /* canActivateTabLayoutToggleMenuSupplier= */ null,
                        mTabHoverCardViewStub,
                        mTabGroupHoverCardViewStub,
                        mTabContentManagerSupplier,
                        mUndoBarThrottle,
                        mBrowserControlsStateProvider,
                        mBackPressManager,
                        mDragHandlerManager,
                        () -> mTabWindowManager,
                        mCollapseController);

        View containerView = mCoordinator.getView();
        containerView.setVisibility(View.VISIBLE);

        // Simulate a layout pass where the width is 200px.
        containerView.layout(0, 0, 200, 500);
        assertEquals(
                "Width supplier should update to 200 when container is visible.",
                200,
                (int) widthSupplier.get());

        // Simulate container resizing to 300px wide. This is needed to test visibility GONE because
        // changing bounds triggers the layout change listener.
        containerView.layout(0, 0, 300, 500);
        assertEquals(
                "Width supplier should update to 300 when container resizes.",
                300,
                (int) widthSupplier.get());

        // When collapsed and expanded for hovering, reserved width remains at the collapsed width
        // and is not overwritten by the hover-expanded container layout width.
        mCoordinator.setVerticalTabsReservedWidth(52);
        assertEquals(52, (int) widthSupplier.get());
        mCollapseController.toggleCollapseState();
        mCollapseController.setHovering(true);
        containerView.layout(0, 0, 240, 500);
        assertEquals(
                "Width supplier should retain reserved width during hover-expand.",
                52,
                (int) widthSupplier.get());
        mCollapseController.setHovering(false);

        // Simulate layout change when container is hidden (visibility GONE).
        containerView.setVisibility(View.GONE);
        containerView.layout(0, 0, 0, 0);
        assertEquals(
                "Width supplier should update to 0 when container is hidden.",
                0,
                (int) widthSupplier.get());
    }

    // =============================================================================================
    // Scroll & Active Tab Visibility Tests
    // =============================================================================================

    @Test
    public void testScrollActiveTabIntoView_PinnedTab_NoScroll() {
        Tab pinnedTab = prepareMockTab(mMockTab1, PINNED_TAB_ID);
        when(pinnedTab.getIsPinned()).thenReturn(true);
        when(mTabModel.index()).thenReturn(0);
        when(mTabModel.getTabAt(0)).thenReturn(pinnedTab);

        mIsVerticalTabsActiveSupplier.set(false);
        createCoordinator();
        mActivity.setContentView(mCoordinator.getView());

        ViewGroup view = (ViewGroup) mCoordinator.getView();
        TabListRecyclerView recyclerView = view.findViewById(R.id.tab_list_recycler_view);
        LinearLayoutManager layoutManager = (LinearLayoutManager) recyclerView.getLayoutManager();
        recyclerView.setLayoutManager(null);
        assert layoutManager != null;
        LinearLayoutManager spyLayoutManager = spy(layoutManager);
        recyclerView.setLayoutManager(spyLayoutManager);

        mIsVerticalTabsActiveSupplier.set(true);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(spyLayoutManager, never()).scrollToPositionWithOffset(anyInt(), anyInt());
    }

    @Test
    public void testScrollActiveTabIntoView_RegularTab_Scrolls() {
        Tab regTab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(regTab.getIsPinned()).thenReturn(false);
        when(mTabModel.index()).thenReturn(0);
        when(mTabModel.getTabAt(0)).thenReturn(regTab);

        mIsVerticalTabsActiveSupplier.set(false);
        createCoordinator();
        mActivity.setContentView(mCoordinator.getView());

        ViewGroup view = (ViewGroup) mCoordinator.getView();
        TabListRecyclerView recyclerView = view.findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recyclerView.getAdapter();
        assertNotNull(adapter);

        PropertyModel model =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_VERTICAL_TAB)
                        .with(CardProperties.CARD_TYPE, CardProperties.ModelType.TAB)
                        .with(TabProperties.TAB_ID, TAB_ID_1)
                        .build();
        adapter.getModelList().add(new MVCListAdapter.ListItem(UiType.TAB, model));

        LinearLayoutManager layoutManager = (LinearLayoutManager) recyclerView.getLayoutManager();
        recyclerView.setLayoutManager(null);
        assert layoutManager != null;
        LinearLayoutManager spyLayoutManager = spy(layoutManager);
        recyclerView.setLayoutManager(spyLayoutManager);

        mIsVerticalTabsActiveSupplier.set(true);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(spyLayoutManager).scrollToPositionWithOffset(eq(0), anyInt());
    }

    @Test
    public void testScrollActiveTabIntoView_UnpinActiveTab_Scrolls() {
        Tab unpinnedTab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(unpinnedTab.getIsPinned()).thenReturn(false);
        when(mTabModel.index()).thenReturn(0);
        when(mTabModel.getTabAt(0)).thenReturn(unpinnedTab);

        mIsVerticalTabsActiveSupplier.set(true);
        createCoordinator();
        mActivity.setContentView(mCoordinator.getView());

        View view = mCoordinator.getView();
        TabListRecyclerView recyclerView = view.findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recyclerView.getAdapter();
        assertNotNull(adapter);

        PropertyModel model =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_VERTICAL_TAB)
                        .with(CardProperties.CARD_TYPE, CardProperties.ModelType.TAB)
                        .with(TabProperties.TAB_ID, TAB_ID_1)
                        .build();
        adapter.getModelList().add(new MVCListAdapter.ListItem(UiType.TAB, model));

        LinearLayoutManager layoutManager = (LinearLayoutManager) recyclerView.getLayoutManager();
        recyclerView.setLayoutManager(null);
        assertNotNull(layoutManager);
        LinearLayoutManager spyLayoutManager = spy(layoutManager);
        recyclerView.setLayoutManager(spyLayoutManager);

        assertFalse(mTabModelObservers.isEmpty());
        for (TabModelObserver observer : mTabModelObservers) {
            observer.didChangePinState(unpinnedTab);
        }

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(spyLayoutManager).scrollToPositionWithOffset(eq(0), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testScrollActiveTabIntoView_IgnoresCurrentModel() {
        Tab regTab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(regTab.getIsPinned()).thenReturn(false);
        when(mTabModel.index()).thenReturn(0);
        when(mTabModel.getTabAt(0)).thenReturn(regTab);
        Tab staleTab = prepareMockTab(mMockTab2, TAB_ID_2);
        when(mEmptyTabModel.index()).thenReturn(0);
        when(mEmptyTabModel.getTabAt(0)).thenReturn(staleTab);
        when(mTabModelSelector.getCurrentTabId()).thenReturn(TAB_ID_2);

        mIsVerticalTabsActiveSupplier.set(false);
        createCoordinator();
        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        LinearLayoutManager spyLayoutManager = addTabCardAndSpyLayoutManager(TAB_ID_1);

        clearInvocations(mTabModelSelector, mEmptyTabModel);
        mIsVerticalTabsActiveSupplier.set(true);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(spyLayoutManager).scrollToPositionWithOffset(eq(0), anyInt());
        verify(mTabModelSelector, never()).getCurrentTabId();
        verify(mEmptyTabModel, never()).getTabAt(anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testScrollActiveTabIntoView_UnpinActiveTab_IgnoresCurrentModel() {
        Tab unpinnedTab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(unpinnedTab.getIsPinned()).thenReturn(false);
        when(mTabModel.index()).thenReturn(0);
        when(mTabModel.getTabAt(0)).thenReturn(unpinnedTab);
        Tab staleTab = prepareMockTab(mMockTab2, TAB_ID_2);
        when(mEmptyTabModel.index()).thenReturn(0);
        when(mEmptyTabModel.getTabAt(0)).thenReturn(staleTab);
        when(mTabModelSelector.getCurrentTabId()).thenReturn(TAB_ID_2);

        mIsVerticalTabsActiveSupplier.set(true);
        createCoordinator();
        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        LinearLayoutManager spyLayoutManager = addTabCardAndSpyLayoutManager(TAB_ID_1);

        clearInvocations(mTabModelSelector, mEmptyTabModel);
        assertFalse(mTabModelObservers.isEmpty());
        for (TabModelObserver observer : mTabModelObservers) {
            observer.didChangePinState(unpinnedTab);
        }

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(spyLayoutManager).scrollToPositionWithOffset(eq(0), anyInt());
        verify(mTabModelSelector, never()).getCurrentTabId();
        verify(mEmptyTabModel, never()).getTabAt(anyInt());
    }

    @Test
    public void testGroupExpansion_DoesNotScroll() {
        TabGroupId groupId = TabGroupId.generateNew();
        Tab headerTab = prepareMockTab(mMockTab1, TAB_ID_1);
        Tab tab2 = prepareMockTab(mMockTab2, TAB_ID_2);
        Tab tab3 = prepareMockTab(mMockTab3, TAB_ID_3);
        setupMockTabGroup(groupId, List.of(headerTab, tab2, tab3));

        doAnswer(
                        invocation -> {
                            TabGroupId id = invocation.getArgument(0);
                            boolean collapsed = invocation.getArgument(1);
                            for (TabGroupObserver observer : mTabGroupObservers) {
                                observer.didChangeTabGroupCollapsed(
                                        id, collapsed, /* animate= */ false);
                            }
                            return null;
                        })
                .when(mTabModel)
                .setTabGroupCollapsed(eq(groupId), anyBoolean(), anyBoolean());
        when(mTabModel.getTabGroupCollapsed(groupId)).thenReturn(true);

        mIsVerticalTabsActiveSupplier.set(true);
        createCoordinator();
        mActivity.setContentView(mCoordinator.getView());

        View view = mCoordinator.getView();
        TabListRecyclerView recyclerView = view.findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recyclerView.getAdapter();
        assertNotNull(adapter);
        assertEquals(1, adapter.getModelList().size());

        LinearLayoutManager layoutManager = (LinearLayoutManager) recyclerView.getLayoutManager();
        recyclerView.setLayoutManager(null);
        assertNotNull(layoutManager);
        LinearLayoutManager spyLayoutManager = spy(layoutManager);
        recyclerView.setLayoutManager(spyLayoutManager);

        when(spyLayoutManager.findLastCompletelyVisibleItemPosition()).thenReturn(2);

        TabActionListener listener =
                adapter.getModelList().get(0).model.get(TabProperties.TAB_CLICK_LISTENER);
        assertNotNull(listener);
        listener.run(view, TAB_ID_1, /* triggeringMotion= */ null);

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabModel).setTabGroupCollapsed(eq(groupId), eq(false), anyBoolean());
        verify(spyLayoutManager, never()).scrollToPositionWithOffset(anyInt(), anyInt());
        verify(spyLayoutManager, never()).scrollToPosition(anyInt());
    }

    // =============================================================================================
    // Side-Rail Collapse & Hover Expand & Hover Card Tests
    // =============================================================================================

    @Test
    public void testCollapseListenerAndModelToggle() {
        createCoordinator();

        ViewGroup view = (ViewGroup) mCoordinator.getView();
        View collapseButton = view.findViewById(R.id.collapse_button);
        assertNotNull(collapseButton);
        assertEquals(View.VISIBLE, collapseButton.getVisibility());

        // Initially expanded.
        assertEquals(
                RailCollapseState.EXPANDED,
                mCoordinator
                        .getContainerModelForTesting()
                        .get(VerticalTabListProperties.COLLAPSE_STATE));
        assertEquals(
                VerticalPinnedTabListRecyclerView.DEFAULT_GRID_SPAN_COUNT,
                mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher("Android.VerticalTabs.RailCollapsed", true);

        // Click collapse.
        collapseButton.performClick();
        histogramWatcher.assertExpected();

        // Verify listener requested collapse, but model is NOT updated yet (deferred).
        verify(mMockRailStateChangeDelegate).handleUserRequestedStateChange();
        assertEquals(
                RailCollapseState.EXPANDED,
                mCoordinator
                        .getContainerModelForTesting()
                        .get(VerticalTabListProperties.COLLAPSE_STATE));

        // Apply the collapsed state manually (simulating the SideUiCoordinator transition flow).
        mCoordinator.setRailCollapseState(RailCollapseState.COLLAPSED);

        // Verify model is now updated.
        assertEquals(
                RailCollapseState.COLLAPSED,
                mCoordinator
                        .getContainerModelForTesting()
                        .get(VerticalTabListProperties.COLLAPSE_STATE));
        assertEquals(
                VerticalPinnedTabListRecyclerView.COLLAPSED_GRID_SPAN_COUNT,
                mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());

        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.RailCollapsed", false);

        // Click again to expand.
        collapseButton.performClick();
        histogramWatcher.assertExpected();

        // Verify listener requested expand, but model is still collapsed.
        verify(mMockRailStateChangeDelegate, times(2)).handleUserRequestedStateChange();
        assertEquals(
                RailCollapseState.COLLAPSED,
                mCoordinator
                        .getContainerModelForTesting()
                        .get(VerticalTabListProperties.COLLAPSE_STATE));

        // Apply the expanded state manually.
        mCoordinator.setRailCollapseState(RailCollapseState.EXPANDED);

        // Verify model is now expanded.
        assertEquals(
                RailCollapseState.EXPANDED,
                mCoordinator
                        .getContainerModelForTesting()
                        .get(VerticalTabListProperties.COLLAPSE_STATE));
        assertEquals(
                VerticalPinnedTabListRecyclerView.DEFAULT_GRID_SPAN_COUNT,
                mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());
    }

    @Test
    public void testSetCollapseButtonEnabled() {
        createCoordinator();

        View collapseButton = mCoordinator.getView().findViewById(R.id.collapse_button);
        assertTrue(
                mCoordinator
                        .getContainerModelForTesting()
                        .get(VerticalTabListProperties.IS_COLLAPSE_BUTTON_ENABLED));

        mCollapseController.setWindowWidthBoundary(WindowWidthBoundary.FORCED_COLLAPSED);

        assertFalse(
                mCoordinator
                        .getContainerModelForTesting()
                        .get(VerticalTabListProperties.IS_COLLAPSE_BUTTON_ENABLED));
        assertFalse(collapseButton.isEnabled());
        assertTrue(collapseButton.getAlpha() < 1.0f);

        // Attempting click when disabled should be ignored.
        collapseButton.performClick();
        verify(mMockRailStateChangeDelegate, never()).handleUserRequestedStateChange();

        mCollapseController.setWindowWidthBoundary(WindowWidthBoundary.FULLY_EXPANDABLE);

        assertTrue(
                mCoordinator
                        .getContainerModelForTesting()
                        .get(VerticalTabListProperties.IS_COLLAPSE_BUTTON_ENABLED));
        assertTrue(collapseButton.isEnabled());
        assertEquals(1.0f, collapseButton.getAlpha(), 0.01f);
    }

    @Test
    public void testExpandOrCollapseOnHover_DispatchesHoverEventsToController() {
        DeviceInfo.setIsDesktopForTesting(true);
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS, "expand_on_hover", true);
        createCoordinator();
        mCollapseController.toggleCollapseState();

        View containerView = mCoordinator.getView();
        containerView.layout(0, 0, 200, 500);

        // 1. Mouse hover inside -> requests EXPANDED_FOR_HOVERING.
        MotionEvent hoverEnter =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_HOVER_ENTER, 50f, 50f, 0);
        hoverEnter.setSource(InputDevice.SOURCE_MOUSE);
        containerView.dispatchGenericMotionEvent(hoverEnter);
        ShadowLooper.idleMainLooper(
                VerticalTabRailHoverController.HOVER_DEBOUNCE_MS, TimeUnit.MILLISECONDS);
        assertEquals(
                RailCollapseState.EXPANDED_FOR_HOVERING,
                mCollapseController.getEffectiveRailCollapseState());
        // The collapse toggle above already notified the delegate once.
        verify(mMockRailStateChangeDelegate, times(2)).handleUserRequestedStateChange();

        // 2. Mouse hover exit (outside container bounds) -> requests COLLAPSED.
        MotionEvent hoverExit =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_HOVER_EXIT, 500f, 50f, 0);
        hoverExit.setSource(InputDevice.SOURCE_MOUSE);
        containerView.dispatchGenericMotionEvent(hoverExit);
        assertEquals(
                RailCollapseState.COLLAPSED, mCollapseController.getEffectiveRailCollapseState());
        verify(mMockRailStateChangeDelegate, times(3)).handleUserRequestedStateChange();
    }

    @Test
    public void testExpandOrCollapseOnHover_IgnoresHoverOverCollapseButton() {
        DeviceInfo.setIsDesktopForTesting(true);
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS, "expand_on_hover", true);
        createCoordinator();
        mCollapseController.toggleCollapseState();
        clearInvocations(mMockRailStateChangeDelegate);

        View containerView = mCoordinator.getView();
        containerView.layout(0, 0, 200, 500);
        View collapseButton = containerView.findViewById(R.id.collapse_button);
        collapseButton.layout(0, 0, 200, 60);

        // Hovering the collapse button must not expand the rail, so that the click it is about to
        // receive stays a plain collapsed -> expanded transition.
        MotionEvent hoverEnterOnButton =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_HOVER_ENTER, 50f, 30f, 0);
        hoverEnterOnButton.setSource(InputDevice.SOURCE_MOUSE);
        containerView.dispatchGenericMotionEvent(hoverEnterOnButton);
        assertEquals(
                RailCollapseState.COLLAPSED, mCollapseController.getEffectiveRailCollapseState());
        verify(mMockRailStateChangeDelegate, never()).handleUserRequestedStateChange();

        // Moving off the button without leaving the rail expands it.
        MotionEvent hoverMoveOffButton =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_HOVER_MOVE, 50f, 300f, 0);
        hoverMoveOffButton.setSource(InputDevice.SOURCE_MOUSE);
        containerView.dispatchGenericMotionEvent(hoverMoveOffButton);
        ShadowLooper.idleMainLooper(
                VerticalTabRailHoverController.HOVER_DEBOUNCE_MS, TimeUnit.MILLISECONDS);
        assertEquals(
                RailCollapseState.EXPANDED_FOR_HOVERING,
                mCollapseController.getEffectiveRailCollapseState());
        verify(mMockRailStateChangeDelegate).handleUserRequestedStateChange();
    }

    @Test
    public void testHoverCard_TabClosed_HidesHoverCard() {
        Tab tab = prepareAndShowHoverCard(mMockTab1);

        // Notify tab model that tab will close
        for (TabModelObserver observer : mTabModelObservers) {
            observer.willCloseTabs(List.of(tab), /* isAllTabs= */ false, /* allowUndo= */ false);
        }
        verify(mTabHoverCardView).hide();
    }

    @Test
    public void testHoverCard_Deactivate_HidesHoverCard() {
        mIsVerticalTabsActiveSupplier.set(true);
        prepareAndShowHoverCard(mMockTab1);

        // Deactivating vertical tabs should hide the active hover card.
        mIsVerticalTabsActiveSupplier.set(false);
        verify(mTabHoverCardView).hide();
    }

    @Test
    public void testHoverCard_Scroll_HidesHoverCard() {
        prepareAndShowHoverCard(mMockTab1);

        // Dragging the recycler view during scroll should hide the active hover card.
        TabListRecyclerView mainRecyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        assertNotNull(mainRecyclerView);

        RecyclerView.OnScrollListener scrollListener = mCoordinator.getOnScrollListenerForTesting();
        assertNotNull(scrollListener);
        scrollListener.onScrollStateChanged(mainRecyclerView, RecyclerView.SCROLL_STATE_DRAGGING);
        verify(mTabHoverCardView).hide();
    }

    @Test
    public void testHoverCard_ContextMenu_HidesHoverCard() {
        Tab tab = prepareAndShowHoverCard(mMockTab1);

        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);
        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        assertNotNull(recyclerView);

        // Showing context menu should hide hover card view.
        mCoordinator.handleContextMenuInteractionForTesting(
                mActivity, recyclerView, /* localX= */ 100f, /* localY= */ 100f);

        verify(mTabHoverCardView).hide();

        // While context menu is showing, attempting to hover a tab should not show a hover card.
        when(mTabContextMenuCoordinator.isMenuShowing()).thenReturn(true);
        TabHoverListener hoverListener = mCoordinator.getTabHoverListenerForTesting();
        assertNotNull(hoverListener);
        hoverListener.onTabHoverStateChanged(tab.getId(), mMockChildView, /* isHovered= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabHoverCardView, never()).show(any(), anyFloat(), anyFloat());
    }

    @Test
    public void testHoverCard_DragStart_HidesHoverCard() {
        Tab tab = prepareAndShowHoverCard(mMockTab1);
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, tab.getId());

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> captor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce()).setDragHandlerDelegate(captor.capture());

        captor.getValue().handleDragStart(mCoordinator.getView(), 10f, 10f);

        verify(mTabHoverCardView).hide();
    }

    @Test
    public void testHoverCard_InListDragStart_HidesHoverCard() {
        prepareAndShowHoverCard(mMockTab1);

        VerticalTabListItemTouchHelperCallback callback =
                mCoordinator.getMainTouchHelperCallbackForTesting();
        assertNotNull(callback);
        Runnable onDragStartCallback = callback.getOnDragStartCallbackForTesting();
        assertNotNull(onDragStartCallback);
        onDragStartCallback.run();

        verify(mTabHoverCardView).hide();
        verify(mMockChildView).setHovered(false);
    }

    @Test
    public void testHoverCard_RailCollapse_HidesHoverCard() {
        prepareAndShowHoverCard(mMockTab1);

        mCoordinator.setRailCollapseState(RailCollapseState.COLLAPSED);

        verify(mTabHoverCardView).hide();
    }

    // =============================================================================================
    // Dynamically Balancing Pinned Tabs
    // =============================================================================================

    @Test
    public void testDynamicSpanCountOnWidthChange() {
        createCoordinator();
        int defaultSpanCount = mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount();
        assertEquals(VerticalPinnedTabListRecyclerView.DEFAULT_GRID_SPAN_COUNT, defaultSpanCount);

        // Simulate measuring container with a width that fits exactly 2 columns.
        View containerView = mCoordinator.getView();
        int testWidthPx =
                mMinPinnedTabWidth * 2
                        + mMinPinnedTabGap
                        + containerView.getPaddingStart()
                        + containerView.getPaddingEnd();
        containerView.measure(
                View.MeasureSpec.makeMeasureSpec(testWidthPx, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(1000, View.MeasureSpec.EXACTLY));
        containerView.layout(0, 0, testWidthPx, 1000);

        assertEquals(2, mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());

        // Verify collapse reduces span count to 1 even when dynamically measured.
        mCoordinator.setRailCollapseState(RailCollapseState.COLLAPSED);
        assertEquals(
                VerticalPinnedTabListRecyclerView.COLLAPSED_GRID_SPAN_COUNT,
                mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());

        // Verify expand restores dynamically calculated span count (2).
        mCoordinator.setRailCollapseState(RailCollapseState.EXPANDED);
        assertEquals(2, mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());

        // Verify narrow width (e.g. 90dp equivalent) allows 1 column when width only fits 1.
        int narrowWidthPx =
                mMinPinnedTabWidth
                        + containerView.getPaddingStart()
                        + containerView.getPaddingEnd();
        containerView.measure(
                View.MeasureSpec.makeMeasureSpec(narrowWidthPx, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(1000, View.MeasureSpec.EXACTLY));
        containerView.layout(0, 0, narrowWidthPx, 1000);
        assertEquals(1, mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());
    }

    @Test
    public void testDynamicSpanCountIgnoredWhenHidden() {
        createCoordinator();
        int defaultSpanCount = mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount();
        assertEquals(VerticalPinnedTabListRecyclerView.DEFAULT_GRID_SPAN_COUNT, defaultSpanCount);

        View containerView = mCoordinator.getView();
        containerView.setVisibility(View.GONE);

        // Simulate layout change while hidden with a width that would fit 2 columns.
        int testWidthPx =
                mMinPinnedTabWidth * 2
                        + mMinPinnedTabGap
                        + containerView.getPaddingStart()
                        + containerView.getPaddingEnd();
        containerView.measure(
                View.MeasureSpec.makeMeasureSpec(testWidthPx, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(1000, View.MeasureSpec.EXACTLY));
        containerView.layout(0, 0, testWidthPx, 1000);

        // Should remain at default span count because the container is hidden.
        assertEquals(
                VerticalPinnedTabListRecyclerView.DEFAULT_GRID_SPAN_COUNT,
                mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());
    }

    @Test
    public void testDynamicSpanCount_GridOptimizationWithPinnedTabs() {
        createCoordinator();

        View containerView = mCoordinator.getView();

        // Simulate width that fits exactly 5 columns: 5 * itemWidth + 4 * itemMargin + container
        // paddings.
        int widthFor5Cols =
                mMinPinnedTabWidth * 5
                        + mMinPinnedTabGap * 4
                        + containerView.getPaddingStart()
                        + containerView.getPaddingEnd();
        containerView.measure(
                View.MeasureSpec.makeMeasureSpec(widthFor5Cols, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(1000, View.MeasureSpec.EXACTLY));
        containerView.layout(0, 0, widthFor5Cols, 1000);

        TabListModel pinnedModelList = mCoordinator.getPinnedTabsModelListForTesting();

        // 0 pinned tabs -> returns maxFitSpans (5)
        assertEquals(5, mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());

        // Expected span counts for N pinned tabs from 1 to 11 when C_max = 5:
        // N = 1: R = 1, C = 1
        // N = 2: R = 1, C = 2
        // N = 3: R = 1, C = 3
        // N = 4: R = 1, C = 4
        // N = 5: R = 1, C = 5
        // N = 6: R = 2, C = 3 (3 + 3)
        // N = 7: R = 2, C = 4 (4 + 3)
        // N = 8: R = 2, C = 4 (4 + 4)
        // N = 9: R = 2, C = 5 (5 + 4)
        // N = 10: R = 2, C = 5 (5 + 5)
        // N = 11: R = 3, C = 4 (4 + 4 + 3)
        int[] expectedSpans = {1, 2, 3, 4, 5, 3, 4, 4, 5, 5, 4};

        for (int i = 0; i < expectedSpans.length; i++) {
            pinnedModelList.add(
                    new MVCListAdapter.ListItem(UiType.PINNED_TAB, createTabPropertyModel()));
            assertEquals(
                    "Span count mismatch for " + (i + 1) + " pinned tab(s)",
                    expectedSpans[i],
                    mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());
        }

        // Test removing tabs back down to 1 tab
        for (int i = expectedSpans.length - 1; i >= 1; i--) {
            pinnedModelList.removeAt(i);
            assertEquals(
                    "Span count mismatch after removal to " + i + " pinned tab(s)",
                    expectedSpans[i - 1],
                    mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());
        }
    }

    @Test
    public void testDynamicSpanCount_WideContainer_CappedAtMaxSpan() {
        createCoordinator();

        View containerView = mCoordinator.getView();

        // Container width that can fit 7 columns physically.
        int widthFor7Cols =
                mMinPinnedTabWidth * 7
                        + mMinPinnedTabGap * 6
                        + containerView.getPaddingStart()
                        + containerView.getPaddingEnd();
        containerView.measure(
                View.MeasureSpec.makeMeasureSpec(widthFor7Cols, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(1000, View.MeasureSpec.EXACTLY));
        containerView.layout(0, 0, widthFor7Cols, 1000);

        TabListModel pinnedModelList = mCoordinator.getPinnedTabsModelListForTesting();

        // 0 pinned tabs -> capped at MAX_SINGLE_ROW_SPAN_COUNT = 5
        assertEquals(5, mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());

        // Add up to 10 pinned tabs and verify span count never exceeds 5.
        for (int i = 1; i <= 10; i++) {
            pinnedModelList.add(
                    new MVCListAdapter.ListItem(UiType.PINNED_TAB, createTabPropertyModel()));
            int spanCount = mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount();
            assertTrue(
                    "Span count (" + spanCount + ") for " + i + " tabs should be <= 5",
                    spanCount <= 5);
        }
    }

    @Test
    public void testDynamicSpanCount_NarrowContainer_TwoColumnCap() {
        createCoordinator();

        View containerView = mCoordinator.getView();

        // Container width that fits exactly 2 columns (e.g. 92dp).
        int widthFor2Cols =
                mMinPinnedTabWidth * 2
                        + mMinPinnedTabGap
                        + containerView.getPaddingStart()
                        + containerView.getPaddingEnd();
        containerView.measure(
                View.MeasureSpec.makeMeasureSpec(widthFor2Cols, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(1000, View.MeasureSpec.EXACTLY));
        containerView.layout(0, 0, widthFor2Cols, 1000);

        TabListModel pinnedModelList = mCoordinator.getPinnedTabsModelListForTesting();

        // 0 pinned tabs -> returns maxFitSpans = 2
        assertEquals(2, mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());

        // N=1 -> 1, N=2 -> 2, N=3 -> 2, N=4 -> 2, N=5 -> 2
        int[] expectedSpans = {1, 2, 2, 2, 2};
        for (int i = 0; i < expectedSpans.length; i++) {
            pinnedModelList.add(
                    new MVCListAdapter.ListItem(UiType.PINNED_TAB, createTabPropertyModel()));
            assertEquals(
                    "Span count mismatch for " + (i + 1) + " pinned tab(s)",
                    expectedSpans[i],
                    mCoordinator.getPinnedLayoutManagerForTesting().getSpanCount());
        }
    }

    @Test
    public void testPinnedTabs_ItemMoved_InvalidatesItemDecorations() {
        createCoordinator();
        VerticalPinnedTabListRecyclerView pinnedRecyclerView =
                mCoordinator.getView().findViewById(R.id.pinned_tabs_recycler_view);
        pinnedRecyclerView.setItemAnimator(null);

        AtomicInteger offsetCalls = new AtomicInteger();
        pinnedRecyclerView.addItemDecoration(
                new RecyclerView.ItemDecoration() {
                    @Override
                    public void getItemOffsets(
                            Rect outRect,
                            View view,
                            RecyclerView parent,
                            RecyclerView.State state) {
                        offsetCalls.incrementAndGet();
                    }
                });

        TabListModel pinnedTabsModelList = mCoordinator.getPinnedTabsModelListForTesting();
        PropertyModel model0 = createTabPropertyModel();
        model0.set(TabProperties.RAIL_COLLAPSE_STATE, RailCollapseState.EXPANDED);
        PropertyModel model1 = createTabPropertyModel();
        model1.set(TabProperties.RAIL_COLLAPSE_STATE, RailCollapseState.EXPANDED);
        pinnedTabsModelList.add(new MVCListAdapter.ListItem(UiType.PINNED_TAB, model0));
        pinnedTabsModelList.add(new MVCListAdapter.ListItem(UiType.PINNED_TAB, model1));

        layOutRecyclerView(pinnedRecyclerView, /* width= */ 300, /* height= */ 100);
        assertTrue(offsetCalls.get() > 0);

        offsetCalls.set(0);
        pinnedTabsModelList.moveItem(0, 1);
        assertTrue(pinnedRecyclerView.isLayoutRequested());
        layOutRecyclerView(pinnedRecyclerView, /* width= */ 300, /* height= */ 100);
        assertTrue(offsetCalls.get() > 0);
    }

    // =============================================================================================
    // Drag-and-Drop & Drag-Out Tests
    // =============================================================================================

    @Test
    public void testSingleTabDragOut_InvalidOrNullTab() {
        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, Tab.INVALID_TAB_ID);

        // Invalid tab ID should return early.
        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);
        verify(mTabSwitcherDragHandler, never()).startTabDragAction(any(), any(), any(), any());

        // Valid tab ID but null tab returned from tabModel.
        model.set(TabProperties.TAB_ID, NON_EXISTENT_TAB_ID);
        when(mTabModel.getTabById(NON_EXISTENT_TAB_ID)).thenReturn(null);
        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);
        verify(mTabSwitcherDragHandler, never()).startTabDragAction(any(), any(), any(), any());
    }

    @Test
    public void testSingleTabDragOut_LastTabInGroupBlocked() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        when(tab1.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab1);
        when(mTabModel.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(1);

        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);

        // Dragging out the last tab in a group (group tab count == 1) is blocked.
        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);
        verify(mTabSwitcherDragHandler, never()).startTabDragAction(any(), any(), any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testSingleTabDragOut_LastTabInGroupBlocked_IgnoresCurrentModel() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        when(tab1.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab1);
        when(mTabModel.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(1);
        Tab staleTab = prepareMockTab(mMockTab2, TAB_ID_2);
        when(mEmptyTabModel.getTabById(TAB_ID_1)).thenReturn(staleTab);
        when(mEmptyTabModel.getTabCountForGroup(any())).thenReturn(2);

        createCoordinator();
        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);
        verify(mTabSwitcherDragHandler, never()).startTabDragAction(any(), any(), any(), any());
    }

    @Test
    public void testSingleTabDragOut_Success() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab1);

        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);
        verify(mTabSwitcherDragHandler).startTabDragAction(any(), eq(tab1), any(), any());
    }

    @Test
    public void testGroupHeaderDragOut_AllTabsInWindow() {
        TabGroupId tabGroupId = TabGroupId.generateNew();
        setupMockTabGroup(tabGroupId, List.of(prepareMockTab(mMockTab1, TAB_ID_1)));
        when(mTabModel.getCount()).thenReturn(1);

        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_GROUP_HEADER_ID, tabGroupId);

        // When group contains all tabs in window (1 == 1), drag out is delegated to
        // TabSwitcherDragHandler to support multi-window drag.
        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);
        verify(mTabSwitcherDragHandler).startGroupDragAction(any(), eq(tabGroupId), any(), any());
    }

    @Test
    public void testGroupHeaderDragOut_Success() {
        TabGroupId tabGroupId = TabGroupId.generateNew();
        setupMockTabGroup(tabGroupId, List.of(prepareMockTab(mMockTab1, TAB_ID_1)));
        when(mTabModel.getCount()).thenReturn(2);

        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_GROUP_HEADER_ID, tabGroupId);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);
        verify(mTabSwitcherDragHandler).startGroupDragAction(any(), eq(tabGroupId), any(), any());
    }

    @Test
    public void testPinnedTabDragOut_MovesToEndOfPinnedTabs() {
        prepareMockPinnedTab(mMockTab1, TAB_ID_1, 0);
        prepareMockPinnedTab(mMockTab2, TAB_ID_2, 1);
        prepareMockPinnedTab(mMockTab3, TAB_ID_3, 2);
        when(mTabModel.getCount()).thenReturn(3);
        when(mTabModel.getPinnedTabsCount()).thenReturn(3);

        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, true);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());

        delegateCaptor.getValue().handleDragStart(mCoordinator.getView(), 0f, 0f);
        verify(mTabModel).moveTab(TAB_ID_1, 2);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testPinnedTabDragOut_MovesToEndOfPinnedTabs_IgnoresCurrentModel() {
        prepareMockPinnedTab(mMockTab1, TAB_ID_1, 0);
        prepareMockPinnedTab(mMockTab2, TAB_ID_2, 1);
        prepareMockPinnedTab(mMockTab3, TAB_ID_3, 2);
        setupMockTabModelWithTabs(List.of(mMockTab1, mMockTab2, mMockTab3), 0);
        when(mTabModel.getPinnedTabsCount()).thenReturn(3);

        createCoordinator();
        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, true);

        getPinnedOnDragOutListener()
                .onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);
        verify(mTabSwitcherDragHandler).startTabDragAction(any(), eq(mMockTab1), any(), any());

        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(mDragHandlerDelegateCaptor.capture());

        DragHandlerDelegate delegate = mDragHandlerDelegateCaptor.getValue();
        delegate.handleDragStart(mCoordinator.getView(), 0f, 0f);
        verify(mTabModel).setIndex(1, TabSelectionType.FROM_DRAG);
        verify(mTabModel).moveTab(TAB_ID_1, 2);
        verify(mEmptyTabModel, never()).setIndex(anyInt(), anyInt());
        verify(mEmptyTabModel, never()).moveTab(anyInt(), anyInt());

        delegate.handleExternalDragEnd(
                mCoordinator.getView(), 0f, 0f, /* isOSNewWindowDrop= */ false);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_DRAG);
    }

    @Test
    public void testPinnedTabDragOut_LastPinnedTab_DoesNotMove() {
        prepareMockPinnedTab(mMockTab1, TAB_ID_1, 0);
        prepareMockPinnedTab(mMockTab2, TAB_ID_2, 1);
        prepareMockPinnedTab(mMockTab3, TAB_ID_3, 2);
        when(mTabModel.getCount()).thenReturn(3);
        when(mTabModel.getPinnedTabsCount()).thenReturn(3);

        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_3);
        model.set(TabProperties.IS_PINNED, true);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());

        delegateCaptor.getValue().handleDragStart(mCoordinator.getView(), 0f, 0f);
        verify(mTabModel, never()).moveTab(anyInt(), anyInt());
    }

    @Test
    public void testPinnedTabDragOut_SinglePinnedTab_DoesNotMove() {
        prepareMockPinnedTab(mMockTab1, TAB_ID_1, 0);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getPinnedTabsCount()).thenReturn(1);

        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, true);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());

        delegateCaptor.getValue().handleDragStart(mCoordinator.getView(), 0f, 0f);
        verify(mTabModel, never()).moveTab(anyInt(), anyInt());
    }

    @Test
    public void testSinglePinnedTabDrag_SetsMinHeight() {
        prepareMockPinnedTab(mMockTab1, TAB_ID_1, 0);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getPinnedTabsCount()).thenReturn(1);

        createCoordinator();
        layOutLists(/* mainHeight= */ 300, /* pinnedHeight= */ 100);
        View container = mCoordinator.getView();
        TabListRecyclerView pinnedRecyclerView =
                container.findViewById(R.id.pinned_tabs_recycler_view);
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, true);

        getPinnedOnDragOutListener()
                .onDragOut(
                        createAttachedViewHolder(pinnedRecyclerView, UiType.PINNED_TAB, model),
                        /* dX= */ 100f,
                        /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();

        int expectedMinHeight =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.pinned_tab_strip_item_favicon_height);

        // Starts inside the pinned grid: min height is not set.
        delegate.handleDragStart(pinnedRecyclerView, 50f, 50f);
        assertEquals(0, pinnedRecyclerView.getMinimumHeight());

        // Moves outside the pinned grid (over main list): sets min height.
        delegate.handleDragLocation(pinnedRecyclerView, 50f, 150f);
        assertEquals(expectedMinHeight, pinnedRecyclerView.getMinimumHeight());

        // Re-enters pinned grid: clears min height.
        delegate.handleDragLocation(pinnedRecyclerView, 50f, 50f);
        assertEquals(0, pinnedRecyclerView.getMinimumHeight());

        // Exits pinned grid again: sets min height.
        delegate.handleDragLocation(pinnedRecyclerView, 50f, 150f);
        assertEquals(expectedMinHeight, pinnedRecyclerView.getMinimumHeight());
        // External drag end: clears min height.
        delegate.handleExternalDragEnd(
                pinnedRecyclerView, 50f, 150f, /* isOSNewWindowDrop= */ true);
        assertEquals(0, pinnedRecyclerView.getMinimumHeight());
    }

    @Test
    public void testSingleRegularTabDrag_SetsMinHeight() {
        prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getPinnedTabsCount()).thenReturn(0);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(mMockTab1);

        createCoordinator();
        layOutLists(/* mainHeight= */ 300, /* pinnedHeight= */ 100);
        View container = mCoordinator.getView();
        TabListRecyclerView mainRecyclerView = container.findViewById(R.id.tab_list_recycler_view);
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, false);

        getOnDragOutListener()
                .onDragOut(
                        createAttachedViewHolder(mainRecyclerView, UiType.TAB, model),
                        /* dX= */ 100f,
                        /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();

        int expectedMinHeight =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.pinned_tab_strip_item_favicon_height);

        // Starts inside the main list: min height is not set.
        delegate.handleDragStart(mainRecyclerView, 50f, 150f);
        assertEquals(0, mainRecyclerView.getMinimumHeight());

        // Moves outside main list (over pinned grid): sets min height.
        delegate.handleDragLocation(mainRecyclerView, 50f, -50f);
        assertEquals(expectedMinHeight, mainRecyclerView.getMinimumHeight());

        // Re-enters main list: clears min height.
        delegate.handleDragLocation(mainRecyclerView, 50f, 150f);
        assertEquals(0, mainRecyclerView.getMinimumHeight());

        // Exits main list again: sets min height.
        delegate.handleDragLocation(mainRecyclerView, 50f, -50f);
        assertEquals(expectedMinHeight, mainRecyclerView.getMinimumHeight());
        // External drag end: clears min height.
        delegate.handleExternalDragEnd(mainRecyclerView, 50f, -50f, /* isOSNewWindowDrop= */ true);
        assertEquals(0, mainRecyclerView.getMinimumHeight());
    }

    @Test
    public void testOriginatingDrag_RegionTransitionsDrivenByLocationAndContainerExit() {
        prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getPinnedTabsCount()).thenReturn(0);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(mMockTab1);

        createCoordinator();
        layOutLists(/* mainHeight= */ 300, /* pinnedHeight= */ 100);
        View container = mCoordinator.getView();
        TabListRecyclerView mainRecyclerView = container.findViewById(R.id.tab_list_recycler_view);
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, false);

        getOnDragOutListener()
                .onDragOut(
                        createAttachedViewHolder(mainRecyclerView, UiType.TAB, model),
                        /* dX= */ 100f,
                        /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();
        int expectedMinHeight =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.pinned_tab_strip_item_favicon_height);

        // 1. Drag starts inside mainRecyclerView (y=150 in container space, mapped to y=50 in
        // list):
        // Remains in State.INSIDE, shadow stays hidden, min height is not set.
        clearInvocations(mTabSwitcherDragHandler);
        delegate.handleDragStart(container, 50f, 150f);
        verify(mTabSwitcherDragHandler).showDragShadow(eq(mainRecyclerView), eq(false));
        assertEquals(0, mainRecyclerView.getMinimumHeight());

        // 2. Pointer moves over rail margin / newTabButton (y=450 in container space):
        // Main-list drag stays in State.INSIDE, shadow remains hidden, min height not set.
        clearInvocations(mTabSwitcherDragHandler);
        delegate.handleDragLocation(container, 50f, 450f);
        verify(mTabSwitcherDragHandler, never()).showDragShadow(any(), anyBoolean());
        assertEquals(0, mainRecyclerView.getMinimumHeight());

        // 3. Pointer moves over pinnedRecyclerView (y=50 in container space):
        // Transitions INSIDE -> OUTSIDE. Shadow is shown, min height is set.
        clearInvocations(mTabSwitcherDragHandler);
        delegate.handleDragLocation(container, 50f, 50f);
        verify(mTabSwitcherDragHandler).showDragShadow(eq(mainRecyclerView), eq(true));
        assertEquals(expectedMinHeight, mainRecyclerView.getMinimumHeight());

        // 4. Pointer re-enters mainRecyclerView (y=150 in container space):
        // Transitions OUTSIDE -> INSIDE. Shadow is hidden, min height is cleared.
        clearInvocations(mTabSwitcherDragHandler);
        delegate.handleDragLocation(container, 50f, 150f);
        verify(mTabSwitcherDragHandler).showDragShadow(eq(mainRecyclerView), eq(false));
        assertEquals(0, mainRecyclerView.getMinimumHeight());

        // 5. Container exit event delivered:
        // Transitions INSIDE -> OUTSIDE. Shadow is shown, min height is set.
        clearInvocations(mTabSwitcherDragHandler);
        delegate.handleDragExit(container);
        verify(mTabSwitcherDragHandler).showDragShadow(eq(mainRecyclerView), eq(true));
        assertEquals(expectedMinHeight, mainRecyclerView.getMinimumHeight());
    }

    @Test
    public void testOriginatingDrag_DuplicateDragStart_IsIdempotent() {
        prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getPinnedTabsCount()).thenReturn(0);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(mMockTab1);

        createCoordinator();
        layOutLists(/* mainHeight= */ 300, /* pinnedHeight= */ 100);
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, false);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();

        View container = mCoordinator.getView();
        TabListRecyclerView mainRecyclerView = container.findViewById(R.id.tab_list_recycler_view);

        clearInvocations(mTabSwitcherDragHandler);
        assertTrue(delegate.handleDragStart(container, 50f, 150f));
        verify(mTabSwitcherDragHandler, times(1)).showDragShadow(eq(mainRecyclerView), eq(false));

        // Duplicate ACTION_DRAG_STARTED delivered by another view in the window.
        clearInvocations(mTabSwitcherDragHandler);
        assertTrue(delegate.handleDragStart(mainRecyclerView, 50f, 50f));
        verify(mTabSwitcherDragHandler, never()).showDragShadow(any(), anyBoolean());
    }

    @Test
    public void testMultiTabDrag_DoesNotSetMinHeight() {
        prepareMockPinnedTab(mMockTab1, TAB_ID_1, 0);
        prepareMockPinnedTab(mMockTab2, TAB_ID_2, 1);
        when(mTabModel.getCount()).thenReturn(2);
        when(mTabModel.getPinnedTabsCount()).thenReturn(2);

        createCoordinator();
        layOutLists(/* mainHeight= */ 300, /* pinnedHeight= */ 100);
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, true);

        View container = mCoordinator.getView();
        TabListRecyclerView pinnedRecyclerView =
                container.findViewById(R.id.pinned_tabs_recycler_view);
        SimpleRecyclerViewAdapter pinnedAdapter =
                (SimpleRecyclerViewAdapter) pinnedRecyclerView.getAdapter();
        pinnedAdapter.getModelList().add(new MVCListAdapter.ListItem(UiType.TAB, model));
        pinnedAdapter
                .getModelList()
                .add(new MVCListAdapter.ListItem(UiType.TAB, createTabPropertyModel()));

        getPinnedOnDragOutListener()
                .onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();

        delegate.handleDragStart(pinnedRecyclerView, 50f, 150f);
        assertEquals(0, pinnedRecyclerView.getMinimumHeight());

        PropertyModel regModel = createTabPropertyModel();
        regModel.set(TabProperties.TAB_ID, TAB_ID_1);
        regModel.set(TabProperties.IS_PINNED, false);

        TabListRecyclerView mainRecyclerView = container.findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter mainAdapter =
                (SimpleRecyclerViewAdapter) mainRecyclerView.getAdapter();
        mainAdapter.getModelList().add(new MVCListAdapter.ListItem(UiType.TAB, regModel));
        mainAdapter
                .getModelList()
                .add(new MVCListAdapter.ListItem(UiType.TAB, createTabPropertyModel()));

        getOnDragOutListener().onDragOut(createViewHolder(regModel), /* dX= */ 100f, /* dY= */ 50f);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate regDelegate = delegateCaptor.getValue();

        regDelegate.handleDragStart(mainRecyclerView, 50f, -50f);
        assertEquals(0, mainRecyclerView.getMinimumHeight());
    }

    @Test
    public void testRequestKeyboardFocus_WithPinnedTabs() {
        Tab pinnedTab = prepareMockTab(mMockTab1, PINNED_TAB_ID);
        when(pinnedTab.getIsPinned()).thenReturn(true);
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(pinnedTab));
        when(mTabModel.iterator()).thenReturn(List.of(pinnedTab).iterator());
        when(mTabModel.getTabById(PINNED_TAB_ID)).thenReturn(pinnedTab);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getTabAt(0)).thenReturn(pinnedTab);

        createCoordinator();
        View containerView = mCoordinator.getView();
        containerView.measure(
                View.MeasureSpec.makeMeasureSpec(TEST_CONTAINER_WIDTH_PX, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(
                        TEST_CONTAINER_HEIGHT_PX, View.MeasureSpec.EXACTLY));
        containerView.layout(0, 0, TEST_CONTAINER_WIDTH_PX, TEST_CONTAINER_HEIGHT_PX);

        mCoordinator.requestKeyboardFocus();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        RecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.pinned_tabs_recycler_view);
        RecyclerView.ViewHolder holder = recyclerView.findViewHolderForAdapterPosition(0);
        assertNotNull(holder);
        assertEquals(holder.itemView, mCoordinator.getView().findFocus());
    }

    @Test
    public void testRequestKeyboardFocus_WithUnpinnedTabs() {
        Tab unpinnedTab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(unpinnedTab));
        when(mTabModel.iterator()).thenReturn(List.of(unpinnedTab).iterator());
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(unpinnedTab);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getTabAt(0)).thenReturn(unpinnedTab);

        createCoordinator();
        View containerView = mCoordinator.getView();
        containerView.measure(
                View.MeasureSpec.makeMeasureSpec(TEST_CONTAINER_WIDTH_PX, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(
                        TEST_CONTAINER_HEIGHT_PX, View.MeasureSpec.EXACTLY));
        containerView.layout(0, 0, TEST_CONTAINER_WIDTH_PX, TEST_CONTAINER_HEIGHT_PX);

        mCoordinator.requestKeyboardFocus();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        RecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        RecyclerView.ViewHolder holder = recyclerView.findViewHolderForAdapterPosition(0);
        assertNotNull(holder);
        assertEquals(holder.itemView, mCoordinator.getView().findFocus());
    }

    @Test
    public void testRequestKeyboardFocus_EmptyList_FallsBackToCollapseButton() {
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of());
        when(mTabModel.iterator()).thenReturn(Collections.emptyIterator());
        when(mTabModel.getCount()).thenReturn(0);

        createCoordinator();
        View containerView = mCoordinator.getView();
        containerView.measure(
                View.MeasureSpec.makeMeasureSpec(TEST_CONTAINER_WIDTH_PX, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(
                        TEST_CONTAINER_HEIGHT_PX, View.MeasureSpec.EXACTLY));
        containerView.layout(0, 0, TEST_CONTAINER_WIDTH_PX, TEST_CONTAINER_HEIGHT_PX);

        View collapseButton = mCoordinator.getView().findViewById(R.id.collapse_button);
        assertNotNull(collapseButton);

        mCoordinator.requestKeyboardFocus();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertTrue(collapseButton.isFocused());
    }

    @Test
    public void testOpenKeyboardFocusedContextMenu_WithFocusedUnpinnedTab() {
        Tab unpinnedTab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(unpinnedTab));
        when(mTabModel.iterator()).thenReturn(List.of(unpinnedTab).iterator());
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(unpinnedTab);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getTabAt(0)).thenReturn(unpinnedTab);

        assertContextMenuOpenedForFocusedTab(TAB_ID_1);
    }

    @Test
    public void testOpenKeyboardFocusedContextMenu_WithFocusedPinnedTab() {
        prepareMockPinnedTab(mMockTab1, PINNED_TAB_ID, 0);
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(mMockTab1));
        when(mTabModel.iterator()).thenReturn(List.of(mMockTab1).iterator());
        when(mTabModel.getCount()).thenReturn(1);

        assertContextMenuOpenedForFocusedTab(PINNED_TAB_ID);
    }

    @Test
    public void testOpenKeyboardFocusedContextMenu_WithFocusedTabGroupHeader() {
        TabGroupId tabGroupId = TabGroupId.generateNew();
        Tab unpinnedTab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(unpinnedTab.getTabGroupId()).thenReturn(tabGroupId);
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(unpinnedTab));
        when(mTabModel.iterator()).thenReturn(List.of(unpinnedTab).iterator());
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(unpinnedTab);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getTabAt(0)).thenReturn(unpinnedTab);
        when(mTabModel.containsTabGroup(tabGroupId)).thenReturn(true);
        when(mTabModel.getTabsInGroup(tabGroupId)).thenReturn(List.of(unpinnedTab));

        createCoordinator();

        RecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recyclerView.getAdapter();
        PropertyModel groupPropertyModel = new PropertyModel(TabProperties.ALL_KEYS_VERTICAL_TAB);
        groupPropertyModel.set(TabProperties.TAB_GROUP_HEADER_ID, tabGroupId);
        adapter.getModelList()
                .add(0, new MVCListAdapter.ListItem(UiType.TAB_GROUP, groupPropertyModel));
        measureAndLayoutContainer();

        mCoordinator.requestKeyboardFocus();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        mCoordinator.setTabGroupContextMenuCoordinatorForTesting(mTabGroupContextMenuCoordinator);
        assertTrue(mCoordinator.openKeyboardFocusedContextMenu());

        ArgumentCaptor<RectProvider> rectCaptor = ArgumentCaptor.forClass(RectProvider.class);
        verify(mTabGroupContextMenuCoordinator).showMenu(rectCaptor.capture(), eq(tabGroupId));
        assertNotNull(rectCaptor.getValue());
    }

    @Test
    public void testOpenKeyboardFocusedContextMenu_WithFocusedNewTabButton() {
        createCoordinator();
        measureAndLayoutContainer();

        View newTabButton = mCoordinator.getView().findViewById(R.id.new_tab_button);
        assertNotNull(newTabButton);
        newTabButton.setFocusableInTouchMode(true);
        assertTrue(newTabButton.requestFocus());

        mCoordinator.setTabStripContextMenuCoordinatorForTesting(mTabStripContextMenuCoordinator);
        assertTrue(mCoordinator.openKeyboardFocusedContextMenu());

        ArgumentCaptor<RectProvider> rectCaptor = ArgumentCaptor.forClass(RectProvider.class);
        verify(mTabStripContextMenuCoordinator)
                .showMenu(rectCaptor.capture(), eq(false), eq(mActivity));
        assertNotNull(rectCaptor.getValue());
    }

    @Test
    public void testOpenKeyboardFocusedContextMenu_NoFocus_ReturnsFalse() {
        createCoordinator();
        assertFalse(mCoordinator.openKeyboardFocusedContextMenu());
    }

    private void assertContextMenuOpenedForFocusedTab(int expectedTabId) {
        createCoordinator();
        measureAndLayoutContainer();

        mCoordinator.requestKeyboardFocus();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);
        assertTrue(mCoordinator.openKeyboardFocusedContextMenu());

        ArgumentCaptor<RectProvider> rectCaptor = ArgumentCaptor.forClass(RectProvider.class);
        ArgumentCaptor<AnchorInfo> anchorCaptor = ArgumentCaptor.forClass(AnchorInfo.class);
        verify(mTabContextMenuCoordinator).showMenu(rectCaptor.capture(), anchorCaptor.capture());
        assertEquals(expectedTabId, anchorCaptor.getValue().getAnchorTabId());
        assertNotNull(rectCaptor.getValue());
    }

    private void measureAndLayoutContainer() {
        View containerView = mCoordinator.getView();
        containerView.measure(
                View.MeasureSpec.makeMeasureSpec(TEST_CONTAINER_WIDTH_PX, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(
                        TEST_CONTAINER_HEIGHT_PX, View.MeasureSpec.EXACTLY));
        containerView.layout(0, 0, TEST_CONTAINER_WIDTH_PX, TEST_CONTAINER_HEIGHT_PX);
    }

    @Test
    public void testKeyboardHandler_InitializedAndRegisteredOnContainer() {
        createCoordinator();
        assertNotNull(mCoordinator.getKeyboardHandlerForTesting());

        KeyEvent event = new KeyEvent(0, 0, KeyEvent.ACTION_UP, KeyEvent.KEYCODE_DPAD_UP, 0, 0);
        assertFalse(mCoordinator.getView().dispatchKeyEvent(event));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testKeyboardHandler_SharesDataProvider() {
        createCoordinator();
        VerticalTabListItemTouchHelperCallback mainCallback =
                mCoordinator.getMainTouchHelperCallbackForTesting();
        VerticalTabKeyboardHandler keyboardHandler = mCoordinator.getKeyboardHandlerForTesting();
        assertNotNull(mainCallback);
        assertNotNull(keyboardHandler.getDataProviderForTesting());
        assertSame(
                mainCallback.getDataProviderForTesting(),
                keyboardHandler.getDataProviderForTesting());
    }

    @Test
    public void testNonOriginatingDrag_ShadowTogglesOnEnterAndExit() {
        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        delegate.handleDragEnter(mCoordinator.getView());
        verify(mTabSwitcherDragHandler).showDragShadow(eq(mCoordinator.getView()), eq(false));

        delegate.handleDragExit(mCoordinator.getView());
        verify(mTabSwitcherDragHandler).showDragShadow(eq(mCoordinator.getView()), eq(true));
    }

    @Test
    public void testNonOriginatingDrag_InitializesDelegateAtStartup() {
        createCoordinator();
        verify(mTabSwitcherDragHandler, times(1))
                .setDragHandlerDelegate(any(TabSwitcherDragHandler.DragHandlerDelegate.class));
    }

    @Test
    public void
            testNonOriginatingDrag_OriginatingWindow_DoesNotToggleShadowInNonOriginatingDelegate() {
        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(true);

        delegate.handleDragEnter(mCoordinator.getView());
        verify(mTabSwitcherDragHandler, never()).showDragShadow(any(), anyBoolean());

        delegate.handleDragExit(mCoordinator.getView());
        verify(mTabSwitcherDragHandler, never()).showDragShadow(any(), anyBoolean());
    }

    @Test
    public void testNonOriginatingDrag_IncognitoMismatch_Rejected() {
        // Create coordinator with real TabSwitcherDragHandler instances.
        VerticalTabListCoordinator.setTabSwitcherDragHandlerSupplierForTesting(null);
        when(mTabModel.isIncognitoBranded()).thenReturn(false);

        createCoordinatorWithoutMockDragHandlers();

        // Dragged item is incognito.
        when(mIncognitoTab.isIncognitoBranded()).thenReturn(true);
        ChromeDropDataAndroid dropData =
                new ChromeTabDropDataAndroid.Builder().withTab(mIncognitoTab).build();
        Token token = DragDropGlobalState.store(1, dropData, null);
        TabDragHandlerBase.setDragTokenForTesting(token);

        ClipDescription clipDescription =
                new ClipDescription("tab", new String[] {MimeTypeUtils.CHROME_MIMETYPE_TAB});
        DragEvent dragEvent =
                DragEventBuilder.newBuilder()
                        .setAction(DragEvent.ACTION_DRAG_STARTED)
                        .setClipDescription(clipDescription)
                        .build();

        assertFalse(
                "Non-originating window must reject drag on incognito mismatch.",
                mCoordinator.getView().dispatchDragEvent(dragEvent));

        DragDropGlobalState.clear(token);
    }

    @Test
    public void testNonOriginatingDrag_IncognitoMatch_Accepted() {
        // Create coordinator with real TabSwitcherDragHandler instances.
        VerticalTabListCoordinator.setTabSwitcherDragHandlerSupplierForTesting(null);
        when(mTabModel.isIncognitoBranded()).thenReturn(false);

        createCoordinatorWithoutMockDragHandlers();

        // Dragged item is regular (non-incognito).
        when(mMockTab1.isIncognitoBranded()).thenReturn(false);
        ChromeDropDataAndroid dropData =
                new ChromeTabDropDataAndroid.Builder().withTab(mMockTab1).build();
        Token token = DragDropGlobalState.store(1, dropData, null);
        TabDragHandlerBase.setDragTokenForTesting(token);

        ClipDescription clipDescription =
                new ClipDescription("tab", new String[] {MimeTypeUtils.CHROME_MIMETYPE_TAB});
        DragEvent dragEvent =
                DragEventBuilder.newBuilder()
                        .setAction(DragEvent.ACTION_DRAG_STARTED)
                        .setClipDescription(clipDescription)
                        .setX(10f)
                        .setY(20f)
                        .build();

        assertTrue(
                "Non-originating window must accept drag when incognito matches.",
                mCoordinator.getView().dispatchDragEvent(dragEvent));

        DragDropGlobalState.clear(token);
    }

    @Test
    public void testSingleTabDragOut_StartDragFailure_RestoresDelegate() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab1);
        when(mTabModel.isTabInTabGroup(tab1)).thenReturn(false);

        createCoordinator();
        when(mTabSwitcherDragHandler.startTabDragAction(any(), any(), any(), any()))
                .thenReturn(false);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);
        verify(mTabSwitcherDragHandler).startTabDragAction(any(), eq(tab1), any(), any());

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> restoredCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(restoredCaptor.capture());
        assertEquals(
                "Non-originating delegate must be restored on tab drag start failure.",
                nonOriginatingDelegate,
                restoredCaptor.getValue());
    }

    @Test
    public void testGroupHeaderDragOut_StartDragFailure_RestoresDelegate() {
        TabGroupId tabGroupId = TabGroupId.generateNew();
        setupMockTabGroup(tabGroupId, List.of(prepareMockTab(mMockTab1, TAB_ID_1)));
        when(mTabModel.getCount()).thenReturn(2);

        createCoordinator();
        when(mTabSwitcherDragHandler.startGroupDragAction(any(), any(), any(), any()))
                .thenReturn(false);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_GROUP_HEADER_ID, tabGroupId);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);
        verify(mTabSwitcherDragHandler).startGroupDragAction(any(), eq(tabGroupId), any(), any());

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> restoredCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(restoredCaptor.capture());
        assertEquals(
                "Non-originating delegate must be restored on group drag start failure.",
                nonOriginatingDelegate,
                restoredCaptor.getValue());
    }

    @Test
    public void testDragHandlerDelegate_HandleInternalDragEnd_No_Drag() {
        createCoordinator();

        TabSwitcherDragHandler.DragHandlerDelegate delegate = captureNonOriginatingDelegate();
        assertNotNull(delegate);
        assertFalse(delegate.isDragInProcess());
        assertEquals(BackPressHandler.BackPressResult.FAILURE, delegate.handleInternalDragEnd());
    }

    @Test
    public void testDragHandlerConsolidation_OneHandlerForTheWholeRail() {
        createCoordinator();

        assertEquals(
                "The rail must build exactly one drag handler.",
                1,
                mDragHandlerCreationCount.get());
        assertSame(mTabSwitcherDragHandler, mCoordinator.getTabSwitcherDragHandlerForTesting());
        assertNotSame(
                "Each list must keep its own touch helper.",
                getMainDragSurface().itemTouchHelper,
                getPinnedDragSurface().itemTouchHelper);
    }

    @Test
    public void testDragListener_OnlyOnRailContainer() {
        createCoordinator();
        when(mTabSwitcherDragHandler.onDrag(any(), any())).thenReturn(true);

        View container = mCoordinator.getView();

        // A descendant that claims the drag wins in ViewGroup#findFrontmostDroppableChildAt and
        // takes ACTION_DRAG_LOCATION and ACTION_DROP away from the container.
        List<View> descendants = new ArrayList<>();
        ViewUtils.getAllDescendants(container, descendants, Set.of());
        assertFalse(descendants.isEmpty());
        for (View descendant : descendants) {
            assertFalse(
                    "Rail descendant must not claim a drag: " + descendant,
                    descendant.dispatchDragEvent(
                            createDragEvent(DragEvent.ACTION_DRAG_STARTED, 0f, 0f)));
        }
        assertTrue(
                container.dispatchDragEvent(
                        createDragEvent(DragEvent.ACTION_DRAG_STARTED, 0f, 0f)));
    }

    @Test
    public void testDragListener_LocationOverList_ReachesHandlerOnContainer() {
        createCoordinator();
        View container = mCoordinator.getView();
        mActivity.setContentView(container);
        layOutLists(/* mainHeight= */ 300, /* pinnedHeight= */ 100);

        List<Integer> actions = new ArrayList<>();
        List<View> targets = new ArrayList<>();
        doAnswer(
                        invocation -> {
                            targets.add(invocation.getArgument(0));
                            actions.add(((DragEvent) invocation.getArgument(1)).getAction());
                            return true;
                        })
                .when(mTabSwitcherDragHandler)
                .onDrag(any(), any());

        // Dispatch through the container's parent, as the framework does. The point is over the
        // main list, which is laid out at y = [100, 400) in the container.
        ViewGroup parent = (ViewGroup) container.getParent();
        parent.dispatchDragEvent(createDragEvent(DragEvent.ACTION_DRAG_STARTED, 50f, 150f));
        parent.dispatchDragEvent(createDragEvent(DragEvent.ACTION_DRAG_LOCATION, 50f, 150f));

        assertEquals(
                List.of(
                        DragEvent.ACTION_DRAG_STARTED,
                        DragEvent.ACTION_DRAG_ENTERED,
                        DragEvent.ACTION_DRAG_LOCATION),
                actions);
        for (View target : targets) {
            assertSame(container, target);
        }
    }

    @Test
    public void testDragListener_ClearedOnDestroy() {
        createCoordinator();
        when(mTabSwitcherDragHandler.onDrag(any(), any())).thenReturn(true);
        View container = mCoordinator.getView();

        mCoordinator.destroy();

        assertFalse(
                container.dispatchDragEvent(
                        createDragEvent(DragEvent.ACTION_DRAG_STARTED, 0f, 0f)));
        verify(mTabSwitcherDragHandler).destroy();
    }

    @Test
    public void testNonOriginatingDelegate_InternalDragEnd_RoutesToTheDraggingList() {
        prepareMockPinnedTab(mMockTab1, TAB_ID_1, 0);
        Tab regularTab = prepareMockTab(mMockTab2, TAB_ID_2);
        when(mTabModel.getTabById(TAB_ID_2)).thenReturn(regularTab);
        when(mTabModel.indexOf(regularTab)).thenReturn(1);

        createCoordinator();
        TabSwitcherDragHandler.DragHandlerDelegate delegate = captureNonOriginatingDelegate();

        VerticalTabListCoordinator.DragSurface pinned = getPinnedDragSurface();
        VerticalTabListCoordinator.DragSurface main = getMainDragSurface();
        RecyclerView pinnedRecyclerView =
                mCoordinator.getView().findViewById(R.id.pinned_tabs_recycler_view);
        PropertyModel pinnedModel = createTabPropertyModel();
        pinnedModel.set(TabProperties.TAB_ID, TAB_ID_1);
        pinnedModel.set(TabProperties.IS_PINNED, true);
        SimpleRecyclerViewAdapter.ViewHolder pinnedViewHolder =
                createAttachedViewHolder(pinnedRecyclerView, UiType.PINNED_TAB, pinnedModel);
        pinned.itemTouchHelper.startDrag(pinnedViewHolder);

        assertTrue(
                "A drag in either list must be visible to the shared delegate.",
                delegate.isDragInProcess());
        assertEquals(BackPressHandler.BackPressResult.SUCCESS, delegate.handleInternalDragEnd());
        assertFalse(
                "The drag must be stopped on the list that was dragging.",
                pinned.itemTouchHelper.isDragInProcess());

        // The dragging list's callback was marked aborted by ESC, so clearView reverts its tab.
        pinned.touchHelperCallback.clearView(pinnedRecyclerView, pinnedViewHolder);
        verify(mTabModel).moveTab(TAB_ID_1, 0);

        // The idle list's callback was left alone; a normal drag-and-release must not revert.
        RecyclerView mainRecyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        PropertyModel mainModel = createTabPropertyModel();
        mainModel.set(TabProperties.TAB_ID, TAB_ID_2);
        SimpleRecyclerViewAdapter.ViewHolder mainViewHolder =
                createAttachedViewHolder(mainRecyclerView, UiType.TAB, mainModel);
        main.itemTouchHelper.startDrag(mainViewHolder);
        main.itemTouchHelper.stopInternalDrag();
        main.touchHelperCallback.clearView(mainRecyclerView, mainViewHolder);
        verify(mTabModel, never()).moveTab(eq(TAB_ID_2), anyInt());
    }

    @Test
    public void testPinnedDragOut_DrivesThePinnedTouchHelper() {
        prepareMockPinnedTab(mMockTab1, TAB_ID_1, 0);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getPinnedTabsCount()).thenReturn(1);

        createCoordinator();

        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, true);
        SimpleRecyclerViewAdapter.ViewHolder viewHolder = createViewHolder(model);

        getPinnedOnDragOutListener().onDragOut(viewHolder, /* dX= */ 10f, /* dY= */ 5f);
        assertFalse(viewHolder.isRecyclable());

        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(mDragHandlerDelegateCaptor.capture());
        mDragHandlerDelegateCaptor.getValue().handleDragStart(mCoordinator.getView(), 0f, 0f);

        assertTrue(
                "A pinned drag-out must be handed to the pinned list's touch helper.",
                getPinnedDragSurface().itemTouchHelper.isDragInProcess());
        assertFalse(
                "The main list's touch helper must not see the pinned list's drag.",
                getMainDragSurface().itemTouchHelper.isDragInProcess());
        verify(mTabSwitcherDragHandler).startTabDragAction(any(), eq(mMockTab1), any(), any());
    }

    @Test
    public void testAlternatingDragOuts_DoNotBleedBetweenLists() {
        prepareMockPinnedTab(mMockTab1, TAB_ID_1, 0);
        Tab tab2 = prepareMockTab(mMockTab2, TAB_ID_2);
        when(mTabModel.getTabById(TAB_ID_2)).thenReturn(tab2);
        when(mTabModel.isTabInTabGroup(mMockTab1)).thenReturn(false);
        when(mTabModel.isTabInTabGroup(tab2)).thenReturn(false);
        when(mTabModel.getCount()).thenReturn(2);
        when(mTabModel.getPinnedTabsCount()).thenReturn(1);

        createCoordinator();
        clearInvocations(mTabSwitcherDragHandler);

        PropertyModel mainModel = createTabPropertyModel();
        mainModel.set(TabProperties.TAB_ID, TAB_ID_2);
        SimpleRecyclerViewAdapter.ViewHolder mainViewHolder = createViewHolder(mainModel);
        getOnDragOutListener().onDragOut(mainViewHolder, /* dX= */ 10f, /* dY= */ 5f);
        assertFalse(mainViewHolder.isRecyclable());

        verify(mTabSwitcherDragHandler)
                .setDragHandlerDelegate(mDragHandlerDelegateCaptor.capture());
        mDragHandlerDelegateCaptor.getValue().handleDragStart(mCoordinator.getView(), 0f, 0f);
        assertTrue(getMainDragSurface().itemTouchHelper.isDragInProcess());
        assertFalse(getPinnedDragSurface().itemTouchHelper.isDragInProcess());

        getMainDragSurface().itemTouchHelper.onExternalDragStop(/* recoverItem= */ true);
        assertFalse(getMainDragSurface().itemTouchHelper.isDragInProcess());
        assertTrue(mainViewHolder.isRecyclable());
        clearInvocations(mTabSwitcherDragHandler);

        PropertyModel pinnedModel = createTabPropertyModel();
        pinnedModel.set(TabProperties.TAB_ID, TAB_ID_1);
        pinnedModel.set(TabProperties.IS_PINNED, true);
        SimpleRecyclerViewAdapter.ViewHolder pinnedViewHolder = createViewHolder(pinnedModel);
        getPinnedOnDragOutListener().onDragOut(pinnedViewHolder, /* dX= */ 10f, /* dY= */ 5f);
        assertFalse(pinnedViewHolder.isRecyclable());

        verify(mTabSwitcherDragHandler)
                .setDragHandlerDelegate(mDragHandlerDelegateCaptor.capture());
        mDragHandlerDelegateCaptor.getValue().handleDragStart(mCoordinator.getView(), 0f, 0f);

        assertTrue(
                "The second drag must be handed to the list it came from.",
                getPinnedDragSurface().itemTouchHelper.isDragInProcess());
        assertFalse(getMainDragSurface().itemTouchHelper.isDragInProcess());
    }

    @Test
    public void testGroupHeaderDragOut_CollapsedGroup_PassesStripDragShadowView() {
        TabGroupId tabGroupId = TabGroupId.generateNew();
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        Tab tab2 = prepareMockTab(mMockTab2, TAB_ID_2);
        setupMockTabGroup(tabGroupId, List.of(tab1, tab2));
        when(mTabModel.getCount()).thenReturn(2);
        when(mTabModel.getTabGroupColor(tabGroupId)).thenReturn(TabGroupColorId.GREY);
        when(mTabModel.getTabGroupTitle(tabGroupId)).thenReturn("Test Group");

        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_GROUP_HEADER_ID, tabGroupId);
        model.set(TabProperties.IS_COLLAPSED, true);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        verify(mTabSwitcherDragHandler)
                .startGroupDragAction(any(), eq(tabGroupId), any(), mShadowViewCaptor.capture());
        View shadowView = mShadowViewCaptor.getValue();
        assertNotNull("Shadow view should not be null.", shadowView);
        assertNotNull(
                "Thumbnail view should be present in drag shadow.",
                shadowView.findViewById(R.id.tab_thumbnail));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testGroupHeaderDragOut_DragShadowIgnoresSelectorModel() {
        TabGroupId tabGroupId = TabGroupId.generateNew();
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        Tab tab2 = prepareMockTab(mMockTab2, TAB_ID_2);
        setupMockTabGroup(tabGroupId, List.of(tab1, tab2));
        when(mTabModel.getCount()).thenReturn(2);
        when(mTabModel.getTabGroupColor(tabGroupId)).thenReturn(TabGroupColorId.BLUE);
        when(mTabModel.getTabGroupTitle(tabGroupId)).thenReturn("Provider Group");

        createCoordinator();
        when(mTabModelSelector.getModel(/* incognito= */ false)).thenReturn(mEmptyTabModel);
        when(mEmptyTabModel.getTabGroupColorWithFallback(tabGroupId))
                .thenReturn(TabGroupColorId.RED);
        when(mEmptyTabModel.getTabGroupTitle(tabGroupId)).thenReturn("Selector Group");

        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_GROUP_HEADER_ID, tabGroupId);
        model.set(TabProperties.IS_COLLAPSED, true);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        verify(mTabSwitcherDragHandler)
                .startGroupDragAction(any(), eq(tabGroupId), any(), mShadowViewCaptor.capture());
        View shadowView = mShadowViewCaptor.getValue();
        TextView titleView = shadowView.findViewById(R.id.tab_title);
        assertEquals("Provider Group", titleView.getText().toString());
        @ColorInt
        int expectedColor =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColor(
                        mActivity, TabGroupColorId.BLUE, /* isIncognito= */ false);
        assertEquals(
                expectedColor,
                shadowView.findViewById(R.id.card_view).getBackgroundTintList().getDefaultColor());
        verify(mEmptyTabModel, never()).getTabGroupColorWithFallback(any());
        verify(mEmptyTabModel, never()).getTabGroupTitle(any());
    }

    @Test
    public void testSingleTabDragOut_PassesStripDragShadowView() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab1);
        when(mTabModel.isTabInTabGroup(tab1)).thenReturn(false);

        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        verify(mTabSwitcherDragHandler)
                .startTabDragAction(any(), eq(tab1), any(), mShadowViewCaptor.capture());
        View shadowView = mShadowViewCaptor.getValue();
        assertNotNull("Shadow view should not be null.", shadowView);
        assertNotNull(
                "Thumbnail view should be present in drag shadow.",
                shadowView.findViewById(R.id.tab_thumbnail));
    }

    @Test
    public void testDragEnd_ReusesNonOriginatingDelegateInstance() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab1);
        when(mTabModel.isTabInTabGroup(tab1)).thenReturn(false);
        when(mTabSwitcherDragHandler.startTabDragAction(any(), any(), any(), any()))
                .thenReturn(true);

        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> initialCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(initialCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                initialCaptor.getValue();

        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> activeCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(activeCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate activeDelegate = activeCaptor.getValue();
        assertNotSame(nonOriginatingDelegate, activeDelegate);

        activeDelegate.handleExternalDragEnd(mCoordinator.getView(), 0f, 0f, false);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> restoredCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(restoredCaptor.capture());
        assertEquals(
                "The exact same non-originating delegate instance must be restored on drag end.",
                nonOriginatingDelegate,
                restoredCaptor.getValue());
    }

    @Test
    public void testDragOut_AlreadyInProgress_DoesNotStartDrag() {
        createCoordinator();
        when(mTabSwitcherDragHandler.isViewDraggingInProgress()).thenReturn(true);

        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        verify(mTabSwitcherDragHandler, never()).startTabDragAction(any(), any(), any(), any());
    }

    @Test
    public void testDropIndicatorDecorations_AttachedToRecyclerViews() {
        createCoordinator();
        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        TabListRecyclerView pinnedRecyclerView =
                mCoordinator.getView().findViewById(R.id.pinned_tabs_recycler_view);

        boolean hasMainDropDecorator = false;
        for (int i = 0; i < recyclerView.getItemDecorationCount(); i++) {
            if (recyclerView.getItemDecorationAt(i) instanceof VerticalTabDropIndicatorDecoration) {
                hasMainDropDecorator = true;
                break;
            }
        }
        assertTrue(
                "VerticalTabDropIndicatorDecoration must be attached to main RecyclerView.",
                hasMainDropDecorator);

        boolean hasPinnedDropDecorator = false;
        for (int i = 0; i < pinnedRecyclerView.getItemDecorationCount(); i++) {
            if (pinnedRecyclerView.getItemDecorationAt(i)
                    instanceof VerticalTabPinnedDropIndicatorDecoration) {
                hasPinnedDropDecorator = true;
                break;
            }
        }
        assertTrue(
                "VerticalTabPinnedDropIndicatorDecoration must be attached to pinned RecyclerView.",
                hasPinnedDropDecorator);
    }

    @Test
    public void testNonOriginatingDrag_DragLocation_UpdatesDecorators() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab1);
        when(mTabModel.indexOf(tab1)).thenReturn(0);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);
        when(mTabModel.isIncognitoBranded()).thenReturn(false);

        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        nonOriginatingDelegate.handleDragLocation(recyclerView, 50f, 50f);

        assertNotNull(
                "Non-originating drag location must update drop target result on decorator.",
                mCoordinator.getDropIndicatorDecorationForTesting().getDropTargetResult());
    }

    @Test
    public void testNonOriginatingDrag_DragExit_ClearsDecorators() {
        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        nonOriginatingDelegate.handleDragLocation(recyclerView, 50f, 50f);

        nonOriginatingDelegate.handleDragExit(recyclerView);
        assertNull(
                "Drag exit must clear drop indicator decorator.",
                mCoordinator.getDropIndicatorDecorationForTesting().getDropTargetResult());
        assertNull(
                "Drag exit must clear pinned drop indicator decorator.",
                mCoordinator.getPinnedDropIndicatorDecorationForTesting().getDropTargetResult());
    }

    @Test
    public void testNonOriginatingDrag_ExternalDragEnd_ClearsDecorators() {
        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        nonOriginatingDelegate.handleDragLocation(recyclerView, 50f, 50f);

        nonOriginatingDelegate.handleExternalDragEnd(recyclerView, 50f, 50f, false);
        assertNull(
                "External drag end must clear drop indicator decorator.",
                mCoordinator.getDropIndicatorDecorationForTesting().getDropTargetResult());
        assertNull(
                "External drag end must clear pinned drop indicator decorator.",
                mCoordinator.getPinnedDropIndicatorDecorationForTesting().getDropTargetResult());
    }

    @Test
    public void testNonOriginatingDrag_Drop_ClearsDecorators() {
        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        nonOriginatingDelegate.handleDragLocation(recyclerView, 50f, 50f);

        nonOriginatingDelegate.handleDrop(recyclerView, 50f, 50f);
        assertNull(
                "Drop must clear drop indicator decorator.",
                mCoordinator.getDropIndicatorDecorationForTesting().getDropTargetResult());
        assertNull(
                "Drop must clear pinned drop indicator decorator.",
                mCoordinator.getPinnedDropIndicatorDecorationForTesting().getDropTargetResult());
    }

    @Test
    public void testOriginatingDrag_NeverUpdatesDecorators() {
        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(true);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        nonOriginatingDelegate.handleDragLocation(recyclerView, 50f, 50f);

        assertNull(
                "Originating window drag must never set drop target result on decorator.",
                mCoordinator.getDropIndicatorDecorationForTesting().getDropTargetResult());
        assertNull(
                "Originating window drag must never set drop target result on pinned decorator.",
                mCoordinator.getPinnedDropIndicatorDecorationForTesting().getDropTargetResult());
    }

    @Test
    public void testDestroy_ClearsDecorators() {
        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        nonOriginatingDelegate.handleDragLocation(recyclerView, 50f, 50f);

        mCoordinator.destroy();

        assertNull(
                "Coordinator destroy must clear drop indicator decorator.",
                mCoordinator.getDropIndicatorDecorationForTesting().getDropTargetResult());
        assertNull(
                "Coordinator destroy must clear pinned drop indicator decorator.",
                mCoordinator.getPinnedDropIndicatorDecorationForTesting().getDropTargetResult());
    }

    @Test
    public void testNonOriginatingDrag_SingleTab_Drop_ReparentsToDestinationWindow() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab1);
        when(mTabModel.indexOf(tab1)).thenReturn(0);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);

        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        Tab draggedTab = mock(Tab.class);
        when(draggedTab.getId()).thenReturn(100);
        when(draggedTab.isIncognitoBranded()).thenReturn(false);
        when(draggedTab.getIsPinned()).thenReturn(false);

        ChromeDropDataAndroid dropData =
                new ChromeTabDropDataAndroid.Builder().withTab(draggedTab).build();
        Token token = DragDropGlobalState.store(1, dropData, null);
        TabDragHandlerBase.setDragTokenForTesting(token);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        boolean handled = nonOriginatingDelegate.handleDrop(recyclerView, 50f, 50f);

        assertTrue("Drop must be handled successfully.", handled);
        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        eq(2),
                        eq(Collections.singletonList(draggedTab)),
                        eq(0),
                        eq(TabList.INVALID_TAB_INDEX),
                        eq(true));

        DragDropGlobalState.clear(token);
    }

    @Test
    public void testNonOriginatingDrag_BlockedWhileSplitViewPresent() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        when(tab1.getSplitTabId()).thenReturn(SplitTabId.fromRawToken(new Token(9L, 10L)));
        setupMockTabModelWithTabs(List.of(tab1), 0);

        createCoordinator();
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                captureNonOriginatingDelegate();
        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        ChromeDropDataAndroid dropData =
                new ChromeTabDropDataAndroid.Builder().withTab(mock(Tab.class)).build();
        Token token = DragDropGlobalState.store(1, dropData, null);
        TabDragHandlerBase.setDragTokenForTesting(token);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        assertFalse(nonOriginatingDelegate.handleDragStart(/* xPx= */ 50f, /* yPx= */ 50f));
        assertFalse(
                nonOriginatingDelegate.handleDrop(recyclerView, /* xPx= */ 50f, /* yPx= */ 50f));
        verify(mMultiInstanceOrchestrator, never())
                .moveTabsToWindowByIdChecked(anyInt(), any(), anyInt(), anyInt(), anyBoolean());

        when(tab1.getSplitTabId()).thenReturn(null);
        assertTrue(nonOriginatingDelegate.handleDragStart(/* xPx= */ 50f, /* yPx= */ 50f));

        DragDropGlobalState.clear(token);
    }

    @Test
    public void testLongPressTabItem_WithSplitViewPresent_ShowsContextMenuAndConsumesActionUp() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        when(tab1.getSplitTabId()).thenReturn(SplitTabId.fromRawToken(new Token(9L, 10L)));
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(tab1));
        setupMockTabModelWithTabs(List.of(tab1), 0);

        createCoordinator();
        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        layOutRecyclerView(recyclerView, /* width= */ 240, /* height= */ 400);
        View child = recyclerView.getChildAt(0);
        assertNotNull(child);
        float x = (child.getLeft() + child.getRight()) / 2f;
        float y = (child.getTop() + child.getBottom()) / 2f;

        MotionEvent touchDown = obtainMotionEvent(MotionEvent.ACTION_DOWN, x, y);
        assertFalse(recyclerView.onInterceptTouchEvent(touchDown));
        ShadowLooper.idleMainLooper(500, TimeUnit.MILLISECONDS);
        verify(mTabContextMenuCoordinator).showMenu(any(), any());

        MotionEvent touchUp = obtainMotionEvent(MotionEvent.ACTION_UP, x, y);
        assertTrue(recyclerView.onInterceptTouchEvent(touchUp));
        touchDown.recycle();
        touchUp.recycle();

        // Mouse primary button hold should not trigger the touch long-press context menu.
        clearInvocations(mTabContextMenuCoordinator);
        MotionEvent mouseDown = obtainMotionEvent(MotionEvent.ACTION_DOWN, x, y);
        mouseDown.setSource(InputDevice.SOURCE_MOUSE);
        recyclerView.onInterceptTouchEvent(mouseDown);
        ShadowLooper.idleMainLooper(500, TimeUnit.MILLISECONDS);
        MotionEvent mouseUp = obtainMotionEvent(MotionEvent.ACTION_UP, x, y);
        mouseUp.setSource(InputDevice.SOURCE_MOUSE);
        recyclerView.onInterceptTouchEvent(mouseUp);
        verify(mTabContextMenuCoordinator, never()).showMenu(any(), any());
        mouseDown.recycle();
        mouseUp.recycle();
    }

    @Test
    public void testNonOriginatingDrag_SingleTabIntoGroup_Drop_ReparentsIntoTargetGroup() {
        TabGroupId groupId = TabGroupId.generateNew();
        Tab childTab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(childTab.getTabGroupId()).thenReturn(groupId);
        setupMockTabGroup(groupId, List.of(childTab));
        when(mTabModel.indexOf(childTab)).thenReturn(0);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);

        createCoordinator();

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        layOutRecyclerView(recyclerView, /* width= */ 300, /* height= */ 500);
        View headerView = recyclerView.getChildAt(0);
        assertNotNull(headerView);
        float dropY = headerView.getTop() + headerView.getHeight() * 0.75f;

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        Tab draggedTab = mock(Tab.class);
        when(draggedTab.getId()).thenReturn(100);
        when(draggedTab.isIncognitoBranded()).thenReturn(false);
        when(draggedTab.getIsPinned()).thenReturn(false);

        ChromeDropDataAndroid dropData =
                new ChromeTabDropDataAndroid.Builder().withTab(draggedTab).build();
        Token token = DragDropGlobalState.store(1, dropData, null);
        TabDragHandlerBase.setDragTokenForTesting(token);

        boolean handled = nonOriginatingDelegate.handleDrop(recyclerView, 50f, dropY);

        assertTrue("Drop into group must be handled successfully.", handled);
        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        eq(2),
                        eq(Collections.singletonList(draggedTab)),
                        eq(0),
                        eq(TabList.INVALID_TAB_INDEX),
                        eq(true));
        verify(mTabModel)
                .mergeListOfTabsToExistingGroup(
                        eq(Collections.singletonList(draggedTab)),
                        eq(groupId),
                        eq(0),
                        eq(TabGroupMergeNotificationType.DONT_NOTIFY));

        DragDropGlobalState.clear(token);
    }

    @Test
    public void
            testNonOriginatingDrag_SingleTabIntoZeroPinnedWindow_Drop_ReparentsToPinnedIndexZero() {
        when(mTabModel.getPinnedTabsCount()).thenReturn(0);
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(3);

        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        Tab draggedPinnedTab = mock(Tab.class);
        when(draggedPinnedTab.getId()).thenReturn(200);
        when(draggedPinnedTab.isIncognitoBranded()).thenReturn(false);
        when(draggedPinnedTab.getIsPinned()).thenReturn(true);

        ChromeDropDataAndroid dropData =
                new ChromeTabDropDataAndroid.Builder().withTab(draggedPinnedTab).build();
        Token token = DragDropGlobalState.store(1, dropData, null);
        TabDragHandlerBase.setDragTokenForTesting(token);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        boolean handled = nonOriginatingDelegate.handleDrop(recyclerView, 50f, 10f);

        assertTrue("Drop pinned tab into zero-pinned window must be handled.", handled);
        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        eq(3),
                        eq(Collections.singletonList(draggedPinnedTab)),
                        eq(0),
                        eq(TabList.INVALID_TAB_INDEX),
                        eq(true));

        DragDropGlobalState.clear(token);
    }

    @Test
    public void testNonOriginatingDrag_TabGroup_Drop_ReparentsTabGroupToDestinationWindow() {
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(5);

        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        TabGroupId sourceGroupId = TabGroupId.generateNew();
        ArrayList<Map.Entry<Integer, String>> tabIdsToUrls = new ArrayList<>();
        tabIdsToUrls.add(new AbstractMap.SimpleEntry<>(101, "https://google.com"));
        tabIdsToUrls.add(new AbstractMap.SimpleEntry<>(102, "https://chromium.org"));
        TabGroupMetadata metadata =
                new TabGroupMetadata(
                        /* selectedTabId= */ 101,
                        /* sourceWindowId= */ 1,
                        sourceGroupId,
                        tabIdsToUrls,
                        /* tabGroupColor= */ 1,
                        /* tabGroupTitle= */ "Test Group",
                        /* mhtmlTabTitle= */ null,
                        /* tabGroupCollapsed= */ false,
                        /* isIncognito= */ false);

        Tab mockTab = prepareMockTab(mMockTab1, 101);
        ChromeDropDataAndroid dropData =
                new ChromeTabGroupDropDataAndroid.Builder()
                        .withTabGroupMetadata(metadata)
                        .withTabs(List.of(mockTab))
                        .build();
        Token token = DragDropGlobalState.store(1, dropData, null);
        TabDragHandlerBase.setDragTokenForTesting(token);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        boolean handled = nonOriginatingDelegate.handleDrop(recyclerView, 50f, 50f);

        assertTrue("Tab group drop must be handled successfully.", handled);
        verify(mMultiInstanceOrchestrator)
                .moveTabGroupToWindowByIdChecked(eq(5), eq(metadata), eq(0), eq(true));

        DragDropGlobalState.clear(token);
    }

    @Test
    public void testNonOriginatingDrag_IncognitoMismatch_Drop_RejectedAndNoReparenting() {
        when(mTabModel.isIncognitoBranded()).thenReturn(true);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);

        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        Tab regularTab = mock(Tab.class);
        when(regularTab.getId()).thenReturn(100);
        when(regularTab.isIncognitoBranded()).thenReturn(false);
        when(regularTab.getIsPinned()).thenReturn(false);

        ChromeDropDataAndroid dropData =
                new ChromeTabDropDataAndroid.Builder().withTab(regularTab).build();
        Token token = DragDropGlobalState.store(1, dropData, null);
        TabDragHandlerBase.setDragTokenForTesting(token);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        boolean handled = nonOriginatingDelegate.handleDrop(recyclerView, 50f, 50f);

        assertFalse("Cross-incognito drop must be rejected.", handled);
        verify(mMultiInstanceOrchestrator, never())
                .moveTabsToWindowByIdChecked(anyInt(), any(), anyInt(), anyInt(), anyBoolean());
        verify(mMultiInstanceOrchestrator, never())
                .moveTabGroupToWindowByIdChecked(anyInt(), any(), anyInt(), anyBoolean());

        DragDropGlobalState.clear(token);
    }

    @Test
    public void testOriginatingDrag_Drop_DoesNotCallMultiInstanceOrchestrator() {
        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(true);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        boolean handled = nonOriginatingDelegate.handleDrop(recyclerView, 50f, 50f);

        assertTrue("Originating drop must return true.", handled);
        verify(mMultiInstanceOrchestrator, never())
                .moveTabsToWindowByIdChecked(anyInt(), any(), anyInt(), anyInt(), anyBoolean());
        verify(mMultiInstanceOrchestrator, never())
                .moveTabGroupToWindowByIdChecked(anyInt(), any(), anyInt(), anyBoolean());
    }

    @Test
    public void testNonOriginatingDrag_Drop_RecordsMetrics() {
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);

        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        Tab draggedTab = mock(Tab.class);
        when(draggedTab.getId()).thenReturn(100);
        when(draggedTab.isIncognitoBranded()).thenReturn(false);
        when(draggedTab.getIsPinned()).thenReturn(false);

        ChromeDropDataAndroid dropData =
                new ChromeTabDropDataAndroid.Builder().withTab(draggedTab).build();
        Token token = DragDropGlobalState.store(1, dropData, null);
        TabDragHandlerBase.setDragTokenForTesting(token);

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        DragDropMetricUtils.HISTOGRAM_DRAG_DROP_TAB_TYPE,
                        DragDropType.TAB_STRIP_TO_TAB_STRIP);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        nonOriginatingDelegate.handleDrop(recyclerView, 50f, 50f);

        watcher.assertExpected();
        DragDropGlobalState.clear(token);
    }

    @Test
    public void
            testNonOriginatingDrag_GroupedTab_DropIntoGroup_UngroupsAndReparentsIntoTargetGroup() {
        TabGroupId sourceGroupId = TabGroupId.generateNew();
        Tab draggedTab = mock(Tab.class);
        when(draggedTab.getId()).thenReturn(100);
        when(draggedTab.isIncognitoBranded()).thenReturn(false);
        when(draggedTab.getIsPinned()).thenReturn(false);
        when(draggedTab.getTabGroupId()).thenReturn(sourceGroupId);

        TabModel sourceTabModel = mock(TabModel.class);
        TabModelSelector sourceSelector = mock(TabModelSelector.class);
        when(sourceSelector.getModel(false)).thenReturn(sourceTabModel);
        when(mTabWindowManager.getTabModelSelectorById(1)).thenReturn(sourceSelector);
        when(mTabWindowManager.getTabModelForTab(draggedTab)).thenReturn(sourceTabModel);
        when(sourceTabModel.isTabInTabGroup(draggedTab)).thenReturn(true);
        when(sourceTabModel.getTabUngrouper()).thenReturn(mTabUngrouper);

        TabGroupId destGroupId = TabGroupId.generateNew();
        Tab childTab = prepareMockTab(mMockTab1, TAB_ID_1);
        when(childTab.getTabGroupId()).thenReturn(destGroupId);
        setupMockTabGroup(destGroupId, List.of(childTab));
        when(mTabModel.indexOf(childTab)).thenReturn(0);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);

        createCoordinator();

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        layOutRecyclerView(recyclerView, /* width= */ 300, /* height= */ 500);
        View headerView = recyclerView.getChildAt(0);
        assertNotNull(headerView);
        float dropY = headerView.getTop() + headerView.getHeight() * 0.75f;

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        ChromeDropDataAndroid dropData =
                new ChromeTabDropDataAndroid.Builder()
                        .withTab(draggedTab)
                        .withTabInGroup(true)
                        .withWindowId(1)
                        .build();
        Token token = DragDropGlobalState.store(1, dropData, null);
        TabDragHandlerBase.setDragTokenForTesting(token);

        boolean handled = nonOriginatingDelegate.handleDrop(recyclerView, 50f, dropY);

        assertTrue("Drop into group must be handled successfully.", handled);
        verify(mTabUngrouper)
                .ungroupTabs(
                        eq(Collections.singletonList(draggedTab)),
                        /* trailing= */ eq(true),
                        /* allowDialog= */ eq(false));
        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        eq(2),
                        eq(Collections.singletonList(draggedTab)),
                        eq(0),
                        eq(TabList.INVALID_TAB_INDEX),
                        eq(true));
        verify(mTabModel)
                .mergeListOfTabsToExistingGroup(
                        eq(Collections.singletonList(draggedTab)),
                        eq(destGroupId),
                        eq(0),
                        eq(TabGroupMergeNotificationType.DONT_NOTIFY));

        DragDropGlobalState.clear(token);
    }

    @Test
    public void testNonOriginatingDrag_SingleTab_MidGroupDrop_TopHalf_InsertsBeforeChild() {
        TabGroupId groupId = TabGroupId.generateNew();
        Tab childTab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        Tab childTab2 = prepareMockTab(mMockTab2, TAB_ID_2);
        Tab childTab3 = prepareMockTab(mMockTab3, TAB_ID_3);
        when(childTab1.getTabGroupId()).thenReturn(groupId);
        when(childTab2.getTabGroupId()).thenReturn(groupId);
        when(childTab3.getTabGroupId()).thenReturn(groupId);
        setupMockTabGroup(groupId, List.of(childTab1, childTab2, childTab3));
        when(mTabModel.indexOf(childTab1)).thenReturn(0);
        when(mTabModel.indexOf(childTab2)).thenReturn(1);
        when(mTabModel.indexOf(childTab3)).thenReturn(2);
        when(mTabModel.getCount()).thenReturn(3);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);

        createCoordinator();

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        layOutRecyclerView(recyclerView, /* width= */ 300, /* height= */ 500);
        View child2View = recyclerView.getChildAt(2);
        assertNotNull(child2View);
        float dropY = child2View.getTop() + child2View.getHeight() * 0.25f;

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        Tab draggedTab = mock(Tab.class);
        when(draggedTab.getId()).thenReturn(100);
        when(draggedTab.isIncognitoBranded()).thenReturn(false);
        when(draggedTab.getIsPinned()).thenReturn(false);

        ChromeDropDataAndroid dropData =
                new ChromeTabDropDataAndroid.Builder().withTab(draggedTab).build();
        Token token = DragDropGlobalState.store(1, dropData, null);
        TabDragHandlerBase.setDragTokenForTesting(token);

        // Hover over Child 2 at top half -> destTabIndex = 1, indexInGroup = 1
        boolean handled = nonOriginatingDelegate.handleDrop(recyclerView, 150f, dropY);

        assertTrue("Drop into mid-group top half must be handled successfully.", handled);
        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        eq(2),
                        eq(Collections.singletonList(draggedTab)),
                        eq(1),
                        eq(TabList.INVALID_TAB_INDEX),
                        eq(true));
        verify(mTabModel)
                .mergeListOfTabsToExistingGroup(
                        eq(Collections.singletonList(draggedTab)),
                        eq(groupId),
                        eq(1),
                        eq(TabGroupMergeNotificationType.DONT_NOTIFY));

        DragDropGlobalState.clear(token);
    }

    @Test
    public void testNonOriginatingDrag_SingleTab_MidGroupDrop_BottomHalf_InsertsAfterChild() {
        TabGroupId groupId = TabGroupId.generateNew();
        Tab childTab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        Tab childTab2 = prepareMockTab(mMockTab2, TAB_ID_2);
        Tab childTab3 = prepareMockTab(mMockTab3, TAB_ID_3);
        when(childTab1.getTabGroupId()).thenReturn(groupId);
        when(childTab2.getTabGroupId()).thenReturn(groupId);
        when(childTab3.getTabGroupId()).thenReturn(groupId);
        setupMockTabGroup(groupId, List.of(childTab1, childTab2, childTab3));
        when(mTabModel.indexOf(childTab1)).thenReturn(0);
        when(mTabModel.indexOf(childTab2)).thenReturn(1);
        when(mTabModel.indexOf(childTab3)).thenReturn(2);
        when(mTabModel.getCount()).thenReturn(3);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);

        createCoordinator();

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        layOutRecyclerView(recyclerView, /* width= */ 300, /* height= */ 500);
        View child2View = recyclerView.getChildAt(2);
        assertNotNull(child2View);
        float dropY = child2View.getTop() + child2View.getHeight() * 0.75f;

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        Tab draggedTab = mock(Tab.class);
        when(draggedTab.getId()).thenReturn(100);
        when(draggedTab.isIncognitoBranded()).thenReturn(false);
        when(draggedTab.getIsPinned()).thenReturn(false);

        ChromeDropDataAndroid dropData =
                new ChromeTabDropDataAndroid.Builder().withTab(draggedTab).build();
        Token token = DragDropGlobalState.store(1, dropData, null);
        TabDragHandlerBase.setDragTokenForTesting(token);

        // Hover over Child 2 at bottom half -> destTabIndex = 2, indexInGroup = 2
        boolean handled = nonOriginatingDelegate.handleDrop(recyclerView, 150f, dropY);

        assertTrue("Drop into mid-group bottom half must be handled successfully.", handled);
        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        eq(2),
                        eq(Collections.singletonList(draggedTab)),
                        eq(2),
                        eq(TabList.INVALID_TAB_INDEX),
                        eq(true));
        verify(mTabModel)
                .mergeListOfTabsToExistingGroup(
                        eq(Collections.singletonList(draggedTab)),
                        eq(groupId),
                        eq(2),
                        eq(TabGroupMergeNotificationType.DONT_NOTIFY));

        DragDropGlobalState.clear(token);
    }

    @Test
    public void
            testNonOriginatingDrag_GroupedTab_DropIntoStandaloneList_UngroupsAndReparentsToDestTabIndex() {
        verifyNonOriginatingGroupedTabDrop(/* isOffTheRecord= */ false);
    }

    @Test
    public void testNonOriginatingDrag_GroupedTab_NonIncognitoOtr_UngroupsFromOtrModel() {
        verifyNonOriginatingGroupedTabDrop(/* isOffTheRecord= */ true);
    }

    private void verifyNonOriginatingGroupedTabDrop(boolean isOffTheRecord) {
        TabGroupId sourceGroupId = TabGroupId.generateNew();
        Tab draggedTab = mock(Tab.class);
        when(draggedTab.getId()).thenReturn(100);
        when(draggedTab.isIncognitoBranded()).thenReturn(false);
        when(draggedTab.isOffTheRecord()).thenReturn(isOffTheRecord);
        when(draggedTab.getIsPinned()).thenReturn(false);
        when(draggedTab.getTabGroupId()).thenReturn(sourceGroupId);

        TabModel sourceTabModel = mock(TabModel.class);
        TabModelSelector sourceSelector = mock(TabModelSelector.class);
        when(sourceSelector.getModel(isOffTheRecord)).thenReturn(sourceTabModel);
        when(mTabWindowManager.getTabModelSelectorById(1)).thenReturn(sourceSelector);
        when(sourceTabModel.isTabInTabGroup(draggedTab)).thenReturn(true);
        when(sourceTabModel.getTabUngrouper()).thenReturn(mTabUngrouper);

        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);
        // TODO(b/598182590): Stub mTabModel.isOffTheRecord() once the drop gate switches from
        // isIncognitoBranded() to isOffTheRecord().
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(2);

        createCoordinator();
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler).setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                delegateCaptor.getValue();

        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        ChromeDropDataAndroid dropData =
                new ChromeTabDropDataAndroid.Builder()
                        .withTab(draggedTab)
                        .withTabInGroup(true)
                        .withWindowId(1)
                        .build();
        Token token = DragDropGlobalState.store(1, dropData, null);
        TabDragHandlerBase.setDragTokenForTesting(token);

        TabListRecyclerView recyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        boolean handled = nonOriginatingDelegate.handleDrop(recyclerView, 50f, 50f);

        assertTrue("Drop must be handled successfully.", handled);
        verify(sourceSelector).getModel(isOffTheRecord);
        verify(sourceSelector, never()).getModel(!isOffTheRecord);
        verify(mTabUngrouper)
                .ungroupTabs(
                        eq(Collections.singletonList(draggedTab)),
                        /* trailing= */ eq(true),
                        /* allowDialog= */ eq(false));
        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        eq(2),
                        eq(Collections.singletonList(draggedTab)),
                        eq(0),
                        eq(TabList.INVALID_TAB_INDEX),
                        eq(true));

        DragDropGlobalState.clear(token);
    }

    // =============================================================================================
    // Pinned Tabs Separator Visibility Tests
    // =============================================================================================

    @Test
    public void testPinnedTabsSeparator_InitialState_Expanded() {
        setupMockTabModelWithPinnedAndRegularTabs(/* pinnedCount= */ 1, /* regularCount= */ 1);
        createCoordinator();

        assertEquals(
                "Separator must be gone when rail is expanded.",
                View.GONE,
                getPinnedTabsSeparatorView().getVisibility());
    }

    @Test
    public void testPinnedTabsSeparator_Collapsed_BothTabTypesPresent_ShowsSeparator() {
        setupMockTabModelWithPinnedAndRegularTabs(/* pinnedCount= */ 1, /* regularCount= */ 1);
        createCoordinator();

        mCoordinator.setRailCollapseState(RailCollapseState.COLLAPSED);
        assertEquals(
                "Separator must be visible when the rail is collapsed with pinned + regular tabs.",
                View.VISIBLE,
                getPinnedTabsSeparatorView().getVisibility());

        mCoordinator.setRailCollapseState(RailCollapseState.EXPANDED);
        assertEquals(
                "Separator must be gone when the rail expands.",
                View.GONE,
                getPinnedTabsSeparatorView().getVisibility());
    }

    @Test
    public void testPinnedTabsSeparator_Collapsed_ZeroPinnedTabs_HidesSeparator() {
        setupMockTabModelWithPinnedAndRegularTabs(/* pinnedCount= */ 0, /* regularCount= */ 1);
        createCoordinator();

        mCoordinator.setRailCollapseState(RailCollapseState.COLLAPSED);
        assertEquals(
                "Separator must be gone when there are no pinned tabs.",
                View.GONE,
                getPinnedTabsSeparatorView().getVisibility());
    }

    @Test
    public void testPinnedTabsSeparator_Collapsed_ZeroRegularTabs_HidesSeparator() {
        setupMockTabModelWithPinnedAndRegularTabs(/* pinnedCount= */ 1, /* regularCount= */ 0);
        createCoordinator();

        mCoordinator.setRailCollapseState(RailCollapseState.COLLAPSED);
        assertEquals(
                "Separator must be gone when there are zero regular tabs.",
                View.GONE,
                getPinnedTabsSeparatorView().getVisibility());
    }

    @Test
    public void testPinnedTabsSeparator_TabModelObserver_AddAndRemoveRegularTabs() {
        // Start off with just 1 pinned tab. Separator is gone.
        setupMockTabModelWithPinnedAndRegularTabs(/* pinnedCount= */ 1, /* regularCount= */ 0);
        createCoordinator();
        mCoordinator.setRailCollapseState(RailCollapseState.COLLAPSED);

        View separator = getPinnedTabsSeparatorView();
        assertEquals(View.GONE, separator.getVisibility());

        // Add regular tab -> separator becomes visible.
        Tab regularTab = mock(Tab.class);
        prepareMockTab(regularTab, 99);
        when(regularTab.getIsPinned()).thenReturn(false);

        when(mTabModel.getCount()).thenReturn(2);
        when(mTabModel.getPinnedTabsCount()).thenReturn(1);
        for (TabModelObserver observer : mTabModelObservers) {
            observer.didAddTab(
                    regularTab,
                    TabLaunchType.FROM_CHROME_UI,
                    TabCreationState.LIVE_IN_FOREGROUND,
                    /* markedForSelection= */ true);
        }
        assertEquals(View.VISIBLE, separator.getVisibility());

        // Remove regular tab -> separator becomes gone.
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getPinnedTabsCount()).thenReturn(1);
        for (TabModelObserver observer : mTabModelObservers) {
            observer.didRemoveTabForClosure(regularTab);
        }
        assertEquals(View.GONE, separator.getVisibility());
    }

    @Test
    public void testPinnedTabsSeparator_TabModelObserver_DidChangePinState() {
        List<Tab> tabs =
                setupMockTabModelWithPinnedAndRegularTabs(
                        /* pinnedCount= */ 1, /* regularCount= */ 1);
        Tab regularTab = tabs.get(/* index= */ 1);

        createCoordinator();
        mCoordinator.setRailCollapseState(RailCollapseState.COLLAPSED);

        // One pinned tab and one regular tab, collapsed rail -> separator visible.
        View separator = getPinnedTabsSeparatorView();
        assertEquals(View.VISIBLE, separator.getVisibility());

        // Pin the last regular tab -> 2 pinned, 0 regular -> separator gone.
        when(regularTab.getIsPinned()).thenReturn(true);
        when(mTabModel.getPinnedTabsCount()).thenReturn(2);
        for (TabModelObserver observer : mTabModelObservers) {
            observer.didChangePinState(regularTab);
        }
        assertEquals(View.GONE, separator.getVisibility());

        // Unpin -> 1 pinned, 1 regular -> separator visible.
        when(regularTab.getIsPinned()).thenReturn(false);
        when(mTabModel.getPinnedTabsCount()).thenReturn(1);
        for (TabModelObserver observer : mTabModelObservers) {
            observer.didChangePinState(regularTab);
        }
        assertEquals(View.VISIBLE, separator.getVisibility());
    }

    // =============================================================================================
    // Helper Methods
    // =============================================================================================

    /**
     * Configures {@link #mTabModel} tab counts and creates mock pinned and regular tabs.
     *
     * @param pinnedCount Number of pinned tabs.
     * @param regularCount Number of regular tabs.
     * @return List containing all created mock tabs.
     */
    private List<Tab> setupMockTabModelWithPinnedAndRegularTabs(int pinnedCount, int regularCount) {
        List<Tab> tabs = new ArrayList<>();
        int tabId = 1;

        // Create mock pinned tabs.
        for (int i = 0; i < pinnedCount; i++) {
            Tab tab = mock(Tab.class);
            prepareMockTab(tab, tabId++);
            when(tab.getIsPinned()).thenReturn(true);
            tabs.add(tab);
        }

        // Create mock regular tabs.
        for (int i = 0; i < regularCount; i++) {
            Tab tab = mock(Tab.class);
            prepareMockTab(tab, tabId++);
            when(tab.getIsPinned()).thenReturn(false);
            tabs.add(tab);
        }
        // getCount is the combined count (pinned tabs + regular tabs).
        when(mTabModel.getCount()).thenReturn(tabs.size());
        when(mTabModel.getPinnedTabsCount()).thenReturn(pinnedCount);
        when(mTabModel.getRepresentativeTabList()).thenReturn(tabs);
        // Creates a new iterator every time the method is called.
        when(mTabModel.iterator()).thenAnswer(inv -> tabs.iterator());
        return tabs;
    }

    /** Returns the separator view attached to the coordinator's layout. */
    private View getPinnedTabsSeparatorView() {
        VerticalTabRailLayout layout = (VerticalTabRailLayout) mCoordinator.getView();
        return layout.getPinnedTabsSeparatorView();
    }

    /** Attaches the coordinator view, appends a tab card, and returns its spied layout manager. */
    private LinearLayoutManager addTabCardAndSpyLayoutManager(int tabId) {
        mActivity.setContentView(mCoordinator.getView());

        ViewGroup view = (ViewGroup) mCoordinator.getView();
        TabListRecyclerView recyclerView = view.findViewById(R.id.tab_list_recycler_view);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recyclerView.getAdapter();
        assertNotNull(adapter);

        PropertyModel model =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_VERTICAL_TAB)
                        .with(CardProperties.CARD_TYPE, CardProperties.ModelType.TAB)
                        .with(TabProperties.TAB_ID, tabId)
                        .build();
        adapter.getModelList().add(new MVCListAdapter.ListItem(UiType.TAB, model));

        LinearLayoutManager layoutManager = (LinearLayoutManager) recyclerView.getLayoutManager();
        recyclerView.setLayoutManager(null);
        assertNotNull(layoutManager);
        LinearLayoutManager spyLayoutManager = spy(layoutManager);
        recyclerView.setLayoutManager(spyLayoutManager);
        return spyLayoutManager;
    }

    private void injectCachedMenuCoordinators() {
        mCoordinator.setTabStripContextMenuCoordinatorForTesting(mTabStripContextMenuCoordinator);
        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);
        mCoordinator.setTabGroupContextMenuCoordinatorForTesting(mTabGroupContextMenuCoordinator);
    }

    private void verifyCachedMenuCoordinatorsCleared() {
        InOrder stripMenuOrder = inOrder(mTabStripContextMenuCoordinator);
        stripMenuOrder.verify(mTabStripContextMenuCoordinator).dismiss();
        stripMenuOrder.verify(mTabStripContextMenuCoordinator).destroy();
        assertNull(
                "The tab strip context menu reference must be nullified.",
                mCoordinator.getTabStripContextMenuCoordinatorForTesting());

        verify(mTabContextMenuCoordinator).dismiss();
        assertNull(
                "The tab context menu reference must be nullified.",
                mCoordinator.getTabContextMenuCoordinatorForTesting());

        InOrder groupMenuOrder = inOrder(mTabGroupContextMenuCoordinator);
        groupMenuOrder.verify(mTabGroupContextMenuCoordinator).dismiss();
        groupMenuOrder.verify(mTabGroupContextMenuCoordinator).destroy();
        assertNull(
                "The tab group context menu coordinator reference must be nullified.",
                mCoordinator.getTabGroupContextMenuCoordinatorForTesting());
    }

    /** Helper method to instantiate {@link VerticalTabListCoordinator} for testing. */
    private void createCoordinator() {
        VerticalTabListCoordinator.setTabSwitcherDragHandlerSupplierForTesting(
                () -> {
                    mDragHandlerCreationCount.incrementAndGet();
                    return mTabSwitcherDragHandler;
                });

        when(mTabSwitcherDragHandler.startTabDragAction(any(), any(), any(), any()))
                .thenReturn(true);
        when(mTabSwitcherDragHandler.startGroupDragAction(any(), any(), any(), any()))
                .thenReturn(true);

        mCollapseController = createCollapseController();
        mCoordinator =
                new VerticalTabListCoordinator(
                        mActivity,
                        mTabModelSelector,
                        mProfile,
                        mVerticalTabsActionDelegate,
                        mWindowAndroid,
                        mActivityResultTracker,
                        mMultiInstanceManager,
                        mSnackbarManager,
                        mDesktopWindowStateManager,
                        mShareDelegateSupplier,
                        mDataSharingTabManager,
                        mIsVerticalTabsActiveSupplier,
                        mVerticalTabsWidthSupplier,
                        /* canActivateTabLayoutToggleMenuSupplier= */ null,
                        mTabHoverCardViewStub,
                        mTabGroupHoverCardViewStub,
                        mTabContentManagerSupplier,
                        mUndoBarThrottle,
                        mBrowserControlsStateProvider,
                        mBackPressManager,
                        mDragHandlerManager,
                        () -> mTabWindowManager,
                        mCollapseController);
        mCollapseController.setRailStateChangeDelegate(mMockRailStateChangeDelegate);
    }

    private VerticalTabRailCollapseController createCollapseController() {
        return new VerticalTabRailCollapseController(
                state -> mCoordinator.setRailCollapseState(state),
                enabled -> mCoordinator.setCollapseButtonEnabled(enabled),
                mWindowAndroid,
                mProfile);
    }

    private void createCoordinatorWithoutMockDragHandlers() {
        mCollapseController = createCollapseController();
        mCoordinator =
                new VerticalTabListCoordinator(
                        mActivity,
                        mTabModelSelector,
                        mProfile,
                        mVerticalTabsActionDelegate,
                        mWindowAndroid,
                        mActivityResultTracker,
                        mMultiInstanceManager,
                        mSnackbarManager,
                        mDesktopWindowStateManager,
                        mShareDelegateSupplier,
                        mDataSharingTabManager,
                        mIsVerticalTabsActiveSupplier,
                        mVerticalTabsWidthSupplier,
                        /* canActivateTabLayoutToggleMenuSupplier= */ null,
                        mTabHoverCardViewStub,
                        mTabGroupHoverCardViewStub,
                        mTabContentManagerSupplier,
                        mUndoBarThrottle,
                        mBrowserControlsStateProvider,
                        mBackPressManager,
                        mDragHandlerManager,
                        () -> mTabWindowManager,
                        mCollapseController);
        mCollapseController.setRailStateChangeDelegate(mMockRailStateChangeDelegate);
    }

    /** Helper method to create a basic mock {@link Tab} with initialized state and URL. */
    private Tab prepareMockTab(Tab tab, int id) {
        when(tab.getId()).thenReturn(id);
        when(tab.isInitialized()).thenReturn(true);
        when(tab.getTitle()).thenReturn("Tab " + id);
        when(tab.getUrl()).thenReturn(MOCK_URL);
        when(tab.getUserDataHost()).thenReturn(new UserDataHost());
        return tab;
    }

    /** Helper method to create a mock pinned {@link Tab} and wire it into {@link #mTabModel}. */
    private void prepareMockPinnedTab(Tab tab, int id, int index) {
        Tab preparedTab = prepareMockTab(tab, id);
        when(preparedTab.getIsPinned()).thenReturn(true);
        when(mTabModel.getTabById(id)).thenReturn(preparedTab);
        when(mTabModel.getTabAt(index)).thenReturn(preparedTab);
        when(mTabModel.indexOf(preparedTab)).thenReturn(index);
    }

    /** Helper method to manufacture synthetic {@link MotionEvent} objects for touch testing. */
    private MotionEvent obtainMotionEvent(int action, float x, float y) {
        // We get the current time since Android rejects times that are 0 or in the past.
        // When the finger/mouse first touches the screen.
        long downTime = SystemClock.uptimeMillis();
        // When the specific event happens (finger down, lift finger, etc.).
        long eventTime = SystemClock.uptimeMillis();

        // Manually create a fake event.
        return MotionEvent.obtain(
                /* downTime= */ downTime,
                /* eventTime= */ eventTime,
                /* action= */ action,
                /* x= */ x,
                /* y= */ y,
                /* metaState= */ 0);
    }

    /** Helper method to wire a spy {@link TabListRecyclerView} populated with a mock tab. */
    private TabListRecyclerView setupMockRecyclerViewWithTab(Tab tab, int tabId) {
        // Mock the backend model.
        Tab mockTab = prepareMockTab(tab, tabId);
        when(mTabModel.getTabById(tabId)).thenReturn(mockTab);

        RecyclerView.LayoutParams layoutParams = new RecyclerView.LayoutParams(0, 0);
        when(mMockChildView.getLayoutParams()).thenReturn(layoutParams);

        createCoordinator();
        ViewGroup container = (ViewGroup) mCoordinator.getView();
        TabListRecyclerView realRecyclerView = container.findViewById(R.id.tab_list_recycler_view);

        // Populate the real UI list dataset with a placeholder tab item data properties bundle.
        SimpleRecyclerViewAdapter adapter =
                (SimpleRecyclerViewAdapter) realRecyclerView.getAdapter();
        PropertyModel tabPropertyModel = new PropertyModel(TabProperties.ALL_KEYS_VERTICAL_TAB);
        tabPropertyModel.set(TabProperties.TAB_ID, tabId);
        adapter.getModelList().add(new MVCListAdapter.ListItem(UiType.TAB, tabPropertyModel));

        // Wrap the real inflated Recycler View in a spy.
        return spy(realRecyclerView);
    }

    /** Asserts that performing a right click on the view does not instantiate context menu. */
    private void assertContextClickDoesNotLaunchEmptySpaceContextMenu(View targetView) {
        assertNotNull("Target view must not be null.", targetView);
        assertNull(
                "Context menu coordinator should start as null.",
                mCoordinator.getTabStripContextMenuCoordinatorForTesting());

        // Simulate a right-click context interaction.
        targetView.performContextClick();

        // The listener must consume the event, meaning the menu coordinator stays null.
        assertNull(
                "Right-clicking this view should not instantiate the context menu coordinator.",
                mCoordinator.getTabStripContextMenuCoordinatorForTesting());
    }

    /** Asserts that performing a right click on the view instantiates context menu. */
    private void assertEmptySpaceContextMenuRightClick(View targetView) {
        assertNotNull("Target view for context click must not be null.", targetView);
        assertNull(
                "Context menu coordinator should start as null.",
                mCoordinator.getTabStripContextMenuCoordinatorForTesting());

        // Simulate a right-click context interaction.
        targetView.performContextClick();

        assertNotNull(
                "Right click should instantiate the context menu coordinator.",
                mCoordinator.getTabStripContextMenuCoordinatorForTesting());
    }

    /** Asserts that long-pressing a view instantiates the context menu coordinator. */
    private void assertStandardViewLongPressLaunchesMenu(View targetView) {
        // Ensure the context menu coordinator reference starts fresh as null.
        assertNotNull("Target view for long press must not be null.", targetView);
        assertNull(
                "Context menu coordinator should start as null.",
                mCoordinator.getTabStripContextMenuCoordinatorForTesting());

        // Simulate touch down at coordinates (10, 10) inside the header container.
        MotionEvent downEvent = obtainMotionEvent(MotionEvent.ACTION_DOWN, 10f, 10f);

        // To simulate a touch on a normal view (not recycler view) so that its OnTouchListener
        // triggers, we call dispatchTouchEvent(downEvent).
        targetView.dispatchTouchEvent(downEvent);

        // Advance Robolectric's clock by 500ms to trigger the long-press gesture.
        ShadowLooper.idleMainLooper(500, TimeUnit.MILLISECONDS);

        assertNotNull(
                "Long press should instantiate the empty space context menu coordinator.",
                mCoordinator.getTabStripContextMenuCoordinatorForTesting());
    }

    /** Asserts that long-pressing empty space on the RecyclerView instantiates context menu. */
    private void assertRecyclerViewLongPressLaunchesEmptySpaceContextMenu(
            RecyclerView recyclerView) {
        assertNotNull("RecyclerView target for long press must not be null.", recyclerView);

        // Ensure the context menu coordinator reference starts fresh as null.
        assertNull(
                "Tab Strip Context menu coordinator should start as null.",
                mCoordinator.getTabStripContextMenuCoordinatorForTesting());

        // Simulate an action down at coordinates (250, 400).
        MotionEvent downEvent = obtainMotionEvent(MotionEvent.ACTION_DOWN, 250f, 400f);
        recyclerView.onInterceptTouchEvent(downEvent);

        // Advance Robolectric's clock by 500ms to trigger the long-press timeout.
        // This triggers the gestureDetector's long-press callback that we overrode.
        ShadowLooper.idleMainLooper(500, TimeUnit.MILLISECONDS);
        assertNotNull(
                "Long press on empty space should instantiate the context menu coordinator.",
                mCoordinator.getTabStripContextMenuCoordinatorForTesting());
    }

    /** Asserts that dispatching a touch updates the captured last touch point matrix. */
    private void assertViewTouchUpdatesLastTouchPoint(
            View targetView, int expectedX, int expectedY) {
        assertNotNull("Target view must not be null.", targetView);

        // Reset tracking coordinates to a baseline (0, 0).
        mCoordinator.getLastTouchPointForTesting().set(0, 0);

        // Simulate a touch down at local button coordinates (15, 25).
        MotionEvent downEvent =
                obtainMotionEvent(MotionEvent.ACTION_DOWN, (float) expectedX, (float) expectedY);
        targetView.dispatchTouchEvent(downEvent);

        // Verify that mLastTouchPoint successfully captured the localized touch matrix.
        Point savedPoint = mCoordinator.getLastTouchPointForTesting();
        assertEquals("X touch point should map local to the view bounds.", expectedX, savedPoint.x);
        assertEquals("Y touch point should map local to the view bounds.", expectedY, savedPoint.y);

        downEvent.recycle();
    }

    /** Creates a {@link PropertyModel} with keys needed for drag shadow binding. */
    private PropertyModel createTabPropertyModel() {
        return new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                .with(TabProperties.TAB_ACTION_STATE, TabActionState.CLOSABLE)
                .build();
    }

    /** Helper to retrieve {@link VerticalTabListItemTouchHelperCallback.OnDragOutListener}. */
    private VerticalTabListItemTouchHelperCallback.OnDragOutListener getOnDragOutListener() {
        VerticalTabListItemTouchHelperCallback callback =
                mCoordinator.getMainTouchHelperCallbackForTesting();
        assertNotNull("Touch helper callback must not be null.", callback);
        VerticalTabListItemTouchHelperCallback.OnDragOutListener listener =
                callback.getOnDragOutListenerForTesting();
        assertNotNull("OnDragOutListener must not be null.", listener);
        return listener;
    }

    /** Helper to retrieve the pinned grid's drag-out listener. */
    private VerticalTabListItemTouchHelperCallback.OnDragOutListener getPinnedOnDragOutListener() {
        VerticalTabListItemTouchHelperCallback.OnDragOutListener listener =
                getPinnedDragSurface().touchHelperCallback.getOnDragOutListenerForTesting();
        assertNotNull("Pinned OnDragOutListener must not be null.", listener);
        return listener;
    }

    /** Helper to retrieve the main list's drag surface. */
    private VerticalTabListCoordinator.DragSurface getMainDragSurface() {
        RecyclerView mainRecyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        VerticalTabListCoordinator.DragSurface surface =
                mCoordinator.getDragSurfaceForTesting(mainRecyclerView);
        assertNotNull("Main drag surface must not be null.", surface);
        return surface;
    }

    /** Helper to retrieve the pinned grid's drag surface. */
    private VerticalTabListCoordinator.DragSurface getPinnedDragSurface() {
        RecyclerView pinnedRecyclerView =
                mCoordinator.getView().findViewById(R.id.pinned_tabs_recycler_view);
        VerticalTabListCoordinator.DragSurface surface =
                mCoordinator.getDragSurfaceForTesting(pinnedRecyclerView);
        assertNotNull("Pinned drag surface must not be null.", surface);
        return surface;
    }

    /**
     * Builds a real {@link DragEvent}. ViewGroup#dispatchDragEvent reads its package-private fields
     * directly, so a mock cannot be dispatched through a view hierarchy.
     */
    private static DragEvent createDragEvent(int action, float x, float y) {
        return DragEventBuilder.newBuilder().setAction(action).setX(x).setY(y).build();
    }

    /** Helper to retrieve the single non-originating delegate installed at startup. */
    private TabSwitcherDragHandler.DragHandlerDelegate captureNonOriginatingDelegate() {
        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> captor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce()).setDragHandlerDelegate(captor.capture());
        return captor.getAllValues().get(0);
    }

    /** Helper to construct a {@link SimpleRecyclerViewAdapter.ViewHolder} with model. */
    private SimpleRecyclerViewAdapter.ViewHolder createViewHolder(PropertyModel model) {
        View view = new View(mActivity);
        RecyclerView.LayoutParams lp = new RecyclerView.LayoutParams(100, 100);
        view.setLayoutParams(lp);
        SimpleRecyclerViewAdapter.ViewHolder viewHolder =
                new SimpleRecyclerViewAdapter.ViewHolder(view, /* binder= */ null);
        viewHolder.model = model;
        return viewHolder;
    }

    /** Helper to measure and lay out a {@link RecyclerView} synchronously. */
    private static void layOutRecyclerView(
            RecyclerView recyclerView, @Px int width, @Px int height) {
        recyclerView.setItemAnimator(null);
        int left = recyclerView.getLeft();
        int top = recyclerView.getTop();
        recyclerView.measure(
                View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY));
        recyclerView.layout(left, top, left + width, top + height);
    }

    /**
     * Populates {@code recyclerView} with a single item bound to {@code model}, lays it out so a
     * real adapter-backed {@link SimpleRecyclerViewAdapter.ViewHolder} is attached, and returns it.
     */
    private SimpleRecyclerViewAdapter.ViewHolder createAttachedViewHolder(
            RecyclerView recyclerView, @UiType int uiType, PropertyModel model) {
        model.set(TabProperties.RAIL_COLLAPSE_STATE, RailCollapseState.EXPANDED);
        SimpleRecyclerViewAdapter adapter = (SimpleRecyclerViewAdapter) recyclerView.getAdapter();
        assertNotNull(adapter);
        adapter.getModelList().clear();
        adapter.getModelList().add(new MVCListAdapter.ListItem(uiType, model));
        int width = recyclerView.getWidth() > 0 ? recyclerView.getWidth() : 100;
        int height = recyclerView.getHeight() > 0 ? recyclerView.getHeight() : 300;
        layOutRecyclerView(recyclerView, width, height);
        SimpleRecyclerViewAdapter.ViewHolder viewHolder =
                (SimpleRecyclerViewAdapter.ViewHolder)
                        recyclerView.findViewHolderForAdapterPosition(0);
        assertNotNull(viewHolder);
        return viewHolder;
    }

    /** Helper to wire mock tab group data into {@link TabModel}. */
    private void setupMockTabGroup(TabGroupId groupId, List<Tab> tabsInGroup) {
        Tab firstTab = tabsInGroup.get(0);
        for (Tab tab : tabsInGroup) {
            when(tab.getTabGroupId()).thenReturn(groupId);
            when(mTabModel.getTabById(tab.getId())).thenReturn(tab);
            when(mTabModel.isTabInTabGroup(tab)).thenReturn(true);
        }
        when(mTabModel.containsTabGroup(groupId)).thenReturn(true);
        when(mTabModel.getTabsInGroup(groupId)).thenReturn(tabsInGroup);
        when(mTabModel.getTabCountForGroup(groupId)).thenReturn(tabsInGroup.size());
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(firstTab));
    }

    private Tab prepareAndShowHoverCard(Tab mockTab) {
        createCoordinator();
        Tab tab = prepareMockTab(mockTab, TAB_ID_1);
        when(mTabModelSelector.getTabById(TAB_ID_1)).thenReturn(tab);
        when(mTabModelSelector.getCurrentTabId()).thenReturn(TAB_ID_2);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab);

        TabHoverListener hoverListener = mCoordinator.getTabHoverListenerForTesting();
        assertNotNull(hoverListener);
        hoverListener.onTabHoverStateChanged(TAB_ID_1, mMockChildView, /* isHovered= */ true);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        verify(mTabHoverCardView).show(anyFloat(), anyFloat());

        // Clear initial hide() invocation from setup/setActive(false)
        clearInvocations(mTabHoverCardView);
        return tab;
    }

    /** Enables expand-on-hover and collapses the rail as the user would. */
    private void collapseRailByUser() {
        DeviceInfo.setIsDesktopForTesting(true);
        FeatureOverrides.overrideParam(
                ChromeFeatureList.ANDROID_VERTICAL_TABS, "expand_on_hover", true);
        mCollapseController.toggleCollapseState();
        mCoordinator.setRailCollapseState(RailCollapseState.COLLAPSED);
    }

    /**
     * Puts the rail in the only state {@link VerticalTabRailCollapseController} will collapse out
     * of on hover: a rail the user collapsed, currently expanded because the pointer is over it.
     *
     * <p>The expansion is driven through a real mouse hover, so {@link
     * VerticalTabRailHoverController} tracks the pointer as inside the rail.
     */
    private void hoverExpandRail() {
        collapseRailByUser();

        View containerView = mCoordinator.getView();
        containerView.layout(0, 0, 200, 500);
        containerView.findViewById(R.id.collapse_button).layout(0, 0, 200, 60);
        MotionEvent hoverEnter =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_HOVER_ENTER, 50f, 300f, 0);
        hoverEnter.setSource(InputDevice.SOURCE_MOUSE);
        containerView.dispatchGenericMotionEvent(hoverEnter);
        hoverEnter.recycle();
        ShadowLooper.idleMainLooper(
                VerticalTabRailHoverController.HOVER_DEBOUNCE_MS, TimeUnit.MILLISECONDS);
        assertEquals(
                RailCollapseState.EXPANDED_FOR_HOVERING,
                mCollapseController.getEffectiveRailCollapseState());

        mCoordinator.setRailCollapseState(RailCollapseState.EXPANDED_FOR_HOVERING);
        clearInvocations(mMockRailStateChangeDelegate);
    }

    /** Attaches the rail container to a window-backed parent for real drag dispatch. */
    private ViewGroup ensureRailDragParent() {
        View container = mCoordinator.getView();
        if (container.getParent() instanceof ViewGroup existingParent) {
            return existingParent;
        }
        FrameLayout parent = new FrameLayout(mActivity);
        View outsideTarget = new View(mActivity);
        outsideTarget.setOnDragListener((_, _) -> true);
        parent.addView(container);
        parent.addView(outsideTarget);
        mActivity.setContentView(parent);
        parent.layout(0, 0, 1000, 500);
        container.layout(0, 0, 200, 500);
        outsideTarget.layout(200, 0, 1000, 500);
        return parent;
    }

    /** Delivers a drag event to the rail container's drag listener, as the framework does. */
    private void dispatchToRailDragListener(int action) {
        ViewGroup parent = ensureRailDragParent();
        if (action == DragEvent.ACTION_DRAG_STARTED) {
            when(mTabSwitcherDragHandler.onDrag(any(), any())).thenReturn(true);
            parent.dispatchDragEvent(createDragEvent(DragEvent.ACTION_DRAG_STARTED, 50f, 300f));
        } else if (action == DragEvent.ACTION_DRAG_EXITED) {
            parent.dispatchDragEvent(createDragEvent(DragEvent.ACTION_DRAG_LOCATION, 50f, 300f));
            parent.dispatchDragEvent(createDragEvent(DragEvent.ACTION_DRAG_LOCATION, 500f, 300f));
        } else {
            parent.dispatchDragEvent(createDragEvent(action, 50f, 300f));
        }
    }

    @Test
    public void testMediatorOnLongPressTabItemEventListener_ShowsItemContextMenu() {
        TabListRecyclerView recyclerView = setupMockRecyclerViewWithTab(mMockTab1, TAB_ID_1);
        when(mMockChildView.getParent()).thenReturn(recyclerView);
        when(recyclerView.getChildAdapterPosition(mMockChildView)).thenReturn(0);

        when(mMockChildView.getWidth()).thenReturn(300);
        when(mMockChildView.getHeight()).thenReturn(100);
        doAnswer(
                        invocation -> {
                            int[] pos = invocation.getArgument(0);
                            pos[0] = 50;
                            pos[1] = 100;
                            return null;
                        })
                .when(mMockChildView)
                .getLocationInWindow(any());

        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);

        TabListMediator mediator = mCoordinator.getMediatorForTesting();
        var listener = mediator.getOnLongPressTabItemEventListenerForTesting();
        assertNotNull(listener);

        listener.onLongPressEvent(TAB_ID_1, mMockChildView);

        ArgumentCaptor<RectProvider> rectCaptor = ArgumentCaptor.forClass(RectProvider.class);
        ArgumentCaptor<AnchorInfo> anchorInfoCaptor = ArgumentCaptor.forClass(AnchorInfo.class);
        verify(mTabContextMenuCoordinator)
                .showMenu(rectCaptor.capture(), anchorInfoCaptor.capture());

        Rect bounds = rectCaptor.getValue().getRect();
        assertEquals(50, bounds.left);
        assertEquals(100, bounds.top);
        assertEquals(350, bounds.right);
        assertEquals(200, bounds.bottom);
        assertEquals(TAB_ID_1, anchorInfoCaptor.getValue().getAnchorTabId());
    }

    @Test
    public void testOnScrollStateChanged_DraggingDismissesContextMenus() {
        createCoordinator();
        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);
        mCoordinator.setTabStripContextMenuCoordinatorForTesting(mTabStripContextMenuCoordinator);
        mCoordinator.setTabGroupContextMenuCoordinatorForTesting(mTabGroupContextMenuCoordinator);

        RecyclerView.OnScrollListener scrollListener = mCoordinator.getOnScrollListenerForTesting();
        assertNotNull(scrollListener);

        scrollListener.onScrollStateChanged(
                mCoordinator.getRecyclerViewForTesting(), RecyclerView.SCROLL_STATE_DRAGGING);

        verify(mTabContextMenuCoordinator).dismiss();
        verify(mTabStripContextMenuCoordinator).dismiss();
        verify(mTabGroupContextMenuCoordinator).dismiss();
    }

    @Test
    public void testTouchDownOnRail_DismissesActiveContextMenus() {
        createCoordinator();
        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);
        mCoordinator.setTabStripContextMenuCoordinatorForTesting(mTabStripContextMenuCoordinator);
        mCoordinator.setTabGroupContextMenuCoordinatorForTesting(mTabGroupContextMenuCoordinator);

        MotionEvent downEvent = obtainMotionEvent(MotionEvent.ACTION_DOWN, 50f, 50f);
        mCoordinator.getView().dispatchTouchEvent(downEvent);
        downEvent.recycle();

        verify(mTabContextMenuCoordinator).dismiss();
        verify(mTabStripContextMenuCoordinator).dismiss();
        verify(mTabGroupContextMenuCoordinator).dismiss();
    }

    @Test
    public void testSplitMultiTouchQuickTapOnRail_DoesNotTriggerEmptySpaceLongPress() {
        createCoordinator();
        View container = mCoordinator.getView();
        assertNull(mCoordinator.getTabStripContextMenuCoordinatorForTesting());

        long now = SystemClock.uptimeMillis();
        // Simulate the raw split MotionEvents that Android's parent ViewGroup dispatches into
        // VerticalTabRailLayout#dispatchTouchEvent when Finger 1 was held outside the rail 2000ms
        // ago and Finger 2 taps the rail quickly (50ms tap). VerticalTabRailLayout normalizes the
        // downTime to Finger 2's eventTime so GestureDetector does not treat the tap as a long
        // press.
        MotionEvent splitDown =
                MotionEvent.obtain(
                        /* downTime= */ now - 2000L,
                        /* eventTime= */ now,
                        /* action= */ MotionEvent.ACTION_DOWN,
                        /* x= */ 50f,
                        /* y= */ 50f,
                        /* metaState= */ 0);
        container.dispatchTouchEvent(splitDown);
        splitDown.recycle();
        ShadowLooper.idleMainLooper();

        MotionEvent splitUp =
                MotionEvent.obtain(
                        /* downTime= */ now - 2000L,
                        /* eventTime= */ now + 50L,
                        /* action= */ MotionEvent.ACTION_UP,
                        /* x= */ 50f,
                        /* y= */ 50f,
                        /* metaState= */ 0);
        container.dispatchTouchEvent(splitUp);
        splitUp.recycle();

        assertNull(
                "A quick secondary-finger tap on the rail must not trigger a long-press menu.",
                mCoordinator.getTabStripContextMenuCoordinatorForTesting());
    }

    @Test
    public void testRightClickShowingContextMenu_DismissesExistingActiveContextMenus() {
        createCoordinator();
        mCoordinator.setTabContextMenuCoordinatorForTesting(mTabContextMenuCoordinator);
        mCoordinator.setTabStripContextMenuCoordinatorForTesting(mTabStripContextMenuCoordinator);
        mCoordinator.setTabGroupContextMenuCoordinatorForTesting(mTabGroupContextMenuCoordinator);

        // Simulate a right-click (context click) opening the empty-space context menu without a
        // touch ACTION_DOWN event.
        mCoordinator.getView().performContextClick();

        verify(mTabContextMenuCoordinator).dismiss();
        verify(mTabStripContextMenuCoordinator).dismiss();
        verify(mTabGroupContextMenuCoordinator).dismiss();
        verify(mTabStripContextMenuCoordinator).showMenu(any(), eq(false), eq(mActivity));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testShowEmptySpaceContextMenu_IgnoresCurrentModel() {
        when(mTabModel.isIncognitoBranded()).thenReturn(true);
        createCoordinator();
        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        mCoordinator.setTabStripContextMenuCoordinatorForTesting(mTabStripContextMenuCoordinator);

        mCoordinator.getView().performContextClick();

        verify(mTabStripContextMenuCoordinator).showMenu(any(), eq(true), eq(mActivity));
        verify(mEmptyTabModel, never()).isIncognitoBranded();
    }

    private void setupMockTabModelWithTabs(List<Tab> tabs, int initialSelectedIndex) {
        int[] currentIndex = new int[] {initialSelectedIndex};
        when(mTabModel.getCount()).thenReturn(tabs.size());
        when(mTabModel.iterator()).thenAnswer(inv -> tabs.iterator());
        when(mTabModel.index()).thenAnswer(inv -> currentIndex[0]);
        when(mTabModel.getTabAt(anyInt()))
                .thenAnswer(
                        inv -> {
                            int idx = inv.getArgument(0);
                            return idx >= 0 && idx < tabs.size() ? tabs.get(idx) : null;
                        });
        when(mTabModel.indexOf(any(Tab.class))).thenAnswer(inv -> tabs.indexOf(inv.getArgument(0)));
        for (Tab tab : tabs) {
            when(mTabModel.getTabById(tab.getId())).thenReturn(tab);
        }
        SettableNullableObservableSupplier<Tab> currentTabSupplier =
                ObservableSuppliers.createNullable();
        currentTabSupplier.set(
                initialSelectedIndex >= 0 && initialSelectedIndex < tabs.size()
                        ? tabs.get(initialSelectedIndex)
                        : null);
        when(mTabModel.getCurrentTabSupplier()).thenReturn(currentTabSupplier);
        doAnswer(
                        inv -> {
                            int newIndex = inv.getArgument(0);
                            currentIndex[0] = newIndex;
                            if (newIndex >= 0 && newIndex < tabs.size()) {
                                currentTabSupplier.set(tabs.get(newIndex));
                            }
                            return null;
                        })
                .when(mTabModel)
                .setIndex(anyInt(), anyInt());
        NextTabPolicySupplier nextTabPolicySupplier = mock(NextTabPolicySupplier.class);
        when(nextTabPolicySupplier.get()).thenReturn(NextTabPolicy.HIERARCHICAL);
        when(mTabModel.getNextTabPolicySupplier()).thenReturn(nextTabPolicySupplier);
    }

    @Test
    public void testOriginatingDrag_SelectedTabDraggedOut_DeselectsTab() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        Tab tab2 = prepareMockTab(mMockTab2, TAB_ID_2);
        setupMockTabModelWithTabs(List.of(tab1, tab2), 0);

        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, false);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();

        delegate.handleDragStart(mCoordinator.getView(), 0f, 0f);
        verify(mTabModel).setIndex(1, TabSelectionType.FROM_DRAG);
    }

    @Test
    public void testOriginatingDrag_NonSelectedTabDraggedOut_DoesNotDeselectTab() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        Tab tab2 = prepareMockTab(mMockTab2, TAB_ID_2);
        setupMockTabModelWithTabs(List.of(tab1, tab2), 1);

        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, false);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();

        delegate.handleDragStart(mCoordinator.getView(), 0f, 0f);
        // Deselect should not occur, so next tab (index 1) is never selected by deselect.
        verify(mTabModel, never()).setIndex(eq(1), anyInt());
    }

    @Test
    public void testOriginatingDrag_DragEnterAndExit_ReselectsAndDeselects() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        Tab tab2 = prepareMockTab(mMockTab2, TAB_ID_2);
        setupMockTabModelWithTabs(List.of(tab1, tab2), 0);

        createCoordinator();
        layOutLists(/* mainHeight= */ 300, /* pinnedHeight= */ 100);
        TabListRecyclerView mainRecyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, false);

        getOnDragOutListener()
                .onDragOut(
                        createAttachedViewHolder(mainRecyclerView, UiType.TAB, model),
                        /* dX= */ 100f,
                        /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();

        delegate.handleDragStart(mCoordinator.getView(), 50f, 150f);

        delegate.handleDragLocation(mCoordinator.getView(), 50f, 50f);
        verify(mTabModel).setIndex(1, TabSelectionType.FROM_DRAG);

        delegate.handleDragLocation(mCoordinator.getView(), 50f, 150f);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_DRAG);

        delegate.handleDragExit(mCoordinator.getView());
        verify(mTabModel, times(2)).setIndex(1, TabSelectionType.FROM_DRAG);
    }

    @Test
    public void testOriginatingDrag_ExternalDragEndCancelled_ReselectsTab() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        Tab tab2 = prepareMockTab(mMockTab2, TAB_ID_2);
        setupMockTabModelWithTabs(List.of(tab1, tab2), 0);

        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, false);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();
        assertFalse(delegate.isDragInProcess());

        delegate.handleDragStart(mCoordinator.getView(), 0f, 0f);
        verify(mTabModel).setIndex(1, TabSelectionType.FROM_DRAG);

        delegate.handleExternalDragEnd(
                mCoordinator.getView(), 0f, 0f, /* isOSNewWindowDrop= */ false);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_DRAG);
    }

    @Test
    public void testOriginatingDrag_ExternalDragEndReparented_KeepsNextTabSelected() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        Tab tab2 = prepareMockTab(mMockTab2, TAB_ID_2);
        setupMockTabModelWithTabs(List.of(tab1, tab2), 0);

        createCoordinator();
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, false);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();

        delegate.handleDragStart(mCoordinator.getView(), 0f, 0f);
        verify(mTabModel).setIndex(1, TabSelectionType.FROM_DRAG);

        delegate.handleExternalDragEnd(
                mCoordinator.getView(), 0f, 0f, /* isOSNewWindowDrop= */ true);
        verify(mTabModel, never()).setIndex(eq(0), anyInt());
    }

    @Test
    public void testOriginatingDrag_GroupDragContainingSelectedTab_DeselectsAndReselects() {
        TabGroupId tabGroupId = TabGroupId.generateNew();
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        Tab tab2 = prepareMockTab(mMockTab2, TAB_ID_2);
        Tab tab3 = prepareMockTab(mMockTab3, TAB_ID_3);
        setupMockTabGroup(tabGroupId, List.of(tab1, tab2));
        setupMockTabModelWithTabs(List.of(tab1, tab2, tab3), 0);
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(tab1, tab3));

        createCoordinator();
        layOutLists(/* mainHeight= */ 300, /* pinnedHeight= */ 100);
        TabListRecyclerView mainRecyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_GROUP_HEADER_ID, tabGroupId);
        model.set(TabProperties.IS_COLLAPSED, false);

        getOnDragOutListener()
                .onDragOut(
                        createAttachedViewHolder(mainRecyclerView, UiType.TAB_GROUP, model),
                        /* dX= */ 100f,
                        /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();

        delegate.handleDragStart(mCoordinator.getView(), 50f, 150f);

        delegate.handleDragLocation(mCoordinator.getView(), 50f, 50f);
        verify(mTabModel).setIndex(2, TabSelectionType.FROM_DRAG);

        delegate.handleDragLocation(mCoordinator.getView(), 50f, 150f);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_DRAG);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testOriginatingDrag_GroupDragContainingSelectedTab_IgnoresCurrentModel() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        Tab tab2 = prepareMockTab(mMockTab2, TAB_ID_2);
        Tab tab3 = prepareMockTab(mMockTab3, TAB_ID_3);
        setupMockTabGroup(TAB_GROUP_ID, List.of(tab1, tab2));
        setupMockTabModelWithTabs(List.of(tab1, tab2, tab3), 0);
        when(mTabModel.getRepresentativeTabList()).thenReturn(List.of(tab1, tab3));

        createCoordinator();
        layOutLists(/* mainHeight= */ 300, /* pinnedHeight= */ 100);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mEmptyTabModel);
        TabListRecyclerView mainRecyclerView =
                mCoordinator.getView().findViewById(R.id.tab_list_recycler_view);
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);
        model.set(TabProperties.IS_COLLAPSED, false);

        getOnDragOutListener()
                .onDragOut(
                        createAttachedViewHolder(mainRecyclerView, UiType.TAB_GROUP, model),
                        /* dX= */ 100f,
                        /* dY= */ 50f);
        verify(mTabSwitcherDragHandler).startGroupDragAction(any(), eq(TAB_GROUP_ID), any(), any());

        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(mDragHandlerDelegateCaptor.capture());
        DragHandlerDelegate delegate = mDragHandlerDelegateCaptor.getValue();

        delegate.handleDragStart(mCoordinator.getView(), 50f, 150f);

        delegate.handleDragLocation(mCoordinator.getView(), 50f, 50f);
        verify(mTabModel).setIndex(2, TabSelectionType.FROM_DRAG);

        delegate.handleDragLocation(mCoordinator.getView(), 50f, 150f);
        verify(mTabModel).setIndex(0, TabSelectionType.FROM_DRAG);
        verify(mEmptyTabModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    public void testSetInTransition_RequestsLayout() {
        createCoordinator();
        VerticalPinnedTabListRecyclerView pinnedRecyclerView =
                mCoordinator.getView().findViewById(R.id.pinned_tabs_recycler_view);
        layOutRecyclerView(pinnedRecyclerView, /* width= */ 100, /* height= */ 100);
        assertFalse(pinnedRecyclerView.isLayoutRequested());

        // Transition start requests layout so offscreen pinned tabs are attached before
        // ChangeBounds captures start values.
        mCoordinator.setInTransition(true);
        assertTrue(pinnedRecyclerView.isLayoutRequested());

        layOutRecyclerView(pinnedRecyclerView, /* width= */ 100, /* height= */ 100);
        assertFalse(pinnedRecyclerView.isLayoutRequested());

        // Redundant update does not request layout.
        mCoordinator.setInTransition(true);
        assertFalse(pinnedRecyclerView.isLayoutRequested());

        // Transition end triggers layout to recycle extra items back to viewport bounds.
        mCoordinator.setInTransition(false);
        assertTrue(pinnedRecyclerView.isLayoutRequested());
    }

    /**
     * Starts a rail drag out of the main list with the given start result and returns the delegate
     * last installed on the handler: the originating delegate if the drag started, otherwise the
     * non-originating one it was reset to.
     */
    private TabSwitcherDragHandler.DragHandlerDelegate dragOutMainList(boolean dragStarts) {
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, false);
        when(mTabSwitcherDragHandler.startTabDragAction(any(), any(), any(), any()))
                .thenReturn(dragStarts);

        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        return delegateCaptor.getValue();
    }

    @Test
    public void testExternalDragObserver_NotifiedOnStartAndEnd() {
        prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(mMockTab1);
        createCoordinator();
        VerticalTabListCoordinator.ExternalDragObserver observer =
                mock(VerticalTabListCoordinator.ExternalDragObserver.class);
        mCoordinator.setExternalDragObserver(observer);

        TabSwitcherDragHandler.DragHandlerDelegate delegate =
                dragOutMainList(/* dragStarts= */ true);

        verify(observer).onExternalDragStarted();
        verify(observer, never()).onExternalDragEnded();
        assertTrue(mCoordinator.isExternalDragInProgress());

        delegate.handleExternalDragEnd(
                mCoordinator.getView(), 0f, 0f, /* isOSNewWindowDrop= */ false);

        verify(observer).onExternalDragEnded();
        assertFalse(mCoordinator.isExternalDragInProgress());
    }

    @Test
    public void testExternalDragObserver_PinnedList_NotifiedOnStart() {
        prepareMockPinnedTab(mMockTab1, TAB_ID_1, 0);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getPinnedTabsCount()).thenReturn(1);
        createCoordinator();
        VerticalTabListCoordinator.ExternalDragObserver observer =
                mock(VerticalTabListCoordinator.ExternalDragObserver.class);
        mCoordinator.setExternalDragObserver(observer);
        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        model.set(TabProperties.IS_PINNED, true);
        when(mTabSwitcherDragHandler.startTabDragAction(any(), any(), any(), any()))
                .thenReturn(true);

        getPinnedOnDragOutListener()
                .onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        verify(observer).onExternalDragStarted();
        assertTrue(mCoordinator.isExternalDragInProgress());
    }

    @Test
    public void testExternalDragObserver_DragFailsToStart_NotNotified() {
        prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(mMockTab1);
        createCoordinator();
        VerticalTabListCoordinator.ExternalDragObserver observer =
                mock(VerticalTabListCoordinator.ExternalDragObserver.class);
        mCoordinator.setExternalDragObserver(observer);

        dragOutMainList(/* dragStarts= */ false);

        verify(observer, never()).onExternalDragStarted();
        verify(observer, never()).onExternalDragEnded();
        assertFalse(mCoordinator.isExternalDragInProgress());
    }

    @Test
    public void testExternalDragObserver_DestroyedMidDrag_NotifiedOfEnd() {
        prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(mMockTab1);
        createCoordinator();
        VerticalTabListCoordinator.ExternalDragObserver observer =
                mock(VerticalTabListCoordinator.ExternalDragObserver.class);
        mCoordinator.setExternalDragObserver(observer);
        dragOutMainList(/* dragStarts= */ true);

        mCoordinator.destroy();

        verify(observer).onExternalDragEnded();
        assertFalse(mCoordinator.isExternalDragInProgress());
    }

    @Test
    public void testExternalDragObserver_Cleared_NotNotified() {
        prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(mMockTab1);
        createCoordinator();
        VerticalTabListCoordinator.ExternalDragObserver observer =
                mock(VerticalTabListCoordinator.ExternalDragObserver.class);
        mCoordinator.setExternalDragObserver(observer);
        TabSwitcherDragHandler.DragHandlerDelegate delegate =
                dragOutMainList(/* dragStarts= */ true);
        mCoordinator.setExternalDragObserver(null);

        delegate.handleExternalDragEnd(
                mCoordinator.getView(), 0f, 0f, /* isOSNewWindowDrop= */ false);

        verify(observer, never()).onExternalDragEnded();
        // The drag is still tracked as ended.
        assertFalse(mCoordinator.isExternalDragInProgress());
    }

    private void layOutLists(int mainHeight, int pinnedHeight) {
        VerticalTabDragUtils.setLocationProviderForTesting(
                (view, out) -> {
                    int x = 0;
                    int y = 0;
                    for (View v = view; v != null; ) {
                        x += v.getLeft();
                        y += v.getTop();
                        Object parent = v.getParent();
                        if (parent instanceof View) {
                            v = (View) parent;
                        } else {
                            break;
                        }
                    }
                    out[0] = x;
                    out[1] = y;
                });
        View container = mCoordinator.getView();
        TabListRecyclerView mainRecyclerView = container.findViewById(R.id.tab_list_recycler_view);
        TabListRecyclerView pinnedRecyclerView =
                container.findViewById(R.id.pinned_tabs_recycler_view);
        int width = 100;
        int containerHeight = pinnedHeight + mainHeight + 100;
        container.layout(0, 0, width, containerHeight);
        pinnedRecyclerView.layout(0, 0, width, pinnedHeight);
        mainRecyclerView.layout(0, pinnedHeight, width, pinnedHeight + mainHeight);
    }

    // =============================================================================================
    // Expand-on-Hover Drag Tests
    // =============================================================================================

    /**
     * ACTION_DRAG_EXITED on the rail container means the pointer left the rail mid-drag. The rail
     * stays expanded until the drag is released away from it.
     */
    @Test
    public void testDragLeavesTheRail_KeepsAHoverExpandedRailUntilDragEnds() {
        createCoordinator();
        hoverExpandRail();

        dispatchToRailDragListener(DragEvent.ACTION_DRAG_STARTED);
        dispatchToRailDragListener(DragEvent.ACTION_DRAG_LOCATION);
        dispatchToRailDragListener(DragEvent.ACTION_DRAG_EXITED);
        verify(mMockRailStateChangeDelegate, never()).handleUserRequestedStateChange();

        dispatchToRailDragListener(DragEvent.ACTION_DRAG_ENDED);
        verify(mMockRailStateChangeDelegate).handleUserRequestedStateChange();
    }

    /** The hover controller observes each rail drag event before the drag handler does. */
    @Test
    public void testRailDragListener_HoverControllerObservesBeforeHandler() {
        createCoordinator();
        hoverExpandRail();
        dispatchToRailDragListener(DragEvent.ACTION_DRAG_STARTED);
        dispatchToRailDragListener(DragEvent.ACTION_DRAG_EXITED);
        clearInvocations(mTabSwitcherDragHandler);

        View container = mCoordinator.getView();
        DragEvent event = createDragEvent(DragEvent.ACTION_DRAG_ENDED, 0f, 0f);
        ensureRailDragParent().dispatchDragEvent(event);

        InOrder inOrder = inOrder(mMockRailStateChangeDelegate, mTabSwitcherDragHandler);
        inOrder.verify(mMockRailStateChangeDelegate).handleUserRequestedStateChange();
        inOrder.verify(mTabSwitcherDragHandler).onDrag(container, event);
    }

    /** A drop on the rail ends the drag with the pointer still over it, so it stays expanded. */
    @Test
    public void testDropOnRail_DoesNotCollapseAHoverExpandedRail() {
        createCoordinator();
        hoverExpandRail();

        dispatchToRailDragListener(DragEvent.ACTION_DRAG_STARTED);
        dispatchToRailDragListener(DragEvent.ACTION_DROP);
        dispatchToRailDragListener(DragEvent.ACTION_DRAG_ENDED);

        verify(mMockRailStateChangeDelegate, never()).handleUserRequestedStateChange();
    }

    /** ESC over the rail ends the drag without an exit, so the rail stays expanded. */
    @Test
    public void testEscOverRail_DoesNotCollapseAHoverExpandedRail() {
        createCoordinator();
        hoverExpandRail();

        dispatchToRailDragListener(DragEvent.ACTION_DRAG_STARTED);
        dispatchToRailDragListener(DragEvent.ACTION_DRAG_LOCATION);
        dispatchToRailDragListener(DragEvent.ACTION_DRAG_ENDED);

        verify(mMockRailStateChangeDelegate, never()).handleUserRequestedStateChange();
    }

    /**
     * A rail-originated drag installs a different delegate; leaving the rail must still keep it
     * expanded until the drag ends, since the hover controller is fed by the container listener,
     * not by either delegate.
     */
    @Test
    public void testDragLeavesTheRail_OriginatingDrag_KeepsAHoverExpandedRailUntilDragEnds() {
        setUpRailDragSource();
        createCoordinator();
        startRailDragAndCaptureDelegate();
        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(true);
        hoverExpandRail();

        dispatchToRailDragListener(DragEvent.ACTION_DRAG_STARTED);
        dispatchToRailDragListener(DragEvent.ACTION_DRAG_EXITED);
        verify(mMockRailStateChangeDelegate, never()).handleUserRequestedStateChange();

        dispatchToRailDragListener(DragEvent.ACTION_DRAG_ENDED);
        verify(mMockRailStateChangeDelegate).handleUserRequestedStateChange();
    }

    /** A drag from another window over a user-collapsed rail expands it for hovering. */
    @Test
    public void testExternalDragOverRail_ExpandsForHovering() {
        createCoordinator();
        collapseRailByUser();
        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);

        dispatchToRailDragListener(DragEvent.ACTION_DRAG_STARTED);
        dispatchToRailDragListener(DragEvent.ACTION_DRAG_LOCATION);
        ShadowLooper.idleMainLooper(
                VerticalTabRailHoverController.HOVER_DEBOUNCE_MS, TimeUnit.MILLISECONDS);

        assertEquals(
                RailCollapseState.EXPANDED_FOR_HOVERING,
                mCollapseController.getEffectiveRailCollapseState());
    }

    /** A drag from this window over a user-collapsed rail does not expand it. */
    @Test
    public void testDragFromThisWindowOverRail_StaysCollapsed() {
        createCoordinator();
        collapseRailByUser();
        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(true);

        dispatchToRailDragListener(DragEvent.ACTION_DRAG_STARTED);
        dispatchToRailDragListener(DragEvent.ACTION_DRAG_LOCATION);
        ShadowLooper.idleMainLooper(
                VerticalTabRailHoverController.HOVER_DEBOUNCE_MS, TimeUnit.MILLISECONDS);

        assertEquals(
                RailCollapseState.COLLAPSED, mCollapseController.getEffectiveRailCollapseState());
    }

    @Test
    public void testDropRegion_MainList() {
        setUpRailDragSource();
        createCoordinator();
        layOutLists(/* mainHeight= */ 300, /* pinnedHeight= */ 100);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DropRegion.IntraWindow",
                        VerticalTabListCoordinator.DropRegion.MAIN_LIST);

        startRailDragAndCaptureDelegate().handleDrop(mCoordinator.getView(), 50f, 150f);

        watcher.assertExpected();
    }

    @Test
    public void testDropRegion_OutsideBothLists() {
        setUpRailDragSource();
        createCoordinator();
        layOutLists(/* mainHeight= */ 300, /* pinnedHeight= */ 100);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DropRegion.IntraWindow",
                        VerticalTabListCoordinator.DropRegion.OUTSIDE_BOTH_LISTS);

        // Past the bottom of both lists: the rail's own margin, which still accepts the drop.
        startRailDragAndCaptureDelegate().handleDrop(mCoordinator.getView(), 50f, 5000f);

        watcher.assertExpected();
    }

    @Test
    public void testDropRegion_PinnedGrid() {
        setUpRailDragSource();
        createCoordinator();
        layOutLists(/* mainHeight= */ 300, /* pinnedHeight= */ 100);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.DropRegion.IntraWindow",
                        VerticalTabListCoordinator.DropRegion.PINNED_GRID);

        startRailDragAndCaptureDelegate().handleDrop(mCoordinator.getView(), 50f, 50f);

        watcher.assertExpected();
    }

    @Test
    public void testDropRegion_CrossWindowDropIsRecordedSeparately() {
        createCoordinator();
        layOutLists(/* mainHeight= */ 300, /* pinnedHeight= */ 100);
        // isDragSourceInstance() is false, so the drag came from another window.
        when(mTabSwitcherDragHandler.isDragSourceInstance()).thenReturn(false);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.VerticalTabs.DropRegion.CrossWindow",
                                VerticalTabListCoordinator.DropRegion.MAIN_LIST)
                        .expectNoRecords("Android.VerticalTabs.DropRegion.IntraWindow")
                        .build();

        captureNonOriginatingDelegate().handleDrop(mCoordinator.getView(), 50f, 150f);

        watcher.assertExpected();
    }

    /**
     * Stubs out what a rail-originated drag needs to get past {@code startTabDragAction}. Must run
     * before the coordinator is built.
     */
    private void setUpRailDragSource() {
        Tab tab1 = prepareMockTab(mMockTab1, TAB_ID_1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(tab1);
        when(mTabModel.isTabInTabGroup(tab1)).thenReturn(false);
    }

    /** Starts a rail-originated drag and returns the originating delegate it installed. */
    private TabSwitcherDragHandler.DragHandlerDelegate startRailDragAndCaptureDelegate() {
        when(mTabSwitcherDragHandler.startTabDragAction(any(), any(), any(), any()))
                .thenReturn(true);
        TabSwitcherDragHandler.DragHandlerDelegate nonOriginatingDelegate =
                captureNonOriginatingDelegate();

        PropertyModel model = createTabPropertyModel();
        model.set(TabProperties.TAB_ID, TAB_ID_1);
        getOnDragOutListener().onDragOut(createViewHolder(model), /* dX= */ 100f, /* dY= */ 50f);

        ArgumentCaptor<TabSwitcherDragHandler.DragHandlerDelegate> delegateCaptor =
                ArgumentCaptor.forClass(TabSwitcherDragHandler.DragHandlerDelegate.class);
        verify(mTabSwitcherDragHandler, atLeastOnce())
                .setDragHandlerDelegate(delegateCaptor.capture());
        TabSwitcherDragHandler.DragHandlerDelegate delegate = delegateCaptor.getValue();
        assertNotSame(
                "The drag did not start; this is still the non-originating delegate.",
                nonOriginatingDelegate,
                delegate);
        return delegate;
    }

    private View createCoordinatorAndGetTabSearchButton() {
        createCoordinator();
        View tabSearchButton = mCoordinator.getView().findViewById(R.id.tab_search_button);
        assertNotNull(tabSearchButton);
        return tabSearchButton;
    }

    /**
     * Creates the coordinator, asserts the tab search button is visible, clicks it, and verifies
     * the click is recorded and routed to exactly one of tab search or Hub search.
     */
    private void clickTabSearchButtonAndVerify(boolean expectTabSearch) {
        View tabSearchButton = createCoordinatorAndGetTabSearchButton();
        assertEquals(View.VISIBLE, tabSearchButton.getVisibility());
        UserActionTester userActionTester = new UserActionTester();
        tabSearchButton.performClick();
        verify(mVerticalTabsActionDelegate, times(expectTabSearch ? 1 : 0)).openTabSearch();
        verify(mVerticalTabsActionDelegate, times(expectTabSearch ? 0 : 1)).openHubSearch();
        assertTrue(
                userActionTester.getActions().contains("Android.VerticalTabs.SearchButtonClicked"));
        userActionTester.tearDown();
    }
}
