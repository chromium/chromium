// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.util;

import android.content.Context;
import android.content.Intent;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.List;

/** Utility class for interacting with the Chrome Item Picker. */
@NullMarked
public final class ChromeItemPickerUtils {
    public static final String ACTIVITY_CLASS_NAME =
            "org.chromium.chrome.browser.chrome_item_picker.ChromeItemPickerActivity";

    /** Private constructor to prevent instantiation. */
    private ChromeItemPickerUtils() {}

    /**
     * Creates an Intent to launch the Chrome Item Picker.
     *
     * @param context The context used to create the Intent and set the class name.
     * @return An intent to launch the Chrome Item Picker or null if it cannot be found.
     */
    public static @Nullable Intent createChromeItemPickerIntent(Context context) {
        try {
            return new Intent(context, Class.forName(ACTIVITY_CLASS_NAME));
        } catch (ClassNotFoundException e) {
            return null;
        }
    }

    /**
     * Creates an Intent to launch the Chrome Item Picker with preselected tab IDs.
     *
     * @param context The context used to start the intent.
     * @param preselectedTabIds The list of tab IDs that should be preselected on startup.
     * @return An intent to launch the Chrome Item Picker or null if it cannot be found.
     */
    public static @Nullable Intent createChromeItemPickerIntent(
            Context context, @Nullable List<Integer> preselectedTabIds) {
        return createChromeItemPickerIntent(
                context,
                preselectedTabIds,
                /* includePdfTabs= */ false,
                /* includeNtpTabs= */ false);
    }

    /**
     * Creates an Intent to launch the Chrome Item Picker with preselected tab IDs.
     *
     * @param context The context used to start the intent.
     * @param preselectedTabIds The list of tab IDs that should be preselected on startup.
     * @param includePdfTabs Whether tabs displaying a native PDF page should be selectable.
     * @param includeNtpTabs Whether New Tab Pages should be selectable.
     * @return An intent to launch the Chrome Item Picker or null if it cannot be found.
     */
    public static @Nullable Intent createChromeItemPickerIntent(
            Context context,
            @Nullable List<Integer> preselectedTabIds,
            boolean includePdfTabs,
            boolean includeNtpTabs) {
        Intent intent = createChromeItemPickerIntent(context);
        if (intent == null) return null;
        if (includePdfTabs) {
            intent.putExtra(ChromeItemPickerExtras.EXTRA_INCLUDE_PDF_TABS, true);
        }
        if (includeNtpTabs) {
            intent.putExtra(ChromeItemPickerExtras.EXTRA_INCLUDE_NTP_TABS, true);
        }
        if (preselectedTabIds != null && !preselectedTabIds.isEmpty()) {
            intent.putIntegerArrayListExtra(
                    ChromeItemPickerExtras.EXTRA_PRESELECTED_TAB_IDS,
                    new ArrayList<>(preselectedTabIds));
        }
        return intent;
    }

    /**
     * Extracts the list of selected tab IDs from the result Intent returned by the item picker.
     *
     * @param resultIntent The result Intent returned by the picker activity.
     * @return A list of selected tab IDs, or null if missing.
     */
    public static @Nullable List<Integer> getSelectedTabIdsFromIntent(
            @Nullable Intent resultIntent) {
        if (resultIntent == null) return null;
        return resultIntent.getIntegerArrayListExtra(
                ChromeItemPickerExtras.EXTRA_ATTACHMENT_TAB_IDS);
    }
}
