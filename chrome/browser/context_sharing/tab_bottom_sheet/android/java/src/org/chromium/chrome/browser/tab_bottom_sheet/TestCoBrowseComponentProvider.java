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

import org.chromium.base.ResettersForTesting;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.browser_ui.widget.text.TextViewWithCompoundDrawables;

/** Concrete test implementation of {@link CoBrowseComponentProvider} for automated testing. */
@NullMarked
public class TestCoBrowseComponentProvider implements CoBrowseComponentProvider {
    static boolean sUsePlaceholder;
    static boolean sUseScrim;
    static @Nullable PeekViewManager sPeekViewManager;
    static @Nullable ResizingPlaceholderCoordinator sResizingPlaceholderCoordinator;
    static @Nullable Runnable sLastLoadingCloseCallback;

    @CalledByNative
    public static void setUsePlaceholderForTesting(boolean usePlaceholder) {
        ResettersForTesting.register(() -> sUsePlaceholder = false);
        sUsePlaceholder = usePlaceholder;
    }

    @CalledByNative
    public static void setUseScrimForTesting(boolean useScrim) {
        ResettersForTesting.register(() -> sUseScrim = false);
        sUseScrim = useScrim;
    }

    public static void setPeekViewManager(@Nullable PeekViewManager peekViewManager) {
        ResettersForTesting.register(() -> sPeekViewManager = null);
        sPeekViewManager = peekViewManager;
    }

    /**
     * Sets the test {@link ResizingPlaceholderCoordinator} instance to return.
     *
     * @param coordinator The coordinator to return, or null to clear.
     */
    public static void setResizingPlaceholderCoordinator(
            @Nullable ResizingPlaceholderCoordinator coordinator) {
        ResettersForTesting.register(() -> sResizingPlaceholderCoordinator = null);
        sResizingPlaceholderCoordinator = coordinator;
    }

    @CalledByNative
    public TestCoBrowseComponentProvider() {}

    /** Runs the close callback passed to the most recent loading placeholder, if any. */
    @CalledByNative
    public static void clickLoadingPlaceholderClose() {
        if (sLastLoadingCloseCallback != null) {
            sLastLoadingCloseCallback.run();
        }
    }

    @Override
    public @Nullable View createLoadingPlaceholderView(
            Context context,
            @ColorInt int backgroundColor,
            @ColorInt int placeholderElemColor,
            Runnable onCloseClicked) {
        ResettersForTesting.register(() -> sLastLoadingCloseCallback = null);
        sLastLoadingCloseCallback = onCloseClicked;
        return new View(context);
    }

    @Override
    public @Nullable View createScrimView(
            Context context, @ColorInt int backgroundColor, @ColorInt int placeholderElemColor) {
        return sUseScrim ? new View(context) : null;
    }

    @Override
    public boolean setupPlaceholderView(TextViewWithCompoundDrawables placeholder) {
        return sUsePlaceholder;
    }

    @Override
    public ResizingPlaceholderCoordinator createResizingPlaceholderCoordinator(
            Context context, @ColorInt int backgroundColor, @ColorInt int placeholderElemColor) {
        return sResizingPlaceholderCoordinator != null
                ? sResizingPlaceholderCoordinator
                : new LegacyResizingPlaceholderCoordinator(context, backgroundColor);
    }

    @Override
    public TabBottomSheetContent createContent(
            View contentView,
            float defaultHeightRatio,
            float fullHeightRatio,
            @ColorInt int backgroundColor,
            @Px int peekViewHeight,
            @IdRes int peekViewContainerId,
            Runnable onBackPressed,
            NonNullObservableSupplier<Boolean> closeWatcherBackPressStateSupplier,
            Runnable onCloseWatcherBackPressed) {
        return new TestTabBottomSheetContent(
                contentView,
                defaultHeightRatio,
                fullHeightRatio,
                backgroundColor,
                peekViewHeight,
                peekViewContainerId,
                onBackPressed,
                closeWatcherBackPressStateSupplier,
                onCloseWatcherBackPressed);
    }

    @Override
    public @Nullable PeekViewManager createPeekViewManager(
            TabBottomSheetManager tabBottomSheetManager,
            MonotonicObservableSupplier<Profile> profileSupplier,
            NullableObservableSupplier<Tab> tabSupplier,
            TabSelectionDelegate tabSelectionDelegate) {
        return sPeekViewManager;
    }
}
