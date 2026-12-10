// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tasks.tab_management.ArchivedTabsCardViewProperties.CLICK_HANDLER;
import static org.chromium.chrome.browser.tasks.tab_management.ArchivedTabsCardViewProperties.NUMBER_OF_ARCHIVED_TABS;

import android.app.Activity;
import android.view.ViewGroup;
import android.widget.FrameLayout;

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
import org.mockito.quality.Strictness;

import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator.LeaseReason;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.hub.PaneManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabArchiveSettings;
import org.chromium.chrome.browser.tab.TabArchiver;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab_ui.OnTabSelectingListener;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.MessageCardView.ServiceDismissActionProvider;
import org.chromium.chrome.browser.tasks.tab_management.TabGridItemTouchHelperCallback.OnDropOnArchivalMessageCardEventListener;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageType;
import org.chromium.chrome.browser.tasks.tab_management.archived_tabs.ArchivedTabsDialogCoordinator;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.List;
import java.util.function.Supplier;

/** Tests for ArchivedTabsMessageService. */
@RunWith(BaseRobolectricTestRunner.class)
public class ArchivedTabsMessageServiceUnitTest {
    private static final int TIME_DELTA_DAYS = 10;
    private static final int INITIAL_TAB_COUNT = 0;
    private static final @TabId int TAB_ID = 1;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.LENIENT);

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private ArchivedTabModelOrchestrator mArchivedTabModelOrchestrator;
    @Mock private Profile mProfile;
    @Mock private TabArchiveSettings mTabArchiveSettings;
    @Mock private TabArchiver mTabArchiver;
    @Mock private TabModel mTabModel;
    @Mock private Tab mTab;
    @Mock private Destroyable mLease;
    @Mock private ServiceDismissActionProvider<@MessageType Integer> mServiceDismissActionProvider;
    @Mock private ArchivedTabsDialogCoordinator mArchivedTabsDialogCoordinator;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private TabContentManager mTabContentManager;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private TabCreator mRegularTabCreator;
    @Mock private BackPressManager mBackPressManager;
    @Mock private OnTabSelectingListener mOnTabSelectingListener;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private Tracker mTracker;
    @Mock private Runnable mAppendMessageRunnable;
    @Mock private TabListCoordinator mTabListCoordinator;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private Supplier<PaneManager> mPaneManagerSupplier;
    @Mock private Supplier<TabGroupUiActionHandler> mTabGroupUiActionHandlerSupplier;
    @Mock private LayoutStateProvider mLayoutStateProvider;
    @Captor private ArgumentCaptor<TabArchiveSettings.Observer> mTabArchiveSettingsObserverCaptor;
    @Captor private ArgumentCaptor<OnDropOnArchivalMessageCardEventListener> mOnDropObserverCaptor;
    @Captor private ArgumentCaptor<Runnable> mRunnableCaptor;

    @Captor
    private ArgumentCaptor<LayoutStateProvider.LayoutStateObserver> mLayoutStateObserverCaptor;

    private final SettableMonotonicObservableSupplier<TabModel> mCurrentTabModelSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableNonNullObservableSupplier<Integer> mTabCountSupplier =
            ObservableSuppliers.createNonNull(INITIAL_TAB_COUNT);
    private final SettableNullableObservableSupplier<TabListCoordinator>
            mTabListCoordinatorSupplier = ObservableSuppliers.createNullable();
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableMonotonicObservableSupplier<LayoutStateProvider>
            mLayoutStateProviderSupplier = ObservableSuppliers.createMonotonic();
    private Activity mActivity;
    private ViewGroup mRootView;
    private UserActionTester mUserActionTester;
    private ArchivedTabsMessageService mArchivedTabsMessageService;

    @Before
    public void setUp() throws Exception {
        mUserActionTester = new UserActionTester();
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
        mRootView = new FrameLayout(mActivity);

        TabArchiveSettings.setInstanceForTesting(mTabArchiveSettings);
        ArchivedTabModelOrchestrator.setInstanceForTesting(mArchivedTabModelOrchestrator);

        doReturn(TIME_DELTA_DAYS).when(mTabArchiveSettings).getArchiveTimeDeltaDays();
        doReturn(mTabCountSupplier).when(mTabArchiveSettings).getArchivedTabCountSupplier();
        doReturn(mTabCountSupplier).when(mArchivedTabModelOrchestrator).getTabCountSupplier();
        mTabListCoordinatorSupplier.set(mTabListCoordinator);

        when(mTabModel.getTabById(anyInt())).thenReturn(mTab);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        mCurrentTabModelSupplier.set(mTabModel);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.isNativeInitialized()).thenReturn(true);
        when(mProfile.shutdownStarted()).thenReturn(false);
        when(mProfile.isOffTheRecord()).thenReturn(false);
        when(mArchivedTabModelOrchestrator.getProfile()).thenReturn(mProfile);
        when(mArchivedTabModelOrchestrator.getTabArchiver()).thenReturn(mTabArchiver);
        when(mArchivedTabModelOrchestrator.isTabModelInitialized()).thenReturn(true);
        when(mArchivedTabModelOrchestrator.runOnTabStateInitialized(any())).thenReturn(() -> {});
        when(mArchivedTabModelOrchestrator.acquireLease(LeaseReason.DRAG_TO_ARCHIVE))
                .thenReturn(mLease);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);
    }

    @After
    public void tearDown() {
        mUserActionTester.tearDown();
    }

    private void createArchivedTabsMessageService() {
        mLayoutStateProviderSupplier.set(mLayoutStateProvider);
        mArchivedTabsMessageService =
                new ArchivedTabsMessageService(
                        mActivity,
                        mProfile,
                        mBrowserControlsStateProvider,
                        mTabContentManager,
                        mRootView,
                        mSnackbarManager,
                        mRegularTabCreator,
                        mBackPressManager,
                        mModalDialogManager,
                        mTracker,
                        mAppendMessageRunnable,
                        mTabListCoordinatorSupplier,
                        /* desktopWindowStateManager= */ null,
                        mEdgeToEdgeSupplier,
                        mTabGroupSyncService,
                        mPaneManagerSupplier,
                        mTabGroupUiActionHandlerSupplier,
                        mCurrentTabModelSupplier,
                        mLayoutStateProviderSupplier);
        mArchivedTabsMessageService.setArchivedTabsDialogCoordinatorForTesting(
                mArchivedTabsDialogCoordinator);
        mArchivedTabsMessageService.initialize(mServiceDismissActionProvider);
        mArchivedTabsMessageService.setOnTabSelectingListener(mOnTabSelectingListener);

        verify(mTabArchiveSettings).addObserver(mTabArchiveSettingsObserverCaptor.capture());
        verify(mLayoutStateProvider).addObserver(mLayoutStateObserverCaptor.capture());
    }

    private OnDropOnArchivalMessageCardEventListener createServiceAndCaptureOnDropListener() {
        createArchivedTabsMessageService();
        mTabListCoordinatorSupplier.set(null);

        reset(mTabListCoordinator);
        mTabListCoordinatorSupplier.set(mTabListCoordinator);

        verify(mTabListCoordinator)
                .setOnDropOnArchivalMessageCardEventListener(mOnDropObserverCaptor.capture());
        return mOnDropObserverCaptor.getValue();
    }

    @Test
    public void testTabAddedThenRemoved() {
        createArchivedTabsMessageService();
        PropertyModel customCardPropertyModel =
                mArchivedTabsMessageService.getCustomCardModelForTesting();

        mTabCountSupplier.set(1);
        assertEquals(1, customCardPropertyModel.get(NUMBER_OF_ARCHIVED_TABS));
        assertNotNull(mArchivedTabsMessageService.getNextMessageItem());

        mTabCountSupplier.set(0);
        assertEquals(0, customCardPropertyModel.get(NUMBER_OF_ARCHIVED_TABS));
        verify(mServiceDismissActionProvider).dismiss(MessageType.ARCHIVED_TABS_MESSAGE);
        verify(mAppendMessageRunnable).run();
    }

    @Test
    public void testSendDuplicateMessage() {
        createArchivedTabsMessageService();
        PropertyModel customCardPropertyModel =
                mArchivedTabsMessageService.getCustomCardModelForTesting();

        mTabCountSupplier.set(12);
        assertEquals(12, customCardPropertyModel.get(NUMBER_OF_ARCHIVED_TABS));

        assertEquals(1, mArchivedTabsMessageService.getMessageItemsForTesting().size());

        mTabCountSupplier.set(8);
        assertEquals(8, customCardPropertyModel.get(NUMBER_OF_ARCHIVED_TABS));
        // Sending another message to the queue should exit early without sending a message.
        assertEquals(1, mArchivedTabsMessageService.getMessageItemsForTesting().size());
        verify(mAppendMessageRunnable, times(1)).run();

        // After invalidating the previous message, a new message should be sent.
        mArchivedTabsMessageService.maybeInvalidatePreviouslySentMessage();
        mArchivedTabsMessageService.maybeSendMessageToQueue(8);
        assertEquals(1, mArchivedTabsMessageService.getMessageItemsForTesting().size());
        verify(mServiceDismissActionProvider).dismiss(MessageType.ARCHIVED_TABS_MESSAGE);
        verify(mAppendMessageRunnable, times(2)).run();
    }

    @Test
    public void testClickCard() {
        when(mArchivedTabModelOrchestrator.isTabModelInitialized()).thenReturn(true);
        createArchivedTabsMessageService();
        PropertyModel customCardPropertyModel =
                mArchivedTabsMessageService.getCustomCardModelForTesting();
        customCardPropertyModel.get(CLICK_HANDLER).run();
        verify(mArchivedTabsDialogCoordinator).show(mOnTabSelectingListener);
        verify(mTracker).notifyEvent("android_tab_declutter_button_clicked");
    }

    @Test
    public void testClickCard_UninitializedTabModel() {
        when(mArchivedTabModelOrchestrator.isTabModelInitialized()).thenReturn(false);
        createArchivedTabsMessageService();
        PropertyModel customCardPropertyModel =
                mArchivedTabsMessageService.getCustomCardModelForTesting();
        customCardPropertyModel.get(CLICK_HANDLER).run();
        verify(mArchivedTabModelOrchestrator)
                .maybeCreateAndInitTabModels(eq(mTabContentManager), any());
        verify(mArchivedTabsDialogCoordinator).show(mOnTabSelectingListener);
        verify(mTracker).notifyEvent("android_tab_declutter_button_clicked");
    }

    @Test
    public void testSettingsChangesUpdatesMessage() {
        createArchivedTabsMessageService();
        PropertyModel customCardPropertyModel =
                mArchivedTabsMessageService.getCustomCardModelForTesting();

        doReturn(15).when(mTabArchiveSettings).getArchiveTimeDeltaDays();
        mTabArchiveSettingsObserverCaptor.getValue().onSettingChanged();
    }

    @Test
    public void testObserverInitialized() {
        createServiceAndCaptureOnDropListener();
    }

    @Test
    public void testOnDropListener() {
        doAnswer(
                        invocation -> {
                            invocation.<Runnable>getArgument(0).run();
                            return (Destroyable) () -> {};
                        })
                .when(mArchivedTabModelOrchestrator)
                .runOnTabStateInitialized(any());
        OnDropOnArchivalMessageCardEventListener onDropObserver =
                createServiceAndCaptureOnDropListener();
        onDropObserver.onDropTab(TAB_ID);

        verify(mArchivedTabModelOrchestrator).acquireLease(LeaseReason.DRAG_TO_ARCHIVE);
        verify(mTabModel, times(2)).getTabById(TAB_ID);
        verify(mTabArchiver).archiveAndRemoveTabs(any(), eq(List.of(mTab)));
        verify(mLease).destroy();
        assertEquals(1, mUserActionTester.getActionCount("Tabs.ArchivedTabByDrag"));
    }

    @Test
    public void testOnDropListener_asyncTabStateInitialization() {
        OnDropOnArchivalMessageCardEventListener onDropObserver =
                createServiceAndCaptureOnDropListener();
        onDropObserver.onDropTab(TAB_ID);

        verify(mArchivedTabModelOrchestrator).acquireLease(LeaseReason.DRAG_TO_ARCHIVE);
        verify(mArchivedTabModelOrchestrator).runOnTabStateInitialized(mRunnableCaptor.capture());
        verify(mTabArchiver, never()).archiveAndRemoveTabs(any(), any());
        verify(mLease, never()).destroy();

        mRunnableCaptor.getValue().run();
        verify(mTabArchiver).archiveAndRemoveTabs(any(), eq(List.of(mTab)));
        verify(mLease).destroy();
        assertEquals(1, mUserActionTester.getActionCount("Tabs.ArchivedTabByDrag"));
    }

    @Test
    public void testOnDropListener_asyncTabStateInitialization_tabDestroyedBeforeInitCompletes() {
        OnDropOnArchivalMessageCardEventListener onDropObserver =
                createServiceAndCaptureOnDropListener();
        onDropObserver.onDropTab(TAB_ID);

        verify(mArchivedTabModelOrchestrator).acquireLease(LeaseReason.DRAG_TO_ARCHIVE);
        verify(mArchivedTabModelOrchestrator).runOnTabStateInitialized(mRunnableCaptor.capture());

        when(mTab.isDestroyed()).thenReturn(true);
        mRunnableCaptor.getValue().run();

        verify(mTabArchiver, never()).archiveAndRemoveTabs(any(), any());
        verify(mLease).destroy();
        assertEquals(0, mUserActionTester.getActionCount("Tabs.ArchivedTabByDrag"));
    }

    @Test
    public void
            testOnDropListener_asyncTabStateInitialization_orchestratorDestroyedBeforeInitCompletes() {
        OnDropOnArchivalMessageCardEventListener onDropObserver =
                createServiceAndCaptureOnDropListener();
        onDropObserver.onDropTab(TAB_ID);

        verify(mArchivedTabModelOrchestrator).acquireLease(LeaseReason.DRAG_TO_ARCHIVE);
        verify(mArchivedTabModelOrchestrator).runOnTabStateInitialized(mRunnableCaptor.capture());

        when(mArchivedTabModelOrchestrator.isDestroyed()).thenReturn(true);
        mRunnableCaptor.getValue().run();

        verify(mTabArchiver, never()).archiveAndRemoveTabs(any(), any());
        verify(mLease).destroy();
        assertEquals(0, mUserActionTester.getActionCount("Tabs.ArchivedTabByDrag"));
    }

    @Test
    public void testOnDropListener_nullTab_safeNoOp() {
        when(mTabModel.getTabById(TAB_ID)).thenReturn(null);

        OnDropOnArchivalMessageCardEventListener onDropObserver =
                createServiceAndCaptureOnDropListener();
        onDropObserver.onDropTab(TAB_ID);

        verify(mArchivedTabModelOrchestrator, never()).acquireLease(anyInt());
        verify(mTabArchiver, never()).archiveAndRemoveTabs(any(), any());
        assertEquals(0, mUserActionTester.getActionCount("Tabs.ArchivedTabByDrag"));
    }

    @Test
    public void testOnDropListener_orchestratorDestroyed_resurrects() {
        OnDropOnArchivalMessageCardEventListener onDropObserver =
                createServiceAndCaptureOnDropListener();
        mArchivedTabsMessageService.getCustomCardModelForTesting().get(CLICK_HANDLER).run();

        when(mArchivedTabModelOrchestrator.isDestroyed()).thenReturn(true);

        ArchivedTabModelOrchestrator newOrchestrator = mock(ArchivedTabModelOrchestrator.class);
        when(newOrchestrator.getProfile()).thenReturn(mProfile);
        when(newOrchestrator.isTabModelInitialized()).thenReturn(false);
        doAnswer(
                        invocation -> {
                            invocation.<Runnable>getArgument(0).run();
                            return (Destroyable) () -> {};
                        })
                .when(newOrchestrator)
                .runOnTabStateInitialized(any());
        when(newOrchestrator.acquireLease(LeaseReason.DRAG_TO_ARCHIVE)).thenReturn(mLease);
        when(newOrchestrator.getTabArchiver()).thenReturn(mTabArchiver);
        ArchivedTabModelOrchestrator.setInstanceForTesting(newOrchestrator);

        onDropObserver.onDropTab(TAB_ID);

        verify(mArchivedTabsDialogCoordinator).destroy();
        verify(newOrchestrator)
                .maybeCreateAndInitTabModels(
                        eq(mTabContentManager), any(SessionStateCryptor.class));
        verify(newOrchestrator).acquireLease(LeaseReason.DRAG_TO_ARCHIVE);
        verify(mTabArchiver).archiveAndRemoveTabs(any(), eq(List.of(mTab)));
        verify(mLease).destroy();
        assertEquals(1, mUserActionTester.getActionCount("Tabs.ArchivedTabByDrag"));
    }

    @Test
    public void testOnDropListener_profileShutdown_doesNotArchive() {
        OnDropOnArchivalMessageCardEventListener onDropObserver =
                createServiceAndCaptureOnDropListener();

        when(mProfile.shutdownStarted()).thenReturn(true);

        onDropObserver.onDropTab(TAB_ID);

        verify(mArchivedTabModelOrchestrator, never()).acquireLease(anyInt());
        verify(mTabArchiver, never()).archiveAndRemoveTabs(any(), any());
        assertEquals(0, mUserActionTester.getActionCount("Tabs.ArchivedTabByDrag"));
    }

    @Test
    public void testDestroy() {
        createArchivedTabsMessageService();
        assertTrue(mTabCountSupplier.hasObservers());

        mArchivedTabsMessageService.destroy();
        verify(mTabArchiveSettings).removeObserver(mTabArchiveSettingsObserverCaptor.getValue());
        verify(mArchivedTabsDialogCoordinator).destroy();
        verify(mTabListCoordinator).removeTabListItemSizeChangedObserver(any());
        assertFalse(mTabCountSupplier.hasObservers());
    }

    @Test
    public void testDestroyDialogWhenLeavingTabSwitcher() {
        createArchivedTabsMessageService();
        mLayoutStateObserverCaptor.getValue().onStartedHiding(LayoutType.BROWSING);
        verify(mArchivedTabsDialogCoordinator, times(0)).destroy();
        assertNotNull(mArchivedTabsMessageService.getArchivedTabsDialogCoordinatorForTesting());

        mLayoutStateObserverCaptor.getValue().onStartedHiding(LayoutType.HUB);
        verify(mArchivedTabsDialogCoordinator).destroy();
        assertNull(mArchivedTabsMessageService.getArchivedTabsDialogCoordinatorForTesting());
    }

    @Test
    public void testIphShownThisSession() {
        TabArchiveSettings.setIphShownThisSession(true);
        createArchivedTabsMessageService();

        PropertyModel customCardPropertyModel =
                mArchivedTabsMessageService.getCustomCardModelForTesting();

        mTabCountSupplier.set(12);
        assertEquals(12, customCardPropertyModel.get(NUMBER_OF_ARCHIVED_TABS));

        assertNotNull(mArchivedTabsMessageService.getNextMessageItem());
        mTabCountSupplier.set(8);
        doReturn(true)
                .when(mTabListCoordinator)
                .specialItemExists(MessageType.ARCHIVED_TABS_MESSAGE);
        mArchivedTabsMessageService.onAppendedMessage();
        RobolectricUtil.runAllBackgroundAndUi();

        // The bit should be reset.
        assertFalse(TabArchiveSettings.getIphShownThisSession());
        verify(mTabListCoordinator).setRecyclerViewPosition(any());
    }

    @Test
    public void testOpenArchivedTabsDialog_orchestratorDestroyed_resurrects() {
        createArchivedTabsMessageService();
        PropertyModel model = mArchivedTabsMessageService.getCustomCardModelForTesting();
        model.get(CLICK_HANDLER).run();
        verify(mArchivedTabsDialogCoordinator).show(mOnTabSelectingListener);

        when(mArchivedTabModelOrchestrator.isDestroyed()).thenReturn(true);

        ArchivedTabModelOrchestrator newOrchestrator = mock(ArchivedTabModelOrchestrator.class);
        when(newOrchestrator.isTabModelInitialized()).thenReturn(false);
        ArchivedTabsDialogCoordinator newDialogCoordinator =
                mock(ArchivedTabsDialogCoordinator.class);
        doAnswer(
                        inv -> {
                            assertNull(
                                    mArchivedTabsMessageService
                                            .getArchivedTabsDialogCoordinatorForTesting());
                            mArchivedTabsMessageService.setArchivedTabsDialogCoordinatorForTesting(
                                    newDialogCoordinator);
                            return null;
                        })
                .when(newOrchestrator)
                .maybeCreateAndInitTabModels(
                        eq(mTabContentManager), any(SessionStateCryptor.class));
        ArchivedTabModelOrchestrator.setInstanceForTesting(newOrchestrator);

        model.get(CLICK_HANDLER).run();

        verify(newOrchestrator)
                .maybeCreateAndInitTabModels(
                        eq(mTabContentManager), any(SessionStateCryptor.class));
        verify(mArchivedTabsDialogCoordinator).destroy();
        verify(newDialogCoordinator).show(mOnTabSelectingListener);
    }

    @Test
    public void testOpenArchivedTabsDialog_invalidProfile_doesNotOpen() {
        createArchivedTabsMessageService();
        when(mProfile.isNativeInitialized()).thenReturn(true);
        when(mProfile.shutdownStarted()).thenReturn(true);

        PropertyModel model = mArchivedTabsMessageService.getCustomCardModelForTesting();
        model.get(CLICK_HANDLER).run();
        verify(mArchivedTabsDialogCoordinator, never()).show(any());

        when(mProfile.isNativeInitialized()).thenReturn(false);
        when(mProfile.shutdownStarted()).thenReturn(false);
        model.get(CLICK_HANDLER).run();
        verify(mArchivedTabsDialogCoordinator, never()).show(any());

        when(mProfile.isNativeInitialized()).thenReturn(true);
        when(mProfile.isOffTheRecord()).thenReturn(true);
        model.get(CLICK_HANDLER).run();
        verify(mArchivedTabsDialogCoordinator, never()).show(any());
    }

    @Test
    public void testConstructorDoesNotInstantiateOrchestrator() {
        ArchivedTabModelOrchestrator.setInstanceForTesting(null);
        createArchivedTabsMessageService();
        assertFalse(ArchivedTabModelOrchestrator.isInstantiatedForProfile(mProfile));
    }
}
