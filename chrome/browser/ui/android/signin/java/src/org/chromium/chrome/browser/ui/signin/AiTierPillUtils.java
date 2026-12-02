// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin;

import android.view.View;
import android.widget.TextView;

import org.chromium.build.annotations.NullMarked;

/**
 * Utilities for the AI tier pill, a TextView with {@code @style/AiTierPill} below an avatar with
 * the AI tier ring.
 */
@NullMarked
public final class AiTierPillUtils {
    private AiTierPillUtils() {}

    /**
     * Shows {@code tierName}, the short name of the account's AI subscription tier, in {@code
     * pill}, or hides the pill if it's empty, e.g. for tiers without a name or accounts without the
     * AI tier ring. Screen readers skip the pill: surfaces describe the membership themselves.
     */
    public static void setTierName(TextView pill, String tierName) {
        if (tierName.isEmpty()) {
            pill.setVisibility(View.GONE);
            return;
        }
        pill.setText(tierName);
        // Each pill gets its own background, since a drawable can't be shared by views shown at the
        // same time (e.g. the old and new views of a change animation). Created only once, when the
        // pill is first shown, so that accounts without a tier don't need it.
        if (pill.getBackground() == null) {
            pill.setBackground(AiTierPillDrawable.create(pill.getContext()));
        }
        pill.setVisibility(View.VISIBLE);
    }
}
