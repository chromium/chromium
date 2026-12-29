// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.vertical_tabs;

import android.content.Context;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.util.TypedValue;

import androidx.annotation.CheckResult;
import androidx.annotation.IntDef;
import androidx.annotation.StringRes;

import org.chromium.base.DeviceInfo;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.shared_preferences.SharedPreferenceObserver;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.preferences.ProfilePreferenceKeys;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator;
import org.chromium.components.browser_ui.styles.NewLabelUtils;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.DeviceInput;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;

/** Helper utilities for Vertical Tabs eligibility and preferences. */
@NullMarked
public class VerticalTabUtils {
    private static @Nullable Boolean sIsVerticalTabsEligibleForTesting;
    private static boolean sIsTabLayoutSwitchingInProgress;

    /** The width of the vertical tabs SideUiContainer in dp. */
    public static final int SIDE_UI_CONTAINER_WIDTH_DP = 240;

    /** The width of the collapsed vertical tabs SideUiContainer in dp. */
    public static final int SIDE_UI_CONTAINER_COLLAPSED_WIDTH_DP = 76;

    /**
     * Minimum width in dp required for the expanded vertical tabs rail before snapping to collapsed
     * state.
     */
    public static final int MIN_EXPANDED_WIDTH_DP = 92;

    /** Maximum width in dp that the expanded vertical tabs rail can be manually resized to. */
    public static final int MAX_EXPANDED_WIDTH_DP = 500;

    /** The ratio of window width that the vertical tabs rail can consume when expanded. */
    public static final float EXPANDED_WINDOW_WIDTH_RATIO = 0.33f;

    /**
     * The smallest tab count recorded in the overflow bucket of the
     * Android.VerticalTabs.TabCountOnToggle.{Enable,Disable} histograms. Matches the tab switcher
     * button, which stops displaying an exact count above 99 tabs.
     */
    private static final int MAX_TAB_COUNT_ON_TOGGLE_HISTOGRAM = 100;

    /**
     * The smallest tab group count recorded in the overflow bucket of the
     * Android.VerticalTabs.TabGroupCountOnToggle.{Enable,Disable} histograms.
     */
    private static final int MAX_TAB_GROUP_COUNT_ON_TOGGLE_HISTOGRAM = 50;

