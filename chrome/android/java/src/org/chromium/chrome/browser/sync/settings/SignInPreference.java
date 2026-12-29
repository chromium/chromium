// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.sync.settings;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.Intent;
import android.content.res.Resources;
import android.text.TextUtils;
import android.util.AttributeSet;
import android.view.Gravity;
import android.view.View;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.Px;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.preference.Preference;
import androidx.preference.PreferenceViewHolder;

import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.ProfileDataCache;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninManager.SignInStateObserver;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.sync.SyncSettingsUtils;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerBottomSheetStrings;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.components.browser_ui.settings.ManagedPreferencesUtils;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.AccountManagerFacade;
import org.chromium.components.signin.AccountsChangeObserver;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.UserActionableError;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.base.ViewUtils;

import java.util.List;
import java.util.function.Supplier;

/**
 * A preference that displays "Sign in to Chrome" when the user is not sign in, and displays the
 * user's name, email, profile image and sync error icon if necessary when the user is signed in.
 */
@NullMarked
public class SignInPreference extends Preference
        implements SignInStateObserver,
                ProfileDataCache.Observer,
                SyncService.SyncStateChangedListener,
                BottomSheetSigninAndHistorySyncCoordinator.Delegate {
    private boolean mWasGenericSigninPromoDisplayed;
    private boolean mViewEnabled;
    private boolean mIsShowingSigninPromo;
    private boolean mShowAlertIcon;
    // Whether the icon is the account's avatar, rather than the signed-out or managed icon.
    private boolean mIconIsAvatar;
    private @Nullable String mContentDescription;
    // Whether the row uses the Settings IA heights and padding of settings_ia_preference.xml.
    private boolean mUseSettingsIaRowSizing;

    private Profile mProfile;
    private PrefService mPrefService;
    private ProfileDataCache mProfileDataCache;
    private AccountManagerFacade mAccountManagerFacade;
    private final AccountsChangeObserver mAccountManagerAccountsChangeObserver = this::update;
    private @Nullable SyncService mSyncService;
    private SigninManager mSigninManager;
    // TODO(crbug.com/469772349): Remove @Nullable after activity-less sign-in launch.
    private Supplier<@Nullable BottomSheetSigninAndHistorySyncCoordinator>
            mSigninCoordinatorSupplier;

    public ProfileDataCache getProfileDataCache() {
        return mProfileDataCache;
    }

    /** Constructor for inflating from XML. */
    public SignInPreference(Context context, AttributeSet attrs) {
        super(context, attrs);
        setViewId(R.id.account_management_account_row);
        mIsShowingSigninPromo = false;
    }

    /**
     * Initialize the dependencies for the SignInPreference.
     *
     * <p>Must be called before the preference is attached, which is called from the containing
     * settings screen's onViewCreated method.
     */
    @Initializer
    public void initialize(
            Profile profile,
            ProfileDataCache profileDataCache,
            AccountManagerFacade accountManagerFacade,
            Supplier<@Nullable BottomSheetSigninAndHistorySyncCoordinator>
                    signinCoordinatorSupplier) {
        mProfile = profile;
        mProfileDataCache = profileDataCache;
        // Called before the preference's view is created, see MainSettings#onCreatePreferences.
        // TODO(crbug.com/576944682): Keep only the ring layout after flag cleanup.
        setLayoutResource(
                mProfileDataCache.isAiTierRingEnabled()
                        ? R.layout.account_management_account_row_with_ai_tier_ring
                        : R.layout.account_management_account_row);
        mAccountManagerFacade = accountManagerFacade;
        mSigninCoordinatorSupplier = signinCoordinatorSupplier;
        mPrefService = UserPrefs.get(mProfile);
        // TODO(crbug.com/576944682): Remove the SyncService after flag cleanup. With the AI tier
        // ring, the cache tracks the sync error and notifies this preference when it changes.
        if (!mProfileDataCache.isAiTierRingEnabled()) {
            mSyncService = SyncServiceFactory.getForProfile(mProfile);
        }
        mSigninManager = assumeNonNull(IdentityServicesProvider.get().getSigninManager(mProfile));
    }

    @Override
    public void onAttached() {
        super.onAttached();

        if (!SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            mAccountManagerFacade.addObserver(mAccountManagerAccountsChangeObserver);
        }
        mSigninManager.addSignInStateObserver(this);
        mProfileDataCache.addObserver(this);
        if (mSyncService != null) {
            // Only without the AI tier ring, see initialize().
            assert !mProfileDataCache.isAiTierRingEnabled();
            mSyncService.addSyncStateChangedListener(this);
        }

        update();
    }

    @Override
    public void onDetached() {
        super.onDetached();
        if (!SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            mAccountManagerFacade.removeObserver(mAccountManagerAccountsChangeObserver);
        }
        mSigninManager.removeSignInStateObserver(this);
        mProfileDataCache.removeObserver(this);
        if (mSyncService != null) {
            mSyncService.removeSyncStateChangedListener(this);
        }
    }

    /**
     * Sets whether Personalized Signin Promo is being shown in {@link
     * org.chromium.chrome.browser.settings.MainSettings} page
     */
    public void setIsShowingPersonalizedSigninPromo(boolean isShowingSigninPromo) {
        mIsShowingSigninPromo = isShowingSigninPromo;
        update();
    }

    /** Updates the title, summary, and image based on the current sign-in state. */
    private void update() {
        setVisible(!mIsShowingSigninPromo);
        if (!mPrefService.getBoolean(Pref.SIGNIN_ALLOWED)) {
            if (mPrefService.isManagedPreference(Pref.SIGNIN_ALLOWED)) {
                setupSigninDisabledByPolicy();
            } else {
                setupSigninDisallowed();
                assert !mIsShowingSigninPromo
                        : "Signin Promo should not be shown when signin is not allowed";
                setVisible(false);
            }
            return;
        }

        if (isSignedIn(mProfile)) {
            setupSignedIn(assumeNonNull(getAccountInfo(mProfile)).getId());
        } else {
            setupGenericPromo();
        }
    }

    /** Returns whether Chrome is signed in. */
    public static boolean isSignedIn(Profile profile) {
        return getAccountInfo(profile) != null;
    }

    private static @Nullable AccountInfo getAccountInfo(Profile profile) {
        var identityManager =
                assumeNonNull(IdentityServicesProvider.get().getIdentityManager(profile));
        return identityManager.getPrimaryAccountInfo();
    }

    private void setupSigninDisabledByPolicy() {
        setRowContentDescription(null);
        setFragment(null);
        setTitle(R.string.signin_settings_title);
        setSummary(R.string.settings_signin_disabled_by_administrator);
        mIconIsAvatar = false;
        setIcon(R.drawable.ic_business_small_with_bg);
        setViewEnabledAndShowAlertIcon(/* enabled= */ false, /* alertIconVisible= */ false);
        setOnPreferenceClickListener(
                pref -> {
                    ManagedPreferencesUtils.showManagedByAdministratorToast(getContext());
                    return true;
                });
        mWasGenericSigninPromoDisplayed = false;
    }

    private void setupSigninDisallowed() {
        setRowContentDescription(null);
        mWasGenericSigninPromoDisplayed = false;
    }

    private void setupGenericPromo() {
        setRowContentDescription(null);
        setTitle(R.string.signin_settings_title);
        setSummary(R.string.signin_settings_subtitle);

        setFragment(null);
        mIconIsAvatar = false;
        setIcon(AppCompatResources.getDrawable(getContext(), R.drawable.account_circle_with_bg));
        setViewEnabledAndShowAlertIcon(/* enabled= */ true, /* alertIconVisible= */ false);
        OnPreferenceClickListener clickListener =
                pref -> {
                    AccountPickerBottomSheetStrings bottomSheetStrings =
                            new AccountPickerBottomSheetStrings.Builder(
                                            getContext()
                                                    .getString(
                                                            R.string
                                                                    .signin_account_picker_bottom_sheet_title))
                                    .build();
                    BottomSheetSigninAndHistorySyncConfig config =
                            new BottomSheetSigninAndHistorySyncConfig.Builder(
                                            bottomSheetStrings,
                                            NoAccountSigninMode.BOTTOM_SHEET,
                                            WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET,
                                            HistorySyncConfig.OptInMode.OPTIONAL,
                                            getContext().getString(R.string.history_sync_title),
                                            getContext().getString(R.string.history_sync_subtitle))
                                    .build();
                    if (SigninFeatureMap.getInstance().isActivitylessSigninAllEntryPointEnabled()) {
                        SupplierUtils.asNonNull(mSigninCoordinatorSupplier)
                                .get()
                                .startSigninFlow(config);
                    } else {
                        @Nullable Intent intent =
                                SigninAndHistorySyncActivityLauncherImpl.get()
                                        .createBottomSheetSigninIntentOrShowErrorLegacy(
                                                getContext(),
                                                mProfile,
                                                config,
                                                SigninAccessPoint.SETTINGS);
                        if (intent != null) {
                            getContext().startActivity(intent);
                        }
                    }
                    return true;
                };
        setOnPreferenceClickListener(clickListener);

        if (!mWasGenericSigninPromoDisplayed) {
            RecordUserAction.record("Signin_Impression_FromSettings");
        }

        mWasGenericSigninPromoDisplayed = true;
    }

    private void setupSignedIn(CoreAccountId accountId) {
        assert isSignedIn(mProfile);
        DisplayableProfileData profileData = mProfileDataCache.getById(accountId);
        final boolean canShowEmailAddress = profileData.hasDisplayableEmailAddress();
        String summary = canShowEmailAddress ? profileData.getAccountEmail() : "";
        // Never null: falls back to the email or to a default name.
        String title =
                assumeNonNull(
                        SyncSettingsUtils.getDisplayableFullNameOrEmailWithPreference(
                                profileData,
                                getContext(),
                                SyncSettingsUtils.TitlePreference.FULL_NAME));
        setSummary(summary);
        setTitle(title);
        setRowContentDescription(
                profileData.hasAiTierRing() ? getDescriptionWithMembership(title, summary) : null);
        setFragment(ManageSyncSettings.class.getName());
        mIconIsAvatar = true;
        setIcon(profileData.getImage());
        setViewEnabledAndShowAlertIcon(/* enabled= */ true, /* alertIconVisible= */ hasSyncError());
        setOnPreferenceClickListener(null);

        mWasGenericSigninPromoDisplayed = false;
    }

    /**
     * Returns what screen readers read for the row with the AI tier ring: the title, the summary if
     * any, and the membership, as for the New Tab Page's identity disc.
     */
    private String getDescriptionWithMembership(String title, String summary) {
        // Without a full name, the title is the email too, which is read only once.
        if (summary.isEmpty() || TextUtils.equals(title, summary)) {
            return getContext()
                    .getString(
                            R.string.settings_account_row_description_single_line_with_membership,
                            title);
        }
        return getContext()
                .getString(
                        R.string.settings_account_row_description_with_membership, title, summary);
    }

    private void setRowContentDescription(@Nullable String contentDescription) {
        if (TextUtils.equals(mContentDescription, contentDescription)) return;
        mContentDescription = contentDescription;
        notifyChanged();
    }

    private boolean hasSyncError() {
        // TODO(crbug.com/576944682): Keep only the cache's error after flag cleanup.
        if (mProfileDataCache.isAiTierRingEnabled()) {
            return mProfileDataCache.hasIdentityError();
        }
        return SyncSettingsUtils.getSyncError(mProfile) != UserActionableError.NONE;
    }

    @Override
    public @Nullable String getFragment() {
        // Never show this UI for signed out users, or users in the process of an
        // asynchronous sign-out operation. Returning null makes the settings UI skip to the
        // next section. Also return null if this object isn't initialized (null profile).
        if (mProfile == null || !isSignedIn(mProfile)) {
            return null;
        }
        return super.getFragment();
    }

    // This just changes visual representation. Actual enabled flag in preference stays
    // always true to receive clicks (necessary to show "Managed by administrator" toast). This also
    // sets the visibility of the alert icon.
    private void setViewEnabledAndShowAlertIcon(boolean enabled, boolean alertIconVisible) {
        assert enabled || !alertIconVisible
                : "Alert icon should not be made visible if the view is disabled.";
        if (mViewEnabled == enabled && mShowAlertIcon == alertIconVisible) {
            return;
        }
        mViewEnabled = enabled;
        mShowAlertIcon = alertIconVisible;
        notifyChanged();
    }

    @Override
    public void onBindViewHolder(PreferenceViewHolder holder) {
        super.onBindViewHolder(holder);
        ViewUtils.setEnabledRecursive(holder.itemView, mViewEnabled);

        ImageView alertIcon = (ImageView) holder.findViewById(R.id.alert_icon);
        alertIcon.setVisibility(mShowAlertIcon ? View.VISIBLE : View.GONE);
        holder.itemView.setContentDescription(mContentDescription);

        // TODO(crbug.com/576944682): Remove the non-ring path once EnableAiSubscriptionAvatarRing
        // and AiSubscriptionAvatarRingFollowup are cleaned up.
        if (mProfileDataCache.isAiTierRingEnabled()) {
            // The avatar image already includes the ring padding. The signed-out and managed
            // icons get it as view padding, so they look the same as without the ring.
            @Px int padding = mIconIsAvatar ? 0 : mProfileDataCache.getAiTierRingPadding();
            holder.findViewById(android.R.id.icon).setPadding(padding, padding, padding, padding);
        }

        if (mUseSettingsIaRowSizing) {
            applySettingsIaRowSizing(holder);
        }
    }

    /**
     * Sets whether the account row uses the Settings IA row heights and padding. The account row
     * keeps its own layout, so the sizing is applied when the row binds.
     */
    public void setUseSettingsIaRowSizing(boolean useSettingsIaRowSizing) {
        if (mUseSettingsIaRowSizing == useSettingsIaRowSizing) return;
        mUseSettingsIaRowSizing = useSettingsIaRowSizing;
        notifyChanged();
    }

    /**
     * Aligns account row vertical padding (12dp) and heights (64dp single-line, 68dp two-line) with
     * {@code settings_ia_preference.xml}. Vertical padding stays on the text container so the AI
     * tier ring avatar (which includes extra outer ring space) remains vertically centered within
     * the same 64dp/68dp row height.
     */
    private void applySettingsIaRowSizing(PreferenceViewHolder holder) {
        Resources res = getContext().getResources();
        @Px
        int verticalPadding = res.getDimensionPixelSize(R.dimen.settings_ia_row_vertical_padding);
        holder.itemView.setMinimumHeight(
                res.getDimensionPixelSize(R.dimen.settings_ia_row_single_line_min_height));
        if (holder.findViewById(android.R.id.title) instanceof TextView titleView) {
            titleView.setMinHeight(
                    res.getDimensionPixelSize(R.dimen.settings_ia_row_title_min_height));
            titleView.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
            if (titleView.getParent() instanceof View textContainer) {
                textContainer.setMinimumHeight(0);
                textContainer.setPadding(
                        textContainer.getPaddingLeft(),
                        verticalPadding,
                        textContainer.getPaddingRight(),
                        verticalPadding);
            }
        }
        if (holder.findViewById(android.R.id.summary) instanceof TextView summaryView) {
            summaryView.setMinHeight(
                    res.getDimensionPixelSize(R.dimen.settings_ia_row_summary_min_height));
            summaryView.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        }
    }

    // SyncService.SyncStateChangedListener implementation.
    @Override
    public void syncStateChanged() {
        update();
    }

    // SignInAllowedObserver implementation.
    @Override
    public void onSignInAllowedChanged() {
        update();
    }

    // ProfileDataCache.Observer implementation.
    @Override
    public void onAccountsUpdated(List<DisplayableProfileData> accounts) {
        if (!SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            return;
        }
        update();
    }

    @Override
    public void onProfileDataUpdated(DisplayableProfileData profileData) {
        update();
    }
}
