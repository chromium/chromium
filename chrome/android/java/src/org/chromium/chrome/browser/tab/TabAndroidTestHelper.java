// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.base.JniOnceRunnable;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabmodel.HeadlessTabDelegateFactory;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.util.PictureInPictureWindowOptions;
import org.chromium.chrome.browser.util.WindowFeatures;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.permissions.AndroidPermissionDelegate;
import org.chromium.ui.permissions.PermissionCallback;
import org.chromium.url.GURL;

/** Used by tab_android_unittest.cc to initialize a tab. */
@NullMarked
public class TabAndroidTestHelper {
    private TabAndroidTestHelper() {}

    /**
     * Price tracking has a TabHelper that registers and expects native flags to exist. This is not
     * present in C++ unit tests so just disable the feature.
     */
    private static void disablePriceTracking() {
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(
                /* isSignedInAndSyncEnabled= */ false);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(/* enabled= */ false);
    }

    /** Creates and initializes a tab for C++ unit test usage. */
    @CalledByNative
    public static TabImpl createAndInitializeTabImpl(
            @TabId int tabId, Profile profile, @TabLaunchType int tabLaunchType) {
        disablePriceTracking();

        // Create a frozen tab.
        TabImpl tab = new TabImpl(tabId, profile, tabLaunchType);
        tab.initialize(
                /* parent= */ null,
                /* creationState= */ null,
                new LoadUrlParams("about:blank"),
                /* pendingTitle= */ null,
                /* webContents= */ null,
                new HeadlessTabDelegateFactory(TabModelType.HEADLESS),
                /* initiallyHidden= */ true,
                /* tabState= */ null,
                /* initializeRenderer= */ false,
                /* isPinned= */ false);
        return tab;
    }

    /** Triggers the native openFile flow for C++ unit test usage. */
    @CalledByNative
    public static void openFile(@JniType("content::WebContents*") WebContents webContents) {
        TabWebContentsDelegateAndroidImplJni.get().openFile(webContents);
    }

    /** Creates a non-null Java delegate for C++ OpenURLFromTab unit tests. */
    @CalledByNative
    static TabWebContentsDelegateAndroidImpl createWebContentsDelegateForTesting(TabImpl tab) {
        return new TabWebContentsDelegateAndroidImpl(
                tab,
                new TabWebContentsDelegateAndroid() {
                    @Override
                    protected boolean shouldResumeRequestsForCreatedWindow() {
                        return true;
                    }

                    @Override
                    protected boolean addNewContents(
                            @Nullable WebContents sourceWebContents,
                            WebContents webContents,
                            GURL targetUrl,
                            int disposition,
                            WindowFeatures windowFeatures,
                            boolean userGesture,
                            @Nullable PictureInPictureWindowOptions pictureInPictureWindowOptions) {
                        return false;
                    }

                    @Override
                    protected void setOverlayMode(boolean useOverlayMode) {}

                    @Override
                    public void destroy() {}
                });
    }

    @CalledByNative
    public static void setClosingForTesting(TabImpl tab, boolean closing) {
        tab.setClosing(closing);
    }

    @CalledByNative
    public static void destroyTabWithCallbackOnDestroyedForTesting(
            TabImpl tab, JniOnceRunnable onDestroyedCallback) {
        tab.addObserver(
                new TabObserver() {
                    @Override
                    public void onDestroyed(Tab destroyedTab) {
                        onDestroyedCallback.run();
                    }
                });
        tab.destroy();
    }

    @CalledByNative
    public static void grantAndroidPermissionsForTesting(WindowAndroid window) {
        window.setAndroidPermissionDelegate(
                new AndroidPermissionDelegate() {
                    @Override
                    public boolean hasPermission(String permission) {
                        return true;
                    }

                    @Override
                    public boolean canRequestPermission(String permission) {
                        return true;
                    }

                    @Override
                    public boolean isPermissionRevokedByPolicy(String permission) {
                        return false;
                    }

                    @Override
                    public void requestPermissions(
                            String[] permissions, PermissionCallback callback) {}

                    @Override
                    public boolean handlePermissionResult(
                            int requestCode, String[] permissions, int[] grantResults) {
                        return false;
                    }
                });
    }
}
