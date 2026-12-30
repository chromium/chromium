// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_bottom_sheet;

import android.content.Context;
import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.IdRes;
import androidx.annotation.Px;

import org.jni_zero.CalledByNative;

import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.browser_ui.widget.text.TextViewWithCompoundDrawables;

/** Interface providing specialized components for different client features. */
@NullMarked
public interface CoBrowseComponentProvider {
    /** Delegate to handle tab selection. */
    interface TabSelectionDelegate {
        /** Switches to the specified tab. */
        void switchToTab(int tabId);
    }

    /** Destroys the component provider and releases any resources. */
    @CalledByNative
    default void destroy() {}

    /**
     * Sets up the placeholder view.
     *
     * @param placeholder The placeholder view to set up.
     * @return Whether the placeholder view was successfully set up.
     */
    default boolean setupPlaceholderView(TextViewWithCompoundDrawables placeholder) {
        return false;
    }

    /**
     * Instantiates a native loading placeholder view shown while client content is loading. While
     * loading, the placeholder covers the web UI even if a {@code WebContents} is attached.
     *
     * @param context The {@link Context} used to construct the placeholder view.
     * @param backgroundColor The background color of the container.
     * @param placeholderElemColor The fill color of the skeleton placeholder blocks.
     * @param onCloseClicked Callback invoked when the loading view's close button is clicked.
     * @return A custom loading placeholder {@link View}, or null if unsupported.
     */
    default @Nullable View createLoadingPlaceholderView(
            Context context,
            @ColorInt int backgroundColor,
            @ColorInt int placeholderElemColor,
            Runnable onCloseClicked) {
        return null;
    }

    /**
     * Instantiates an optional native overlay scrim view (for example, a ghost loader or error
     * state) shown above the web UI. Unlike {@link #createLoadingPlaceholderView}, the underlying
     * web UI stays {@link View#VISIBLE} so it can continue painting while the scrim blocks pointer,
     * focus, and accessibility interaction.
     *
     * @param context The {@link Context} used to construct the scrim view.
     * @param backgroundColor The background color of the container.
     * @param placeholderElemColor The fill color for skeleton placeholder elements.
     * @return A custom scrim {@link View}, or null if unsupported.
     */
    default @Nullable View createScrimView(
            Context context, @ColorInt int backgroundColor, @ColorInt int placeholderElemColor) {
        return null;
    }

    /**
     * Instantiates a new instance of {@link ResizingPlaceholderCoordinator}.
     *
     * @param context The {@link Context} used to inflate placeholder views.
     * @param backgroundColor The background color of the sheet / placeholder.
     * @param placeholderElemColor The element color of the placeholder skeleton items.
     * @return A custom {@link ResizingPlaceholderCoordinator}, or null to use default.
     */
    default @Nullable ResizingPlaceholderCoordinator createResizingPlaceholderCoordinator(
            Context context, @ColorInt int backgroundColor, @ColorInt int placeholderElemColor) {
        return null;
    }

    /**
     * Instantiates a new instance of {@link TabBottomSheetContent}.
     *
     * @param contentView The content view shown inside the bottom sheet.
     * @param defaultHeightRatio The default height ratio of the sheet.
     * @param fullHeightRatio The full height ratio for the sheet.
     * @param backgroundColor The background color of the sheet.
     * @param peekViewHeight The height of the peek view in pixels.
     * @param peekViewContainerId The resource ID for the peek view container.
     * @param onBackPressed Callback run when the back button/swipe is triggered.
     * @param closeWatcherBackPressStateSupplier Whether back should go to an active CloseWatcher in
     *     the sheet's WebContents instead of collapsing the sheet.
     * @param onCloseWatcherBackPressed Sends back to the CloseWatcher.
     * @return A custom or default {@link TabBottomSheetContent}, or null if not used.
     */
    default @Nullable TabBottomSheetContent createContent(
            View contentView,
            float defaultHeightRatio,
            float fullHeightRatio,
            @ColorInt int backgroundColor,
            @Px int peekViewHeight,
            @IdRes int peekViewContainerId,
            Runnable onBackPressed,
            NonNullObservableSupplier<Boolean> closeWatcherBackPressStateSupplier,
            Runnable onCloseWatcherBackPressed) {
        return null;
    }

    /**
     * Instantiates a new instance of {@link PeekViewManager}.
     *
     * @param tabBottomSheetManager The bottom sheet manager.
     * @param profileSupplier The profile supplier.
     * @param tabSupplier The active tab supplier.
     * @param tabSelectionDelegate The tab selection delegate.
     * @return A nullable {@link PeekViewManager}.
     */
    default @Nullable PeekViewManager createPeekViewManager(
            TabBottomSheetManager tabBottomSheetManager,
            MonotonicObservableSupplier<Profile> profileSupplier,
            NullableObservableSupplier<Tab> tabSupplier,
            TabSelectionDelegate tabSelectionDelegate) {
        return null;
    }
}
