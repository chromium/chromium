// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.mandatory_reauth;

import android.content.Context;

import org.chromium.build.annotations.NullMarked;
import org.chromium.components.autofill.PaymentsUiClosedReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;

/**
 * Creates the model, and the view, and connects them. It also executes the commands from the native
 * controller.
 */
@NullMarked
class MandatoryReauthOptInBottomSheetCoordinator
        implements MandatoryReauthOptInBottomSheetComponent {
    private final BottomSheetController mController;
    private final MandatoryReauthOptInBottomSheetComponent.Delegate mDelegate;
    private final MandatoryReauthOptInBottomSheet mView;
    private final BottomSheetObserver mObserver =
            new BottomSheetObserver() {
                @Override
                public void onSheetClosed(@StateChangeReason int reason) {
                    if (mController.getCurrentSheetContent() != mView) {
                        return;
                    }
                    switch (reason) {
                        case StateChangeReason.BACK_PRESS: // Intentional fallthrough.
                        case StateChangeReason.SWIPE: // Intentional fallthrough.
                        case StateChangeReason.TAP_SCRIM:
                            mDelegate.onClosed(PaymentsUiClosedReason.CLOSED);
                            break;
                        case StateChangeReason.NAVIGATION: // Intentional fallthrough.
                        case StateChangeReason.COMPOSITED_UI: // Intentional fallthrough.
                        case StateChangeReason.VR: // Intentional fallthrough.
                        case StateChangeReason.PROMOTE_TAB: // Intentional fallthrough.
                        case StateChangeReason.OMNIBOX_FOCUS: // Intentional fallthrough.
                        case StateChangeReason.NONE:
                            mDelegate.onClosed(PaymentsUiClosedReason.NOT_INTERACTED);
                            break;
                    }
                    mController.removeObserver(this);
                }
            };

    MandatoryReauthOptInBottomSheetCoordinator(
            Context context,
            BottomSheetController controller,
            MandatoryReauthOptInBottomSheetComponent.Delegate delegate) {
        mController = controller;
        mDelegate = delegate;
        mView = new MandatoryReauthOptInBottomSheet(context, this::close);
    }

    @Override
    public boolean show() {
        @ShowContentResult
        int result = mController.requestShowContentWithResult(mView, /* animate= */ true);
        if (result == ShowContentResult.SHOWN || result == ShowContentResult.QUEUED) {
            mController.addObserver(mObserver);
            return true;
        }
        return false;
    }

    @Override
    public void close(@PaymentsUiClosedReason int closedReason) {
        @StateChangeReason int hideReason;
        switch (closedReason) {
            case PaymentsUiClosedReason.ACCEPTED: // Intentional fallthrough.
            case PaymentsUiClosedReason.CANCELLED:
                hideReason = StateChangeReason.INTERACTION_COMPLETE;
                break;
            case PaymentsUiClosedReason.NOT_INTERACTED:
                hideReason = StateChangeReason.NONE;
                break;
            default:
                assert false;
                return;
        }
        mController.removeObserver(mObserver);
        mController.hideContent(mView, /* animate= */ true, hideReason);
        mDelegate.onClosed(closedReason);
    }
}
