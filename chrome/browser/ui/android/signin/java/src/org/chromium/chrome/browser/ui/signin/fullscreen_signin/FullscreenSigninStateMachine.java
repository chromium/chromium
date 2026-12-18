// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.fullscreen_signin;

import static org.chromium.build.NullUtil.assertNonNull;

import androidx.annotation.IntDef;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.signin.services.AccountPreviewPreference;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.NotifyForcedSigninScreenShown;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.NotifyInitialLoadCompleted;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.RecordLoadCompleted;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.RecordSigninFunnelEvent;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.ShowTermsOfService;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.ShowUmaDialog;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.SubscribeToLoadInputs;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.AccountsUpdated;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.ChildAccountStatusLoaded;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.MediatorCreated;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.MetricsConsentChanged;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.NativeReady;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.PoliciesLoaded;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.TosLinkClicked;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.UmaLinkClicked;
import org.chromium.components.signin.AccountUtils;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.metrics.SigninFunnelEvent;
import org.chromium.google_apis.gaia.CoreAccountId;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.List;

/**
 * Owns the fullscreen sign-in screen's state and transitions ({@code handle(event) -> effects}).
 */
@NullMarked
final class FullscreenSigninStateMachine {
    @IntDef({Phase.LOADING, Phase.READY})
    @Retention(RetentionPolicy.SOURCE)
    @interface Phase {
        /** Waiting for the load inputs. */
        int LOADING = 0;

        /** Loading has finished. */
        int READY = 1;
    }

    /**
     * Read-only view of external state. Implementations must have no side effects and must not
     * dispatch events. Values that must stay fixed across an async flow (e.g. policies or the
     * account selected on Continue) should be copied into fields when the flow starts.
     */
    interface ExternalState {
        /**
         * The visible accounts, or null until native is initialized and the accounts have loaded.
         */
        @Nullable List<AccountInfo> getAccountsIfLoaded();

        boolean arePoliciesLoaded();

        boolean isChildAccountStatusLoaded();

        /** The preselected account email from config, or null if none was configured. */
        @Nullable String getConfiguredAccountEmail();

        /**
         * Whether {@code email} is on the device but hidden from the visible account list (e.g.
         * signed in to another profile). Needs accounts loaded.
         */
        boolean isAccountHiddenFromAccountList(String email);

        /** The preferred account for sign-in, or null if unavailable or disabled. Needs native. */
        @Nullable AccountPreviewPreference getPreferredAccount();

        /** Whether sign-in is supported. Needs native and policies loaded. */
        boolean isSigninSupported();

        /** Whether sign-in is forced by policy. Needs native and policies loaded. */
        boolean isSigninForcedByPolicy();

        /**
         * Whether the enterprise management notice should be shown. Needs native and policies
         * loaded.
         */
        boolean shouldShowEnterpriseManagementNotice();

        /** Whether any sync data type is managed by policy. Needs native and policies loaded. */
        boolean isSyncDataManaged();

        /** Whether metrics reporting is permitted by policy. Needs native and policies loaded. */
        boolean isMetricsReportingPermittedByPolicy();
    }

    private final ExternalState mExternalState;
    private @Phase int mPhase = Phase.LOADING;
    private @Nullable AccountInfo mSelectedAccount;
    private @Nullable String mPendingSelectedAccountEmail;
    private @Nullable AccountPreviewPreference mShownAccountPreference;
    private boolean mIsSigninSupported;
    private boolean mIsSigninForcedByPolicy;
    private boolean mShouldShowEnterpriseManagementNotice;
    private boolean mIsSyncDataManaged;
    private boolean mIsMetricsReportingPermittedByPolicy;
    private boolean mAllowMetricsAndCrashUploading;

    FullscreenSigninStateMachine(ExternalState externalState) {
        mExternalState = externalState;
    }

    @Phase
    int getPhase() {
        return mPhase;
    }

    /** The selected account's ID, or null while loading or if there are no accounts. */
    @Nullable CoreAccountId getSelectedAccountId() {
        return mSelectedAccount == null ? null : mSelectedAccount.getId();
    }

    /** Whether the user can open the account picker. Only valid once loading has finished. */
    boolean isAccountSelectionEnabled() {
        assert mPhase != Phase.LOADING;
        return mSelectedAccount != null;
    }

    /**
     * The preferred account shown at initial load, or null if none applied. Only valid once loading
     * has finished.
     */
    @Nullable AccountPreviewPreference getShownAccountPreference() {
        assert mPhase != Phase.LOADING;
        return mShownAccountPreference;
    }

    /** Whether sign-in is supported. Only valid once loading has finished. */
    boolean isSigninSupported() {
        assert mPhase != Phase.LOADING;
        return mIsSigninSupported;
    }

