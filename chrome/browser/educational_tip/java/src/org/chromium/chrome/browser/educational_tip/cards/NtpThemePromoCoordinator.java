// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.educational_tip.cards;

import androidx.annotation.DrawableRes;

import org.chromium.base.CallbackController;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.educational_tip.EducationTipModuleActionDelegate;
import org.chromium.chrome.browser.educational_tip.EducationalTipCardProvider;
import org.chromium.chrome.browser.educational_tip.R;
import org.chromium.chrome.browser.ntp_customization.theme.NtpCustomizationPromoManager;
import org.chromium.chrome.browser.ntp_customization.theme.NtpCustomizationPromoManager.SnackBarState;
import org.chromium.chrome.browser.profiles.Profile;

/** Coordinator for the NTP theme promo card. */
@NullMarked
public class NtpThemePromoCoordinator implements EducationalTipCardProvider {
    private final EducationTipModuleActionDelegate mActionDelegate;
    private final Profile mProfile;
    private final Runnable mOnClickedRunnable;

    /**
     * @param onModuleClickedCallback The callback to be called when the module is clicked.
     * @param callbackController The instance of {@link CallbackController}.
     * @param actionDelegate The instance of {@link EducationTipModuleActionDelegate}.
     * @param profile The profile of the magic stack.
     */
    public NtpThemePromoCoordinator(
            Runnable onModuleClickedCallback,
            CallbackController callbackController,
            EducationTipModuleActionDelegate actionDelegate,
            Profile profile) {
        mActionDelegate = actionDelegate;
        mProfile = profile;

        mOnClickedRunnable =
                callbackController.makeCancelable(
                        () -> {
                            mActionDelegate.openNtpThemeCustomizationBottomSheet(mProfile);
                            onModuleClickedCallback.run();
                        });
    }

    // EducationalTipCardProvider implementation.

    @Override
    public String getCardTitle() {
        return mActionDelegate.getContext().getString(R.string.educational_tip_ntp_theme_title);
    }

    @Override
    public String getCardDescription() {
        return mActionDelegate
                .getContext()
                .getString(R.string.educational_tip_ntp_theme_description);
    }

    @Override
    public String getCardButtonText() {
        return mActionDelegate
                .getContext()
                .getString(R.string.educational_tip_ntp_theme_promo_button);
    }

    @Override
    public @DrawableRes int getCardImage() {
        return R.drawable.ntp_theme_promo_logo;
    }

    @Override
    public void onCardClicked() {
        NtpCustomizationPromoManager.getForProfile(mProfile)
                .maybeUpdateShowThemeTipSnackbarState(SnackBarState.PROMO_OPEN, /* taskId= */ 0);
        mOnClickedRunnable.run();
    }

    @Override
    public boolean useTransparentIconBackground() {
        return true;
    }
}
