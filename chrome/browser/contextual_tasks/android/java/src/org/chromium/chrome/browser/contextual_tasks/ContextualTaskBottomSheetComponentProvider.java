// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextual_tasks;

import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.IdRes;
import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;

import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.contextual_tasks.ui.ContextualTasksControlCoordinator;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_bottom_sheet.CoBrowseComponentProvider;
import org.chromium.chrome.browser.tab_bottom_sheet.CoBrowseComponentProvider.TabSelectionDelegate;
import org.chromium.chrome.browser.tab_bottom_sheet.PeekViewManager;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetContent;
import org.chromium.chrome.browser.tab_bottom_sheet.TabBottomSheetManager;

/**
 * Concrete implementation of {@link CoBrowseComponentProvider} for Contextual Tasks. Instantiates
 * specialized components.
 */
@NullMarked
@JNINamespace("contextual_tasks")
public class ContextualTaskBottomSheetComponentProvider implements CoBrowseComponentProvider {

    /**
     * Instantiates the content provider from C++.
     *
     * @return A new instance of {@link ContextualTaskBottomSheetComponentProvider}.
     */
    @CalledByNative
    @VisibleForTesting
    public static ContextualTaskBottomSheetComponentProvider createProvider() {
        return new ContextualTaskBottomSheetComponentProvider();
    }

    private ContextualTaskBottomSheetComponentProvider() {}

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
        return new ContextualTaskBottomSheetContent(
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
        Profile profile = profileSupplier.get();
        assert profile != null && !profile.isOffTheRecord();
        return new ContextualTasksControlCoordinator(tabBottomSheetManager, profile);
    }
}
