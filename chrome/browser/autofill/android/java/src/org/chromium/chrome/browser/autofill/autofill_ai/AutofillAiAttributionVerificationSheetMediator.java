// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.autofill_ai;

import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.ATTRIBUTES;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.DISMISS_HANDLER;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.ON_ACTION_CLICKED;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.SUBTITLE;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.TITLE;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetCoordinator.Delegate;
import org.chromium.components.autofill.AutofillAiVerificationDecision;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.List;

/** Mediator handling presentation and lifecycle for the attribution verification bottom sheet. */
@NullMarked
/*package*/ class AutofillAiAttributionVerificationSheetMediator {
    private final BottomSheetController mBottomSheetController;
    private final BottomSheetContent mBottomSheetContent;
    private final PropertyModel mModel;
    private final Delegate mDelegate;
    private boolean mIsShowing;

    AutofillAiAttributionVerificationSheetMediator(
            BottomSheetController bottomSheetController,
            BottomSheetContent bottomSheetContent,
            Delegate delegate) {
        mBottomSheetController = bottomSheetController;
        mBottomSheetContent = bottomSheetContent;
        mDelegate = delegate;
        mModel =
                new PropertyModel.Builder(AutofillAiAttributionVerificationSheetProperties.ALL_KEYS)
                        .with(DISMISS_HANDLER, this::onDismissed)
                        .with(ON_ACTION_CLICKED, this::onActionClicked)
                        .build();
    }

    PropertyModel getModel() {
        return mModel;
    }

    void requestShowContent(
            String title, String subtitle, List<EntityAttributeUpdateDetails> attributes) {
        if (mIsShowing) {
            return;
        }
        mIsShowing = true;
        mModel.set(TITLE, title);
        mModel.set(SUBTITLE, subtitle);
        mModel.set(ATTRIBUTES, attributes);
        @ShowContentResult
        int result =
                mBottomSheetController.requestShowContentWithResult(
                        mBottomSheetContent, /* animate= */ true);
        if (result == ShowContentResult.SHOWN) {
            if (!mIsShowing) {
                return;
            }
            mBottomSheetController.expandSheet();
            return;
        }
        if (result == ShowContentResult.QUEUED) {
            // Retract from the queue before notifying dismissal so it cannot reappear later.
            mBottomSheetController.hideContent(mBottomSheetContent, /* animate= */ false);
        }
        onDismissed();
    }

    void destroy() {
        if (!mIsShowing) {
            return;
        }
        mIsShowing = false;
        mBottomSheetController.hideContent(mBottomSheetContent, /* animate= */ false);
    }

    private void onActionClicked(@AutofillAiVerificationDecision int decision) {
        if (!mIsShowing) {
            return;
        }
        mIsShowing = false;
        mBottomSheetController.hideContent(
                mBottomSheetContent, /* animate= */ true, StateChangeReason.INTERACTION_COMPLETE);
        mDelegate.onDecision(decision);
    }

    private void onDismissed() {
        if (!mIsShowing) {
            return;
        }
        mIsShowing = false;
        mDelegate.onDecision(AutofillAiVerificationDecision.DISMISS);
    }
}
