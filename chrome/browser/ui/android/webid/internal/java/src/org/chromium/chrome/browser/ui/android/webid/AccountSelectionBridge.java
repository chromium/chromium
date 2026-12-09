// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.android.webid;

import static org.chromium.build.NullUtil.assertNonNull;

import android.content.res.Resources;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.base.ContextUtils;
import org.chromium.blink.mojom.RpContext;
import org.chromium.blink.mojom.RpMode;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabUtils;
import org.chromium.chrome.browser.ui.android.webid.data.Account;
import org.chromium.chrome.browser.ui.android.webid.data.IdentityCredentialTokenError;
import org.chromium.chrome.browser.ui.android.webid.data.IdentityProviderData;
import org.chromium.chrome.browser.ui.android.webid.data.IdentityProviderMetadata;
import org.chromium.chrome.browser.ui.android.webid.data.NativeAppRequestOptions;
import org.chromium.chrome.browser.ui.android.webid.data.RelyingPartyData;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.content.webid.IdentityRequestDialogDismissReason;
import org.chromium.content.webid.IdentityRequestDialogLinkType;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;

import java.util.List;

/**
 * This bridge creates and initializes a {@link AccountSelectionComponent} on construction and
 * forwards native calls to it.
 */
@NullMarked
class AccountSelectionBridge implements AccountSelectionComponent.Delegate {
    @JniType("::AccountSelectionViewAndroid")
    interface NativeAccountSelectionViewAndroid extends JniTypeToken {}

    /**
     * The size of the maskable icon's safe zone as a fraction of the icon's edge size as defined in
     * https://www.w3.org/TR/appmanifest/
     */
    public static final float MASKABLE_ICON_SAFE_ZONE_DIAMETER_RATIO = 0.8f;

    private @Nullable JniRawPtr<NativeAccountSelectionViewAndroid> mNativeView;
    private final AccountSelectionComponent mAccountSelectionComponent;

    private AccountSelectionBridge(
            JniRawPtr<NativeAccountSelectionViewAndroid> nativeView,
            Tab tab,
            WindowAndroid windowAndroid,
            BottomSheetController bottomSheetController,
            @RpMode.EnumType int rpMode,
            boolean canShowUi) {
        mNativeView = nativeView;
        mAccountSelectionComponent =
                new AccountSelectionCoordinator(
                        tab, windowAndroid, bottomSheetController, rpMode, canShowUi, this);
    }

    @CalledByNative
    static int getBrandIconMinimumSize(@RpMode.EnumType int rpMode) {
        // Icon needs to be big enough for the smallest screen density (1x).
        Resources resources = ContextUtils.getApplicationContext().getResources();
        // Density < 1.0f on ldpi devices. Adjust density to ensure that
        // {@link getBrandIconMinimumSize()} <= {@link getBrandIconIdealSize()}.
        float density = Math.max(resources.getDisplayMetrics().density, 1.0f);
        return Math.round(getSheetBrandIconSize(rpMode) / density);
    }

    @CalledByNative
    static int getBrandIconIdealSize(@RpMode.EnumType int rpMode) {
        // With `FedCmIdpLinks`, a passive mode request can ask for permission in the active mode
        // sheet, which shows bigger brand icons. Fetch the icons at that size, and let the passive
        // mode sheet scale them down. The minimum size stays the passive mode sheet's.
        if (rpMode == RpMode.PASSIVE && ChromeFeatureList.sFedCmIdpLinks.isEnabled()) {
            return getSheetBrandIconSize(RpMode.ACTIVE);
        }
        return getSheetBrandIconSize(rpMode);
    }

    /**
     * Returns the size in px of a brand icon shown in the sheet for {@code rpMode}, including the
     * area outside the maskable icon's safe zone.
     */
    private static int getSheetBrandIconSize(@RpMode.EnumType int rpMode) {
        Resources resources = ContextUtils.getApplicationContext().getResources();
        return Math.round(
                resources.getDimension(
                                rpMode == RpMode.ACTIVE
                                        ? R.dimen.account_selection_active_mode_sheet_icon_size
                                        : R.dimen.account_selection_sheet_icon_size)
                        / MASKABLE_ICON_SAFE_ZONE_DIAMETER_RATIO);
    }

    @CalledByNative
    private static @Nullable AccountSelectionBridge create(
            JniRawPtr<NativeAccountSelectionViewAndroid> nativeView,
            @JniType("content::WebContents*") WebContents webContents,
            @JniType("ui::WindowAndroid*") WindowAndroid windowAndroid,
            @RpMode.EnumType int rpMode,
            boolean canShowUi) {
        BottomSheetController bottomSheetController =
                BottomSheetControllerProvider.from(windowAndroid);
        if (bottomSheetController == null) {
            nativeView.release();
            return null;
        }
        Tab tab = assertNonNull(TabUtils.fromWebContents(webContents));
        return new AccountSelectionBridge(
                nativeView, tab, windowAndroid, bottomSheetController, rpMode, canShowUi);
    }

