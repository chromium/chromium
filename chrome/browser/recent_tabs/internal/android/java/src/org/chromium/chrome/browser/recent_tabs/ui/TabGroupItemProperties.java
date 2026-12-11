// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs.ui;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModel.ReadableBooleanPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.ReadableIntDefPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.ReadableIntPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.ReadableObjectPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableBooleanPropertyKey;

/** Model for an expandable tab group header entry in the review tabs detail screen sheet. */
@NullMarked
public class TabGroupItemProperties {
    /** Whether this tab group is already open on the current device. */
    public static final ReadableBooleanPropertyKey ALREADY_OPEN = new ReadableBooleanPropertyKey();

    /** The {@link TabGroupColorId} color for the group swatch icon. */
    public static final ReadableIntDefPropertyKey<TabGroupColorId> COLOR_ID =
            new ReadableIntDefPropertyKey<>(TabGroupColorId.GREY);

    /** Whether the group's child tab preview rows are currently expanded. */
    public static final WritableBooleanPropertyKey IS_EXPANDED = new WritableBooleanPropertyKey();

    /** Whether this tab group is currently selected for restoration. */
    public static final WritableBooleanPropertyKey IS_SELECTED = new WritableBooleanPropertyKey();

    /** Callback run when the user taps the group row to expand or collapse its tabs. */
    public static final ReadableObjectPropertyKey<Callback<PropertyModel>>
            ON_EXPAND_CLICK_LISTENER = new ReadableObjectPropertyKey<>();

    /** Callback run when the user taps the checkbox to toggle whole-group selection. */
    public static final ReadableObjectPropertyKey<Callback<PropertyModel>>
            ON_SELECT_CLICK_LISTENER = new ReadableObjectPropertyKey<>();

    /** The number of foreign tabs matched to this group. */
    public static final ReadableIntPropertyKey TAB_COUNT = new ReadableIntPropertyKey();

    /** The synced title of the tab group, or empty when untitled. */
    public static final ReadableObjectPropertyKey<String> TITLE = new ReadableObjectPropertyKey<>();

    /** All keys for a tab group header entry. */
    public static final PropertyKey[] ALL_KEYS = {
        ALREADY_OPEN,
        COLOR_ID,
        IS_EXPANDED,
        IS_SELECTED,
        ON_EXPAND_CLICK_LISTENER,
        ON_SELECT_CLICK_LISTENER,
        TAB_COUNT,
        TITLE
    };

    /**
     * Creates a collapsed {@link PropertyModel} for a tab group header entry.
     *
     * @param title Synced title of the group, or null/empty when untitled.
     * @param colorId Color ID of the tab group.
     * @param tabCount Number of tabs in the group.
     * @param alreadyOpen Whether the group is already open on this device.
     * @param isSelected Whether the group is selected for restore.
     * @param onExpandClickListener Callback run when the group row is clicked to expand/collapse.
     * @param onSelectClickListener Callback run when the selection checkbox is clicked.
     */
    public static PropertyModel create(
            @Nullable String title,
            @TabGroupColorId int colorId,
            int tabCount,
            boolean alreadyOpen,
            boolean isSelected,
            Callback<PropertyModel> onExpandClickListener,
            Callback<PropertyModel> onSelectClickListener) {
        return new PropertyModel.Builder(ALL_KEYS)
                .with(ALREADY_OPEN, alreadyOpen)
                .with(COLOR_ID, colorId)
                .with(IS_EXPANDED, false)
                .with(IS_SELECTED, isSelected)
                .with(ON_EXPAND_CLICK_LISTENER, onExpandClickListener)
                .with(ON_SELECT_CLICK_LISTENER, onSelectClickListener)
                .with(TAB_COUNT, tabCount)
                .with(TITLE, title == null ? "" : title)
                .build();
    }
}
