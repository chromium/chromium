// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.sync.settings;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.os.Bundle;
import android.view.Menu;
import android.view.MenuInflater;
import android.view.MenuItem;

import androidx.annotation.VisibleForTesting;
import androidx.preference.Preference;
import androidx.preference.PreferenceGroup;

import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.contextualsearch.ContextualSearchFieldTrial;
import org.chromium.chrome.browser.contextualsearch.ContextualSearchManager;
import org.chromium.chrome.browser.metrics.ChangeMetricsReportingStateCalledFrom;
import org.chromium.chrome.browser.metrics.UmaSessionStats;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.price_tracking.PriceTrackingUtilities;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManagerImpl;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.ChromeBaseSettingsFragment;
import org.chromium.chrome.browser.settings.ChromeManagedPreferenceDelegate;
import org.chromium.chrome.browser.settings.search.ChromeBaseSearchIndexProvider;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.UnifiedConsentServiceBridge;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.SignOutCoordinator;
import org.chromium.chrome.browser.usage_stats.UsageStatsConsentDialog;
import org.chromium.components.browser_ui.settings.ChromeSwitchPreference;
import org.chromium.components.browser_ui.settings.ManagedPreferenceDelegate;
import org.chromium.components.browser_ui.settings.SettingsUtils;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.commerce.core.CommerceFeatureUtils;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.metrics.SignoutReason;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.modaldialog.ModalDialogManagerHolder;

/**
 * Settings fragment controlling a number of features communicating with Google services, such as
 * search autocomplete and the automatic upload of crash reports.
 */
