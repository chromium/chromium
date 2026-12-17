// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.flags.ChromeFeatureList.DATA_SHARING;
import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.UNSET_TAB_GROUP_TITLE;
import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.isTitleUnset;

import android.app.Activity;
import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.core.content.ContextCompat;

import org.chromium.base.Callback;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.Token;
import org.chromium.base.ValueChangedCallback;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.collaboration.messaging.MessagingBackendServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.data_sharing.ui.shared_image_tiles.SharedImageTilesCoordinator;
import org.chromium.chrome.browser.feedback.FeedbackPolicyManager;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncher;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncherFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabLaunchTypeUtils;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.RecyclerViewPosition;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoClosureRestorer;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabClosureParamsUtils;
import org.chromium.chrome.browser.tabmodel.TabCreatorUtil;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver;
import org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils.TabGroupCreationCallback;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils.TabMovedCallback;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tabmodel.undo.UndoBarCallbackHost;
import org.chromium.chrome.browser.tabmodel.undo.UndoBarCallbackHost.UndoBarCallback;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot;
import org.chromium.chrome.browser.tasks.tab_management.TabGridContextMenuCoordinator.ShowTabListEditor;
import org.chromium.chrome.browser.tasks.tab_management.TabGridItemLongPressOrchestrator.CancelLongPressTabItemEventListener;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.ButtonType;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.IconPosition;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.ShowMode;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator.TabListEditorController;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageType;
import org.chromium.chrome.browser.tasks.tab_management.TabUiMetricsHelper.TabGroupColorChangeActionType;
import org.chromium.chrome.browser.tasks.tab_management.TabUiMetricsHelper.TabListEditorOpenMetricGroups;
import org.chromium.chrome.browser.tasks.tab_management.tab_group_share_notice.TabGroupShareNoticeBottomSheetCoordinator;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.desktop_windowing.AppHeaderState;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager.AppHeaderObserver;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.list_view.ListViewTouchTracker;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.CollaborationServiceLeaveOrDeleteEntryPoint;
import org.chromium.components.collaboration.CollaborationServiceShareOrManageEntryPoint;
import org.chromium.components.collaboration.messaging.CollaborationEvent;
import org.chromium.components.collaboration.messaging.MessageUtils;
import org.chromium.components.collaboration.messaging.MessagingBackendService;
import org.chromium.components.collaboration.messaging.MessagingBackendService.PersistentMessageObserver;
import org.chromium.components.collaboration.messaging.PersistentMessage;
import org.chromium.components.collaboration.messaging.PersistentNotificationType;
import org.chromium.components.data_sharing.DataSharingService;
import org.chromium.components.data_sharing.GroupMember;
import org.chromium.components.data_sharing.member_role.MemberRole;
import org.chromium.components.tab_group_sync.EitherId.EitherGroupId;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.KeyboardVisibilityDelegate.KeyboardVisibilityListener;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.EmptyTextWatcher;
import org.chromium.ui.widget.ViewRectProvider;

import java.util.ArrayList;
import java.util.Collection;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Iterator;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.function.Supplier;

/**
 * A mediator for the TabGridDialog component, responsible for communicating with the components'
 * coordinator as well as managing the business logic for dialog show/hide.
 */
