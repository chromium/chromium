// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.layouts;

import androidx.annotation.ColorInt;
import androidx.annotation.Px;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutManagerProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.theme.ThemeUtils;
import org.chromium.ui.base.WindowAndroid;

/**
 * Lets native browser tests reach the {@link StaticLayout} of a window, and the objects and values
 * that it draws a tab with. This class is in the package of {@link StaticLayout} to use members of
 * {@link LayoutManagerImpl} and {@link StaticLayout} that are not public.
 */
@JNINamespace("android")
@NullMarked
public final class StaticLayoutBrowserTestSupport {
    private StaticLayoutBrowserTestSupport() {}

    private static LayoutManagerImpl getLayoutManager(WindowAndroid window) {
        LayoutManager layoutManager = LayoutManagerProvider.from(window);
        assert layoutManager instanceof LayoutManagerImpl;
        return (LayoutManagerImpl) layoutManager;
    }

    private static StaticLayout getStaticLayout(WindowAndroid window) {
        return getLayoutManager(window).mStaticLayout;
    }

    /** Returns the scene layer of the {@link StaticLayout} of {@code window}. */
    @CalledByNative
    private static @JniType("android::SceneLayer*") SceneLayer getStaticTabSceneLayer(
            @JniType("ui::WindowAndroid*") WindowAndroid window) {
        return getStaticLayout(window).getSceneLayer();
    }

    /** Returns the {@link TabContentManager} of the {@link StaticLayout} of {@code window}. */
    @CalledByNative
    private static @Nullable @JniType("android::TabContentManager*") TabContentManager
            getTabContentManager(@JniType("ui::WindowAndroid*") WindowAndroid window) {
        return getStaticLayout(window).getTabContentManagerForTesting();
    }

    /**
     * Returns the distance, in physical pixels, from the top of the viewport of {@code window} (y =
     * 0) to the top edge of the tab content. This is the visible height of the top browser
     * controls.
     */
    @CalledByNative
    private static @Px int getBrowserControlsContentOffset(
            @JniType("ui::WindowAndroid*") WindowAndroid window) {
        return getStaticLayout(window)
                .getBrowserControlsStateProviderForTesting()
                .getContentOffset();
    }

    /** Returns the background color that {@link StaticLayout} uses for {@code tab}. */
    @CalledByNative
    private static @ColorInt int getTabBackgroundColor(@JniType("TabAndroid*") Tab tab) {
        return ThemeUtils.getBackgroundColor(tab);
    }

    /** Sets the horizontal content offset of the {@link StaticLayout} of {@code window}. */
    @CalledByNative
    private static void setContentOffsetX(
            @JniType("ui::WindowAndroid*") WindowAndroid window, @Px int offsetX) {
        LayoutManagerImpl layoutManager = getLayoutManager(window);
        layoutManager.setContentOffsetX(offsetX);
        layoutManager.requestUpdate();
    }

    /**
     * Shows the Hub layout in {@code window}, without animation. This hides the {@link
     * StaticLayout}.
     */
    @CalledByNative
    private static void showHubLayout(@JniType("ui::WindowAndroid*") WindowAndroid window) {
        LayoutManagerImpl layoutManager = getLayoutManager(window);
        layoutManager.showLayout(LayoutType.HUB, /* animate= */ false);
        layoutManager.requestUpdate();
    }

    /**
     * Shows the browsing layout in {@code window}, without animation. This shows the {@link
     * StaticLayout}.
     */
    @CalledByNative
    private static void showBrowsingLayout(@JniType("ui::WindowAndroid*") WindowAndroid window) {
        LayoutManagerImpl layoutManager = getLayoutManager(window);
        layoutManager.showLayout(LayoutType.BROWSING, /* animate= */ false);
        layoutManager.requestUpdate();
    }

    /** Asks the layout manager of {@code window} to update its layout and draw a frame. */
    @CalledByNative
    private static void requestUpdate(@JniType("ui::WindowAndroid*") WindowAndroid window) {
        getLayoutManager(window).requestUpdate();
    }
}
