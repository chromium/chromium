// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.enterprise.connectors.analysis;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.text.Editable;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.method.LinkMovementMethod;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.EditText;
import android.widget.TextView;

import com.google.android.material.progressindicator.CircularProgressIndicator;

import org.jni_zero.CalledByNative;
import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.base.JniOnceCallback;
import org.chromium.base.JniRepeatingCallback;
import org.chromium.base.JniRepeatingRunnable;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.SimpleModalDialogController;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.ChromeClickableSpan;
import org.chromium.ui.text.EmptyTextWatcher;

/**
 * Java counterpart of the native {@code ContentAnalysisDialogDelegateAndroid}. Shows the tab-modal
 * dialog displayed while enterprise content analysis is pending and to show its result. All text
 * and state is computed natively; this class only renders it and reports user interactions back.
 *
 * <p>An instance is single-use: once its dialog is dismissed for any reason, native drops it and
 * creates a new one from its own state if the dialog needs to be shown again (ex: after the tab was
 * switched away from and back).
 */
@JNINamespace("enterprise_connectors")
@NullMarked
public class ContentAnalysisDialogBridge {
    private final ModalDialogManager mModalDialogManager;
    private final Context mContext;
    private final PropertyModel mModel;

    private final View mContentView;
    private final int mUntitledTopPaddingPx;
    private final int mTitledTopPaddingPx;
    private final CircularProgressIndicator mSpinner;
    private final TextView mMessage;
    private final TextView mLearnMoreLink;
    private final TextView mJustificationLabel;
    private final EditText mJustification;
    private final TextView mJustificationLength;

    /** Native callbacks, cleared once the dialog is dismissed or destroyed. */
    private @Nullable JniOnceCallback<Integer> mOnDismissed;

    private @Nullable JniRepeatingCallback<String> mOnJustificationChanged;
    private @Nullable JniRepeatingCallback<Integer> mOnMessageLinkClicked;
    private @Nullable JniRepeatingRunnable mOnLearnMoreLinkClicked;

    /** Whether the dialog is currently shown by {@link #mModalDialogManager}. */
    private boolean mShowing;

    @CalledByNative
    ContentAnalysisDialogBridge(
            WindowAndroid window,
            Context context,
            @JniType("base::OnceCallback<void(ui::ModalDialogWrapper::DismissalCause)>&&")
                    JniOnceCallback<Integer> onDismissed,
            @JniType("base::RepeatingCallback<void(std::u16string)>")
                    JniRepeatingCallback<String> onJustificationChanged,
            @JniType("base::RepeatingCallback<void(int32_t)>")
                    JniRepeatingCallback<Integer> onMessageLinkClicked,
            @JniType("base::RepeatingClosure") JniRepeatingRunnable onLearnMoreLinkClicked) {
        mModalDialogManager = assumeNonNull(window.getModalDialogManager());
        mContext = context;
        mOnDismissed = onDismissed;
        mOnJustificationChanged = onJustificationChanged;
        mOnMessageLinkClicked = onMessageLinkClicked;
        mOnLearnMoreLinkClicked = onLearnMoreLinkClicked;

        mContentView = LayoutInflater.from(context).inflate(R.layout.content_analysis_dialog, null);
        mUntitledTopPaddingPx = mContentView.getPaddingTop();
        mTitledTopPaddingPx =
                context.getResources().getDimensionPixelSize(R.dimen.dialog_padding_top);
        mSpinner = mContentView.findViewById(R.id.content_analysis_spinner);
        mMessage = mContentView.findViewById(R.id.content_analysis_message);
        mLearnMoreLink = mContentView.findViewById(R.id.content_analysis_learn_more);
        mJustificationLabel = mContentView.findViewById(R.id.content_analysis_justification_label);
        mJustification = mContentView.findViewById(R.id.content_analysis_justification);
        mJustificationLength =
                mContentView.findViewById(R.id.content_analysis_justification_length);

        mMessage.setMovementMethod(LinkMovementMethod.getInstance());
        mLearnMoreLink.setOnClickListener(
                view -> {
                    if (mOnLearnMoreLinkClicked != null) mOnLearnMoreLinkClicked.run();
                });

        mJustification.addTextChangedListener(
                new EmptyTextWatcher() {
                    @Override
                    public void afterTextChanged(Editable s) {
                        if (mOnJustificationChanged != null) {
                            mOnJustificationChanged.onResult(s.toString());
                        }
                    }
                });

        mModel =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(
                                ModalDialogProperties.CONTROLLER,
                                new SimpleModalDialogController(
                                        mModalDialogManager, this::onDismiss))
                        .with(ModalDialogProperties.CUSTOM_VIEW, mContentView)
                        .with(ModalDialogProperties.WRAP_CUSTOM_VIEW_IN_SCROLLABLE, true)
                        .with(ModalDialogProperties.CONTENT_DESCRIPTION, "")
                        .with(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE, false)
                        .with(ModalDialogProperties.FILTER_TOUCH_FOR_SECURITY, true)
                        // The cancel button is always the negative button, which is the
                        // leftmost one, and is the filled (default) button in every state.
                        .with(
                                ModalDialogProperties.BUTTON_STYLES,
                                ModalDialogProperties.ButtonStyles.PRIMARY_OUTLINE_NEGATIVE_FILLED)
                        // Buttons are configured and updated dynamically per state (including
                        // states with no buttons, such as SUCCESS), so bypass ModalDialogManager's
                        // initial button-style consistency check.
                        .with(ModalDialogProperties.CHANGE_CUSTOM_VIEW_OR_BUTTONS, true)
                        .build();
    }

