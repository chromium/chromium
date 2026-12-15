// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.BOTTOM_PADDING;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.FOCUS_TAB_INDEX_FOR_ACCESSIBILITY;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.INITIAL_SCROLL_INDEX;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.IS_CLIP_TO_PADDING;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.IS_CONTENT_SENSITIVE;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.IS_TABLET_OR_LANDSCAPE;
import static org.chromium.chrome.browser.tasks.tab_management.TabListContainerProperties.PAGE_KEY_LISTENER;
import static org.chromium.ui.test.util.MockitoHelper.doCallback;

import android.app.Activity;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.PopupWindow;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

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

import org.chromium.base.Callback;
import org.chromium.base.Token;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.actor.ui.ActorUiTabController;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.collaboration.messaging.MessagingBackendServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.hub.SingleChildViewManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.price_tracking.PriceTrackingUtilities;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.state.PersistedTabDataConfiguration;
import org.chromium.chrome.browser.tab_group_suggestion.GroupSuggestionsServiceFactory;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.TabListMode;
import org.chromium.chrome.browser.tab_ui.TabSwitcherCustomViewManager;
import org.chromium.chrome.browser.tab_ui.TabThumbnailView;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoBarThrottle;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tasks.tab_management.TabGridDialogMediator.DialogController;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.ParentOverrideSlot;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler.BackPressResult;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.ServiceStatus;
import org.chromium.components.collaboration.messaging.MessagingBackendService;
import org.chromium.components.data_sharing.DataSharingService;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.visited_url_ranking.url_grouping.GroupSuggestionsService;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.ChromePopupWindow;
import org.chromium.ui.widget.UiWidgetFactory;
import org.chromium.ui.widget.ViewRectProvider;

import java.util.Collections;
import java.util.List;
import java.util.function.BiConsumer;
import java.util.function.Supplier;

/**
 * Unit tests for {@link TabSwitcherPaneCoordinator}. These are mostly for coverage and to confirm
 * nothing will crash since the bulk of the behaviors from the coordinator are either unit tested by
 * classes hosted insider the coordinator or have to be verified in an integration test.
 */
@EnableFeatures({ChromeFeatureList.GLIC})
@DisableFeatures({TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS})
@RunWith(BaseRobolectricTestRunner.class)
public class TabSwitcherPaneCoordinatorUnitTest {

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private ProfileProvider mProfileProvider;
    @Mock private Profile mProfile;
    @Mock private TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJniMock;
    @Mock private TabContentManager mTabContentManager;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private ScrimManager mScrimManager;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private DataSharingService mDataSharingService;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private TabSwitcherMessageManager mMessageManager;
    @Mock private TabSwitcherResetHandler mResetHandler;
    @Mock private Callback<Integer> mOnTabClickedCallback;
    @Mock private FaviconHelper.Natives mFaviconHelperJniMock;
    @Mock private Tracker mTracker;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private DataSharingTabManager mDataSharingTabManager;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private CollaborationService mCollaborationService;
    @Mock private MessagingBackendService mMessagingBackendService;
    @Mock private ServiceStatus mServiceStatus;
    @Mock private EdgeToEdgeController mEdgeToEdgeController;
    @Mock private TabBookmarker mTabBookmarker;
    @Mock private BookmarkModel mBookmarkModel;
    @Mock private UndoBarThrottle mUndoBarThrottle;
    @Mock private TabGridContextMenuCoordinator mTabGridContextMenuCoordinator;
    @Mock private TabListGroupMenuCoordinator mTabListGroupMenuCoordinator;
    @Mock private PriceWelcomeMessageController mPriceWelcomeMessageController;
    @Mock private TabGroupSuggestionMessageService mTabGroupSuggestionMessageService;
    @Mock private GroupSuggestionsService mGroupSuggestionsService;
    @Mock private MultiInstanceOrchestrator mMultiInstanceOrchestrator;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private KeyboardVisibilityDelegate mKeyboardVisibilityDelegate;

    @Captor
    private ArgumentCaptor<MessageHostDelegate<Integer, Integer>> mMessageHostDelegateCaptor;

    private final SettableNonNullObservableSupplier<Boolean> mHubSearchBoxVisibilitySupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableMonotonicObservableSupplier<TabModel> mTabModelSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableNonNullObservableSupplier<Boolean> mIsVisibleSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean> mIsAnimatingSupplier =
            ObservableSuppliers.createNonNull(false);
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableNonNullObservableSupplier<TabBookmarker> mTabBookmarkerSupplier =
            ObservableSuppliers.createNonNull(mTabBookmarker);
    private final SettableNullableObservableSupplier<View> mOverlayViewSupplier =
            ObservableSuppliers.createNullable();

