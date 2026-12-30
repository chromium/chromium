// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.edge_to_edge;

import android.app.Activity;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.os.Build;
import android.os.Build.VERSION_CODES;
import android.view.View;
import android.view.Window;

import androidx.annotation.ColorInt;
import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;
import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsCompat;

import org.chromium.base.CommandLine;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.blink.mojom.ViewportFit;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.components.browser_ui.display_cutout.DisplayCutoutController;
import org.chromium.components.browser_ui.display_cutout.DisplayCutoutController.SafeAreaInsetsTracker;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.ui.UiSwitches;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSupplier.EdgeToEdgeDrawMode;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.Objects;
import java.util.function.Supplier;

/**
 * A util helper class to know if e2e is on and eligible for current session and to record metrics
 * when necessary.
 */
@NullMarked
public class EdgeToEdgeUtils {
    private static boolean sAlwaysDrawWebEdgeToEdgeForTesting;
    private static @Nullable Boolean sHas3ButtonNavBarForTesting;
    private static @Nullable Boolean sIsEdgeToEdgeAutomotiveEnabledForTesting;

    /**
     * Minimum screen width (in dp) at or above which a tablet is no longer considered a "small
     * tablet". By default, the bottom chin will be hidden on tablets with a minimum width above
     * this threshold and shown on tablets with a minimum width below this threshold (assuming
     * that ShowBottomChinOnSmallTablets is enabled).
     */
    private static final int SMALL_TABLET_MIN_WIDTH_DP = 768;

    private static final String ELIGIBLE_HISTOGRAM = "Android.EdgeToEdge.Eligible2";
    private static final String INELIGIBLE_REASON_HISTOGRAM =
            "Android.EdgeToEdge.IneligibilityReason2";
    private static final String ELIGIBLE_ON_CREATE_HISTOGRAM =
            "Android.EdgeToEdge.Eligible2.OnCreateController";
    private static final String INELIGIBLE_REASON_ON_CREATE_HISTOGRAM =
            "Android.EdgeToEdge.IneligibilityReason2.OnCreateController";
    private static final String TOP_ELIGIBLE_HISTOGRAM = "Android.EdgeToEdge.Top.Eligible";
    private static final String TOP_INELIGIBLE_REASON_HISTOGRAM =
            "Android.EdgeToEdge.Top.IneligibilityReason";
    private static final String TOP_SCALP_PAGE_LOAD_STATE_HISTOGRAM =
            "Android.EdgeToEdge.TopScalp.PageLoadState";
    private static final String MISSING_NAVBAR_INSETS_HISTOGRAM =
            "Android.EdgeToEdge.MissingNavbarInsets2";
    private static final String DRAW_TO_EDGE_UNSUPPORTED_CONFIG_HISTOGRAM =
            "Android.EdgeToEdge.DrawToEdgeInUnsupportedConfiguration";
    private static final String SUPPORTED_CONFIGURATION_SWITCH_HISTOGRAM =
            "Android.EdgeToEdge.SupportedConfigurationSwitch2";
    private static final String CONFIGURATION_SWITCH_OUTCOME_HISTOGRAM =
            "Android.EdgeToEdge.Debugging.ConfigurationSwitchOutcome";
    private static final String SUPPORTED_CONFIGURATION_STRANGE_INSETS_HISTOGRAM =
            "Android.EdgeToEdge.Debugging.SupportedConfigurationStrangeInsets";

