// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.base;

import org.chromium.base.MutableBooleanParamWithSafeDefault;
import org.chromium.base.MutableFlagWithSafeDefault;
import org.chromium.build.annotations.NullMarked;
import org.chromium.components.cached_flags.BooleanCachedFeatureParam;
import org.chromium.components.cached_flags.CachedFeatureParam;
import org.chromium.components.cached_flags.CachedFlag;
import org.chromium.components.cached_flags.IntCachedFeatureParam;
import org.chromium.components.cached_flags.StringCachedFeatureParam;

import java.util.List;

/** Helpers and state for features from {@link UiAndroidFeatures}. */
@NullMarked
public class UiAndroidFeatureList {
    private static MutableFlagWithSafeDefault newMutableFlagWithSafeDefault(
            String featureName, boolean defaultValue) {
        return UiAndroidFeatureMap.getInstance()
                .mutableFlagWithSafeDefault(featureName, defaultValue);
    }

    private static CachedFlag newCachedFlag(
            String featureName, boolean defaultValue, boolean defaultValueInTests) {
        return new CachedFlag(
                UiAndroidFeatureMap.getInstance(), featureName, defaultValue, defaultValueInTests);
    }

    public static final MutableFlagWithSafeDefault sRequireLeadingInTextViewWithLeading =
            newMutableFlagWithSafeDefault(
                    UiAndroidFeatures.REQUIRE_LEADING_IN_TEXT_VIEW_WITH_LEADING, false);

    public static final MutableFlagWithSafeDefault sAndroidUpdateDisplayForContext =
            newMutableFlagWithSafeDefault(
                    UiAndroidFeatures.ANDROID_UPDATE_DISPLAY_FOR_CONTEXT, true);

    public static final MutableFlagWithSafeDefault sBottomSheetRemeasureFix =
            newMutableFlagWithSafeDefault(UiAndroidFeatures.BOTTOM_SHEET_REMEASURE_FIX, true);

    public static final MutableFlagWithSafeDefault sCheckLocalNetworkPermissionRevokedCompat =
            newMutableFlagWithSafeDefault(
                    UiAndroidFeatures.CHECK_LOCAL_NETWORK_PERMISSION_REVOKED_COMPAT, true);

    public static final MutableFlagWithSafeDefault sClankStartupOptimizationsUiAndroid =
            newMutableFlagWithSafeDefault(
                    UiAndroidFeatures.CLANK_STARTUP_OPTIMIZATIONS_UI_ANDROID, false);

    public static final MutableFlagWithSafeDefault sDropDataProviderOwnershipCheck =
            newMutableFlagWithSafeDefault(
                    UiAndroidFeatures.DROP_DATA_PROVIDER_OWNERSHIP_CHECK, true);

    public static final MutableFlagWithSafeDefault sPointerLockMouseDensityCompensation =
            newMutableFlagWithSafeDefault(
                    UiAndroidFeatures.POINTER_LOCK_MOUSE_DENSITY_COMPENSATION, true);

    public static final MutableFlagWithSafeDefault sPointerLockMouseScaling =
            newMutableFlagWithSafeDefault(UiAndroidFeatures.POINTER_LOCK_MOUSE_SCALING, true);

    public static final CachedFlag sAndroidUseDisplayTopology =
            newCachedFlag(
                    UiAndroidFeatures.ANDROID_USE_DISPLAY_TOPOLOGY,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);

    public static final CachedFlag sConnectedDisplayDensityDebugLogs =
            newCachedFlag(
                    UiAndroidFeatures.CONNECTED_DISPLAY_DENSITY_DEBUG_LOGS,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ false);

    // A CachedFlag because InsetObserver may receive insets before native is initialized.
    public static final CachedFlag sAndroidPreserveStatusBarInsetsWhenUnfocused =
            newCachedFlag(
                    UiAndroidFeatures.ANDROID_PRESERVE_STATUS_BAR_INSETS_WHEN_UNFOCUSED,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);

    public static final CachedFlag sAndroidWindowOcclusion =
            newCachedFlag(
                    UiAndroidFeatures.ANDROID_WINDOW_OCCLUSION,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);

