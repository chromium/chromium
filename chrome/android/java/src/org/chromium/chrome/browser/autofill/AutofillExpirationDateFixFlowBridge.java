// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill;

import android.app.Activity;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.autofill.AutofillExpirationDateFixFlowPrompt.AutofillExpirationDateFixFlowPromptDelegate;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;

/** JNI call glue for AutofillExpirationDateFixFlowPrompt C++ and Java objects. */
@JNINamespace("autofill")
@NullMarked
final class AutofillExpirationDateFixFlowBridge
        implements AutofillExpirationDateFixFlowPromptDelegate {
    private @Nullable JniUniquePtr<NativeCardExpirationDateFixFlowViewAndroid>
            mNativeCardExpirationDateFixFlowViewAndroid;
    private final String mTitle;
    private final String mConfirmButtonLabel;
    private final int mIconId;
    private final String mCardLabel;
    private @Nullable AutofillExpirationDateFixFlowPrompt mExpirationDateFixFlowPrompt;

    @VisibleForTesting
    AutofillExpirationDateFixFlowBridge(
            JniUniquePtr<NativeCardExpirationDateFixFlowViewAndroid>
                    nativeCardExpirationDateFixFlowViewAndroid,
            String title,
            String confirmButtonLabel,
            int iconId,
            String cardLabel) {
        mNativeCardExpirationDateFixFlowViewAndroid = nativeCardExpirationDateFixFlowViewAndroid;
        mTitle = title;
        mConfirmButtonLabel = confirmButtonLabel;
        mIconId = iconId;
        mCardLabel = cardLabel;
    }

    @CalledByNative
    private static AutofillExpirationDateFixFlowBridge create(
            JniUniquePtr<NativeCardExpirationDateFixFlowViewAndroid>
                    nativeCardExpirationDateFixFlowViewAndroid,
            @JniType("std::u16string") String title,
            @JniType("std::u16string") String confirmButtonLabel,
            int iconId,
            @JniType("std::u16string") String cardLabel) {
        return new AutofillExpirationDateFixFlowBridge(
                nativeCardExpirationDateFixFlowViewAndroid,
                title,
                confirmButtonLabel,
                iconId,
                cardLabel);
    }

    @Override
    public void onPromptDismissed() {
        if (mNativeCardExpirationDateFixFlowViewAndroid == null) {
            return;
        }
        JniUniquePtr<NativeCardExpirationDateFixFlowViewAndroid> nativePtr =
                mNativeCardExpirationDateFixFlowViewAndroid;
        // Clear the native pointer before calling destroy() so any callbacks
        // triggered during dismissal are ignored.
        mNativeCardExpirationDateFixFlowViewAndroid = null;
        nativePtr.destroy();
    }

    @Override
    public void onUserAcceptExpirationDate(String month, String year) {
        if (mNativeCardExpirationDateFixFlowViewAndroid == null) {
            return;
        }
        AutofillExpirationDateFixFlowBridgeJni.get()
                .onUserAccept(mNativeCardExpirationDateFixFlowViewAndroid, month, year);
    }

    @Override
    public void onUserDismiss() {
        if (mNativeCardExpirationDateFixFlowViewAndroid == null) {
            return;
        }
        AutofillExpirationDateFixFlowBridgeJni.get()
                .onUserDismiss(mNativeCardExpirationDateFixFlowViewAndroid);
    }

    /* no-op. Legal lines aren't set. */
    @Override
    public void onLinkClicked(String url) {}

    /** Shows a prompt for expiration date fix flow. */
    @CalledByNative
    @VisibleForTesting
    void show(WindowAndroid windowAndroid) {
        Activity activity = windowAndroid.getActivity().get();
        ModalDialogManager modalDialogManager = windowAndroid.getModalDialogManager();
        if (activity == null
                || activity.isFinishing()
                || activity.isDestroyed()
                || modalDialogManager == null) {
            // Clean up the native counterpart. Post the dismissal to allow the native
            // caller to finish execution before we attempt to delete it.
            PostTask.postTask(TaskTraits.UI_DEFAULT, this::onPromptDismissed);
            return;
        }

        mExpirationDateFixFlowPrompt =
                AutofillExpirationDateFixFlowPrompt.createAsMessageFixFlowPrompt(
                        activity, this, mTitle, mIconId, mCardLabel, mConfirmButtonLabel);
        mExpirationDateFixFlowPrompt.show(activity, modalDialogManager);
    }

    /** Dismisses the prompt without returning any user response. */
    @CalledByNative
    private void dismiss() {
        if (mExpirationDateFixFlowPrompt != null) {
            mExpirationDateFixFlowPrompt.dismiss(DialogDismissalCause.DISMISSED_BY_NATIVE);
        }
    }

    @JniType("::autofill::CardExpirationDateFixFlowViewAndroid")
    interface NativeCardExpirationDateFixFlowViewAndroid extends JniTypeToken {}

    @NativeMethods
    interface Natives {
        void onUserAccept(
                JniPtr<NativeCardExpirationDateFixFlowViewAndroid> self,
                @JniType("std::u16string") String month,
                @JniType("std::u16string") String year);

        void onUserDismiss(JniPtr<NativeCardExpirationDateFixFlowViewAndroid> self);
    }
}