@NullMarked
public class TabGridDialogMediator
        implements SnackbarManager.SnackbarController,
                TabGridDialogView.VisibilityListener,
                TabGridItemLongPressOrchestrator.OnLongPressTabItemEventListener,
                AppHeaderObserver {
    @VisibleForTesting static final String SHOW_SEND_FEEDBACK_PARAM = "show_send_feedback";
    @VisibleForTesting static final String SHARE_FEEDBACK_CATEGORY_SUFFIX = ".tab_group_share";

    /**
     * Window after the title gains focus during which a keyboard "hidden" notification is treated
     * as transient rather than as a user dismissal. After we request title focus and show the IME,
     * the client-side show on a retained IME control can finish (and report visible) before the IME
     * process has actually drawn; the server then reports not-yet-visible, which arrives as a
     * spurious hide while the IME is still starting. A genuine user dismissal cannot happen this
     * soon after our own request, so the hidden handling is deferred until the end of this window
     * and the keyboard state is re-checked before clearing title focus.
     */
    @VisibleForTesting static final long KEYBOARD_SHOW_SETTLE_MS = 1500;

    /** Defines an interface for a {@link TabGridDialogMediator} to control dialog. */
    interface DialogController extends BackPressHandler {
        /**
         * Handles a reset event originated from {@link TabGridDialogMediator} and {@link
         * TabSwitcherPaneMediator}.
         *
         * @param tabs List of Tabs to reset.
         */
        void resetWithListOfTabs(@Nullable List<Tab> tabs);

        /**
         * Hide the TabGridDialog
         *
         * @param showAnimation Whether to show an animation when hiding the dialog.
         */
        void hideDialog(boolean showAnimation);

        /** Prepare the TabGridDialog before show. */
        void prepareDialog();

        /** Prepares the TabGridDialog for hiding by detaching observers before exit animation. */
        void prepareHiding();

        /** Cleanup post hiding dialog. */
        void postHiding();

        /** Returns whether or not the TabGridDialog consumed the event. */
        boolean handleBackPressed();

        /** Returns whether the TabGridDialog is visible. */
        boolean isVisible();

        /** A supplier that returns if the dialog is currently showing or animating. */
        NonNullObservableSupplier<Boolean> getShowingOrAnimationSupplier();

        /**
         * Adds a message card to the UI.
         *
         * @param position The index to insert the card at.
         * @param messageCardModel The {@link PropertyModel} using {@link MessageCardViewProperties}
         *     keys.
         */
        void addMessageCardItem(int position, PropertyModel messageCardModel);

        /**
         * Removes a message card from the UI.
         *
         * @param messageType The type of message to remove.
         */
        void removeMessageCardItem(@MessageType int messageType);

        /**
         * Checks whether a message card exists.
         *
         * @param messageType The type of message to look for.
         */
        boolean messageCardExists(@MessageType int messageType);

        /**
         * Sets the content sensitivity on the dialog view.
         *
         * <p>Note: The view on which the content sensitivity is set is shared between all tab grid
         * dialog instances.
         *
         * @param contentIsSensitive True if the grid is sensitive.
         */
        void setGridContentSensitivity(boolean contentIsSensitive);
    }

    /**
     * Defines an interface for a {@link TabGridDialogMediator} to get the source {@link View} in
     * order to prepare show/hide animation.
     */
    interface AnimationSourceViewProvider {
        /**
         * Provide {@link View} of the source item to setup the animation.
         *
         * @param tabGroupId The id of the tab group whose position is requested.
         * @return The source {@link View} used to setup the animation or null.
         */
        @Nullable View getAnimationSourceViewForTabGroup(Token tabGroupId);
    }

    /**
     * Tracking state of a legacy (non-rework) undo snackbar held by {@link SnackbarManager}. Uses
     * identity equality so distinct entries never collide in {@link SnackbarManager#showSnackbar}
     * or {@link SnackbarManager#dismissSnackbars}.
     */
    @VisibleForTesting
    static final class LegacyUndoEntry {
        final Set<@TabId Integer> mRemainingTabIds;
        final int mUmaType;
        boolean mAnyUndoneExternally;

        LegacyUndoEntry(Collection<@TabId Integer> tabIds) {
            mRemainingTabIds = new LinkedHashSet<>(tabIds);
            mUmaType =
                    tabIds.size() == 1
                            ? Snackbar.UMA_TAB_CLOSE_UNDO
                            : Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO;
        }
    }

    private final Callback<@Nullable TabModel> mOnTabModelChanged =
            new ValueChangedCallback<>(this::onTabModelChanged);
    private final UndoBarCallback mUndoBarCallback = this::onUndoableClosure;
    private final Callback<@Nullable String> mOnCollaborationIdChanged =
            this::onCollaborationIdChanged;
    private final Callback<@Nullable Integer> mOnGroupSharedStateChanged =
            this::onGroupSharedStateChanged;
    private final Callback<@Nullable List<GroupMember>> mOnGroupMembersChanged =
            this::onGroupMembersChanged;
    private final Activity mActivity;
    private final KeyboardVisibilityDelegate mKeyboardVisibilityDelegate;
    private final DialogController mDialogController;
    private final PropertyModel mModel;
    private final NullableObservableSupplier<TabModel> mCurrentTabModelSupplier;
    private final Supplier<RecyclerViewPosition> mRecyclerViewPositionSupplier;
    private final @Nullable AnimationSourceViewProvider mAnimationSourceViewProvider;
    private final @Nullable SnackbarManager mSnackbarManager;
    private final BottomSheetController mBottomSheetController;
    private final @Nullable SharedImageTilesCoordinator mSharedImageTilesCoordinator;
    private final DataSharingTabManager mDataSharingTabManager;
    private final @TabComponentId int mComponentId;
    private final Runnable mShowColorPickerPopupRunnable;
    private final Profile mOriginalProfile;
    private final @Nullable TabGroupSyncService mTabGroupSyncService;
    private final CollaborationService mCollaborationService;
    private final @Nullable TransitiveSharedGroupObserver mTransitiveSharedGroupObserver;
    private final @Nullable MessagingBackendService mMessagingBackendService;
    private final @Nullable PersistentMessageObserver mPersistentMessageObserver;
    private final TabModelObserver mTabModelObserver;
    private final TabGroupObserver mTabGroupObserver;
    private final Runnable mScrimClickRunnable;
    private final @Nullable DesktopWindowStateManager mDesktopWindowStateManager;
    private final BottomSheetObserver mBottomSheetObserver;
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mDeferredKeyboardHiddenRunnable = this::onDeferredKeyboardHidden;
    // Undo bars currently held by SnackbarManager under the legacy (non-rework) closure path
    // (populated only when ChromeFeatureList.sUndoableTabClosureRework is disabled).
    // Insertion-ordered so bars resolved together are dismissed in the order they were shown.
    private final Set<LegacyUndoEntry> mShownLegacyBars = new LinkedHashSet<>();

    private @Nullable Token mCurrentTabGroupId;
    private TabGridDialogMenuCoordinator mTabGridDialogMenuCoordinator;
    private LazyOneshotSupplier<TabListEditorController> mTabListEditorControllerSupplier;
    private @Nullable TabGridContextMenuCoordinator mTabGridContextMenuCoordinator;
    private boolean mTabListEditorSetup;
    private KeyboardVisibilityListener mKeyboardVisibilityListener;
    private boolean mIsUpdatingTitle;
    private long mTitleFocusGainedTimeMs;
    private @Nullable String mCurrentGroupModifiedTitle;
    private @Nullable CollaborationActivityMessageCardViewModel mCollaborationActivityPropertyModel;

    // Tracks the most recent closure snapshot eligible to reselect its `ClosedTab.wasSelected` tab
    // on undo. Cleared when the user manually selects a tab, switches tab models, hides the dialog,
    // or resolves the snackbar.
    private @Nullable UndoClosureSnapshot mReselectableSnapshot;

    TabGridDialogMediator(
            Activity activity,
            WindowAndroid windowAndroid,
            DialogController dialogController,
            PropertyModel model,
            NullableObservableSupplier<TabModel> currentTabModelSupplier,
            Supplier<RecyclerViewPosition> recyclerViewPositionSupplier,
            @Nullable AnimationSourceViewProvider animationSourceViewProvider,
            @Nullable SnackbarManager snackbarManager,
            BottomSheetController bottomSheetController,
            @Nullable SharedImageTilesCoordinator sharedImageTilesCoordinator,
            DataSharingTabManager dataSharingTabManager,
            @TabComponentId int componentId,
            Runnable showColorPickerPopupRunnable,
            @Nullable ModalDialogManager modalDialogManager,
            @Nullable DesktopWindowStateManager desktopWindowStateManager,
            Supplier<@Nullable TabBookmarker> tabBookmarkerSupplier,
            Supplier<@Nullable ShareDelegate> shareDelegateSupplier) {
        mActivity = activity;
        mKeyboardVisibilityDelegate = windowAndroid.getKeyboardDelegate();
        mDialogController = dialogController;
        mModel = model;
        mCurrentTabModelSupplier = currentTabModelSupplier;
        mRecyclerViewPositionSupplier = recyclerViewPositionSupplier;
        mAnimationSourceViewProvider = animationSourceViewProvider;
        mSnackbarManager = snackbarManager;
        mBottomSheetController = bottomSheetController;
        mSharedImageTilesCoordinator = sharedImageTilesCoordinator;
        mDataSharingTabManager = dataSharingTabManager;
        mComponentId = componentId;
        mShowColorPickerPopupRunnable = showColorPickerPopupRunnable;
        TabModel currentTabModel = mCurrentTabModelSupplier.get();
        assumeNonNull(currentTabModel);
        Profile profile = currentTabModel.getProfile();
        assumeNonNull(profile);
        mOriginalProfile = profile.getOriginalProfile();
        mDesktopWindowStateManager = desktopWindowStateManager;
        mTabGroupSyncService = TabGroupSyncServiceFactory.getForProfile(mOriginalProfile);
        mCollaborationService = CollaborationServiceFactory.getForProfile(mOriginalProfile);
        if (mTabGroupSyncService != null
                && mCollaborationService.getServiceStatus().isAllowedToJoin()) {
            @Nullable DataSharingService dataSharingService =
                    DataSharingServiceFactory.getForProfile(mOriginalProfile);
            mTransitiveSharedGroupObserver =
                    new TransitiveSharedGroupObserver(
                            mTabGroupSyncService, dataSharingService, mCollaborationService);
            // This should be the first supplier set as the other suppliers depend on its value.
            mTransitiveSharedGroupObserver
                    .getCollaborationIdSupplier()
                    .addSyncObserverAndPostIfNonNull(mOnCollaborationIdChanged);
            mTransitiveSharedGroupObserver
                    .getGroupSharedStateSupplier()
                    .addSyncObserverAndPostIfNonNull(mOnGroupSharedStateChanged);
            mTransitiveSharedGroupObserver
                    .getGroupMembersSupplier()
                    .addSyncObserverAndPostIfNonNull(mOnGroupMembersChanged);
            mMessagingBackendService =
                    MessagingBackendServiceFactory.getForProfile(mOriginalProfile);
            mPersistentMessageObserver =
                    new PersistentMessageObserver() {
                        @Override
                        public void displayPersistentMessage(PersistentMessage message) {
                            updateOnMatch(message);
                        }

                        @Override
                        public void hidePersistentMessage(PersistentMessage message) {
                            updateOnMatch(message);
                        }
                    };
            mMessagingBackendService.addPersistentMessageObserver(mPersistentMessageObserver);
        } else {
            mTransitiveSharedGroupObserver = null;
            mMessagingBackendService = null;
            mPersistentMessageObserver = null;
        }

        mTabModelObserver =
                new TabModelObserver() {
                    @Override
                    public void didAddTab(
                            Tab tab,
                            @TabLaunchType int type,
                            @TabCreationState int creationState,
                            boolean markedForSelection) {
                        if (!isVisible()) return;

                        TabModel tabModel = mCurrentTabModelSupplier.get();
                        if (tabModel == null || !tabModel.isTabStateInitialized()) {
                            return;
                        }

                        // For tab group sync, data sharing, or undoing a tab closure, a tab can be
                        // added without needing to close the tab grid dialog. The UI updates for
                        // this event are driven from TabListMediator's implementation.
                        if (TabLaunchTypeUtils.isRemoteBackgroundLaunch(type)
                                || type == TabLaunchType.FROM_UNDO_CLOSURE) {
                            return;
                        }
                        hideDialog(false);
                    }

                    @Override
                    public void tabClosureUndone(Tab tab) {
                        if (ChromeFeatureList.sUndoableTabClosureRework.isEnabled()) return;
                        // Allow this to update when invisible so the undo bar is handled correctly.
                        updateDialog();
                        onLegacyTabsResolvedExternally(List.of(tab.getId()), /* undone= */ true);
                    }

                    @Override
                    public void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
                        switch (type) {
                            case TabSelectionType.FROM_USER,
                                    TabSelectionType.FROM_OMNIBOX,
                                    TabSelectionType.FROM_NEW,
                                    TabSelectionType.FROM_UNDO ->
                                    mReselectableSnapshot = null;
                        }
                        if (!isVisible()) return;

                        // When opened from the tab switcher, the switcher handles the tab switch
                        // transition. From the bottom tab strip context, dismiss the dialog
                        // immediately upon selecting a tab.
                        boolean isTabSwitcherContext =
                                mComponentId == TabComponentId.TAB_GRID_DIALOG_IN_SWITCHER;
                        if (type == TabSelectionType.FROM_USER && !isTabSwitcherContext) {
                            // Hide the dialog from the strip context only.
                            hideDialog(false);
                        }
                    }

                    @Override
                    public void onDidActiveStateChange(TabModel tabModel, boolean active) {
                        if (!active) {
                            mReselectableSnapshot = null;
                        }
                    }

                    @Override
                    public void didRemoveTabForClosure(Tab tab) {
                        onTabClose(tab);
                    }

                    private void onTabClose(Tab tab) {
                        if (!isVisible()) return;

                        // Ignore updates to tabs in other tab groups.
                        TabGroupId tabGroupId = tab.getTabGroupId();
                        if (!currentTabGroupIdMatches(tabGroupId)) {
                            return;
                        }

                        List<Tab> relatedTabs = getTabsInGroup(mCurrentTabGroupId);
                        // If the group is empty, update the animation and hide the dialog.
                        if (relatedTabs.isEmpty()) {
                            hideDialog(false);
                            return;
                        }
                        updateDialog();
                    }

                    @Override
                    public void onTabClosePending(
                            List<Tab> closedTabs,
                            boolean isAllTabs,
                            @TabClosingSource int closingSource) {
                        if (ChromeFeatureList.sUndoableTabClosureRework.isEnabled()) return;
                        if (!isVisible() || mSnackbarManager == null || closedTabs.isEmpty()) {
                            return;
                        }

                        // TODO(b/338447134): This shouldn't show a snackbar if the tabs aren't in
                        // this group. However, background closures are currently not-undoable so
                        // this is fine for now...
                        assert closedTabs.size() == 1 || !isAllTabs;
                        @Nullable String singleTabTitle =
                                closedTabs.size() == 1 ? closedTabs.get(0).getTitle() : null;
                        showUndoSnackbar(
                                closedTabs.size(),
                                singleTabTitle,
                                new LegacyUndoEntry(TabModelUtils.getTabIds(closedTabs)));
                    }

                    @Override
                    public void tabClosureCommitted(Tab tab) {
                        if (ChromeFeatureList.sUndoableTabClosureRework.isEnabled()) return;
                        // Allow this to update while invisible so the snackbar updates correctly.
                        onLegacyTabsResolvedExternally(List.of(tab.getId()), /* undone= */ false);
                    }

                    @Override
                    public void onFinishingMultipleTabClosure(List<Tab> tabs, boolean canRestore) {
                        if (ChromeFeatureList.sUndoableTabClosureRework.isEnabled()) return;
                        // Allow this to update while invisible so the snackbar updates correctly.
                        Set<@TabId Integer> tabIds = new HashSet<>(TabModelUtils.getTabIds(tabs));
                        onLegacyTabsResolvedExternally(tabIds, /* undone= */ false);
                    }

                    @Override
                    public void allTabsClosureCommitted(boolean isIncognito) {
                        mReselectableSnapshot = null;
                        // Allow this to update while invisible so the snackbar updates correctly.
                        dismissAllSnackbars();
                    }

                    private void dismissAllSnackbars() {
                        if (mSnackbarManager == null) return;
                        if (ChromeFeatureList.sUndoableTabClosureRework.isEnabled()) {
                            mSnackbarManager.dismissSnackbars(TabGridDialogMediator.this);
                            return;
                        }
                        PostTask.postTask(
                                TaskTraits.UI_DEFAULT,
                                () ->
                                        mSnackbarManager.dismissSnackbars(
                                                TabGridDialogMediator.this));
                    }
                };

        mTabGroupObserver =
                new TabGroupObserver() {
                    @Override
                    public void didChangeTabGroupTitle(TabGroupId tabGroupId, String newTitle) {
                        if (currentTabGroupIdMatches(tabGroupId)
                                && !Objects.equals(
                                        mModel.get(TabGridDialogProperties.HEADER_TITLE),
                                        newTitle)) {
                            int tabsCount = getTabCountForGroup(mCurrentTabGroupId);
                            updateTitle(tabsCount);
                        }
                    }

                    @Override
                    public void didChangeTabGroupColor(
                            TabGroupId tabGroupId, @TabGroupColorId int newColor) {
                        if (currentTabGroupIdMatches(tabGroupId)) {
                            mModel.set(TabGridDialogProperties.TAB_GROUP_COLOR_ID, newColor);
                        }
                    }

                    @Override
                    public void didMoveTabOutOfGroup(Tab movedTab, TabGroupId oldTabGroupId) {
                        if (!isVisible() || !currentTabGroupIdMatches(oldTabGroupId)) return;
                        updateDialog();
                    }

                    @Override
                    public void didMergeTabToGroup(Tab movedTab, boolean isDestinationTab) {
                        if (!isVisible() || mCurrentTabGroupId == null) return;
                        if (currentTabGroupIdMatches(movedTab.getTabGroupId())) {
                            updateDialog();
                        }
                    }
                };

        mCurrentTabModelSupplier.addSyncObserverAndCallIfNonNull(mOnTabModelChanged);

        // Setup ScrimView click Runnable.
        mScrimClickRunnable =
                () -> {
                    hideDialog(true);
                    RecordUserAction.record("TabGridDialog.Exit");
                };
        mModel.set(TabGridDialogProperties.VISIBILITY_LISTENER, this);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);
        mModel.set(TabGridDialogProperties.IS_CONTENT_SENSITIVE, false);
        mModel.set(
                TabGridDialogProperties.UNGROUP_BAR_STATUS,
                TabGridDialogView.UngroupBarStatus.HIDE);
        if (mDesktopWindowStateManager != null) {
            mDesktopWindowStateManager.addObserver(this);
            if (mDesktopWindowStateManager.getAppHeaderState() != null) {
                onAppHeaderStateChanged(mDesktopWindowStateManager.getAppHeaderState());
            }
        }

        TabModel tabModel = mCurrentTabModelSupplier.get();
        assumeNonNull(tabModel);
        if (modalDialogManager != null) {
            TabGroupCreationDialogManager tabGroupCreationDialogManager =
                    new TabGroupCreationDialogManager(activity, modalDialogManager, null);
            TabGroupCreationCallback tabGroupCreationCallback =
                    groupId -> tabGroupCreationDialogManager.showDialog(groupId, tabModel);

            // Dismiss the dialog if open. The dialog should be open when the bottom sheet is
            // visible.
            TabMovedCallback tabMovedCallback = () -> hideDialog(true);
            @Nullable TabGroupListBottomSheetCoordinator tabGroupListBottomSheetCoordinator =
                    new TabGroupListBottomSheetCoordinator(
                            activity,
                            profile,
                            tabGroupCreationCallback,
                            tabMovedCallback,
                            tabModel,
                            bottomSheetController,
                            /* supportsShowNewGroup= */ true,
                            /* destroyOnHide= */ false,
                            /* windowAndroid= */ null,
                            mDataSharingTabManager != null
                                    ? mDataSharingTabManager.getTabGroupUiActionHandler()
                                    : null);

            CollaborationService collaborationService =
                    CollaborationServiceFactory.getForProfile(profile);
            ShowTabListEditor showTabListEditor =
                    tabId -> {
                        setupAndShowTabListEditor(mCurrentTabGroupId);
                        TabListEditorController tabListEditorController =
                                mTabListEditorControllerSupplier.get();
                        assumeNonNull(tabListEditorController);
                        tabListEditorController.selectTabs(
                                Set.of(TabListEditorItemSelectionId.createTabId(tabId)));
                    };
            mTabGridContextMenuCoordinator =
                    new TabGridContextMenuCoordinator(
                            activity,
                            tabBookmarkerSupplier,
                            profile,
                            tabModel,
                            tabGroupListBottomSheetCoordinator,
                            tabGroupCreationDialogManager,
                            shareDelegateSupplier,
                            mTabGroupSyncService,
                            collaborationService,
                            showTabListEditor);
        }

        mBottomSheetObserver =
                new BottomSheetObserver() {
                    @Override
                    public void onSheetOpened(@SheetState int reason) {
                        mModel.set(TabGridDialogProperties.SUPPRESS_ACCESSIBILITY, true);
                    }

                    @Override
                    public void onSheetClosed(@SheetState int reason) {
                        mModel.set(TabGridDialogProperties.SUPPRESS_ACCESSIBILITY, false);
                    }
                };
        mBottomSheetController.addObserver(mBottomSheetObserver);
    }

    @Initializer
    public void initWithNative(
            LazyOneshotSupplier<TabListEditorController> tabListEditorControllerSupplier) {
        mTabListEditorControllerSupplier = tabListEditorControllerSupplier;

        setupToolbarClickHandlers();
        setupToolbarEditText();

        mModel.set(TabGridDialogProperties.MENU_CLICK_LISTENER, getMenuButtonClickListener());

        mModel.set(TabGridDialogProperties.SHARE_BUTTON_CLICK_LISTENER, getShareClickListener());
        mModel.set(
                TabGridDialogProperties.SHARE_IMAGE_TILES_CLICK_LISTENER, getShareClickListener());
        mModel.set(TabGridDialogProperties.SEND_FEEDBACK_RUNNABLE, this::sendFeedback);
    }

    void hideDialog(boolean showAnimation) {
        mReselectableSnapshot = null;
        if (!isVisible()) {
            if (!showAnimation) {
                // Forcibly finish any pending animations.
                mModel.set(TabGridDialogProperties.FORCE_ANIMATION_TO_FINISH, true);
                mModel.set(TabGridDialogProperties.FORCE_ANIMATION_TO_FINISH, false);
            }
            return;
        }

        if (mSnackbarManager != null) {
            mSnackbarManager.dismissSnackbars(TabGridDialogMediator.this);
        }

        mDialogController.prepareHiding();

        // Save the title first so that the animation has the correct title.
        saveCurrentGroupModifiedTitle();
        mHandler.removeCallbacks(mDeferredKeyboardHiddenRunnable);
        mModel.set(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED, false);

        if (!showAnimation) {
            mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, null);
        } else {
            if (mAnimationSourceViewProvider != null && mCurrentTabGroupId != null) {
                mModel.set(
                        TabGridDialogProperties.ANIMATION_SOURCE_VIEW,
                        mAnimationSourceViewProvider.getAnimationSourceViewForTabGroup(
                                mCurrentTabGroupId));
            }
        }
        if (mTabListEditorControllerSupplier != null
                && mTabListEditorControllerSupplier.hasValue()) {
            assumeNonNull(mTabListEditorControllerSupplier.get()).hide();
        }
        // Hide view first. Listener will reset tabs on #finishedHiding.
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);
    }

    /** Returns a boolean indicating if the result of handling the backpress was successful. */
    public boolean handleBackPress() {
        if (mTabListEditorControllerSupplier != null
                && mTabListEditorControllerSupplier.hasValue()) {
            TabListEditorController controller = mTabListEditorControllerSupplier.get();
            assumeNonNull(controller);
            if (controller.isVisible()) {
                controller.hide();
                return !controller.isVisible();
            }
        }
        // If the dialog is not visible, then the back press is not handled.
        if (!isVisible()) {
            return false;
        }
        hideDialog(true);
        RecordUserAction.record("TabGridDialog.Exit");
        return !isVisible();
    }

    // @TabGridDialogView.VisibilityListener
    @Override
    public void finishedHidingDialogView() {
        mDialogController.resetWithListOfTabs(null);
        mDialogController.postHiding();
        // Purge the bitmap reference in the animation.
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, null);
    }

    /**
     * Loads the provided list of tabs into the dialog and returns whether the dialog started to
     * show.
     */
    boolean onReset(@Nullable List<Tab> tabs) {
        mCurrentTabGroupId =
                tabs == null || tabs.isEmpty()
                        ? null
                        : TabGroupId.toOptionalToken(tabs.get(0).getTabGroupId());

        updateTabGroupId();
        if (mCurrentTabGroupId != null) {
            if (mAnimationSourceViewProvider != null) {
                mModel.set(
                        TabGridDialogProperties.ANIMATION_SOURCE_VIEW,
                        mAnimationSourceViewProvider.getAnimationSourceViewForTabGroup(
                                mCurrentTabGroupId));
            } else {
                mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, null);
            }
            updateDialog();
            mModel.set(TabGridDialogProperties.SCRIMVIEW_CLICK_RUNNABLE, mScrimClickRunnable);
            updateDialogScrollPosition();
            mDialogController.prepareDialog();

            mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

            requestShowBottomSheet();
            return true;
        } else if (isVisible()) {
            mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);
        }
        return false;
    }

    /** Destroy any members that needs clean up. */
    public void destroy() {
        removeTabModelObserver(assumeNonNull(mCurrentTabModelSupplier.get()));
        mCurrentTabModelSupplier.removeObserver(mOnTabModelChanged);
        mKeyboardVisibilityDelegate.removeKeyboardVisibilityListener(mKeyboardVisibilityListener);
        mHandler.removeCallbacks(mDeferredKeyboardHiddenRunnable);
        if (mTransitiveSharedGroupObserver != null) {
            mTransitiveSharedGroupObserver
                    .getGroupSharedStateSupplier()
                    .removeObserver(mOnGroupSharedStateChanged);
            mTransitiveSharedGroupObserver
                    .getGroupMembersSupplier()
                    .removeObserver(mOnGroupMembersChanged);
            mTransitiveSharedGroupObserver
                    .getCollaborationIdSupplier()
                    .removeObserver(mOnCollaborationIdChanged);
            mTransitiveSharedGroupObserver.destroy();
        }
        if (mDesktopWindowStateManager != null) {
            mDesktopWindowStateManager.removeObserver(this);
        }
        if (mMessagingBackendService != null && mPersistentMessageObserver != null) {
            mMessagingBackendService.removePersistentMessageObserver(mPersistentMessageObserver);
        }
        mBottomSheetController.removeObserver(mBottomSheetObserver);
    }

    boolean isVisible() {
        return Boolean.TRUE.equals(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));
    }

    void setSelectedTabGroupColor(int selectedColor) {
        mModel.set(TabGridDialogProperties.TAB_GROUP_COLOR_ID, selectedColor);

        if (mCurrentTabGroupId != null) {
            TabModel tabModel = mCurrentTabModelSupplier.get();
            assumeNonNull(tabModel);
            if (tabModel.containsTabGroup(TabGroupId.fromOptionalToken(mCurrentTabGroupId))) {
                tabModel.setTabGroupColor(
                        TabGroupId.fromRawToken(mCurrentTabGroupId), selectedColor);
            }
        }
    }

    private void requestShowBottomSheet() {
        if (mTransitiveSharedGroupObserver != null) {
            @Nullable String collaborationId =
                    mTransitiveSharedGroupObserver.getCollaborationIdSupplier().get();
            if (TabShareUtils.isCollaborationIdValid(collaborationId)) {
                TabGroupShareNoticeBottomSheetCoordinator bottomSheetCoordinator =
                        new TabGroupShareNoticeBottomSheetCoordinator(
                                mBottomSheetController, mActivity, mOriginalProfile);
                bottomSheetCoordinator.requestShowContent();
            }
        }
    }

    void setGridContentSensitivity(boolean contentIsSensitive) {
        mModel.set(TabGridDialogProperties.IS_CONTENT_SENSITIVE, contentIsSensitive);
    }

    private void updateDialog() {
        final int tabCount = getTabCountForGroup(mCurrentTabGroupId);
        if (tabCount == 0) {
            hideDialog(true);
            return;
        }

        updateUngroupBarText(tabCount);

        TabModel tabModel = mCurrentTabModelSupplier.get();
        assumeNonNull(tabModel);
        @TabGroupColorId int color = TabGroupColorId.GREY;
        if (mCurrentTabGroupId != null) {
            color =
                    tabModel.getTabGroupColorWithFallback(
                            TabGroupId.fromRawToken(mCurrentTabGroupId));
        }
        mModel.set(TabGridDialogProperties.TAB_GROUP_COLOR_ID, color);
        updateTitle(tabCount);
    }

    private void updateTitle(int tabsCount) {
        Resources res = mActivity.getResources();

        TabModel tabModel = mCurrentTabModelSupplier.get();
        assumeNonNull(tabModel);
        String storedTitle =
                mCurrentTabGroupId != null
                        ? tabModel.getTabGroupTitle(TabGroupId.fromRawToken(mCurrentTabGroupId))
                        : UNSET_TAB_GROUP_TITLE;
        if (!isTitleUnset(storedTitle)) {
            mModel.set(
                    TabGridDialogProperties.COLLAPSE_BUTTON_CONTENT_DESCRIPTION,
                    res.getQuantityString(
                            R.plurals.accessibility_dialog_back_button_with_group_name,
                            tabsCount,
                            storedTitle,
                            tabsCount));
            mModel.set(TabGridDialogProperties.HEADER_TITLE, storedTitle);
            return;
        }

        mModel.set(
                TabGridDialogProperties.COLLAPSE_BUTTON_CONTENT_DESCRIPTION,
                res.getQuantityString(
                        R.plurals.accessibility_dialog_back_button, tabsCount, tabsCount));
        mModel.set(
                TabGridDialogProperties.HEADER_TITLE,
                TabGroupTitleUtils.getDefaultTitle(mActivity, tabsCount));
    }

    private void updateColorProperties(Context context, boolean isIncognito) {
        @ColorInt
        int dialogBackgroundColor =
                TabUiThemeProvider.getTabGroupDialogBackgroundColor(context, isIncognito);
        ColorStateList tintList =
                isIncognito
                        ? mActivity.getColorStateList(R.color.default_icon_color_light_tint_list)
                        : mActivity.getColorStateList(R.color.default_icon_color_tint_list);
        @ColorInt
        int ungroupBarBackgroundColor =
                TabUiThemeProvider.getTabGridDialogUngroupBarBackgroundColor(context, isIncognito);
        @ColorInt
        int ungroupBarHoveredBackgroundColor =
                TabUiThemeProvider.getTabGridDialogUngroupBarHoveredBackgroundColor(
                        context, isIncognito);
        @ColorInt
        int ungroupBarTextColor =
                TabUiThemeProvider.getTabGridDialogUngroupBarTextColor(context, isIncognito);
        @ColorInt
        int ungroupBarHoveredTextColor =
                TabUiThemeProvider.getTabGridDialogUngroupBarHoveredTextColor(context, isIncognito);
        @ColorInt
        int hairlineColor =
                isIncognito
                        ? ContextCompat.getColor(context, R.color.divider_color_light)
                        : SemanticColorUtils.getDividerColor(context);

        mModel.set(TabGridDialogProperties.DIALOG_BACKGROUND_COLOR, dialogBackgroundColor);
        mModel.set(TabGridDialogProperties.HAIRLINE_COLOR, hairlineColor);
        mModel.set(TabGridDialogProperties.TINT, tintList);
        mModel.set(
                TabGridDialogProperties.DIALOG_UNGROUP_BAR_BACKGROUND_COLOR,
                ungroupBarBackgroundColor);
        mModel.set(
                TabGridDialogProperties.DIALOG_UNGROUP_BAR_HOVERED_BACKGROUND_COLOR,
                ungroupBarHoveredBackgroundColor);
        mModel.set(TabGridDialogProperties.DIALOG_UNGROUP_BAR_TEXT_COLOR, ungroupBarTextColor);
        mModel.set(
                TabGridDialogProperties.DIALOG_UNGROUP_BAR_HOVERED_TEXT_COLOR,
                ungroupBarHoveredTextColor);
        mModel.set(TabGridDialogProperties.IS_INCOGNITO, isIncognito);
    }

    private void updateDialogScrollPosition() {
        // If current selected tab is not within this dialog, always scroll to the top.
        TabModel tabModel = mCurrentTabModelSupplier.get();
        assumeNonNull(tabModel);
        Tab currentTab = tabModel.getCurrentTabSupplier().get();
        if (currentTab == null) return;
        if (!currentTabGroupIdMatches(currentTab.getTabGroupId())) {
            mModel.set(TabGridDialogProperties.INITIAL_SCROLL_INDEX, 0);
            return;
        }
        List<Tab> relatedTabs = getTabsInGroup(mCurrentTabGroupId);
        int initialPosition = relatedTabs.indexOf(currentTab);
        mModel.set(TabGridDialogProperties.INITIAL_SCROLL_INDEX, initialPosition);
    }

    private void setupToolbarClickHandlers() {
        mModel.set(
                TabGridDialogProperties.COLLAPSE_CLICK_LISTENER, getCollapseButtonClickListener());
        mModel.set(TabGridDialogProperties.ADD_CLICK_LISTENER, getAddButtonClickListener());
    }

    private void configureTabListEditorMenu() {
        assert mTabListEditorControllerSupplier != null;

        if (mTabListEditorSetup) {
            return;
        }
        mTabListEditorSetup = true;

        List<TabListEditorAction> actions = new ArrayList<>();
        actions.add(
                TabListEditorSelectionAction.createAction(
                        mActivity, ShowMode.MENU_ONLY, ButtonType.ICON_AND_TEXT, IconPosition.END));
        actions.add(
                TabListEditorCloseAction.createAction(
                        mActivity,
                        ShowMode.MENU_ONLY,
                        ButtonType.ICON_AND_TEXT,
                        IconPosition.START));
        actions.add(
                TabListEditorUngroupAction.createAction(
                        mActivity,
                        ShowMode.MENU_ONLY,
                        ButtonType.ICON_AND_TEXT,
                        IconPosition.START));
        actions.add(
                TabListEditorBookmarkAction.createAction(
                        mActivity,
                        ShowMode.MENU_ONLY,
                        ButtonType.ICON_AND_TEXT,
                        IconPosition.START));
        actions.add(
                TabListEditorShareAction.createAction(
                        mActivity,
                        ShowMode.MENU_ONLY,
                        ButtonType.ICON_AND_TEXT,
                        IconPosition.START));
        assumeNonNull(mTabListEditorControllerSupplier.get())
                .configureToolbarWithMenuItems(actions);
    }

    @EnsuresNonNull("mKeyboardVisibilityListener")
    private void setupToolbarEditText() {
        mKeyboardVisibilityListener =
                new KeyboardVisibilityListener() {
                    @Override
                    public void keyboardObscuringChanged(boolean isObscuring) {
                        if (isObscuring) {
                            mHandler.removeCallbacks(mDeferredKeyboardHiddenRunnable);
                            return;
                        }
                        long remainingMs =
                                mTitleFocusGainedTimeMs
                                        + KEYBOARD_SHOW_SETTLE_MS
                                        - SystemClock.uptimeMillis();
                        if (mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED)
                                && remainingMs > 0) {
                            // Likely a transient hide while the IME is still starting; re-check
                            // once
                            // the settle window has elapsed. See KEYBOARD_SHOW_SETTLE_MS.
                            mHandler.removeCallbacks(mDeferredKeyboardHiddenRunnable);
                            mHandler.postDelayed(mDeferredKeyboardHiddenRunnable, remainingMs);
                            return;
                        }
                        onKeyboardHidden();
                    }
                };
        mKeyboardVisibilityDelegate.addKeyboardVisibilityListener(mKeyboardVisibilityListener);

        TextWatcher textWatcher =
                new EmptyTextWatcher() {
                    @Override
                    public void afterTextChanged(Editable s) {
                        if (!mIsUpdatingTitle) return;
                        mCurrentGroupModifiedTitle = s.toString();
                    }
                };
        mModel.set(TabGridDialogProperties.TITLE_TEXT_WATCHER, textWatcher);

        View.OnFocusChangeListener onFocusChangeListener =
                (View _, boolean hasFocus) -> {
                    if (hasFocus) {
                        mTitleFocusGainedTimeMs = SystemClock.uptimeMillis();
                    } else {
                        mHandler.removeCallbacks(mDeferredKeyboardHiddenRunnable);
                    }
                    mIsUpdatingTitle = hasFocus;
                    mModel.set(TabGridDialogProperties.IS_KEYBOARD_VISIBLE, hasFocus);
                    mModel.set(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED, hasFocus);
                    mModel.set(TabGridDialogProperties.TITLE_CURSOR_VISIBILITY, hasFocus);
                };
        mModel.set(TabGridDialogProperties.TITLE_TEXT_ON_FOCUS_LISTENER, onFocusChangeListener);
    }

    /** Handles a keyboard hide that is treated as the user finishing the title edit. */
    private void onKeyboardHidden() {
        mModel.set(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED, false);
        saveCurrentGroupModifiedTitle();
    }

    /**
     * Runs once {@link #KEYBOARD_SHOW_SETTLE_MS} has elapsed after a keyboard hide that arrived
     * shortly after the title gained focus. Only treats it as a real hide if the keyboard is still
     * not showing and the title is still focused.
     */
    private void onDeferredKeyboardHidden() {
        if (!mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED)) return;
        View decorView = mActivity.getWindow().getDecorView();
        if (mKeyboardVisibilityDelegate.isKeyboardObscuring(decorView)) return;
        onKeyboardHidden();
    }

    private View.OnClickListener getCollapseButtonClickListener() {
        return _ -> {
            hideDialog(true);
            RecordUserAction.record("TabGridDialog.Exit");
        };
    }

    private View.OnClickListener getAddButtonClickListener() {
        return _ -> {
            // Cache the group ID before hideDialog clears mCurrentTabGroupId.
            Token tabGroupId = mCurrentTabGroupId;
            List<Tab> tabsInGroup = getTabsInGroup(tabGroupId);
            hideDialog(false);

            TabModel tabModel = mCurrentTabModelSupplier.get();
            assumeNonNull(tabModel);

            if (tabsInGroup.isEmpty()) {
                TabCreatorUtil.launchNtp(tabModel.getTabCreator());
                return;
            }

            Profile profile = tabModel.getProfile();
            UrlConstantResolver urlConstantResolver =
                    UrlConstantResolverFactory.getForProfile(profile);

            TabGroupUtils.openUrlInGroup(
                    tabModel,
                    urlConstantResolver.getNtpUrl(),
                    TabGroupId.fromOptionalToken(tabGroupId),
                    TabLaunchType.FROM_TAB_GROUP_UI);
            RecordUserAction.record(
                    "MobileNewTabOpened."
                            + TabUiMetricsHelper.getComponentNameForMetrics(mComponentId));
        };
    }

    @VisibleForTesting
    public void onToolbarMenuItemClick(
            int menuId,
            Token tabGroupId,
            @Nullable String collaborationId,
            @Nullable ListViewTouchTracker listViewTouchTracker) {
        // Collaboration IDs will not change without the menu somehow being dismissed. This assert
        // should always hold.
        assert mTransitiveSharedGroupObserver == null
                || Objects.equals(
                        collaborationId,
                        mTransitiveSharedGroupObserver.getCollaborationIdSupplier().get());

        TabGroupId groupId = TabGroupId.fromRawToken(tabGroupId);
        if (!currentTabGroupIdMatches(groupId)) return;
        EitherGroupId eitherId = EitherGroupId.createLocalId(new LocalTabGroupId(groupId));

        if (menuId == R.id.ungroup_tab || menuId == R.id.select_tabs) {
            RecordUserAction.record("TabGridDialogMenu.SelectTabs");
            mModel.set(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED, false);
            if (setupAndShowTabListEditor(tabGroupId)) {
                TabUiMetricsHelper.recordSelectionEditorOpenMetrics(
                        TabListEditorOpenMetricGroups.OPEN_FROM_DIALOG, mActivity);
            }
        } else if (menuId == R.id.edit_group_name) {
            RecordUserAction.record("TabGridDialogMenu.Rename");
            mModel.set(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED, true);
        } else if (menuId == R.id.edit_group_color) {
            RecordUserAction.record("TabGridDialogMenu.EditColor");
            mShowColorPickerPopupRunnable.run();
            TabUiMetricsHelper.recordTabGroupColorChangeActionMetrics(
                    TabGroupColorChangeActionType.VIA_OVERFLOW_MENU);
        } else if (menuId == R.id.manage_sharing) {
            RecordUserAction.record("TabGridDialogMenu.ManageSharing");
            mDataSharingTabManager.createOrManageFlow(
                    eitherId,
                    CollaborationServiceShareOrManageEntryPoint.ANDROID_TAB_GRID_DIALOG_MANAGE,
                    /* createGroupFinishedCallback= */ null);
        } else if (menuId == R.id.recent_activity) {
            RecordUserAction.record("TabGridDialogMenu.RecentActivity");
            assumeNonNull(collaborationId);
            mDataSharingTabManager.showRecentActivity(mActivity, collaborationId);
            dismissAllDirtyTabMessagesForCurrentGroup();
        } else if (menuId == R.id.close_tab_group || menuId == R.id.delete_tab_group) {
            boolean hideTabGroups = menuId == R.id.close_tab_group;
            if (hideTabGroups) {
                RecordUserAction.record("TabGridDialogMenu.Close");
            } else {
                RecordUserAction.record("TabGridDialogMenu.Delete");
            }

            boolean allowUndo = TabClosureParamsUtils.shouldAllowUndo(listViewTouchTracker);

            TabModel tabModel = mCurrentTabModelSupplier.get();
            assumeNonNull(tabModel);
            TabUiUtils.closeTabGroup(
                    tabModel,
                    groupId,
                    TabClosingSource.BOTTOM_TAB_GROUP_STRIP,
                    allowUndo,
                    hideTabGroups,
                    /* didCloseCallback= */ null);
        } else if (menuId == R.id.delete_shared_group) {
            RecordUserAction.record("TabGridDialogMenu.DeleteShared");
            mDataSharingTabManager.leaveOrDeleteFlow(
                    eitherId,
                    CollaborationServiceLeaveOrDeleteEntryPoint.ANDROID_TAB_GRID_DIALOG_DELETE);
        } else if (menuId == R.id.leave_group) {
            RecordUserAction.record("TabGridDialogMenu.LeaveShared");
            mDataSharingTabManager.leaveOrDeleteFlow(
                    eitherId,
                    CollaborationServiceLeaveOrDeleteEntryPoint.ANDROID_TAB_GRID_DIALOG_LEAVE);
        }
    }

    @EnsuresNonNull("mTabGridDialogMenuCoordinator")
    private View.OnClickListener getMenuButtonClickListener() {
        assert mTabListEditorControllerSupplier != null;

        if (mTabGridDialogMenuCoordinator == null) {
            Supplier<@Nullable TabGroupId> tabGroupIdSupplier =
                    () -> TabGroupId.fromOptionalToken(mCurrentTabGroupId);
            mTabGridDialogMenuCoordinator =
                    new TabGridDialogMenuCoordinator(
                            (menuId, id, collaborationId, listViewTouchTracker) ->
                                    onToolbarMenuItemClick(
                                            menuId,
                                            id.getToken(),
                                            collaborationId,
                                            listViewTouchTracker),
                            () -> assumeNonNull(mCurrentTabModelSupplier.get()),
                            tabGroupIdSupplier,
                            mTabGroupSyncService,
                            mCollaborationService,
                            mActivity);
        }

        return mTabGridDialogMenuCoordinator.getOnClickListener();
    }

    private View.OnClickListener getShareClickListener() {
        return _ -> handleShareClick();
    }

    private void sendFeedback() {
        if (!FeedbackPolicyManager.getInstance().isUserFeedbackAllowed()) {
            return;
        }
        HelpAndFeedbackLauncher launcher =
                HelpAndFeedbackLauncherFactory.getForProfile(mOriginalProfile);
        String tag = mActivity.getPackageName() + SHARE_FEEDBACK_CATEGORY_SUFFIX;
        launcher.showFeedback(mActivity, /* url= */ null, tag);
        RecordUserAction.record("TabGridDialog.SendFeedback");
    }

    private void handleShareClick() {
        assert mCollaborationService.getServiceStatus().isAllowedToJoin();

        saveCurrentGroupModifiedTitle();
        TabModel tabModel = mCurrentTabModelSupplier.get();
        assumeNonNull(tabModel);

        TabUiUtils.startShareTabGroupFlow(
                tabModel,
                mDataSharingTabManager,
                TabGroupId.fromOptionalToken(mCurrentTabGroupId),
                CollaborationServiceShareOrManageEntryPoint.DIALOG_TOOLBAR_BUTTON);
    }

    private void updateTabGroupId() {
        if (mTransitiveSharedGroupObserver == null) return;

        TabModel tabModel = mCurrentTabModelSupplier.get();
        assumeNonNull(tabModel);
        boolean isIncognitoBranded = tabModel.isIncognitoBranded();
        if (isIncognitoBranded
                || !mCollaborationService.getServiceStatus().isAllowedToJoin()
                || mCurrentTabGroupId == null) {
            mTransitiveSharedGroupObserver.setTabGroupId(/* tabGroupId= */ null);
            return;
        }

        mTransitiveSharedGroupObserver.setTabGroupId(TabGroupId.fromRawToken(mCurrentTabGroupId));
    }

    private void onCollaborationIdChanged(@Nullable String collaborationId) {
        if (TabShareUtils.isCollaborationIdValid(collaborationId)) {
            showOrUpdateCollaborationActivityMessageCard();
        } else {
            removeCollaborationActivityMessageCard();
        }
        int tabCount = getTabCountForGroup(mCurrentTabGroupId);
        updateUngroupBarText(tabCount);
    }

    private boolean shouldShowShareButton() {
        return !assumeNonNull(mCurrentTabModelSupplier.get()).isIncognitoBranded()
                && mCollaborationService.getServiceStatus().isAllowedToCreate();
    }

    private boolean shouldShowSendFeedback() {
        return FeedbackPolicyManager.getInstance().isUserFeedbackAllowed()
                && mCollaborationService.getServiceStatus().isAllowedToJoin()
                && ChromeFeatureList.getFieldTrialParamByFeatureAsBoolean(
                        DATA_SHARING, SHOW_SEND_FEEDBACK_PARAM, true);
    }

    private void onGroupSharedStateChanged(@Nullable @GroupSharedState Integer groupSharedState) {
        if (groupSharedState == null || groupSharedState == GroupSharedState.NOT_SHARED) {
            mModel.set(
                    TabGridDialogProperties.SHARE_BUTTON_STRING_RES,
                    R.string.tab_grid_share_button_text);
            mModel.set(TabGridDialogProperties.SHOW_SHARE_BUTTON, shouldShowShareButton());
            mModel.set(TabGridDialogProperties.SHOW_IMAGE_TILES, false);
            mModel.set(TabGridDialogProperties.SHOW_SEND_FEEDBACK, false);
        } else {
            mModel.set(TabGridDialogProperties.SHOW_SHARE_BUTTON, false);
            mModel.set(TabGridDialogProperties.SHOW_IMAGE_TILES, true);
            mModel.set(TabGridDialogProperties.SHOW_SEND_FEEDBACK, shouldShowSendFeedback());
        }
    }

    private void onGroupMembersChanged(@Nullable List<GroupMember> members) {
        if (mSharedImageTilesCoordinator == null) return;

        assumeNonNull(mTransitiveSharedGroupObserver);
        String collaborationId = mTransitiveSharedGroupObserver.getCollaborationIdSupplier().get();
        if (members != null && TabShareUtils.isCollaborationIdValid(collaborationId)) {
            mSharedImageTilesCoordinator.onGroupMembersChanged(collaborationId, members);
        } else {
            mSharedImageTilesCoordinator.onGroupMembersChanged(
                    /* collaborationId= */ null, /* members= */ null);
        }
    }

    private List<Tab> getTabsInGroup(@Nullable Token tabGroupId) {
        return assumeNonNull(mCurrentTabModelSupplier.get())
                .getTabsInGroup(TabGroupId.fromOptionalToken(tabGroupId));
    }

    private int getTabCountForGroup(@Nullable Token tabGroupId) {
        return assumeNonNull(mCurrentTabModelSupplier.get())
                .getTabCountForGroup(TabGroupId.fromOptionalToken(tabGroupId));
    }

    private void saveCurrentGroupModifiedTitle() {
        if (mCurrentGroupModifiedTitle == null) return;

        TabModel tabModel = mCurrentTabModelSupplier.get();
        assumeNonNull(tabModel);
        if (!tabModel.containsTabGroup(TabGroupId.fromOptionalToken(mCurrentTabGroupId))) return;
        assumeNonNull(mCurrentTabGroupId);

        int tabsCount = getTabCountForGroup(mCurrentTabGroupId);
        if (isTitleUnset(mCurrentGroupModifiedTitle)
                || TabGroupTitleUtils.isDefaultTitle(
                        mActivity, mCurrentGroupModifiedTitle, tabsCount)) {
            // When dialog title is unset or was unchanged, delete previously stored title and
            // restore default title.
            tabModel.deleteTabGroupTitle(TabGroupId.fromRawToken(mCurrentTabGroupId));

            String originalTitle = TabGroupTitleUtils.getDefaultTitle(mActivity, tabsCount);
            mModel.set(
                    TabGridDialogProperties.COLLAPSE_BUTTON_CONTENT_DESCRIPTION,
                    mActivity
                            .getResources()
                            .getQuantityString(
                                    R.plurals.accessibility_dialog_back_button,
                                    tabsCount,
                                    tabsCount));
            mModel.set(TabGridDialogProperties.HEADER_TITLE, originalTitle);
            // Setting the tab group title to unset ensures the default title isn't saved, but
            // observers downstream will update to the correct default title.
            tabModel.setTabGroupTitle(
                    TabGroupId.fromRawToken(mCurrentTabGroupId), UNSET_TAB_GROUP_TITLE);
            mCurrentGroupModifiedTitle = null;
            RecordUserAction.record("TabGridDialog.ResetTabGroupName");
            return;
        }
        tabModel.setTabGroupTitle(
                TabGroupId.fromRawToken(mCurrentTabGroupId), mCurrentGroupModifiedTitle);
        mModel.set(
                TabGridDialogProperties.COLLAPSE_BUTTON_CONTENT_DESCRIPTION,
                mActivity
                        .getResources()
                        .getQuantityString(
                                R.plurals.accessibility_dialog_back_button_with_group_name,
                                tabsCount,
                                mCurrentGroupModifiedTitle,
                                tabsCount));
        mModel.set(TabGridDialogProperties.HEADER_TITLE, mCurrentGroupModifiedTitle);
        RecordUserAction.record("TabGridDialog.TabGroupNamedInDialog");
        mCurrentGroupModifiedTitle = null;
    }

    private boolean onUndoableClosure(UndoClosureSnapshot snapshot) {
        if (!ChromeFeatureList.sUndoableTabClosureRework.isEnabled()) return false;
        mReselectableSnapshot = null;

        if (!isVisible()
                || mSnackbarManager == null
                || !mSnackbarManager.canShowSnackbar()
                || snapshot.tabs.isEmpty()) {
            return false;
        }
        if (mCurrentTabGroupId == null
                || !snapshot.groups.containsKey(TabGroupId.fromRawToken(mCurrentTabGroupId))) {
            return false;
        }

        mReselectableSnapshot = snapshot.hasSelectedTab() ? snapshot : null;

        showUndoSnackbar(
                snapshot.tabs.size(),
                snapshot.tabs.size() == 1 ? snapshot.tabs.get(0).title : null,
                snapshot);
        return true;
    }

    private void onLegacyTabsResolvedExternally(Collection<@TabId Integer> tabIds, boolean undone) {
        if (mShownLegacyBars.isEmpty()) return;

        List<LegacyUndoEntry> resolvedBars = new ArrayList<>();
        for (Iterator<LegacyUndoEntry> iterator = mShownLegacyBars.iterator();
                iterator.hasNext(); ) {
            LegacyUndoEntry entry = iterator.next();
            if (entry.mRemainingTabIds.removeAll(tabIds) && undone) {
                entry.mAnyUndoneExternally = true;
            }
            if (!entry.mRemainingTabIds.isEmpty()) continue;

            iterator.remove();
            if (entry.mAnyUndoneExternally) {
                RecordHistogram.recordSparseHistogram(
                        "Tab.CloseUndoBar.UndoneExternally", entry.mUmaType);
            } else {
                RecordHistogram.recordSparseHistogram("Tab.CloseUndoBar.Dismissed", entry.mUmaType);
            }
            resolvedBars.add(entry);
        }

        // Dismiss after iterating, as the dismissal re-enters onDismissNoAction(), which returns
        // early for untracked bars (no histogram, no commit).
        if (mSnackbarManager == null) return;
        for (LegacyUndoEntry entry : resolvedBars) {
            mSnackbarManager.dismissSnackbars(TabGridDialogMediator.this, entry);
        }
    }

    private void showUndoSnackbar(
            int tabCount, @Nullable String singleTabTitle, Object actionData) {
        if (mSnackbarManager == null || !mSnackbarManager.canShowSnackbar()) return;
        if (actionData instanceof LegacyUndoEntry entry) {
            mShownLegacyBars.add(entry);
        }
        boolean singleTab = tabCount == 1;
        @Nullable String content =
                singleTab ? singleTabTitle : String.format(Locale.getDefault(), "%d", tabCount);
        int umaIdentifier =
                singleTab ? Snackbar.UMA_TAB_CLOSE_UNDO : Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO;
        @StringRes
        int templateRes =
                singleTab ? R.string.undo_bar_close_message : R.string.undo_bar_close_all_message;
        mSnackbarManager.showSnackbar(
                Snackbar.make(content, this, Snackbar.TYPE_ACTION, umaIdentifier)
                        .setTemplateText(mActivity.getString(templateRes))
                        .setAction(mActivity.getString(R.string.undo), actionData));
    }

    // SnackbarManager.SnackbarController implementation.
    @Override
    public void onAction(@Nullable Object actionData) {
        assumeNonNull(actionData);
        TabModel model = assumeNonNull(mCurrentTabModelSupplier.get());
        if (actionData instanceof UndoClosureSnapshot snapshot) {
            RecordHistogram.recordSparseHistogram(
                    "Tab.CloseUndoBar.Undone", getUndoBarUmaType(snapshot));
            // Reference equality is intentional: each closure creates a distinct snapshot
            // instance, and only the most recently queued closure may reselect a tab.
            boolean reselect = !model.isIncognitoBranded() && snapshot == mReselectableSnapshot;
            mReselectableSnapshot = null;
            UndoClosureRestorer.restoreClosure(
                    model,
                    snapshot,
                    reselect,
                    mActivity,
                    mSnackbarManager,
                    mDataSharingTabManager.getTabGroupUiActionHandler());
            return;
        }
        LegacyUndoEntry entry = (LegacyUndoEntry) actionData;
        if (!mShownLegacyBars.remove(entry)) return;
        RecordHistogram.recordSparseHistogram("Tab.CloseUndoBar.Undone", entry.mUmaType);
        for (@TabId int tabId : entry.mRemainingTabIds) {
            model.cancelTabClosure(tabId);
        }
    }

    @Override
    public void onDismissNoAction(@Nullable Object actionData) {
        assumeNonNull(actionData);
        // Snapshot closures are committed at close time, so there is nothing to commit here, but
        // run any deferred cleanup attached to the snapshot.
        if (actionData instanceof UndoClosureSnapshot snapshot) {
            RecordHistogram.recordSparseHistogram(
                    "Tab.CloseUndoBar.Dismissed", getUndoBarUmaType(snapshot));
            if (snapshot == mReselectableSnapshot) {
                mReselectableSnapshot = null;
            }
            snapshot.cleanup();
            return;
        }
        LegacyUndoEntry entry = (LegacyUndoEntry) actionData;
        if (!mShownLegacyBars.remove(entry)) return;
        RecordHistogram.recordSparseHistogram("Tab.CloseUndoBar.Dismissed", entry.mUmaType);
        TabModel model = assumeNonNull(mCurrentTabModelSupplier.get());
        for (@TabId int tabId : entry.mRemainingTabIds) {
            model.commitTabClosure(tabId);
        }
    }

    private static int getUndoBarUmaType(UndoClosureSnapshot snapshot) {
        return snapshot.tabs.size() == 1
                ? Snackbar.UMA_TAB_CLOSE_UNDO
                : Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO;
    }

    // OnLongPressTabItemEventListener implementation
    @Override
    public @Nullable CancelLongPressTabItemEventListener onLongPressEvent(
            @TabId int tabId, @Nullable View cardView) {
        return onLongPressEvent(tabId, cardView, mTabGridContextMenuCoordinator);
    }

    @VisibleForTesting
    @Nullable
    static CancelLongPressTabItemEventListener onLongPressEvent(
            @TabId int tabId,
            @Nullable View cardView,
            @Nullable TabGridContextMenuCoordinator tabGridContextMenuCoordinator) {
        if (tabGridContextMenuCoordinator != null && cardView != null) {
            tabGridContextMenuCoordinator.showMenu(
                    new ViewRectProvider(cardView, TabGridViewRectUpdater::new),
                    tabId,
                    /* focusable= */ true);
            return tabGridContextMenuCoordinator::dismiss;
        }
        return null;
    }

    /**
     * Updates the status of the ungroup bar in the dialog view.
     *
     * @param status The {@link TabGridDialogView.UngroupBarStatus} to set.
     */
    void updateUngroupBarStatus(@TabGridDialogView.UngroupBarStatus int status) {
        mModel.set(TabGridDialogProperties.UNGROUP_BAR_STATUS, status);
    }

    private boolean setupAndShowTabListEditor(@Nullable Token currentTabGroupId) {
        if (mTabListEditorControllerSupplier == null) return false;

        List<Tab> tabs = getTabsInGroup(currentTabGroupId);
        // Setup dialog selection editor.
        assumeNonNull(mTabListEditorControllerSupplier.get())
                .show(
                        tabs,
                        /* tabGroupSyncIds= */ Collections.emptyList(),
                        mRecyclerViewPositionSupplier.get());
        configureTabListEditorMenu();
        return true;
    }

    private void onTabModelChanged(@Nullable TabModel newTabModel, @Nullable TabModel oldTabModel) {
        removeTabModelObserver(oldTabModel);
        mReselectableSnapshot = null;
        if (oldTabModel != null
                && mSnackbarManager != null
                && ChromeFeatureList.sUndoableTabClosureRework.isEnabled()) {
            mSnackbarManager.dismissSnackbars(this);
        }

        if (newTabModel != null) {
            boolean isIncognito = newTabModel.isIncognito();
            updateColorProperties(mActivity, isIncognito);
            newTabModel.addObserver(mTabModelObserver);
            newTabModel.addTabGroupObserver(mTabGroupObserver);
            UndoBarCallbackHost.addCallback(newTabModel, mUndoBarCallback);
        }
    }

    private void removeTabModelObserver(@Nullable TabModel tabModel) {
        if (tabModel != null) {
            tabModel.removeObserver(mTabModelObserver);
            tabModel.removeTabGroupObserver(mTabGroupObserver);
            UndoBarCallbackHost.removeCallback(tabModel, mUndoBarCallback);
        }
    }

    private boolean currentTabGroupIdMatches(@Nullable TabGroupId otherTabGroupId) {
        return mCurrentTabGroupId != null
                && otherTabGroupId != null
                && mCurrentTabGroupId.equals(otherTabGroupId.getToken());
    }

    @Nullable Token getCurrentTabGroupIdForTesting() {
        return mCurrentTabGroupId;
    }

    void setCurrentTabGroupIdForTesting(@Nullable Token tabGroupId) {
        var oldValue = mCurrentTabGroupId;
        mCurrentTabGroupId = tabGroupId;
        ResettersForTesting.register(() -> mCurrentTabGroupId = oldValue);
    }

    KeyboardVisibilityListener getKeyboardVisibilityListenerForTesting() {
        return mKeyboardVisibilityListener;
    }

    boolean getIsUpdatingTitleForTesting() {
        return mIsUpdatingTitle;
    }

    @Nullable String getCurrentGroupModifiedTitleForTesting() {
        return mCurrentGroupModifiedTitle;
    }

    Runnable getScrimClickRunnableForTesting() {
        return mScrimClickRunnable;
    }

    void setReselectableSnapshotForTesting(@Nullable UndoClosureSnapshot snapshot) {
        var oldValue = mReselectableSnapshot;
        mReselectableSnapshot = snapshot;
        ResettersForTesting.register(() -> mReselectableSnapshot = oldValue);
    }

    private void removeCollaborationActivityMessageCard() {
        mDialogController.removeMessageCardItem(MessageType.COLLABORATION_ACTIVITY);
        mCollaborationActivityPropertyModel = null;
    }

    private void updateOnMatch(PersistentMessage message) {
        if (message.attribution.tabGroupMetadata == null
                || message.attribution.tabGroupMetadata.localTabGroupId == null) return;
        if (Objects.equals(
                mCurrentTabGroupId,
                message.attribution.tabGroupMetadata.localTabGroupId.tabGroupId.getToken())) {
            showOrUpdateCollaborationActivityMessageCard();
        }
    }

    private void dismissAllDirtyTabMessagesForCurrentGroup() {
        @Nullable String collaborationId =
                TabShareUtils.getCollaborationIdOrNull(
                        TabGroupId.fromOptionalToken(mCurrentTabGroupId), mTabGroupSyncService);
        if (mMessagingBackendService != null && collaborationId != null) {
            mMessagingBackendService.clearDirtyTabMessagesForGroup(collaborationId);
        }
    }

    private void showOrUpdateCollaborationActivityMessageCard() {
        if (mCurrentTabGroupId == null) {
            assert mCollaborationActivityPropertyModel == null;
            return;
        }

        EitherGroupId eitherGroupId =
                EitherGroupId.createLocalId(
                        new LocalTabGroupId(TabGroupId.fromRawToken(mCurrentTabGroupId)));
        assumeNonNull(mMessagingBackendService);
        List<PersistentMessage> messages =
                mMessagingBackendService.getMessagesForGroup(
                        eitherGroupId, /* type= */ PersistentNotificationType.DIRTY_TAB);
        Map<Integer, Integer> collaborationEventCounts = new HashMap<>();
        for (PersistentMessage message : messages) {
            collaborationEventCounts.merge(message.collaborationEvent, 1, Integer::sum);
        }
        // Added and updated will both be presented as new changes.
        int tabsAdded =
                collaborationEventCounts.getOrDefault(CollaborationEvent.TAB_ADDED, 0)
                        + collaborationEventCounts.getOrDefault(CollaborationEvent.TAB_UPDATED, 0);

        // Query for tombstoned entries from backend and look for the tab removals.
        List<PersistentMessage> tombstonedMessages =
                mMessagingBackendService.getMessages(PersistentNotificationType.TOMBSTONED);
        int tabsClosed = 0;
        for (PersistentMessage message : tombstonedMessages) {
            if (message.collaborationEvent != CollaborationEvent.TAB_REMOVED) continue;
            if (!mCurrentTabGroupId.equals(
                    TabGroupId.toOptionalToken(MessageUtils.extractTabGroupId(message)))) {
                continue;
            }
            tabsClosed++;
        }

        if (tabsAdded == 0 && tabsClosed == 0) {
            removeCollaborationActivityMessageCard();
            return;
        }

        if (mCollaborationActivityPropertyModel == null) {
            mCollaborationActivityPropertyModel =
                    new CollaborationActivityMessageCardViewModel(
                            mActivity,
                            this::showRecentActivityOrDismissActivityMessageCard,
                            _ -> {
                                // TODO(crbug.com/391946087): this shouldn't be required once
                                // clearDirtyTabMessagesForCurrentGroup is fixed.
                                removeCollaborationActivityMessageCard();

                                dismissAllDirtyTabMessagesForCurrentGroup();
                                RecordUserAction.record(
                                        "TabGridDialog.CollaborationActivityCard.Dismissed");
                            });
        }
        mCollaborationActivityPropertyModel.updateDescriptionText(mActivity, tabsAdded, tabsClosed);

        if (!mDialogController.messageCardExists(MessageType.COLLABORATION_ACTIVITY)) {
            mDialogController.addMessageCardItem(
                    /* position= */ 0, mCollaborationActivityPropertyModel.getPropertyModel());
        }
    }

    private void showRecentActivityOrDismissActivityMessageCard() {
        RecordUserAction.record("TabGridDialog.CollaborationActivityCard.Clicked");
        assert mTransitiveSharedGroupObserver != null;
        String collaborationId = mTransitiveSharedGroupObserver.getCollaborationIdSupplier().get();
        if (TabShareUtils.isCollaborationIdValid(collaborationId)) {
            mDataSharingTabManager.showRecentActivity(mActivity, collaborationId);
        } else {
            // TODO(crbug.com/391946087): this shouldn't be required once
            // clearDirtyTabMessagesForCurrentGroup is fixed.
            removeCollaborationActivityMessageCard();
        }
        dismissAllDirtyTabMessagesForCurrentGroup();
    }

    private void updateUngroupBarText(int tabCount) {
        @StringRes int ungroupBarTextId = R.string.remove_tab_from_group;
        if (tabCount == 1) {
            boolean isMember = MemberRole.MEMBER == getMemberRole();
            ungroupBarTextId =
                    isMember
                            ? R.string.remove_last_tab_action_member
                            : R.string.remove_last_tab_action;
        }

        Resources res = mActivity.getResources();
        mModel.set(
                TabGridDialogProperties.DIALOG_UNGROUP_BAR_TEXT, res.getString(ungroupBarTextId));
    }

    private @MemberRole int getMemberRole() {
        if (!mCollaborationService.getServiceStatus().isAllowedToJoin()) return MemberRole.UNKNOWN;

        assumeNonNull(mTransitiveSharedGroupObserver);

        @Nullable String collaborationId =
                mTransitiveSharedGroupObserver.getCollaborationIdSupplier().get();
        if (!TabShareUtils.isCollaborationIdValid(collaborationId)) return MemberRole.UNKNOWN;

        return mCollaborationService.getCurrentUserRoleForGroup(collaborationId);
    }

    /** AppHeaderObserver implementation */
    @Override
    public void onAppHeaderStateChanged(AppHeaderState state) {
        mModel.set(TabGridDialogProperties.APP_HEADER_HEIGHT, state.getAppHeaderHeight());
    }
}
