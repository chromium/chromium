// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browser_controls;

import android.content.Context;

import org.chromium.base.DeviceInfo;
import org.chromium.base.FeatureList;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.TriState;
import org.chromium.base.TriStateUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.display.DisplayUtil;

/** Static utilities related to browser controls interfaces. */
@NullMarked
public class BrowserControlsUtils {

    private static final String HISTOGRAM_AVAILABLE_WINDOW_HEIGHT =
            "Android.BrowserControls.AvailableWindowHeight";
    private static final String HISTOGRAM_PERCENTAGE_MAX_HEIGHT =
            "Android.BrowserControls.PercentageOfWindowUsedByBrowserControlsAtMaxHeight";
    private static final String HISTOGRAM_PERCENTAGE_MIN_HEIGHT =
            "Android.BrowserControls.PercentageOfWindowUsedByBrowserControlsAtMinHeight";

    private static @TriState int sSyncMinHeightWithTotalHeightForTesting;

    // Whether Controls in Browser is enabled, cached once native is initialized.
    private static @Nullable Boolean sIsBrowserPositioningControls;

    /**
     * Returns whether the browser positions the top and bottom browser controls itself instead of
     * the renderer moving them through OffsetTags. When true, only the content OffsetTag is
     * registered. True for Controls-in-Browser.
     */
    public static boolean isBrowserPositioningControls() {
        // Check test overrides first, so that they apply even after the value is cached.
        Boolean testValue =
                FeatureOverrides.getTestValueForFeature(ChromeFeatures.ControlsInBrowser.NAME);
        if (testValue != null) return testValue;
        if (sIsBrowserPositioningControls != null) return sIsBrowserPositioningControls;
        // TODO(peilinwang): Limit CIB to phones, excluding tablets and other large form factors
        // (desktop, automotive, XR, TV) and make sure the renderer's behavior is consistent.
        // Read from native rather than a CachedFlag so the browser always agrees with the renderer
        // and Viz, which read the same base::Feature. Until native is initialized (and in unit
        // tests, where it never is), ChromeFeatures returns the default in tests from the
        // fieldtrial testing config, which isn't cached.
        if (!FeatureList.isNativeInitialized() && !BuildConfig.IS_FOR_TEST) {
            // Production builds have no defaults in tests, so querying the flag before native is
            // initialized would call into native. Report disabled until native is ready.
            return false;
        }
        boolean enabled = ChromeFeatures.ControlsInBrowser.isEnabled();
        if (FeatureList.isNativeInitialized()) {
            sIsBrowserPositioningControls = enabled;
            ResettersForTesting.register(() -> sIsBrowserPositioningControls = null);
        }
        return enabled;
    }

    /**
     * Returns the height of the window in pixels based on the window's display and context
     * configuration screenHeightDp.
     *
     * @param context The Context to retrieve screen configuration from.
     * @param windowAndroid The WindowAndroid to retrieve the DisplayAndroid from.
     * @return The height of the window in pixels.
     */
    public static int getWindowHeight(Context context, WindowAndroid windowAndroid) {
        return DisplayUtil.dpToPx(
                windowAndroid.getDisplay(),
                context.getResources().getConfiguration().screenHeightDp);
    }

    /**
     * Calculates the percentage of the window's total height used by a controls height [0, 100].
     *
     * @param controlsHeight The height of the controls in pixels.
     * @param windowHeight The height of the window in pixels.
     * @return The percentage of the window height used, rounded and clamped to [0, 100].
     */
    public static int calculatePercentageOfWindowUsed(int controlsHeight, int windowHeight) {
        if (windowHeight <= 0 || controlsHeight < 0) return 0;
        return Math.min(100, Math.round(100.f * controlsHeight / windowHeight));
    }

    /**
     * Disallow top browser controls from scrolling off by setting min height equal to overall
     * height. This method checks the form factors internally.
     */
    // TODO(https://crbug.com/450970998): Move to TopControlsLockCoordinator after removing
    //  reference from BrowserControlsManager.
    public static boolean doSyncMinHeightWithTotalHeightV2(Context context) {
        if (sSyncMinHeightWithTotalHeightForTesting != TriState.NOT_SET) {
            return sSyncMinHeightWithTotalHeightForTesting == TriState.TRUE;
        }

        if (!ChromeFeatureList.sLockTopControlsOnLargeTabletsV2.isEnabled()) {
            return false;
        }

        return DeviceInfo.isDesktop()
                || DeviceFormFactor.isNonMultiDisplayContextOnLargeTablet(context);
    }

    /** Whether force adjusting top chrome height is allowed based on feature flags. */
    public static boolean isForceTopChromeHeightAdjustmentOnStartupEnabled(Context context) {
        // Note: the check for feature doSyncMinHeightWithTotalHeightV2 is not necessary once the
        // feature flag is launched. Once we are ready to cleanup the param
        // sLockTopControlsForceAdjustHeightOnStartup it's safe to assume this method to return
        // true always.
        return doSyncMinHeightWithTotalHeightV2(context)
                && ChromeFeatureList.sLockTopControlsForceAdjustHeightOnStartup.getValue();
    }

