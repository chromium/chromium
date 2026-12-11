// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.email_verification;

import android.content.Context;
import android.text.SpannableString;
import android.text.Spanned;

import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.autofill.AutofillSheetUiController;
import org.chromium.components.autofill.EmailVerificationPermissionUiStatus;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.ChromeClickableSpan;

/**
 * Mediator class for the email verification UI.
 *
 * <p>This component shows a bottom sheet to let the user confirm or decline automatic email
 * verification.
 *
 * <p>This mediator sends UI events (onUiShown, onUiAccepted, onUiDismissed, onSettingsLinkClicked)
 * to the delegate.
 */
@NullMarked
/*package*/ class EmailVerificationBottomSheetMediator implements BottomSheetObserver {
    private final EmailVerificationBottomSheetContent mContent;
    private final AutofillSheetUiController mUiController;
    private final EmailVerificationBottomSheetCoordinator.Delegate mDelegate;
    private final PropertyModel mModel;
    private boolean mDismissed;

    /**
     * Creates the mediator.
     *
     * @param context The context for this component.
     * @param title The title text of the bottom sheet.
     * @param description The description text of the bottom sheet.
     * @param linkStart Start index (inclusive) of the clickable settings link in {@code
     *     description}.
     * @param linkEnd End index (exclusive) of the clickable settings link in {@code description}.
     * @param content The bottom sheet content to be shown.
     * @param uiController The controller to use for showing or hiding the content.
     * @param delegate The delegate to signal UI flow events to.
     */
    EmailVerificationBottomSheetMediator(
            Context context,
            String title,
            String description,
            int linkStart,
            int linkEnd,
            EmailVerificationBottomSheetContent content,
            AutofillSheetUiController uiController,
            EmailVerificationBottomSheetCoordinator.Delegate delegate) {
        mContent = content;
        mUiController = uiController;
        mDelegate = delegate;

        assert linkStart >= 0 && linkEnd > linkStart && linkEnd <= description.length();
        SpannableString formattedDescription = new SpannableString(description);
        if (linkStart >= 0 && linkEnd > linkStart && linkEnd <= description.length()) {
            formattedDescription.setSpan(
                    new ChromeClickableSpan(context, _ -> onSettingsLinkClicked()),
                    linkStart,
                    linkEnd,
                    Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }

        String confirmButtonLabel =
                context.getString(R.string.autofill_email_verifier_prompt_verify);
        String cancelButtonLabel =
                context.getString(R.string.autofill_email_verifier_prompt_not_now);

        mModel =
                new PropertyModel.Builder(EmailVerificationBottomSheetProperties.ALL_KEYS)
                        .with(EmailVerificationBottomSheetProperties.TITLE, title)
                        .with(
                                EmailVerificationBottomSheetProperties.DESCRIPTION,
                                formattedDescription)
                        .with(
                                EmailVerificationBottomSheetProperties.CONFIRM_BUTTON_LABEL,
                                confirmButtonLabel)
                        .with(
                                EmailVerificationBottomSheetProperties.CANCEL_BUTTON_LABEL,
                                cancelButtonLabel)
                        .with(
                                EmailVerificationBottomSheetProperties.ON_CONFIRM_CLICKED,
                                this::onAccepted)
                        .with(
                                EmailVerificationBottomSheetProperties.ON_CANCEL_CLICKED,
                                this::onDeclined)
                        .with(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE, false)
                        .build();
    }

    PropertyModel getModel() {
        return mModel;
    }

    /** Requests to show the bottom sheet content. */
    void requestShowContent() {
        @ShowContentResult
        int result = mUiController.requestShowContentWithResult(mContent, /* animate= */ true);
        if (result == ShowContentResult.SHOWN) {
            mUiController.addObserver(this);
            mDelegate.onUiShown();
        } else if (result == ShowContentResult.QUEUED) {
            // Retract queued content before notifying dismissal so it cannot remain in the
            // controller's queue unobserved.
            hideContent(
                    /* animate= */ false,
                    StateChangeReason.NONE,
                    EmailVerificationPermissionUiStatus.OTHER);
        } else {
            notifyDismissed(EmailVerificationPermissionUiStatus.OTHER);
        }
    }

    public void onAccepted() {
        // The confirm button stays enabled (but non-clickable) while loading, so guard against
        // repeated accepts.
        if (mModel.get(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE)) return;
        mModel.set(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE, true);
        mDelegate.onUiAccepted();
    }

    public void onDeclined() {
        hideContent(
                /* animate= */ true,
                StateChangeReason.INTERACTION_COMPLETE,
                EmailVerificationPermissionUiStatus.DECLINED);
    }

    @VisibleForTesting
    void onSettingsLinkClicked() {
        if (mDismissed) return;
        mDelegate.onSettingsLinkClicked();
    }

    @Override
    public void onSheetClosed(@StateChangeReason int reason) {
        mUiController.removeObserver(this);
        mModel.set(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE, false);
        @EmailVerificationPermissionUiStatus int status;
        switch (reason) {
            case StateChangeReason.BACK_PRESS:
            case StateChangeReason.SWIPE:
            case StateChangeReason.TAP_SCRIM:
                status = EmailVerificationPermissionUiStatus.USER_ABORTED;
                break;
            case StateChangeReason.NAVIGATION:
            case StateChangeReason.COMPOSITED_UI:
            case StateChangeReason.VR:
            case StateChangeReason.PROMOTE_TAB:
            case StateChangeReason.OMNIBOX_FOCUS:
                status = EmailVerificationPermissionUiStatus.TAB_GONE;
                break;
            default:
                status = EmailVerificationPermissionUiStatus.OTHER;
                break;
        }
        notifyDismissed(status);
    }

    private void notifyDismissed(@EmailVerificationPermissionUiStatus int reason) {
        if (mDismissed) return;
        mDismissed = true;
        mDelegate.onUiDismissed(reason);
    }

    private void hideContent(
            boolean animate,
            @StateChangeReason int hideReason,
            @EmailVerificationPermissionUiStatus int status) {
        mUiController.removeObserver(this);
        mUiController.hideContent(mContent, animate, hideReason);
        mModel.set(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE, false);
        notifyDismissed(status);
    }

    /** Hides the bottom sheet (if showing). */
    void hide() {
        if (mDismissed) {
            return;
        }
        boolean wasLoading = mModel.get(EmailVerificationBottomSheetProperties.SHOW_LOADING_STATE);
        hideContent(
                /* animate= */ true,
                StateChangeReason.INTERACTION_COMPLETE,
                wasLoading
                        ? EmailVerificationPermissionUiStatus.ALLOWED
                        : EmailVerificationPermissionUiStatus.OTHER);
    }

    /** Destroys this component immediately, dismissing the bottom sheet without animation. */
    void destroy() {
        hideContent(
                /* animate= */ false,
                StateChangeReason.NONE,
                EmailVerificationPermissionUiStatus.OTHER);
    }
}