@NullMarked
public class GoogleServicesSettings extends ChromeBaseSettingsFragment
        implements Preference.OnPreferenceChangeListener {
    // No longer used. Do not delete. Do not reuse these same strings.
    // private static final String SIGN_OUT_DIALOG_TAG = "sign_out_dialog_tag";
    // public static final String PREF_AUTOFILL_ASSISTANT = "autofill_assistant";
    // public static final String PREF_AUTOFILL_ASSISTANT_SUBSECTION =
    // "autofill_assistant_subsection";

    @VisibleForTesting public static final String PREF_ALLOW_SIGNIN = "allow_signin";

    private static final String PREF_SEARCH_SUGGESTIONS = "search_suggestions";

    @VisibleForTesting
    public static final String PREF_USAGE_AND_CRASH_REPORTING = "usage_and_crash_reports";

    private static final String PREF_URL_KEYED_ANONYMIZED_DATA = "url_keyed_anonymized_data";
    private static final String PREF_CONTEXTUAL_SEARCH = "contextual_search";

    @VisibleForTesting
    public static final String PREF_USAGE_STATS_REPORTING = "usage_stats_reporting";

    @VisibleForTesting
    public static final String PREF_PRICE_TRACKING_ANNOTATIONS = "price_tracking_annotations";

    private static final String PREF_PRICE_NOTIFICATION_SECTION = "price_notifications_section";

    private final PrivacyPreferencesManagerImpl mPrivacyPrefManager =
            PrivacyPreferencesManagerImpl.getInstance();

    private ManagedPreferenceDelegate mManagedPreferenceDelegate;
    private PrefService mPrefService;

    private ChromeSwitchPreference mAllowSignin;
    private ChromeSwitchPreference mSearchSuggestions;
    private ChromeSwitchPreference mUsageAndCrashReporting;
    private ChromeSwitchPreference mUrlKeyedAnonymizedData;
    private @Nullable ChromeSwitchPreference mPriceTrackingAnnotations;
    private @Nullable Preference mContextualSearch;
    private @Nullable Preference mPriceNotificationSection;
    private @Nullable Preference mUsageStatsReporting;
    private @Nullable OneshotSupplier<SnackbarManager> mSnackbarManagerSupplier;
    private final SettableMonotonicObservableSupplier<String> mPageTitle =
            ObservableSuppliers.createMonotonic();

    @Override
    public void onCreatePreferences(@Nullable Bundle savedInstanceState, @Nullable String rootKey) {
        mPageTitle.set(getString(R.string.prefs_google_services));
        setHasOptionsMenu(true);

        mPrefService = UserPrefs.get(getProfile());
        mManagedPreferenceDelegate = createManagedPreferenceDelegate();

        SettingsUtils.addPreferencesFromResource(this, R.xml.google_services_preferences);

        mAllowSignin = (ChromeSwitchPreference) findPreference(PREF_ALLOW_SIGNIN);

        if (!shouldShowAllowSignIn(getProfile())) {
            // Do not display option to allow / disallow sign-in for supervised accounts since
            // these require the user to be signed-in and syncing.
            mAllowSignin.setVisible(false);
        } else {
            mAllowSignin.setOnPreferenceChangeListener(this);
            mAllowSignin.setManagedPreferenceDelegate(mManagedPreferenceDelegate);
        }

        mSearchSuggestions = (ChromeSwitchPreference) findPreference(PREF_SEARCH_SUGGESTIONS);
        mSearchSuggestions.setOnPreferenceChangeListener(this);
        mSearchSuggestions.setManagedPreferenceDelegate(mManagedPreferenceDelegate);

        mUsageAndCrashReporting =
                (ChromeSwitchPreference) findPreference(PREF_USAGE_AND_CRASH_REPORTING);
        mUsageAndCrashReporting.setOnPreferenceChangeListener(this);
        mUsageAndCrashReporting.setManagedPreferenceDelegate(mManagedPreferenceDelegate);
        // TODO(b/483043192): Add UI for new Metrics Consent settings.
        if (mPrivacyPrefManager.shouldUseMetricsChoiceRestructure()) {
            mUsageAndCrashReporting.setVisible(false);
        }

        mUrlKeyedAnonymizedData =
                (ChromeSwitchPreference) findPreference(PREF_URL_KEYED_ANONYMIZED_DATA);
        mUrlKeyedAnonymizedData.setOnPreferenceChangeListener(this);
        mUrlKeyedAnonymizedData.setManagedPreferenceDelegate(mManagedPreferenceDelegate);

        mContextualSearch = findPreference(PREF_CONTEXTUAL_SEARCH);
        if (!shouldShowContextualSearch()) {
            removePreference(getPreferenceScreen(), mContextualSearch);
            mContextualSearch = null;
        }

        mPriceTrackingAnnotations =
                (ChromeSwitchPreference) findPreference(PREF_PRICE_TRACKING_ANNOTATIONS);
        if (!shouldShowPriceTrackingAnnotations(getProfile())) {
            removePreference(getPreferenceScreen(), mPriceTrackingAnnotations);
            mPriceTrackingAnnotations = null;
        } else {
            mPriceTrackingAnnotations.setOnPreferenceChangeListener(this);
            mPriceTrackingAnnotations.setManagedPreferenceDelegate(mManagedPreferenceDelegate);
        }

        mPriceNotificationSection = findPreference(PREF_PRICE_NOTIFICATION_SECTION);
        if (shouldShowPriceNotificationSection(getProfile())) {
            mPriceNotificationSection.setVisible(true);
        } else {
            removePreference(getPreferenceScreen(), mPriceNotificationSection);
            mPriceNotificationSection = null;
        }

        mUsageStatsReporting = findPreference(PREF_USAGE_STATS_REPORTING);
        mUsageStatsReporting.setVisible(true);

        updatePreferences();
    }

    @Override
    public MonotonicObservableSupplier<String> getPageTitle() {
        return mPageTitle;
    }

    @Override
    public void onCreateOptionsMenu(Menu menu, MenuInflater inflater) {
        menu.clear();
        MenuItem help =
                menu.add(Menu.NONE, R.id.menu_id_targeted_help, Menu.NONE, getHelpMenuStringRes());
        help.setIcon(R.drawable.ic_help_24dp);
    }

    @Override
    public boolean onOptionsItemSelected(MenuItem item) {
        if (item.getItemId() == R.id.menu_id_targeted_help) {
            getHelpAndFeedbackLauncher()
                    .show(getActivity(), getString(R.string.help_context_sync_and_services), null);
            return true;
        }
        return false;
    }

    @Override
    public void onStart() {
        super.onStart();
        updatePreferences();
    }

    @Override
    public boolean onPreferenceChange(Preference preference, Object newValue) {
        String key = preference.getKey();
        if (PREF_ALLOW_SIGNIN.equals(key)) {
            assert !getProfile().isChild() : "A supervised account must not update allow sign-in.";

            IdentityManager identityManager =
                    assumeNonNull(IdentityServicesProvider.get().getIdentityManager(getProfile()));
            boolean shouldSignUserOut =
                    identityManager.hasPrimaryAccount() && !((boolean) newValue);
            if (!shouldSignUserOut) {
                mPrefService.setBoolean(Pref.SIGNIN_ALLOWED, (boolean) newValue);
                return true;
            }

            SignOutCoordinator.startSignOutFlow(
                    requireContext(),
                    getProfile(),
                    ((ModalDialogManagerHolder) getActivity()).getModalDialogManager(),
                    assertNonNull(assumeNonNull(mSnackbarManagerSupplier).get()),
                    SignoutReason.USER_DISABLED_ALLOW_CHROME_SIGN_IN,
                    /* showConfirmDialog= */ true,
                    /* offerDataDeletionChoice= */ false,
                    () -> {
                        mPrefService.setBoolean(Pref.SIGNIN_ALLOWED, false);
                        updatePreferences();
                    });
            // Don't change the preference state yet, it will be updated by SignOutCoordinator if
            // the user actually confirms the sign-out.
            return false;
        } else if (PREF_SEARCH_SUGGESTIONS.equals(key)) {
            mPrefService.setBoolean(Pref.SEARCH_SUGGEST_ENABLED, (boolean) newValue);
        } else if (PREF_USAGE_AND_CRASH_REPORTING.equals(key)) {
            UmaSessionStats.changeMetricsReportingState(
                    (boolean) newValue, ChangeMetricsReportingStateCalledFrom.UI_SETTINGS);
        } else if (PREF_URL_KEYED_ANONYMIZED_DATA.equals(key)) {
            UnifiedConsentServiceBridge.setUrlKeyedAnonymizedDataCollectionEnabled(
                    getProfile(), (boolean) newValue);
        } else if (PREF_PRICE_TRACKING_ANNOTATIONS.equals(key)) {
            PriceTrackingUtilities.setTrackPricesOnTabsEnabled(getProfile(), (boolean) newValue);
        }
        return true;
    }

    public void setSnackbarManagerSupplier(
            OneshotSupplier<SnackbarManager> snackbarManagerSupplier) {
        mSnackbarManagerSupplier = snackbarManagerSupplier;
    }

    private static void removePreference(PreferenceGroup from, Preference preference) {
        boolean found = from.removePreference(preference);
        assert found : "Don't have such preference! Preference key: " + preference.getKey();
    }

    private void updatePreferences() {
        mAllowSignin.setChecked(mPrefService.getBoolean(Pref.SIGNIN_ALLOWED));
        mSearchSuggestions.setChecked(mPrefService.getBoolean(Pref.SEARCH_SUGGEST_ENABLED));
        mUsageAndCrashReporting.setChecked(mPrivacyPrefManager.isUsageAndCrashReportingPermitted());
        mUrlKeyedAnonymizedData.setChecked(
                UnifiedConsentServiceBridge.isUrlKeyedAnonymizedDataCollectionEnabled(
                        getProfile()));

        if (mContextualSearch != null) {
            boolean isContextualSearchEnabled =
                    !ContextualSearchManager.isContextualSearchDisabled(getProfile());
            mContextualSearch.setSummary(
                    isContextualSearchEnabled ? R.string.text_on : R.string.text_off);
        }
        if (mPriceTrackingAnnotations != null) {
            mPriceTrackingAnnotations.setChecked(
                    PriceTrackingUtilities.isTrackPricesOnTabsEnabled(getProfile()));
        }
        if (mUsageStatsReporting != null) {
            if (shouldShowUsageStatsReporting(mPrefService)) {
                mUsageStatsReporting.setOnPreferenceClickListener(
                        preference -> {
                            UsageStatsConsentDialog.create(
                                            getActivity(),
                                            getProfile(),
                                            true,
                                            (didConfirm) -> {
                                                if (didConfirm) {
                                                    updatePreferences();
                                                }
                                            })
                                    .show();
                            return true;
                        });
            } else {
                removePreference(getPreferenceScreen(), mUsageStatsReporting);
                mUsageStatsReporting = null;
            }
        }
    }

    private static boolean shouldShowAllowSignIn(Profile profile) {
        return !profile.isChild();
    }

    private static boolean shouldShowContextualSearch() {
        return ContextualSearchFieldTrial.isEnabled() && !OmniboxCapabilities.isDesktopPlatform();
    }

    private static boolean shouldShowPriceTrackingAnnotations(Profile profile) {
        return PriceTrackingFeatures.allowUsersToDisablePriceAnnotations(profile);
    }

    private static boolean shouldShowPriceNotificationSection(Profile profile) {
        return CommerceFeatureUtils.isShoppingListEligible(
                ShoppingServiceFactory.getForProfile(profile));
    }

    private static boolean shouldShowUsageStatsReporting(PrefService prefService) {
        return prefService.getBoolean(Pref.USAGE_STATS_ENABLED);
    }

    private ChromeManagedPreferenceDelegate createManagedPreferenceDelegate() {
        return new ChromeManagedPreferenceDelegate(getProfile()) {
            @Override
            public boolean isPreferenceControlledByPolicy(Preference preference) {
                String key = preference.getKey();
                if (PREF_ALLOW_SIGNIN.equals(key)) {
                    return mPrefService.isManagedPreference(Pref.SIGNIN_ALLOWED);
                }
                if (PREF_SEARCH_SUGGESTIONS.equals(key)) {
                    return mPrefService.isManagedPreference(Pref.SEARCH_SUGGEST_ENABLED);
                }
                if (PREF_USAGE_AND_CRASH_REPORTING.equals(key)) {
                    return !PrivacyPreferencesManagerImpl.getInstance()
                            .isUsageAndCrashReportingPermittedByPolicy();
                }
                if (PREF_URL_KEYED_ANONYMIZED_DATA.equals(key)) {
                    return UnifiedConsentServiceBridge.isUrlKeyedAnonymizedDataCollectionManaged(
                            getProfile());
                }
                return false;
            }
        };
    }

    @Override
    public @AnimationType int getAnimationType() {
        return AnimationType.PROPERTY;
    }

    @Override
    public @Nullable String getMainMenuKey() {
        return "google_services";
    }

    public static final ChromeBaseSearchIndexProvider SEARCH_INDEX_DATA_PROVIDER =
            new ChromeBaseSearchIndexProvider(
                    GoogleServicesSettings.class.getName(), R.xml.google_services_preferences) {
                @Override
                public void updateDynamicPreferences(
                        Context context, SettingsIndexData indexData, Profile profile) {
                    if (!shouldShowAllowSignIn(profile)) {
                        indexData.removeEntry(getUniqueId(PREF_ALLOW_SIGNIN));
                    }

                    if (!shouldShowContextualSearch()) {
                        indexData.removeEntry(getUniqueId(PREF_CONTEXTUAL_SEARCH));
                    }

                    if (!shouldShowPriceTrackingAnnotations(profile)) {
                        indexData.removeEntry(getUniqueId(PREF_PRICE_TRACKING_ANNOTATIONS));
                    }

                    if (!shouldShowPriceNotificationSection(profile)) {
                        indexData.removeEntry(getUniqueId(PREF_PRICE_NOTIFICATION_SECTION));
                    }
                    if (!shouldShowUsageStatsReporting(UserPrefs.get(profile))) {
                        indexData.removeEntry(getUniqueId(PREF_USAGE_STATS_REPORTING));
                    }
                }
            };
}