    /** Whether sign-in is forced by policy. Only valid once loading has finished. */
    boolean isSigninForcedByPolicy() {
        assert mPhase != Phase.LOADING;
        return mIsSigninForcedByPolicy;
    }

    /** Whether the dismiss button should be hidden. Only valid once loading has finished. */
    boolean shouldHideDismissButton() {
        assert mPhase != Phase.LOADING;
        return mIsSigninForcedByPolicy || !mIsSigninSupported;
    }

    /**
     * Whether the enterprise management notice should be shown. Only valid once loading has
     * finished.
     */
    boolean shouldShowEnterpriseManagementNotice() {
        assert mPhase != Phase.LOADING;
        return mShouldShowEnterpriseManagementNotice;
    }

    /**
     * Whether any sync data type is managed by policy, or false when sign-in isn't supported. Only
     * valid once loading has finished.
     */
    boolean isSyncDataManaged() {
        assert mPhase != Phase.LOADING;
        return mIsSyncDataManaged;
    }

    /** Whether metrics reporting is permitted by policy. Only valid once loading has finished. */
    boolean isMetricsReportingPermittedByPolicy() {
        assert mPhase != Phase.LOADING;
        return mIsMetricsReportingPermittedByPolicy;
    }

    /** Updates the state for {@code event} and returns its effects in order. */
    List<FullscreenSigninEffect> handle(FullscreenSigninEvent event) {
        List<FullscreenSigninEffect> effects = new ArrayList<>();
        switch (event) {
            case MediatorCreated _ -> onMediatorCreated(effects);
            case NativeReady _ ->
                    maybeFinishLoading(effects, FullscreenSigninLoadPoint.NATIVE_INITIALIZATION);
            case PoliciesLoaded _ ->
                    maybeFinishLoading(effects, FullscreenSigninLoadPoint.POLICY_LOAD);
            case ChildAccountStatusLoaded _ ->
                    maybeFinishLoading(effects, FullscreenSigninLoadPoint.CHILD_STATUS_LOAD);
            case AccountsUpdated _ -> {
                if (mPhase == Phase.LOADING) {
                    maybeFinishLoading(effects, FullscreenSigninLoadPoint.ACCOUNT_FETCHING);
                } else {
                    updateSelectedAccount(assertNonNull(mExternalState.getAccountsIfLoaded()));
                }
            }
            case TosLinkClicked _ -> {
                if (mPhase == Phase.READY) {
                    effects.add(ShowTermsOfService.INSTANCE);
                }
            }
            case UmaLinkClicked _ -> {
                if (mPhase == Phase.READY && mIsMetricsReportingPermittedByPolicy) {
                    effects.add(new ShowUmaDialog(mAllowMetricsAndCrashUploading));
                }
            }
            case MetricsConsentChanged e -> {
                if (mPhase == Phase.READY && mIsMetricsReportingPermittedByPolicy) {
                    mAllowMetricsAndCrashUploading = e.allowMetricsAndCrashUploading;
                }
            }
        }
        return List.copyOf(effects);
    }

    private void onMediatorCreated(List<FullscreenSigninEffect> effects) {
        assert mPhase == Phase.LOADING;
        mPendingSelectedAccountEmail = mExternalState.getConfiguredAccountEmail();
        // A screen that's ready as soon as it's created waited for nothing, so there's no load to
        // record and nothing to subscribe to.
        // TODO(crbug.com/579875669): Consider, with the metrics owners, always recording the load
        // histograms and recording the native-initialized histogram as soon as native is seen. That
        // would remove the special cases for construction.
        if (!maybeFinishLoading(effects, /* slowestLoadPoint= */ null)) {
            effects.add(SubscribeToLoadInputs.INSTANCE);
        }
    }