    /**
     * Returns whether Omnibox expansion is suppressed on same-origin navigations while scrolled
     * down ({@code hide_on_same_origin_nav} arm of {@link
     * ChromeFeatureList#CLANK_OMNIBOX_MINIMIZATION}).
     */
    public static boolean isHideOmniboxOnSameOriginNavEnabled() {
        return ChromeFeatureList.sClankOmniboxMinimization.isEnabled()
                && "hide_on_same_origin_nav"
                        .equals(ChromeFeatureList.sClankOmniboxMinimizationArm.getValue());
    }

    /**
     * Returns whether the compact Mini-Omnibox toolbar is enabled ({@code minimize_omnibox} arm of
     * {@link ChromeFeatureList#CLANK_OMNIBOX_MINIMIZATION}).
     */
    public static boolean isMinimizeOmniboxEnabled() {
        return ChromeFeatureList.sClankOmniboxMinimization.isEnabled()
                && "minimize_omnibox"
                        .equals(ChromeFeatureList.sClankOmniboxMinimizationArm.getValue());
    }

    /**
     * Returns the slow-load fallback reveal delay in ms when {@link
     * #isHideOmniboxOnSameOriginNavEnabled()} is true, or 0.
     */
    public static int getSameOriginOmniboxFallbackShowAfterMs() {
        if (!isHideOmniboxOnSameOriginNavEnabled()) return 0;
        return ChromeFeatureList.sClankOmniboxMinimizationFallbackShowAfterMs.getValue();
    }

    /**
     * Returns whether pull-to-refresh should be suppressed until the Omnibox is revealed when
     * {@link #isHideOmniboxOnSameOriginNavEnabled()} is true.
     */
    public static boolean shouldSuppressPullToRefreshOnOmniboxReveal() {
        return isHideOmniboxOnSameOriginNavEnabled()
                && ChromeFeatureList.sClankOmniboxMinimizationSuppressPullToRefreshReveal
                        .getValue();
    }

    /**
     * Returns the compact toolbar height in dp when {@link #isMinimizeOmniboxEnabled()} is true, or
     * 0 otherwise.
     */
    public static int getMiniOmniboxHeightDp() {
        if (!isMinimizeOmniboxEnabled()) return 0;
        return ChromeFeatureList.sClankOmniboxMinimizationMiniToolbarHeightDp.getValue();
    }

    /** Returns whether the top-controls hairline needs an extra offset to stay hidden. */
    public static boolean shouldContentOffsetHideTopControlsHairline(
            int contentOffset, int topControlsMinHeight, int topControlsHairlineHeight) {
        return contentOffset >= topControlsMinHeight
                && contentOffset <= topControlsMinHeight + topControlsHairlineHeight;
    }

    /**
     * @return True if the browser controls are completely off screen.
     */
    public static boolean areBrowserControlsOffScreen(BrowserControlsStateProvider stateProvider) {
        return stateProvider.getBrowserControlHiddenRatio() == 1.0f;
    }

    /**
     * Returns whether the scrollable browser controls holding the toolbar are fully scrolled off
     * screen. A non-scrollable min-height strip (e.g. top scalp, status indicator, or bottom chin)
     * can still be visible. Returns false when the toolbar cannot scroll ({@code height <=
     * minHeight}, e.g. locked top controls or a pinned bottom toolbar).
     */
    public static boolean isToolbarScrolledOffScreen(BrowserControlsStateProvider stateProvider) {
        @ControlsPosition int controlsPosition = stateProvider.getControlsPosition();
        if (controlsPosition == ControlsPosition.TOP) {
            int minHeight = stateProvider.getTopControlsMinHeight();
            int height = stateProvider.getTopControlsHeight();
            if (height <= minHeight) return false;
            // Scrollable layers rest with their bottom at the bottom of the visible min-height
            // strip (TopControlsStacker#calculateStackLayersOffsets). Use the smaller of the min
            // height and its animated offset, so that a partly visible toolbar never counts as off
            // screen. During height animations, the stacker can clamp layers lower than this, but
            // cc resets the min-height animation when a scroll begins.
            int visibleMinHeight =
                    Math.min(minHeight, stateProvider.getTopControlsMinHeightOffset());
            return stateProvider.getTopControlOffset() <= visibleMinHeight - height;
        }
        if (controlsPosition == ControlsPosition.BOTTOM) {
            int minHeight = stateProvider.getBottomControlsMinHeight();
            int height = stateProvider.getBottomControlsHeight();
            if (height <= minHeight) return false;
            // Scrollable layers sit above the visible min-height strip
            // (BottomControlsStacker#repositionLayers) and scroll off once offset reaches
            // height - visibleMinHeight. Relies on the BottomControlsStacker.STACK_ORDER invariant
            // that height > minHeight implies BOTTOM_TOOLBAR is scrollable.
            int visibleMinHeight =
                    Math.min(minHeight, stateProvider.getBottomControlsMinHeightOffset());
            return stateProvider.getBottomControlOffset() >= height - visibleMinHeight;
        }
        return false;
    }