    @CalledByNative
    private void destroy() {
        mAccountSelectionComponent.close();
        if (mNativeView != null) {
            mNativeView.release();
            mNativeView = null;
        }
    }

    @CalledByNative
    private void setCanShowUi(boolean canShowUi) {
        mAccountSelectionComponent.setCanShowUi(canShowUi);
    }

    /**
     * Shows the accounts in a bottom sheet UI allowing user to select one.
     *
     * @param rpData is the data for the relying party.
     * @param accounts is the list of accounts to be shown.
     * @param idpDataList is the list of IDP datas.
     * @param newAccounts represents the newly logged in accounts.
     * @return whether the invocation is successful. If false is returned, the caller must assume
     *     that onDismiss was called and must return early.
     */
    @CalledByNative
    private boolean showAccounts(
            RelyingPartyData rpData,
            @JniType("std::vector") List<Account> accounts,
            @JniType("std::vector") List<IdentityProviderData> idpDataList,
            @JniType("std::vector") List<Account> newAccounts) {
        assert accounts != null;
        assert idpDataList != null && !idpDataList.isEmpty();
        assert !accounts.isEmpty() || idpDataList.size() > 1;
        return mAccountSelectionComponent.showAccounts(rpData, accounts, idpDataList, newAccounts);
    }

    /**
     * Shows a bottomsheet prompting the user to sign in to an IDP for the purpose of federated
     * login when the IDP sign-in status is signin but no accounts are received from the fetch.
     *
     * @param rpData is the data for the relying party.
     * @param idpForDisplay is the formatted IDP URL to display in the FedCM prompt.
     * @param idpMetadata is the metadata of the IDP.
     * @param rpContext is an enum representing the desired text to be used in the title of the
     *     FedCM prompt: "signin", "continue", etc.
     * @return whether the invocation is successful. If false is returned, the caller must assume
     *     that onDismiss was called and must return early.
     */
    @CalledByNative
    private boolean showFailureDialog(
            RelyingPartyData rpData,
            @JniType("std::string") String idpForDisplay,
            IdentityProviderMetadata idpMetadata,
            @RpContext.EnumType int rpContext) {
        return mAccountSelectionComponent.showFailureDialog(
                rpData, idpForDisplay, idpMetadata, rpContext);
    }

    /**
     * Shows a bottomsheet detailing the error that has occurred in the user's attempt to sign-in
     * through federated login.
     *
     * @param rpData is the data for the relying party.
     * @param idpForDisplay is the formatted IDP URL to display in the FedCM prompt.
     * @param idpMetadata is the metadata of the IDP.
     * @param rpContext is a {@link String} representing the desired text to be used in the title of
     *     the FedCM prompt: "signin", "continue", etc.
     * @param error Contains the error code and url to display in the FedCM prompt.
     * @return whether the invocation is successful. If false is returned, the caller must assume
     *     that onDismiss was called and must return early.
     */
    @CalledByNative
    private boolean showErrorDialog(
            RelyingPartyData rpData,
            @JniType("std::string") String idpForDisplay,
            IdentityProviderMetadata idpMetadata,
            @RpContext.EnumType int rpContext,
            IdentityCredentialTokenError error) {
        return mAccountSelectionComponent.showErrorDialog(
                rpData, idpForDisplay, idpMetadata, rpContext, error);
    }

    /**
     * Shows a bottomsheet prompting the user to sign-in to an RP with an IDP with a spinner to
     * indicate that contents are loading.
     *
     * @param rpData is the data for the relying party.
     * @param idpForDisplay is the formatted IDP URL to display in the FedCM prompt.
     * @param rpContext is a {@link String} representing the desired text to be used in the title of
     *     the FedCM prompt: "signin", "continue", etc.
     * @return whether the invocation is successful. If false is returned, the caller must assume
     *     that onDismiss was called and must return early.
     */
    @CalledByNative
    private boolean showLoadingDialog(
            RelyingPartyData rpData,
            @JniType("std::string") String idpForDisplay,
            @RpContext.EnumType int rpContext) {
        return mAccountSelectionComponent.showLoadingDialog(rpData, idpForDisplay, rpContext);
    }

    /**
     * Shows a verifying dialog with the selected account.
     *
     * @param rpData is the data for the relying party.
     * @param account is the selected account to be shown.
     * @param isAutoReauthn represents whether this is an auto re-authn flow.
     */
    @CalledByNative
    private boolean showVerifyingDialog(
            RelyingPartyData rpData, Account account, boolean isAutoReauthn) {
        return mAccountSelectionComponent.showVerifyingDialog(rpData, account, isAutoReauthn);
    }

    @CalledByNative
    private boolean showNativeAppUi(NativeAppRequestOptions requestOptions) {
        return mAccountSelectionComponent.showNativeAppUi(requestOptions);
    }

    @CalledByNative
    private @JniType("std::string") String getTitle() {
        return mAccountSelectionComponent.getTitle();
    }

