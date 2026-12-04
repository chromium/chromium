// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.email_verification;

import static org.chromium.chrome.browser.autofill.email_verification.EmailVerificationBottomSheetProperties.CANCEL_BUTTON_LABEL;
import static org.chromium.chrome.browser.autofill.email_verification.EmailVerificationBottomSheetProperties.CONFIRM_BUTTON_LABEL;
import static org.chromium.chrome.browser.autofill.email_verification.EmailVerificationBottomSheetProperties.DESCRIPTION;
import static org.chromium.chrome.browser.autofill.email_verification.EmailVerificationBottomSheetProperties.ON_CANCEL_CLICKED;
import static org.chromium.chrome.browser.autofill.email_verification.EmailVerificationBottomSheetProperties.ON_CONFIRM_CLICKED;
import static org.chromium.chrome.browser.autofill.email_verification.EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE;
import static org.chromium.chrome.browser.autofill.email_verification.EmailVerificationBottomSheetProperties.TITLE;

import android.view.View;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.R;
import org.chromium.ui.UiUtils;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

/** View binder for the email verification bottom sheet. */
@NullMarked
/*package*/ class EmailVerificationBottomSheetViewBinder {
    static void bind(
            PropertyModel model, EmailVerificationBottomSheetView view, PropertyKey propertyKey) {
        if (propertyKey == TITLE) {
            view.mTitle.setText(model.get(TITLE));
        } else if (propertyKey == DESCRIPTION) {
            view.mDescription.setText(model.get(DESCRIPTION));
            // TextViewWithClickableSpans enables long-clickable in init(); clear it so TalkBack
            // does not expose plain descriptions without links as long-clickable.
            view.mDescription.setLongClickable(false);
            UiUtils.maybeSetLinkMovementMethod(view.mDescription);
        } else if (propertyKey == CONFIRM_BUTTON_LABEL) {
            view.mConfirmButton.setText(model.get(CONFIRM_BUTTON_LABEL));
        } else if (propertyKey == CANCEL_BUTTON_LABEL) {
            view.mCancelButton.setText(model.get(CANCEL_BUTTON_LABEL));
        } else if (propertyKey == ON_CONFIRM_CLICKED) {
            view.mConfirmButton.setOnClickListener(_ -> model.get(ON_CONFIRM_CLICKED).run());
        } else if (propertyKey == ON_CANCEL_CLICKED) {
            view.mCancelButton.setOnClickListener(_ -> model.get(ON_CANCEL_CLICKED).run());
        } else if (propertyKey == SHOW_LOADING_STATE) {
            boolean isLoading = model.get(SHOW_LOADING_STATE);
            // Keep the confirm button's size and color while loading: hide its label and show a
            // spinner inside it instead of disabling it (which would grey it out).
            view.mConfirmButton.setClickable(!isLoading);
            view.mConfirmButton.setTextScaleX(isLoading ? 0f : 1f);
            view.mConfirmButton.setContentDescription(
                    isLoading
                            ? view.mContentView
                                    .getContext()
                                    .getString(R.string.email_verification_loading)
                            : null);
            view.mConfirmButtonSpinner.setVisibility(isLoading ? View.VISIBLE : View.GONE);
            view.mCancelButton.setEnabled(!isLoading);
        } else {
            assert false : "Unhandled property key: " + propertyKey;
        }
    }

    private EmailVerificationBottomSheetViewBinder() {}
}
