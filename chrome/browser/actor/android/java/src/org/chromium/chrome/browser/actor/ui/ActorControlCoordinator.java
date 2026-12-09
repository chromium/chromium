// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.ui;

import android.text.TextUtils;

import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.ActorTaskState;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicMetrics;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_bottom_sheet.CoBrowseComponentProvider.TabSelectionDelegate;
import org.chromium.chrome.browser.tab_bottom_sheet.PeekViewManager;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetManager;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetPeekProperties;
import org.chromium.ui.modelutil.PropertyModel;

/** Concrete implementation of PeekViewManager for Actor Control. */
@NullMarked
public class ActorControlCoordinator implements PeekViewManager, ActorControlStateTracker.Observer {
    private static final String TAG = "ActorControlCoordin";

    private final ActorControlMediator mMediator;
    private final PropertyModel mModel;
    private final TabBottomSheetManager mTabBottomSheetManager;
    private final TabSelectionDelegate mTabSelectionDelegate;
    private final ActorControlStateTracker mStateTracker;

    private PeekViewUiState mPeekViewUiState = PeekViewUiState.DEFAULT;
    private boolean mHasAutoExpanded;

    /**
     * Constructs a new {@link ActorControlCoordinator}.
     *
     * @param tabBottomSheetManager The {@link TabBottomSheetManager} for the tab bottom sheet.
     * @param stateTracker The tracker for the UI state.
     * @param tabSelectionDelegate The delegate to handle tab selection.
     */
    public ActorControlCoordinator(
            TabBottomSheetManager tabBottomSheetManager,
            ActorControlStateTracker stateTracker,
            TabSelectionDelegate tabSelectionDelegate) {
        mTabBottomSheetManager = tabBottomSheetManager;
        mStateTracker = stateTracker;
        mTabSelectionDelegate = tabSelectionDelegate;

        mModel =
                new PropertyModel.Builder(TabBottomSheetPeekProperties.ALL_KEYS)
                        .with(
                                TabBottomSheetPeekProperties.PEEK_ICON_ID,
                                R.drawable.ic_spark_4c_16dp)
                        .with(TabBottomSheetPeekProperties.TITLE_TEXT, "")
                        .with(
                                TabBottomSheetPeekProperties.TITLE_TEXT_APPEARANCE_ID,
                                R.style.TextAppearance_TextAccentMediumThick_Primary)
                        .with(
                                TabBottomSheetPeekProperties.ON_ACTION_BUTTON_CLICKED,
                                this::onActorControlClicked)
                        .with(TabBottomSheetPeekProperties.ON_CLOSE_CLICKED, this::onCloseClicked)
                        .with(
                                TabBottomSheetPeekProperties.ON_PEEK_VIEW_CLICKED,
                                this::onPeekViewClicked)
                        .build();

        mMediator = new ActorControlMediator(mModel);

        mStateTracker.addObserver(this);
    }

    @Override
    public void onStateChanged() {
        updatePeekView();
    }

    private void updatePeekView() {
        @ActorTaskState Integer taskState = mStateTracker.getLatestTaskState();
        boolean isAssociated = mStateTracker.isActiveTaskAssociatedWithConversation();
        String title = resolvePeekTitle(isAssociated);

        if (isAssociated && taskState != null) {
            switch (taskState) {
                case ActorTaskState.CREATED:
                case ActorTaskState.CANCELLED:
                    setPeekViewContent(title, PeekViewUiState.DEFAULT);
                    mHasAutoExpanded = false;
                    break;
                case ActorTaskState.ACTING:
                case ActorTaskState.REFLECTING:
                    {
                        ActorTask activeTask =
                                mStateTracker.getActiveTaskAssociatedWithCurrentConversation();
                        String stepProgress = null;
                        if (activeTask != null
                                && ChromeFeatureList.sActorStepProgressNotification.isEnabled()) {
                            stepProgress = activeTask.getCurrentActionName();
                        }
                        setPeekViewContent(title, PeekViewUiState.ACTING, stepProgress);
                        mHasAutoExpanded = false;
                        break;
                    }
                case ActorTaskState.PAUSED_BY_USER:
                    setPeekViewContent(title, PeekViewUiState.PAUSED);
                    mHasAutoExpanded = false;
                    break;
                case ActorTaskState.PAUSED_BY_ACTOR:
                case ActorTaskState.WAITING_ON_USER:
                case ActorTaskState.FINISHED:
                case ActorTaskState.FAILED:
                    {
                        boolean isWaitingCompletion =
                                taskState == ActorTaskState.FINISHED
                                        || taskState == ActorTaskState.FAILED;
                        if (isWaitingCompletion
                                && mTabBottomSheetManager.isSheetShowing()
                                && !mTabBottomSheetManager.isInPeekMode()) {
                            mStateTracker.clearWaitingState();
                            break;
                        }
                        if (!mHasAutoExpanded
                                && !mTabBottomSheetManager.isSheetShowing()
                                && mStateTracker.isCurrentTabActuatedTab()) {
                            mTabBottomSheetManager.setSheetExpanded(true);
                            mHasAutoExpanded = true;
                            if (isWaitingCompletion) {
                                mStateTracker.clearWaitingState();
                                break;
                            }
                        }
                        setPeekViewContent(title, PeekViewUiState.WAITING);
                        break;
                    }
                default:
                    assert false : "Unhandled ActorTaskState " + taskState;
                    clearPeekViewContent();
                    mHasAutoExpanded = false;
                    break;
            }
        } else {
            setPeekViewContent(title, PeekViewUiState.DEFAULT);
            mHasAutoExpanded = false;
        }
    }

