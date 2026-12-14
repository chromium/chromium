// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.account_picker;

import android.content.Context;
import android.text.TextUtils;

import androidx.annotation.MainThread;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.signin.services.ProfileDataCache;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.ui.signin.SigninUtils;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerProperties.AddAccountRowProperties;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerProperties.ExistingAccountRowProperties;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerProperties.ItemType;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.AccountUtils;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.List;

/**
 * The mediator of account picker handles all the signals from the outside world.
 *
 * <p>It defines the business logic when the user selects or adds an account and updates the model.
 * This class has no visibility of the account picker view.
 */
@NullMarked
class AccountPickerMediator implements ProfileDataCache.Observer {
    private final Context mContext;
    private final MVCListAdapter.ModelList mListModel;
    private final AccountPickerCoordinator.Listener mAccountPickerListener;
    private final ProfileDataCache mProfileDataCache;
    private final SigninManager mSigninManager;

    @MainThread
    AccountPickerMediator(
            Context context,
            MVCListAdapter.ModelList listModel,
            AccountPickerCoordinator.Listener listener,
            IdentityManager identityManager,
            SigninManager signinManager) {
        mContext = context;
        mListModel = listModel;
        mAccountPickerListener = listener;
        mSigninManager = signinManager;
        mProfileDataCache = ProfileDataCache.createWithDefaultImageSize(context, identityManager);
        mProfileDataCache.addObserver(this);
        updateAccounts(getAccounts());
    }

    /** Implements {@link ProfileDataCache.Observer}. */
    @Override
    public void onAccountsUpdated(List<DisplayableProfileData> accounts) {
        updateAccounts(getAccounts());
    }

    /** Implements {@link ProfileDataCache.Observer}. */
    @Override
    public void onProfileDataUpdated(DisplayableProfileData profileData) {
        for (MVCListAdapter.ListItem item : mListModel) {
            if (item.type == AccountPickerProperties.ItemType.EXISTING_ACCOUNT_ROW) {
                PropertyModel model = item.model;
                boolean isProfileDataUpdated =
                        TextUtils.equals(
                                profileData.getAccountEmail(),
                                model.get(ExistingAccountRowProperties.PROFILE_DATA)
                                        .getAccountEmail());
                if (isProfileDataUpdated) {
                    model.set(ExistingAccountRowProperties.PROFILE_DATA, profileData);
                    break;
                }
            }
        }
    }

    /** Unregisters the observers used by the mediator. */
    @MainThread
    void destroy() {
        mProfileDataCache.removeObserver(this);
    }

    private List<AccountInfo> getAccounts() {
        if (SigninFeatureMap.isEnabled(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS)) {
            return mProfileDataCache.getFilteredAccountInfoIfFulfilledOrEmpty();
        }
        return AccountUtils.getAccountsIfFulfilledOrEmpty(
                AccountManagerFacadeProvider.getInstance().getAccounts());
    }

    private void updateAccounts(List<AccountInfo> accounts) {
        mListModel.clear();

        // Add an "existing account" row for each account
        for (AccountInfo account : accounts) {
            PropertyModel model =
                    ExistingAccountRowProperties.createModel(
                            mProfileDataCache.getById(account.getId()),
                            /* isCurrentlySelected= */ false,
                            () -> mAccountPickerListener.onAccountSelected(account));
            mListModel.add(new MVCListAdapter.ListItem(ItemType.EXISTING_ACCOUNT_ROW, model));
        }

        // Add an "add account" row
        final PropertyModel model = AddAccountRowProperties.createModel(this::onAddAccountClicked);
        mListModel.add(new MVCListAdapter.ListItem(ItemType.ADD_ACCOUNT_ROW, model));
    }

    private void onAddAccountClicked() {
        if (!mSigninManager.canAddAccount()) {
            // The picker stays open, so that the user can still select an existing account.
            SigninUtils.showCantAddAccountToast(mContext);
            return;
        }
        mAccountPickerListener.addAccount();
    }
}
