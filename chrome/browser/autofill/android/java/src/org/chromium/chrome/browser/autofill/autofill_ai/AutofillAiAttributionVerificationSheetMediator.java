// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.autofill_ai;

import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.ATTRIBUTES;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.DISMISS_HANDLER;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.ON_CONFIRM_CLICKED;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.ON_REMOVE_CLICKED;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.SUBTITLE;
import static org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetProperties.TITLE;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.autofill.autofill_ai.AutofillAiAttributionVerificationSheetCoordinator.Delegate;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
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
                        .with(ON_CONFIRM_CLICKED, () -> handleAction(mDelegate::onConfirmed))
                        .with(ON_REMOVE_CLICKED, () -> handleAction(mDelegate::onRemoved))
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
        if (!mBottomSheetController.requestShowContent(mBottomSheetContent, /* animate= */ true)) {
            mBottomSheetController.hideContent(mBottomSheetContent, /* animate= */ false);
            onDismissed();
            return;
        }
        if (!mIsShowing) {
            return;
        }
        mBottomSheetController.expandSheet();
    }

    void destroy() {
        if (!mIsShowing) {
            return;
        }
        mIsShowing = false;
        mBottomSheetController.hideContent(mBottomSheetContent, /* animate= */ false);
    }

    private void handleAction(Runnable delegateAction) {
        if (!mIsShowing) {
            return;
        }
        mIsShowing = false;
        mBottomSheetController.hideContent(
                mBottomSheetContent, /* animate= */ true, StateChangeReason.INTERACTION_COMPLETE);
        delegateAction.run();
    }

    private void onDismissed() {
        if (!mIsShowing) {
            return;
        }
        mIsShowing = false;
        mDelegate.onDismissed();
    }
}
