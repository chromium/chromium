// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.account_menu;

import android.content.Context;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.view.View;

import org.chromium.base.TimeUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.toolbar.MenuBuilderHelper;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.listmenu.ListMenuButton;
import org.chromium.ui.widget.AnchoredPopupWindow;

/** Coordinator for displaying the Account Menu in an {@link AnchoredPopupWindow}. */
@NullMarked
public class AccountMenuPopupCoordinator implements AccountMenuCoordinator {
    // Threshold to ignore trailing clicks on the signin button right after being dismissed.
    private static final long CLICK_TO_DISMISS_THRESHOLD_MS = 200;

    private final Context mContext;
    private final ListMenuButton mAnchorView;
    private final AccountMenuContentsCoordinator mContentsCoordinator;
    private @Nullable AnchoredPopupWindow mPopupWindow;
    private long mLastDismissTimeMs;

    /**
     * Creates an {@link AccountMenuPopupCoordinator}. Throws {@link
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
     * @param anchorView The {@link ListMenuButton} to anchor the popup window to.
     */
    public AccountMenuPopupCoordinator(
            Context context,
            Profile profile,
            WindowAndroid windowAndroid,
            @Nullable BottomSheetSigninAndHistorySyncCoordinator signinCoordinator,
            SigninAndHistorySyncActivityLauncher signinLauncher,
            CustomTabLauncher customTabLauncher,
            ListMenuButton anchorView) {
        mContext = context;
        mAnchorView = anchorView;
        mContentsCoordinator =
                new AccountMenuContentsCoordinator(
                        context,
                        profile,
                        windowAndroid,
                        signinCoordinator,
                        signinLauncher,
                        customTabLauncher,
                        this::dismiss);
    }

    @Override
    public void toggleVisibility() {
        if (mPopupWindow != null && mPopupWindow.isShowing()) {
            dismiss();
            return;
        }

        if (TimeUtils.elapsedRealtimeMillis() - mLastDismissTimeMs
                < CLICK_TO_DISMISS_THRESHOLD_MS) {
            return;
        }

        mContentsCoordinator.updateMenuItems();
        mContentsCoordinator.recordShownMetrics();

        mPopupWindow = createPopupWindow();
        mPopupWindow.show();

        mAnchorView.setIsPressed(true);
    }

    @Override
    public void destroy() {
        dismiss();
        mContentsCoordinator.destroy();
    }

    @Nullable AnchoredPopupWindow getPopupWindowForTesting() {
        return mPopupWindow;
    }

    private void dismiss() {
        if (mPopupWindow != null && mPopupWindow.isShowing()) {
            mPopupWindow.dismiss();
        }
    }

    private AnchoredPopupWindow createPopupWindow() {
        View contentView = mContentsCoordinator.getContentView();
        // Ensure contentView is detached from any previous popup window parent.
        UiUtils.removeViewFromParent(contentView);

        int menuWidth = mContext.getResources().getDimensionPixelSize(R.dimen.account_menu_width);
        return new AnchoredPopupWindow.Builder(
                        mContext,
                        mAnchorView,
                        new ColorDrawable(Color.TRANSPARENT),
                        () -> contentView,
                        MenuBuilderHelper.getRectProvider(mAnchorView))
                .addOnDismissListener(this::onPopupDismissed)
                .setDesiredContentWidth(menuWidth)
                .setAnimateFromAnchor(true)
                .setDismissOnScreenSizeChange(true)
                .setFocusable(true)
                .setHorizontalOverlapAnchor(true)
                .setOutsideTouchable(true)
                .build();
    }

    private void onPopupDismissed() {
        mAnchorView.setIsPressed(false);
        mLastDismissTimeMs = TimeUtils.elapsedRealtimeMillis();
        mPopupWindow = null;
    }
}