    private boolean maybeFinishLoading(
            List<FullscreenSigninEffect> effects,
            @FullscreenSigninLoadPoint @Nullable Integer slowestLoadPoint) {
        if (mPhase != Phase.LOADING) return false;
        // TODO(crbug.com/579875669): Track readiness per event once FullscreenSigninMediatorLegacy
        // is removed (live checks match legacy, so changing this shifts
        // MobileFre.SlowestLoadPoint and Signin.Android.Fullscreen.SlowestLoadPoint).
        List<AccountInfo> accounts = mExternalState.getAccountsIfLoaded();
        if (accounts == null
                || !mExternalState.isChildAccountStatusLoaded()
                || !mExternalState.arePoliciesLoaded()) {
            return false;
        }

        // Native (guaranteed by non-null accounts) and policies are both ready here.
        mIsSigninSupported = mExternalState.isSigninSupported();
        mIsSigninForcedByPolicy = mExternalState.isSigninForcedByPolicy();
        mShouldShowEnterpriseManagementNotice =
                mExternalState.shouldShowEnterpriseManagementNotice();
        mIsMetricsReportingPermittedByPolicy = mExternalState.isMetricsReportingPermittedByPolicy();
        mAllowMetricsAndCrashUploading = mIsMetricsReportingPermittedByPolicy;
        mIsSyncDataManaged = mIsSigninSupported && mExternalState.isSyncDataManaged();

        setPhase(Phase.READY);
        selectInitialAccount(accounts);

        if (mIsSigninForcedByPolicy) {
            effects.add(NotifyForcedSigninScreenShown.INSTANCE);
        }
        if (mIsSigninSupported) {
            effects.add(
                    new RecordSigninFunnelEvent(
                            mSelectedAccount != null
                                    ? SigninFunnelEvent.PROMO_SHOWN_WITH_ACCOUNT
                                    : SigninFunnelEvent.PROMO_SHOWN_NO_ACCOUNT));
        }
        // Notify the delegate before recording the load histograms: they measure the time until
        // this point, so they include showing the loaded screen.
        effects.add(NotifyInitialLoadCompleted.INSTANCE);
        if (slowestLoadPoint != null) {
            effects.add(new RecordLoadCompleted(slowestLoadPoint));
        }
        return true;
    }

    private void setPhase(@Phase int phase) {
        assert mPhase == Phase.LOADING && phase == Phase.READY;
        mPhase = phase;
    }

    private void selectInitialAccount(List<AccountInfo> accounts) {
        AccountInfo pendingAccount = resolvePendingAccount(accounts);
        if (pendingAccount != null) {
            mSelectedAccount = pendingAccount;
            return;
        }
        if (accounts.isEmpty()) {
            return;
        }
        AccountPreviewPreference preference = getValidAccountPreference(accounts);
        if (preference != null) {
            mShownAccountPreference = preference;
            mSelectedAccount =
                    assertNonNull(
                            AccountUtils.findAccountByGaiaId(accounts, preference.getGaiaId()));
            return;
        }
        mSelectedAccount = accounts.get(0);
    }

    private void updateSelectedAccount(List<AccountInfo> accounts) {
        AccountInfo pendingAccount = resolvePendingAccount(accounts);
        if (pendingAccount != null) {
            mSelectedAccount = pendingAccount;
            return;
        }
        AccountInfo currentAccount = findCurrentAccount(accounts);
        if (currentAccount != null) {
            mSelectedAccount = currentAccount;
            return;
        }
        AccountInfo preferredAccount = findPreferredAccount(accounts);
        if (preferredAccount != null) {
            mSelectedAccount = preferredAccount;
            return;
        }
        mSelectedAccount = accounts.isEmpty() ? null : accounts.get(0);
    }

    private @Nullable AccountInfo findCurrentAccount(List<AccountInfo> accounts) {
        if (mSelectedAccount == null) return null;
        return AccountUtils.findAccountByAccountId(accounts, mSelectedAccount.getId());
    }

    private @Nullable AccountInfo findPreferredAccount(List<AccountInfo> accounts) {
        if (accounts.isEmpty()) return null;
        AccountPreviewPreference preference = getValidAccountPreference(accounts);
        if (preference == null) return null;
        return AccountUtils.findAccountByGaiaId(accounts, preference.getGaiaId());
    }

    /**
     * Resolves {@link #mPendingSelectedAccountEmail} against {@code accounts}: returns the matching
     * account (clearing pending), clears pending if the account is hidden in another profile, or
     * leaves pending set if the account isn't on the device yet.
     */
    private @Nullable AccountInfo resolvePendingAccount(List<AccountInfo> accounts) {
        String pendingEmail = mPendingSelectedAccountEmail;
        if (pendingEmail == null) return null;

        AccountInfo pendingAccount = AccountUtils.findAccountByEmail(accounts, pendingEmail);
        if (pendingAccount != null) {
            mPendingSelectedAccountEmail = null;
            return pendingAccount;
        }
        if (mExternalState.isAccountHiddenFromAccountList(pendingEmail)) {
            mPendingSelectedAccountEmail = null;
        }
        return null;
    }

    private @Nullable AccountPreviewPreference getValidAccountPreference(
            List<AccountInfo> accounts) {
        // Only apply the preferred account when sign-in is supported and not waiting for a
        // preselected account.
        if (!mIsSigninSupported || mPendingSelectedAccountEmail != null) return null;

        AccountPreviewPreference preference = mExternalState.getPreferredAccount();
        if (preference == null
                || AccountUtils.findAccountByGaiaId(accounts, preference.getGaiaId()) == null) {
            return null;
        }
        return preference;
    }
}