    private SingleChildViewManager mOverlayViewManager;
    private MockTabModel mTabModel;
    private Activity mActivity;
    private FrameLayout mRootView;
    private FrameLayout mContainerView;
    private FrameLayout mCoordinatorView;
    private TabSwitcherPaneCoordinator mCoordinator;
    private TabModelObserver mTabModelObserver;
    private boolean mDestroyed;

    @Before
    public void setUp() {
        UserPrefs.setPrefServiceForTesting(
                mProfile, PriceTrackingUtilities.createPrefServiceForTesting());
        // Required to allow SendTabToSelfTabCardLabelData to be initialized.
        PersistedTabDataConfiguration.setUseTestConfig(true);

        when(mFaviconHelperJniMock.init()).thenReturn(1L);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJniMock);

        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJniMock);
        when(mTabGroupSyncFeaturesJniMock.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);
        DataSharingServiceFactory.setForTesting(mDataSharingService);
        MessagingBackendServiceFactory.setForTesting(mMessagingBackendService);
        CollaborationServiceFactory.setForTesting(mCollaborationService);
        GroupSuggestionsServiceFactory.setGroupSuggestionsServiceForTesting(
                mGroupSuggestionsService);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(true);
        when(mCollaborationService.getServiceStatus()).thenReturn(mServiceStatus);

        TrackerFactory.setTrackerForTests(mTracker);

        when(mProfile.isNativeInitialized()).thenReturn(true);
        when(mProfile.isOffTheRecord()).thenReturn(false);
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);

        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(true);
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(true);
        GlicEnabling.setEnabledForTesting(false);
        ActorUiTabController.setActorUiSupportedForTesting(false);

        mTabModel = spy(new MockTabModel(mProfile, null));
        when(mTabModel.isTabStateInitialized()).thenReturn(true);
        mTabModelSupplier.set(mTabModel);

        BookmarkModel.setInstanceForTesting(mBookmarkModel);
        mHubSearchBoxVisibilitySupplier.set(false);
        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardVisibilityDelegate);

        mActivityScenarioRule.getScenario().onActivity(this::onActivityCreated);
    }

    private void onActivityCreated(Activity activity) {
        mActivity = activity;
        mRootView = new FrameLayout(activity);
        mCoordinatorView = new FrameLayout(activity);
        mContainerView = new FrameLayout(activity);
        mRootView.addView(mContainerView);
        mCoordinatorView.setId(R.id.coordinator);
        mRootView.addView(mCoordinatorView);
        FrameLayout overlayView = new FrameLayout(activity);
        mRootView.addView(overlayView);
        activity.setContentView(mRootView);
        when(mMessageManager.getPriceWelcomeMessageController())
                .thenReturn(mPriceWelcomeMessageController);
        when(mMessageManager.getTabGroupSuggestionMessageService())
                .thenReturn(mTabGroupSuggestionMessageService);

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.TabSwitcher.SetupRecyclerView.Time");
        mDestroyed = false;
        mCoordinator =
                new TabSwitcherPaneCoordinator(
                        activity,
                        mWindowAndroid,
                        mProfileProvider,
                        mTabModelSupplier,
                        mTabContentManager,
                        mBrowserControlsStateProvider,
                        mScrimManager,
                        mSnackbarManager,
                        mModalDialogManager,
                        mBottomSheetController,
                        mDataSharingTabManager,
                        mMessageManager,
                        mContainerView,
                        mResetHandler,
                        mIsVisibleSupplier,
                        mIsAnimatingSupplier,
                        mOnTabClickedCallback,
                        TabListMode.GRID,
                        /* supportsEmptyState= */ true,
                        /* onTabGroupCreation= */ null,
                        () -> {
                            mDestroyed = true;
                        },
                        mEdgeToEdgeSupplier,
                        /* desktopWindowStateManager= */ null,
                        /* shareDelegateSupplier= */ ObservableSuppliers.alwaysNull(),
                        mTabBookmarkerSupplier,
                        mUndoBarThrottle,
                        mOverlayViewSupplier::set,
                        /* tabSwitcherDragHandler= */ null,
                        mHubSearchBoxVisibilitySupplier,
                        mTabWindowManager);
        watcher.assertExpected();
        mOverlayViewManager = new SingleChildViewManager(overlayView, mOverlayViewSupplier);

        mCoordinator.initWithNative();

        mIsVisibleSupplier.set(true);

        verify(mMessageManager).registerMessageHostDelegate(mMessageHostDelegateCaptor.capture());
        verify(mMessageManager).bind(any(), any(), any(), any());

        ArgumentCaptor<TabModelObserver> tabModelObserverCaptor =
                ArgumentCaptor.forClass(TabModelObserver.class);
        verify(mTabModel, atLeastOnce()).addObserver(tabModelObserverCaptor.capture());
        mTabModelObserver = tabModelObserverCaptor.getValue();
    }

    DialogController showTabGridDialogWithTabs() {
        DialogController controller = mCoordinator.getTabGridDialogControllerForTesting();
        MockTab tab = MockTab.createAndInitialize(/* id= */ 1, mProfile);
        tab.setIsInitialized(true);
        int index = 0;
        mTabModel.addTab(
                tab, index, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        TabGroupId tabGroupId = TabGroupId.generateNew();
        tab.setTabGroupId(tabGroupId);
        when(mTabModel.getTabsInGroup(tabGroupId)).thenReturn(List.of(tab));
        controller.resetWithListOfTabs(Collections.singletonList(tab));

        return controller;
    }

    private void setUpTwoTabsAndSelectSecond(boolean stubRelatedTabs) {
        MockTab tab0 = MockTab.createAndInitialize(/* id= */ 1, mProfile);
        MockTab tab1 = MockTab.createAndInitialize(/* id= */ 2, mProfile);
        mTabModel.addTab(
                tab0,
                /* index= */ 0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_FOREGROUND);
        mTabModel.addTab(
                tab1,
                /* index= */ 1,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_FOREGROUND);
        if (stubRelatedTabs) {
            when(mTabModel.getRelatedTabList(/* tabId= */ 2)).thenReturn(List.of(tab1));
        }
        mTabModel.setIndex(1, TabSelectionType.FROM_USER);
        mCoordinator.resetWithListOfTabs(List.of(tab0, tab1));
    }

    @Test
    public void testResetWithListOfTabs_updatesMessages() {
        clearInvocations(mMessageManager);

        mCoordinator.resetWithListOfTabs(null);

        verify(mMessageManager).beforeReset();
        verify(mMessageManager).afterReset(0);
    }

    @Test
    public void testShowPreviewTabs_showsTabs() {
        MockTab tab = MockTab.createAndInitialize(/* id= */ 1, mProfile);
        mTabModel.addTab(
                tab,
                /* index= */ 0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_FOREGROUND);

        mCoordinator.showPreviewTabs(List.of(tab));

        TabListRecyclerView recyclerView = mActivity.findViewById(R.id.tab_list_recycler_view);
        assertEquals(1, recyclerView.getAdapter().getItemCount());
    }

    @Test
    public void testShowPreviewTabs_leavesMessagesAlone() {
        clearInvocations(mMessageManager);

        mCoordinator.showPreviewTabs(null);

        verify(mMessageManager, never()).beforeReset();
        verify(mMessageManager, never()).afterReset(anyInt());
    }

    @After
    public void tearDown() {
        mCoordinator.destroy();
        verify(mSnackbarManager, never()).destroy();
        // Force animation to complete.
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(mDestroyed);
        mOverlayViewManager.destroy();
    }

    @Test
    public void testShowTabListEditor() {
        NonNullObservableSupplier<Boolean> handlesBackPressSupplier =
                mCoordinator.getHandleBackPressChangedSupplier();
        assertFalse(handlesBackPressSupplier.get());

        mCoordinator.showTabListEditor();
        assertTrue(handlesBackPressSupplier.get());

        assertNotNull(mActivity.findViewById(R.id.selectable_list));
        verify(mSnackbarManager)
                .pushParentViewOverride(eq(ParentOverrideSlot.TAB_LIST_EDITOR), any(), isNull());

        assertEquals(BackPressResult.SUCCESS, mCoordinator.handleBackPress());
        assertFalse(handlesBackPressSupplier.get());

        assertNull(mActivity.findViewById(R.id.selectable_list));
        verify(mSnackbarManager).popParentViewOverride(eq(ParentOverrideSlot.TAB_LIST_EDITOR));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
    public void testSetInitialScrollIndexOffset() {
        setUpTwoTabsAndSelectSecond(/* stubRelatedTabs= */ false);

        mCoordinator.setInitialScrollIndexOffset();

        assertEquals(
                1,
                mCoordinator
                        .getContainerViewModelForTesting()
                        .get(INITIAL_SCROLL_INDEX)
                        .intValue());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_TAB_UI_REFACTOR,
        ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION
    })
    public void testSetInitialScrollIndexOffset_WithDataProvider() {
        setUpTwoTabsAndSelectSecond(/* stubRelatedTabs= */ false);

        mCoordinator.setInitialScrollIndexOffset();

        assertEquals(
                1,
                mCoordinator
                        .getContainerViewModelForTesting()
                        .get(INITIAL_SCROLL_INDEX)
                        .intValue());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
    public void testSetInitialScrollIndexOffset_RefactorDisabled() {
        setUpTwoTabsAndSelectSecond(/* stubRelatedTabs= */ true);

        mCoordinator.setInitialScrollIndexOffset();

        assertEquals(
                1,
                mCoordinator
                        .getContainerViewModelForTesting()
                        .get(INITIAL_SCROLL_INDEX)
                        .intValue());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
    public void testRequestAccessibilityFocusOnCurrentTab() {
        setUpTwoTabsAndSelectSecond(/* stubRelatedTabs= */ false);

        mCoordinator.requestAccessibilityFocusOnCurrentTab();

        assertEquals(
                1,
                mCoordinator
                        .getContainerViewModelForTesting()
                        .get(FOCUS_TAB_INDEX_FOR_ACCESSIBILITY)
                        .intValue());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
    public void testRequestAccessibilityFocusOnCurrentTab_RefactorDisabled() {
        setUpTwoTabsAndSelectSecond(/* stubRelatedTabs= */ true);

        mCoordinator.requestAccessibilityFocusOnCurrentTab();

        assertEquals(
                1,
                mCoordinator
                        .getContainerViewModelForTesting()
                        .get(FOCUS_TAB_INDEX_FOR_ACCESSIBILITY)
                        .intValue());
    }

    @Test
    @DisableFeatures({ChromeFeatureList.DATA_SHARING})
    public void testTabGridDialogVisibilitySupplier() {
        Supplier<Boolean> tabGridDialogVisibilitySupplier =
                mCoordinator.getTabGridDialogVisibilitySupplier();

        assertFalse(tabGridDialogVisibilitySupplier.get());

        DialogController controller = showTabGridDialogWithTabs();
        assertTrue(tabGridDialogVisibilitySupplier.get());

        controller.hideDialog(false);
        assertFalse(tabGridDialogVisibilitySupplier.get());
    }

    @Test
    public void testCustomViewManager() {
        TabSwitcherCustomViewManager.Delegate customViewManagerDelegate =
                mCoordinator.getTabSwitcherCustomViewManagerDelegate();
        assertNotNull(customViewManagerDelegate);

        FrameLayout customView = new FrameLayout(mActivity);
        customViewManagerDelegate.addCustomView(customView, null, false);
        boolean found = false;
        for (int i = 0; i < mContainerView.getChildCount(); i++) {
            if (mContainerView.getChildAt(i) == customView) {
                found = true;
            }
        }
        assertTrue("Did not find added custom view.", found);

        customViewManagerDelegate.removeCustomView(customView);
        found = false;
        for (int i = 0; i < mContainerView.getChildCount(); i++) {
            if (mContainerView.getChildAt(i) == customView) {
                found = true;
            }
        }
        assertFalse("Did not remove custom view", found);
    }

    @Test
    public void testShowTab() {
        @TabId int tabId = 1;
        MockTab tab = MockTab.createAndInitialize(tabId, mProfile);
        tab.setIsInitialized(true);
        int index = 0;
        mTabModel.addTab(
                tab, index, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        when(mTabModel.getRelatedTabList(tabId)).thenReturn(Collections.singletonList(tab));

        Bitmap bitmap = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);
        doCallback(2, (Callback<Bitmap> callback) -> callback.onResult(bitmap))
                .when(mTabContentManager)
                .getTabThumbnailWithCallback(eq(tabId), any(), any());
        mCoordinator.resetWithListOfTabs(Collections.singletonList(tab));

        TabListRecyclerView recyclerView = mActivity.findViewById(R.id.tab_list_recycler_view);
        // Manually size the view so that the children get added this is to work around robolectric
        // view testing limitations.
        recyclerView.measure(0, 0);
        recyclerView.layout(0, 0, 100, 1000);

        assertEquals(1, recyclerView.getAdapter().getItemCount());
        assertEquals(1, recyclerView.getChildCount());
        // This gets called three times
        // 1) Once when the fetcher is set.
        // 2) Twice due to thumbnail size changes on initial and repeat layout.
        verify(mTabContentManager, times(3)).getTabThumbnailWithCallback(eq(tabId), any(), any());

        TabThumbnailView thumbnailView = mActivity.findViewById(R.id.tab_thumbnail);
        assertNotNull(thumbnailView);
        assertFalse(thumbnailView.isPlaceholder());

        mIsVisibleSupplier.set(false);

        verify(mMessageManager, times(2)).unbind(any());

        mCoordinator.softCleanup();
        assertTrue(thumbnailView.isPlaceholder());

        mCoordinator.hardCleanup();
        assertEquals(0, recyclerView.getAdapter().getItemCount());
        // Don't assert on the actual child count, robolectric isn't removing the child view for
        // some reason.
    }

    @Test
    public void testEdgeToEdgePadAdjuster() {
        int originalPadding = mCoordinator.getContainerViewModelForTesting().get(BOTTOM_PADDING);
        var padAdjuster = mCoordinator.getEdgeToEdgePadAdjusterForTesting();
        assertNotNull("Pad adjuster should be created when feature enabled.", padAdjuster);

        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);
        verify(mEdgeToEdgeController).registerAdjuster(eq(padAdjuster));

        int bottomInsets = 50;
        padAdjuster.overrideBottomInset(bottomInsets);
        assertFalse(
                "Not clip to padding when bottom insets > 0",
                mCoordinator.getContainerViewModelForTesting().get(IS_CLIP_TO_PADDING));
        assertEquals(
                "Bottom insets should be added to the bottom padding.",
                originalPadding + bottomInsets,
                mCoordinator.getContainerViewModelForTesting().get(BOTTOM_PADDING));
    }

    @Test
    public void testSetTabSwitcherContentSensitivity() {
        PropertyModel containerViewModel = mCoordinator.getContainerViewModelForTesting();
        assertFalse(containerViewModel.get(IS_CONTENT_SENSITIVE));
        mCoordinator.setTabSwitcherContentSensitivity(/* contentIsSensitive= */ true);
        assertTrue(containerViewModel.get(IS_CONTENT_SENSITIVE));
        mCoordinator.setTabSwitcherContentSensitivity(/* contentIsSensitive= */ false);
        assertFalse(containerViewModel.get(IS_CONTENT_SENSITIVE));
    }

    @Test
    public void testOnLongPressOnTabCard_FeatureEnabled_NotGrouped() {
        View cardView = new View(mActivity);

        @TabId int tabId = 1;
        MockTab tab = MockTab.createAndInitialize(tabId, mProfile);
        mTabModel.addTab(tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);

        mCoordinator.onLongPressOnTabCard(
                mTabGridContextMenuCoordinator, mTabListGroupMenuCoordinator, tabId, cardView);
        verify(mTabGridContextMenuCoordinator)
                .showMenu(any(ViewRectProvider.class), eq(tabId), anyBoolean());
        verify(mTabListGroupMenuCoordinator, never())
                .showMenu(any(ViewRectProvider.class), any(), anyBoolean());
    }

    @Test
    public void testOnLongPressOnTabCard_FeatureEnabled_Grouped() {
        View cardView = new View(mActivity);

        @TabId int tabId = 1;
        Token groupId = Token.createRandom();

        MockTab tab = MockTab.createAndInitialize(tabId, mProfile);
        tab.setTabGroupId(TabGroupId.fromOptionalToken(groupId));
        mTabModel.addTab(tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);

        mCoordinator.onLongPressOnTabCard(
                mTabGridContextMenuCoordinator, mTabListGroupMenuCoordinator, tabId, cardView);
        verify(mTabGridContextMenuCoordinator, never()).showMenu(any(), anyInt(), anyBoolean());
        verify(mTabListGroupMenuCoordinator).showMenu(any(), eq(groupId), anyBoolean());
    }

    @Test
    public void testOnLongPressOnTabCard_FeatureEnabled_NullCardView() {
        @TabId int tabId = 1;
        MockTab tab = MockTab.createAndInitialize(tabId, mProfile);
        mTabModel.addTab(tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);

        mCoordinator.onLongPressOnTabCard(
                mTabGridContextMenuCoordinator, mTabListGroupMenuCoordinator, tabId, null);
        verify(mTabGridContextMenuCoordinator, never()).showMenu(any(), anyInt(), anyBoolean());
        verify(mTabListGroupMenuCoordinator, never()).showMenu(any(), any(), anyBoolean());
    }

    @Test
    public void testGetPageKeyListener() {
        assertNotNull(mCoordinator.getContainerViewModelForTesting().get(PAGE_KEY_LISTENER));
        DialogController controller = showTabGridDialogWithTabs();
        assertNotNull(
                mCoordinator
                        .getTabGridDialogCoordinatorForTesting()
                        .getModelForTesting()
                        .get(TabGridDialogProperties.PAGE_KEY_LISTENER));
        controller.hideDialog(false);
    }

    private void runWithMockColorPickerPopup(
            BiConsumer<DialogController, ChromePopupWindow> testBody) {
        UiWidgetFactory originalFactory = UiWidgetFactory.getInstance();
        UiWidgetFactory mockFactory = mock(UiWidgetFactory.class);
        ChromePopupWindow mockPopupWindow = mock(ChromePopupWindow.class);
        when(mockFactory.createPopupWindow(any())).thenReturn(mockPopupWindow);
        when(mockPopupWindow.getBackground()).thenReturn(new ColorDrawable(Color.WHITE));
        UiWidgetFactory.setInstance(mockFactory);

        try {
            DialogController controller = showTabGridDialogWithTabs();
            TabGridDialogCoordinator dialogCoordinator =
                    mCoordinator.getTabGridDialogCoordinatorForTesting();
            View colorIcon = mActivity.findViewById(R.id.tab_group_color_icon);
            assertNotNull(colorIcon);

            dialogCoordinator
                    .getModelForTesting()
                    .get(TabGridDialogProperties.COLOR_ICON_CLICK_LISTENER)
                    .onClick(colorIcon);

            testBody.accept(controller, mockPopupWindow);
        } finally {
            UiWidgetFactory.setInstance(originalFactory);
        }
    }

    @Test
    public void testColorPickerPopupIsTouchModalAndDismissedOnHide() {
        runWithMockColorPickerPopup(
                (controller, mockPopupWindow) -> {
                    verify(mockPopupWindow).setFocusable(true);
                    verify(mockPopupWindow).setTouchModal(true);
                    verify(mockPopupWindow).setOutsideTouchable(true);

                    controller.hideDialog(/* showAnimation= */ true);
                    verify(mockPopupWindow).dismiss();
                });
    }

    @Test
    public void testColorPickerPopupDismissedBeforeMediatorDestroy() {
        runWithMockColorPickerPopup(
                (controller, mockPopupWindow) -> {
                    ArgumentCaptor<PopupWindow.OnDismissListener> dismissListenerCaptor =
                            ArgumentCaptor.forClass(PopupWindow.OnDismissListener.class);
                    verify(mockPopupWindow).setOnDismissListener(dismissListenerCaptor.capture());

                    doAnswer(
                                    invocation -> {
                                        assertNotNull(mOverlayViewSupplier.get());
                                        verify(mKeyboardVisibilityDelegate, never())
                                                .removeKeyboardVisibilityListener(any());
                                        dismissListenerCaptor.getValue().onDismiss();
                                        return null;
                                    })
                            .when(mockPopupWindow)
                            .dismiss();

                    mCoordinator.getTabGridDialogCoordinatorForTesting().destroy();

                    verify(mockPopupWindow).dismiss();
                    assertNull(mOverlayViewSupplier.get());
                    verify(mKeyboardVisibilityDelegate).removeKeyboardVisibilityListener(any());

                    // Recreate the coordinator so #tearDown() does not double-destroy the dialog.
                    RobolectricUtil.runAllBackgroundAndUi();
                    mOverlayViewManager.destroy();
                    reset(mMessageManager);
                    onActivityCreated(mActivity);
                });
    }

    @Test
    public void testPriceMessageObserver() {
        verify(mPriceWelcomeMessageController).addObserver(any());

        reset(mPriceWelcomeMessageController);
        mCoordinator.destroy();
        verify(mPriceWelcomeMessageController).removeObserver(any());

        // Must recreate the coordinator to satisfy the #tearDown() assertions.
        reset(mMessageManager);
        onActivityCreated(mActivity);
    }

    @Test
    public void testRemovePriceMessageObserver_OnVisibilityChanged() {
        reset(mPriceWelcomeMessageController);
        mIsVisibleSupplier.set(false);
        verify(mPriceWelcomeMessageController).removeObserver(any());
    }

    @Test
    public void testPinnedTabStrip_FeatureEnabled() {
        assertNotNull(mCoordinator.getPinnedTabsCoordinatorForTesting());

        // Verify that the container is a LinearLayout.
        ViewGroup container = (ViewGroup) mContainerView.getChildAt(0);
        assertTrue(container instanceof FrameLayout);
        // Verify the children of the LinearLayout.
        assertEquals(2, container.getChildCount());
        FrameLayout pinnedTabsContainer = container.findViewById(R.id.pinned_tabs_container);
        FrameLayout tabListContainer = container.findViewById(R.id.tab_list_container);
        assertEquals(1, pinnedTabsContainer.getChildCount());
        assertEquals(1, tabListContainer.getChildCount());
        assertTrue(pinnedTabsContainer.getChildAt(0) instanceof TabListRecyclerView);
        assertTrue(tabListContainer.getChildAt(0) instanceof TabListRecyclerView);
    }

    @Test
    public void testTabModelObserver_didChangePinState_noPinnedTabs() {
        MockTab tab = new MockTab(1, mProfile);

        doReturn(0).when(mTabModel).getPinnedTabsCount();
        mHubSearchBoxVisibilitySupplier.set(true);

        mTabModelObserver.didChangePinState(tab);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertTrue(mHubSearchBoxVisibilitySupplier.get());
    }

    @Test
    public void testTabModelObserver_didChangePinState_withPinnedTabs_searchNotVisible() {
        MockTab tab = new MockTab(1, mProfile);

        doReturn(1).when(mTabModel).getPinnedTabsCount();
        mHubSearchBoxVisibilitySupplier.set(false);

        mTabModelObserver.didChangePinState(tab);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertFalse(mHubSearchBoxVisibilitySupplier.get());
    }

    @Test
    public void testComponentCallbacks_onConfigurationChanged() {
        PropertyModel containerViewModel = mCoordinator.getContainerViewModelForTesting();

        // Simulate landscape
        Configuration landscapeConfig = mActivity.getResources().getConfiguration();
        landscapeConfig.screenWidthDp = 1000; // a tablet width
        mCoordinator.getComponentsCallbacksForTesting().onConfigurationChanged(landscapeConfig);

        boolean isTabletOrLandscape = containerViewModel.get(IS_TABLET_OR_LANDSCAPE);
        assertTrue(isTabletOrLandscape);

        // Simulate portrait
        Configuration portraitConfig = mActivity.getResources().getConfiguration();
        portraitConfig.screenWidthDp = 400; // a phone width
        mCoordinator.getComponentsCallbacksForTesting().onConfigurationChanged(portraitConfig);

        isTabletOrLandscape = containerViewModel.get(IS_TABLET_OR_LANDSCAPE);
        assertFalse(isTabletOrLandscape);
    }

    @Test
    public void testGetTabGridDialogAnimationSourceView_UnknownGroup_ReturnsNull() {
        Token unknownGroupId = new Token(123L, 456L);
        doReturn(Collections.emptyList())
                .when(mTabModel)
                .getTabsInGroup(TabGroupId.fromOptionalToken(unknownGroupId));

        assertNull(mCoordinator.getTabGridDialogAnimationSourceView(unknownGroupId));
    }

    @Test
    public void testGetTabGridDialogAnimationSourceView_NoViewHolder_ReturnsNull() {
        // The recycler view has not been laid out, so no view holder exists for the card.
        TabGroupId tabGroupId = TabGroupId.generateNew();
        setUpTabInGroup(tabGroupId);

        assertNull(mCoordinator.getTabGridDialogAnimationSourceView(tabGroupId.getToken()));
    }

    @Test
    public void testGetTabGridDialogAnimationSourceView_ViewHolderExists_ReturnsView() {
        mIsVisibleSupplier.set(true);
        TabGroupId tabGroupId = TabGroupId.generateNew();
        setUpTabInGroup(tabGroupId);

        TabListRecyclerView recyclerView = mActivity.findViewById(R.id.tab_list_recycler_view);
        // Manually size the view so that the children get added this is to work around robolectric
        // view testing limitations.
        recyclerView.measure(0, 0);
        recyclerView.layout(0, 0, 100, 1000);
        assertEquals(1, recyclerView.getChildCount());
        assertNotNull(mCoordinator.getTabGridDialogAnimationSourceView(tabGroupId.getToken()));

        mIsVisibleSupplier.set(false);
    }

    @Test
    public void testDestroyClearsDetachedRecyclerViewChildren() {
        setUpTabInGroup(TabGroupId.generateNew());

        TabListRecyclerView recyclerView = mActivity.findViewById(R.id.tab_list_recycler_view);
        recyclerView.measure(0, 0);
        recyclerView.layout(0, 0, 100, 1000);
        assertEquals(1, recyclerView.getChildCount());

        mContainerView.removeAllViews();
        mCoordinator.destroy();

        assertEquals(0, recyclerView.getChildCount());
        assertNull(recyclerView.getAdapter());

        // Must recreate the coordinator to satisfy the #tearDown() assertions.
        reset(mMessageManager);
        onActivityCreated(mActivity);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TAB_SWITCHER_GROUP_SUGGESTIONS_ANDROID,
        ChromeFeatureList.GROUP_SUGGESTION_SERVICE
    })
    public void testShowGroupSuggestionsObserverRemovedAfterDestroy() {
        mIsVisibleSupplier.set(false);
        mIsAnimatingSupplier.set(true);
        mIsVisibleSupplier.set(true);

        mCoordinator.destroy();
        assertFalse(mIsAnimatingSupplier.hasObservers());

        // Must recreate the coordinator to satisfy the #tearDown() assertions.
        mIsAnimatingSupplier.set(false);
        reset(mMessageManager);
        onActivityCreated(mActivity);
    }

    @Test
    public void testHardCleanupClearsDetachedRecyclerViewChildren() {
        setUpTabInGroup(TabGroupId.generateNew());

        TabListRecyclerView recyclerView = mActivity.findViewById(R.id.tab_list_recycler_view);
        recyclerView.measure(0, 0);
        recyclerView.layout(0, 0, 100, 1000);
        assertEquals(1, recyclerView.getChildCount());

        mContainerView.removeAllViews();
        mCoordinator.hardCleanup();

        assertEquals(0, recyclerView.getChildCount());
        assertNotNull(recyclerView.getAdapter());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.TAB_SWITCHER_GROUP_SUGGESTIONS_ANDROID,
        ChromeFeatureList.GROUP_SUGGESTION_SERVICE
    })
    public void testShowGroupSuggestionsObserverRemovedOnHide() {
        mIsVisibleSupplier.set(false);
        clearInvocations(mGroupSuggestionsService);
        mIsAnimatingSupplier.set(true);
        mIsVisibleSupplier.set(true);

        mIsVisibleSupplier.set(false);
        mIsAnimatingSupplier.set(false);

        verify(mGroupSuggestionsService, never()).getCachedSuggestions(anyInt());
    }

    @Test
    public void testTabModelObserverReboundOnTabModelChange() {
        MockTabModel secondTabModel = spy(new MockTabModel(mProfile, null));
        when(secondTabModel.isTabStateInitialized()).thenReturn(true);

        mTabModelSupplier.set(secondTabModel);
        verify(mTabModel).removeObserver(mTabModelObserver);
        verify(secondTabModel).addObserver(mTabModelObserver);

        mCoordinator.destroy();
        verify(secondTabModel).removeObserver(mTabModelObserver);

        // Must recreate the coordinator to satisfy the #tearDown() assertions.
        mTabModelSupplier.set(mTabModel);
        reset(mMessageManager);
        onActivityCreated(mActivity);
    }

    @Test
    public void testDestroyUnregistersMessageHostDelegate() {
        MessageHostDelegate<Integer, Integer> delegate = mMessageHostDelegateCaptor.getValue();
        mCoordinator.destroy();
        verify(mMessageManager).unregisterMessageHostDelegate(delegate);

        // Must recreate the coordinator to satisfy the #tearDown() assertions.
        reset(mMessageManager);
        onActivityCreated(mActivity);
    }

    private void setUpTabInGroup(TabGroupId tabGroupId) {
        MockTab tab = MockTab.createAndInitialize(/* id= */ 1, mProfile);
        tab.setIsInitialized(true);
        mTabModel.addTab(
                tab,
                /* index= */ 0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_FOREGROUND);
        tab.setTabGroupId(tabGroupId);
        doReturn(true).when(mTabModel).isTabInTabGroup(tab);
        doReturn(List.of(tab)).when(mTabModel).getTabsInGroup(tabGroupId);
        doReturn(List.of(tab)).when(mTabModel).getRelatedTabList(1);
        mCoordinator.resetWithListOfTabs(List.of(tab));
    }
}
