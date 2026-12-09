// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic;

import android.content.Context;
import android.text.TextUtils;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.DeviceInfo;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetUtils;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** Enabling checks and parameters for Ask Gemini context menu entry points. */
@NullMarked
public final class GlicContextMenuUtils {

    /** Placement of the "Ask Gemini" item within the link context menu group. */
    @IntDef({
        LinkMenuPosition.DEFAULT,
        LinkMenuPosition.AFTER_COPY,
        LinkMenuPosition.BOTTOM,
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface LinkMenuPosition {
        int DEFAULT = 0;
        int AFTER_COPY = 1;
        int BOTTOM = 2;
    }

    private static final String PARAM_SHOW_ASK_GEMINI_ON_LINK = "show_on_link";
    private static final String PARAM_SHOW_ASK_GEMINI_ON_PAGE = "show_on_page";
    private static final String PARAM_SHOW_ASK_GEMINI_ON_IMAGE_MOBILE = "show_on_image_mobile";
    private static final String PARAM_SHOW_ASK_GEMINI_ON_SELECTION = "show_on_selection";
    private static final String PARAM_SHOW_GEMINI_ON_TAB_STRIP = "show_gemini_on_tab_strip";
    private static final String PARAM_ASK_GEMINI_LINK_MENU_POSITION = "link_menu_position";
    private static final String LINK_MENU_POSITION_AFTER_COPY = "after_copy";
    private static final String LINK_MENU_POSITION_BOTTOM = "bottom";

    @VisibleForTesting
    public static final String PARAM_ASK_GEMINI_SELECTION_MENU_POSITION = "selection_menu_position";

    @VisibleForTesting
    public static final String PARAM_ASK_GEMINI_SEND_SELECTED_TEXT = "send_selected_text";

    @VisibleForTesting
    public static final String PARAM_MAX_SELECTED_TEXT_LENGTH = "max_selected_text_length";

    @VisibleForTesting
    public static final int DEFAULT_MAX_SELECTED_TEXT_LENGTH = 1000;

    public static final String ASK_GEMINI_POSITION_SECONDARY = "secondary";

    public static final String ASK_GEMINI_POSITION_ASSIST = "assist";

    @VisibleForTesting
    public static final String PARAM_SUPPRESS_DUPLICATE_PROCESS_TEXT =
            "suppress_duplicate_process_text";

    @VisibleForTesting
    public static final String PARAM_SUPPRESSED_PROCESS_TEXT_ACTIVITY_PREFIXES =
            "suppressed_process_text_activity_prefixes";

    /**
     * Default value of {@link #PARAM_SUPPRESSED_PROCESS_TEXT_ACTIVITY_PREFIXES}. The param holds a
     * comma-separated list of activity name prefixes; this default is the single namespace prefix
     * (trailing dot included) covering the Google app activities that register an
     * ACTION_PROCESS_TEXT handler.
     */
    @VisibleForTesting
    public static final String DEFAULT_SUPPRESSED_PROCESS_TEXT_ACTIVITY_PREFIXES =
            "com.google.android.apps.search.assistant.surfaces.voice.robin.";

    private GlicContextMenuUtils() {}

    /** Returns true if the profile is eligible for any Glic context menu entry point. */
    @VisibleForTesting
    static boolean isGlicContextMenuEligible(@Nullable Profile profile) {
        if (profile == null || profile.isOffTheRecord() || DeviceInfo.isAutomotive()) {
            return false;
        }
        return GlicEnabling.isReadyForProfile(profile);
    }

    /**
     * Returns whether ClankGlicContextMenu is enabled and {@code paramName} is true. This activates
     * the Finch study, so check it after the entry point's other conditions.
     */
    private static boolean isEntryPointEnabled(String paramName, boolean defaultValue) {
        return ChromeFeatureList.isEnabled(ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU)
                && ChromeFeatureList.getFieldTrialParamByFeatureAsBoolean(
                        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU, paramName, defaultValue);
    }

    private static boolean isContainerAvailable(Context context) {
        return GlicUtils.isSidePanelFormFactor(context)
                || TabBottomSheetUtils.isTabBottomSheetEnabled();
    }

    /** Whether the "Ask Gemini" item should be shown for text selection. */
    public static boolean shouldShowAskGeminiForSelection(
            @Nullable Profile profile, Context context) {
        return isGlicContextMenuEligible(profile)
                && isContainerAvailable(context)
                && isEntryPointEnabled(PARAM_SHOW_ASK_GEMINI_ON_SELECTION, true);
    }

    /**
     * Whether the "Ask Gemini" item should be shown for a link context menu. Enabled on the side
     * panel form factor, and on mobile if the bottom sheet is enabled.
     */
    public static boolean shouldShowAskGeminiForLink(@Nullable Profile profile, Context context) {
        return isGlicContextMenuEligible(profile)
                && isContainerAvailable(context)
                && isEntryPointEnabled(PARAM_SHOW_ASK_GEMINI_ON_LINK, true);
    }

    /**
     * Whether the "Ask Gemini" item should be shown for an empty-space (page) context menu. This
     * entry point is only available on the side panel form factor.
     */
    public static boolean shouldShowAskGeminiForPage(@Nullable Profile profile, Context context) {
        return isGlicContextMenuEligible(profile)
                && GlicUtils.isSidePanelFormFactor(context)
                && isEntryPointEnabled(PARAM_SHOW_ASK_GEMINI_ON_PAGE, false);
    }

    /**
     * Whether the "Ask Gemini" item should be shown for an image context menu on mobile, where Glic
     * is presented in the bottom sheet. Requires image sharing to be enabled for the profile
     * (provider + feature flag), because the native share-image handler is only constructed when
     * supported.
     */
    public static boolean shouldShowAskGeminiForImage(@Nullable Profile profile) {
        return isGlicContextMenuEligible(profile)
                && TabBottomSheetUtils.isTabBottomSheetEnabled()
                && GlicEnabling.isShareImageEnabledForProfile(profile)
                && isEntryPointEnabled(PARAM_SHOW_ASK_GEMINI_ON_IMAGE_MOBILE, false);
    }

    /**
     * Returns whether the "Share tab with Gemini" item should be shown in the tab strip context
     * menu.
     */
    public static boolean shouldShowGeminiOnTabStrip(@Nullable Profile profile) {
        return isGlicContextMenuEligible(profile)
                && isEntryPointEnabled(PARAM_SHOW_GEMINI_ON_TAB_STRIP, true);
    }

    /** Returns the configured menu position for the "Ask Gemini" text selection item. */
    public static String getAskGeminiSelectionMenuPosition() {
        return ChromeFeatureList.getFieldTrialParamByFeature(
                ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
                PARAM_ASK_GEMINI_SELECTION_MENU_POSITION);
    }

    /**
     * Returns the configured placement of the "Ask Gemini" link menu item. Activates the Finch
     * study, so call only after {@link #shouldShowAskGeminiForLink} returns true.
     */
    public static @LinkMenuPosition int getAskGeminiLinkMenuPosition() {
        String position =
                ChromeFeatureList.getFieldTrialParamByFeature(
                        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
                        PARAM_ASK_GEMINI_LINK_MENU_POSITION);
        if (LINK_MENU_POSITION_AFTER_COPY.equals(position)) {
            return LinkMenuPosition.AFTER_COPY;
        }
        if (LINK_MENU_POSITION_BOTTOM.equals(position)) {
            return LinkMenuPosition.BOTTOM;
        }
        return LinkMenuPosition.DEFAULT;
    }

    /** Whether the selected text should be sent as a prompt when invoking Ask Gemini. */
    public static boolean shouldSendSelectedText() {
        return ChromeFeatureList.getFieldTrialParamByFeatureAsBoolean(
                ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
                PARAM_ASK_GEMINI_SEND_SELECTED_TEXT,
                true);
    }

    /**
     * Returns {@code text} as it should be sent in an Ask Gemini prompt, or an empty string if
     * nothing remains.
     */
    public static String sanitizeSelectedText(@Nullable String text) {
        int maxLength =
                ChromeFeatureList.getFieldTrialParamByFeatureAsInt(
                        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
                        PARAM_MAX_SELECTED_TEXT_LENGTH,
                        DEFAULT_MAX_SELECTED_TEXT_LENGTH);
        return SelectedTextSanitizer.sanitize(text, maxLength);
    }

    /** Whether duplicate ACTION_PROCESS_TEXT activities should be suppressed. */
    public static boolean shouldSuppressDuplicateProcessText() {
        return ChromeFeatureList.getFieldTrialParamByFeatureAsBoolean(
                ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
                PARAM_SUPPRESS_DUPLICATE_PROCESS_TEXT,
                true);
    }

    /**
     * Returns the activity name prefixes that should be suppressed in process text items. Each
     * prefix is trimmed so callers can match directly without extra whitespace trimming.
     */
    public static String[] getSuppressedProcessTextActivityPrefixes() {
        String prefixesParam =
                ChromeFeatureList.getFieldTrialParamByFeature(
                        ChromeFeatureList.CLANK_GLIC_CONTEXT_MENU,
                        PARAM_SUPPRESSED_PROCESS_TEXT_ACTIVITY_PREFIXES);
        if (TextUtils.isEmpty(prefixesParam)) {
            prefixesParam = DEFAULT_SUPPRESSED_PROCESS_TEXT_ACTIVITY_PREFIXES;
        }
        String[] split = prefixesParam.split(",");
        String[] trimmed = new String[split.length];
        for (int i = 0; i < split.length; i++) {
            trimmed[i] = split[i].trim();
        }
        return trimmed;
    }
}
