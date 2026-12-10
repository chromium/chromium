// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static android.view.ViewGroup.LayoutParams.MATCH_PARENT;

import static org.chromium.chrome.browser.tasks.tab_management.ArchivedTabsCardViewProperties.ICON_HIGHLIGHTED;
import static org.chromium.chrome.browser.tasks.tab_management.ArchivedTabsCardViewProperties.NUMBER_OF_ARCHIVED_TABS;
import static org.chromium.chrome.browser.tasks.tab_management.ArchivedTabsCardViewProperties.WIDTH;

import android.app.Activity;
import android.util.Size;
import android.view.ViewGroup;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator.LeaseReason;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.hub.PaneManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabArchiveSettings;
import org.chromium.chrome.browser.tab_ui.OnTabSelectingListener;
import org.chromium.chrome.browser.tab_ui.RecyclerViewPosition;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.MessageCardView.ServiceDismissActionProvider;
import org.chromium.chrome.browser.tasks.tab_management.TabListCoordinator.TabListItemSizeChangedObserver;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.UiType;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageType;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageUpdateObserver;
import org.chromium.chrome.browser.tasks.tab_management.archived_tabs.ArchivedTabsDialogCoordinator;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.List;
import java.util.function.Supplier;

/** A message service to surface information about archived tabs. */
@NullMarked
public class ArchivedTabsMessageService
        extends MessageService<@MessageType Integer, @UiType Integer>
        implements MessageUpdateObserver {

    /** Provides message data for the archived message card. */
    public static class ArchivedTabsMessageData {
        public final Runnable onClickRunnable;

        public ArchivedTabsMessageData(Runnable onClickRunnable) {
            this.onClickRunnable = onClickRunnable;
        }
    }

    private final Callback<Integer> mTabCountObserver =
            (tabCount) -> {
                updateModelProperties(tabCount);
                if (tabCount > 0) {
                    maybeSendMessageToQueue(tabCount);
                } else {
                    maybeInvalidatePreviouslySentMessage();
                }
            };

    /** When the settings change, the message subtitle may need to be updated. */
    private final TabArchiveSettings.Observer mTabArchiveSettingsObserver =
            new TabArchiveSettings.Observer() {
                @Override
                public void onSettingChanged() {
                    updateModelProperties(mTabCountSupplier.get());
                }
            };

    private final TabListItemSizeChangedObserver mTabListItemSizeChangedObserver =
            this::maybeResizeCard;
    private final Callback<@Nullable TabListCoordinator> mTabListCoordinatorObserver =
            (tabListCoordinator) -> {
                if (tabListCoordinator == null) return;
                tabListCoordinator.addTabListItemSizeChangedObserver(
                        mTabListItemSizeChangedObserver);
                tabListCoordinator.setOnDropOnArchivalMessageCardEventListener(
                        this::onDropOnArchivalMessageCard);
            };

    private final Activity mActivity;
    private final Profile mProfile;
    private final BrowserControlsStateProvider mBrowserControlsStateProvider;
    private final TabContentManager mTabContentManager;
    private final ViewGroup mRootView;
    private final SnackbarManager mSnackbarManager;
    private final TabCreator mRegularTabCreator;
    private final BackPressManager mBackPressManager;
    private final ModalDialogManager mModalDialogManager;
    private final Tracker mTracker;
    private final Runnable mAppendMessageRunnable;
    private final NullableObservableSupplier<TabListCoordinator> mTabListCoordinatorSupplier;
    private final @Nullable DesktopWindowStateManager mDesktopWindowStateManager;
    private final MonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier;
    private final @Nullable TabGroupSyncService mTabGroupSyncService;
    private final Supplier<PaneManager> mPaneManagerSupplier;
    private final Supplier<TabGroupUiActionHandler> mTabGroupUiActionHandlerSupplier;
    private final NullableObservableSupplier<TabModel> mCurrentTabModelSupplier;
    private final NonNullObservableSupplier<Integer> mTabCountSupplier;
    private final Supplier<@Nullable LayoutStateProvider> mLayoutStateProviderSupplier;
    private final LayoutStateObserver mLayoutStateObserver =
            new LayoutStateObserver() {
                @Override
                public void onStartedHiding(@LayoutType int layoutType) {
                    if (layoutType == LayoutType.HUB) {
                        maybeDestroyArchivedTabsDialog();
                    }
                }
            };

    private final TabArchiveSettings mTabArchiveSettings;
    private final PropertyModel mModel;
    private @Nullable ArchivedTabModelOrchestrator mArchivedTabModelOrchestrator;
    private @Nullable ArchivedTabsDialogCoordinator mArchivedTabsDialogCoordinator;
    private boolean mMessageSentToQueue;
    private OnTabSelectingListener mOnTabSelectingListener;
    private boolean mShowTwoStepIph;

    ArchivedTabsMessageService(
            Activity activity,
            Profile profile,
            BrowserControlsStateProvider browserControlStateProvider,
            TabContentManager tabContentManager,
            ViewGroup rootView,
            SnackbarManager snackbarManager,
            TabCreator regularTabCreator,
            BackPressManager backPressManager,
            ModalDialogManager modalDialogManager,
            Tracker tracker,
            Runnable appendMessageRunnable,
            NullableObservableSupplier<TabListCoordinator> tabListCoordinatorSupplier,
            @Nullable DesktopWindowStateManager desktopWindowStateManager,
            MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeSupplier,
            @Nullable TabGroupSyncService tabGroupSyncService,
            Supplier<PaneManager> paneManagerSupplier,
            Supplier<TabGroupUiActionHandler> tabGroupUiActionHandlerSupplier,
            NullableObservableSupplier<TabModel> currentTabModelSupplier,
            Supplier<@Nullable LayoutStateProvider> layoutStateProviderSupplier) {
        super(
                MessageType.ARCHIVED_TABS_MESSAGE,
                UiType.ARCHIVED_TABS_MESSAGE,
                R.layout.archived_tabs_message_card_view,
                ArchivedTabsCardViewBinder::bind);
        mActivity = activity;
        mProfile = profile;
        mBrowserControlsStateProvider = browserControlStateProvider;
        mTabContentManager = tabContentManager;
        mRootView = rootView;
        mSnackbarManager = snackbarManager;
        mRegularTabCreator = regularTabCreator;
        mBackPressManager = backPressManager;
        mModalDialogManager = modalDialogManager;
        mTracker = tracker;
        mAppendMessageRunnable = appendMessageRunnable;
        mTabListCoordinatorSupplier = tabListCoordinatorSupplier;
        mDesktopWindowStateManager = desktopWindowStateManager;
        mEdgeToEdgeSupplier = edgeToEdgeSupplier;
        mTabGroupSyncService = tabGroupSyncService;
        mPaneManagerSupplier = paneManagerSupplier;
        mTabGroupUiActionHandlerSupplier = tabGroupUiActionHandlerSupplier;
        mCurrentTabModelSupplier = currentTabModelSupplier;
        mLayoutStateProviderSupplier = layoutStateProviderSupplier;
        var layoutStateProvider = mLayoutStateProviderSupplier.get();
        if (layoutStateProvider != null) {
            layoutStateProvider.addObserver(mLayoutStateObserver);
        }

        mTabListCoordinatorSupplier.addSyncObserverAndPostIfNonNull(mTabListCoordinatorObserver);
        ArchivedTabsMessageData data = new ArchivedTabsMessageData(this::openArchivedTabsDialog);
        mModel = ArchivedTabsCardViewBinder.createPropertyModel(data);

        // Capture this value immediately before it expires when the IPH is dismissed, which will
        // happen regardless of user behavior. The TabArchiveSettings tracks whether the main IPH
        // was followed. When that's true, the archived tabs message should be highlighted as part
        // of the 2-step IPH.
        mShowTwoStepIph = TabArchiveSettings.getIphShownThisSession();

        mTabArchiveSettings = TabArchiveSettings.getInstance();
        mTabArchiveSettings.addObserver(mTabArchiveSettingsObserver);
        mTabCountSupplier = mTabArchiveSettings.getArchivedTabCountSupplier();
        mTabCountSupplier.addSyncObserverAndPostIfNonNull(mTabCountObserver);
        mModel.set(ICON_HIGHLIGHTED, mShowTwoStepIph);
    }

    public void destroy() {
        if (mTabArchiveSettings != null) {
            mTabArchiveSettings.removeObserver(mTabArchiveSettingsObserver);
        }

        maybeDestroyArchivedTabsDialog();

        mTabListCoordinatorSupplier.removeObserver(mTabListCoordinatorObserver);
        TabListCoordinator tabListCoordinator = mTabListCoordinatorSupplier.get();
        if (tabListCoordinator != null) {
            tabListCoordinator.removeTabListItemSizeChangedObserver(
                    mTabListItemSizeChangedObserver);
        }

        mTabCountSupplier.removeObserver(mTabCountObserver);

        var layoutStateProvider = mLayoutStateProviderSupplier.get();
        if (layoutStateProvider != null) {
            layoutStateProvider.removeObserver(mLayoutStateObserver);
        }
    }

    // MessageUpdateObserver implementation.

    @Override
    public void onAppendedMessage() {
        // When the two-step IPH is active, highlight the end icon.
        if (mShowTwoStepIph) {
            mShowTwoStepIph = false;
            // Reset this manually, in case the IPH wasn't dismissed for some reason.
            TabArchiveSettings.setIphShownThisSession(false);
            // Scrolling the recycler view only works when posted.
            PostTask.postTask(
                    TaskTraits.UI_DEFAULT,
                    () -> {
                        TabListCoordinator tabListCoordinator = mTabListCoordinatorSupplier.get();
                        if (tabListCoordinator == null) return;
                        if (tabListCoordinator.specialItemExists(
                                MessageType.ARCHIVED_TABS_MESSAGE)) {
                            tabListCoordinator.setRecyclerViewPosition(
                                    new RecyclerViewPosition(0, 0));
                        }
                    });
        }
    }

    @Override
    public void initialize(
            ServiceDismissActionProvider<@MessageType Integer> serviceDismissActionProvider) {
        super.initialize(serviceDismissActionProvider);
        maybeSendMessageToQueue(mTabCountSupplier.get());
    }

    @Initializer
    public void setOnTabSelectingListener(OnTabSelectingListener onTabSelectingListener) {
        mOnTabSelectingListener = onTabSelectingListener;
    }

    // Private methods.

    @VisibleForTesting
    void maybeSendMessageToQueue(int tabCount) {
        if (mMessageSentToQueue) return;
        if (mTabGroupSyncService == null) return;
        if (tabCount <= 0) return;
        updateModelProperties(tabCount);
        queueMessage(dismiss -> mModel);
        mMessageSentToQueue = true;
        mAppendMessageRunnable.run();
    }

    @VisibleForTesting
    void maybeInvalidatePreviouslySentMessage() {
        if (!mMessageSentToQueue) return;
        invalidateMessages();
        mMessageSentToQueue = false;
    }

    private @Nullable ArchivedTabModelOrchestrator ensureOrchestratorInitialized() {
        if (!mProfile.isNativeInitialized()
                || mProfile.shutdownStarted()
                || mProfile.isOffTheRecord()) {
            return null;
        }
        if (mArchivedTabModelOrchestrator != null && mArchivedTabModelOrchestrator.isDestroyed()) {
            maybeDestroyArchivedTabsDialog();
        }
        ArchivedTabModelOrchestrator orchestrator =
                mArchivedTabModelOrchestrator != null
                        ? mArchivedTabModelOrchestrator
                        : ArchivedTabModelOrchestrator.getForProfile(mProfile);
        if (!orchestrator.isTabModelInitialized()) {
            orchestrator.maybeCreateAndInitTabModels(mTabContentManager, new SessionStateCryptor());
        }
        return orchestrator;
    }

    @Contract("null -> false")
    private static boolean isTabEligibleForArchive(@Nullable Tab tab) {
        return tab != null
                && !tab.isClosing()
                && !tab.isDestroyed()
                && !tab.isOffTheRecord()
                && !tab.getIsPinned();
    }

    private void onDropOnArchivalMessageCard(int tabId) {
        TabModel tabModel = mCurrentTabModelSupplier.get();
        if (tabModel == null || tabModel.isIncognito()) return;
        Tab tab = tabModel.getTabById(tabId);
        if (!isTabEligibleForArchive(tab)) {
            return;
        }
        ArchivedTabModelOrchestrator orchestrator = ensureOrchestratorInitialized();
        if (orchestrator == null) {
            return;
        }
        Destroyable lease = orchestrator.acquireLease(LeaseReason.DRAG_TO_ARCHIVE);
        orchestrator.runOnTabStateInitialized(
                () -> archiveDroppedTabWhenInitialized(orchestrator, tabModel, tabId, lease));
    }

    private static void archiveDroppedTabWhenInitialized(
            ArchivedTabModelOrchestrator orchestrator,
            TabModel tabModel,
            int tabId,
            Destroyable lease) {
        try {
            Profile currentProfile = orchestrator.getProfile();
            if (orchestrator.isDestroyed()
                    || !currentProfile.isNativeInitialized()
                    || currentProfile.shutdownStarted()) {
                return;
            }
            Tab currentTab = tabModel.getTabById(tabId);
            if (!isTabEligibleForArchive(currentTab)) {
                return;
            }
            orchestrator.getTabArchiver().archiveAndRemoveTabs(tabModel, List.of(currentTab));
            RecordUserAction.record("Tabs.ArchivedTabByDrag");
        } finally {
            lease.destroy();
        }
    }

    private void openArchivedTabsDialog() {
        ArchivedTabModelOrchestrator orchestrator = ensureOrchestratorInitialized();
        if (orchestrator == null) {
            return;
        }
        mArchivedTabModelOrchestrator = orchestrator;
        if (mArchivedTabsDialogCoordinator == null) {
            createArchivedTabsDialogCoordinator(orchestrator);
        }
        mTracker.notifyEvent("android_tab_declutter_button_clicked");
        mArchivedTabsDialogCoordinator.show(mOnTabSelectingListener);
        mModel.set(ICON_HIGHLIGHTED, false);
    }

    @EnsuresNonNull("mArchivedTabsDialogCoordinator")
    private void createArchivedTabsDialogCoordinator(ArchivedTabModelOrchestrator orchestrator) {
        mArchivedTabsDialogCoordinator =
                new ArchivedTabsDialogCoordinator(
                        mActivity,
                        orchestrator,
                        mBrowserControlsStateProvider,
                        mTabContentManager,
                        mRootView,
                        mRootView.findViewById(R.id.tab_switcher_view_holder),
                        mSnackbarManager,
                        mRegularTabCreator,
                        mBackPressManager,
                        mTabArchiveSettings,
                        mModalDialogManager,
                        mDesktopWindowStateManager,
                        mEdgeToEdgeSupplier,
                        mTabGroupSyncService,
                        mPaneManagerSupplier,
                        mTabGroupUiActionHandlerSupplier,
                        mCurrentTabModelSupplier);
    }

    private void updateModelProperties(int tabCount) {
        mModel.set(NUMBER_OF_ARCHIVED_TABS, tabCount);
    }

    private void maybeResizeCard(int spanCount, Size cardSize) {
        mModel.set(WIDTH, spanCount == 4 ? cardSize.getWidth() * 2 : MATCH_PARENT);
    }

    private void maybeDestroyArchivedTabsDialog() {
        mArchivedTabModelOrchestrator = null;
        if (mArchivedTabsDialogCoordinator == null) return;
        mArchivedTabsDialogCoordinator.destroy();
        mArchivedTabsDialogCoordinator = null;
    }

    // Testing methods.

    PropertyModel getCustomCardModelForTesting() {
        return mModel;
    }

    void setArchivedTabsDialogCoordinatorForTesting(
            ArchivedTabsDialogCoordinator archivedTabsDialogCoordinator) {
        mArchivedTabsDialogCoordinator = archivedTabsDialogCoordinator;
    }

    @Nullable ArchivedTabsDialogCoordinator getArchivedTabsDialogCoordinatorForTesting() {
        return mArchivedTabsDialogCoordinator;
    }
}
