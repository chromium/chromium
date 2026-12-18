// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.side_panel;

import static org.chromium.chrome.browser.ui.side_panel.SidePanelUtils.log;

import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.view.View;

import org.jni_zero.CalledByNative;
import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskFeature;
import org.chromium.chrome.browser.ui.browser_window.NativeBrowserWindowInterface;

/** JNI bridge for communicating with the native {@code SidePanelCoordinatorAndroid}. */
@NullMarked
final class SidePanelCoordinatorAndroidBridge implements ChromeAndroidTaskFeature {
    private static final String TAG = "SidePanelCoordinatorAndroidBridge";

    private final SidePanelNativeBridgeSelector mNativeBridgeSelector;

    /** Address of the native {@code SidePanelCoordinatorAndroid}. */
    private long mNativeSidePanelCoordinatorAndroid;

    private boolean mDisableAnimationsForTesting;

    SidePanelCoordinatorAndroidBridge(SidePanelNativeBridgeSelector nativeBridgeSelector) {
        log(TAG, "constructor");
        mNativeBridgeSelector = nativeBridgeSelector;
    }

    @Override
    public void onAddedToTask(InitInfo initInfo) {
        log(TAG, "onAddedToTask");
        createNativePtr(initInfo.nativeBrowserWindow);
    }

    @Override
    public void onFeatureRemoved() {
        log(TAG, "onFeatureRemoved");
        destroyNativePtr();
    }

    /**
     * @see org.chromium.chrome.browser.ui.side_ui.SideUiContainer#hasContentToShow(Tab)
     */
    boolean hasContentToShow(Tab tab) {
        boolean hasContentToShow =
                mNativeSidePanelCoordinatorAndroid != 0
                        ? SidePanelCoordinatorAndroidBridgeJni.get()
                                .hasContentToShow(mNativeSidePanelCoordinatorAndroid, tab)
                        : false;

        log(TAG, "hasContentToShow", hasContentToShow, "Tab#" + tab.getId());
        return hasContentToShow;
    }

    /** Initializes the native coordinator and restores the active entry if one exists. */
    void init() {
        log(TAG, "init");
        if (mNativeSidePanelCoordinatorAndroid != 0) {
            SidePanelCoordinatorAndroidBridgeJni.get().init(mNativeSidePanelCoordinatorAndroid);
        }
    }

    /**
     * @see org.chromium.chrome.browser.ui.side_ui.SideUiContainer#onUiUpdateCompleted
     */
    void onPanelContainerUpdated(int oldWidth, int newWidth) {
        log(TAG, "onPanelContainerUpdated", oldWidth, newWidth);
        if (mNativeSidePanelCoordinatorAndroid != 0) {
            SidePanelCoordinatorAndroidBridgeJni.get()
                    .onPanelContainerUpdated(
                            mNativeSidePanelCoordinatorAndroid, oldWidth, newWidth);
        }
    }

    /** Called when the side panel content has been replaced. */
    void onPanelContentReplaced() {
        log(TAG, "onPanelContentReplaced");
        if (mNativeSidePanelCoordinatorAndroid != 0) {
            SidePanelCoordinatorAndroidBridgeJni.get()
                    .onPanelContentReplaced(mNativeSidePanelCoordinatorAndroid);
        }
    }

    /**
     * Saves the width the user picked for the current side panel entry by resizing the side panel.
     *
     * @param widthDp The side panel container width in dp.
     */
    void onPanelResized(int widthDp) {
        log(TAG, "onPanelResized", widthDp);
        if (mNativeSidePanelCoordinatorAndroid != 0) {
            SidePanelCoordinatorAndroidBridgeJni.get()
                    .onPanelResized(mNativeSidePanelCoordinatorAndroid, widthDp);
        }
    }

    /**
     * Called when the active status of this bridge is changed.
     *
     * <p>The active status of the bridge and its underlying native object is in sync with the
     * corresponding {@code TabModel}.
     *
     * <p>The active status will change when the user switches between standard and incognito {@code
     * TabModel}s in one {@code ChromeActivity}.
     *
     * <p>The active status will <i>not</i> change when another window gains focus, i.e., the bridge
     * being active only means the corresponding {@code TabModel} is the current {@code TabModel} in
     * the {@code ChromeActivity}.
     *
     * <p>This method will only be called in a multi-Profile {@code ChromeActivity}. For a
     * single-Profile {@code ChromeActivity}, there is only one bridge and it's always active.
     *
     * @param active Whether this bridge is active.
     */
    void onActiveChanged(boolean active) {
        log(TAG, "onActiveChanged");
        if (mNativeSidePanelCoordinatorAndroid != 0) {
            SidePanelCoordinatorAndroidBridgeJni.get()
                    .onActiveChanged(mNativeSidePanelCoordinatorAndroid, active);
        }
    }