    /** The reason of why the current session is not eligible for edge to edge. */
    @IntDef({
        IneligibilityReason.OS_VERSION,
        IneligibilityReason.FORM_FACTOR,
        IneligibilityReason.NAVIGATION_MODE,
        IneligibilityReason.DEVICE_TYPE,
        IneligibilityReason.NUM_TYPES
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface IneligibilityReason {
        int OS_VERSION = 0;
        int FORM_FACTOR = 1;
        int NAVIGATION_MODE = 2;
        int DEVICE_TYPE = 3;
        int NUM_TYPES = 4;
    }

    /** The reason of why the navigation bar insets are missing. */
    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    @IntDef({
        MissingNavbarInsetsReason.OTHER,
        MissingNavbarInsetsReason.IN_MULTI_WINDOW,
        MissingNavbarInsetsReason.IN_DESKTOP_WINDOW,
        MissingNavbarInsetsReason.IN_FULLSCREEN,
        MissingNavbarInsetsReason.ACTIVITY_NOT_VISIBLE,
        MissingNavbarInsetsReason.SYSTEM_BAR_INSETS_EMPTY,
        MissingNavbarInsetsReason.NUM_ENTRIES
    })
    public @interface MissingNavbarInsetsReason {
        int OTHER = 0;
        int IN_MULTI_WINDOW = 1;
        int IN_DESKTOP_WINDOW = 2;
        int IN_FULLSCREEN = 3;
        int ACTIVITY_NOT_VISIBLE = 4;
        int SYSTEM_BAR_INSETS_EMPTY = 5;

        int NUM_ENTRIES = 5;
    }

    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    // LINT.IfChange(SupportedConfigurationSwitch)
    @IntDef({
        SupportedConfigurationSwitch.FROM_SUPPORTED_TO_UNSUPPORTED,
        SupportedConfigurationSwitch.FROM_UNSUPPORTED_TO_SUPPORTED,
        SupportedConfigurationSwitch.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    @VisibleForTesting
    @interface SupportedConfigurationSwitch {
        int FROM_SUPPORTED_TO_UNSUPPORTED = 0;
        int FROM_UNSUPPORTED_TO_SUPPORTED = 1;
        int NUM_ENTRIES = 2;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:SupportedConfigurationSwitch)

    /** When configuration changes from supported to unsupported, what's the outcome */
    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    // LINT.IfChange(ConfigurationSwitchOutcome)
    @IntDef({
        ConfigurationSwitchOutcome.ADD_PADDING_NEW_INSETS,
        ConfigurationSwitchOutcome.ADD_PADDING_ORIGINAL_INSETS,
        ConfigurationSwitchOutcome.ERROR_ADD_PADDING_BOTH_INSETS_EMPTY,
        ConfigurationSwitchOutcome.NO_PADDING_BOTH_INSETS_EMPTY,
        ConfigurationSwitchOutcome.NO_PADDING_NO_NEW_INSETS,
        ConfigurationSwitchOutcome.ERROR_NO_PADDING_WITH_NEW_INSETS,
        ConfigurationSwitchOutcome.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface ConfigurationSwitchOutcome {

        // Correct cases
        int ADD_PADDING_NEW_INSETS = 0;
        int ADD_PADDING_ORIGINAL_INSETS = 1;
        // Error case / impossible case
        int ERROR_ADD_PADDING_BOTH_INSETS_EMPTY = 2;
        int NO_PADDING_BOTH_INSETS_EMPTY = 3;
        int NO_PADDING_NO_NEW_INSETS = 4;
        // Error case / impossible case
        int ERROR_NO_PADDING_WITH_NEW_INSETS = 5;

        int NUM_ENTRIES = 6;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:EdgeToEdgeConfigurationSwitchOutcome)

    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    // LINT.IfChange(SupportedConfigurationStrangeInsetsState)
    @IntDef({
        SupportedConfigurationStrangeInsetsState.TAPPABLE_ELEMENT_NOT_GESTURE_NAV,
        SupportedConfigurationStrangeInsetsState.NO_TAPPABLE_ELEMENT_NOT_GESTURE_NAV,
        SupportedConfigurationStrangeInsetsState.ERROR_TAPPABLE_ELEMENT_GESTURE_NAV,
        SupportedConfigurationStrangeInsetsState.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface SupportedConfigurationStrangeInsetsState {
        int TAPPABLE_ELEMENT_NOT_GESTURE_NAV = 0;
        int NO_TAPPABLE_ELEMENT_NOT_GESTURE_NAV = 1;
        int ERROR_TAPPABLE_ELEMENT_GESTURE_NAV = 2;
        int NUM_ENTRIES = 3;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:SupportedConfigurationStrangeInsetsState)

    /** The top scalp state recorded when a page finishes loading. */
    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    // LINT.IfChange(TopScalpPageLoadState)
    @IntDef({
        TopScalpPageLoadState.DEFAULT_FIXED_SCALP,
        TopScalpPageLoadState.OPTED_IN_SCROLLABLE_SCALP,
        TopScalpPageLoadState.FULL_TOP_EDGE_TO_EDGE_NO_SCALP,
        TopScalpPageLoadState.OPTED_IN_SUPPRESSED_BY_STATUS_INDICATOR,
        TopScalpPageLoadState.OPTED_IN_SUPPRESSED_BY_UNSUPPORTED_CONFIG,
        TopScalpPageLoadState.DISABLED_IN_FULLSCREEN,
        TopScalpPageLoadState.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface TopScalpPageLoadState {
        int DEFAULT_FIXED_SCALP = 0;
        int OPTED_IN_SCROLLABLE_SCALP = 1;
        int FULL_TOP_EDGE_TO_EDGE_NO_SCALP = 2;
        int OPTED_IN_SUPPRESSED_BY_STATUS_INDICATOR = 3;
        int OPTED_IN_SUPPRESSED_BY_UNSUPPORTED_CONFIG = 4;
        int DISABLED_IN_FULLSCREEN = 5;
        int NUM_ENTRIES = 6;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:TopScalpPageLoadState)

    /** Whether it is allowed to use other insets as a backup for missing navigation bar insets. */
    public static boolean isUseBackupNavbarInsetsEnabled() {
        return ChromeFeatureList.sEdgeToEdgeUseBackupNavbarInsets.isEnabled();
    }

    /**
     * Returns whether the configuration of the device should allow Edge To Edge bottom chin. Note
     * the results are false-negative, if the method is called before the {@code activity}'s decor
     * view being attached to the window.
     */
    public static boolean isEdgeToEdgeBottomChinSupportedByDevice(Activity activity) {
        // Make sure we test SDK version before checking the Feature so Field Trials only collect
        // from qualifying devices.
        if (!EdgeToEdgeFieldTrialImpl.getBottomChinOverrides().isEnabledForManufacturerVersion()) {
            return false;
        }

        // The root view's window insets is too soon to determine if we are in 3-button gesture nav
        // mode.
        if (activity == null
                || activity.getWindow() == null
                || activity.getWindow().getDecorView().getRootWindowInsets() == null) {
            return false;
        }

        return !DeviceInfo.isAutomotive() && !hasTappableNavigationBar(activity.getWindow());
    }

    /**
     * Whether the edge-to-edge feature is enabled on automotive. Restricted to Android 16+, where
     * edge-to-edge is enforced by the OS. Older automotive OS versions are excluded to avoid opting
     * in to edge-to-edge where the OS does not require it, since OEM system bar configurations on
     * those versions vary and are not covered by CI. Tests may override the result via {@link
     * #setEdgeToEdgeAutomotiveEnabledForTesting(Boolean)}.
     */
    public static boolean isEdgeToEdgeAutomotiveEnabled() {
        if (sIsEdgeToEdgeAutomotiveEnabledForTesting != null) {
            return sIsEdgeToEdgeAutomotiveEnabledForTesting;
        }
        return Build.VERSION.SDK_INT >= VERSION_CODES.BAKLAVA
                && ChromeFeatureList.sEdgeToEdgeAutomotive.isEnabled();
    }

    /**
     * This is a sensitive check for whether all insets indicate or imply that the device is in
     * gesture navigation mode, and not tappable (3-button) navigation mode.
     *
     * @param insets The window insets to check for signals indicating gesture navigation.
     * @return Whether all insets indicate the device is in gesture navigation mode.
     */
    public static boolean doAllInsetsIndicateGestureNavigation(
            @Nullable WindowInsetsCompat insets) {
        if (insets == null) {
            return false;
        }
        if (sHas3ButtonNavBarForTesting != null) {
            return !sHas3ButtonNavBarForTesting;
        }
        return isInGestureNavigationMode(insets) && !hasTappableBarIgnoringTop(() -> insets);
    }

    /**
     * Returns {@code true} when {@code ShowBottomChinOnSmallTablets} is enabled and the tablet's
     * smallest screen width is below {@link #SMALL_TABLET_MIN_WIDTH_DP} (meaning the bottom chin is
     * visible by default like on phones, whereas wider tablets hide the bottom chin by default).
     */
    public static boolean shouldShowBottomChinByDefaultOnTablet(Context context) {
        if (!ChromeFeatureList.sShowBottomChinOnSmallTablets.isEnabled()) {
            return false;
        }
        return DisplayUtil.getCurrentSmallestScreenWidth(context) < SMALL_TABLET_MIN_WIDTH_DP;
    }

    /** Whether edge-to-edge should be enabled everywhere. */
    public static boolean isEdgeToEdgeEverywhereEnabled() {
        if (!EdgeToEdgeFieldTrialImpl.getEverywhereOverrides().isEnabledForManufacturerVersion()) {
            return false;
        }

        if (DeviceInfo.isAutomotive() && !isEdgeToEdgeAutomotiveEnabled()) {
            return false;
        }

        return true;
    }

    /**
     * Whether edge-to-edge is enabled for Custom Tabs. Implies {@link
     * #isEdgeToEdgeEverywhereEnabled()}.
     */
    public static boolean isEdgeToEdgeCustomTabsEnabled() {
        return isEdgeToEdgeEverywhereEnabled()
                && ChromeFeatureList.sEdgeToEdgeCustomTabs.isEnabled();
    }

    /**
     * Record if the current activity is eligible for bottom edge to edge. If not, also record the
     * reason why it is ineligible. This is for the general "for all users" check at startup.
     *
     * @param activity The current active activity.
     * @return Whether the activity is eligible for bottom edge to edge based on device
     *     configuration.
     */
    public static boolean recordBottomEligibilityForEveryStart(Activity activity) {
        return recordEligibility(activity, ELIGIBLE_HISTOGRAM, INELIGIBLE_REASON_HISTOGRAM);
    }

    /**
     * Record if the current activity is eligible for bottom edge to edge when the controller is
     * created.
     *
     * @param activity The current active activity.
     * @return Whether the activity is eligible for bottom edge to edge based on device
     *     configuration.
     */
    public static boolean recordEligibilityOnCreateForBottomChin(Activity activity) {
        return recordEligibility(
                activity, ELIGIBLE_ON_CREATE_HISTOGRAM, INELIGIBLE_REASON_ON_CREATE_HISTOGRAM);
    }

    /**
     * Checks if the current activity is eligible for edge to edge.
     *
     * @param activity The current active activity.
     * @param eligibleName The name of the histogram to record eligibility.
     * @param ineligibleName The name of the histogram to record ineligibility reasons.
     * @return Whether the activity is eligible for edge to edge based on device configuration.
     */
    private static boolean recordEligibility(
            Activity activity, String eligibleName, String ineligibleName) {
        boolean eligible = true;

        if (hasTappableNavigationBar(activity.getWindow())) {
            eligible = false;
            RecordHistogram.recordEnumeratedHistogram(
                    ineligibleName,
                    IneligibilityReason.NAVIGATION_MODE,
                    IneligibilityReason.NUM_TYPES);
        }

        if (Build.VERSION.SDK_INT < VERSION_CODES.R) {
            eligible = false;
            RecordHistogram.recordEnumeratedHistogram(
                    ineligibleName, IneligibilityReason.OS_VERSION, IneligibilityReason.NUM_TYPES);
        }

        if (DeviceInfo.isAutomotive() && !isEdgeToEdgeAutomotiveEnabled()) {
            eligible = false;
            RecordHistogram.recordEnumeratedHistogram(
                    ineligibleName, IneligibilityReason.DEVICE_TYPE, IneligibilityReason.NUM_TYPES);
        }

        RecordHistogram.recordBooleanHistogram(eligibleName, eligible);

        return eligible;
    }

    /**
     * Record if the current activity is eligible for top edge to edge. If not, also record the
     * reason why it is ineligible. This is for the general "for all users" check at startup.
     *
     * @param activity The current active activity.
     * @return Whether the activity is eligible for top edge to edge based on device configuration.
     */
    public static boolean recordTopEligibilityForEveryStart(Activity activity) {
        boolean eligible = true;

        if (DeviceFormFactor.isNonMultiDisplayContextOnTablet(activity)) {
            eligible = false;
            RecordHistogram.recordEnumeratedHistogram(
                    TOP_INELIGIBLE_REASON_HISTOGRAM,
                    IneligibilityReason.FORM_FACTOR,
                    IneligibilityReason.NUM_TYPES);
        }

        if (Build.VERSION.SDK_INT < VERSION_CODES.R) {
            eligible = false;
            RecordHistogram.recordEnumeratedHistogram(
                    TOP_INELIGIBLE_REASON_HISTOGRAM,
                    IneligibilityReason.OS_VERSION,
                    IneligibilityReason.NUM_TYPES);
        }

        if (DeviceInfo.isAutomotive()) {
            eligible = false;
            RecordHistogram.recordEnumeratedHistogram(
                    TOP_INELIGIBLE_REASON_HISTOGRAM,
                    IneligibilityReason.DEVICE_TYPE,
                    IneligibilityReason.NUM_TYPES);
        }

        RecordHistogram.recordBooleanHistogram(TOP_ELIGIBLE_HISTOGRAM, eligible);

        return eligible;
    }

    /**
     * Record the top scalp state when a page finishes loading.
     *
     * @param state The {@link TopScalpPageLoadState} to record.
     */
    public static void recordTopScalpPageLoadState(@TopScalpPageLoadState int state) {
        RecordHistogram.recordEnumeratedHistogram(
                TOP_SCALP_PAGE_LOAD_STATE_HISTOGRAM, state, TopScalpPageLoadState.NUM_ENTRIES);
    }

    /**
     * Record if the current activity is missing the navigation bar.
     *
     * @param reason The reason of why the navigation bar is missing.
     */
    public static void recordIfMissingNavigationBar(@MissingNavbarInsetsReason int reason) {
        RecordHistogram.recordEnumeratedHistogram(
                MISSING_NAVBAR_INSETS_HISTOGRAM, reason, MissingNavbarInsetsReason.NUM_ENTRIES);
    }

    /**
     * Record if drawToEdge is called when in an unsupported configuration.
     *
     * @param changedWindowState Whether drawToEdge was called due to window state change.
     */
    static void recordDrawToEdgeInUnsupportedConfig(boolean changedWindowState) {
        RecordHistogram.recordBooleanHistogram(
                DRAW_TO_EDGE_UNSUPPORTED_CONFIG_HISTOGRAM, changedWindowState);
    }

    /**
     * Record when the activity switches between supported and unsupported configurations.
     *
     * @param isSupportedConfiguration Whether the new configuration is supported.
     */
    static void recordSupportedConfigurationSwitch(boolean isSupportedConfiguration) {
        @SupportedConfigurationSwitch
        int configurationChanged =
                isSupportedConfiguration
                        ? SupportedConfigurationSwitch.FROM_UNSUPPORTED_TO_SUPPORTED
                        : SupportedConfigurationSwitch.FROM_SUPPORTED_TO_UNSUPPORTED;
        RecordHistogram.recordEnumeratedHistogram(
                SUPPORTED_CONFIGURATION_SWITCH_HISTOGRAM,
                configurationChanged,
                SupportedConfigurationSwitch.NUM_ENTRIES);
    }

    /**
     * Verify whether window insets in a supported configuration contain unexpected tappable
     * elements or non-gesture navigation insets, and record a histogram if so.
     *
     * @param windowInsets The window insets to check.
     */
    static void verifyInsetsInSupportedConfiguration(WindowInsetsCompat windowInsets) {
        // Check for the presence of a tappable element (in case the navigation bar inset is
        // missing for some reason) for logging purposes.
        Insets tappableElementInsets =
                windowInsets.getInsets(WindowInsetsCompat.Type.tappableElement());
        // The navigation bar will never be at the top.
        boolean tappableElement =
                tappableElementInsets.bottom > 0
                        || tappableElementInsets.left > 0
                        || tappableElementInsets.right > 0;

        // Check whether the device appears to be in gesture navigation mode.
        boolean isGestureNavigation = isInGestureNavigationMode(windowInsets);
        @SupportedConfigurationStrangeInsetsState int state;
        if (tappableElement) {
            if (isGestureNavigation) {
                state = SupportedConfigurationStrangeInsetsState.ERROR_TAPPABLE_ELEMENT_GESTURE_NAV;
            } else {
                state = SupportedConfigurationStrangeInsetsState.TAPPABLE_ELEMENT_NOT_GESTURE_NAV;
            }
        } else {
            if (isGestureNavigation) {
                // !tappableElement && isGestureNavigation is intended
                return;
            } else {
                state =
                        SupportedConfigurationStrangeInsetsState
                                .NO_TAPPABLE_ELEMENT_NOT_GESTURE_NAV;
            }
        }
        RecordHistogram.recordEnumeratedHistogram(
                SUPPORTED_CONFIGURATION_STRANGE_INSETS_HISTOGRAM,
                state,
                SupportedConfigurationStrangeInsetsState.NUM_ENTRIES);
    }

    /**
     * Record the padding outcome when switching from a supported configuration to an unsupported
     * configuration.
     */
    static void recordConfigurationSwitchScenario(
            Insets originalInsets, Insets newInsets, Insets paddingApplied) {
        // Do not record when configuration change is disabled.
        if (!ChromeFeatures.EdgeToEdgeMonitorConfigurations.isEnabled()) return;

        // Do not record landscape mode. Assuming the configuration change will be triggered
        // mostly with nav bar in portrait mode.
        if (paddingApplied.left > 0 || paddingApplied.right > 0) return;

        @ConfigurationSwitchOutcome int outcome;
        // Correct cases - fixed applied
        if (paddingApplied.bottom > 0) {
            if (originalInsets.bottom != 0) {
                outcome = ConfigurationSwitchOutcome.ADD_PADDING_ORIGINAL_INSETS;
            } else if (newInsets.bottom != 0) {
                outcome = ConfigurationSwitchOutcome.ADD_PADDING_NEW_INSETS;
            } else {
                outcome = ConfigurationSwitchOutcome.ERROR_ADD_PADDING_BOTH_INSETS_EMPTY;
            }
        } else { // paddingApplied.bottom == 0
            if (originalInsets.bottom == 0 && newInsets.bottom == 0) {
                outcome = ConfigurationSwitchOutcome.NO_PADDING_BOTH_INSETS_EMPTY;
            } else if (originalInsets.bottom > 0) {
                outcome = ConfigurationSwitchOutcome.NO_PADDING_NO_NEW_INSETS;
            } else {
                outcome = ConfigurationSwitchOutcome.ERROR_NO_PADDING_WITH_NEW_INSETS;
            }
        }

        RecordHistogram.recordEnumeratedHistogram(
                CONFIGURATION_SWITCH_OUTCOME_HISTOGRAM,
                outcome,
                ConfigurationSwitchOutcome.NUM_ENTRIES);
    }

    /**
     * @param isPageOptedIntoBottomEdgeToEdge Whether the page has opted into bottom edge-to-edge.
     * @param layoutType The active layout type being shown.
     * @param bottomInset The bottom inset representing the height of the bottom OS navbar.
     * @return whether we should draw to the bottom edge based on the given page opt-in status,
     *     active layout type, and bottom inset.
     */
    static boolean shouldDrawToBottomEdge(
            boolean isPageOptedIntoBottomEdgeToEdge, @LayoutType int layoutType, int bottomInset) {
        return isPageOptedIntoBottomEdgeToEdge
                || isBottomChinAllowed(layoutType, bottomInset)
                || (layoutType == LayoutType.HUB);
    }

    /**
     * @param layoutType The active layout type being shown.
     * @param bottomInset The bottom inset representing the height of the bottom OS navbar.
     * @return Whether the bottom chin is allowed to be shown.
     */
    static boolean isBottomChinAllowed(@LayoutType int layoutType, int bottomInset) {
        boolean supportedLayoutType =
                layoutType == LayoutType.BROWSING
                        || layoutType == LayoutType.TOOLBAR_SWIPE
                        || layoutType == LayoutType.SIMPLE_ANIMATION;

        // Check that the bottom inset is greater than zero, otherwise there is no space to show the
        // bottom chin. A zero inset indicates a lack of "dismissable" bottom bar (e.g. fullscreen
        // mode, 3-button nav).
        boolean nonZeroEdgeToEdgeBottomInset = bottomInset > 0;

        return supportedLayoutType && nonZeroEdgeToEdgeBottomInset;
    }

    /**
     * Returns whether the page is opted into bottom edge-to-edge based on the given Tab.
     *
     * @param tab The tab to check.
     * @deprecated Use {@link #shouldDrawContentToBottomEdge(Tab)} instead.
     */
    @Deprecated
    public static boolean isPageOptedIntoBottomEdgeToEdge(@Nullable Tab tab) {
        if (tab == null || tab.isNativePage()) {
            return isNativeTabDrawingToBottomEdge(tab);
        }
        if (sAlwaysDrawWebEdgeToEdgeForTesting || tab.shouldEnableEmbeddedMediaExperience()) {
            return true;
        }
        return Objects.equals(getViewportFit(tab), ViewportFit.COVER);
    }

    /**
     * Returns the {@link EdgeToEdgeDrawMode} for drawing content to the bottom edge based on the
     * given Tab.
     *
     * @param tab The tab to check.
     */
    public static @EdgeToEdgeDrawMode int shouldDrawContentToBottomEdge(@Nullable Tab tab) {
        return shouldDrawContentToBottomEdge(tab, getViewportFit(tab));
    }

    /**
     * Returns whether the page is opted into bottom edge-to-edge based on the given Tab and the
     * given new viewport-fit value.
     *
     * @param tab The tab to check.
     * @param value The new viewport-fit value of the root frame.
     * @deprecated Use {@link #shouldDrawContentToBottomEdge(Tab, int)} instead.
     */
    @Deprecated
    static boolean isPageOptedIntoBottomEdgeToEdge(
            @Nullable Tab tab, @ViewportFit.EnumType int value) {
        if (tab == null || tab.isNativePage()) {
            return isNativeTabDrawingToBottomEdge(tab);
        }
        if (sAlwaysDrawWebEdgeToEdgeForTesting || tab.shouldEnableEmbeddedMediaExperience()) {
            return true;
        }
        return value == ViewportFit.COVER || value == ViewportFit.COVER_FORCED_BY_USER_AGENT;
    }

    /**
     * Returns the {@link EdgeToEdgeDrawMode} for drawing content to the bottom edge based on the
     * given Tab and the given new viewport-fit value.
     *
     * @param tab The tab to check.
     * @param viewportFit The new viewport-fit value of the root frame.
     */
    static @EdgeToEdgeDrawMode int shouldDrawContentToBottomEdge(
            @Nullable Tab tab, @Nullable @ViewportFit.EnumType Integer viewportFit) {
        if (tab == null || tab.isNativePage()) {
            return shouldDrawNativeTabToBottomEdge(tab);
        }
        if (sAlwaysDrawWebEdgeToEdgeForTesting || tab.shouldEnableEmbeddedMediaExperience()) {
            return EdgeToEdgeDrawMode.FULL;
        }
        if (viewportFit == null) return EdgeToEdgeDrawMode.NONE;

        switch (viewportFit) {
            case ViewportFit.COVER:
            case ViewportFit.COVER_FORCED_BY_USER_AGENT:
                return EdgeToEdgeDrawMode.FULL;
            case ViewportFit.CONTAIN:
                return EdgeToEdgeDrawMode.NONE;
            case ViewportFit.AUTO:
            default:
                return EdgeToEdgeDrawMode.SCROLLABLE;
        }
    }

    /** Return whether there's any safe area constraint found for the given tab. */
    static boolean hasSafeAreaConstraintForTab(@Nullable Tab tab) {
        if (tab == null) return false;

        SafeAreaInsetsTracker safeAreaInsetsTracker =
                DisplayCutoutController.getSafeAreaInsetsTracker(tab);
        return safeAreaInsetsTracker != null && safeAreaInsetsTracker.hasSafeAreaConstraint();
    }

    /**
     * Whether a native tab will be drawn to the bottom edge.
     *
     * @deprecated Use {@link #shouldDrawNativeTabToBottomEdge(Tab)} instead.
     */
    @Deprecated
    static boolean isNativeTabDrawingToBottomEdge(@Nullable Tab activeTab) {
        if (activeTab == null) return false;

        NativePage nativePage = activeTab.getNativePage();
        return nativePage != null && nativePage.supportsEdgeToEdgeOnBottom();
    }

    /**
     * Returns the {@link EdgeToEdgeDrawMode} for drawing a native tab to the bottom edge.
     *
     * @param activeTab The active tab to check.
     */
    static @EdgeToEdgeDrawMode int shouldDrawNativeTabToBottomEdge(@Nullable Tab activeTab) {
        if (activeTab == null) return EdgeToEdgeDrawMode.NONE;

        NativePage nativePage = activeTab.getNativePage();
        return (nativePage != null && nativePage.supportsEdgeToEdgeOnBottom())
                ? EdgeToEdgeDrawMode.FULL
                : EdgeToEdgeDrawMode.NONE;
    }

    /** Whether a native tab will be drawn top edge to edge. */
    static boolean isNativeTabDrawingToTopEdge(@Nullable Tab activeTab) {
        if (activeTab == null) return false;

        NativePage nativePage = activeTab.getNativePage();
        return nativePage != null && nativePage.supportsEdgeToEdgeOnTop();
    }

    /**
     * Returns whether the given window's insets indicate a tappable navigation bar.
     *
     * @deprecated Use {@link #hasTappableNavigationBar(Supplier)}.
     */
    @Deprecated
    static boolean hasTappableNavigationBar(Window window) {
        Supplier<WindowInsetsCompat> insetsSupplier =
                () -> {
                    var rootInsets = window.getDecorView().getRootWindowInsets();
                    assert rootInsets != null;

                    return WindowInsetsCompat.toWindowInsetsCompat(rootInsets);
                };
        return hasTappableNavigationBar(insetsSupplier);
    }

    /**
     * @param insetsSupplier Supplier for the root window insets.
     * @return whether the given window's insets indicate a tappable navigation bar.
     */
    static boolean hasTappableNavigationBar(Supplier<WindowInsetsCompat> insetsSupplier) {
        if (sHas3ButtonNavBarForTesting != null) {
            return sHas3ButtonNavBarForTesting;
        }

        var rootInsets = insetsSupplier.get();
        assert rootInsets != null;

        return hasTappableNavigationBarFromInsets(rootInsets);
    }

    /** Returns whether the given window's insets contains a tappable navigation bar. */
    public static boolean hasTappableNavigationBarFromInsets(WindowInsetsCompat insets) {
        Insets navigationBarInsets = insets.getInsets(WindowInsetsCompat.Type.navigationBars());
        Insets tappableElementInsets = insets.getInsets(WindowInsetsCompat.Type.tappableElement());
        // Return whether there is any overlap in navigation bar and tappable element insets.
        return (navigationBarInsets.bottom > 0 && tappableElementInsets.bottom > 0)
                || (navigationBarInsets.left > 0 && tappableElementInsets.left > 0)
                || (navigationBarInsets.right > 0 && tappableElementInsets.right > 0);
    }

    /**
     * @param insetsSupplier Supplier for the root window insets.
     * @return whether the given window's insets indicate a tappable bar, ignoring the top status
     *     bar inset.
     */
    static boolean hasTappableBarIgnoringTop(Supplier<WindowInsetsCompat> insetsSupplier) {
        if (sHas3ButtonNavBarForTesting != null) {
            return sHas3ButtonNavBarForTesting;
        }

        var rootInsets = insetsSupplier.get();
        assert rootInsets != null;

        return hasTappableBarFromInsetsIgnoringTop(rootInsets);
    }

    /**
     * Returns whether the given window's insets contains a tappable bar, ignoring the top status
     * bar insets.
     */
    static boolean hasTappableBarFromInsetsIgnoringTop(WindowInsetsCompat insets) {
        Insets tappableElementInsets = insets.getInsets(WindowInsetsCompat.Type.tappableElement());
        return tappableElementInsets.bottom > 0
                || tappableElementInsets.left > 0
                || tappableElementInsets.right > 0;
    }

    public static void setAlwaysDrawWebEdgeToEdgeForTesting(boolean drawWebEdgeToEdge) {
        sAlwaysDrawWebEdgeToEdgeForTesting = drawWebEdgeToEdge;
        ResettersForTesting.register(() -> sAlwaysDrawWebEdgeToEdgeForTesting = false);
    }

    public static void setHas3ButtonNavBarForTesting(Boolean has3ButtonNavBar) {
        sHas3ButtonNavBarForTesting = has3ButtonNavBar;
        ResettersForTesting.register(() -> sHas3ButtonNavBarForTesting = null);
    }

    /**
     * Overrides {@link #isEdgeToEdgeAutomotiveEnabled()}, bypassing both the feature flag and the
     * Android 16+ restriction. The restriction targets OEM devices in the field, not test bots.
     */
    public static void setEdgeToEdgeAutomotiveEnabledForTesting(Boolean enabled) {
        sIsEdgeToEdgeAutomotiveEnabledForTesting = enabled;
        ResettersForTesting.register(() -> sIsEdgeToEdgeAutomotiveEnabledForTesting = null);
    }

    /** Returns whether the insets indicate that the device is in gesture navigation mode. */
    public static boolean isInGestureNavigationMode(WindowInsetsCompat insets) {
        Insets mandatorySystemGesturesInsets =
                insets.getInsets(WindowInsetsCompat.Type.mandatorySystemGestures());
        Insets systemGesturesInsets = insets.getInsets(WindowInsetsCompat.Type.systemGestures());
        Insets nonMandatorySystemGestures =
                Insets.subtract(systemGesturesInsets, mandatorySystemGesturesInsets);

        // In gesture navigation mode, the left and right sides have insets for swiping gestures,
        // but these are not considered mandatory system gestures. These non-mandatory gesture
        // insets do not appear in 3-button navigation mode. Note, though, that even in gesture
        // navigation mode, one side may not show an inset when in landscape mode, as the side with
        // the display cutout / camera will not show a gesture inset (the other side will still show
        // an inset).
        return nonMandatorySystemGestures.left > 0 || nonMandatorySystemGestures.right > 0;
    }

    /**
     * Returns whether the EdgeToEdge refactor (unifying top inset consumption in {@link
     * EdgeToEdgeController} instead of {@link TopInsetCoordinator}) is enabled. For top
     * edge-to-edge behavior beyond the refactor, check {@link #isTopEdgeToEdgeEnabled()}.
     */
    public static boolean isEdgeToEdgeRefactorEnabled() {
        if (Build.VERSION.SDK_INT < VERSION_CODES.R) {
            return false;
        }
        return ChromeFeatureList.sEdgeToEdgeTopInset.isEnabled();
    }

    /**
     * Returns whether the top edge-to-edge feature is enabled (beyond the {@link
     * EdgeToEdgeController} refactor). Implies {@link #isEdgeToEdgeRefactorEnabled()} and {@link
     * #isEdgeToEdgeEverywhereEnabled()}.
     */
    public static boolean isTopEdgeToEdgeEnabled() {
        return isEdgeToEdgeRefactorEnabled()
                && isEdgeToEdgeEverywhereEnabled()
                && ChromeFeatureList.sEdgeToEdgeTopInsetEnableTopEdgeToEdge.getValue();
    }

    /**
     * Returns whether top edge-to-edge (edgeless top inset) is supported for the given activity.
     * Top edge-to-edge is supported on phones and not on tablets or automotive devices.
     */
    public static boolean isEdgelessTopInsetSupported(@Nullable Activity activity) {
        if (activity == null || !isEdgeToEdgeRefactorEnabled()) {
            return false;
        }
        return !DeviceFormFactor.isNonMultiDisplayContextOnTablet(activity)
                && !DeviceInfo.isAutomotive();
    }

    /**
     * Returns whether the given Tab supports drawing top edge to edge.
     *
     * @param tab The Tab to check.
     * @return True if the tab supports top edge to edge, false otherwise.
     */
    public static boolean tabSupportsTopEdgeToEdge(@Nullable Tab tab) {
        if (!isEdgeToEdgeRefactorEnabled() || tab == null) {
            return false;
        }

        if (tab.isNativePage()) {
            return isNativeTabDrawingToTopEdge(tab);
        }

        if (!isTopEdgeToEdgeEnabled()) {
            return false;
        }

        if (sAlwaysDrawWebEdgeToEdgeForTesting) {
            return true;
        }

        return Objects.equals(getViewportFit(tab), ViewportFit.COVER);
    }

    /**
     * Returns whether the given Tab supports drawing top edge to edge based on the given new
     * viewport-fit value.
     *
     * @param tab The Tab to check.
     * @param value The new viewport-fit value of the root frame.
     */
    static boolean tabSupportsTopEdgeToEdge(@Nullable Tab tab, @ViewportFit.EnumType int value) {
        if (!isEdgeToEdgeRefactorEnabled() || tab == null) {
            return false;
        }

        if (tab.isNativePage()) {
            return isNativeTabDrawingToTopEdge(tab);
        }

        if (!isTopEdgeToEdgeEnabled()) {
            return false;
        }

        if (sAlwaysDrawWebEdgeToEdgeForTesting) {
            return true;
        }

        return value == ViewportFit.COVER || value == ViewportFit.COVER_FORCED_BY_USER_AGENT;
    }

    /**
     * Returns whether the given Tab supports drawing top edge to edge with no top scalp.
     *
     * @param tab The Tab to check.
     * @return True if the tab supports drawing top edge to edge with no top scalp, false otherwise.
     */
    public static boolean tabShouldDrawFullTopEdgeToEdge(@Nullable Tab tab) {
        if (tab != null && tab.isNativePage()) {
            return isNativeTabDrawingToTopEdge(tab);
        }
        return false;
    }

    /**
     * Returns the {@link ViewportFit} value for the given Tab's web page, normalizing {@link
     * ViewportFit#COVER_FORCED_BY_USER_AGENT} to {@link ViewportFit#COVER}. Returns {@code null}
     * for null or destroyed tabs and native pages.
     *
     * @param tab The Tab to check.
     * @return The {@link ViewportFit} value of the web page, or {@code null} if the tab does not
     *     represent a live web page.
     */
    public static @ViewportFit.EnumType @Nullable Integer getViewportFit(@Nullable Tab tab) {
        if (tab == null || tab.isDestroyed() || tab.isNativePage()) {
            return null;
        }
        SafeAreaInsetsTracker safeAreaInsetsTracker =
                DisplayCutoutController.getSafeAreaInsetsTracker(tab);
        // Default to AUTO when no tracker exists yet: Blink does not emit viewportFitChanged on
        // initial AUTO loads, and DisplayCutoutTabHelper is lazily created on non-AUTO updates.
        if (safeAreaInsetsTracker == null) {
            return ViewportFit.AUTO;
        }
        @ViewportFit.EnumType int viewportFit = safeAreaInsetsTracker.getViewportFit();
        if (viewportFit == ViewportFit.COVER_FORCED_BY_USER_AGENT) {
            return ViewportFit.COVER;
        }
        return viewportFit;
    }

    /**
     * Returns whether the given tab is a regular (non-incognito) New Tab Page.
     *
     * @param tab The Tab to check.
     * @return True if the tab is non-incognito and has an NTP URL.
     */
    public static boolean isRegularNtp(@Nullable Tab tab) {
        return tab != null
                && !tab.isIncognito()
                && tab.getUrl() != null
                && UrlUtilities.isNtpUrl(tab.getUrl());
    }

    /**
     * Attaches a semi-transparent debug overlay to {@code view}'s foreground when {@link
     * UiSwitches#ENABLE_EDGE_TO_EDGE_DEBUG_LAYERS} is set.
     *
     * @param view The view to decorate.
     * @param color The ARGB fill color for the debug overlay.
     * @param widthFraction Fraction of {@code view}'s width to cover from the left edge (0..1].
     */
    public static void maybeAttachDebugForeground(
            View view, @ColorInt int color, float widthFraction) {
        if (!CommandLine.isInitialized()
                || !CommandLine.getInstance()
                        .hasSwitch(UiSwitches.ENABLE_EDGE_TO_EDGE_DEBUG_LAYERS)) {
            return;
        }
        view.setForeground(createDebugOverlayDrawable(color, widthFraction));
    }

    /** Creates a {@link Drawable} filling the left {@code widthFraction} of its bounds. */
    private static Drawable createDebugOverlayDrawable(@ColorInt int color, float widthFraction) {
        Paint paint = new Paint();
        paint.setColor(color);
        return new Drawable() {
            @Override
            public void draw(Canvas canvas) {
                Rect bounds = getBounds();
                canvas.drawRect(
                        bounds.left,
                        bounds.top,
                        bounds.left + bounds.width() * widthFraction,
                        bounds.bottom,
                        paint);
            }

            @Override
            public void setAlpha(int alpha) {}

            @Override
            public void setColorFilter(@Nullable ColorFilter colorFilter) {}

            @Override
            public int getOpacity() {
                return PixelFormat.TRANSLUCENT;
            }
        };
    }
}
