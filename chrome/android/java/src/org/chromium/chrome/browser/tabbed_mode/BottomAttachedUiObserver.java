// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabbed_mode;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;

import androidx.annotation.ColorInt;
import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsCompat;

import org.chromium.base.Callback;
import org.chromium.base.ObserverList;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker.LayerType;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.compositor.overlay_panel.OverlayPanelStateProvider;
import org.chromium.chrome.browser.contextualsearch.ContextualSearchManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.keyboard_accessory.AccessorySheetVisualStateProvider;
import org.chromium.chrome.browser.keyboard_accessory.KeyboardAccessoryVisualStateProvider;
import org.chromium.chrome.browser.keyboard_accessory.ManualFillingComponent;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteCoordinator;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsVisualState;
import org.chromium.chrome.browser.overlay_panel.PanelState;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetUtils;
import org.chromium.ui.insets.InsetObserver;

import java.util.Objects;
import java.util.Set;

/**
 * An observer class that listens for changes in UI components that are attached to the bottom of
 * the screen, bordering the navigation bar area. This class then aggregates that information and
 * notifies its own observers of properties of the UI currently bordering ("attached to") the
 * navigation bar.
 */
@NullMarked
public class BottomAttachedUiObserver
        implements BrowserControlsStateProvider.Observer,
                OverlayPanelStateProvider.Observer,
                BottomSheetObserver,
                AutocompleteCoordinator.OmniboxSuggestionsVisualStateObserver,
                KeyboardAccessoryVisualStateProvider.Observer,
                AccessorySheetVisualStateProvider.Observer,
                InsetObserver.WindowInsetObserver {

    /**
     * An observer to be notified of changes to what kind of UI is currently bordering the bottom of
     * the screen.
     */
    public interface Observer {
        /**
         * Called when the color of the bottom UI that is attached to the bottom of the screen
         * changes.
         *
         * @param color The color of the UI that is attached to the bottom of the screen.
         * @param forceShowDivider Whether the divider should be forced to show.
         * @param disableAnimation Whether the color change animation should be disabled.
         */
        void onBottomAttachedColorChanged(
                @ColorInt @Nullable Integer color,
                boolean forceShowDivider,
                boolean disableAnimation);
    }

    private boolean mBottomNavbarPresent;
    private boolean mSideNavbarPresent;
    private final Context mContext;
    private final ObserverList<Observer> mObservers;
    private @Nullable @ColorInt Integer mBottomAttachedColor;
    private boolean mShouldShowDivider;

    private final BottomSheetController mBottomSheetController;
    private boolean mBottomSheetVisible;
    private @Nullable @ColorInt Integer mBottomSheetColor;
    private @SheetState int mBottomSheetState;

    private final BrowserControlsStateProvider mBrowserControlsStateProvider;
    private int mTopControlsHeight;
    private boolean mTopControlsVisible;
    private int mBottomControlsHeight;
    private int mBottomControlsMinHeight;
    private @Nullable @ColorInt Integer mBottomControlsColor;
    private boolean mUseBottomControlsColor;
    private boolean mIsSheetAnchoredToBottomControls;

    private final BottomControlsStacker mBottomControlsStacker;

    private @Nullable OverlayPanelStateProvider mOverlayPanelStateProvider;
    private @Nullable @ColorInt Integer mOverlayPanelColor;
    private boolean mOverlayPanelVisible;
    @PanelState private int mOverlayPanelState;

    private final @Nullable OmniboxSuggestionsVisualState mOmniboxSuggestionsVisualState;
    private boolean mOmniboxSuggestionsVisible;
    private @Nullable @ColorInt Integer mOmniboxSuggestionsColor;

    private final InsetObserver mInsetObserver;

    private @Nullable MonotonicObservableSupplier<KeyboardAccessoryVisualStateProvider>
            mKeyboardAccessoryVisualStateProviderSupplier;
    private @Nullable Callback<KeyboardAccessoryVisualStateProvider>
            mKeyboardAccessoryProviderSupplierObserver;
    private @Nullable KeyboardAccessoryVisualStateProvider mKeyboardAccessoryVisualStateProvider;
    private boolean mKeyboardAccessoryVisible;
    private @Nullable @ColorInt Integer mKeyboardAccessoryColor;

    private @Nullable MonotonicObservableSupplier<AccessorySheetVisualStateProvider>
            mAccessorySheetVisualStateProviderSupplier;
    private @Nullable Callback<AccessorySheetVisualStateProvider>
            mAccessorySheetProviderSupplierObserver;
    private @Nullable AccessorySheetVisualStateProvider mAccessorySheetVisualStateProvider;
    private boolean mAccessorySheetVisible;
    private @Nullable @ColorInt Integer mAccessorySheetColor;
    private boolean mNonBottomChinBottomControlsVisible;
    private boolean mWasBottomBarVisible;

    /**
     * Build the observer that listens to changes in the UI bordering the bottom.
     *
     * @param context The {@link Context} for the app.
     * @param bottomControlsStacker The {@link BottomControlsStacker} for interacting with and
     *     checking the state of the bottom browser controls.
     * @param browserControlsStateProvider Supplies a {@link BrowserControlsStateProvider} for the
     *     browser controls.
     * @param contextualSearchManagerSupplier Supplies a {@link ContextualSearchManager} to watch
     *     for changes to contextual search and the overlay panel.
     * @param bottomSheetController A {@link BottomSheetController} to interact with and watch for
     *     changes to the bottom sheet.
     * @param omniboxSuggestionsVisualState An optional {@link OmniboxSuggestionsVisualState} for
     *     access to the visual state of the omnibox suggestions.
     * @param manualFillingComponent The {@link ManualFillingComponent} for observing the visual
     *     state of keyboard accessories.
     * @param insetObserver An {@link InsetObserver} to listen for changes to the window insets.
     */
    public BottomAttachedUiObserver(
            Context context,
            BottomControlsStacker bottomControlsStacker,
            BrowserControlsStateProvider browserControlsStateProvider,
            NullableObservableSupplier<ContextualSearchManager> contextualSearchManagerSupplier,
            BottomSheetController bottomSheetController,
            @Nullable OmniboxSuggestionsVisualState omniboxSuggestionsVisualState,
            @Nullable ManualFillingComponent manualFillingComponent,
            InsetObserver insetObserver) {
        mContext = context;
        mObservers = new ObserverList<>();

        mBrowserControlsStateProvider = browserControlsStateProvider;
        mBrowserControlsStateProvider.addObserver(this);
        mTopControlsHeight = mBrowserControlsStateProvider.getTopControlsHeight();
        mTopControlsVisible =
                isTopControlsVisible(mBrowserControlsStateProvider.getTopControlOffset());
        mBottomControlsStacker = bottomControlsStacker;
        mBottomSheetController = bottomSheetController;
        mBottomSheetController.addObserver(this);

        mInsetObserver = insetObserver;
        mInsetObserver.addObserver(this);
        checkIfBottomNavbarIsPresent();

        if (manualFillingComponent != null) {
            mKeyboardAccessoryVisualStateProviderSupplier =
                    manualFillingComponent.getKeyboardAccessoryVisualStateProvider();
            mKeyboardAccessoryProviderSupplierObserver =
                    (visualStateProvider) -> {
                        if (mKeyboardAccessoryVisualStateProvider != null) {
                            mKeyboardAccessoryVisualStateProvider.removeObserver(this);
                        }
                        mKeyboardAccessoryVisible = false;
                        mKeyboardAccessoryColor = null;
                        mKeyboardAccessoryVisualStateProvider = visualStateProvider;
                        if (mKeyboardAccessoryVisualStateProvider != null) {
                            mKeyboardAccessoryVisualStateProvider.addObserver(this);
                        }
                    };
            mKeyboardAccessoryVisualStateProviderSupplier.addSyncObserverAndPostIfNonNull(
                    mKeyboardAccessoryProviderSupplierObserver);

            mAccessorySheetVisualStateProviderSupplier =
                    manualFillingComponent.getAccessorySheetVisualStateProvider();
            mAccessorySheetProviderSupplierObserver =
                    (visualStateProvider) -> {
                        if (mAccessorySheetVisualStateProvider != null) {
                            mAccessorySheetVisualStateProvider.removeObserver(this);
                        }
                        mAccessorySheetVisible = false;
                        mAccessorySheetColor = null;
                        mAccessorySheetVisualStateProvider = visualStateProvider;
                        if (mAccessorySheetVisualStateProvider != null) {
                            mAccessorySheetVisualStateProvider.addObserver(this);
                        }
                    };
            mAccessorySheetVisualStateProviderSupplier.addSyncObserverAndPostIfNonNull(
                    mAccessorySheetProviderSupplierObserver);
        }

        contextualSearchManagerSupplier.addSyncObserverAndPostIfNonNull(
                (manager) -> {
                    if (manager == null) return;
                    manager.getOverlayPanelStateProviderSupplier()
                            .addSyncObserverAndPostIfNonNull(
                                    (provider) -> {
                                        if (mOverlayPanelStateProvider != null) {
                                            mOverlayPanelStateProvider.removeObserver(this);
                                        }
                                        mOverlayPanelVisible = false;
                                        mOverlayPanelColor = null;
                                        mOverlayPanelStateProvider = provider;
                                        if (mOverlayPanelStateProvider != null) {
                                            mOverlayPanelStateProvider.addObserver(this);
                                        }
                                    });
                });

        mOmniboxSuggestionsVisualState = omniboxSuggestionsVisualState;
        if (mOmniboxSuggestionsVisualState != null) {
            mOmniboxSuggestionsVisualState.setOmniboxSuggestionsVisualStateObserver(this);
        }
    }

    /**
     * @param observer The observer to add.
     */
    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
    }

    /**
     * @param observer The observer to remove.
     */
    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    public void destroy() {
        if (mOmniboxSuggestionsVisualState != null) {
            mOmniboxSuggestionsVisualState.setOmniboxSuggestionsVisualStateObserver(null);
        }
        if (mAccessorySheetVisualStateProviderSupplier != null) {
            mAccessorySheetVisualStateProviderSupplier.removeObserver(
                    assumeNonNull(mAccessorySheetProviderSupplierObserver));
        }
        if (mAccessorySheetVisualStateProvider != null) {
            mAccessorySheetVisualStateProvider.removeObserver(this);
        }
        if (mBottomSheetController != null) {
            mBottomSheetController.removeObserver(this);
        }
        if (mOverlayPanelStateProvider != null) {
            mOverlayPanelStateProvider.removeObserver(this);
        }
        if (mBrowserControlsStateProvider != null) {
            mBrowserControlsStateProvider.removeObserver(this);
        }
        if (mInsetObserver != null) {
            mInsetObserver.removeObserver(this);
        }
    }

    private void updateBottomAttachedColor() {
        @ColorInt
        @Nullable Integer bottomAttachedColor = null;
        if (mBottomNavbarPresent) {
            bottomAttachedColor = calculateBottomAttachedColor();
        } else if (mSideNavbarPresent
                && ChromeFeatureList.sMatchSideNavbarToBrowserControls.isEnabled()
                && mTopControlsVisible
                && shouldMatchBottomControlsColor()) {
            // Color the side navbar to match browser controls when both top and bottom bars are
            // showing.
            bottomAttachedColor = mBottomControlsColor;
        }
        boolean shouldShowDivider = mBottomNavbarPresent && shouldShowDivider();
        if (mBottomAttachedColor == null
                && bottomAttachedColor == null
                && shouldShowDivider == mShouldShowDivider) {
            return;
        }
        if (mBottomAttachedColor != null
                && mBottomAttachedColor.equals(bottomAttachedColor)
                && shouldShowDivider == mShouldShowDivider) {
            return;
        }
        mBottomAttachedColor = bottomAttachedColor;
        mShouldShowDivider = shouldShowDivider;
        for (Observer observer : mObservers) {
            observer.onBottomAttachedColorChanged(
                    mBottomAttachedColor, mShouldShowDivider, shouldDisableAnimation());
        }
    }

    private @Nullable @ColorInt Integer calculateBottomAttachedColor() {
        if (mAccessorySheetVisible && mAccessorySheetColor != null) {
            return mAccessorySheetColor;
        }
        if (mOmniboxSuggestionsVisible && mOmniboxSuggestionsColor != null) {
            return mOmniboxSuggestionsColor;
        }

        if (shouldMatchBottomSheetColor()) {
            // This can cause a null return intentionally to indicate that a bottom sheet is showing
            // a page preview / web content.
            return mBottomSheetColor;
        }
        // If this check returns false, the overlay panel logic below could be applicable.
        if (shouldMatchBottomControlsColor()) {
            return mBottomControlsColor;
        }
        if (mOverlayPanelVisible
                && assumeNonNull(mOverlayPanelStateProvider).isFullWidthSizePanel()) {
            // Return null if the overlay panel is visible but not peeked - the overlay panel's
            // content will be "bottom attached".
            return mOverlayPanelState == PanelState.PEEKED ? mOverlayPanelColor : null;
        }
        if (mUseBottomControlsColor) {
            return mBottomControlsColor;
        }
        if (mKeyboardAccessoryVisible) {
            return mKeyboardAccessoryColor;
        }
        return null;
    }

    /** The divider should be visible for partial width bottom-attached UI. */
    private boolean shouldShowDivider() {
        if (shouldMatchBottomSheetColor()) {
            return !mBottomSheetController.isFullWidth();
        }
        return false;
    }

    /** In certain cases, the animation should be disabled for better visual polish. */
    private boolean shouldDisableAnimation() {
        // Side navbars are not directly covered by bottom-anchored UI, so allow smooth color
        // transitions (e.g. when browser controls scroll off).
        if (mSideNavbarPresent
                && !mBottomNavbarPresent
                && ChromeFeatureList.sMatchSideNavbarToBrowserControls.isEnabled()) {
            return false;
        }

        // The accessory sheet shows after the keyboard has already covered over the bottom UI -
        // animation here would look odd since the previous color is outdated.
        if (mAccessorySheetVisible) {
            return true;
        }

        //  For bottom-anchored UI, we should disable animations on appearance and enable
        // animations on disappearance.
        // Checks for bottom controls such as bottom tab group tool bar and read aloud mini
        // player.
        boolean nonBottomChinBottomControlsVisible = areNonBottomChinBottomControlsVisible();

        // Disable animations on tab group toolbar appearance (toolbar visible false -> true).
        // Enable animations on tab group toolbar disappearance (toolbar visible true -> false).
        // We still want to enable animations when scrolling on/off (toolbar visible false
        // -> false or true -> true).
        boolean disableAnimationsTabGroupToolbar =
                !mNonBottomChinBottomControlsVisible && nonBottomChinBottomControlsVisible;
        mNonBottomChinBottomControlsVisible = nonBottomChinBottomControlsVisible;

        boolean isBottomBarVisible =
                (BottomBarConfigUtils.isBottomBarEnabled(mContext)
                                || mBrowserControlsStateProvider.getControlsPosition()
                                        == ControlsPosition.BOTTOM)
                        && !BrowserControlsUtils.areBottomControlsOffScreen(
                                mBrowserControlsStateProvider);
        boolean disableAnimationsBottomBar =
                isBottomBarVisible
                        || (ChromeFeatureList.sBottomControlsJankImprovement.isEnabled()
                                && mWasBottomBarVisible);
        mWasBottomBarVisible = isBottomBarVisible;

        if (disableAnimationsTabGroupToolbar || disableAnimationsBottomBar) {
            return true;
        }

        if (mBottomSheetVisible) {
            return true;
        }

        if (mOverlayPanelVisible) {
            return true;
        }

        if (mKeyboardAccessoryVisible) {
            return true;
        }

        return false;
    }

    private boolean shouldMatchBottomSheetColor() {
        if (!mBottomSheetVisible) return false;

        if (BottomSheetUtils.isContentActingAsBrowserControls(
                mBottomSheetController, ChromeFeatures.BottomSheetAsBrowserControls.isEnabled())) {
            return false;
        }

        if (BottomBarConfigUtils.isBottomBarEnabled(mContext)) {
            if (mIsSheetAnchoredToBottomControls) {
                // Unscrimmed bottom sheets are anchored to the browser controls and pushed up by a
                // bottom margin equal to the controls' height. Because they do not cover the
                // controls even when expanded, we should match the sheet's color ONLY if there are
                // no other browser controls present besides the bottom chin.
                return !mBottomControlsStacker.hasVisibleLayersOtherThan(
                        Set.of(LayerType.BOTTOM_CHIN, LayerType.BOTTOM_SHEET));
            } else if (isFullWidthBottomSheetExpanded()) {
                // When a scrimmed bottom sheet is expanded (HALF or FULL) in full width, it has no
                // bottom margin and covers the bottom controls and bottom chin, so the bottom sheet
                // color should always be matched.
                return true;
            } else {
                // When using bottom chin, the chin is covered by the sheet so sheet color could
                // should not be used in partial width. When sheet is in full width, it covers the
                // chin. So the chin's color is not impacted by the bottom sheet in any width
                // setting. When the bottom chin is not in use, the sheet is attached to the nav bar
                // directly, so bottom sheet color should be used.
                return !mBottomControlsStacker.isLayerVisible(LayerType.BOTTOM_CHIN);
            }
        }

        if (isFullWidthBottomSheetExpanded()) {
            // When the bottom sheet is expanded (HALF or FULL), it covers the bottom controls
            // and bottom chin, so the bottom sheet color should always be matched.
            return true;
        }

        if (mIsSheetAnchoredToBottomControls) {
            // As long as the bottom sheet is anchored to the browser controls, match the sheet's
            // color when there's no other browser controls layer other than the bottom chin.
            // Bottom sheet's width setting does not matter in this case.
            return !mBottomControlsStacker.hasVisibleLayersOtherThan(
                    Set.of(LayerType.BOTTOM_CHIN, LayerType.BOTTOM_SHEET));
        } else {
            // When using bottom chin, the chin is covered by the sheet so sheet color could should
            // not be used in partial width. When sheet is in full width, it covers the chin. So the
            // chin's color is not impacted by the bottom sheet in any width setting. When the
            // bottom chin is not in use, the sheet is attached to the nav bar directly, so bottom
            // sheet color should be used.
            return !mBottomControlsStacker.isLayerVisible(LayerType.BOTTOM_CHIN);
        }
    }

    private boolean shouldMatchBottomControlsColor() {
        boolean isBottomControlsVisible = areNonBottomChinBottomControlsVisible();
        if (!isBottomControlsVisible) return false;

        boolean isPeekedSheetAnchoredToBottomControls =
                mBottomSheetVisible
                        && mBottomSheetController.getSheetState() == SheetState.PEEK
                        && mBottomSheetController.isAnchoredToBottomControls();
        boolean isOverlayPanelUnexpanded =
                mOverlayPanelState != PanelState.EXPANDED
                        && mOverlayPanelState != PanelState.MAXIMIZED;

        return isPeekedSheetAnchoredToBottomControls
                || (mUseBottomControlsColor && isOverlayPanelUnexpanded);
    }

    private boolean isFullWidthBottomSheetExpanded() {
        @SheetState int sheetState = mBottomSheetController.getSheetState();
        return mBottomSheetVisible
                && (sheetState == SheetState.HALF || sheetState == SheetState.FULL)
                && mBottomSheetController.isFullWidth();
    }

    private boolean isSheetAnchoredToBottomControls() {
        return mBottomSheetController.isAnchoredToBottomControls()
                || mBottomSheetController.getTargetSheetState() == SheetState.PEEK;
    }

    // Browser Controls (Tab group UI, Read Aloud)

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
        updateTopControlsVisible(isTopControlsVisible(topOffset));
        boolean hasOtherVisibleBottomControls = areNonBottomChinBottomControlsVisible();

        if (!hasOtherVisibleBottomControls) {
            updateUseBottomControlsColor(false);
            return;
        }

        boolean hasScrollablePortion =
                bottomOffset < mBottomControlsHeight - mBottomControlsMinHeight;
        boolean hasFixedBrowserControlsAttached =
                mBottomControlsStacker.hasNonScrollableLayersOtherThan(LayerType.BOTTOM_CHIN);
        boolean useBrowserControlsColor = hasScrollablePortion || hasFixedBrowserControlsAttached;

        updateUseBottomControlsColor(useBrowserControlsColor);
    }

    @Override
    public void onTopControlsHeightChanged(int topControlsHeight, int topControlsMinHeight) {
        mTopControlsHeight = topControlsHeight;
        updateTopControlsVisible(
                isTopControlsVisible(mBrowserControlsStateProvider.getTopControlOffset()));
    }

    /**
     * Returns whether any part of the top browser controls is visible. {@code topOffset ==
     * -mTopControlsHeight} means the top controls are fully scrolled offscreen.
     */
    private boolean isTopControlsVisible(int topOffset) {
        return mTopControlsHeight > 0 && topOffset > -mTopControlsHeight;
    }

    @Override
    public void onBottomControlsHeightChanged(
            int bottomControlsHeight, int bottomControlsMinHeight) {
        mBottomControlsHeight = bottomControlsHeight;
        mBottomControlsMinHeight = bottomControlsMinHeight;

        updateUseBottomControlsColor(areNonBottomChinBottomControlsVisible());

        // BottomChin constraint does not impact this method, since when control's height changes,
        // #hasVisibleLayersOtherThan(BOTTOM_CHIN) already covers whether bottom chin will have
        // a colored layer attached.
    }

    @Override
    public void onBottomControlsBackgroundColorChanged(@ColorInt int color) {
        mBottomControlsColor = color;
        updateBottomAttachedColor();
    }

    private void updateTopControlsVisible(boolean topControlsVisible) {
        if (topControlsVisible == mTopControlsVisible) return;
        mTopControlsVisible = topControlsVisible;
        updateBottomAttachedColor();
    }

    private void updateUseBottomControlsColor(boolean useBottomControlsColor) {
        if (useBottomControlsColor == mUseBottomControlsColor) {
            return;
        }
        mUseBottomControlsColor = useBottomControlsColor;
        updateBottomAttachedColor();
    }

    // Overlay Panel

    @Override
    public void onOverlayPanelStateChanged(@PanelState int state, int color) {
        mOverlayPanelColor = color;
        mOverlayPanelVisible =
                (state == PanelState.PEEKED)
                        || (state == PanelState.EXPANDED)
                        || (state == PanelState.MAXIMIZED);
        mOverlayPanelState = state;
        updateBottomAttachedColor();
    }

    // Bottom sheet

    @Override
    public void onSheetClosed(@StateChangeReason int reason) {
        maybeUpdateBottomSheetColor();
    }

    @Override
    public void onSheetOpened(@StateChangeReason int reason) {
        maybeUpdateBottomSheetColor();
    }

    @Override
    public void onSheetContentChanged(@Nullable BottomSheetContent newContent) {
        maybeUpdateBottomSheetColor();
    }

    @Override
    public void onSheetOffsetChanged(float heightFraction, float offsetPx) {
        maybeUpdateBottomSheetColor();
    }

    @Override
    public void onSheetStateChanged(@SheetState int newState, @StateChangeReason int reason) {
        maybeUpdateBottomSheetColor();
    }

    @Override
    public void onSheetBackgroundColorOverrideChanged() {
        maybeUpdateBottomSheetColor();
    }

    private void maybeUpdateBottomSheetColor() {
        @SheetState int currentState = mBottomSheetController.getSheetState();
        boolean isSheetVisible =
                currentState != SheetState.HIDDEN && currentState != SheetState.NONE;
        boolean isSheetBottomAnchored = isSheetAnchoredToBottomControls();
        Integer newColor = mBottomSheetController.getSheetBackgroundColor();

        if (Objects.equals(newColor, mBottomSheetColor)
                && isSheetVisible == mBottomSheetVisible
                && mIsSheetAnchoredToBottomControls == isSheetBottomAnchored
                && currentState == mBottomSheetState) {
            return;
        }

        mBottomSheetVisible = isSheetVisible;
        mIsSheetAnchoredToBottomControls = isSheetBottomAnchored;
        mBottomSheetColor = newColor;
        mBottomSheetState = currentState;
        updateBottomAttachedColor();
    }

    // Omnibox Suggestions

    @Override
    public void onOmniboxSessionStateChange(boolean visible) {
        mOmniboxSuggestionsVisible = visible;
        updateBottomAttachedColor();
    }

    @Override
    public void onOmniboxSuggestionsBackgroundColorChanged(int color) {
        mOmniboxSuggestionsColor = color;
        updateBottomAttachedColor();
    }

    // InsetObserver.WindowInsetObserver

    @Override
    public void onInsetChanged() {
        checkIfBottomNavbarIsPresent();
    }

    /**
     * Observe for changes to the navbar insets - in some situations, the presence of the navbar at
     * the bottom may change (e.g. the 3-button navbar may move from the bottom to the left or right
     * after an orientation change).
     */
    private void checkIfBottomNavbarIsPresent() {
        WindowInsetsCompat windowInsets = mInsetObserver.getLastRawWindowInsets();
        if (windowInsets != null) {
            Insets navInsets = windowInsets.getInsets(WindowInsetsCompat.Type.navigationBars());
            boolean bottomNavbarPresent = navInsets.bottom > 0;
            boolean sideNavbarPresent = navInsets.left > 0 || navInsets.right > 0;
            if (mBottomNavbarPresent != bottomNavbarPresent
                    || mSideNavbarPresent != sideNavbarPresent) {
                mBottomNavbarPresent = bottomNavbarPresent;
                mSideNavbarPresent = sideNavbarPresent;
                updateBottomAttachedColor();
            }
        }
    }

    // KeyboardAccessoryVisualStateProvider.Observer

    @Override
    public void onKeyboardAccessoryVisualStateChanged(boolean visible, @ColorInt int color) {
        mKeyboardAccessoryVisible = visible;
        mKeyboardAccessoryColor = color;
        updateBottomAttachedColor();
    }

    // AccessorySheetVisualStateProvider.Observer

    @Override
    public void onAccessorySheetStateChanged(boolean visible, @ColorInt int color) {
        mAccessorySheetVisible = visible;
        mAccessorySheetColor = color;
        updateBottomAttachedColor();
    }

    private boolean areNonBottomChinBottomControlsVisible() {
        return mBottomControlsStacker.hasVisibleLayersOtherThan(
                BottomControlsStacker.LayerType.BOTTOM_CHIN);
    }
}
