// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.account_menu;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.view.View.OnClickListener;

import androidx.annotation.IntDef;
import androidx.annotation.Px;

import org.chromium.base.CallbackController;
import org.chromium.base.IntentUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.enterprise.util.ManagedBrowserUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.password_manager.GmsUpdateLauncher;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileAttributesStorage;
import org.chromium.chrome.browser.profiles.ProfileAttributesStorage.ProfileSummary;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.ProfileDataCache;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninManager.SignInStateObserver;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.subscription_eligibility.SubscriptionEligibilityServiceFactory;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.sync.SyncSettingsUtils;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabCreatorUtil;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorSupplier;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.ErrorCardProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.IdentityCardProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.ItemType;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.MenuItemProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.ProfileRowProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.PromoCardProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.SectionHeaderProperties;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.chrome.browser.ui.signin.SigninSurveyController.SigninSurveyType;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerBottomSheetStrings;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.settings.SettingsNavigation.SettingsFragment;
import org.chromium.components.browser_ui.util.AvatarGenerator;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.Tribool;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SigninPromoAction;
import org.chromium.components.sync.BookmarksLimitExceededHelpClickedSource;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.SyncService.SyncStateChangedListener;
import org.chromium.components.sync.UserActionableError;
import org.chromium.components.trusted_vault.TrustedVaultUserActionTriggerForUMA;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.text.Collator;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;

