// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.javascript_dialogs;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;

/**
 * The controller to communicate with native TabModalDialogViewAndroid for a tab modal JavaScript
 * dialog. This can be an alert dialog, a prompt dialog or a confirm dialog.
 */
@JNINamespace("javascript_dialogs")
@NullMarked
public class JavascriptTabModalDialog extends JavascriptModalDialog {
    @JniType("::javascript_dialogs::TabModalDialogViewAndroid")
    interface NativeTabModalDialogViewAndroid extends JniTypeToken {}

    private @Nullable JniRawPtr<NativeTabModalDialogViewAndroid> mNativeDialogPointer;

    /** Constructor for initializing contents to be shown on the dialog. */
    private JavascriptTabModalDialog(
            String title, String message, @Nullable String promptText, int negativeButtonTextId) {
        super(title, message, promptText, false, R.string.ok, negativeButtonTextId);
    }

    @CalledByNative
    private static JavascriptTabModalDialog createAlertDialog(
            @JniType("std::u16string") String title, @JniType("std::u16string") String message) {
        return new JavascriptTabModalDialog(title, message, null, 0);
    }

    @CalledByNative
    private static JavascriptTabModalDialog createConfirmDialog(
            @JniType("std::u16string") String title, @JniType("std::u16string") String message) {
        return new JavascriptTabModalDialog(title, message, null, R.string.cancel);
    }

    @CalledByNative
    private static JavascriptTabModalDialog createPromptDialog(
            @JniType("std::u16string") String title,
            @JniType("std::u16string") String message,
            @JniType("std::u16string") String defaultPromptText) {
        return new JavascriptTabModalDialog(title, message, defaultPromptText, R.string.cancel);
    }

    @CalledByNative
    boolean showDialog(
            WindowAndroid window, JniRawPtr<NativeTabModalDialogViewAndroid> nativeDialogPointer) {
        assert window != null;
        Context context = window.getContext().get();
        ModalDialogManager dialogManager = window.getModalDialogManager();
        // If the context has gone away, then just clean up the native pointer.
        if (context == null || dialogManager == null) {
            nativeDialogPointer.release();
            return false;
        }

        // Cache the native dialog pointer so that we can use it to return the response.
        mNativeDialogPointer = nativeDialogPointer;
        show(context, dialogManager, ModalDialogManager.ModalDialogType.TAB);
        return true;
    }

    @CalledByNative
    private @JniType("std::u16string") String getUserInput() {
        return assumeNonNull(mDialogCustomView).getPromptText();
    }

    @CalledByNative
    private void dismiss() {
        dismiss(DialogDismissalCause.DISMISSED_BY_NATIVE);
        if (mNativeDialogPointer != null) {
            mNativeDialogPointer.release();
            mNativeDialogPointer = null;
        }
    }

    /**
     * Sends notification to native that the user accepts the dialog.
     *
     * @param promptResult The text edited by user.
     */
    @Override
    protected void accept(String promptResult, boolean suppressDialogs) {
        if (mNativeDialogPointer == null) return;
        JavascriptTabModalDialogJni.get().accept(mNativeDialogPointer, promptResult);
    }

    /** Sends notification to native that the user cancels the dialog. */
    @Override
    protected void cancel(boolean buttonClicked, boolean suppressDialogs) {
        if (mNativeDialogPointer == null) return;
        JavascriptTabModalDialogJni.get().cancel(mNativeDialogPointer, buttonClicked);
    }

    @NativeMethods
    interface Natives {
        void accept(
                JniPtr<NativeTabModalDialogViewAndroid> self,
                @JniType("std::u16string") String prompt);

        void cancel(JniPtr<NativeTabModalDialogViewAndroid> self, boolean buttonClicked);
    }
}