    /** Requests to close the side panel. */
    void closePanel(boolean suppressAnimations) {
        log(TAG, "closePanel");
        if (mNativeSidePanelCoordinatorAndroid != 0) {
            SidePanelCoordinatorAndroidBridgeJni.get()
                    .closePanel(mNativeSidePanelCoordinatorAndroid, suppressAnimations);
        }
    }

    /**
     * @see org.chromium.chrome.browser.ui.side_ui.SideUiContainer#onWillAutoClose
     */
    void onWillAutoClose(boolean isShowable) {
        log(TAG, "onWillAutoClose", "isShowable:" + isShowable);
        if (mNativeSidePanelCoordinatorAndroid != 0) {
            SidePanelCoordinatorAndroidBridgeJni.get()
                    .onWillAutoClose(mNativeSidePanelCoordinatorAndroid, isShowable);
        }
    }

    /**
     * @see org.chromium.chrome.browser.ui.side_ui.SideUiContainer#onWillAutoRestore()
     */
    void onWillAutoRestore() {
        log(TAG, "onWillAutoRestore");
        if (mNativeSidePanelCoordinatorAndroid != 0) {
            SidePanelCoordinatorAndroidBridgeJni.get()
                    .onWillAutoRestore(mNativeSidePanelCoordinatorAndroid);
        }
    }

    private void createNativePtr(@Nullable JniPtr<NativeBrowserWindowInterface> browserWindow) {
        log(TAG, "createNativePtr");
        assert browserWindow != null
                : "Native BrowserWindowInterface pointer shouldn't be null. Is the"
                        + " ChromeAndroidTaskFeatureKey correct?";
        assert mNativeSidePanelCoordinatorAndroid == 0
                : "Native SidePanelCoordinatorAndroid already exists";
        mNativeSidePanelCoordinatorAndroid =
                SidePanelCoordinatorAndroidBridgeJni.get().create(this, browserWindow);
    }

    private void destroyNativePtr() {
        log(TAG, "destroyNativePtr");
        if (mNativeSidePanelCoordinatorAndroid != 0) {
            SidePanelCoordinatorAndroidBridgeJni.get().destroy(mNativeSidePanelCoordinatorAndroid);
        }
    }

    @CalledByNative
    private void clearNativePtr() {
        log(TAG, "clearNativePtr");
        mNativeSidePanelCoordinatorAndroid = 0;
    }

    @CalledByNative
    private boolean canShow(@JniType("Profile*") Profile profile) {
        return mNativeBridgeSelector.canShow(profile);
    }

    @CalledByNative
    private void startOpeningPanel(
            @JniType("Profile*") Profile profile,
            View sidePanelNativeView,
            SidePanelContent.@Nullable BackPressDelegate backPressDelegate,
            @JniType("std::u16string_view") String title,
            @JniType("std::optional<SkBitmap>") @Nullable Bitmap icon,
            boolean shouldShowHeader,
            @JniType("std::optional<int32_t>") @Nullable Integer persistedPanelWidthDp,
            boolean suppressAnimations) {
        log(TAG, "startOpeningPanel", profile, sidePanelNativeView, title, persistedPanelWidthDp);
        mNativeBridgeSelector.startOpeningPanel(
                profile,
                createSidePanelContent(
                        sidePanelNativeView, backPressDelegate, shouldShowHeader, icon, title),
                persistedPanelWidthDp,
                suppressAnimations || mDisableAnimationsForTesting);
    }

    @CalledByNative
    private void startClosingPanel(
            @JniType("Profile*") Profile profile, boolean suppressAnimations) {
        log(TAG, "startClosingPanel", profile, suppressAnimations);
        mNativeBridgeSelector.startClosingPanel(
                profile, suppressAnimations || mDisableAnimationsForTesting);
    }

    @CalledByNative
    private void startReplacingPanelContent(
            @JniType("Profile*") Profile profile,
            View sidePanelNativeView,
            SidePanelContent.@Nullable BackPressDelegate backPressDelegate,
            @JniType("std::u16string_view") @Nullable String title,
            @JniType("std::optional<SkBitmap>") @Nullable Bitmap icon,
            boolean shouldShowHeader,
            @JniType("std::optional<int32_t>") @Nullable Integer persistedPanelWidthDp) {
        log(
                TAG,
                "startReplacingPanelContent",
                profile,
                sidePanelNativeView,
                title,
                persistedPanelWidthDp);
        mNativeBridgeSelector.startReplacingPanelContent(
                profile,
                createSidePanelContent(
                        sidePanelNativeView, backPressDelegate, shouldShowHeader, icon, title),
                persistedPanelWidthDp);
    }

    private static SidePanelContent createSidePanelContent(
            View sidePanelNativeView,
            SidePanelContent.@Nullable BackPressDelegate backPressDelegate,
            boolean shouldShowHeader,
            @Nullable Bitmap icon,
            @Nullable String title) {
        Drawable iconDrawable =
                icon != null ? new BitmapDrawable(sidePanelNativeView.getResources(), icon) : null;
        return new SidePanelContent(
                sidePanelNativeView, shouldShowHeader, iconDrawable, title, backPressDelegate);
    }

