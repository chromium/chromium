// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.account_menu;

import android.content.Context;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.view.LayoutInflater;
import android.view.View;

import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.base.TimeUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.toolbar.MenuBuilderHelper;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.ItemType;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.listmenu.ListMenuButton;
import org.chromium.ui.modelutil.LayoutViewBuilder;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.widget.AnchoredPopupWindow;

/** Coordinator for the Account Menu toolbar popup on desktop Android. */
@NullMarked
public class AccountMenuContentsCoordinator {
    // Threshold to ignore trailing clicks on the signin button right after being dismissed.
    private static final long CLICK_TO_DISMISS_THRESHOLD_MS = 200;

    private final Context mContext;
    private final View mContentView;
    private final AccountMenuMediator mMediator;
    private final SimpleRecyclerViewAdapter mAdapter;

    private @Nullable AnchoredPopupWindow mPopupWindow;
    private long mLastDismissTimeMs;

    /**
     * Creates AccountMenuContentsCoordinator object. Throws {@link java.lang.IllegalStateException}
     * if profile is off the record.
     *
     * @param context {@link Context} for view management.
     * @param profile {@link Profile} for accessing profile scoped objects. Assumes profile is not
     *     off the record.
     * @param windowAndroid {@link WindowAndroid} for view management.
     * @param signinCoordinator {@link BottomSheetSigninAndHistorySyncCoordinator} for triggering
     *     sign-in flow.
     * @param signinLauncher {@link SigninAndHistorySyncActivityLauncher} for launching Signin
     *     Activity.
     */
    public AccountMenuContentsCoordinator(
            Context context,
            Profile profile,
            WindowAndroid windowAndroid,
            @Nullable BottomSheetSigninAndHistorySyncCoordinator signinCoordinator,
            SigninAndHistorySyncActivityLauncher signinLauncher) {
        if (profile.isOffTheRecord()) {
            throw new IllegalStateException("Profile should not be off the record");
        }

        mContext = context;
        boolean refinementsEnabled =
                SigninFeatureMap.isEnabled(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS);
        mContentView =
                LayoutInflater.from(context)
                        .inflate(
                                refinementsEnabled
                                        ? R.layout.account_menu
                                        : R.layout.account_menu_legacy,
                                null);

        RecyclerView recyclerView = (RecyclerView) mContentView;
        recyclerView.setLayoutManager(new LinearLayoutManager(context));
        recyclerView.setItemAnimator(null);

        ModelList modelList = new ModelList();
        mAdapter = new SimpleRecyclerViewAdapter(modelList);
        mAdapter.registerType(
                ItemType.PROMO_CARD,
                new LayoutViewBuilder<>(
                        refinementsEnabled
                                ? R.layout.account_menu_promo_card
                                : R.layout.account_menu_promo_card_legacy),
                AccountMenuViewBinder::bindPromoCard);
        mAdapter.registerType(
                ItemType.IDENTITY_CARD,
                new LayoutViewBuilder<>(
                        refinementsEnabled
                                ? R.layout.account_menu_identity_card
                                : R.layout.account_menu_identity_card_legacy),
                AccountMenuViewBinder::bindIdentityCard);
        mAdapter.registerType(
                ItemType.MENU_ITEM,
                new LayoutViewBuilder<>(R.layout.account_menu_item),
                AccountMenuViewBinder::bindMenuItem);
        mAdapter.registerType(
                ItemType.ERROR_CARD,
                new LayoutViewBuilder<>(R.layout.signin_settings_card_view),
                AccountMenuViewBinder::bindErrorCard);
        mAdapter.registerType(
                ItemType.PROFILE_ROW,
                new LayoutViewBuilder<>(R.layout.account_menu_item),
                AccountMenuViewBinder::bindProfileRow);
        mAdapter.registerType(
                ItemType.SECTION_HEADER,
                new LayoutViewBuilder<>(R.layout.account_menu_section_header),
                AccountMenuViewBinder::bindSectionHeader);
        // TODO(crbug.com/565733817): Remove DIVIDER registration and account_menu_divider.xml when
        // SigninButtonProfileMenuRefinements is launched.
        mAdapter.registerType(
                ItemType.DIVIDER,
                new LayoutViewBuilder<>(R.layout.account_menu_divider),
                (model, view, key) -> {});
        recyclerView.setAdapter(mAdapter);

        mMediator =
                new AccountMenuMediator(
                        context,
                        profile,
                        windowAndroid,
                        modelList,
                        signinCoordinator,
                        signinLauncher,
                        this::dismiss);
    }

    /**
     * Shows the account menu popup anchored to the provided signin button view, or dismisses it if
     * it is already showing.
     */
    public void toggleVisibility(ListMenuButton anchorView) {
        if (mPopupWindow != null && mPopupWindow.isShowing()) {
            dismiss();
            return;
        }

        if (TimeUtils.elapsedRealtimeMillis() - mLastDismissTimeMs
                < CLICK_TO_DISMISS_THRESHOLD_MS) {
            return;
        }

        mMediator.updateMenuItems(/* recordShownMetrics= */ true);

        mPopupWindow = createPopupWindow(anchorView);
        mPopupWindow.show();

        anchorView.setIsPressed(true);
    }

    /** Destroys and cleans up the account menu coordinator. */
    public void destroy() {
        dismiss();
        mMediator.destroy();
        mAdapter.destroy();
    }

    private void dismiss() {
        if (mPopupWindow != null && mPopupWindow.isShowing()) {
            mPopupWindow.dismiss();
        }
    }

    private AnchoredPopupWindow createPopupWindow(ListMenuButton anchorView) {
        // Ensure mContentView is detached from any previous popup window parent.
        UiUtils.removeViewFromParent(mContentView);

        int menuWidth = mContext.getResources().getDimensionPixelSize(R.dimen.account_menu_width);
        return new AnchoredPopupWindow.Builder(
                        mContext,
                        anchorView,
                        new ColorDrawable(Color.TRANSPARENT),
                        () -> mContentView,
                        MenuBuilderHelper.getRectProvider(anchorView))
                .addOnDismissListener(() -> onPopupDismissed(anchorView))
                .setDesiredContentWidth(menuWidth)
                .setAnimateFromAnchor(true)
                .setDismissOnScreenSizeChange(true)
                .setFocusable(true)
                .setHorizontalOverlapAnchor(true)
                .setOutsideTouchable(true)
                .build();
    }

    private void onPopupDismissed(ListMenuButton anchorView) {
        anchorView.setIsPressed(false);
        mLastDismissTimeMs = TimeUtils.elapsedRealtimeMillis();
        mPopupWindow = null;
    }
}