    private String resolvePeekTitle(boolean isAssociated) {
        if (isAssociated) {
            String activeTaskTitle = mStateTracker.getActiveTaskTitle();
            if (!TextUtils.isEmpty(activeTaskTitle)) {
                return activeTaskTitle;
            }
        }
        String conversationTitle = mStateTracker.getConversationTitle();
        if (!TextUtils.isEmpty(conversationTitle)) {
            return conversationTitle;
        }
        if (mStateTracker.hasGlicInstance()) {
            return ContextUtils.getApplicationContext().getString(R.string.peek_state_new_chat);
        }
        return "";
    }

    private void setPeekViewContent(String title, PeekViewUiState state) {
        setPeekViewContent(title, state, /* stepProgress= */ null);
    }

    private void setPeekViewContent(
            String title, PeekViewUiState state, @Nullable String stepProgress) {
        mPeekViewUiState = state;
        mMediator.setContent(title, state, stepProgress);
    }

    private void clearPeekViewContent() {
        mPeekViewUiState = PeekViewUiState.DEFAULT;
        mMediator.setContent("", PeekViewUiState.DEFAULT);
    }

    /** Called when the actor control button is clicked. */
    /* package */ void onActorControlClicked() {
        ActorTask activeTask = mStateTracker.getActiveTaskAssociatedWithCurrentConversation();
        // TODO(crbug.com/503370476): Use ActorUiStateManager to track when tasks are finished,
        // instead of checking activeTask.
        if (activeTask == null) {
            // When a task finishes, PeekView transitions to the "WAITING" state. It will remain in
            // this state until the user dismisses it, so it is possible for a user to press the
            // actor control button when there is no active task.
            if (PeekViewUiState.WAITING.equals(mPeekViewUiState)) {
                // In the WAITING state, the actor control button is the "View" button.
                int actuatedTabId = mStateTracker.getActuatedTabId();
                // Clear waiting state before switching tabs so synchronous tab-change callbacks
                // cannot reset mCompletedTaskId before acknowledgeCompletedTask() runs.
                mStateTracker.clearWaitingState();
                if (actuatedTabId != Tab.INVALID_TAB_ID) {
                    mTabSelectionDelegate.switchToTab(actuatedTabId);
                }
                mTabBottomSheetManager.setSheetExpanded(true);
            } else {
                Log.w(TAG, "onActorControlClicked: No active task and not in WAITING state.");
                clearPeekViewContent();
            }
            return;
        }

        @ActorTaskState int currentState = activeTask.getState();
        switch (currentState) {
            case ActorTaskState.ACTING:
            case ActorTaskState.REFLECTING:
                activeTask.pause();
                break;
            case ActorTaskState.PAUSED_BY_USER:
                activeTask.resume();
                break;
            case ActorTaskState.PAUSED_BY_ACTOR:
            case ActorTaskState.WAITING_ON_USER:
                mTabBottomSheetManager.setSheetExpanded(true);
                break;
            default:
                Log.w(
                        TAG,
                        "onActorControlClicked: Unhandled state %d for task %d",
                        currentState,
                        activeTask.getId());
                break;
        }
    }

    /** Called when the close button is clicked. */
    /* package */ void onCloseClicked() {
        assert mTabBottomSheetManager.isSheetInitialized();
        GlicMetrics.recordClosePeekView();
        mTabBottomSheetManager.tryToCloseBottomSheet(/* animate= */ true);
        if (PeekViewUiState.WAITING.equals(mPeekViewUiState)) {
            mStateTracker.clearWaitingState();
        }
    }

    /** Called when the peek view is clicked. */
    /* package */ void onPeekViewClicked() {
        if (PeekViewUiState.WAITING.equals(mPeekViewUiState)
                && mStateTracker.getActiveTaskAssociatedWithCurrentConversation() == null) {
            mStateTracker.clearWaitingState();
        }
        mTabBottomSheetManager.setSheetExpanded(true);
    }

    @Override
    public PropertyModel getModel() {
        return mModel;
    }

    @Override
    public void destroy() {
        mStateTracker.removeObserver(this);
    }

    /**
     * @return The {@link ActorControlMediator} for this component.
     */
    /* package */ ActorControlMediator getMediatorForTesting() {
        return mMediator;
    }

    /* package */ PeekViewUiState getPeekViewUiStateForTesting() {
        return mPeekViewUiState;
    }

    /* package */ void setPeekViewContentForTesting(String title, PeekViewUiState state) {
        setPeekViewContent(title, state);
    }
}
