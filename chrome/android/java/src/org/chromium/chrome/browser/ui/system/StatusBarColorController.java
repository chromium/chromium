// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.system;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.os.Build;
import android.view.Window;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;
import androidx.core.content.ContextCompat;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.DestroyObserver;
import org.chromium.chrome.browser.lifecycle.TopResumedActivityChangedObserver;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager.HomepageStateListener;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.BackgroundImageInfo;
import org.chromium.chrome.browser.omnibox.UrlFocusChangeListener;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsDropdownScrollListener;
import org.chromium.chrome.browser.status_indicator.StatusIndicatorCoordinator;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.chrome.browser.theme.ThemeUtils;
import org.chromium.chrome.browser.theme.TopUiThemeColorProvider;
import org.chromium.chrome.browser.toolbar.top.TopToolbarCoordinator;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.browser.ui.desktop_windowing.AppHeaderUtils;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils;
import org.chromium.chrome.browser.ui.theme.ChromeSemanticColorUtils;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.widget.scrim.ScrimProperties;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSupplier;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSystemBarColorHelper;
import org.chromium.ui.edge_to_edge.StatusBarColorUtils;
import org.chromium.ui.util.ColorUtils;

/**
 * Maintains the status bar color for a {@link Window}.
 *
 * <p>TODO(crbug.com/40915553): Prevent initialization of StatusBarColorController for automotive.
 */
