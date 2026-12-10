// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management.archived_tabs;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.graphics.drawable.ColorDrawable;
import android.text.SpannableString;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.CallbackUtils;
import org.chromium.base.Token;
import org.chromium.base.UserDataHost;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator.LeaseReason;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.hub.PaneId;
import org.chromium.chrome.browser.hub.PaneManager;
import org.chromium.chrome.browser.tab.TabArchiveSettings;
import org.chromium.chrome.browser.tab_ui.OnTabSelectingListener;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorBase;
import org.chromium.chrome.browser.tabmodel.undo.UndoBarCallbackHost;
import org.chromium.chrome.browser.tasks.tab_management.TabActionListener;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.LifecycleObserver;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.NavigationProvider;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.TabListEditorController;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListItemOnClickListenerProvider;
import org.chromium.chrome.browser.tasks.tab_management.TabListRecyclerView;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.TabActionState;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherPaneBase;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.ParentOverrideSlot;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.OpeningSource;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.text.ChromeClickableSpan;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** Tests for {@link ArchivedTabsDialogCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ArchivedTabsDialogCoordinatorUnitTest {
    private static final Token TAB_GROUP_ID = Token.createRandom();
    private static final String TAB_GROUP_ID_STRING = TAB_GROUP_ID.toString();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.LENIENT);

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private ArchivedTabModelOrchestrator mArchivedTabModelOrchestrator;
    @Mock private TabModelSelectorBase mArchivedTabModelSelector;
    @Mock private TabModel mArchivedTabModel;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private TabContentManager mTabContentManager;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private TabListEditorCoordinator mTabListEditorCoordinator;
    @Mock private TabListEditorController mTabListEditorController;
    @Mock private TabCreator mRegularTabCreator;
    @Mock private BackPressManager mBackPressManager;
    @Mock private OnTabSelectingListener mOnTabSelectingListener;
    @Mock private TabArchiveSettings mTabArchiveSettings;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private EdgeToEdgeController mEdgeToEdgeController;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private PaneManager mPaneManager;
    @Mock private TabSwitcherPaneBase mTabSwitcherPaneBase;
    @Mock private TabGroupUiActionHandler mTabGroupUiActionHandler;
    @Mock private TabModel mCurrentTabModel;
    @Mock private Destroyable mOrchestratorLease;

    private Activity mActivity;
    private UserDataHost mArchivedTabModelUserDataHost;
    private ViewGroup mRootView;
    private ViewGroup mTabSwitcherView;
    private ArchivedTabsDialogCoordinator mCoordinator;
    private UserActionTester mUserActionTester;
    private final SettableNonNullObservableSupplier<Boolean> mTabStateInitializedSupplier =
            ObservableSuppliers.createNonNull(true);
    private final SettableNonNullObservableSupplier<Integer> mTabCountSupplier =
            ObservableSuppliers.createNonNull(1);
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier =
            ObservableSuppliers.createMonotonic();
    private final OneshotSupplierImpl<PaneManager> mPaneManagerSupplier =
            new OneshotSupplierImpl<>();
    private final OneshotSupplierImpl<TabGroupUiActionHandler> mTabGroupUiActionHandlerSupplier =
            new OneshotSupplierImpl<>();
    private final SettableMonotonicObservableSupplier<TabModel> mCurrentTabModelSupplier =
            ObservableSuppliers.createMonotonic();
    private @Nullable LifecycleObserver mTabListEditorLifecycleObserver;

    @Before
    public void setUp() {
        mUserActionTester = new UserActionTester();
        setUpMocks();
        mActivityScenarioRule.getScenario().onActivity(this::onActivity);
    }

    @After
    public void tearDown() {
        mUserActionTester.tearDown();
        mArchivedTabModelUserDataHost.destroy();
        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
    }

    private void onActivity(Activity activity) {
        mActivity = activity;
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mRootView = new FrameLayout(mActivity);
        mTabSwitcherView = new FrameLayout(mActivity);
        FrameLayout.LayoutParams layoutparams =
                new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        Gravity.CENTER_HORIZONTAL | Gravity.CENTER_VERTICAL);
        mTabSwitcherView.setLayoutParams(layoutparams);

        TabListRecyclerView recyclerView = new TabListRecyclerView(mActivity, null);
        recyclerView.setId(R.id.tab_list_recycler_view);
        mTabSwitcherView.addView(recyclerView);
        mPaneManagerSupplier.set(mPaneManager);
        mTabGroupUiActionHandlerSupplier.set(mTabGroupUiActionHandler);
        mCurrentTabModelSupplier.set(mCurrentTabModel);

        mCoordinator =
                new ArchivedTabsDialogCoordinator(
                        mActivity,
                        mArchivedTabModelOrchestrator,
                        mBrowserControlsStateProvider,
                        mTabContentManager,
                        mRootView,
                        mTabSwitcherView,
                        mSnackbarManager,
                        mRegularTabCreator,
                        mBackPressManager,
                        mTabArchiveSettings,
                        mModalDialogManager,
                        /* desktopWindowStateManager= */ null,
                        mEdgeToEdgeSupplier,
                        mTabGroupSyncService,
                        mPaneManagerSupplier,
                        mTabGroupUiActionHandlerSupplier,
                        mCurrentTabModelSupplier);
        mCoordinator.setTabListEditorCoordinatorForTesting(mTabListEditorCoordinator);
        recyclerView = new TabListRecyclerView(mActivity, null);
        recyclerView.setId(R.id.tab_list_recycler_view);
        ((ViewGroup) mCoordinator.getViewForTesting().findViewById(R.id.tab_list_editor_container))
                .addView(recyclerView);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {});
    }

    private void setUpMocks() {
        mArchivedTabModelUserDataHost = new UserDataHost();
        when(mArchivedTabModel.getUserDataHost()).thenReturn(mArchivedTabModelUserDataHost);
        when(mArchivedTabModel.iterator()).thenAnswer(inv -> Collections.emptyList().iterator());
        when(mArchivedTabModelOrchestrator.isTabStateInitialized())
                .thenAnswer(inv -> mTabStateInitializedSupplier.get());
        when(mArchivedTabModelOrchestrator.getTabStateInitializedSupplier())
                .thenReturn(mTabStateInitializedSupplier);
        when(mArchivedTabModelOrchestrator.acquireLease(anyInt())).thenReturn(mOrchestratorLease);

        when(mArchivedTabModelOrchestrator.getTabModelSelector())
                .thenReturn(mArchivedTabModelSelector);
        when(mArchivedTabModelSelector.getModel(/* incognito= */ false))
                .thenReturn(mArchivedTabModel);
        when(mArchivedTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(mCurrentTabModelSupplier);
        when(mArchivedTabModelOrchestrator.getTabCountSupplier()).thenReturn(mTabCountSupplier);

        when(mTabListEditorCoordinator.getController()).thenReturn(mTabListEditorController);
        doAnswer(
                        invocationOnMock -> {
                            mTabListEditorLifecycleObserver = invocationOnMock.getArgument(0);
                            return null;
                        })
                .when(mTabListEditorController)
                .setLifecycleObserver(any());
        doAnswer(
                        invocationOnMock -> {
                            if (mTabListEditorLifecycleObserver != null) {
                                mTabListEditorLifecycleObserver.willHide();
                                mTabListEditorLifecycleObserver.didHide();
                            }
                            return null;
                        })
                .when(mTabListEditorController)
                .hide();
        when(mTabListEditorController.handleBackPress())
                .thenReturn(BackPressHandler.BackPressResult.FAILURE);
    }

    @Test
    public void testShow() {
        mCoordinator.show(mOnTabSelectingListener);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(mRootView, mCoordinator.getViewForTesting().getParent());
        verify(mTabListEditorController).show(any(), eq(Collections.emptyList()), eq(null));
        verify(mTabListEditorController).setNavigationProvider(any());
        verify(mTabListEditorController, times(2)).setToolbarTitle("1 inactive item");
        verify(mBackPressManager).addHandler(any(), eq(BackPressHandler.Type.ARCHIVED_TABS_DIALOG));

        mTabCountSupplier.set(2);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabListEditorController).setToolbarTitle("2 inactive items");
    }

    @Test
    public void testShowWithSyncedTabGroups() {
        List<String> tabGroupSyncIds = new ArrayList<>(List.of(TAB_GROUP_ID_STRING));
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        SavedTabGroupTab savedTabGroupTab = new SavedTabGroupTab();
        savedTabGroup.savedTabs = new ArrayList<>(List.of(savedTabGroupTab));
        savedTabGroup.archivalTimeMs = System.currentTimeMillis();
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {TAB_GROUP_ID_STRING});
        when(mTabGroupSyncService.getGroup(TAB_GROUP_ID_STRING)).thenReturn(savedTabGroup);

        mCoordinator.show(mOnTabSelectingListener);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mTabListEditorController).show(any(), eq(tabGroupSyncIds), eq(null));
    }

    @Test
    public void testAddRemoveTab() {
        mCoordinator.show(mOnTabSelectingListener);
        RobolectricUtil.runAllBackgroundAndUi();

        // First verify a tab exists as the base condition for showing.
        verify(mTabListEditorController, times(2)).setToolbarTitle("1 inactive item");

        // Then add a second tab.
        mTabCountSupplier.set(2);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabListEditorController).setToolbarTitle("2 inactive items");

        // Then close both tabs.
        mTabCountSupplier.set(1);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabListEditorController, times(3)).setToolbarTitle("1 inactive item");

        mTabCountSupplier.set(0);

        // Allow animations to finish.
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mTabListEditorController).hide();
        assertEquals(0, mUserActionTester.getActionCount("Tabs.ArchivedTabsDialogExit"));
    }

    @Test
    public void testLifecycleObserverHidesDialog() {
        mCoordinator.show(mOnTabSelectingListener);
        RobolectricUtil.runAllBackgroundAndUi();

        mCoordinator.getTabListEditorLifecycleObserver().willHide();

        RobolectricUtil.runAllBackgroundAndUi();
        assertNull(mCoordinator.getViewForTesting().getParent());

        mCoordinator.getTabListEditorLifecycleObserver().didHide();
        verify(mTabListEditorController).setLifecycleObserver(null);
        verify(mBackPressManager).removeHandler(any());
    }

    @Test
    public void testDestroyHidesDialog() {
        when(mTabListEditorController.isVisible()).thenReturn(true);
        mCoordinator.show(mOnTabSelectingListener);
        RobolectricUtil.runAllBackgroundAndUi();

        mCoordinator.destroy();

        // Allow animations to finish.
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getViewForTesting().getParent());
        verify(mTabListEditorController).setLifecycleObserver(null);
        verify(mBackPressManager).removeHandler(any());
    }

    @Test
    public void testEdgeToEdgePadAdjuster() {
        EdgeToEdgePadAdjuster padAdjuster = mCoordinator.getEdgeToEdgePadAdjusterForTesting();
        assertNotNull("Pad adjuster should be created when feature enabled.", padAdjuster);

        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);
        verify(mEdgeToEdgeController).registerAdjuster(eq(padAdjuster));

        FrameLayout buttonContainer = mCoordinator.getCloseAllTabsButtonContainer();

        int bottomInset = 100;
        padAdjuster.overrideBottomInset(bottomInset);
        assertEquals(bottomInset, buttonContainer.getPaddingBottom());
        assertTrue("clipToPadding should not change.", buttonContainer.getClipToPadding());

        padAdjuster.overrideBottomInset(0);
        assertEquals(0, buttonContainer.getPaddingBottom());
        assertTrue("clipToPadding should not change.", buttonContainer.getClipToPadding());
    }

    @Test
    public void testGridCardOnClickProvider_restoreTabGroup() {
        SavedTabGroup savedTabGroupBefore = new SavedTabGroup();
        savedTabGroupBefore.syncId = TAB_GROUP_ID_STRING;

        SavedTabGroup savedTabGroupAfter = new SavedTabGroup();
        savedTabGroupAfter.syncId = TAB_GROUP_ID_STRING;
        savedTabGroupAfter.localId = new LocalTabGroupId(TabGroupId.fromRawToken(TAB_GROUP_ID));

        when(mPaneManager.getPaneForId(PaneId.TAB_SWITCHER)).thenReturn(mTabSwitcherPaneBase);
        when(mPaneManager.getDefaultPane()).thenReturn(mTabSwitcherPaneBase);
        when(mTabGroupSyncService.getGroup(TAB_GROUP_ID_STRING))
                .thenReturn(savedTabGroupBefore)
                .thenReturn(savedTabGroupBefore)
                .thenReturn(savedTabGroupAfter);
        when(mCurrentTabModel.containsTabGroup(TabGroupId.fromOptionalToken(TAB_GROUP_ID)))
                .thenReturn(true);
        when(mTabListEditorController.isVisible()).thenReturn(true);

        // Show the dialog.
        mCoordinator.show(mOnTabSelectingListener);

        // Run the click listener.
        TabListItemOnClickListenerProvider provider =
                mCoordinator.getTabListItemOnClickListenerProviderForTesting();
        TabActionListener listener = provider.onTabGroupClicked(TAB_GROUP_ID_STRING);
        listener.run(new View(mActivity), TAB_GROUP_ID_STRING, /* triggeringMotion= */ null);

        verify(mTabGroupUiActionHandler)
                .openTabGroup(TAB_GROUP_ID_STRING, OpeningSource.OPENED_FROM_REVISIT_UI);

        // Assert the dialog is hidden and destroyed.
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mCoordinator.getViewForTesting().getParent());
        verify(mTabListEditorController).setLifecycleObserver(null);
        verify(mBackPressManager).removeHandler(any());

        // Assert that the tab group has a request to open from GTS.
        verify(mTabSwitcherPaneBase).requestOpenTabGroupDialog(TAB_GROUP_ID);
        assertEquals(0, mUserActionTester.getActionCount("Tabs.ArchivedTabsDialogExit"));
    }

    @Test
    public void testCloseAllTabsButtonBackgroundColor() {
        mCoordinator.show(mOnTabSelectingListener);
        RobolectricUtil.runAllBackgroundAndUi();

        FrameLayout buttonContainer = mCoordinator.getCloseAllTabsButtonContainer();
        assertEquals(
                SemanticColorUtils.getColorSurface(mActivity),
                ((ColorDrawable) buttonContainer.getBackground()).getColor());
    }

    @Test
    public void testGetIphDescriptionSpans() {
        when(mTabArchiveSettings.getArchiveTimeDeltaDays()).thenReturn(7);
        when(mTabArchiveSettings.getAutoDeleteTimeDeltaMonths()).thenReturn(1);
        when(mTabArchiveSettings.isAutoDeleteEnabled()).thenReturn(true);

        CharSequence description =
                ArchivedTabsDialogCoordinator.getIphDescription(
                        mActivity, mTabArchiveSettings, (view) -> {});
        assertTrue(description instanceof SpannableString);
        SpannableString ss = (SpannableString) description;

        String settingsTitle =
                mActivity.getString(R.string.archived_tab_iph_card_subtitle_settings_title);
        int start = ss.toString().indexOf(settingsTitle);
        int end = start + settingsTitle.length();

        // Verify ChromeClickableSpan
        ChromeClickableSpan[] clickableSpans = ss.getSpans(start, end, ChromeClickableSpan.class);
        assertEquals(1, clickableSpans.length);
    }

    @Test
    public void testLazyLeaseAcquisitionAndReleaseOnHide() {
        assertNull(mCoordinator.getOrchestratorLeaseForTesting());
        mCoordinator.show(mOnTabSelectingListener);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mArchivedTabModelOrchestrator).acquireLease(eq(LeaseReason.ARCHIVED_TABS_DIALOG));
        assertEquals(mOrchestratorLease, mCoordinator.getOrchestratorLeaseForTesting());

        mCoordinator.hide(/* animationDuration= */ 250, CallbackUtils.emptyRunnable());
        verify(mOrchestratorLease, never()).destroy();
        assertNotNull(mCoordinator.getOrchestratorLeaseForTesting());

        RobolectricUtil.runAllBackgroundAndUi();
        verify(mOrchestratorLease).destroy();
        verify(mTabListEditorCoordinator).destroy();
        assertNull(mCoordinator.getOrchestratorLeaseForTesting());
    }

    @Test
    public void testShow_tabStateNotInitialized_showsLoadingUiUntilInitialized() {
        FrameLayout buttonContainer = mCoordinator.getCloseAllTabsButtonContainer();
        mTabStateInitializedSupplier.set(false);
        mCoordinator.show(mOnTabSelectingListener);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(View.GONE, buttonContainer.getVisibility());
        verify(mTabListEditorController).setNavigationProvider(any());
        verify(mTabListEditorController)
                .show(eq(Collections.emptyList()), eq(Collections.emptyList()), eq(null));
        verify(mTabListEditorController).setToolbarTitle("1 inactive item");
        verify(mTabListEditorCoordinator).showLoadingUi();

        when(mTabListEditorController.isVisible()).thenReturn(true);
        mTabStateInitializedSupplier.set(true);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(View.VISIBLE, buttonContainer.getVisibility());
        verify(mTabListEditorCoordinator)
                .resetWithListOfTabs(any(), eq(Collections.emptyList()), eq(false));
        verify(mTabListEditorCoordinator).hideLoadingUi();
        verify(mTabListEditorController, times(1)).show(any(), any(), any());
    }

    @Test
    public void testBackPress_duringLoading_cancelsShowAndReleasesLease() {
        mTabStateInitializedSupplier.set(false);
        mCoordinator.show(mOnTabSelectingListener);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabListEditorController, times(1)).show(any(), any(), any());

        BackPressHandler backPressHandler = mCoordinator.getBackPressHandlerForTesting();
        assertEquals(BackPressHandler.BackPressResult.SUCCESS, backPressHandler.handleBackPress());
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(1, mUserActionTester.getActionCount("Tabs.ArchivedTabsDialogExit"));
        assertFalse(mCoordinator.isShowing());
        verify(mOrchestratorLease).destroy();
        verify(mTabListEditorCoordinator, atLeastOnce()).hideLoadingUi();
        verify(mBackPressManager).removeHandler(eq(backPressHandler));

        mTabStateInitializedSupplier.set(true);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabListEditorController, times(1)).show(any(), any(), any());
    }

    @Test
    public void testDestroy_cleansUpTranslationLeaseAndSnackbarOverride() {
        assertTrue(UndoBarCallbackHost.hasCallbacks(mArchivedTabModel));
        mCoordinator.show(mOnTabSelectingListener);
        RobolectricUtil.runAllBackgroundAndUi();
        mTabSwitcherView.setTranslationX(-100f);

        mCoordinator.destroy();
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(0f, mTabSwitcherView.getTranslationX(), 0.01f);
        verify(mOrchestratorLease).destroy();
        verify(mSnackbarManager).popParentViewOverride(eq(ParentOverrideSlot.ARCHIVED_TABS_DIALOG));
        assertFalse(UndoBarCallbackHost.hasCallbacks(mArchivedTabModel));
        assertEquals(0, mUserActionTester.getActionCount("Tabs.ArchivedTabsDialogExit"));
    }

    private NavigationProvider showDialogAndCaptureNavigationProvider() {
        ArgumentCaptor<NavigationProvider> navigationProviderCaptor =
                ArgumentCaptor.forClass(NavigationProvider.class);
        mCoordinator.show(mOnTabSelectingListener);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabListEditorController).setNavigationProvider(navigationProviderCaptor.capture());
        return navigationProviderCaptor.getValue();
    }

    @Test
    public void testExitUserAction_navigationGoBack_selectableDoesNotRecord() {
        NavigationProvider navigationProvider = showDialogAndCaptureNavigationProvider();

        mCoordinator.moveToState(TabActionState.SELECTABLE);
        navigationProvider.goBack();
        assertTrue(mCoordinator.isShowing());
        assertEquals(0, mUserActionTester.getActionCount("Tabs.ArchivedTabsDialogExit"));
    }

    @Test
    public void testExitUserAction_navigationGoBack_closableRecordsOnce() {
        NavigationProvider navigationProvider = showDialogAndCaptureNavigationProvider();

        navigationProvider.goBack();
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(mCoordinator.isShowing());
        assertEquals(1, mUserActionTester.getActionCount("Tabs.ArchivedTabsDialogExit"));
    }

    @Test
    public void testExitUserAction_backPress_selectableDelegatesWithoutRecording() {
        NavigationProvider navigationProvider = showDialogAndCaptureNavigationProvider();

        mCoordinator.moveToState(TabActionState.SELECTABLE);
        when(mTabListEditorController.handleBackPress())
                .thenAnswer(
                        _ -> {
                            navigationProvider.goBack();
                            return BackPressHandler.BackPressResult.SUCCESS;
                        });
        assertEquals(
                BackPressHandler.BackPressResult.SUCCESS,
                mCoordinator.getBackPressHandlerForTesting().handleBackPress());
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(mCoordinator.isShowing());
        assertEquals(0, mUserActionTester.getActionCount("Tabs.ArchivedTabsDialogExit"));
    }

    @Test
    public void testExitUserAction_backPress_closableFailureAfterGoBackDoesNotDoubleRecord() {
        NavigationProvider navigationProvider = showDialogAndCaptureNavigationProvider();

        when(mTabListEditorController.handleBackPress())
                .thenAnswer(
                        _ -> {
                            navigationProvider.goBack();
                            return BackPressHandler.BackPressResult.FAILURE;
                        });
        assertEquals(
                BackPressHandler.BackPressResult.SUCCESS,
                mCoordinator.getBackPressHandlerForTesting().handleBackPress());
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(mCoordinator.isShowing());
        assertEquals(1, mUserActionTester.getActionCount("Tabs.ArchivedTabsDialogExit"));
    }
}
