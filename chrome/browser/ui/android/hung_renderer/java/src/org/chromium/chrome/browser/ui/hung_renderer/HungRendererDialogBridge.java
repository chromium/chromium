// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.hung_renderer;

import android.graphics.Bitmap;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;

import java.util.function.Consumer;

/** JNI bridge connecting native code to {@link HungRendererDialog}. */
@NullMarked
class HungRendererDialogBridge implements HungRendererDialog.Delegate {
    @JniType("HungRendererDialogBridgeAndroid")
    interface NativeHungRendererDialogBridgeAndroid extends JniTypeToken {}

    private @Nullable JniRawPtr<NativeHungRendererDialogBridgeAndroid> mNativeBridge;
    private @Nullable HungRendererDialog mDialog;

    private HungRendererDialogBridge(
            JniRawPtr<NativeHungRendererDialogBridgeAndroid> nativeBridge) {
        mNativeBridge = nativeBridge;
    }

    /** Creates and shows the dialog via {@link HungRendererDialog}, or returns null. */
    @CalledByNative
    static @Nullable HungRendererDialogBridge show(
            @JniType("ui::WindowAndroid*") WindowAndroid windowAndroid,
            JniRawPtr<NativeHungRendererDialogBridgeAndroid> nativeBridge,
            @JniType("std::u16string") String title,
            @JniType("std::u16string") String message,
            @JniType("std::u16string") String waitButtonText,
            @JniType("std::u16string") String exitButtonText,
            @JniType("std::vector<std::u16string>") String[] pageTitles,
            @JniType("std::vector<SkBitmap>") @Nullable Bitmap[] pageFavicons) {
        HungRendererDialogBridge bridge = new HungRendererDialogBridge(nativeBridge);
        HungRendererDialog dialog =
                HungRendererDialog.show(
                        windowAndroid,
                        bridge,
                        title,
                        message,
                        waitButtonText,
                        exitButtonText,
                        pageTitles,
                        pageFavicons);
        // Guard against failure or synchronous dismissal inside HungRendererDialog.show().
        if (dialog == null || bridge.mNativeBridge == null) {
            bridge.releaseNativeBridge();
            return null;
        }
        bridge.mDialog = dialog;
        return bridge;
    }

    /** Dismisses the dialog from native without invoking native callbacks. */
    @CalledByNative
    void dismiss() {
        HungRendererDialog dialog = mDialog;
        releaseNativeBridge();
        if (dialog != null) {
            dialog.dismiss();
        }
    }

    private @Nullable JniRawPtr<NativeHungRendererDialogBridgeAndroid> takeNativeBridge() {
        mDialog = null;
        JniRawPtr<NativeHungRendererDialogBridgeAndroid> nativeBridge = mNativeBridge;
        mNativeBridge = null;
        return nativeBridge;
    }

    private void releaseNativeBridge() {
        JniRawPtr<NativeHungRendererDialogBridgeAndroid> nativeBridge = takeNativeBridge();
        if (nativeBridge != null) {
            nativeBridge.release();
        }
    }

    private void runOneShotNativeCallback(
            Consumer<JniPtr<NativeHungRendererDialogBridgeAndroid>> callback) {
        JniRawPtr<NativeHungRendererDialogBridgeAndroid> nativeBridge = takeNativeBridge();
        if (nativeBridge == null) {
            return;
        }
        try {
            callback.accept(nativeBridge);
        } finally {
            nativeBridge.release();
        }
    }

    @Override
    public void onWait() {
        runOneShotNativeCallback(
                nativeBridge -> HungRendererDialogBridgeJni.get().onWait(nativeBridge));
    }

    @Override
    public void onExitPages() {
        runOneShotNativeCallback(
                nativeBridge -> HungRendererDialogBridgeJni.get().onExitPages(nativeBridge));
    }

    @Override
    public void onUserDismissed() {
        runOneShotNativeCallback(
                nativeBridge -> HungRendererDialogBridgeJni.get().onUserDismissed(nativeBridge));
    }

    @Override
    public void onSystemDismissed() {
        runOneShotNativeCallback(
                nativeBridge -> HungRendererDialogBridgeJni.get().onSystemDismissed(nativeBridge));
    }

    @NativeMethods
    interface Natives {
        void onWait(JniPtr<NativeHungRendererDialogBridgeAndroid> self);

        void onExitPages(JniPtr<NativeHungRendererDialogBridgeAndroid> self);

        void onUserDismissed(JniPtr<NativeHungRendererDialogBridgeAndroid> self);

        void onSystemDismissed(JniPtr<NativeHungRendererDialogBridgeAndroid> self);
    }
}
