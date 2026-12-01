// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.settings_promo_card;

import android.content.Context;
import android.util.AttributeSet;

import androidx.preference.Preference;
import androidx.preference.PreferenceViewHolder;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils;
import org.chromium.components.feature_engagement.Tracker;

/** A preference that displays a settings promo card. */
@NullMarked
public class SettingsPromoCardPreference extends Preference {
    private @Nullable SettingsPromoCardProvider mProvider;

    /** Constructor for inflating from XML. */
    public SettingsPromoCardPreference(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
        setLayoutResource(R.layout.settings_promo_card);
    }

    /** Initialize the preference. */
    public void initialize(Tracker tracker) {
        mProvider =
                new DefaultBrowserPromoCard(
                        getContext(),
                        DefaultBrowserPromoUtils.getInstance(),
                        tracker,
                        this::onPromoCardUpdated);
        setVisible(mProvider.isPromoShowing());
    }

    @Override
    public void onBindViewHolder(PreferenceViewHolder holder) {
        super.onBindViewHolder(holder);

        if (mProvider != null && mProvider.isPromoShowing()) {
            mProvider.setUpPromoCardView(holder.findViewById(R.id.promo_card_view));
        }
    }

    /**
     * Update the preference and the content when the settings fragment is updating. (e.g.
     * onResume).
     */
    public void updatePreferences() {
        if (mProvider != null) {
            mProvider.updatePromoCard();
            setVisible(mProvider.isPromoShowing());
        }
    }

    @Override
    public void onDetached() {
        super.onDetached();
        if (mProvider != null) {
            mProvider.onDetached();
        }
    }

    private void onPromoCardUpdated() {
        setVisible(mProvider != null && mProvider.isPromoShowing());
        notifyChanged();
    }
}