    @IntDef({
        LayoutSwitchEntryPoint.APP_MENU,
        LayoutSwitchEntryPoint.TAB_CONTEXT_MENU,
        LayoutSwitchEntryPoint.TAB_STRIP_CONTEXT_MENU,
        LayoutSwitchEntryPoint.SETTINGS
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface LayoutSwitchEntryPoint {
        int APP_MENU = 0;
        int TAB_CONTEXT_MENU = 1;
        int TAB_STRIP_CONTEXT_MENU = 2;
        int SETTINGS = 3;
        int COUNT = 4;
    }

    // LINT.IfChange(AndroidVerticalTabsLayoutToggleSourceAndDirection)
    @IntDef({
        LayoutToggleSourceAndDirection.ENABLE_APP_MENU,
        LayoutToggleSourceAndDirection.ENABLE_TAB_CONTEXT_MENU,
        LayoutToggleSourceAndDirection.ENABLE_TAB_STRIP_CONTEXT_MENU,
        LayoutToggleSourceAndDirection.DISABLE_APP_MENU,
        LayoutToggleSourceAndDirection.DISABLE_TAB_CONTEXT_MENU,
        LayoutToggleSourceAndDirection.DISABLE_TAB_STRIP_CONTEXT_MENU,
        LayoutToggleSourceAndDirection.ENABLE_SETTINGS,
        LayoutToggleSourceAndDirection.DISABLE_SETTINGS,
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface LayoutToggleSourceAndDirection {
        int ENABLE_APP_MENU = 0;
        int ENABLE_TAB_CONTEXT_MENU = 1;
        int ENABLE_TAB_STRIP_CONTEXT_MENU = 2;
        int DISABLE_APP_MENU = 3;
        int DISABLE_TAB_CONTEXT_MENU = 4;
        int DISABLE_TAB_STRIP_CONTEXT_MENU = 5;
        int ENABLE_SETTINGS = 6;
        int DISABLE_SETTINGS = 7;
        int COUNT = 8;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:AndroidVerticalTabsLayoutToggleSourceAndDirection)

    /**
     * Entry points from which the user can turn expand-on-hover on or off. Recorded in the
     * Android.VerticalTabs.ExpandOnHoverToggle.{Enable,Disable} histograms.
     */
    // LINT.IfChange(AndroidVerticalTabsExpandOnHoverToggleEntryPoint)
    @IntDef({
        ExpandOnHoverToggleEntryPoint.SETTINGS,
        ExpandOnHoverToggleEntryPoint.TAB_STRIP_CONTEXT_MENU,
        ExpandOnHoverToggleEntryPoint.COLLAPSE_BUTTON_CONTEXT_MENU
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface ExpandOnHoverToggleEntryPoint {
        int SETTINGS = 0;
        int TAB_STRIP_CONTEXT_MENU = 1;
        int COLLAPSE_BUTTON_CONTEXT_MENU = 2;
        int COUNT = 3;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:AndroidVerticalTabsExpandOnHoverToggleEntryPoint)

    // LINT.IfChange(AndroidVerticalTabsWindowWidthBoundary)
    @IntDef({
        WindowWidthBoundary.NOT_SHOWABLE,
        WindowWidthBoundary.FORCED_COLLAPSED,
        WindowWidthBoundary.DYNAMIC_EXPANDABLE,
        WindowWidthBoundary.FULLY_EXPANDABLE
    })
    @Retention(RetentionPolicy.SOURCE)
    @Target(ElementType.TYPE_USE)
    public @interface WindowWidthBoundary {
        /** The vertical tab rail cannot fit and must not be shown. */
        int NOT_SHOWABLE = 0;

        /**
         * The vertical tab rail fits collapsed, but is forced collapsed because the window is too
         * narrow to expand.
         */
        int FORCED_COLLAPSED = 1;

        /**
         * The vertical tab rail can expand with a dynamic auto-resize width strictly less than
         * {@link #SIDE_UI_CONTAINER_WIDTH_DP}.
         */
        int DYNAMIC_EXPANDABLE = 2;

        /**
         * The vertical tab rail can expand to its full fixed width {@link
         * #SIDE_UI_CONTAINER_WIDTH_DP}.
         */
        int FULLY_EXPANDABLE = 3;

        /** Total number of window width boundary categories for histograms. */
        int COUNT = 4;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:AndroidVerticalTabsWindowWidthBoundary)

    /** Feature parameter name for enabling Vertical Tabs by default. */
    public static final String ENABLE_BY_DEFAULT_PARAM = "enable_by_default";

    /**
     * Returns whether Vertical Tabs should be enabled by default for eligible users who have not
     * explicitly set their preference.
     */
    public static boolean isVerticalTabsEnabledByDefault() {
        return ChromeFeatures.AndroidVerticalTabsEnableByDefault.getValue();
    }

    /**
     * Returns whether the current device is a tablet (excluding desktop form factor) for sizing
     * calculations.
     */
    public static boolean isTablet(Context context) {
        assert context != null;
        return DeviceFormFactor.isNonMultiDisplayContextOnTablet(context)
                && !DeviceInfo.isDesktop();
    }

    /**
     * Returns whether the current device is eligible for Vertical Tabs. Vertical Tabs require the
     * AndroidVerticalTabs feature flag to be enabled and the device to be a tablet form factor.
     */
    public static boolean isVerticalTabsEligible(@Nullable Context context) {
        if (sIsVerticalTabsEligibleForTesting != null) {
            return sIsVerticalTabsEligibleForTesting;
        }
        return context != null
                && ChromeFeatures.AndroidVerticalTabs.isEnabled()
                && DeviceFormFactor.isNonMultiDisplayContextOnTablet(context);
    }

    /**
     * Returns whether Vertical Tabs are enabled.
     *
     * <p>VT is enabled if the device is eligible, and either: 1. The user has explicitly enabled it
     * (preference is true). 2. The user has not set a preference, and VT is enabled by default via
     * the "enable_by_default" feature parameter.
     */
    public static boolean isVerticalTabsEnabled(@Nullable Context context) {
        if (!isVerticalTabsEligible(context)) {
            return false;
        }
        boolean defaultValue = isVerticalTabsEnabledByDefault();
        return getVerticalTabsEnabledPrefs(context)
                .readBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, defaultValue);
    }

    /**
     * Sets whether Vertical Tabs are enabled in shared preferences for {@code profile}.
     *
     * @param profile The {@link Profile} whose preference to update.
     * @param enabled Whether Vertical Tabs should be enabled.
     */
    public static void setVerticalTabsEnabled(Profile profile, boolean enabled) {
        getVerticalTabsEnabledPrefs(profile)
                .writeBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, enabled);
    }

    /**
     * Sets whether Vertical Tabs are enabled in shared preferences for the profile owning {@code
     * context}. Prefer {@link #setVerticalTabsEnabled(Profile, boolean)} when a {@link Profile} is
     * available.
     *
     * @param context An Activity {@link Context} implementing {@link ProfileTokenProvider}.
     * @param enabled Whether Vertical Tabs should be enabled.
     */
    public static void setVerticalTabsEnabled(Context context, boolean enabled) {
        getVerticalTabsEnabledPrefs(context)
                .writeBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, enabled);
    }

    /**
     * Starts notifying {@code onChanged} when the user preference for Vertical Tabs changes for
     * {@code profile}. The caller must keep a reference to the returned observer and destroy it to
     * stop observing.
     *
     * @param profile The {@link Profile} whose preference to observe.
     * @param onChanged Called on the UI thread when the preference changes.
     */
    @CheckResult
    public static SharedPreferenceObserver observeVerticalTabsEnabled(
            Profile profile, Runnable onChanged) {
        return getVerticalTabsEnabledPrefs(profile)
                .observe(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, onChanged);
    }

    /**
     * Starts notifying {@code onChanged} when the user preference for Vertical Tabs changes for the
     * profile owning {@code context}. Prefer {@link #observeVerticalTabsEnabled(Profile, Runnable)}
     * when a {@link Profile} is available.
     *
     * @param context An Activity {@link Context} implementing {@link ProfileTokenProvider}.
     * @param onChanged Called on the UI thread when the preference changes.
     */
    @CheckResult
    public static SharedPreferenceObserver observeVerticalTabsEnabled(
            Context context, Runnable onChanged) {
        return getVerticalTabsEnabledPrefs(context)
                .observe(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, onChanged);
    }

    private static SharedPreferencesManager getVerticalTabsEnabledPrefs(Profile profile) {
        return ProfileSharedPreferences.get(profile.getOriginalProfile());
    }

    private static SharedPreferencesManager getVerticalTabsEnabledPrefs(@Nullable Context context) {
        return ProfileSharedPreferences.getForProfileToken(
                context != null
                        ? ProfileTokenProvider.fromContextOrDefault(context)
                        : ProfileTokenProvider.DEFAULT_PROFILE_TOKEN);
    }

    /**
     * Returns whether the vertical tabs rail is collapsed as stored in profile preferences.
     *
     * @param profile The profile whose setting to read. Off-the-record profiles use the setting of
     *     their original profile.
     */
    public static boolean isRailCollapsed(Profile profile) {
        return UserPrefs.get(profile.getOriginalProfile())
                .getBoolean(Pref.VERTICAL_TABS_COLLAPSED_STATE);
    }

    /**
     * Sets whether the vertical tabs rail is collapsed in profile preferences.
     *
     * @param profile The profile whose setting to change. Off-the-record profiles change the
     *     setting of their original profile.
     * @param collapsed Whether the rail is collapsed.
     */
    public static void setRailCollapsed(Profile profile, boolean collapsed) {
        UserPrefs.get(profile.getOriginalProfile())
                .setBoolean(Pref.VERTICAL_TABS_COLLAPSED_STATE, collapsed);
    }

    /**
     * Returns whether the vertical tabs rail can be manually resized by dragging its inner edge.
     */
    public static boolean isManualResizeEnabled() {
        return ChromeFeatureList.getFieldTrialParamByFeatureAsBoolean(
                ChromeFeatureList.ANDROID_VERTICAL_TABS, "manual_resize", /* defaultValue= */ true);
    }

    /**
     * Returns the expanded vertical tabs rail width in dp that the user last chose by dragging the
     * rail's resize handle, or {@code 0} if the user has never resized the rail.
     *
     * @param profile The profile whose setting to read. Off-the-record profiles use the setting of
     *     their original profile.
     */
    public static int getUserResizedWidthDp(Profile profile) {
        return UserPrefs.get(profile.getOriginalProfile())
                .getInteger(Pref.VERTICAL_TABS_UNCOLLAPSED_WIDTH);
    }

    /**
     * Stores the expanded vertical tabs rail width in dp that the user chose by dragging the rail's
     * resize handle.
     *
     * <p>The width is stored as-is. Callers are responsible for clamping it to the rail's bounds
     * and to the width actually available when applying it.
     *
     * @param profile The profile whose setting to change. Off-the-record profiles change the
     *     setting of their original profile.
     * @param widthDp The user-chosen width in dp. A non-positive value clears the preference, so
     *     the rail width is determined automatically from the window size again.
     */
    public static void setUserResizedWidthDp(Profile profile, int widthDp) {
        PrefService prefs = UserPrefs.get(profile.getOriginalProfile());
        if (widthDp <= 0) {
            prefs.clearPref(Pref.VERTICAL_TABS_UNCOLLAPSED_WIDTH);
            return;
        }
        prefs.setInteger(Pref.VERTICAL_TABS_UNCOLLAPSED_WIDTH, widthDp);
    }

    /**
     * Records the layout switch entry point, direction, and window width boundary when toggling
     * Vertical Tabs.
     *
     * @param context The Context used to retrieve the screen width in dp.
     * @param entryPoint The entry point from which the layout toggle was triggered.
     * @param isEnabling Whether the user is enabling Vertical Tabs (true) or horizontal (false).
     */
    public static void recordLayoutToggle(
            Context context, @LayoutSwitchEntryPoint int entryPoint, boolean isEnabling) {
        assert context != null;

        RecordHistogram.recordEnumeratedHistogram(
                "Android.VerticalTabs.LayoutToggleSourceAndDirection",
                getLayoutToggleSourceAndDirection(entryPoint, isEnabling),
                LayoutToggleSourceAndDirection.COUNT);

        Resources resources = context.getResources();
        Configuration config = resources != null ? resources.getConfiguration() : null;
        if (config != null) {
            int widthDp = config.screenWidthDp;
            @WindowWidthBoundary int boundary = getWindowWidthBoundary(widthDp);
            if (isEnabling) {
                RecordHistogram.recordEnumeratedHistogram(
                        "Android.VerticalTabs.WindowWidthBoundaryOnToggle.Enable",
                        boundary,
                        WindowWidthBoundary.COUNT);
            } else {
                RecordHistogram.recordEnumeratedHistogram(
                        "Android.VerticalTabs.WindowWidthBoundaryOnToggle.Disable",
                        boundary,
                        WindowWidthBoundary.COUNT);
            }
        }
    }

    /**
     * Records the number of regular (non-incognito) tabs in the window where the user toggled
     * Vertical Tabs. Counts of 0-99 are recorded exactly, and larger counts are recorded in the
     * overflow bucket.
     *
     * @param tabCount The number of regular tabs in the window.
     * @param isEnabling Whether the user is enabling Vertical Tabs (true) or disabling (false).
     */
    public static void recordTabCountOnToggle(int tabCount, boolean isEnabling) {
        RecordHistogram.recordExactLinearHistogram(
                "Android.VerticalTabs.TabCountOnToggle." + (isEnabling ? "Enable" : "Disable"),
                tabCount,
                MAX_TAB_COUNT_ON_TOGGLE_HISTOGRAM);
    }

    /**
     * Records the number of regular (non-incognito) tab groups in the window where the user toggled
     * Vertical Tabs. Counts of 0-49 are recorded exactly, and larger counts are recorded in the
     * overflow bucket.
     *
     * @param tabGroupCount The number of regular tab groups in the window.
     * @param isEnabling Whether the user is enabling Vertical Tabs (true) or disabling (false).
     */
    public static void recordTabGroupCountOnToggle(int tabGroupCount, boolean isEnabling) {
        RecordHistogram.recordExactLinearHistogram(
                "Android.VerticalTabs.TabGroupCountOnToggle." + (isEnabling ? "Enable" : "Disable"),
                tabGroupCount,
                MAX_TAB_GROUP_COUNT_ON_TOGGLE_HISTOGRAM);
    }

    /** Loads a float resource value (e.g. for alpha) from the given dimen resource id. */
    public static float getFloatResource(Context context, int resId) {
        TypedValue outValue = new TypedValue();
        context.getResources().getValue(resId, outValue, true);
        return outValue.getFloat();
    }

    /**
     * Returns whether the expand-on-hover feature is available for Vertical Tabs, i.e. whether the
     * user can turn it on or off. Use {@link #isExpandOnHoverEnabled(Profile)} to check whether the
     * rail should actually expand on hover.
     *
     * <p>Requires a desktop device with a connected precision pointer (e.g. mouse or touchpad).
     * Tablets are excluded even with a precision pointer, as some report built-in input devices as
     * mice (e.g. Samsung's sec_touchpad), see https://crbug.com/41445959.
     */
    public static boolean isExpandOnHoverFeatureEnabled() {
        return DeviceInfo.isDesktop()
                && DeviceInput.supportsPrecisionPointer()
                && ChromeFeatureList.getFieldTrialParamByFeatureAsBoolean(
                        ChromeFeatureList.ANDROID_VERTICAL_TABS,
                        "expand_on_hover",
                        /* defaultValue= */ true);
    }

    /**
     * Returns whether the collapsed vertical tabs rail should expand when the pointer hovers over
     * it. This requires the expand-on-hover feature to be available and the user to not have turned
     * it off. It is on by default.
     *
     * @param profile The profile whose setting to read. Off-the-record profiles use the setting of
     *     their original profile.
     */
    public static boolean isExpandOnHoverEnabled(Profile profile) {
        return isExpandOnHoverFeatureEnabled()
                && UserPrefs.get(profile.getOriginalProfile())
                        .getBoolean(Pref.VERTICAL_TABS_EXPAND_ON_HOVER_ENABLED);
    }

    /**
     * Sets whether the collapsed vertical tabs rail should expand when the pointer hovers over it,
     * and records the entry point the user changed it from.
     *
     * @param profile The profile whose setting to change. Off-the-record profiles change the
     *     setting of their original profile.
     * @param enabled Whether expand-on-hover should be enabled.
     * @param entryPoint The entry point from which the user changed the setting.
     */
    public static void setExpandOnHoverEnabled(
            Profile profile, boolean enabled, @ExpandOnHoverToggleEntryPoint int entryPoint) {
        UserPrefs.get(profile.getOriginalProfile())
                .setBoolean(Pref.VERTICAL_TABS_EXPAND_ON_HOVER_ENABLED, enabled);
        RecordHistogram.recordEnumeratedHistogram(
                "Android.VerticalTabs.ExpandOnHoverToggle." + (enabled ? "Enable" : "Disable"),
                entryPoint,
                ExpandOnHoverToggleEntryPoint.COUNT);
    }

    /**
     * Returns whether the "New" badge should be shown for the "Show tabs vertically" menu item.
     *
     * <p>The badge is shown only on tablets (excluding desktop form factor) and capped at 3
     * impressions until the user clicks the menu item, governed by the Feature Engagement Tracker.
     */
    public static boolean shouldShowNewBadgeForVerticalTabs(
            @Nullable Context context, @Nullable Profile profile) {
        // Show only on tablet devices, not on Desktop.
        if (!isVerticalTabsEligible(context) || DeviceInfo.isDesktop()) {
            return false;
        }

        // Requires a profile to track impressions / usage.
        if (profile == null) {
            return false;
        }

        boolean shouldShow =
                TrackerFactory.getTrackerForProfile(profile)
                        .shouldTriggerHelpUi(FeatureConstants.ANDROID_VERTICAL_TABS_NEW_LABEL);
        // We need to immediately "dismiss" this to complete the flow if it was shown.
        if (shouldShow) {
            TrackerFactory.getTrackerForProfile(profile)
                    .dismissed(FeatureConstants.ANDROID_VERTICAL_TABS_NEW_LABEL);
        }

        return shouldShow;
    }

    /**
     * Returns a formatted title string containing the "New" badge for Vertical Tabs entry points.
     *
     * <p>Shared by the various Vertical Tabs entry points so they all badge their titles the same
     * way.
     *
     * @param context The active {@link Context}.
     * @param layoutTitleRes The string resource ID for the layout toggle title (e.g., {@code
     *     R.string.show_tabs_vertically}).
     * @return A {@link CharSequence} with the "New" badge attached.
     */
    public static CharSequence getTitleWithNewBadge(
            Context context, @StringRes int layoutTitleRes) {
        String rawTitle = context.getString(layoutTitleRes);
        return NewLabelUtils.withBadge(
                context, context.getString(R.string.prefs_new_label, rawTitle));
    }

    private static @LayoutToggleSourceAndDirection int getLayoutToggleSourceAndDirection(
            @LayoutSwitchEntryPoint int entryPoint, boolean isEnabling) {
        if (isEnabling) {
            switch (entryPoint) {
                case LayoutSwitchEntryPoint.APP_MENU:
                    return LayoutToggleSourceAndDirection.ENABLE_APP_MENU;
                case LayoutSwitchEntryPoint.TAB_CONTEXT_MENU:
                    return LayoutToggleSourceAndDirection.ENABLE_TAB_CONTEXT_MENU;
                case LayoutSwitchEntryPoint.TAB_STRIP_CONTEXT_MENU:
                    return LayoutToggleSourceAndDirection.ENABLE_TAB_STRIP_CONTEXT_MENU;
                case LayoutSwitchEntryPoint.SETTINGS:
                    return LayoutToggleSourceAndDirection.ENABLE_SETTINGS;
            }
        } else {
            switch (entryPoint) {
                case LayoutSwitchEntryPoint.APP_MENU:
                    return LayoutToggleSourceAndDirection.DISABLE_APP_MENU;
                case LayoutSwitchEntryPoint.TAB_CONTEXT_MENU:
                    return LayoutToggleSourceAndDirection.DISABLE_TAB_CONTEXT_MENU;
                case LayoutSwitchEntryPoint.TAB_STRIP_CONTEXT_MENU:
                    return LayoutToggleSourceAndDirection.DISABLE_TAB_STRIP_CONTEXT_MENU;
                case LayoutSwitchEntryPoint.SETTINGS:
                    return LayoutToggleSourceAndDirection.DISABLE_SETTINGS;
            }
        }
        assert false : "Invalid entry point or direction";
        return LayoutToggleSourceAndDirection.ENABLE_APP_MENU;
    }

    /**
     * Returns the window width boundary classification using default web contents constraints.
     *
     * @param windowWidthDp Total window width in dp.
     * @return The {@link WindowWidthBoundary} for the given window width.
     */
    public static @WindowWidthBoundary int getWindowWidthBoundary(int windowWidthDp) {
        int availableWidthDp = windowWidthDp - SideUiCoordinator.MIN_WEB_CONTENTS_WIDTH_DP;
        return getWindowWidthBoundary(windowWidthDp, availableWidthDp);
    }

    /**
     * Returns the window width boundary classification for a given window and available width.
     *
     * @param windowWidthDp Total window width in dp.
     * @param availableWidthDp Maximum width in dp allocated for the Side UI container.
     * @return The {@link WindowWidthBoundary} for the given window and available widths.
     */
    public static @WindowWidthBoundary int getWindowWidthBoundary(
            int windowWidthDp, int availableWidthDp) {
        // 1. Not showable: Available width cannot fit even the collapsed rail.
        if (availableWidthDp < SIDE_UI_CONTAINER_COLLAPSED_WIDTH_DP) {
            return WindowWidthBoundary.NOT_SHOWABLE;
        }

        // 2. Forced Collapsed: Window width or available width cannot fit the minimum expanded
        // width (92dp).
        int minWidthByWebContents =
                SideUiCoordinator.MIN_WEB_CONTENTS_WIDTH_DP + MIN_EXPANDED_WIDTH_DP;
        int minWidthByRatio = Math.round(MIN_EXPANDED_WIDTH_DP / EXPANDED_WINDOW_WIDTH_RATIO);
        int minExpandedWindowWidth = Math.max(minWidthByWebContents, minWidthByRatio);
        if (availableWidthDp < MIN_EXPANDED_WIDTH_DP || windowWidthDp < minExpandedWindowWidth) {
            return WindowWidthBoundary.FORCED_COLLAPSED;
        }

        int ratioWidthDp = Math.round(windowWidthDp * EXPANDED_WINDOW_WIDTH_RATIO);
        int targetWidthDp =
                Math.min(SIDE_UI_CONTAINER_WIDTH_DP, Math.min(ratioWidthDp, availableWidthDp));

        // 3. Dynamic Expandable: Auto-resized width is strictly less than full container width.
        if (targetWidthDp < SIDE_UI_CONTAINER_WIDTH_DP) {
            return WindowWidthBoundary.DYNAMIC_EXPANDABLE;
        }

        // 4. Fully Expandable: Expanded to full SIDE_UI_CONTAINER_WIDTH_DP.
        return WindowWidthBoundary.FULLY_EXPANDABLE;
    }

    /** Sets whether a tab layout switch between horizontal and vertical is in progress. */
    public static void setTabLayoutSwitchingInProgress(boolean inProgress) {
        sIsTabLayoutSwitchingInProgress = inProgress;
    }

    /** Returns whether a tab layout switch between horizontal and vertical is in progress. */
    public static boolean isTabLayoutSwitchingInProgress() {
        return sIsTabLayoutSwitchingInProgress;
    }

    /** Resets Vertical Tabs SharedPreferences. For testing use only. */
    public static void resetSharedPrefsForTesting() {
        sIsTabLayoutSwitchingInProgress = false;
        ProfileSharedPreferences.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                .removeKey(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED);
    }

    /** Sets whether Vertical Tabs is eligible for testing. */
    public static void setIsVerticalTabsEligibleForTesting(@Nullable Boolean eligible) {
        sIsVerticalTabsEligibleForTesting = eligible;
        ResettersForTesting.register(() -> sIsVerticalTabsEligibleForTesting = null);
    }
}
