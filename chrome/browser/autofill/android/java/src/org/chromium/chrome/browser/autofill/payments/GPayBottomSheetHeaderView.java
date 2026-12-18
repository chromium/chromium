// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.payments;

import android.content.Context;
import android.text.TextUtils;
import android.util.AttributeSet;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.annotation.DrawableRes;
import androidx.appcompat.content.res.AppCompatResources;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.autofill.R;

/**
 * Shared header view for Google Pay bottom sheets displaying the Google Pay logo and an optional
 * title below it (omitted for logo-only headers such as FacilitatedPaymentsProgressScreen). Callers
 * must supply the logo via {@link #setLogoDrawable(int)} (e.g., from {@code
 * AutofillUiUtils.getGPayLogoDrawableId()}) and are responsible for horizontal spacing (margins or
 * padding) to fit their containing layout.
 *
 * <p>By default, the logo is hidden from accessibility services ({@code
 * importantForAccessibility="no"}); callers that want TalkBack to announce the logo should set a
 * description via {@link #setLogoContentDescription(CharSequence)}. In single-instance hierarchies,
 * {@code @id/gpay_header_logo} may be targeted directly by {@code accessibilityTraversalBefore}.
 */
@NullMarked
public class GPayBottomSheetHeaderView extends LinearLayout {
    private final ImageView mLogoView;
    private final TextView mTitleView;

    public GPayBottomSheetHeaderView(Context context) {
        this(context, /* attrs= */ null);
    }

    public GPayBottomSheetHeaderView(Context context, @Nullable AttributeSet attrs) {
        this(context, attrs, /* defStyleAttr= */ 0);
    }

    public GPayBottomSheetHeaderView(
            Context context, @Nullable AttributeSet attrs, int defStyleAttr) {
        super(context, attrs, defStyleAttr);
        setOrientation(VERTICAL);
        LayoutInflater.from(context)
                .inflate(R.layout.gpay_bottom_sheet_header, this, /* attachToRoot= */ true);
        mLogoView = findViewById(R.id.gpay_header_logo);
        mTitleView = findViewById(R.id.gpay_header_title);
    }

    /** Sets the Google Pay logo drawable resource. */
    public void setLogoDrawable(@DrawableRes int drawableId) {
        mLogoView.setImageDrawable(AppCompatResources.getDrawable(getContext(), drawableId));
    }

    /**
     * Sets the optional accessibility content description for the Google Pay logo. Passing {@code
     * null} or an empty string hides the logo from accessibility services.
     */
    public void setLogoContentDescription(@Nullable CharSequence description) {
        if (TextUtils.isEmpty(description)) {
            mLogoView.setContentDescription(null);
            mLogoView.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            return;
        }
        mLogoView.setContentDescription(description);
        mLogoView.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_YES);
    }

    /** Sets the optional header title. Passing {@code null} or an empty string hides the title. */
    public void setTitle(@Nullable CharSequence title) {
        if (TextUtils.isEmpty(title)) {
            mTitleView.setText("");
            mTitleView.setVisibility(View.GONE);
            return;
        }
        mTitleView.setText(title);
        mTitleView.setVisibility(View.VISIBLE);
    }
}