    @CalledByNative
    void setTitle(@JniType("std::u16string") String title) {
        boolean hasTitle = !TextUtils.isEmpty(title);
        // Forward an empty title as null so TabModalPresenter falls back to CONTENT_DESCRIPTION
        // for the accessibility pane title.
        mModel.set(ModalDialogProperties.TITLE, hasTitle ? title : null);
        mMessage.setTextAppearance(
                hasTitle
                        ? R.style.TextAppearance_TextMedium_Secondary
                        : R.style.TextAppearance_TextMedium_Primary);
        mContentView.setPaddingRelative(
                mContentView.getPaddingStart(),
                hasTitle ? mTitledTopPaddingPx : mUntitledTopPaddingPx,
                mContentView.getPaddingEnd(),
                mContentView.getPaddingBottom());
    }

    /** Updates the dialog visuals to reflect {@code state}. */
    @CalledByNative
    void setState(
            @JniType("ContentAnalysisDialogDelegateBase::State") @ContentAnalysisDialogState
                    int state) {
        mSpinner.setVisibility(
                state == ContentAnalysisDialogState.PENDING ? View.VISIBLE : View.GONE);
    }

    /**
     * Sets the dialog message. The ranges {@code [linkStarts[i], linkEnds[i])} of {@code message}
     * are made clickable, and clicking them is reported to native with index {@code i}.
     */
    @CalledByNative
    void setMessage(
            @JniType("std::u16string") String message,
            @JniType("std::vector<int32_t>") int[] linkStarts,
            @JniType("std::vector<int32_t>") int[] linkEnds) {
        assert linkStarts.length == linkEnds.length;
        SpannableString text = new SpannableString(message);
        for (int i = 0; i < linkStarts.length; i++) {
            final int index = i;
            int start = linkStarts[i];
            int end = linkEnds[i];
            if (start < 0 || end > message.length() || start >= end) continue;
            text.setSpan(
                    new ChromeClickableSpan(
                            mContext,
                            (view) -> {
                                if (mOnMessageLinkClicked != null) {
                                    mOnMessageLinkClicked.onResult(index);
                                }
                            }),
                    start,
                    end,
                    Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }
        mMessage.setText(text);
    }

    /** Shows a "Learn more" link with {@code text}, or hides it if {@code text} is empty. */
    @CalledByNative
    void setLearnMoreLink(@JniType("std::u16string") String text) {
        if (TextUtils.isEmpty(text)) {
            mLearnMoreLink.setVisibility(View.GONE);
            return;
        }
        mLearnMoreLink.setText(text);
        mLearnMoreLink.setVisibility(View.VISIBLE);
    }

    /**
     * Shows the bypass justification section with {@code label}, or hides it if {@code label} is
     * empty.
     */
    @CalledByNative
    void setJustification(@JniType("std::u16string") String label) {
        boolean show = !TextUtils.isEmpty(label);
        int visibility = show ? View.VISIBLE : View.GONE;
        boolean wasShown = mJustification.getVisibility() == View.VISIBLE;

        mJustificationLabel.setText(label);
        mJustificationLabel.setVisibility(visibility);
        mJustification.setVisibility(visibility);
        mJustificationLength.setVisibility(visibility);

        if (show && !wasShown) mJustification.requestFocus();
    }

    /** Sets the justification character count label, colored as an error if not {@code valid}. */
    @CalledByNative
    void setJustificationLength(@JniType("std::u16string") String label, boolean valid) {
        mJustificationLength.setText(label);
        mJustificationLength.setTextAppearance(
                valid
                        ? R.style.TextAppearance_TextSmall_Secondary
                        : R.style.TextAppearance_ErrorCaption);
    }

    /**
     * Sets the dialog buttons. An empty label hides the corresponding button.
     *
     * @param cancelText Label of the cancel button: the leftmost, filled (negative) button.
     * @param acceptText Label of the accept button: the (positive) button to its right.
     * @param acceptEnabled Whether the accept button can be clicked.
     */
    @CalledByNative
    void setButtons(
            @JniType("std::u16string") String cancelText,
            @JniType("std::u16string") String acceptText,
            boolean acceptEnabled) {
        mModel.set(ModalDialogProperties.NEGATIVE_BUTTON_TEXT, cancelText);
        mModel.set(ModalDialogProperties.POSITIVE_BUTTON_TEXT, acceptText);
        mModel.set(ModalDialogProperties.POSITIVE_BUTTON_DISABLED, !acceptEnabled);
    }

    /** Enables or disables the accept (positive) button. */
    @CalledByNative
    void setAcceptButtonEnabled(boolean enabled) {
        mModel.set(ModalDialogProperties.POSITIVE_BUTTON_DISABLED, !enabled);
    }

    @CalledByNative
    void show() {
        mShowing = true;
        mModalDialogManager.showDialog(mModel, ModalDialogManager.ModalDialogType.TAB);
    }

    /** Dismisses the dialog. Native is notified through {@link #onDismiss}. */
    @CalledByNative
    void dismiss() {
        if (!mShowing) return;
        mModalDialogManager.dismissDialog(mModel, DialogDismissalCause.DISMISSED_BY_NATIVE);
    }

    /** Accepts the dialog for testing. Native is notified through {@link #onDismiss}. */
    @CalledByNativeForTesting
    void acceptForTesting() {
        if (!mShowing) return;
        mModalDialogManager.dismissDialog(mModel, DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
    }

    /**
     * Sets the bypass justification text as if typed by the user, triggering the {@link
     * EmptyTextWatcher}. Used to restore the text when the dialog is re-created, and by tests.
     */
    @CalledByNative
    void setJustificationText(@JniType("std::u16string") String text) {
        mJustification.setText(text);
        mJustification.setSelection(mJustification.getText().length());
    }

    /**
     * Releases all native callbacks and dismisses the dialog if still showing. Called when native
     * is destroyed.
     */
    @CalledByNative
    void destroy() {
        if (mOnDismissed != null) {
            mOnDismissed.destroy();
            mOnDismissed = null;
        }
        destroyRepeatingCallbacks();
        dismiss();
    }

    private void destroyRepeatingCallbacks() {
        if (mOnJustificationChanged != null) {
            mOnJustificationChanged.destroy();
            mOnJustificationChanged = null;
        }
        if (mOnMessageLinkClicked != null) {
            mOnMessageLinkClicked.destroy();
            mOnMessageLinkClicked = null;
        }
        if (mOnLearnMoreLinkClicked != null) {
            mOnLearnMoreLinkClicked.destroy();
            mOnLearnMoreLinkClicked = null;
        }
    }

    private void onDismiss(@DialogDismissalCause int dismissalCause) {
        mShowing = false;
        destroyRepeatingCallbacks();
        if (mOnDismissed == null) return;

        // Detach `mOnDismissed` before invoking it: JniCallbackImpl frees its native callback after
        // onResult() returns, so leaving `mOnDismissed` set would double-free if native calls
        // `destroy()` re-entrantly during `onDismissed`.
        JniOnceCallback<Integer> onDismissed = mOnDismissed;
        mOnDismissed = null;
        onDismissed.onResult(dismissalCause);
    }
}
