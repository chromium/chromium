// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.password_manager;

import android.app.Activity;
import android.view.View;

import androidx.annotation.DrawableRes;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncherImpl;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManagerSupplier;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorSupplier;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;

/** JNI call glue between the native password manager CredentialLeak class and Java objects. */
@NullMarked
public class CredentialLeakDialogBridge {
    @JniType("::CredentialLeakDialogViewAndroid")
    interface NativeCredentialLeakDialogViewAndroid extends JniTypeToken {}

    private @Nullable JniRawPtr<NativeCredentialLeakDialogViewAndroid>
            mNativeCredentialLeakDialogViewAndroid;
    private final PasswordManagerDialogCoordinator mCredentialLeakDialog;
    private final WindowAndroid mWindowAndroid;

    private CredentialLeakDialogBridge(
            WindowAndroid windowAndroid,
            JniRawPtr<NativeCredentialLeakDialogViewAndroid> nativeCredentialLeakDialogViewAndroid,
            ModalDialogManager modalDialogManager,
            View contentView) {
        mNativeCredentialLeakDialogViewAndroid = nativeCredentialLeakDialogViewAndroid;
        mWindowAndroid = windowAndroid;

        BrowserControlsManager browserControlsManager =
                BrowserControlsManagerSupplier.getValueOrNullFrom(windowAndroid);
        mCredentialLeakDialog =
                new PasswordManagerDialogCoordinator(
                        modalDialogManager, contentView, browserControlsManager);
    }

    /**
     * Creates a {@link CredentialLeakDialogBridge} for the given window.
     *
     * @param windowAndroid The {@link WindowAndroid} hosting the dialog.
     * @param nativeDialog Pointer to the native {@code CredentialLeakDialogViewAndroid}. Released
     *     if creation fails.
     * @return The created bridge, or {@code null} if the window has no {@link ModalDialogManager},
     *     live {@link Activity}, or content view.
     */
    @CalledByNative
    public static @Nullable CredentialLeakDialogBridge create(
            @JniType("ui::WindowAndroid*") WindowAndroid windowAndroid,
            JniRawPtr<NativeCredentialLeakDialogViewAndroid> nativeDialog) {
        ModalDialogManager modalDialogManager = windowAndroid.getModalDialogManager();
        Activity activity = getLiveActivity(windowAndroid);
        View contentView = activity != null ? activity.findViewById(android.R.id.content) : null;
        if (modalDialogManager == null || contentView == null) {
            nativeDialog.release();
            return null;
        }
        return new CredentialLeakDialogBridge(
                windowAndroid, nativeDialog, modalDialogManager, contentView);
    }

    /**
     * Initializes and displays the credential leak warning dialog.
     *
     * @param credentialLeakTitle Title displayed in the dialog.
     * @param credentialLeakDetails Explanation text displayed in the dialog.
     * @param positiveButton Label for the primary action button.
     * @param negativeButton Optional label for the secondary action button, or {@code null} to omit
     *     it.
     * @return {@code true} if the dialog was shown, or {@code false} if the hosting {@link
     *     Activity} is no longer live.
     */
    @CalledByNative
    public boolean showDialog(
            @JniType("std::u16string") String credentialLeakTitle,
            @JniType("std::u16string") String credentialLeakDetails,
            @JniType("std::u16string") String positiveButton,
            @JniType("std::optional<std::u16string>") @Nullable String negativeButton) {
        Activity activity = getLiveActivity(mWindowAndroid);
        if (activity == null) return false;

        @DrawableRes int headerDrawableId;
        headerDrawableId = R.drawable.password_check_header_red;

        PasswordManagerDialogContents contents =
                createDialogContents(
                        credentialLeakTitle,
                        credentialLeakDetails,
                        headerDrawableId,
                        positiveButton,
                        negativeButton);
        contents.setPrimaryButtonFilled(negativeButton != null);
        contents.setHelpButtonCallback(this::showHelpArticle);

        mCredentialLeakDialog.initialize(activity, contents);
        mCredentialLeakDialog.showDialog();
        return true;
    }

    private PasswordManagerDialogContents createDialogContents(
            String credentialLeakTitle,
            String credentialLeakDetails,
            int illustrationId,
            String positiveButton,
            @Nullable String negativeButton) {
        return new PasswordManagerDialogContents(
                credentialLeakTitle,
                credentialLeakDetails,
                illustrationId,
                positiveButton,
                negativeButton,
                this::onClick);
    }

    @CalledByNative
    @VisibleForTesting
    void destroy() {
        if (mNativeCredentialLeakDialogViewAndroid != null) {
            mNativeCredentialLeakDialogViewAndroid.release();
            mNativeCredentialLeakDialogViewAndroid = null;
        }
        mCredentialLeakDialog.dismissDialog(DialogDismissalCause.DISMISSED_BY_NATIVE);
    }

    private void onClick(@DialogDismissalCause int dismissalCause) {
        if (mNativeCredentialLeakDialogViewAndroid == null) return;
        switch (dismissalCause) {
            case DialogDismissalCause.POSITIVE_BUTTON_CLICKED:
                CredentialLeakDialogBridgeJni.get()
                        .accepted(mNativeCredentialLeakDialogViewAndroid);
                return;
            case DialogDismissalCause.NEGATIVE_BUTTON_CLICKED:
                CredentialLeakDialogBridgeJni.get()
                        .cancelled(mNativeCredentialLeakDialogViewAndroid);
                return;
            default:
                CredentialLeakDialogBridgeJni.get().closed(mNativeCredentialLeakDialogViewAndroid);
        }
    }

    private void showHelpArticle() {
        Activity activity = mWindowAndroid.getActivity().get();
        if (activity == null) return;

        Tab currentTab = TabModelSelectorSupplier.getCurrentTabFrom(mWindowAndroid);
        if (currentTab == null) return;

        Profile profile = currentTab.getProfile();
        HelpAndFeedbackLauncherImpl.getForProfile(profile)
                .show(
                        activity,
                        activity.getString(R.string.help_context_password_leak_detection),
                        null);
    }

    private static @Nullable Activity getLiveActivity(WindowAndroid windowAndroid) {
        Activity activity = windowAndroid.getActivity().get();
        if (activity == null || activity.isFinishing() || activity.isDestroyed()) {
            return null;
        }
        return activity;
    }

    @NativeMethods
    interface Natives {
        void accepted(JniPtr<NativeCredentialLeakDialogViewAndroid> self);

        void cancelled(JniPtr<NativeCredentialLeakDialogViewAndroid> self);

        void closed(JniPtr<NativeCredentialLeakDialogViewAndroid> self);
    }
}