@NullMarked
public class StatusBarColorController
        implements DestroyObserver,
                StatusIndicatorCoordinator.StatusIndicatorObserver,
                UrlFocusChangeListener,
                OmniboxSuggestionsDropdownScrollListener,
                TopToolbarCoordinator.ToolbarColorObserver,
                TopResumedActivityChangedObserver {
    public static final @ColorInt int UNDEFINED_STATUS_BAR_COLOR = Color.TRANSPARENT;
    public static final @ColorInt int DEFAULT_STATUS_BAR_COLOR = Color.argb(0x01, 0, 0, 0);

    /** Provides the base status bar color. */
    public interface StatusBarColorProvider {
        /**
         * @return The base status bar color to override default colors used in the {@link
         *     StatusBarColorController}. If this returns {@link #DEFAULT_STATUS_BAR_COLOR}, {@link
         *     StatusBarColorController} will use the default status bar color. If this returns a
         *     color other than {@link #UNDEFINED_STATUS_BAR_COLOR} and {@link
         *     #DEFAULT_STATUS_BAR_COLOR}, the {@link StatusBarColorController} will always use the
         *     color provided by this method to adjust the status bar color. This color may be used
         *     as-is or adjusted due to a scrim overlay.
         */
        @ColorInt
        int getBaseStatusBarColor(@Nullable Tab tab);
    }

    private final Window mWindow;
    private final boolean mIsTablet;
    private final Activity mActivity;
    private @Nullable LayoutStateProvider mLayoutStateProvider;
    private final StatusBarColorProvider mStatusBarColorProvider;
    private final ActivityTabProvider.ActivityTabTabObserver mStatusBarColorTabObserver;
    private final Callback<TabModel> mCurrentTabModelObserver;
    private final TopUiThemeColorProvider mTopUiThemeColor;
    private final EdgeToEdgeSystemBarColorHelper mEdgeToEdgeSystemBarColorHelper;
    private final BrowserControlsStateProvider mBrowserControlsStateProvider;
    private final MonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeControllerSupplier;
    private final EdgeToEdgeSupplier.ChangeObserver mEdgeToEdgeChangeObserver =
            (bottomInset, isDrawingToEdge, isPageOptInToEdge) -> {
                if (shouldUpdateForScrolledOffPageBackground()) {
                    updateStatusBarColor();
                }
            };
    private final @ColorInt int mStandardDefaultThemeColor;
    private final @ColorInt int mIncognitoDefaultThemeColor;
    private final @ColorInt int mActiveOmniboxDefaultColor;
    private final @ColorInt int mIncognitoActiveOmniboxColor;
    private final @ColorInt int mStandardScrolledOmniboxColor;
    private final @ColorInt int mIncognitoScrolledOmniboxColor;
    private final @ColorInt int mDefaultBackgroundColorForNtp;
    private final NonNullObservableSupplier<Integer> mOverviewColorSupplier;
    private final Callback<Integer> mOverviewColorObserver = ignored -> updateStatusBarColor();
    private final @Nullable DesktopWindowStateManager mDesktopWindowStateManager;
    private boolean mToolbarColorChanged;
    private @ColorInt int mToolbarColor;
    private @ColorInt int mBackgroundColorForNtp;

    // A flag to force using a light status bar icon color for NTP. When a customized background
    // image is set for NTP, a light status bar icon color is used. However, when NTP is scrolling
    // up and the toolbar is expanding, the status bar icon will be changed to dark, i.e, the same
    // color of the location bar icons.
    private boolean mForceLightIconColorForNtp;

    private @Nullable TabModelSelector mTabModelSelector;
    private CallbackController mCallbackController = new CallbackController();
    private @Nullable Tab mCurrentTab;
    private @Nullable EdgeToEdgeController mEdgeToEdgeController;
    private @Nullable Callback<EdgeToEdgeController> mEdgeToEdgeControllerCallback;
    private boolean mAreTopControlsScrolledOff;
    private boolean mIsUsingScrolledOffPageBackground;
    private boolean mIsIncognitoBranded;
    private boolean mIsOmniboxFocused;
    private boolean mAreSuggestionsScrolled;

    private @ColorInt int mScrimColor = Color.TRANSPARENT;

    private boolean mShouldUpdateStatusBarColorForNtp;
    private @ColorInt int mStatusIndicatorColor;
    private @ColorInt int mStatusBarColorWithoutStatusIndicator;

    // Tab strip transition states.
    private boolean mTabStripHiddenOnTablet;
    private @ColorInt int mTabStripTransitionOverlayColor = Color.TRANSPARENT;
    private float mTabStripTransitionOverlayAlpha;
    private boolean mAllowToolbarColorOnTablets;

    // Desktop window states.
    private boolean mIsTopResumedActivity;

    private @Nullable HomepageStateListener mHomepageStateListener;

    private final BrowserControlsStateProvider.Observer mBrowserControlsObserver =
            new BrowserControlsStateProvider.Observer() {
                @Override
                public void onControlsOffsetChanged(
                        int topOffset,
                        int topControlsMinHeightOffset,
                        boolean topControlsMinHeightChanged,
                        int bottomOffset,
                        int bottomControlsMinHeightOffset,
                        boolean bottomControlsMinHeightChanged,
                        boolean requestNewFrame,
                        boolean isVisibilityForced) {
                    maybeUpdateStatusBarColorForTopControlsScroll();
                }

                @Override
                public void onTopControlsHeightChanged(
                        int topControlsHeight, int topControlsMinHeight) {
                    maybeUpdateStatusBarColorForTopControlsScroll();
                }

                @Override
                public void onControlsPositionChanged(@ControlsPosition int controlsPosition) {
                    maybeUpdateStatusBarColorForTopControlsScroll();
                }
            };

    private final LayoutStateObserver mLayoutStateObserver =
            new LayoutStateObserver() {
                @Override
                public void onStartedShowing(@LayoutType int layoutType) {
                    if (shouldUpdateForScrolledOffPageBackground()) {
                        updateStatusBarColor();
                    }
                }

                @Override
                public void onFinishedHiding(@LayoutType int layoutType) {
                    if (layoutType != LayoutType.HUB) {
                        return;
                    }
                    updateStatusBarColor();
                }
            };

    /**
     * Constructs a StatusBarColorController.
     *
     * @param activity The Activity.
     * @param isTablet Whether the current context is on a tablet.
     * @param statusBarColorProvider An implementation of {@link StatusBarColorProvider}.
     * @param layoutManagerSupplier Supplies the layout manager.
     * @param activityLifecycleDispatcher Allows observation of the activity lifecycle.
     * @param tabProvider The {@link ActivityTabProvider} to get current tab of the activity.
     * @param topUiThemeColorProvider The {@link ThemeColorProvider} for top UI.
     * @param edgeToEdgeSystemBarColorHelper Draws status bar color for Edge to Edge.
     * @param desktopWindowStateManager Instance to retrieve desktop window information.
     * @param overviewColorSupplier Notifies when the overview color changes.
     * @param browserControlsStateProvider Provides the state of the browser controls.
     * @param edgeToEdgeControllerSupplier Supplies the {@link EdgeToEdgeController}.
     */
    public StatusBarColorController(
            Activity activity,
            boolean isTablet,
            StatusBarColorProvider statusBarColorProvider,
            MonotonicObservableSupplier<LayoutManager> layoutManagerSupplier,
            ActivityLifecycleDispatcher activityLifecycleDispatcher,
            ActivityTabProvider tabProvider,
            TopUiThemeColorProvider topUiThemeColorProvider,
            EdgeToEdgeSystemBarColorHelper edgeToEdgeSystemBarColorHelper,
            @Nullable DesktopWindowStateManager desktopWindowStateManager,
            NonNullObservableSupplier<Integer> overviewColorSupplier,
            BrowserControlsStateProvider browserControlsStateProvider,
            MonotonicObservableSupplier<EdgeToEdgeController> edgeToEdgeControllerSupplier) {
        mActivity = activity;
        mWindow = activity.getWindow();
        mIsTablet = isTablet;
        mStatusBarColorProvider = statusBarColorProvider;
        mAllowToolbarColorOnTablets = false;
        mOverviewColorSupplier = overviewColorSupplier;
        mBrowserControlsStateProvider = browserControlsStateProvider;
        mEdgeToEdgeControllerSupplier = edgeToEdgeControllerSupplier;

        mStandardDefaultThemeColor =
                ChromeColors.getDefaultThemeColor(activity, /* isIncognito= */ false);
        mIncognitoDefaultThemeColor =
                ChromeColors.getDefaultThemeColor(activity, /* isIncognito= */ true);

        mDefaultBackgroundColorForNtp =
                ChromeSemanticColorUtils.getHomeSurfaceBackgroundColor(activity);
        mBackgroundColorForNtp = mDefaultBackgroundColorForNtp;
        mStatusIndicatorColor = UNDEFINED_STATUS_BAR_COLOR;

        // TODO(b/41494931): Share code with LocationBarCoordinator's constructor.
        mActiveOmniboxDefaultColor =
                ContextCompat.getColor(activity, R.color.omnibox_suggestion_dropdown_bg);

        mIncognitoActiveOmniboxColor = activity.getColor(R.color.omnibox_dropdown_bg_incognito);
        // TODO(b/41494931): Share code with ToolbarPhone#getToolbarDefaultColor().
        mStandardScrolledOmniboxColor =
                ContextCompat.getColor(activity, R.color.toolbar_text_box_bg_color);
        mIncognitoScrolledOmniboxColor = activity.getColor(R.color.omnibox_scrolled_bg_incognito);

        mStatusBarColorTabObserver =
                new ActivityTabProvider.ActivityTabTabObserver(tabProvider) {
                    @Override
                    public void onShown(Tab tab, @TabSelectionType int type) {
                        updateStatusBarColor();
                    }

                    @Override
                    public void onDidChangeThemeColor(Tab tab, @ColorInt int color) {
                        updateStatusBarColor();
                    }

                    @Override
                    public void onBackgroundColorChanged(Tab tab, @ColorInt int color) {
                        if (mIsUsingScrolledOffPageBackground) {
                            updateStatusBarColor();
                        }
                    }

                    @Override
                    public void onSSLStateUpdated(Tab tab) {
                        updateStatusBarColor();
                    }

                    @Override
                    public void onContentChanged(Tab tab) {
                        final boolean newShouldUpdateStatusBarColorForNtp = isStandardNtp();
                        // Also update the status bar color if the content was previously an NTP,
                        // because an NTP can use a different status bar color than the default
                        // theme color. In this case, the theme color might not change, and thus
                        // #onDidChangeThemeColor
                        // might not get called.
                        if (mShouldUpdateStatusBarColorForNtp
                                || newShouldUpdateStatusBarColorForNtp
                                || shouldUpdateForScrolledOffPageBackground()) {
                            updateStatusBarColor();
                        }
                        mShouldUpdateStatusBarColorForNtp = newShouldUpdateStatusBarColorForNtp;
                    }

                    @Override
                    public void onActivityAttachmentChanged(
                            Tab tab, @Nullable WindowAndroid window) {
                        // Stop referring to the Tab once detached from an activity. Will be
                        // restored by |onObservingDifferentTab|.
                        if (window == null) mCurrentTab = null;
                    }

                    @Override
                    public void onDestroyed(Tab tab) {
                        // Make sure that #mCurrentTab is cleared because #onObservingDifferentTab()
                        // might not be notified early enough when
                        // #onUrlExpansionPercentageChanged() is
                        // called.
                        mCurrentTab = null;
                        mShouldUpdateStatusBarColorForNtp = false;
                    }

                    @Override
                    protected void onObservingDifferentTab(@Nullable Tab tab) {
                        mCurrentTab = tab;
                        mShouldUpdateStatusBarColorForNtp = isStandardNtp();

                        // |tab == null| means we're switching tabs - by the tab switcher or by
                        // swiping on the omnibox. These cases are dealt with differently,
                        // elsewhere.
                        if (tab == null) return;
                        updateStatusBarColor();
                    }
                };

        mCurrentTabModelObserver =
                (tabModel) -> {
                    mIsIncognitoBranded = tabModel.isIncognitoBranded();
                    // When opening a new Incognito Tab from a normal Tab (or vice versa), the
                    // status bar color is updated. However, this update is triggered after the
                    // animation, so we update here for the duration of the new Tab animation.
                    // See https://crbug.com/41433194.
                    updateStatusBarColor();
                };

        if (layoutManagerSupplier != null) {
            layoutManagerSupplier.addSyncObserverAndPostIfNonNull(
                    mCallbackController.makeCancelable(
                            layoutManager -> {
                                assert layoutManager != null;
                                if (mLayoutStateProvider != null) {
                                    mLayoutStateProvider.removeObserver(mLayoutStateObserver);
                                }
                                mLayoutStateProvider = layoutManager;
                                mLayoutStateProvider.addObserver(mLayoutStateObserver);
                            }));
        }

        activityLifecycleDispatcher.register(this);
        mTopUiThemeColor = topUiThemeColorProvider;
        mToolbarColorChanged = false;
        mEdgeToEdgeSystemBarColorHelper = edgeToEdgeSystemBarColorHelper;
        mDesktopWindowStateManager = desktopWindowStateManager;
        if (mDesktopWindowStateManager != null) {
            mIsTopResumedActivity = !mDesktopWindowStateManager.isInUnfocusedDesktopWindow();
        }
        if (EdgeToEdgeUtils.isTopEdgeToEdgeEnabled()) {
            mEdgeToEdgeControllerCallback =
                    mCallbackController.makeCancelable(
                            (EdgeToEdgeController controller) -> {
                                if (mEdgeToEdgeController != null) {
                                    mEdgeToEdgeController.unregisterObserver(
                                            mEdgeToEdgeChangeObserver);
                                }
                                mEdgeToEdgeController = controller;
                                mEdgeToEdgeController.registerObserver(mEdgeToEdgeChangeObserver);
                                if (shouldUpdateForScrolledOffPageBackground()) {
                                    updateStatusBarColor();
                                }
                            });
            mEdgeToEdgeControllerSupplier.addSyncObserverAndPostIfNonNull(
                    mEdgeToEdgeControllerCallback);
            mAreTopControlsScrolledOff = areTopControlsScrolledOff();
            mBrowserControlsStateProvider.addObserver(mBrowserControlsObserver);
        }
        mOverviewColorSupplier.addSyncObserverAndPostIfNonNull(mOverviewColorObserver);
    }

    /**
     * Initializes to support customized NTP's background color if supportEdgeToEdge is true.
     *
     * @param supportEdgeToEdgeOnTop Whether to support making NTPs edge-to-edge.
     */
    public void maybeInitializeForCustomizedNtp(boolean supportEdgeToEdgeOnTop) {
        if (!supportEdgeToEdgeOnTop) return;

        var ntpCustomizationConfigManager = NtpCustomizationConfigManager.getInstance();
        mBackgroundColorForNtp = ntpCustomizationConfigManager.getBackgroundColor(mActivity);

        mHomepageStateListener =
                new HomepageStateListener() {
                    @Override
                    public void onBackgroundColorChanged(
                            @Nullable NtpThemeColorInfo ntpThemeColorInfo,
                            boolean fromInitialization,
                            @NtpBackgroundType int oldType,
                            @NtpBackgroundType int newType) {
                        updateBackgroundColorForNtp(
                                ntpCustomizationConfigManager.getBackgroundColor(mActivity));
                    }

                    @Override
                    public void onBackgroundImageChanged(
                            Bitmap originalBitmap,
                            BackgroundImageInfo backgroundImageInfo,
                            boolean fromInitialization,
                            @NtpBackgroundType int oldType,
                            @NtpBackgroundType int newType) {
                        updateForceLightIconColorForNtp();
                    }

                    @Override
                    public void onBackgroundReset(@NtpBackgroundType int oldType) {
                        updateBackgroundColorForNtp(mDefaultBackgroundColorForNtp);
                    }
                };
        ntpCustomizationConfigManager.addListener(mHomepageStateListener, /* skipNotify= */ false);
    }

    /** Called when the background image of the NTP has changed. */
    @VisibleForTesting
    public void updateForceLightIconColorForNtp() {
        if (mForceLightIconColorForNtp) return;

        mForceLightIconColorForNtp = true;
        updateStatusBarColor();
    }

    /** Called when the background color of the NTP has changed or reset. */
    private void updateBackgroundColorForNtp(@ColorInt int backgroundColor) {
        if (mBackgroundColorForNtp == backgroundColor) return;

        mBackgroundColorForNtp = backgroundColor;
        updateStatusBarColor();
    }

    // DestroyObserver implementation.
    @Override
    @SuppressWarnings("NullAway")
    public void onDestroy() {
        mStatusBarColorTabObserver.destroy();
        if (mLayoutStateProvider != null) {
            mLayoutStateProvider.removeObserver(mLayoutStateObserver);
        }
        if (mTabModelSelector != null) {
            mTabModelSelector.getCurrentTabModelSupplier().removeObserver(mCurrentTabModelObserver);
        }
        if (mCallbackController != null) {
            mCallbackController.destroy();
            mCallbackController = null;
        }
        if (mEdgeToEdgeControllerCallback != null) {
            mBrowserControlsStateProvider.removeObserver(mBrowserControlsObserver);
            if (mEdgeToEdgeController != null) {
                mEdgeToEdgeController.unregisterObserver(mEdgeToEdgeChangeObserver);
                mEdgeToEdgeController = null;
            }
            mEdgeToEdgeControllerSupplier.removeObserver(mEdgeToEdgeControllerCallback);
            mEdgeToEdgeControllerCallback = null;
        }
        mOverviewColorSupplier.removeObserver(mOverviewColorObserver);
        if (mHomepageStateListener != null) {
            NtpCustomizationConfigManager.getInstance().removeListener(mHomepageStateListener);
        }
    }

    // TopResumedActivityChangedObserver implementation.
    @Override
    public void onTopResumedActivityChanged(boolean isTopResumedActivity) {
        if (!mIsTablet || !AppHeaderUtils.isAppInDesktopWindow(mDesktopWindowStateManager)) return;
        mIsTopResumedActivity = isTopResumedActivity;
        updateStatusBarColor();
    }

    // TopToolbarCoordinator.ToolbarColorObserver implementation.
    @Override
    public void onToolbarColorChanged(@ColorInt int color) {
        // Status bar color on tablets could change when the tab strip transition is enabled,
        // where it might be required for the status bar color to match the toolbar color when the
        // tab strip is hidden.
        if (mIsTablet && !mAllowToolbarColorOnTablets) return;

        // Set mToolbarColorChanged to true as an extra check to prevent rendering status bar with
        // default color if toolbar never changes, for example, in dark mode.
        mToolbarColorChanged = true;
        mToolbarColor = color;
        updateStatusBarColor();
    }

    @Override
    public void onToolbarExpandingOnNtp(boolean isToolbarExpanding) {
        if (isToolbarExpanding) {
            mForceLightIconColorForNtp = false;
        } else {
            mForceLightIconColorForNtp = true;
        }
        updateStatusBarColor();
    }

    // StatusIndicatorCoordinator.StatusIndicatorObserver implementation.
    @Override
    public void onStatusIndicatorColorChanged(@ColorInt int newColor) {
        mStatusIndicatorColor = newColor;
        updateStatusBarColor();
    }

    @Override
    public void onUrlFocusChange(boolean hasFocus) {
        mIsOmniboxFocused = hasFocus;
        updateStatusBarColor();
    }

    @Override
    public void onSuggestionDropdownScroll() {
        mAreSuggestionsScrolled = true;
        updateStatusBarColor();
    }

    @Override
    public void onSuggestionDropdownOverscrolledToTop() {
        mAreSuggestionsScrolled = false;
        updateStatusBarColor();
    }

    /**
     * Update the scrim color on the status bar.
     *
     * @param scrimColor The scrim color int.
     */
    public void onScrimColorChanged(@ColorInt int scrimColor) {
        mScrimColor = scrimColor;
        updateStatusBarColor();
    }

    /**
     * @return The current scrim color for the status bar.
     */
    public @ColorInt int getScrimColorForTesting() {
        return mScrimColor;
    }

    /**
     * Add the tab strip transition scrim overlay on the status bar during a tab strip transition.
     * Note that unlike setting a scrim color, this method does not respect {@link
     * ScrimProperties#INVALID_COLOR}. Do not use that constant when calling this method. This value
     * means full transparency to this method, and thus {@link Color#TRANSPARENT} is more correct.
     *
     * @param overlayColor The overlay color.
     * @param overlayAlpha The alpha that |overlayColor| should have on the status bar color.
     */
    public void setTabStripColorOverlay(@ColorInt int overlayColor, float overlayAlpha) {
        assert mIsTablet;
        if (!mAllowToolbarColorOnTablets) return;
        mTabStripTransitionOverlayColor = overlayColor;
        mTabStripTransitionOverlayAlpha = overlayAlpha;
        updateStatusBarColor();
    }

    /**
     * @param tabModelSelector The {@link TabModelSelector} to check whether incognito model is
     *     selected.
     */
    public void setTabModelSelector(TabModelSelector tabModelSelector) {
        assert mTabModelSelector == null : "mTabModelSelector should only be set once.";
        mTabModelSelector = tabModelSelector;
        if (mTabModelSelector != null) {
            mTabModelSelector
                    .getCurrentTabModelSupplier()
                    .addSyncObserverAndPostIfNonNull(mCurrentTabModelObserver);
            mIsIncognitoBranded = mTabModelSelector.isIncognitoBrandedModelSelected();
            updateStatusBarColor();
        }
    }

    /** Calculate and update the status bar's color. */
    public void updateStatusBarColor() {
        @ColorInt int unscrimmedColor = calculateUnscrimmedStatusBarColor();
        @ColorInt int scrimmedColor = applyCurrentScrimToColor(unscrimmedColor);
        boolean topScalpEnabled = isTopScalpEnabled();
        // When the top scalp draws the status bar area, the scrim view already draws over the
        // scalp, so pass the unscrimmed color to avoid darkening it twice, while still computing
        // status bar icon contrast from the scrimmed color.
        @ColorInt int statusBarColor = topScalpEnabled ? unscrimmedColor : scrimmedColor;
        mIsUsingScrolledOffPageBackground = shouldUseScrolledOffPageBackground(topScalpEnabled);
        @ColorInt
        int iconContrastColor =
                mIsUsingScrolledOffPageBackground
                        ? getScrolledOffPageIconContrastColor()
                        : statusBarColor;
        boolean forceLightIconColor = shouldForceLightIconColor(topScalpEnabled, scrimmedColor);

        // TaskDescription.Builder#setBackgroundColor is only supported on Android T+ (where 0 /
        // Color.TRANSPARENT means no custom Recents background color is set).
        @ColorInt int backgroundColor = Color.TRANSPARENT;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            @ColorInt
            int tabStripColor =
                    TabUiThemeUtil.getTabStripBackgroundColor(
                            mWindow.getContext(),
                            mIsIncognitoBranded,
                            AppHeaderUtils.isAppInDesktopWindow(mDesktopWindowStateManager),
                            mIsTopResumedActivity);

            backgroundColor = ColorUtils.getOpaqueColor(tabStripColor);
        }
        StatusBarColorUtils.setStatusBarColor(
                mEdgeToEdgeSystemBarColorHelper,
                mActivity,
                statusBarColor,
                iconContrastColor,
                forceLightIconColor,
                backgroundColor);
    }

    private boolean isTopScalpEnabled() {
        return EdgeToEdgeUtils.isTopEdgeToEdgeEnabled()
                && EdgeToEdgeUtils.isEdgelessTopInsetSupported(mActivity);
    }

    /**
     * Returns whether status bar icons should be forced to light.
     *
     * <p>When {@code mIsUsingScrolledOffPageBackground} is true, {@link
     * #getScrolledOffPageIconContrastColor()} already incorporates {@code mScrimColor}, so icon
     * contrast is derived directly from that color instead of forcing light icons for the top scalp
     * scrim.
     */
    private boolean shouldForceLightIconColor(
            boolean isTopScalpEnabled, @ColorInt int scrimmedColor) {
        boolean forceLightIconsForNtp =
                mForceLightIconColorForNtp && isStandardNtp() && !mIsOmniboxFocused;
        boolean forceLightIconsForTopScalpScrim =
                !mIsUsingScrolledOffPageBackground
                        && isTopScalpEnabled
                        && Color.alpha(mScrimColor) != 0
                        && ColorUtils.shouldUseLightForegroundOnBackground(scrimmedColor);
        return forceLightIconsForNtp || forceLightIconsForTopScalpScrim;
    }

    private boolean shouldUpdateForScrolledOffPageBackground() {
        return mIsUsingScrolledOffPageBackground
                || shouldUseScrolledOffPageBackground(isTopScalpEnabled());
    }

    private void maybeUpdateStatusBarColorForTopControlsScroll() {
        boolean isScrolledOff = areTopControlsScrolledOff();
        if (mAreTopControlsScrolledOff == isScrolledOff) return;
        mAreTopControlsScrolledOff = isScrolledOff;
        if (shouldUpdateForScrolledOffPageBackground()) {
            updateStatusBarColor();
        }
    }

    private boolean areTopControlsScrolledOff() {
        int topControlsHeight = mBrowserControlsStateProvider.getTopControlsHeight();
        return topControlsHeight > 0
                && mBrowserControlsStateProvider.getTopControlsMinHeight() == 0
                && mBrowserControlsStateProvider.getTopControlOffset() <= -topControlsHeight;
    }

    /**
     * Returns whether status bar icon contrast should follow the exposed web page background
     * instead of the top scalp color because top browser controls and the scrollable top scalp are
     * scrolled completely off-screen.
     */
    private boolean shouldUseScrolledOffPageBackground(boolean isTopScalpEnabled) {
        if (!isTopScalpEnabled || mIsOmniboxFocused || !areTopControlsScrolledOff()) {
            return false;
        }
        if (mEdgeToEdgeController == null
                || !mEdgeToEdgeController.isDrawingToTopEdge()
                || mEdgeToEdgeController.tabShouldDrawFullTopEdgeToEdge()) {
            return false;
        }
        if (mCurrentTab == null
                || mCurrentTab.isDestroyed()
                || mCurrentTab.isNativePage()
                || !mCurrentTab.isTabInBrowser()) {
            return false;
        }
        if (mStatusIndicatorColor != UNDEFINED_STATUS_BAR_COLOR
                || mStatusBarColorProvider.getBaseStatusBarColor(mCurrentTab)
                        != UNDEFINED_STATUS_BAR_COLOR
                || Color.alpha(mOverviewColorSupplier.get()) > 0) {
            return false;
        }
        return mLayoutStateProvider == null
                || mLayoutStateProvider.getActiveLayoutType() == LayoutType.BROWSING;
    }

    /**
     * Returns the scrimmed opaque background color of the current tab for status bar icon contrast
     * when {@link #shouldUseScrolledOffPageBackground(boolean)} is true.
     */
    private @ColorInt int getScrolledOffPageIconContrastColor() {
        assumeNonNull(mCurrentTab);
        return applyCurrentScrimToColor(
                ColorUtils.getOpaqueColor(ThemeUtils.getBackgroundColor(mCurrentTab)));
    }

    /**
     * Set whether the tab strip is hidden or visible on a tablet. This state will be used to
     * determine the base status bar color on a tablet.
     *
     * @param tabStripHiddenOnTablet Whether the tab strip is hidden or visible on a tablet.
     */
    public void setTabStripHiddenOnTablet(boolean tabStripHiddenOnTablet) {
        assert mIsTablet;
        if (!mAllowToolbarColorOnTablets) return;
        mTabStripHiddenOnTablet = tabStripHiddenOnTablet;
    }

    /**
     * @return The status bar color without the status indicator's color taken into consideration.
     *     However, scrimming isn't included since it's managed completely by this class.
     */
    public @ColorInt int getStatusBarColorWithoutStatusIndicator() {
        return mStatusBarColorWithoutStatusIndicator;
    }

    @VisibleForTesting
    @ColorInt
    int calculateFinalStatusBarColor() {
        return applyCurrentScrimToColor(calculateUnscrimmedStatusBarColor());
    }

    private @ColorInt int calculateUnscrimmedStatusBarColor() {
        mStatusBarColorWithoutStatusIndicator = calculateBaseStatusBarColor();
        @ColorInt
        int statusBarColor = applyStatusBarIndicatorColor(mStatusBarColorWithoutStatusIndicator);
        statusBarColor = applyTabStripOverlay(statusBarColor);
        statusBarColor = ColorUtils.overlayColor(statusBarColor, mOverviewColorSupplier.get());
        return statusBarColor;
    }

    private @ColorInt int calculateBaseStatusBarColor() {
        // Return overridden status bar color from StatusBarColorProvider if specified.
        @ColorInt
        int baseStatusBarColor = mStatusBarColorProvider.getBaseStatusBarColor(mCurrentTab);
        if (baseStatusBarColor == DEFAULT_STATUS_BAR_COLOR) {
            return calculateDefaultStatusBarColor();
        }
        if (baseStatusBarColor != UNDEFINED_STATUS_BAR_COLOR) {
            return baseStatusBarColor;
        }

        if (mIsTablet) {
            return mTabStripHiddenOnTablet
                    ? mToolbarColor
                    : TabUiThemeUtil.getTabStripBackgroundColor(
                            mWindow.getContext(),
                            mIsIncognitoBranded,
                            AppHeaderUtils.isAppInDesktopWindow(mDesktopWindowStateManager),
                            mIsTopResumedActivity);
        }

        // When Omnibox gains focus, we want to clear the status bar theme color.
        // The theme should be restored when Omnibox focus clears.
        if (mIsOmniboxFocused) {
            // If the flag is enabled, we will use the toolbar color.
            if (mToolbarColorChanged && !isBottomBarEnabledAndBottomControls()) {
                return mToolbarColor;
            }
            return calculateDefaultStatusBarColor();
        }

        // Return New Tab Page background color in New Tab Page.
        if (isStandardNtp()) {
            return mBackgroundColorForNtp;
        }

        // Return status bar color to match the toolbar.
        // If the flag is enabled, we will use the toolbar color.
        if (mToolbarColorChanged && !isBottomBarEnabledAndBottomControls()) return mToolbarColor;
        return mTopUiThemeColor.getThemeColorOrFallback(
                mCurrentTab, calculateDefaultStatusBarColor());
    }

    /** Calculates the default status bar color based on the incognito state. */
    private @ColorInt int calculateDefaultStatusBarColor() {
        if (!mIsOmniboxFocused) {
            return mIsIncognitoBranded ? mIncognitoDefaultThemeColor : mStandardDefaultThemeColor;
        }

        if (mAreSuggestionsScrolled) {
            return mIsIncognitoBranded
                    ? mIncognitoScrolledOmniboxColor
                    : mStandardScrolledOmniboxColor;
        } else {
            return mIsIncognitoBranded ? mIncognitoActiveOmniboxColor : mActiveOmniboxDefaultColor;
        }
    }

    /**
     * Set device status bar to a given color. Also, set the status bar icons to a dark color if
     * needed.
     *
     * @param edgeToEdgeSystemBarColorHelper The interface that draws system bar color for Edge to
     *     Edge.
     * @param activity The current Activity.
     * @param color The color that the status bar should be set to.
     */
    public static void setStatusBarColor(
            @Nullable EdgeToEdgeSystemBarColorHelper edgeToEdgeSystemBarColorHelper,
            Activity activity,
            @ColorInt int color) {
        StatusBarColorUtils.setStatusBarColor(edgeToEdgeSystemBarColorHelper, activity, color);
    }

    /**
     * Takes status bar indicator into account in status bar color computation.
     *
     * @param darkenedBaseColor The status bar color without the status indicator's color taken into
     *     consideration. (as specified in {@link getStatusBarColorWithoutStatusIndicator()}).
     * @return The resulting color.
     */
    private @ColorInt int applyStatusBarIndicatorColor(@ColorInt int darkenedBaseColor) {
        if (mStatusIndicatorColor == UNDEFINED_STATUS_BAR_COLOR) return darkenedBaseColor;

        return mStatusIndicatorColor;
    }

    /**
     * Get the scrim applied color if the scrim is showing. Otherwise, return the original color.
     *
     * @param color Color to maybe apply scrim to.
     * @return The resulting color.
     */
    private @ColorInt int applyCurrentScrimToColor(@ColorInt int color) {
        return ColorUtils.overlayColor(color, mScrimColor);
    }

    /**
     * Apply and get the tab strip overlay applied color if the strip transition scrim is showing.
     *
     * @param color Base color to apply the overlay to.
     */
    private @ColorInt int applyTabStripOverlay(@ColorInt int color) {
        // If the tab strip is transitioning on a tablet, apply the strip overlay on the status bar.
        if (mIsTablet && mTabStripTransitionOverlayAlpha > 0) {
            return ColorUtils.getColorWithOverlay(
                    color, mTabStripTransitionOverlayColor, mTabStripTransitionOverlayAlpha);
        }
        return color;
    }

    /**
     * Determines whether the status bar color could use the toolbar color on tablets when certain
     * conditions are met. This is currently supported on ChromeTabbedActivity's only.
     *
     * @param allowToolbarColorOnTablets Whether the status bar color could use the toolbar color.
     */
    // TODO(crbug.com/324313724): Support this for other activities.
    public void setAllowToolbarColorOnTablets(boolean allowToolbarColorOnTablets) {
        mAllowToolbarColorOnTablets = allowToolbarColorOnTablets;
    }

    /**
     * @return Whether or not the current tab is a new tab page in standard mode.
     */
    private boolean isStandardNtp() {
        return mCurrentTab != null && mCurrentTab.getNativePage() instanceof NewTabPage;
    }

    private boolean isBottomBarEnabledAndBottomControls() {
        return mBrowserControlsStateProvider.getControlsPosition() == ControlsPosition.BOTTOM
                && BottomBarConfigUtils.isBottomBarEnabled(mActivity);
    }

    @ColorInt
    int getBackgroundColorForNtpForTesting() {
        return mBackgroundColorForNtp;
    }

    public boolean getForceLightIconColorForNtpForTesting() {
        return mForceLightIconColorForNtp;
    }
}
