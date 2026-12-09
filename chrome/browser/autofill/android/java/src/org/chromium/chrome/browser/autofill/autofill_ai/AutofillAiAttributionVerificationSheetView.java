// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.autofill_ai;

import android.content.Context;
import android.content.res.Resources;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.annotation.StringRes;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.autofill.R;
import org.chromium.components.autofill.AutofillAiVerificationDecision;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetType;
import org.chromium.ui.widget.ButtonCompat;

import java.util.List;

/**
 * View and {@link BottomSheetContent} implementation for the Autofill AI attribution verification
 * bottom sheet.
 */
@NullMarked
/*package*/ class AutofillAiAttributionVerificationSheetView implements BottomSheetContent {
    private static final BottomSheetType SHEET_TYPE =
            new BottomSheetType.Builder().setUserInitiated(true).setModal(false).build();

    private final ScrollView mScrollView;
    private final TextView mTitleView;
    private final TextView mSubtitleView;
    private final LinearLayout mAttributesCard;
    private final ButtonCompat mConfirmButton;
    private final ButtonCompat mRemoveButton;
    private final ButtonCompat mUndoButton;
    private @Nullable Runnable mDismissHandler;

    AutofillAiAttributionVerificationSheetView(Context context) {
        mScrollView =
                (ScrollView)
                        LayoutInflater.from(context)
                                .inflate(
                                        R.layout.autofill_ai_attribution_verification_sheet,
                                        /* root= */ null);
        mTitleView =
                mScrollView.findViewById(R.id.autofill_ai_attribution_verification_sheet_title);
        mSubtitleView =
                mScrollView.findViewById(R.id.autofill_ai_attribution_verification_sheet_subtitle);
        mAttributesCard =
                mScrollView.findViewById(
                        R.id.autofill_ai_attribution_verification_sheet_attributes);
        mConfirmButton =
                mScrollView.findViewById(
                        R.id.autofill_ai_attribution_verification_sheet_confirm_button);
        mRemoveButton =
                mScrollView.findViewById(
                        R.id.autofill_ai_attribution_verification_sheet_remove_button);
        mUndoButton =
                mScrollView.findViewById(
                        R.id.autofill_ai_attribution_verification_sheet_undo_button);
    }

    void setDismissHandler(Runnable dismissHandler) {
        mDismissHandler = dismissHandler;
    }

    void setOnActionClicked(Callback<@AutofillAiVerificationDecision Integer> onActionClicked) {
        mConfirmButton.setOnClickListener(
                _ -> onActionClicked.onResult(AutofillAiVerificationDecision.CONFIRM));
        // The Remove button maps to HIDE (undo the fill and suppress future suggestions).
        mRemoveButton.setOnClickListener(
                _ -> onActionClicked.onResult(AutofillAiVerificationDecision.HIDE));
        mUndoButton.setOnClickListener(
                _ -> onActionClicked.onResult(AutofillAiVerificationDecision.UNDO));
    }

    void setTitle(String title) {
        mTitleView.setText(title);
    }

    void setSubtitle(String subtitle) {
        mSubtitleView.setText(subtitle);
    }

    void setAttributes(List<EntityAttributeUpdateDetails> attributes) {
        mAttributesCard.removeAllViews();
        if (attributes.isEmpty()) {
            mAttributesCard.setVisibility(View.GONE);
            return;
        }

        LayoutInflater inflater = LayoutInflater.from(mAttributesCard.getContext());
        for (EntityAttributeUpdateDetails details : attributes) {
            View row =
                    inflater.inflate(
                            R.layout.autofill_ai_attribution_verification_attribute_row,
                            mAttributesCard,
                            /* attachToRoot= */ false);
            TextView labelView =
                    row.findViewById(R.id.autofill_ai_attribution_verification_row_label);
            TextView valueView =
                    row.findViewById(R.id.autofill_ai_attribution_verification_row_value);
            labelView.setText(details.getAttributeName());
            valueView.setText(details.getAttributeValue());
            mAttributesCard.addView(row);
        }
        mAttributesCard.setVisibility(View.VISIBLE);
    }

    @Override
    public View getContentView() {
        return mScrollView;
    }

    @Override
    public @Nullable View getToolbarView() {
        return null;
    }

    @Override
    public int getVerticalScrollOffset() {
        return mScrollView.getScrollY();
    }

    @Override
    public void destroy() {
        // BottomSheetController invokes destroy() only when this content is permanently dismissed
        // (or dropped from the queue), not when temporarily suppressed (e.g. omnibox focus) or
        // re-queued behind a higher-priority sheet.
        if (mDismissHandler != null) {
            mDismissHandler.run();
        }
    }

    @Override
    public boolean hasCustomLifecycle() {
        // TODO(crbug.com/578938007): Figure out if users should be able to interact with the page
        // behind the bottom sheet.
        return false;
    }

    @Override
    public boolean hasCustomScrimLifecycle() {
        // Prevents a blocking scrim over the underlying email tab while BottomSheetTypes is off.
        return true;
    }

    @Override
    public BottomSheetType getSheetType() {
        return SHEET_TYPE;
    }

    @Override
    public @ContentPriority int getPriority() {
        return ContentPriority.HIGH;
    }

    @Override
    public boolean swipeToDismissEnabled() {
        return false;
    }

    @Override
    public boolean showHandlebar() {
        return true;
    }

    @Override
    public int getPeekHeight() {
        return mScrollView
                .getResources()
                .getDimensionPixelSize(
                        R.dimen.autofill_ai_attribution_verification_sheet_peek_height);
    }

    @Override
    public float getFullHeightRatio() {
        return HeightMode.WRAP_CONTENT;
    }

    @Override
    public float getHalfHeightRatio() {
        return HeightMode.DISABLED;
    }

    @Override
    public @StringRes int getSheetHalfHeightAccessibilityStringId() {
        assert false : "Half height is disabled.";
        return Resources.ID_NULL;
    }

    @Override
    public @StringRes int getSheetFullHeightAccessibilityStringId() {
        return R.string.autofill_ai_attribution_verification_sheet_full_height;
    }

    @Override
    public @StringRes int getSheetClosedAccessibilityStringId() {
        return R.string.autofill_ai_attribution_verification_sheet_closed;
    }

    @Override
    public @StringRes int getSheetHiddenAccessibilityStringId() {
        // Must differ from the closed/peek string so TalkBack does not drop PEEK -> HIDDEN speech.
        return R.string.autofill_ai_attribution_verification_sheet_hidden;
    }
}
