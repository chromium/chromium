// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.account_picker;

import android.view.View;

import androidx.annotation.LayoutRes;
import androidx.annotation.MainThread;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerProperties.AddAccountRowProperties;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerProperties.ItemType;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.ui.modelutil.LayoutViewBuilder;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;

/**
 * This class is responsible for setting up the account list's view and model and it serves as an
 * access point for users of the account picker MVC.
 */
@NullMarked
@MainThread
public class AccountPickerCoordinator {
    /** Listener for account picker. */
    public interface Listener {
        /**
         * Notifies that the user has selected an account.
         *
         * @param accountInfo The selected account.
         */
        void onAccountSelected(AccountInfo accountInfo);

        /**
         * Notifies when the user clicked the "add account" button. Not called when the device
         * doesn't allow adding accounts (see {@link SigninManager#canAddAccount()}).
         */
        void addAccount();
    }

    private final AccountPickerMediator mMediator;

    /**
     * Constructs an AccountPickerCoordinator object.
     *
     * @param view The account list recycler view.
     * @param listener Listener to notify when an account is selected or the user wants to add an
     *     account.
     * @param identityManager The {@link IdentityManager} for the profile.
     * @param signinManager The {@link SigninManager} for the profile.
     * @param accountRowLayout the layout of the existing account row.
     * @param newAccountRowLayout the layout of the add account row.
     */
    AccountPickerCoordinator(
            RecyclerView view,
            Listener listener,
            IdentityManager identityManager,
            SigninManager signinManager,
            @LayoutRes int accountRowLayout,
            @LayoutRes int newAccountRowLayout) {
        assert listener != null : "The argument AccountPickerCoordinator.Listener cannot be null!";

        MVCListAdapter.ModelList listModel = new MVCListAdapter.ModelList();

        SimpleRecyclerViewAdapter adapter = new SimpleRecyclerViewAdapter(listModel);

        adapter.registerType(
                ItemType.ADD_ACCOUNT_ROW,
                new LayoutViewBuilder<>(newAccountRowLayout),
                AccountPickerCoordinator::bindAddAccountRow);
        adapter.registerType(
                ItemType.EXISTING_ACCOUNT_ROW,
                new LayoutViewBuilder<>(accountRowLayout),
                new ExistingAccountRowViewBinder());

        view.setAdapter(adapter);
        mMediator =
                new AccountPickerMediator(
                        view.getContext(), listModel, listener, identityManager, signinManager);
    }

    /** Destroys the resources used by the coordinator. */
    void destroy() {
        mMediator.destroy();
    }

    /** Binds the click listener, which is the only property of the "add account" row. */
    private static void bindAddAccountRow(PropertyModel model, View view, PropertyKey propertyKey) {
        assert propertyKey == AddAccountRowProperties.ON_CLICK_LISTENER
                : "Unknown propertyKey: " + propertyKey;
        view.setOnClickListener(model.get(AddAccountRowProperties.ON_CLICK_LISTENER));
    }
}