    @CalledByNative
    private void endAnimations() {
        log(TAG, "endAnimations");
        mNativeBridgeSelector.endAnimations();
    }

    @CalledByNative
    private void completePendingContentReplacement(@JniType("Profile*") Profile profile) {
        log(TAG, "completePendingContentReplacement", profile);
        mNativeBridgeSelector.completePendingContentReplacement(profile);
    }

    @CalledByNativeForTesting
    private void pauseContentReplacementForTesting(@JniType("Profile*") Profile profile) {
        log(TAG, "pauseContentReplacementForTesting", profile);
        mNativeBridgeSelector.pauseContentReplacementForTesting(profile); // IN-TEST
    }

    @CalledByNativeForTesting
    private void resumeContentReplacementForTesting(@JniType("Profile*") Profile profile) {
        log(TAG, "resumeContentReplacementForTesting", profile);
        mNativeBridgeSelector.resumeContentReplacementForTesting(profile); // IN-TEST
    }

    @CalledByNativeForTesting
    private void simulateAutoCloseConditionForTesting(@JniType("Profile*") Profile profile) {
        log(TAG, "simulateAutoCloseConditionForTesting", profile);
        mNativeBridgeSelector.simulateAutoCloseConditionForTesting(profile); // IN-TEST
    }

    @CalledByNativeForTesting
    private void simulateAutoRestoreConditionForTesting(@JniType("Profile*") Profile profile) {
        log(TAG, "simulateAutoRestoreConditionForTesting", profile);
        mNativeBridgeSelector.simulateAutoRestoreConditionForTesting(profile); // IN-TEST
    }

    @CalledByNativeForTesting
    private void simulateTopControlsHeightChangeForTesting(@JniType("Profile*") Profile profile) {
        log(TAG, "simulateTopControlsHeightChangeForTesting", profile);
        mNativeBridgeSelector.simulateTopControlsHeightChangeForTesting(profile); // IN-TEST
    }

    @CalledByNativeForTesting
    private void disableAnimationsForTesting() {
        log(TAG, "disableAnimationsForTesting");
        mDisableAnimationsForTesting = true;
    }

    @CalledByNativeForTesting
    private int getContainerWidthForTesting(@JniType("Profile*") Profile profile) {
        View view = mNativeBridgeSelector.getView(profile); // IN-TEST
        if (view == null || !view.isAttachedToWindow()) {
            return 0;
        }
        return view.getWidth();
    }

    @NativeMethods
    interface Natives {
        /**
         * Creates a native {@code SidePanelCoordinatorAndroid}.
         *
         * @param caller The Java object calling this method.
         * @param browserWindow The native {@code BrowserWindowInterface}.
         * @return The address of the native {@code SidePanelCoordinatorAndroid}.
         */
        long create(
                SidePanelCoordinatorAndroidBridge caller,
                JniPtr<NativeBrowserWindowInterface> browserWindow);

        /**
         * Destroys the native {@code SidePanelCoordinatorAndroid}.
         *
         * @param nativeSidePanelCoordinatorAndroid The address of the native {@code
         *     SidePanelCoordinatorAndroid}.
         */
        void destroy(long nativeSidePanelCoordinatorAndroid);

        /** See {@link SidePanelCoordinatorAndroidBridge#closePanel}. */
        void closePanel(long nativeSidePanelCoordinatorAndroid, boolean suppressAnimations);

        /** See {@link SidePanelCoordinatorAndroidBridge#init}. */
        void init(long nativeSidePanelCoordinatorAndroid);

        /** See {@link SidePanelCoordinatorAndroidBridge#hasContentToShow}. */
        boolean hasContentToShow(
                long nativeSidePanelCoordinatorAndroid, @JniType("TabAndroid*") Tab tab);

        /** See {@link SidePanelCoordinatorAndroidBridge#onPanelContainerUpdated}. */
        void onPanelContainerUpdated(
                long nativeSidePanelCoordinatorAndroid, int oldWidth, int newWidth);

        /** See {@link SidePanelCoordinatorAndroidBridge#onPanelContentReplaced}. */
        void onPanelContentReplaced(long nativeSidePanelCoordinatorAndroid);

        /** See {@link SidePanelCoordinatorAndroidBridge#onPanelResized}. */
        void onPanelResized(long nativeSidePanelCoordinatorAndroid, int widthDp);

        /** See {@link SidePanelCoordinatorAndroidBridge#onActiveChanged}. */
        void onActiveChanged(long nativeSidePanelCoordinatorAndroid, boolean active);

        /** See {@link SidePanelCoordinatorAndroidBridge#onWillAutoClose}. */
        void onWillAutoClose(long nativeSidePanelCoordinatorAndroid, boolean isShowable);

        /** See {@link SidePanelCoordinatorAndroidBridge#onWillAutoRestore}. */
        void onWillAutoRestore(long nativeSidePanelCoordinatorAndroid);
    }
}
