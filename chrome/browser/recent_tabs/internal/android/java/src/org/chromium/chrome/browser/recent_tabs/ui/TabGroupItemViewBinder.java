// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs.ui;

import static org.chromium.chrome.browser.recent_tabs.ui.TabGroupItemProperties.ALREADY_OPEN;
import static org.chromium.chrome.browser.recent_tabs.ui.TabGroupItemProperties.COLOR_ID;
import static org.chromium.chrome.browser.recent_tabs.ui.TabGroupItemProperties.IS_EXPANDED;
import static org.chromium.chrome.browser.recent_tabs.ui.TabGroupItemProperties.IS_SELECTED;
import static org.chromium.chrome.browser.recent_tabs.ui.TabGroupItemProperties.ON_EXPAND_CLICK_LISTENER;
import static org.chromium.chrome.browser.recent_tabs.ui.TabGroupItemProperties.ON_SELECT_CLICK_LISTENER;
import static org.chromium.chrome.browser.recent_tabs.ui.TabGroupItemProperties.TAB_COUNT;
import static org.chromium.chrome.browser.recent_tabs.ui.TabGroupItemProperties.TITLE;

import android.content.Context;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.CheckBox;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.ColorInt;
import androidx.core.view.AccessibilityDelegateCompat;
import androidx.core.view.ViewCompat;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.recent_tabs.R;
import org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils;
import org.chromium.components.tab_groups.TabGroupColorPickerUtils;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

/** A binder class for expandable tab group header items on the review tabs detail sheet. */
@NullMarked
public class TabGroupItemViewBinder {
    private static final AccessibilityDelegateCompat EXPAND_ACCESSIBILITY_DELEGATE =
            new AccessibilityDelegateCompat() {
                @Override
                public void onInitializeAccessibilityNodeInfo(
                        View host, AccessibilityNodeInfoCompat info) {
                    super.onInitializeAccessibilityNodeInfo(host, info);
                    boolean expanded =
                            Boolean.TRUE.equals(
                                    host.getTag(R.id.restore_tabs_tab_group_expand_icon));
                    info.setExpandedState(
                            expanded
                                    ? AccessibilityNodeInfoCompat.EXPANDED_STATE_FULL
                                    : AccessibilityNodeInfoCompat.EXPANDED_STATE_COLLAPSED);
                    info.addAction(
                            expanded
                                    ? AccessibilityActionCompat.ACTION_COLLAPSE
                                    : AccessibilityActionCompat.ACTION_EXPAND);
                }

                @Override
                public boolean performAccessibilityAction(
                        View host, int action, @Nullable Bundle args) {
                    if (action == AccessibilityActionCompat.ACTION_EXPAND.getId()
                            || action == AccessibilityActionCompat.ACTION_COLLAPSE.getId()) {
                        return host.performClick();
                    }
                    return super.performAccessibilityAction(host, action, args);
                }
            };

    static View create(ViewGroup parent) {
        View view =
                LayoutInflater.from(parent.getContext())
                        .inflate(
                                R.layout.restore_tabs_tab_group_item,
                                parent,
                                /* attachToRoot= */ false);
        ViewCompat.setAccessibilityDelegate(view, EXPAND_ACCESSIBILITY_DELEGATE);
        return view;
    }

    static void bind(PropertyModel model, View view, PropertyKey propertyKey) {
        if (propertyKey == ALREADY_OPEN) {
            boolean alreadyOpen = model.get(ALREADY_OPEN);
            CheckBox checkBox = view.findViewById(R.id.restore_tabs_tab_group_checkbox);
            TextView alreadyOpenLabel =
                    view.findViewById(R.id.restore_tabs_tab_group_already_open_label);
            checkBox.setVisibility(alreadyOpen ? View.GONE : View.VISIBLE);
            alreadyOpenLabel.setVisibility(alreadyOpen ? View.VISIBLE : View.GONE);
        } else if (propertyKey == COLOR_ID) {
            View colorIcon = view.findViewById(R.id.restore_tabs_tab_group_color_icon);
            @ColorInt
            int color =
                    TabGroupColorPickerUtils.getTabGroupColorPickerItemColor(
                            view.getContext(), model.get(COLOR_ID), /* isIncognito= */ false);
            GradientDrawable drawable = (GradientDrawable) colorIcon.getBackground().mutate();
            drawable.setColor(color);
        } else if (propertyKey == IS_EXPANDED) {
            boolean isExpanded = model.get(IS_EXPANDED);
            ImageView expandIcon = view.findViewById(R.id.restore_tabs_tab_group_expand_icon);
            expandIcon.setImageResource(
                    isExpanded
                            ? R.drawable.ic_expand_less_black_24dp
                            : R.drawable.ic_expand_more_black_24dp);
            view.setTag(R.id.restore_tabs_tab_group_expand_icon, isExpanded);
        } else if (propertyKey == IS_SELECTED) {
            CheckBox checkBox = view.findViewById(R.id.restore_tabs_tab_group_checkbox);
            checkBox.setChecked(model.get(IS_SELECTED));
        } else if (propertyKey == ON_EXPAND_CLICK_LISTENER) {
            view.setOnClickListener((v) -> model.get(ON_EXPAND_CLICK_LISTENER).onResult(model));
        } else if (propertyKey == ON_SELECT_CLICK_LISTENER) {
            CheckBox checkBox = view.findViewById(R.id.restore_tabs_tab_group_checkbox);
            checkBox.setOnClickListener(
                    (v) -> {
                        model.get(ON_SELECT_CLICK_LISTENER).onResult(model);
                        // Sync with model state afterward so a vetoed or deferred click does not
                        // leave the checkbox out of step with the model.
                        boolean isSelected = model.get(IS_SELECTED);
                        if (checkBox.isChecked() != isSelected) {
                            checkBox.setChecked(isSelected);
                        }
                    });
        } else if (propertyKey == TAB_COUNT || propertyKey == TITLE) {
            bindTitleAndSubtitle(model, view);
        }
    }

    private static void bindTitleAndSubtitle(PropertyModel model, View view) {
        Context context = view.getContext();
        String countText = TabGroupTitleUtils.getDefaultTitle(context, model.get(TAB_COUNT));
        String trimmedTitle = model.get(TITLE).trim();
        TextView titleView = view.findViewById(R.id.restore_tabs_tab_group_title);
        TextView subtitleView = view.findViewById(R.id.restore_tabs_tab_group_subtitle);
        String displayTitle;
        if (trimmedTitle.isEmpty()) {
            titleView.setText(countText);
            subtitleView.setText("");
            subtitleView.setVisibility(View.GONE);
            displayTitle = countText;
        } else {
            titleView.setText(trimmedTitle);
            subtitleView.setText(countText);
            subtitleView.setVisibility(View.VISIBLE);
            displayTitle = trimmedTitle;
        }
        CheckBox checkBox = view.findViewById(R.id.restore_tabs_tab_group_checkbox);
        checkBox.setContentDescription(
                context.getString(
                        R.string.restore_tabs_tab_group_select_checkbox_description, displayTitle));
    }
}