    // Whether to apply optimizations to the window when it is occluded. When false, occlusion
    // metrics will still be collected, but the actual behavior of the window remains unchanged.
    public static final BooleanCachedFeatureParam sAndroidWindowOcclusionOptimizations =
            new BooleanCachedFeatureParam(
                    UiAndroidFeatureMap.getInstance(),
                    UiAndroidFeatures.ANDROID_WINDOW_OCCLUSION,
                    "occlusion_optimizations",
                    true);

    public static final IntCachedFeatureParam sAndroidWindowOcclusionCalculateOcclusionRateLimitMs =
            new IntCachedFeatureParam(
                    UiAndroidFeatureMap.getInstance(),
                    UiAndroidFeatures.ANDROID_WINDOW_OCCLUSION,
                    "calculate_occlusion_rate_limit_ms",
                    100);

    public static final IntCachedFeatureParam
            sAndroidWindowOcclusionMinimumVisibilitySizeThreshold =
                    new IntCachedFeatureParam(
                            UiAndroidFeatureMap.getInstance(),
                            UiAndroidFeatures.ANDROID_WINDOW_OCCLUSION,
                            "minimum_visibility_size_threshold",
                            10);

    public static final StringCachedFeatureParam sAndroidWindowOcclusionTrackingMode =
            new StringCachedFeatureParam(
                    UiAndroidFeatureMap.getInstance(),
                    UiAndroidFeatures.ANDROID_WINDOW_OCCLUSION,
                    "tracking_mode",
                    "self_occlusion");

    public static final CachedFlag sBlockMouseEventsOnView =
            newCachedFlag(
                    UiAndroidFeatures.BLOCK_MOUSE_EVENTS_ON_VIEW,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);

    public static final CachedFlag sMaximumWindowForGestureNavDetection =
            newCachedFlag(
                    UiAndroidFeatures.MAXIMUM_WINDOW_FOR_GESTURE_NAV_DETECTION,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);

    public static final CachedFlag sRefactorMinWidthContextOverride =
            newCachedFlag(
                    UiAndroidFeatures.REFACTOR_MIN_WIDTH_CONTEXT_OVERRIDE,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);

    public static final CachedFlag sReportBottomOverscrolls =
            newCachedFlag(
                    UiAndroidFeatures.REPORT_BOTTOM_OVERSCROLLS,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);

    public static final MutableFlagWithSafeDefault sAndroidTouchpadOverscrollHistoryNavigation =
            // public static final CachedFlag sAndroidTouchpadOverscrollHistoryNavigation =
            // newCachedFlag(UiAndroidFeatures.ANDROID_TOUCHPAD_OVERSCROLL_HISTORY_NAVIGATION,
            newMutableFlagWithSafeDefault(
                    UiAndroidFeatures.ANDROID_TOUCHPAD_OVERSCROLL_HISTORY_NAVIGATION,
                    /* defaultValue= */ true);

    public static final MutableFlagWithSafeDefault sSupportKeyboard =
            newMutableFlagWithSafeDefault(
                    UiAndroidFeatures.SUPPORT_KEYBOARD, /* defaultValue= */ true);

    public static final MutableFlagWithSafeDefault sSubmenuTypeOverride =
            newMutableFlagWithSafeDefault(
                    UiAndroidFeatures.SUBMENU_TYPE_OVERRIDE, /* defaultValue= */ false);

    public static final MutableBooleanParamWithSafeDefault sSubmenuTypeOverrideForceDrilldown =
            sSubmenuTypeOverride.newBooleanParam("force_drilldown", false);

    public static final MutableFlagWithSafeDefault sAndroidUnifiedKeyboardShortcuts =
            newMutableFlagWithSafeDefault(
                    UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS,
                    /* defaultValue= */ false);

    public static final List<CachedFlag> sFlagsCachedUiAndroid =
            List.of(
                    sAndroidPreserveStatusBarInsetsWhenUnfocused,
                    sAndroidUseDisplayTopology,
                    sAndroidWindowOcclusion,
                    sConnectedDisplayDensityDebugLogs,
                    sRefactorMinWidthContextOverride,
                    sMaximumWindowForGestureNavDetection);

    public static final List<CachedFeatureParam<?>> sParamsCached =
            List.of(
                    // keep-sorted start
                    sAndroidWindowOcclusionCalculateOcclusionRateLimitMs,
                    sAndroidWindowOcclusionMinimumVisibilitySizeThreshold,
                    sAndroidWindowOcclusionOptimizations,
                    sAndroidWindowOcclusionTrackingMode
                    // keep-sorted end
                    );
}
