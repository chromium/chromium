// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.save_card;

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
import org.chromium.components.autofill.payments.AutofillSaveCardUiInfo;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.ui.base.WindowAndroid;

/**
 * Bridge class providing an entry point for autofill client to trigger the save card bottom sheet.
 */
@JNINamespace("autofill")
@NullMarked
public class AutofillSaveCardBottomSheetBridge
        implements AutofillSaveCardBottomSheetCoordinator.NativeDelegate {
    @JniType("::autofill::AutofillSaveCardBottomSheetBridge")
    interface NativeAutofillSaveCardBottomSheetBridge extends JniTypeToken {}

    private @Nullable JniRawPtr<NativeAutofillSaveCardBottomSheetBridge>
            mNativeAutofillSaveCardBottomSheetBridge;
    private final TabModel mTabModel;
    private final @Nullable Context mContext;
    private final @Nullable BottomSheetController mBottomSheetController;
    private final @Nullable AnchoredDialogCoordinator mAnchoredDialogCoordinator;
    private final @Nullable LayoutStateProvider mLayoutStateProvider;
    private @Nullable AutofillSaveCardBottomSheetCoordinator mCoordinator;

    @CalledByNative
    @VisibleForTesting
    /*package*/ AutofillSaveCardBottomSheetBridge(
            JniRawPtr<NativeAutofillSaveCardBottomSheetBridge>
                    nativeAutofillSaveCardBottomSheetBridge,
            @JniType("ui::WindowAndroid*") WindowAndroid window,
            @JniType("TabModel*") TabModel tabModel) {
        mNativeAutofillSaveCardBottomSheetBridge = nativeAutofillSaveCardBottomSheetBridge;
        mTabModel = tabModel;
        mContext = window.getContext().get();
        mBottomSheetController = BottomSheetControllerProvider.from(window);
        mAnchoredDialogCoordinator = AnchoredDialogCoordinatorProvider.from(window);
        mLayoutStateProvider = LayoutManagerProvider.from(window);
    }

    /**
     * Requests to show the bottom sheet.
     *
     * <p>The bottom sheet may not be shown in some cases. See {@link
     * BottomSheetController#requestShowContentWithResult}.
     *
     * @param uiInfo An object providing text and images to the bottom sheet view.
     * @param skipLoadingForFixFlow When true, loading is skipped due to the fix flow.
     * @return Whether the prompt is shown. If false, no UI callback (onUiShown, onUiAccepted,
     *     onUiCanceled or onUiIgnored) will ever be sent to native for this request.
     */
    @CalledByNative
    public boolean requestShowContent(
            AutofillSaveCardUiInfo uiInfo, boolean skipLoadingForFixFlow) {
        if (mNativeAutofillSaveCardBottomSheetBridge == null
                || mContext == null
                || mBottomSheetController == null
                || mAnchoredDialogCoordinator == null
                || mLayoutStateProvider == null) {
            // Likely only to happen when Chrome's window is being closed.
            return false;
        }

        AutofillSaveCardBottomSheetCoordinator coordinator =
                new AutofillSaveCardBottomSheetCoordinator(
                        mContext,
                        uiInfo,
                        skipLoadingForFixFlow,
                        mBottomSheetController,
                        mAnchoredDialogCoordinator,
                        mLayoutStateProvider,
                        mTabModel,
                        /* delegate= */ this);
        if (!coordinator.requestShowContent()) {
            // E.g. the omnibox is focused, or the sheet of an earlier prompt is still showing the
            // upload progress. Keep `mCoordinator`, so that hide() still reaches that sheet.
            return false;
        }
        mCoordinator = coordinator;
        return true;
    }

    /**
     * Requests to hide the bottom sheet if showing. The hide reason
     * BottomSheetController.StateChangeReason.INTERACTION_COMPLETE will be used.
     */
    @CalledByNative
    public void hide() {
        if (mNativeAutofillSaveCardBottomSheetBridge == null) return;
        if (mCoordinator == null) return;
        AutofillSaveCardBottomSheetCoordinator coordinator = mCoordinator;
        mCoordinator = null;
        coordinator.hide(BottomSheetController.StateChangeReason.INTERACTION_COMPLETE);
    }

    /** Called when the bottom sheet has been shown. */
    @Override
    public void onUiShown() {
        if (mNativeAutofillSaveCardBottomSheetBridge == null) return;
        AutofillSaveCardBottomSheetBridgeJni.get()
                .onUiShown(mNativeAutofillSaveCardBottomSheetBridge);
    }

    /** Called when the confirm button has been clicked. */
    @Override
    public void onUiAccepted() {
        if (mNativeAutofillSaveCardBottomSheetBridge == null) return;
        AutofillSaveCardBottomSheetBridgeJni.get()
                .onUiAccepted(mNativeAutofillSaveCardBottomSheetBridge);
    }

    /** Called when the cancel button is pushed or bottom sheet dismissed (e.g. back press). */
    @Override
    public void onUiCanceled() {
        if (mNativeAutofillSaveCardBottomSheetBridge == null) return;
        AutofillSaveCardBottomSheetBridgeJni.get()
                .onUiCanceled(mNativeAutofillSaveCardBottomSheetBridge);
    }

    /** Called when the the bottom sheet is hidden without interaction with the bottom sheet. */
    @Override
    public void onUiIgnored() {
        if (mNativeAutofillSaveCardBottomSheetBridge == null) return;
        AutofillSaveCardBottomSheetBridgeJni.get()
                .onUiIgnored(mNativeAutofillSaveCardBottomSheetBridge);
    }

    @CalledByNative
    @VisibleForTesting
    /*package*/ void destroy() {
        if (mNativeAutofillSaveCardBottomSheetBridge != null) {
            mNativeAutofillSaveCardBottomSheetBridge.release();
            mNativeAutofillSaveCardBottomSheetBridge = null;
        }
        if (mCoordinator == null) return;
        mCoordinator.hide(BottomSheetController.StateChangeReason.NONE);
        mCoordinator = null;
    }

    @NativeMethods
    interface Natives {
        void onUiShown(JniPtr<NativeAutofillSaveCardBottomSheetBridge> self);

        void onUiAccepted(JniPtr<NativeAutofillSaveCardBottomSheetBridge> self);

        void onUiCanceled(JniPtr<NativeAutofillSaveCardBottomSheetBridge> self);

        void onUiIgnored(JniPtr<NativeAutofillSaveCardBottomSheetBridge> self);
    }
}