    /**
     * @return True if the browser controls are currently completely visible.
     */
    public static boolean areBrowserControlsFullyVisible(
            BrowserControlsStateProvider stateProvider) {
        return stateProvider.getBrowserControlHiddenRatio() == 0.f;
    }

    /**
     * @return True if the top browser controls are completely off screen.
     */
    public static boolean areTopControlsOffScreen(BrowserControlsStateProvider stateProvider) {
        return stateProvider.getTopControlHiddenRatio() == 1.0f;
    }

    /**
     * @return True if the top browser controls are currently completely visible.
     */
    public static boolean areTopControlsFullyVisible(BrowserControlsStateProvider stateProvider) {
        return stateProvider.getTopControlHiddenRatio() == 0.f;
    }

    /**
     * @return True if the bottom browser controls are completely off screen.
     */
    public static boolean areBottomControlsOffScreen(BrowserControlsStateProvider stateProvider) {
        return stateProvider.getBottomControlHiddenRatio() == 1.0f;
    }

    /**
     * @return True if the bottom browser controls are currently completely visible.
     */
    public static boolean areBottomControlsFullyVisible(
            BrowserControlsStateProvider stateProvider) {
        return stateProvider.getBottomControlHiddenRatio() == 0.f;
    }

    /**
     * @return Whether the browser controls should be drawn as a texture.
     */
    public static boolean drawControlsAsTexture(BrowserControlsStateProvider stateProvider) {
        return stateProvider.getBrowserControlHiddenRatio() > 0;
    }

    /**
     * TODO(jinsukkim): Move this to CompositorViewHolder.
     *
     * @return {@code true} if browser controls shrink Blink view's size. Note that this is valid
     *     only when the browser controls are in idle state i.e. not scrolling or animating.
     */
    public static boolean controlsResizeView(BrowserControlsStateProvider stateProvider) {
        return stateProvider.getContentOffset() > stateProvider.getTopControlsMinHeight()
                || getBottomContentOffset(stateProvider)
                        > stateProvider.getBottomControlsMinHeight();
    }

    /**
     * @return The content offset from the bottom of the screen, or the visible height of the bottom
     *     controls, in px.
     */
    public static int getBottomContentOffset(BrowserControlsStateProvider stateProvider) {
        return stateProvider.getBottomControlsHeight() - stateProvider.getBottomControlOffset();
    }

    /**
     * @return Whether browser controls are currently idle, i.e. not scrolling or animating.
     */
    public static boolean areBrowserControlsIdle(BrowserControlsStateProvider provider) {
        return (provider.getContentOffset() == provider.getTopControlsMinHeight()
                        || provider.getContentOffset() == provider.getTopControlsHeight())
                && (BrowserControlsUtils.getBottomContentOffset(provider)
                                == provider.getBottomControlsMinHeight()
                        || BrowserControlsUtils.getBottomContentOffset(provider)
                                == provider.getBottomControlsHeight());
    }

    /**
     * Records metrics for combined top and bottom browser controls, including the available window
     * height in pixels and the percentage of the window's total height used by controls.
     */
    public static void recordCombinedControlsMetrics(
            BrowserControlsStateProvider stateProvider,
            Context context,
            WindowAndroid windowAndroid) {
        int windowHeight = getWindowHeight(context, windowAndroid);
        int totalHeight =
                stateProvider.getTopControlsHeight() + stateProvider.getBottomControlsHeight();
        int minHeight =
                stateProvider.getTopControlsMinHeight()
                        + stateProvider.getBottomControlsMinHeight();
        if (windowHeight <= 0 || totalHeight < 0 || minHeight < 0) return;

        RecordHistogram.recordCustomCountHistogram(
                HISTOGRAM_AVAILABLE_WINDOW_HEIGHT,
                windowHeight,
                /* min= */ 100,
                /* max= */ 10000,
                /* numBuckets= */ 50);
        RecordHistogram.recordPercentageHistogram(
                HISTOGRAM_PERCENTAGE_MAX_HEIGHT,
                calculatePercentageOfWindowUsed(totalHeight, windowHeight));
        RecordHistogram.recordPercentageHistogram(
                HISTOGRAM_PERCENTAGE_MIN_HEIGHT,
                calculatePercentageOfWindowUsed(minHeight, windowHeight));
    }

    public static void setsSyncMinHeightWithTotalHeightForTesting(boolean override) {
        sSyncMinHeightWithTotalHeightForTesting = TriStateUtils.from(override);
        ResettersForTesting.register(
                () -> sSyncMinHeightWithTotalHeightForTesting = TriState.NOT_SET);
    }
}
