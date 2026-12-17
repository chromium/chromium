// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import android.content.Context;
import android.graphics.drawable.Drawable;

import androidx.appcompat.content.res.AppCompatResources;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelActionListener;
import org.chromium.chrome.browser.tabmodel.TabModelActionListener.DialogType;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.chrome.browser.tasks.tab_management.TabUiMetricsHelper.TabListEditorActionMetricGroups;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.util.motion.MotionEventInfo;
import org.chromium.components.browser_ui.widget.ActionConfirmationResult;

import java.util.List;

/** Ungroup action for the {@link TabListEditorMenu}. */
@NullMarked
public class TabListEditorUngroupAction extends TabListEditorAction {
    private static final TabModelActionListener sActionListener =
            new TabModelActionListener() {
                @Override
                public void onConfirmationDialogResult(
                        @DialogType int dialogType, @ActionConfirmationResult int result) {
                    if (dialogType == DialogType.COLLABORATION
                            || result != ActionConfirmationResult.CONFIRMATION_NEGATIVE) {
                        TabUiMetricsHelper.recordSelectionEditorActionMetrics(
                                TabListEditorActionMetricGroups.UNGROUP);
                    }
                }
            };

    /**
     * Create an action for ungrouping tabs.
     *
     * @param context for loading resources.
     * @param showMode whether to show an action view.
     * @param buttonType the type of the action view.
     * @param iconPosition the position of the icon in the action view.
     */
    public static TabListEditorAction createAction(
            Context context,
            @ShowMode int showMode,
            @ButtonType int buttonType,
            @IconPosition int iconPosition) {
        Drawable drawable = AppCompatResources.getDrawable(context, R.drawable.ic_widgets);
        return new TabListEditorUngroupAction(showMode, buttonType, iconPosition, drawable);
    }

    private TabListEditorUngroupAction(
            @ShowMode int showMode,
            @ButtonType int buttonType,
            @IconPosition int iconPosition,
            Drawable drawable) {
        super(
                R.id.tab_list_editor_ungroup_menu_item,
                showMode,
                buttonType,
                iconPosition,
                R.plurals.tab_selection_editor_ungroup_tabs,
                R.plurals.accessibility_tab_selection_editor_ungroup_tabs,
                drawable);
    }

    @Override
    public void onSelectionStateChange(List<TabListEditorItemSelectionId> itemIds) {
        setEnabledAndItemCount(!itemIds.isEmpty(), itemIds.size());
    }

    @Override
    public boolean performAction(
            List<Tab> tabsToUngroup,
            List<String> tabGroupSyncIds,
            @Nullable MotionEventInfo triggeringMotion) {
        assert getLayoutType() != TabListLayoutType.GROUPED
                : "Ungrouping is only supported when child tabs are displayed.";

        if (tabsToUngroup == null || tabsToUngroup.isEmpty()) return false;

        TabModel tabModel = getTabModel();
        tabModel.getTabUngrouper()
                .ungroupTabs(
                        tabsToUngroup,
                        /* trailing= */ true,
                        /* allowDialog= */ true,
                        sActionListener);

        return true;
    }

    @Override
    public boolean shouldHideEditorAfterAction() {
        return true;
    }
}
