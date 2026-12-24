// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.chromium.build.NullUtil.assertNonNull;

import android.content.Context;
import android.os.SystemClock;

import androidx.annotation.IntDef;
import androidx.annotation.MainThread;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.customtabs.features.branding.MismatchNotificationData;
import org.chromium.chrome.browser.customtabs.features.branding.MismatchNotificationSigninDelegate;
import org.chromium.chrome.browser.customtabs.features.branding.proto.AccountMismatchData.CloseType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileAttributesStorage;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerBottomSheetStrings;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.components.messages.DismissReason;
import org.chromium.components.messages.MessageBannerProperties;
import org.chromium.components.messages.MessageDispatcher;
import org.chromium.components.messages.MessageDispatcherProvider;
import org.chromium.components.messages.MessageIdentifier;
import org.chromium.components.messages.PrimaryActionClickBehavior;
import org.chromium.components.signin.AccountManagerFacade;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.AccountUtils;
import org.chromium.components.signin.AccountsChangeObserver;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.identitymanager.IdentityManager.RefreshTokensLoadingState;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.PropertyModel;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.concurrent.TimeUnit;

/** A controller for the account mismatched notice message. */
@NullMarked
public class MismatchNotificationController implements SigninManager.SignInStateObserver {
    // LINT.IfChange(SuppressedReason)
    /** Used to record Signin.CctAccountMismatchNoticeSuppressed histogram. */
    // These values are persisted to logs. Entries should not be renumbered and numeric values
    // should never be reused.
    @IntDef({
        SuppressedReason.ACCOUNT_LIST_NOT_YET_AVAILABLE,
        SuppressedReason.NOTICE_DISPLAY_LIMIT_MET,
        SuppressedReason.NOTICE_DISMISSED_MULTIPLE_TIMES,
        SuppressedReason.NOTICE_DISPLAYED_RECENTLY,
        SuppressedReason.FRE_COMPLETED_RECENTLY,
        SuppressedReason.CCT_IS_OFF_THE_RECORD,
        SuppressedReason.APP_IS_NOT_ALLOWED,
        SuppressedReason.SIGNIN_NOT_ALLOWED,
        SuppressedReason.WRONG_MISMATCH_TYPE,
        SuppressedReason.NOT_SUPPRESSED,
        SuppressedReason.APP_ACCOUNT_SIGNED_IN_TO_OTHER_PROFILE,
        SuppressedReason.MAX
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface SuppressedReason {
        int ACCOUNT_LIST_NOT_YET_AVAILABLE = 0;
        int NOTICE_DISPLAY_LIMIT_MET = 1;
        int NOTICE_DISMISSED_MULTIPLE_TIMES = 2;
        int NOTICE_DISPLAYED_RECENTLY = 3;
        int FRE_COMPLETED_RECENTLY = 4;
        int CCT_IS_OFF_THE_RECORD = 5;
        int APP_IS_NOT_ALLOWED = 6;
        int SIGNIN_NOT_ALLOWED = 7;
        int WRONG_MISMATCH_TYPE = 8;
        int NOT_SUPPRESSED = 9;
        int APP_ACCOUNT_SIGNED_IN_TO_OTHER_PROFILE = 10;
        int MAX = 11;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:SuppressedReason)

    // This should match {@link BrandingChecker#BRANDING_TIME_NOT_FOUND}.
    @VisibleForTesting static final long INVALID_LAST_SHOW_TIME = -1;

    @VisibleForTesting
    static final long MISMATCH_NOTIFICATION_CADENCE_MS = TimeUnit.DAYS.toMillis(14);

    @VisibleForTesting static final int MISMATCH_NOTIFICATION_SHOW_LIMIT = 2;
    @VisibleForTesting static final int MISMATCH_NOTIFICATION_USER_ACT_COUNT = 2;

    private final WindowAndroid mWindowAndroid;
    private final Profile mProfile;
    private final String mAppAccountEmail;
    private final CoreAccountId mAppAccountId;
    private final AccountManagerFacade mAccountManagerFacade;
    private final IdentityManager mIdentityManager;
    private final SigninManager mSigninManager;
    private final MismatchNotificationSigninDelegate mSigninDelegate;
    private final AccountsChangeObserver mAccountManagerAccountsChangeObserver =
            new AccountManagerAccountsObserver();
    private final IdentityManager.Observer mIdentityManagerObserver =
            new IdentityManagerAccountsObserver();

    private PropertyModel mMessageProperties;
    private boolean mMessageReachedFullyVisible;

    private static @Nullable MismatchNotificationController
            sMismatchNotificationControllerForTesting;

    public static MismatchNotificationController get(
            WindowAndroid windowAndroid,
            Profile profile,
            String appAccountName,
            MismatchNotificationSigninDelegate signinDelegate) {
        if (sMismatchNotificationControllerForTesting != null) {
            return sMismatchNotificationControllerForTesting;
        }
        return new MismatchNotificationController(
                windowAndroid, profile, appAccountName, signinDelegate);
    }

    private MismatchNotificationController(
            WindowAndroid windowAndroid,
            Profile profile,
            String appAccountName,
            MismatchNotificationSigninDelegate signinDelegate) {
        mWindowAndroid = windowAndroid;
        mProfile = profile;
        mAppAccountEmail = appAccountName;
        mSigninDelegate = signinDelegate;
        mIdentityManager =
                assertNonNull(IdentityServicesProvider.get().getIdentityManager(profile));
        if (SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            assert mIdentityManager.getRefreshTokensLoadingState()
                    == RefreshTokensLoadingState.SUCCEEDED;
        }
        AccountInfo accountInfo =
                mIdentityManager.findExtendedAccountInfoByEmailAddress(appAccountName);
        assert accountInfo != null;
        mAppAccountId = accountInfo.getId();
        mSigninManager = assertNonNull(IdentityServicesProvider.get().getSigninManager(mProfile));
        mSigninManager.addSignInStateObserver(this);
        mAccountManagerFacade = AccountManagerFacadeProvider.getInstance();
        if (SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            mIdentityManager.addObserver(mIdentityManagerObserver);
        } else {
            mAccountManagerFacade.addObserver(mAccountManagerAccountsChangeObserver);
        }
    }

    public static void recordMismatchNoticeSuppressedHistogram(
            @SuppressedReason int suppressedReason) {
        RecordHistogram.recordEnumeratedHistogram(
                "Signin.CctAccountMismatchNoticeSuppressed",
                suppressedReason,
                SuppressedReason.MAX);
    }

    /**
     * Returns whether the account mismatch notification UI should be shown.
     *
     * @param intentDataProvider The {@link BrowserServicesIntentDataProvider} for the custom tab.
     * @param profile The current regular (non-OTR) profile.
     * @param appId The ID of the app that launched the custom tab.
     * @param accountId Account ID to be used to access notification data.
     * @param lastShownTime The last time the notification was shown to the user.
     * @param data Mismatch notification data, or null if none is stored yet.
     */
    @MainThread
    public static boolean shouldShowAccountMismatchNotification(
            BrowserServicesIntentDataProvider intentDataProvider,
            Profile profile,
            String appId,
            String accountId,
            long lastShownTime,
            @Nullable MismatchNotificationData data) {
        CustomTabsConnection connection = CustomTabsConnection.getInstance();
        if (!connection.isAppForAccountMismatchNotification(intentDataProvider)) {
            recordMismatchNoticeSuppressedHistogram(SuppressedReason.APP_IS_NOT_ALLOWED);
            return false;
        }

        // Do not display the notice if the process to fetch the accounts from the device has not
        // completed yet, or if it has failed, or if there are no accounts on the device.
        if (SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            final IdentityManager identityManager =
                    assertNonNull(IdentityServicesProvider.get().getIdentityManager(profile));
            if (identityManager.getRefreshTokensLoadingState()
                            != RefreshTokensLoadingState.SUCCEEDED
                    || identityManager
                            .getExtendedAccountInfoForAccountsWithRefreshToken()
                            .isEmpty()) {
                recordMismatchNoticeSuppressedHistogram(
                        SuppressedReason.ACCOUNT_LIST_NOT_YET_AVAILABLE);
                return false;
            }
        } else {
            final AccountManagerFacade accountManagerFacade =
                    AccountManagerFacadeProvider.getInstance();
            var accountsPromise = accountManagerFacade.getAccounts();
            if (!accountsPromise.isFulfilled()
                    || !accountManagerFacade.didAccountFetchSucceed()
                    || accountsPromise.getResult().isEmpty()) {
                recordMismatchNoticeSuppressedHistogram(
                        SuppressedReason.ACCOUNT_LIST_NOT_YET_AVAILABLE);
                return false;
            }
        }

        final SigninManager signinManager =
                assertNonNull(IdentityServicesProvider.get().getSigninManager(profile));
        if (!signinManager.isSigninAllowed()) {
            recordMismatchNoticeSuppressedHistogram(SuppressedReason.SIGNIN_NOT_ALLOWED);
            return false;
        }

        final IdentityManager identityManager =
                assertNonNull(IdentityServicesProvider.get().getIdentityManager(profile));
        @Nullable String appAccountName = connection.getAppAccountName(intentDataProvider);
        @Nullable String chromeAccountName =
                AccountInfo.getEmailFrom(identityManager.getPrimaryAccountInfo());
        // Only show the notice when the user is signed in to the 1P app and signed out of Chrome.
        if (appAccountName == null
                || appAccountName.isEmpty()
                || (chromeAccountName != null && !chromeAccountName.isEmpty())) {
            recordMismatchNoticeSuppressedHistogram(SuppressedReason.WRONG_MISMATCH_TYPE);
            return false;
        }

        // TODO(crbug.com/600330087): Handle `appAccountName` absent from `IdentityManager` (also
        // when `ANDROID_MULTIPROFILE` is disabled); returning true from this method crashes the
        // `MismatchNotificationController` constructor on `assert accountInfo != null`.
        // TODO(crbug.com/565219205): Offer to open the CCT in the profile of the app account.
        if (isAppAccountSignedInToOtherProfile(identityManager, appAccountName)) {
            recordMismatchNoticeSuppressedHistogram(
                    SuppressedReason.APP_ACCOUNT_SIGNED_IN_TO_OTHER_PROFILE);
            return false;
        }

        long currentTs = SystemClock.elapsedRealtime();
        // TODO(crbug.com/600078701): Skip the cadence check when `lastShownTime` is
        // `INVALID_LAST_SHOW_TIME` (-1), which currently suppresses first-time notices when device
        // uptime is under 14 days.
        if (currentTs - lastShownTime <= MISMATCH_NOTIFICATION_CADENCE_MS) {
            recordMismatchNoticeSuppressedHistogram(SuppressedReason.NOTICE_DISPLAYED_RECENTLY);
            return false;
        }

        // Show UI if this is the first time to run the UI (no data found from the storage).
        if ((lastShownTime == INVALID_LAST_SHOW_TIME) || (data == null)) {
            recordMismatchNoticeSuppressedHistogram(SuppressedReason.NOT_SUPPRESSED);
            return true;
        }
        var appData = data.getAppData(accountId, appId);
        if (appData.isEmpty()) {
            recordMismatchNoticeSuppressedHistogram(SuppressedReason.NOT_SUPPRESSED);
            return true;
        }

        if (appData.userActCount >= MISMATCH_NOTIFICATION_USER_ACT_COUNT) {
            recordMismatchNoticeSuppressedHistogram(
                    SuppressedReason.NOTICE_DISMISSED_MULTIPLE_TIMES);
            return false;
        }

        if (appData.showCount >= MISMATCH_NOTIFICATION_SHOW_LIMIT) {
            recordMismatchNoticeSuppressedHistogram(SuppressedReason.NOTICE_DISPLAY_LIMIT_MET);
            return false;
        }
        recordMismatchNoticeSuppressedHistogram(SuppressedReason.NOT_SUPPRESSED);
        return true;
    }

    /**
     * Returns whether the account of the app that launched the CCT is the primary account of
     * another profile. Must only be called when the current profile is signed out.
     */
    private static boolean isAppAccountSignedInToOtherProfile(
            IdentityManager identityManager, String appAccountName) {
        if (!ChromeFeatureList.sAndroidMultiprofile.isEnabled()) return false;
        @Nullable AccountInfo appAccount =
                identityManager.findExtendedAccountInfoByEmailAddress(appAccountName);
        return appAccount != null
                && ProfileAttributesStorage.get().isPrimaryAccountForAnyProfile(appAccount.getId());
    }

    @Initializer
    public void showSignedOutMessage(Context context, Callback<Integer> onClose) {
        mMessageProperties =
                new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                        .with(
                                MessageBannerProperties.MESSAGE_IDENTIFIER,
                                MessageIdentifier.CCT_ACCOUNT_MISMATCH_NOTICE)
                        .with(
                                MessageBannerProperties.PRIMARY_BUTTON_TEXT,
                                ContextUtils.getApplicationContext()
                                        .getString(R.string.custom_tabs_signed_out_message_button))
                        .with(
                                MessageBannerProperties.TITLE,
                                ContextUtils.getApplicationContext()
                                        .getString(R.string.custom_tabs_signed_out_message_title))
                        .with(
                                MessageBannerProperties.DESCRIPTION,
                                ContextUtils.getApplicationContext()
                                        .getString(
                                                R.string.custom_tabs_signed_out_message_subtitle))
                        // TODO(crbug.com/369562441): Update the image once specs are finalized.
                        .with(MessageBannerProperties.ICON_RESOURCE_ID, R.drawable.fre_product_logo)
                        .with(
                                MessageBannerProperties.ICON_TINT_COLOR,
                                MessageBannerProperties.TINT_NONE)
                        .with(
                                MessageBannerProperties.ON_PRIMARY_ACTION,
                                () -> handlePrimaryAction(context))
                        .with(
                                MessageBannerProperties.ON_DISMISSED,
                                (reason) -> handleDismissed(reason, onClose))
                        .with(MessageBannerProperties.ON_FULLY_VISIBLE, this::onFullyVisible)
                        .build();

        MessageDispatcher dispatcher = MessageDispatcherProvider.from(mWindowAndroid);
        assert dispatcher != null;
        dispatcher.enqueueWindowScopedMessage(mMessageProperties, /* highPriority= */ false);
    }

    private @PrimaryActionClickBehavior int handlePrimaryAction(Context context) {
        // TODO(crbug.com/369562441): Update these strings once specs are finalized.
        AccountPickerBottomSheetStrings bottomSheetStrings =
                new AccountPickerBottomSheetStrings.Builder(
                                context.getString(
                                        R.string.signin_account_picker_bottom_sheet_title))
                        .setSubtitleString(
                                context.getString(
                                        R.string
                                                .signin_account_picker_bottom_sheet_benefits_subtitle))
                        .build();
        BottomSheetSigninAndHistorySyncConfig config =
                new BottomSheetSigninAndHistorySyncConfig.Builder(
                                bottomSheetStrings,
                                NoAccountSigninMode.NO_SIGNIN,
                                WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET,
                                HistorySyncConfig.OptInMode.NONE,
                                context.getString(R.string.history_sync_title),
                                context.getString(R.string.history_sync_subtitle))
                        .selectedCoreAccountId(mAppAccountId)
                        .build();

        mSigninDelegate.startSignin(config);

        return PrimaryActionClickBehavior.DISMISS_IMMEDIATELY;
    }

    private void onFullyVisible(boolean visible) {
        if (visible) mMessageReachedFullyVisible = true;
    }

    private void handleDismissed(Integer reason, Callback<Integer> onClose) {
        CloseType closeType;
        if (!mMessageReachedFullyVisible) {
            closeType = CloseType.UNKNOWN;
        } else {
            closeType =
                    switch (reason) {
                        case DismissReason.PRIMARY_ACTION, DismissReason.SECONDARY_ACTION ->
                                CloseType.ACCEPTED;
                        case DismissReason.GESTURE -> CloseType.DISMISSED;
                        case DismissReason.TIMER -> CloseType.TIMED_OUT;
                        // Rest of the cases has no user intervention, thus viewed as time-out.
                        default -> CloseType.TIMED_OUT;
                    };
        }
        onClose.onResult(closeType.getNumber());

        destroy();
    }

    private void destroy() {
        if (SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            mIdentityManager.removeObserver(mIdentityManagerObserver);
        } else {
            mAccountManagerFacade.removeObserver(mAccountManagerAccountsChangeObserver);
        }
        mSigninManager.removeSignInStateObserver(this);
    }

    @Override
    public void onSignedIn() {
        dismissMessage();
    }

    private class IdentityManagerAccountsObserver implements IdentityManager.Observer {
        @Override
        public void onRefreshTokenRemovedForAccount(CoreAccountId accountId) {
            assert SigninFeatureMap.isEnabled(
                    SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2);
            if (accountId.equals(mAppAccountId)) {
                dismissMessage();
            }
        }
    }

    private class AccountManagerAccountsObserver implements AccountsChangeObserver {
        @Override
        public void onAccountsChanged() {
            assert !SigninFeatureMap.isEnabled(
                    SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2);
            var accountsPromise = mAccountManagerFacade.getAccounts();
            assert accountsPromise.isFulfilled();
            if (AccountUtils.findAccountByEmail(accountsPromise.getResult(), mAppAccountEmail)
                    == null) {
                dismissMessage();
            }
        }
    }

    private void dismissMessage() {
        MessageDispatcher dispatcher = MessageDispatcherProvider.from(mWindowAndroid);
        assert dispatcher != null;
        dispatcher.dismissMessage(mMessageProperties, DismissReason.DISMISSED_BY_FEATURE);
    }

    public static void setInstanceForTesting(
            MismatchNotificationController mismatchNotificationController) {
        sMismatchNotificationControllerForTesting = mismatchNotificationController;
    }

    WindowAndroid getWindowForTesting() {
        return mWindowAndroid;
    }

    boolean wasShownForTesting() {
        return mMessageReachedFullyVisible;
    }
}
