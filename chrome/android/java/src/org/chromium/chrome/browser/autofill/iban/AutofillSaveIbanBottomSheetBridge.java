// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.iban;

import android.content.Context;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinator;
import org.chromium.chrome.browser.autofill.anchored_dialog.AnchoredDialogCoordinatorProvider;
import org.chromium.chrome.browser.layouts.LayoutManagerProvider;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.autofill.payments.AutofillSaveIbanUiInfo;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.ui.base.WindowAndroid;

/** JNI wrapper to trigger Android bottom sheet prompting the user to save their IBAN locally. */
@JNINamespace("autofill")
@NullMarked
public class AutofillSaveIbanBottomSheetBridge
        implements AutofillSaveIbanBottomSheetCoordinator.NativeDelegate {
    @JniType("::autofill::AutofillSaveIbanBottomSheetBridge")
    interface NativeAutofillSaveIbanBottomSheetBridge extends JniTypeToken {}

    private @Nullable JniRawPtr<NativeAutofillSaveIbanBottomSheetBridge>
            mNativeAutofillSaveIbanBottomSheetBridge;
    private final @Nullable BottomSheetController mBottomSheetController;
    private final @Nullable AnchoredDialogCoordinator mAnchoredDialogCoordinator;
    private final @Nullable Context mContext;
    private final @Nullable LayoutStateProvider mLayoutStateProvider;
    private final TabModel mTabModel;
    private @Nullable AutofillSaveIbanBottomSheetCoordinator mCoordinator;

    /**
     * Creates the bridge.
     *
     * @param nativeAutofillSaveIbanBottomSheetBridge The bridge to trigger UI flow events
     *     (OnUiCanceled, OnUiAccepted, etc.).
     * @param window The window where the bottom sheet should be shown.
     * @param tabModel The TabModel used to detect when the bottom sheet needs to be hidden after a
     *     tab change.
     */
    @CalledByNative
    @VisibleForTesting
    /*package*/ AutofillSaveIbanBottomSheetBridge(
            JniRawPtr<NativeAutofillSaveIbanBottomSheetBridge>
                    nativeAutofillSaveIbanBottomSheetBridge,
            WindowAndroid window,
            TabModel tabModel) {
        mNativeAutofillSaveIbanBottomSheetBridge = nativeAutofillSaveIbanBottomSheetBridge;
        mBottomSheetController = BottomSheetControllerProvider.from(window);
        mAnchoredDialogCoordinator = AnchoredDialogCoordinatorProvider.from(window);
        mContext = window.getContext().get();
        mLayoutStateProvider = LayoutManagerProvider.from(window);
        mTabModel = tabModel;
    }

    /**
     * Requests to show the bottom sheet. Called via JNI from C++.
     *
     * @param uiInfo An object providing UI resources to the bottom sheet view.
     * @return Whether a prompt was created. If false, no UI callback (onUiAccepted, onUiCanceled or
     *     onUiIgnored) will ever be sent to native for this request.
     */
    @CalledByNative
    public boolean requestShowContent(AutofillSaveIbanUiInfo uiInfo) {
        if (mNativeAutofillSaveIbanBottomSheetBridge == null
                || mBottomSheetController == null
                || mAnchoredDialogCoordinator == null
                || mContext == null
                || mLayoutStateProvider == null) {
            // Likely only to happen when Chrome's window is being closed.
            return false;
        }

        mCoordinator =
                new AutofillSaveIbanBottomSheetCoordinator(
                        this,
                        uiInfo,
                        mContext,
                        mBottomSheetController,
                        mAnchoredDialogCoordinator,
                        mLayoutStateProvider,
                        mTabModel);
        mCoordinator.requestShowContent();
        return true;
    }

    /** Requests to hide the bottom sheet if showing. */
    @CalledByNative
    public void hide() {
        if (mNativeAutofillSaveIbanBottomSheetBridge == null) return;
        if (mCoordinator == null) return;
        mCoordinator.destroy(BottomSheetController.StateChangeReason.INTERACTION_COMPLETE);
    }

    @CalledByNative
    @VisibleForTesting
    /*package*/ void destroy() {
        if (mNativeAutofillSaveIbanBottomSheetBridge != null) {
            mNativeAutofillSaveIbanBottomSheetBridge.release();
            mNativeAutofillSaveIbanBottomSheetBridge = null;
        }
        if (mCoordinator == null) return;
        mCoordinator.destroy(BottomSheetController.StateChangeReason.NONE);
        mCoordinator = null;
    }

    /**
     * Called when the save button has been clicked.
     *
     * @param userProvidedNickname The nickname provided by the user when the "Save" button is
     *     clicked.
     */
    @Override
    public void onUiAccepted(String userProvidedNickname) {
        if (mNativeAutofillSaveIbanBottomSheetBridge != null) {
            AutofillSaveIbanBottomSheetBridgeJni.get()
                    .onUiAccepted(mNativeAutofillSaveIbanBottomSheetBridge, userProvidedNickname);
        }
    }

    /** Called when the cancel button is clicked or bottom sheet dismissed (e.g. back press). */
    @Override
    public void onUiCanceled() {
        if (mNativeAutofillSaveIbanBottomSheetBridge != null) {
            AutofillSaveIbanBottomSheetBridgeJni.get()
                    .onUiCanceled(mNativeAutofillSaveIbanBottomSheetBridge);
        }
    }

    /** Called when the the bottom sheet is hidden without interaction with the bottom sheet. */
    @Override
    public void onUiIgnored() {
        if (mNativeAutofillSaveIbanBottomSheetBridge != null) {
            AutofillSaveIbanBottomSheetBridgeJni.get()
                    .onUiIgnored(mNativeAutofillSaveIbanBottomSheetBridge);
        }
    }

    @NativeMethods
    public interface Natives {
        void onUiAccepted(
                JniPtr<NativeAutofillSaveIbanBottomSheetBridge> self,
                @JniType("std::u16string") String userProvidedNickname);

        void onUiCanceled(JniPtr<NativeAutofillSaveIbanBottomSheetBridge> self);

        void onUiIgnored(JniPtr<NativeAutofillSaveIbanBottomSheetBridge> self);
    }
}