    @CalledByNative
    private @JniType("std::optional<std::string>") @Nullable String getSubtitle() {
        return mAccountSelectionComponent.getSubtitle();
    }

    @CalledByNative
    private void showUrl(@IdentityRequestDialogLinkType int linkType, @JniType("GURL") GURL url) {
        mAccountSelectionComponent.showUrl(linkType, url);
    }

    @CalledByNative
    private @JniType("content::WebContents*") @Nullable WebContents showModalDialog(
            @JniType("GURL") GURL url) {
        return mAccountSelectionComponent.showModalDialog(url);
    }

    @CalledByNative
    private void closeModalDialog() {
        mAccountSelectionComponent.closeModalDialog();
    }

    @CalledByNative
    private @JniType("content::WebContents*") @Nullable WebContents getRpWebContents() {
        return mAccountSelectionComponent.getRpWebContents();
    }

    @Override
    public void onDismissed(@IdentityRequestDialogDismissReason int dismissReason) {
        if (mNativeView != null) {
            AccountSelectionBridgeJni.get().onDismiss(mNativeView, dismissReason);
        }
    }

    @Override
    public void onAccountSelected(Account account) {
        if (mNativeView != null) {
            // This call passes the account fields directly as String and GURL parameters as an
            // optimization to avoid needing multiple JNI getters on the Account class on for each
            // field.
            AccountSelectionBridgeJni.get()
                    .onAccountSelected(
                            mNativeView,
                            account.getIdentityProviderData().getIdpMetadata().getConfigUrl(),
                            account.getId(),
                            account.isIdpClaimedSignIn() || account.isBrowserTrustedSignIn());
        }
    }

    @Override
    public void onLoginToIdP(GURL idpConfigUrl, GURL idpLoginUrl) {
        if (mNativeView != null) {
            AccountSelectionBridgeJni.get().onLoginToIdP(mNativeView, idpConfigUrl, idpLoginUrl);
        }
    }

    @Override
    public void onMoreDetails() {
        if (mNativeView != null) {
            AccountSelectionBridgeJni.get().onMoreDetails(mNativeView);
        }
    }

    @Override
    public void onAccountsDisplayed() {
        if (mNativeView != null) {
            AccountSelectionBridgeJni.get().onAccountsDisplayed(mNativeView);
        }
    }

    @Override
    public void onNativeAppResult(String token) {
        if (mNativeView != null) {
            AccountSelectionBridgeJni.get().onNativeAppResult(mNativeView, token);
        }
    }

    @Override
    public void onNativeAppError(IdentityCredentialTokenError error) {
        if (mNativeView != null) {
            AccountSelectionBridgeJni.get()
                    .onNativeAppError(mNativeView, error.getCode(), error.getUrl());
        }
    }

    @Override
    public void onNativeAppLoginFinished() {
        if (mNativeView != null) {
            AccountSelectionBridgeJni.get().onNativeAppLoginFinished(mNativeView);
        }
    }

    @Override
    public void onModalDialogClosed() {
        mAccountSelectionComponent.onModalDialogClosed();
    }

    @Override
    public void onModalDialogAssociated(WebContents webContents) {
        if (mNativeView != null) {
            AccountSelectionBridgeJni.get().onModalDialogAssociated(mNativeView, webContents);
        }
    }

    @Override
    public @Nullable WebContents getWebContents() {
        return mAccountSelectionComponent.getWebContents();
    }

    @Override
    public void setPopupComponent(AccountSelectionComponent popupComponent) {
        mAccountSelectionComponent.setPopupComponent(popupComponent);
    }

    @NativeMethods
    interface Natives {
        void onAccountSelected(
                JniPtr<NativeAccountSelectionViewAndroid> self,
                @JniType("GURL") GURL idpConfigUrl,
                @JniType("std::string") String accountId,
                boolean isSignedIn);

        void onDismiss(
                JniPtr<NativeAccountSelectionViewAndroid> self,
                @IdentityRequestDialogDismissReason int dismissReason);

        void onLoginToIdP(
                JniPtr<NativeAccountSelectionViewAndroid> self,
                @JniType("GURL") GURL idpConfigUrl,
                @JniType("GURL") GURL idpLoginUrl);

        void onMoreDetails(JniPtr<NativeAccountSelectionViewAndroid> self);

        void onAccountsDisplayed(JniPtr<NativeAccountSelectionViewAndroid> self);

        void onNativeAppResult(
                JniPtr<NativeAccountSelectionViewAndroid> self,
                @JniType("std::string") String token);

        void onNativeAppError(
                JniPtr<NativeAccountSelectionViewAndroid> self,
                @JniType("std::string") String code,
                @JniType("GURL") GURL url);

        void onNativeAppLoginFinished(JniPtr<NativeAccountSelectionViewAndroid> self);

        void onModalDialogAssociated(
                JniPtr<NativeAccountSelectionViewAndroid> self,
                @JniType("content::WebContents*") WebContents webContents);
    }
}