/** Mediator managing business logic and menu items for the Account Menu popup. */
@NullMarked
public class AccountMenuMediator
        implements SignInStateObserver, ProfileDataCache.Observer, SyncStateChangedListener {
    /**
     * Events recorded for the account menu: the menu being shown, along with the sign-in state it
     * was shown in, and the item the user selected in it. These values are persisted to logs.
     * Entries should not be renumbered and numeric values should never be reused.
     */
    // LINT.IfChange(AccountMenuEvent)
    @IntDef({
        Event.SHOWN_SIGNED_OUT,
        Event.SHOWN_SIGNED_OUT_SIGNIN_DISABLED,
        Event.SHOWN_SIGNED_IN,
        Event.SHOWN_SIGNED_IN_WITH_ERROR,
        Event.SIGNIN_PROMO_CLICKED,
        Event.PASSWORDS_AND_AUTOFILL_CLICKED,
        Event.NEW_INCOGNITO_TAB_CLICKED,
        Event.NEW_INCOGNITO_WINDOW_CLICKED,
        Event.MANAGE_GOOGLE_ACCOUNT_CLICKED,
        Event.ACCOUNT_SETTINGS_CLICKED,
        Event.MANAGED_HEADER_CLICKED
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface Event {
        /** The menu was shown, the user is signed out and the sign-in promo card is shown. */
        int SHOWN_SIGNED_OUT = 0;

        /**
         * The menu was shown, the user is signed out and sign-in is disallowed, so no promo card is
         * shown.
         */
        int SHOWN_SIGNED_OUT_SIGNIN_DISABLED = 1;

        /** The menu was shown, the user is signed in and the identity card is shown. */
        int SHOWN_SIGNED_IN = 2;

        /** The menu was shown, the user is signed in but has an error requiring their attention. */
        int SHOWN_SIGNED_IN_WITH_ERROR = 3;

        /** The user selected the sign-in button on the promo card. */
        int SIGNIN_PROMO_CLICKED = 4;

        /** The user selected the "Passwords and autofill" item. */
        int PASSWORDS_AND_AUTOFILL_CLICKED = 5;

        /** The user selected the "New Incognito tab" item. */
        int NEW_INCOGNITO_TAB_CLICKED = 6;

        /** The user selected the "New Incognito window" item. */
        int NEW_INCOGNITO_WINDOW_CLICKED = 7;

        /** The user selected the "Manage your Google Account" item. */
        int MANAGE_GOOGLE_ACCOUNT_CLICKED = 8;

        /** The user selected the account settings item, shown to signed-in users. */
        int ACCOUNT_SETTINGS_CLICKED = 9;

        /** The user selected the managed header button, shown to signed-in managed users. */
        int MANAGED_HEADER_CLICKED = 10;

        int COUNT = 11;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:AccountMenuEvent)

    private final Context mContext;
    private final Profile mProfile;
    private final WindowAndroid mWindowAndroid;
    private final ModelList mModelList;
    private final @Nullable BottomSheetSigninAndHistorySyncCoordinator mSigninCoordinator;
    private final SigninAndHistorySyncActivityLauncher mSigninLauncher;
    private final CustomTabLauncher mCustomTabLauncher;
    private final Runnable mDismissCallback;
    private @Nullable CallbackController mCallbackController = new CallbackController();
    private @Nullable ProfileDataCache mProfileDataCache;
    private @Nullable ProfileAttributesStorage mObservedProfileAttributesStorage;
    private final ProfileAttributesStorage.Observer mProfileAttributesStorageObserver =
            new ProfileAttributesStorage.Observer() {
                @Override
                public void onProfileAdded(String profilePath) {
                    updateMenuItems(/* recordShownMetrics= */ false);
                }

                @Override
                public void onProfileWasRemoved(String profilePath) {
                    updateMenuItems(/* recordShownMetrics= */ false);
                }

                @Override
                public void onProfileNameChanged(String profilePath) {
                    updateMenuItems(/* recordShownMetrics= */ false);
                }

                @Override
                public void onProfileAvatarChanged(String profilePath) {
                    updateMenuItems(/* recordShownMetrics= */ false);
                }

                @Override
                public void onProfileIsOmittedChanged(String profilePath) {
                    updateMenuItems(/* recordShownMetrics= */ false);
                }
            };
    private final SigninManager mSigninManager;
    private final IdentityManager mIdentityManager;
    private final SyncService mSyncService;

    public AccountMenuMediator(
            Context context,
            Profile profile,
            WindowAndroid windowAndroid,
            ModelList modelList,
            @Nullable BottomSheetSigninAndHistorySyncCoordinator signinCoordinator,
            SigninAndHistorySyncActivityLauncher signinLauncher,
            CustomTabLauncher customTabLauncher,
            Runnable dismissCallback) {
        mContext = context;
        mProfile = profile;
        mWindowAndroid = windowAndroid;
        mModelList = modelList;
        mSigninCoordinator = signinCoordinator;
        mSigninLauncher = signinLauncher;
        mCustomTabLauncher = customTabLauncher;
        mDismissCallback = dismissCallback;

        mSigninManager = assumeNonNull(IdentityServicesProvider.get().getSigninManager(mProfile));
        mSigninManager.addSignInStateObserver(this);
        mIdentityManager =
                assertNonNull(IdentityServicesProvider.get().getIdentityManager(mProfile));
        mSyncService = assertNonNull(SyncServiceFactory.getForProfile(mProfile));
        mSyncService.addSyncStateChangedListener(this);
        if (ChromeFeatureList.sAndroidMultiprofile.isEnabled()) {
            mObservedProfileAttributesStorage = ProfileAttributesStorage.get();
            mObservedProfileAttributesStorage.addObserver(mProfileAttributesStorageObserver);
        }

        updateMenuItems(/* recordShownMetrics= */ false);
    }

    // SignInStateObserver implementation.
    @Override
    public void onSignInAllowedChanged() {
        updateMenuItems(/* recordShownMetrics= */ false);
    }

    @Override
    public void onSignedIn() {
        updateMenuItems(/* recordShownMetrics= */ false);
    }

    @Override
    public void onSignedOut() {
        updateMenuItems(/* recordShownMetrics= */ false);
    }

    /** {@link SyncStateChangedListener} implementation. */
    @Override
    public void syncStateChanged() {
        updateMenuItems(/* recordShownMetrics= */ false);
    }

    /**
     * Populates the menu action items.
     *
     * @param recordShownMetrics Whether to record that the menu became visible to the user. Only
     *     set by the coordinator when it is about to show the popup.
     */
    public void updateMenuItems(boolean recordShownMetrics) {
        mModelList.clear();

        maybeAddHeader(recordShownMetrics);

        boolean isSignedIn = mIdentityManager.hasPrimaryAccount();
        if (isSignedIn) {
            mModelList.add(
                    createPasswordsAndAutofillItem(
                            /* isSectionTop= */ true, /* isSectionBottom= */ false));
            mModelList.add(
                    createManageGoogleAccountItem(
                            /* isSectionTop= */ false, /* isSectionBottom= */ false));
            mModelList.add(
                    createAccountSettingsItem(
                            /* isSectionTop= */ false, /* isSectionBottom= */ true));
        } else {
            mModelList.add(
                    createPasswordsAndAutofillItem(
                            /* isSectionTop= */ true, /* isSectionBottom= */ true));
        }

        if (IncognitoUtils.isIncognitoModeEnabled(mProfile)) {
            if (!SigninFeatureMap.isEnabled(
                    SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)) {
                // TODO(crbug.com/565733817): Remove when SigninButtonProfileMenuRefinements is
                // launched.
                mModelList.add(new ListItem(ItemType.DIVIDER, new PropertyModel()));
            }
            mModelList.add(
                    createIncognitoItem(/* isSectionTop= */ true, /* isSectionBottom= */ true));
        }

        if (ChromeFeatureList.sAndroidMultiprofile.isEnabled() && !hasSupervisedPrimaryAccount()) {
            addBrowseAsSection();
            mModelList.add(createAddProfileItem());
        }
    }

    /**
     * Returns whether the current profile has a primary account that is (or may be) subject to
     * parental controls. Defaults to true when the capability is unknown.
     */
    private boolean hasSupervisedPrimaryAccount() {
        @Nullable AccountInfo primaryAccount = mIdentityManager.getPrimaryAccountInfo();
        return primaryAccount != null
                && primaryAccount.getAccountCapabilities().isSubjectToParentalControls()
                        != Tribool.FALSE;
    }

    /** Cleans up observers and resources. */
    public void destroy() {
        if (mObservedProfileAttributesStorage != null) {
            mObservedProfileAttributesStorage.removeObserver(mProfileAttributesStorageObserver);
            mObservedProfileAttributesStorage = null;
        }
        mSyncService.removeSyncStateChangedListener(this);
        mSigninManager.removeSignInStateObserver(this);
        if (mCallbackController != null) {
            mCallbackController.destroy();
            mCallbackController = null;
        }
        if (mProfileDataCache != null) {
            mProfileDataCache.removeObserver(this);
            mProfileDataCache = null;
        }
    }

    @Override
    public void onProfileDataUpdated(DisplayableProfileData profileData) {
        AccountInfo primaryAccount = mIdentityManager.getPrimaryAccountInfo();
        if (primaryAccount == null || !primaryAccount.getId().equals(profileData.getAccountId())) {
            return;
        }

        for (ListItem item : mModelList) {
            if (item.type == ItemType.IDENTITY_CARD) {
                item.model.set(IdentityCardProperties.PROFILE_DATA, profileData);
                break;
            }
        }
    }

    private void maybeAddHeader(boolean recordShownMetrics) {
        AccountInfo accountInfo = mIdentityManager.getPrimaryAccountInfo();

        final @Event int shownEvent;
        if (accountInfo != null) {
            addIdentityCard(accountInfo);
            maybeAddErrorCard(accountInfo);
            boolean hasIdentityError =
                    mSyncService.getUserActionableError() != UserActionableError.NONE;
            shownEvent =
                    hasIdentityError ? Event.SHOWN_SIGNED_IN_WITH_ERROR : Event.SHOWN_SIGNED_IN;
        } else if (mSigninManager.isSigninAllowed()) {
            addPromoCard();
            shownEvent = Event.SHOWN_SIGNED_OUT;
            if (recordShownMetrics) {
                // The promo card is part of the menu, so sign-in was offered to the user.
                SigninMetricsUtils.logSigninOffered(
                        SigninPromoAction.NO_SIGNIN_PROMO,
                        SigninAccessPoint.ACCOUNT_MENU_SIGNED_OUT_STATE);
            }
        } else {
            shownEvent = Event.SHOWN_SIGNED_OUT_SIGNIN_DISABLED;
        }

        if (recordShownMetrics) {
            recordEvent(shownEvent);
        }
    }

    private void addIdentityCard(AccountInfo accountInfo) {
        if (mProfileDataCache == null) {
            mProfileDataCache = createProfileDataCache();
            mProfileDataCache.addObserver(this);
        }
        DisplayableProfileData profileData = mProfileDataCache.getById(accountInfo.getId());
        boolean hasRefinements =
                SigninFeatureMap.isEnabled(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS);
        boolean isProfileManaged = hasRefinements && ManagedBrowserUtils.isProfileManaged(mProfile);
        PropertyModel model =
                hasRefinements
                        ? IdentityCardProperties.createModel(
                                profileData,
                                isProfileManaged,
                                isProfileManaged ? createManagedHeaderClickListener() : null)
                        : IdentityCardProperties.createModel(profileData);
        // Lets the card make room for the AI tier ring.
        if (mProfileDataCache.isAiTierRingEnabled()) {
            model.set(
                    IdentityCardProperties.AI_TIER_RING_PADDING,
                    mProfileDataCache.getAiTierRingPadding());
        }
        mModelList.add(new ListItem(ItemType.IDENTITY_CARD, model));
        if (hasRefinements && !isProfileManaged && mCallbackController != null) {
            CoreAccountId accountId = accountInfo.getId();
            mSigninManager.isAccountManaged(
                    accountInfo,
                    mCallbackController.makeCancelable(
                            isManaged -> updateAccountManagedHeader(accountId, isManaged)));
        }
    }

    /**
     * Creates the cache of the identity card's avatar. With the AI tier ring, the images are larger
     * than the avatar to leave room for the ring, which is hidden while there is an identity error.
     */
    private ProfileDataCache createProfileDataCache() {
        // TODO(crbug.com/576944682): Keep only the ring path after flag cleanup.
        if (!SigninFeatureMap.getInstance().isAiTierRingFollowupEnabled()) {
            return ProfileDataCache.create(
                    mContext, mIdentityManager, R.dimen.account_menu_avatar_size);
        }
        Resources resources = mContext.getResources();
        @Px
        int ringThickness = resources.getDimensionPixelSize(R.dimen.ai_tier_ring_thickness_large);
        // The cache shrinks the avatar by the ring and its spacing on each side. Adding them in
        // pixels, rather than using a dimen with the image size in dp, keeps the avatar exactly as
        // large as without the ring at every density.
        @Px
        int imageSize =
                resources.getDimensionPixelSize(R.dimen.account_menu_avatar_size)
                        + 2
                                * (ringThickness
                                        + resources.getDimensionPixelSize(
                                                R.dimen.ai_tier_ring_spacing));
        return ProfileDataCache.createWithAiTierRing(
                mContext,
                mIdentityManager,
                SubscriptionEligibilityServiceFactory.getForProfile(mProfile),
                mSyncService,
                imageSize,
                ringThickness);
    }

    private void maybeAddErrorCard(AccountInfo accountInfo) {
        if (!SigninFeatureMap.isEnabled(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)) {
            return;
        }
        // TODO(crbug.com/555648510): Record a AccountMenu.Event for error card button click.
        @UserActionableError int error = mSyncService.getUserActionableError();
        if (error != UserActionableError.NONE) {
            mModelList.add(
                    new ListItem(
                            ItemType.ERROR_CARD,
                            ErrorCardProperties.createModel(
                                    error,
                                    accountInfo,
                                    () -> {
                                        mDismissCallback.run();
                                        onErrorCardClicked(error);
                                    })));
        }
    }

    private void onErrorCardClicked(@UserActionableError int error) {
        @Nullable AccountInfo primaryAccountInfo = mIdentityManager.getPrimaryAccountInfo();
        var activity = mWindowAndroid.getActivity().get();
        if (primaryAccountInfo == null || activity == null) {
            return;
        }

        // TODO(crbug.com/555648510): Move the switch block inside SyncSettingUtils.
        switch (error) {
            case UserActionableError.SIGN_IN_NEEDS_UPDATE:
                AccountManagerFacadeProvider.getInstance()
                        .updateCredentials(primaryAccountInfo.getId(), activity, null);
                return;
            case UserActionableError.NEEDS_PASSPHRASE:
                // TODO(crbug.com/555648510): Create passphrase modal dialog and use here.
                return;
            case UserActionableError.NEEDS_CLIENT_UPGRADE:
                // Opens the client in play store for update.
                Intent intent = new Intent(Intent.ACTION_VIEW);
                intent.setData(Uri.parse("market://details?id=" + mContext.getPackageName()));
                intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                IntentUtils.safeStartActivity(mContext, intent);
                return;
            case UserActionableError.NEEDS_TRUSTED_VAULT_KEY_FOR_EVERYTHING:
            case UserActionableError.NEEDS_TRUSTED_VAULT_KEY_FOR_PASSWORDS:
                SyncSettingsUtils.openTrustedVaultKeyRetrievalDialog(
                        mContext,
                        primaryAccountInfo,
                        TrustedVaultUserActionTriggerForUMA.ACCOUNT_MENU);
                return;
            case UserActionableError.TRUSTED_VAULT_RECOVERABILITY_DEGRADED_FOR_EVERYTHING:
            case UserActionableError.TRUSTED_VAULT_RECOVERABILITY_DEGRADED_FOR_PASSWORDS:
                SyncSettingsUtils.openTrustedVaultRecoverabilityDegradedDialog(
                        mContext,
                        primaryAccountInfo,
                        TrustedVaultUserActionTriggerForUMA.ACCOUNT_MENU);
                return;
            case UserActionableError.NEEDS_UPM_BACKEND_UPGRADE:
                GmsUpdateLauncher.launch(mContext);
                return;
            case UserActionableError.BOOKMARKS_LIMIT_EXCEEDED:
                SyncSettingsUtils.openBookmarkLimitHelpPage(
                        activity,
                        mSyncService,
                        BookmarksLimitExceededHelpClickedSource.ACCOUNT_MENU,
                        mCustomTabLauncher);
                return;
            case UserActionableError.DEVICE_MANAGEMENT_ERROR:
                SyncSettingsUtils.openDeviceManagementResolution(mContext, mSyncService);
                return;
            case UserActionableError.NONE:
                assert false;
        }
    }

    private void updateAccountManagedHeader(CoreAccountId accountId, boolean isAccountManaged) {
        AccountInfo primaryAccount = mIdentityManager.getPrimaryAccountInfo();
        if (!isAccountManaged
                || primaryAccount == null
                || !primaryAccount.getId().equals(accountId)) {
            return;
        }
        for (ListItem item : mModelList) {
            if (item.type == ItemType.IDENTITY_CARD) {
                item.model.set(IdentityCardProperties.SHOULD_DISPLAY_MANAGED_HEADER, true);
                item.model.set(
                        IdentityCardProperties.MANAGED_HEADER_CLICK_LISTENER,
                        createManagedHeaderClickListener());
                break;
            }
        }
    }

    private OnClickListener createManagedHeaderClickListener() {
        return v -> {
            recordEvent(Event.MANAGED_HEADER_CLICKED);
            mDismissCallback.run();
            openManagementPage();
        };
    }

    private void addPromoCard() {
        mModelList.add(
                new ListItem(
                        ItemType.PROMO_CARD,
                        PromoCardProperties.createModel(
                                v -> {
                                    recordEvent(Event.SIGNIN_PROMO_CLICKED);
                                    mDismissCallback.run();
                                    startSigninFlow();
                                })));
    }

    private void startSigninFlow() {
        if (!mSigninManager.isSigninAllowed()) {
            return;
        }

        Profile originalProfile = mProfile.getOriginalProfile();
        String title = mContext.getString(R.string.signin_account_picker_bottom_sheet_title);
        String subtitle =
                mContext.getString(R.string.signin_account_picker_bottom_sheet_benefits_subtitle);
        AccountPickerBottomSheetStrings bottomSheetStrings =
                new AccountPickerBottomSheetStrings.Builder(title)
                        .setSubtitleString(subtitle)
                        .build();
        BottomSheetSigninAndHistorySyncConfig config =
                new BottomSheetSigninAndHistorySyncConfig.Builder(
                                bottomSheetStrings,
                                NoAccountSigninMode.BOTTOM_SHEET,
                                WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET,
                                HistorySyncConfig.OptInMode.OPTIONAL,
                                mContext.getString(R.string.history_sync_title),
                                mContext.getString(R.string.history_sync_subtitle))
                        .signinSurveyType(SigninSurveyType.NTP_SIGNIN_BUTTON)
                        .build();

        if (SigninFeatureMap.getInstance().isActivitylessSigninAllEntryPointEnabled()) {
            assumeNonNull(mSigninCoordinator).startSigninFlow(config);
        } else {
            @Nullable Intent intent =
                    mSigninLauncher.createBottomSheetSigninIntentOrShowErrorLegacy(
                            mContext,
                            originalProfile,
                            config,
                            SigninAccessPoint.ACCOUNT_MENU_SIGNED_OUT_STATE);
            if (intent != null) {
                mContext.startActivity(intent);
            }
        }
    }

    private void openAutofillSettings() {
        SettingsNavigation settingsNavigation =
                SettingsNavigationFactory.createSettingsNavigation();
        settingsNavigation.startSettings(mContext, SettingsFragment.AUTOFILL_AND_PASSWORDS);
    }

    private void openAccountSettings() {
        SettingsNavigation settingsNavigation =
                SettingsNavigationFactory.createSettingsNavigation();
        settingsNavigation.startSettings(mContext, SettingsFragment.MAIN);
    }

    private void openManagementPage() {
        TabModelSelector selector = TabModelSelectorSupplier.getValueOrNullFrom(mWindowAndroid);
        if (selector != null) {
            TabCreator tabCreator =
                    selector.getTabCreatorManager().getTabCreator(/* incognito= */ false);
            tabCreator.launchUrl(UrlConstants.MANAGEMENT_URL, TabLaunchType.FROM_CHROME_UI);
        }
    }

    /** Opens a new Incognito window if supported, or a new Incognito tab otherwise. */
    private void openIncognito() {
        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            Activity activity = mWindowAndroid.getActivity().get();
            if (activity != null) {
                MultiInstanceOrchestratorFactory.getInstance()
                        .createNewWindow(
                                activity,
                                mProfile.getOrCreatePrimaryOtrProfile(),
                                /* additionalIntentExtras= */ null,
                                /* startActivityOptions= */ null,
                                NewWindowAppSource.ACCOUNT_MENU);
            }
        } else {
            TabModelSelector selector = TabModelSelectorSupplier.getValueOrNullFrom(mWindowAndroid);
            if (selector != null) {
                TabCreator incognitoTabCreator =
                        selector.getTabCreatorManager().getTabCreator(/* incognito= */ true);
                TabCreatorUtil.launchNtp(incognitoTabCreator);
            }
        }
    }

    private ListItem createPasswordsAndAutofillItem(boolean isSectionTop, boolean isSectionBottom) {
        return new ListItem(
                ItemType.MENU_ITEM,
                MenuItemProperties.createModel(
                        R.string.menu_passwords_and_autofill,
                        R.drawable.ic_password_manager_24dp,
                        v -> {
                            recordEvent(Event.PASSWORDS_AND_AUTOFILL_CLICKED);
                            mDismissCallback.run();
                            openAutofillSettings();
                        },
                        isSectionTop,
                        isSectionBottom));
    }

    private ListItem createManageGoogleAccountItem(boolean isSectionTop, boolean isSectionBottom) {
        return new ListItem(
                ItemType.MENU_ITEM,
                MenuItemProperties.createModel(
                        R.string.manage_your_google_account,
                        R.drawable.ic_google_services_24dp,
                        v -> {
                            recordEvent(Event.MANAGE_GOOGLE_ACCOUNT_CLICKED);
                            mDismissCallback.run();
                            mSigninLauncher.openManageGoogleAccount(mContext);
                        },
                        isSectionTop,
                        isSectionBottom));
    }

    private ListItem createAccountSettingsItem(boolean isSectionTop, boolean isSectionBottom) {
        boolean showIconBadge =
                !SigninFeatureMap.isEnabled(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
                        && mSyncService.getUserActionableError() != UserActionableError.NONE;
        return new ListItem(
                ItemType.MENU_ITEM,
                MenuItemProperties.createModel(
                        R.string.profile_menu_account_settings_button,
                        R.drawable.settings_cog,
                        v -> {
                            recordEvent(Event.ACCOUNT_SETTINGS_CLICKED);
                            mDismissCallback.run();
                            openAccountSettings();
                        },
                        showIconBadge,
                        isSectionTop,
                        isSectionBottom));
    }

    private ListItem createIncognitoItem(boolean isSectionTop, boolean isSectionBottom) {
        boolean openAsWindow = IncognitoUtils.shouldOpenIncognitoAsWindow();
        int titleRes =
                openAsWindow ? R.string.menu_new_incognito_window : R.string.menu_new_incognito_tab;
        return new ListItem(
                ItemType.MENU_ITEM,
                MenuItemProperties.createModel(
                        titleRes,
                        R.drawable.ic_incognito_24dp,
                        v -> {
                            recordEvent(
                                    openAsWindow
                                            ? Event.NEW_INCOGNITO_WINDOW_CLICKED
                                            : Event.NEW_INCOGNITO_TAB_CLICKED);
                            mDismissCallback.run();
                            openIncognito();
                        },
                        isSectionTop,
                        isSectionBottom));
    }

    /** Records an account menu event: the menu being shown, or an item being selected in it. */
    private static void recordEvent(@Event int event) {
        RecordHistogram.recordEnumeratedHistogram("Signin.AccountMenu.Event", event, Event.COUNT);
    }

    /** Returns the "Add Chrome profile" item that creates a new profile. */
    private ListItem createAddProfileItem() {
        return new ListItem(
                ItemType.MENU_ITEM,
                MenuItemProperties.createModel(
                        R.string.account_menu_add_chrome_profile,
                        R.drawable.ic_add_24dp,
                        v -> {
                            // TODO(crbug.com/581216152): Record metrics for the "Add" item.
                            mDismissCallback.run();
                            createAndOpenNewProfile();
                        },
                        /* isSectionTop= */ true,
                        /* isSectionBottom= */ true));
    }

    /** Creates a new profile and opens it in a new window. */
    private void createAndOpenNewProfile() {
        if (mCallbackController == null) {
            return;
        }
        // Only called with AndroidMultiprofile enabled, in which case the storage is observed.
        String name = assumeNonNull(mObservedProfileAttributesStorage).chooseNameForNewProfile();
        assert !name.isEmpty();
        ProfileManager.createMultiProfileAsync(
                name, mCallbackController.makeCancelable(this::openWindowForProfile));
    }

    /**
     * Adds the "Other Chrome profiles" section with a header, then a row for each profile in {@link
     * ProfileAttributesStorage} other than the current one, showing its name and avatar.
     */
    private void addBrowseAsSection() {
        String currentProfileBaseName = mProfile.getBaseName();
        // Only called with AndroidMultiprofile enabled, in which case the storage is observed.
        List<ProfileSummary> summaries =
                assumeNonNull(mObservedProfileAttributesStorage).getSummariesForAllProfiles();
        // Native returns the profiles in hash map order. Sort them by the name shown, then by
        // directory for profiles with the same name.
        summaries.sort(
                Comparator.comparing(ProfileSummary::getName, Collator.getInstance())
                        .thenComparing(ProfileSummary::getBaseName));
        int iconSizePx =
                mContext.getResources().getDimensionPixelSize(R.dimen.account_menu_item_icon_size);
        List<ListItem> profileRows = new ArrayList<>();
        for (ProfileSummary summary : summaries) {
            if (summary.getBaseName().equals(currentProfileBaseName)) {
                continue;
            }
            @Nullable Bitmap avatarBitmap = summary.getAvatar();
            @Nullable Drawable avatar =
                    avatarBitmap != null
                            ? AvatarGenerator.makeRoundAvatar(
                                    mContext.getResources(), avatarBitmap, iconSizePx)
                            : null;
            profileRows.add(
                    new ListItem(
                            ItemType.PROFILE_ROW,
                            ProfileRowProperties.createModel(
                                    summary.getName(),
                                    avatar,
                                    v -> {
                                        mDismissCallback.run();
                                        switchToProfile(summary.getProfileToken());
                                    },
                                    /* isSectionTop= */ profileRows.isEmpty(),
                                    /* isSectionBottom= */ false)));
        }

        if (profileRows.isEmpty()) {
            return;
        }
        profileRows
                .get(profileRows.size() - 1)
                .model
                .set(ProfileRowProperties.IS_SECTION_BOTTOM, true);
        addBrowseAsHeader();
        mModelList.addAll(profileRows);
    }

    private void addBrowseAsHeader() {
        String header = mContext.getString(R.string.profile_menu_profiles_list_title);
        mModelList.add(
                new ListItem(ItemType.SECTION_HEADER, SectionHeaderProperties.createModel(header)));
    }

    /**
     * Loads the profile identified by {@code profileToken} and focuses an existing window for it,
     * or opens a new window if none is open.
     */
    private void switchToProfile(String profileToken) {
        if (mCallbackController == null) {
            return;
        }
        ProfileTokenUtils.resolveProfileToken(
                profileToken,
                mCallbackController.makeCancelable(this::switchOrCreateProfileWindow));
    }

    /**
     * Focuses an existing window for {@code profile} or opens a new one if {@code profile} and the
     * host activity are available.
     */
    private void switchOrCreateProfileWindow(@Nullable Profile profile) {
        if (profile == null || profile.shutdownStarted()) {
            return;
        }
        Activity activity = mWindowAndroid.getActivity().get();
        if (activity == null || activity.isFinishing() || activity.isDestroyed()) {
            return;
        }
        MultiInstanceOrchestratorFactory.getInstance()
                .focusExistingWindowOrCreateNewForProfile(
                        activity, profile, NewWindowAppSource.ACCOUNT_MENU);
    }

    /** Opens {@code profile} in a new window if it and the host activity are available. */
    private void openWindowForProfile(@Nullable Profile profile) {
        if (profile == null) {
            return;
        }
        Activity activity = mWindowAndroid.getActivity().get();
        if (activity == null) {
            return;
        }
        MultiInstanceOrchestratorFactory.getInstance()
                .createNewWindow(
                        activity,
                        profile,
                        /* additionalIntentExtras= */ null,
                        /* startActivityOptions= */ null,
                        NewWindowAppSource.ACCOUNT_MENU);
    }
}
