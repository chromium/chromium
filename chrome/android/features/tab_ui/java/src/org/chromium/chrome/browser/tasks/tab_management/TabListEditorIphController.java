// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import android.content.res.Resources;
import android.graphics.Rect;
import android.view.View;

import androidx.annotation.Px;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.user_education.IphCommand;
import org.chromium.chrome.browser.user_education.IphCommandBuilder;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.ui.widget.AnchoredPopupWindow;

/**
 * Controller to manage when an In-Product Help (IPH) callout bubble for selecting tabs in the
 * {@link TabListEditorCoordinator} is shown.
 */
@NullMarked
class TabListEditorIphController {
    static final String RESOLVED_ANCHOR_VIEW_HISTOGRAM =
            "Android.TabListEditorIphController.ResolvedAnchorView";
    static final String SELECT_TABS_IPH_CONVERTED_HISTOGRAM =
            "Android.TabListEditorIphController.SelectTabsIph.Converted";

    private final UserEducationHelper mUserEducationHelper;
    private final TabListEditorLayout mLayout;
    private boolean mWasIphShown;
    private boolean mConverted;

    /**
     * @param userEducationHelper The {@link UserEducationHelper} to show user education events.
     * @param layout The {@link TabListEditorLayout} hosting the tab views.
     */
    TabListEditorIphController(
            UserEducationHelper userEducationHelper, TabListEditorLayout layout) {
        mUserEducationHelper = userEducationHelper;
        mLayout = layout;
    }

    /** Requests showing the select-tabs IPH on the first visible tab after layout. */
    void maybeShowSelectTabsIph() {
        mLayout.runOnFirstTabViewAvailable(this::maybeShowIph);
    }

    private void maybeShowIph(@Nullable View tabView) {
        View thumbnailView = tabView != null ? tabView.findViewById(R.id.tab_thumbnail) : null;
        if (thumbnailView == null || !thumbnailView.isShown()) {
            RecordHistogram.recordBooleanHistogram(RESOLVED_ANCHOR_VIEW_HISTOGRAM, false);
            return;
        }
        RecordHistogram.recordBooleanHistogram(RESOLVED_ANCHOR_VIEW_HISTOGRAM, true);

        Resources resources = thumbnailView.getResources();
        @Px
        int horizontalInset =
                resources.getDimensionPixelSize(
                        R.dimen.tab_picker_select_tabs_iph_horizontal_inset);
        IphCommand command =
                new IphCommandBuilder(
                                resources,
                                FeatureConstants.TAB_PICKER_SELECT_TABS_FEATURE,
                                /* stringId= */ R.string.tabpicker_select_tabs_iph,
                                /* accessibilityStringId= */ R.string.tabpicker_select_tabs_iph)
                        .setAnchorView(thumbnailView)
                        .setInsetRect(
                                new Rect(
                                        /* left= */ horizontalInset,
                                        /* top= */ 0,
                                        /* right= */ horizontalInset,
                                        /* bottom= */ thumbnailView.getHeight() / 2))
                        .setPreferredVerticalOrientation(
                                AnchoredPopupWindow.VerticalOrientation.BELOW)
                        .setPreferredHorizontalOrientation(
                                AnchoredPopupWindow.HorizontalOrientation.LAYOUT_DIRECTION)
                        .setHorizontalOverlapAnchor(true)
                        .setOnShowCallback(() -> mWasIphShown = true)
                        .build();

        mUserEducationHelper.requestShowIph(command);
    }

    /** Marks that the user submitted a selection with at least one newly added tab. */
    void notifyNewTabsSelected() {
        mConverted = true;
    }

    /**
     * Dismisses the IPH bubble if currently showing and records conversion if the IPH was shown.
     */
    void notifyTabListEditorHidden() {
        dismissAndRecordConversion();
    }

    /** Dismisses the IPH bubble and flushes any pending conversion metric. */
    void destroy() {
        dismissAndRecordConversion();
    }

    private void dismissAndRecordConversion() {
        if (mWasIphShown) {
            RecordHistogram.recordBooleanHistogram(SELECT_TABS_IPH_CONVERTED_HISTOGRAM, mConverted);
            mWasIphShown = false;
        }
        mConverted = false;
        mUserEducationHelper.dismissTextBubble();
    }
}
