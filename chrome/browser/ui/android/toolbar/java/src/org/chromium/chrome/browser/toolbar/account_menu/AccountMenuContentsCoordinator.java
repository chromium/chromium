// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.account_menu;

import android.content.Context;
import android.view.LayoutInflater;

import androidx.annotation.LayoutRes;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.ItemType;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.LayoutViewBuilder;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;

/** Coordinator owning the content view, adapter, and mediator for the Account Menu. */
@NullMarked
class AccountMenuContentsCoordinator {
    private final RecyclerView mContentView;
    private final AccountMenuMediator mMediator;
    private final SimpleRecyclerViewAdapter mAdapter;

    /**
     * Creates an {@link AccountMenuContentsCoordinator}. Throws {@link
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
     * @param dismissCallback Callback invoked when an interaction within the menu should dismiss
     *     it.
     */
    AccountMenuContentsCoordinator(
            Context context,
            Profile profile,
            WindowAndroid windowAndroid,
            @Nullable BottomSheetSigninAndHistorySyncCoordinator signinCoordinator,
            SigninAndHistorySyncActivityLauncher signinLauncher,
            CustomTabLauncher customTabLauncher,
            Runnable dismissCallback) {
        this(
                context,
                profile,
                windowAndroid,
                signinCoordinator,
                signinLauncher,
                customTabLauncher,
                SigninFeatureMap.isEnabled(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)
                        ? R.layout.account_menu
                        : R.layout.account_menu_legacy,
                dismissCallback);
    }

    /**
     * Creates an {@link AccountMenuContentsCoordinator} using a custom root container layout.
     * Throws {@link java.lang.IllegalStateException} if profile is off the record.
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
     * @param contentLayoutRes Layout resource for the root {@link RecyclerView} container.
     * @param dismissCallback Callback invoked when an interaction within the menu should dismiss
     *     it.
     */
    AccountMenuContentsCoordinator(
            Context context,
            Profile profile,
            WindowAndroid windowAndroid,
            @Nullable BottomSheetSigninAndHistorySyncCoordinator signinCoordinator,
            SigninAndHistorySyncActivityLauncher signinLauncher,
            CustomTabLauncher customTabLauncher,
            @LayoutRes int contentLayoutRes,
            Runnable dismissCallback) {
        if (profile.isOffTheRecord()) {
            throw new IllegalStateException("Profile should not be off the record");
        }

        boolean refinementsEnabled =
                SigninFeatureMap.isEnabled(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS);
        mContentView = (RecyclerView) LayoutInflater.from(context).inflate(contentLayoutRes, null);
        mContentView.setLayoutManager(new LinearLayoutManager(context));
        mContentView.setItemAnimator(null);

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
        mContentView.setAdapter(mAdapter);

        mMediator =
                new AccountMenuMediator(
                        context,
                        profile,
                        windowAndroid,
                        modelList,
                        signinCoordinator,
                        signinLauncher,
                        customTabLauncher,
                        dismissCallback);
    }

    /** Returns the root {@link RecyclerView} displaying the account menu items. */
    RecyclerView getContentView() {
        return mContentView;
    }

    /** Updates menu items. */
    void updateMenuItems() {
        mMediator.updateMenuItems();
    }

    /** Records metrics for the menu becoming visible to the user. */
    void recordShownMetrics() {
        mMediator.recordShownMetrics();
    }

    /** Destroys the mediator and adapter owned by this coordinator. */
    void destroy() {
        mMediator.destroy();
        mAdapter.destroy();
    }
}
