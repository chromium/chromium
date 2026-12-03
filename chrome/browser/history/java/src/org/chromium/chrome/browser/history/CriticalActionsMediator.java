// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import android.content.Context;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.history.CriticalActionsProperties.Expansion;
import org.chromium.chrome.browser.history.CriticalActionsProperties.ItemType;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.List;

/** Mediator driving the critical actions state, chevron, and action list for a history row. */
@NullMarked
class CriticalActionsMediator {
    private final Context mContext;
    private final PropertyModel mModel;
    private final ModelList mModelList;
    private final Runnable mToggleExpandedHandler = this::toggleExpanded;

    private boolean mHasCriticalActions;
    private boolean mExpanded;
    private boolean mSelectionActive;
    private @Nullable Callback<Boolean> mOnExpansionChanged;
    private List<CriticalActionItem> mActions = List.of();

    CriticalActionsMediator(Context context, PropertyModel model, ModelList modelList) {
        mContext = context;
        mModel = model;
        mModelList = modelList;
    }

    /** Returns whether critical actions should be shown for the given actions. */
    static boolean shouldShowCriticalActions(List<CriticalActionItem> actions) {
        return !actions.isEmpty() && ChromeFeatureList.sCriticalActionHistory.isEnabled();
    }

    /** Shows the critical actions of the history item now displayed in the row. */
    void attachToHistoryItem(
            List<CriticalActionItem> actions,
            boolean expanded,
            boolean selectionActive,
            @Nullable Callback<Boolean> onExpansionChanged) {
        boolean show = shouldShowCriticalActions(actions);
        mHasCriticalActions = show;
        mExpanded = show && expanded;
        mSelectionActive = selectionActive;
        mOnExpansionChanged = show ? onExpansionChanged : null;
        mActions = show ? actions : List.of();

        mModelList.clear();
        if (show) {
            for (CriticalActionItem action : actions) {
                PropertyModel itemModel =
                        new PropertyModel.Builder(CriticalActionsProperties.ACTION_ITEM_KEYS)
                                .with(CriticalActionsProperties.LABEL, action.label)
                                .with(
                                        CriticalActionsProperties.CLICK_HANDLER,
                                        getClickHandler(action))
                                .with(CriticalActionsProperties.CLICK_LABEL, getClickLabel(action))
                                .build();
                mModelList.add(new ListItem(ItemType.ACTION, itemModel));
            }
        }

        int count = actions.size();
        mModel.set(
                CriticalActionsProperties.EXPAND_ICON_CONTENT_DESCRIPTION,
                show
                        ? mContext.getResources()
                                .getQuantityString(
                                        R.plurals.history_critical_actions_summary, count, count)
                        : null);
        // Tapping the row always opens the page. Only the chevron toggles the panel.
        mModel.set(
                CriticalActionsProperties.EXPAND_ICON_CLICK_HANDLER,
                show ? mToggleExpandedHandler : null);
        // Attaching the row to an item, e.g. when it's recycled, shows its state right away.
        updateExpansion(/* animate= */ false);
        updateExpandIconVisibility();
        updateClickAccessibilityLabel();
    }

    void setSelectionActive(boolean selectionActive) {
        if (mSelectionActive == selectionActive) return;
        mSelectionActive = selectionActive;
        if (!mHasCriticalActions) return;
        updateExpandIconVisibility();
        updateClickAccessibilityLabel();
        updateClickHandlers();
    }

    /**
     * Stops the chevron from toggling the critical actions and removes the action rows, e.g. when
     * they're no longer used.
     */
    void destroy() {
        mOnExpansionChanged = null;
        mModel.set(CriticalActionsProperties.EXPAND_ICON_CLICK_HANDLER, null);
        mModel.set(CriticalActionsProperties.EXPAND_ICON_CLICK_ACCESSIBILITY_LABEL, null);
        // Release the rows' click handlers, which reference the history UI's activity.
        mActions = List.of();
        mModelList.clear();
    }

    private void toggleExpanded() {
        // Only installed as the chevron's click handler for items with critical actions.
        assert mHasCriticalActions;
        mExpanded = !mExpanded;
        if (mOnExpansionChanged != null) {
            mOnExpansionChanged.onResult(mExpanded);
        }
        updateExpansion(/* animate= */ true);
        updateClickAccessibilityLabel();
    }

    /** Expands or collapses the panel, optionally with an animation. */
    private void updateExpansion(boolean animate) {
        mModel.set(CriticalActionsProperties.EXPANSION, Expansion.of(mExpanded, animate));
    }

    /** Updates the chevron's visibility. It's hidden in selection mode, where taps select rows. */
    private void updateExpandIconVisibility() {
        mModel.set(CriticalActionsProperties.EXPAND_ICON_VISIBLE, isExpandIconVisible());
    }

    /** Updates the chevron's "Expand section" or "Collapse section" accessibility click label. */
    private void updateClickAccessibilityLabel() {
        mModel.set(
                CriticalActionsProperties.EXPAND_ICON_CLICK_ACCESSIBILITY_LABEL,
                isExpandIconVisible()
                        ? mContext.getString(
                                mExpanded
                                        ? R.string.accessibility_collapse_section
                                        : R.string.accessibility_expand_section)
                        : null);
    }

    /** Updates the action rows' click handlers, e.g. when selection mode starts or ends. */
    private void updateClickHandlers() {
        for (int i = 0; i < mModelList.size(); i++) {
            CriticalActionItem action = mActions.get(i);
            PropertyModel itemModel = mModelList.get(i).model;
            itemModel.set(CriticalActionsProperties.CLICK_HANDLER, getClickHandler(action));
            itemModel.set(CriticalActionsProperties.CLICK_LABEL, getClickLabel(action));
        }
    }

    /** Returns the action row's click handler. Taps on rows do nothing in selection mode. */
    private @Nullable Runnable getClickHandler(CriticalActionItem action) {
        return mSelectionActive ? null : action.onClick;
    }

    private @Nullable String getClickLabel(CriticalActionItem action) {
        return getClickHandler(action) != null ? action.tooltip : null;
    }

    private boolean isExpandIconVisible() {
        return mHasCriticalActions && !mSelectionActive;
    }
}
