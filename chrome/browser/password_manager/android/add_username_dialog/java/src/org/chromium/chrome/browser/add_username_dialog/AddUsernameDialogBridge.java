// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.add_username_dialog;

import android.content.Context;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;

@NullMarked
public class AddUsernameDialogBridge implements AddUsernameDialogController.Delegate {
    @JniType("::AddUsernameDialogBridge")
    interface NativeAddUsernameDialogBridge extends JniTypeToken {}

    private @Nullable JniRawPtr<NativeAddUsernameDialogBridge> mNativeAddUsernameDialogBridge;
    private final WindowAndroid mWindowAndroid;
    private @Nullable AddUsernameDialogController mController;

    @CalledByNative
    public AddUsernameDialogBridge(
            JniRawPtr<NativeAddUsernameDialogBridge> nativeAddUsernameDialogBridge,
            WindowAndroid windowAndroid) {
        mNativeAddUsernameDialogBridge = nativeAddUsernameDialogBridge;
        mWindowAndroid = windowAndroid;
    }

    @CalledByNative
    public void showAddUsernameDialog(@JniType("std::u16string") String password) {
        Context context = mWindowAndroid.getContext().get();
        ModalDialogManager modalDialogManager = mWindowAndroid.getModalDialogManager();
        if (context == null || modalDialogManager == null) return;

        mController = new AddUsernameDialogController(context, modalDialogManager, this);
        mController.showAddUsernameDialog(password);
    }

    @CalledByNative
    public void dismiss() {
        if (mNativeAddUsernameDialogBridge != null) {
            mNativeAddUsernameDialogBridge.release();
            mNativeAddUsernameDialogBridge = null;
        }
        // The controller is null if `showAddUsernameDialog` returned early.
        if (mController != null) {
            mController.dismissDialog();
            mController = null;
        }
    }

    @Override
    public void onDialogAccepted(String username) {
        if (mNativeAddUsernameDialogBridge == null) return;
        AddUsernameDialogBridgeJni.get().onDialogAccepted(mNativeAddUsernameDialogBridge, username);
    }

    @Override
    public void onDialogDismissed() {
        if (mNativeAddUsernameDialogBridge == null) return;
        AddUsernameDialogBridgeJni.get().onDialogDismissed(mNativeAddUsernameDialogBridge);
        mNativeAddUsernameDialogBridge.release();
        mNativeAddUsernameDialogBridge = null;
    }

    @NativeMethods
    interface Natives {
        void onDialogAccepted(
                JniPtr<NativeAddUsernameDialogBridge> self,
                @JniType("std::u16string") String username);

        void onDialogDismissed(JniPtr<NativeAddUsernameDialogBridge> self);
    }
}
