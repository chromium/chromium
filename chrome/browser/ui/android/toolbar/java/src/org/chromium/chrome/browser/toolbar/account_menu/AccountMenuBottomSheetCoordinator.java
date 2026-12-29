// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.account_menu;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Color;
import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.StringRes;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetType;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.ui.base.WindowAndroid;

/** Coordinator for displaying the Account Menu in a bottom sheet. */
@NullMarked
public class AccountMenuBottomSheetCoordinator implements AccountMenuCoordinator {
    private final Context mContext;
    private final BottomSheetController mBottomSheetController;
    private final AccountMenuContentsCoordinator mContentsCoordinator;
    private final AccountMenuBottomSheetContent mSheetContent;

    /**
     * Creates an {@link AccountMenuBottomSheetCoordinator}. Throws {@link
     * java.lang.IllegalStateException} if profile is off the record.
     *
     * @param context {@link Context} for view management.
     * @param profile {@link Profile} for accessing profile scoped objects. Assumes profile is not
     *     off the record.
     * @param windowAndroid {@link WindowAndroid} for view management.
     * @param signinCoordinator {@link BottomSheetSigninAndHistorySyncCoordinator} for triggering
     *     sign-in flow.
     * @param signinLauncher {@link SigninAndHistorySyncActivityLauncher} for launching Signin
     *     Activity.
     * @param customTabLauncher {@link CustomTabLauncher} for opening URLs in a Custom Tab.
     * @param bottomSheetController {@link BottomSheetController} used to display the bottom sheet.
     */
    public AccountMenuBottomSheetCoordinator(
            Context context,
            Profile profile,
            WindowAndroid windowAndroid,
            @Nullable BottomSheetSigninAndHistorySyncCoordinator signinCoordinator,
            SigninAndHistorySyncActivityLauncher signinLauncher,
            CustomTabLauncher customTabLauncher,
            BottomSheetController bottomSheetController) {
        mContext = context;
        mBottomSheetController = bottomSheetController;
        mContentsCoordinator =
                new AccountMenuContentsCoordinator(
                        context,
                        profile,
                        windowAndroid,
                        signinCoordinator,
                        signinLauncher,
                        customTabLauncher,
                        R.layout.account_menu_bottom_sheet,
                        this::dismiss);
        mSheetContent = new AccountMenuBottomSheetContent();
    }

    @Override
    public void toggleVisibility() {
        if (mBottomSheetController.getCurrentSheetContent() == mSheetContent) {
            dismiss();
            return;
        }
        mContentsCoordinator.updateMenuItems();
        if (mBottomSheetController.requestShowContent(mSheetContent, /* animate= */ true)) {
            mContentsCoordinator.recordShownMetrics();
        } else {
            // Retract the request so the menu does not unexpectedly appear later when the blocking
            // sheet closes.
            mBottomSheetController.hideContent(mSheetContent, /* animate= */ false);
        }
    }

    @Override
    public void destroy() {
        mBottomSheetController.hideContent(mSheetContent, /* animate= */ false);
        mContentsCoordinator.destroy();
    }

    BottomSheetContent getBottomSheetContentForTesting() {
        return mSheetContent;
    }

    private void dismiss() {
        mBottomSheetController.hideContent(
                mSheetContent, /* animate= */ true, StateChangeReason.INTERACTION_COMPLETE);
    }

    private class AccountMenuBottomSheetContent implements BottomSheetContent {
        private static final BottomSheetType SHEET_TYPE =
                new BottomSheetType.Builder().setUserInitiated(true).build();

        @Override
        public View getContentView() {
            return mContentsCoordinator.getContentView();
        }

        @Override
        public @Nullable View getToolbarView() {
            return null;
        }

        @Override
        public int getVerticalScrollOffset() {
            return mContentsCoordinator.getContentView().computeVerticalScrollOffset();
        }

        @Override
        public void destroy() {
            // The coordinator owns the view and reuses this content across multiple
            // toggleVisibility() calls.
        }

        @Override
        public BottomSheetType getSheetType() {
            return SHEET_TYPE;
        }

        @Override
        public boolean swipeToDismissEnabled() {
            return true;
        }

        @Override
        public boolean showHandlebar() {
            return true;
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
        public @ColorInt int getSheetBackgroundColorOverride() {
            if (SigninFeatureMap.isEnabled(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)) {
                return SemanticColorUtils.getSettingsBackgroundColor(mContext);
            }
            return Color.TRANSPARENT;
        }

        @Override
        public @StringRes int getSheetHalfHeightAccessibilityStringId() {
            // Half height is disabled.
            return Resources.ID_NULL;
        }

        @Override
        public @StringRes int getSheetFullHeightAccessibilityStringId() {
            return R.string.account_menu_bottom_sheet_accessibility_opened;
        }

        @Override
        public @StringRes int getSheetClosedAccessibilityStringId() {
            return R.string.account_menu_bottom_sheet_accessibility_closed;
        }
    }
}
