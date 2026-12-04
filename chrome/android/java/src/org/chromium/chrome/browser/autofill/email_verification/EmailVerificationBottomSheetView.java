// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.email_verification;

import android.content.Context;
import android.view.LayoutInflater;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.R;
import org.chromium.ui.widget.TextViewWithClickableSpans;

/** View component for the email verification bottom sheet. */
@NullMarked
/*package*/ class EmailVerificationBottomSheetView {
    /** The view that contains all other views. */
    final ViewGroup mContentView;

    /** The view that optionally scrolls the contents on smaller screens. */
    final ScrollView mScrollView;

    /** The email icon logo. */
    final ImageView mIcon;

    /** The title of the bottom sheet UI. */
    final TextView mTitle;

    /** The text that describes what email verification does, including a link to settings. */
    final TextViewWithClickableSpans mDescription;

    /** The button that confirms/accepts email verification. */
    final Button mConfirmButton;

    /** The button that declines/cancels email verification. */
    final Button mCancelButton;

    /** The spinner shown inside the confirm button while verification is in progress. */
    final ProgressBar mConfirmButtonSpinner;

    EmailVerificationBottomSheetView(Context context) {
        mScrollView =
                (ScrollView)
                        LayoutInflater.from(context)
                                .inflate(
                                        R.layout.email_verification_bottom_sheet, /* root= */ null);
        mContentView = mScrollView;
        mIcon = mContentView.findViewById(R.id.email_verification_icon);
        mTitle = mContentView.findViewById(R.id.email_verification_title_text);
        mDescription = mContentView.findViewById(R.id.email_verification_description_text);
        mConfirmButton = mContentView.findViewById(R.id.email_verification_confirm_button);
        mCancelButton = mContentView.findViewById(R.id.email_verification_cancel_button);
        mConfirmButtonSpinner =
                mContentView.findViewById(R.id.email_verification_confirm_button_spinner);
    }
}
