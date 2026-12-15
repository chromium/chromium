// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.privacy.settings;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.privacy.settings.UniversalOptOutSettings.shouldShowUniversalOptOutSettings;
import static org.chromium.components.content_settings.PrefNames.COOKIE_CONTROLS_MODE;

import android.content.Context;
import android.content.Intent;
import android.graphics.drawable.Drawable;
import android.os.Bundle;
import android.text.SpannableString;
import android.text.SpannableStringBuilder;
import android.text.style.ClickableSpan;
import android.view.Menu;
import android.view.MenuInflater;
import android.view.MenuItem;
import android.view.View;

import androidx.annotation.VisibleForTesting;
import androidx.preference.Preference;

import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.Callback;
import org.chromium.base.IntentUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.enterprise.util.ManagedBrowserUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.reauth.IncognitoReauthSettingSwitchPreference;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.prefetch.settings.PreloadPagesSettingsFragment;
import org.chromium.chrome.browser.privacy.secure_dns.SecureDnsSettings;
import org.chromium.chrome.browser.privacy_guide.PrivacyGuideFragment;
import org.chromium.chrome.browser.privacy_guide.PrivacyGuideInteractions;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.safe_browsing.AdvancedProtectionStatusManagerAndroidBridge;
import org.chromium.chrome.browser.safe_browsing.metrics.SettingsAccessPoint;
import org.chromium.chrome.browser.safe_browsing.settings.SafeBrowsingSettingsFragment;
import org.chromium.chrome.browser.safety_hub.SafetyHubExpandablePreference;
import org.chromium.chrome.browser.safety_hub.SafetyHubMetricUtils;
import org.chromium.chrome.browser.safety_hub.SafetyHubModuleProperties;
import org.chromium.chrome.browser.safety_hub.SafetyHubModuleViewBinder;
import org.chromium.chrome.browser.settings.ChromeBaseSettingsFragment;
import org.chromium.chrome.browser.settings.ChromeManagedPreferenceDelegate;
import org.chromium.chrome.browser.settings.MainSettings;
import org.chromium.chrome.browser.settings.SettingsIaArmHelper;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.settings.search.ChromeBaseSearchIndexProvider;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.ssl.HttpsFirstModeSettingsFragment;
import org.chromium.chrome.browser.sync.settings.GoogleServicesSettings;
import org.chromium.chrome.browser.sync.settings.ManageSyncSettings;
import org.chromium.chrome.browser.usage_stats.UsageStatsConsentDialog;
import org.chromium.components.browser_ui.settings.ChromeSwitchPreference;
import org.chromium.components.browser_ui.settings.SettingsFragment;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.settings.SettingsUtils;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.browser_ui.site_settings.ContentSettingsResources;
import org.chromium.components.browser_ui.site_settings.SingleCategorySettings;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridge;
import org.chromium.components.browser_ui.util.TraceEventVectorDrawableCompat;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.safe_browsing.OsAdditionalSecurityProvider;
import org.chromium.components.safe_browsing.OsAdditionalSecurityUtil;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.text.ChromeClickableSpan;
import org.chromium.ui.text.SpanApplier;
import org.chromium.ui.widget.ChromeBulletSpan;

import java.util.concurrent.TimeUnit;
import java.util.function.Consumer;

/** Fragment to keep track of the all the privacy related preferences. */
@NullMarked
public class PrivacySettings extends ChromeBaseSettingsFragment
        implements Preference.OnPreferenceChangeListener {
    private static final String PREF_CAN_MAKE_PAYMENT = "can_make_payment";
    private static final String PREF_PRELOAD_PAGES = "preload_pages";
    private static final String PREF_HTTPS_FIRST_MODE = "https_first_mode";
    // TODO(crbug.com/349860796): Remove once new settings are fully rolled out.
    private static final String PREF_HTTPS_FIRST_MODE_LEGACY = "https_first_mode_legacy";
    private static final String PREF_SECURE_DNS = "secure_dns";
    private static final String PREF_USAGE_STATS = "usage_stats_reporting";
    private static final String PREF_SAFE_BROWSING = "safe_browsing";
    private static final String PREF_PASSWORD_LEAK_DETECTION = "password_leak_detection";
    private static final String PREF_SYNC_AND_SERVICES_LINK = "sync_and_services_link";
    private static final String PREF_PRIVACY_GUIDE = "privacy_guide";
    private static final String PREF_INCOGNITO_LOCK = "incognito_lock";
    private static final String PREF_JAVASCRIPT_OPTIMIZER = "javascript_optimizer";
    @VisibleForTesting static final String PREF_DO_NOT_TRACK = "do_not_track";
    @VisibleForTesting static final String PREF_UNIVERSAL_OPT_OUT = "universal_opt_out";
    @VisibleForTesting static final String PREF_THIRD_PARTY_COOKIES = "third_party_cookies";
    private static final String PREF_ADVANCED_PROTECTION_INFO = "advanced_protection_info";
    @VisibleForTesting static final String PREF_SAFETY_CHECK_SECTION = "safety_check_section";
    private static final int SECURE_CONNECTIONS_MESSAGE_ID =
            R.string.settings_privacy_and_security_advanced_protection_secure_connections_bullet;
    private static final int JAVASCRIPT_OPTIMIZER_MESSAGE_ID =
            R.string.settings_privacy_and_security_advanced_protection_javascript_optimizer_bullet;
    private static final int WEB_GPU_DISABLED_MESSAGE_ID =
            R.string.settings_privacy_and_security_advanced_protection_webgpu_disabled_bullet;

    private IncognitoLockSettings mIncognitoLockSettings;
    private final SettableMonotonicObservableSupplier<String> mPageTitle =
            ObservableSuppliers.createMonotonic();

    /** Called when the advanced-protection javascript-optimizer-settings link is clicked. */
    @VisibleForTesting
    public static void onJavascriptOptimizerLinkClicked(Context context) {
        Bundle extras = new Bundle();
        extras.putString(SingleCategorySettings.EXTRA_CATEGORY, "javascript_optimizer");
        SettingsNavigation navigation = SettingsNavigationFactory.createSettingsNavigation(context);
        navigation.startSettings(
                context, SingleCategorySettings.class, extras, /* addToBackStack= */ true);
    }

    /** Creates {@link SpanInfo} for link which has the passed-in tag. */
    private static SpanApplier.SpanInfo createLink(
            Context context, String tag, Consumer<Context> clickCallback) {
        String startTag = "<" + tag + ">";
        String endTag = "</" + tag + ">";
        Callback<View> onClickCallback =
                v -> {
                    clickCallback.accept(context);
                };
        return new SpanApplier.SpanInfo(
                startTag, endTag, new ChromeClickableSpan(context, onClickCallback));
    }

    @Override
    public void onCreatePreferences(@Nullable Bundle savedInstanceState, @Nullable String rootKey) {
        mPageTitle.set(getString(R.string.prefs_privacy_security));

        SettingsUtils.addPreferencesFromResource(this, R.xml.privacy_preferences);

        Preference privacyGuidePreference = findPreference(PREF_PRIVACY_GUIDE);
        // Record the launch of PG from the S&P link-row entry point
        privacyGuidePreference.setOnPreferenceClickListener(
                preference -> {
                    RecordUserAction.record("Settings.PrivacyGuide.StartPrivacySettings");
                    RecordHistogram.recordEnumeratedHistogram(
                            "Settings.PrivacyGuide.EntryExit",
                            PrivacyGuideInteractions.SETTINGS_LINK_ROW_ENTRY,
                            PrivacyGuideInteractions.MAX_VALUE + 1);
                    UserPrefs.get(getProfile()).setBoolean(Pref.PRIVACY_GUIDE_VIEWED, true);

                    // Explicitly launch PrivacyGuideFragment from here so that the click is
                    // recorded above before navigating. The fragment implements
                    // EmbeddableSettingsPage, so it is shown as a regular settings page rather
                    // than in standalone mode.
                    SettingsNavigationFactory.createSettingsNavigation(requireContext())
                            .startSettings(
                                    getActivity(),
                                    PrivacyGuideFragment.class,
                                    /* fragmentArgs= */ null,
                                    /* addToBackStack= */ true);
                    return true;
                });
        if (getProfile().isChild()
                || ManagedBrowserUtils.isBrowserManaged(getProfile())
                || ManagedBrowserUtils.isProfileManaged(getProfile())) {
            getPreferenceScreen().removePreference(privacyGuidePreference);
        }

        IncognitoReauthSettingSwitchPreference incognitoReauthPreference =
                (IncognitoReauthSettingSwitchPreference) findPreference(PREF_INCOGNITO_LOCK);
        mIncognitoLockSettings = new IncognitoLockSettings(incognitoReauthPreference, getProfile());
        mIncognitoLockSettings.setUpIncognitoReauthPreference(getActivity());

        maybeShowAdvancedProtectionSection();

        Preference safeBrowsingPreference = findPreference(PREF_SAFE_BROWSING);
        safeBrowsingPreference.setSummary(
                SafeBrowsingSettingsFragment.getSafeBrowsingSummaryString(
                        getContext(), getProfile()));
        safeBrowsingPreference.setOnPreferenceClickListener(
                (preference) -> {
                    preference
                            .getExtras()
                            .putInt(
                                    SafeBrowsingSettingsFragment.ACCESS_POINT,
                                    SettingsAccessPoint.PARENT_SETTINGS);
                    return false;
                });

        setHasOptionsMenu(true);

        ChromeSwitchPreference passwordLeakTogglePref =
                (ChromeSwitchPreference) findPreference(PREF_PASSWORD_LEAK_DETECTION);
        passwordLeakTogglePref.setOnPreferenceChangeListener(this);

        ChromeSwitchPreference canMakePaymentPref =
                (ChromeSwitchPreference) findPreference(PREF_CAN_MAKE_PAYMENT);
        canMakePaymentPref.setOnPreferenceChangeListener(this);

        // TODO(crbug.com/349860796): Remove old version (PREF_HTTPS_FIRST_MODE_LEGACY)
        // when new settings are fully rolled out.
        Preference httpsFirstModePref = findPreference(PREF_HTTPS_FIRST_MODE);
        ChromeSwitchPreference httpsFirstModeLegacySwitchPref =
                (ChromeSwitchPreference) findPreference(PREF_HTTPS_FIRST_MODE_LEGACY);
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.HTTPS_FIRST_BALANCED_MODE)) {
            // Hide the old toggle pref if the feature flag is enabled.
            httpsFirstModeLegacySwitchPref.setVisible(false);

            httpsFirstModePref.setSummary(
                    HttpsFirstModeSettingsFragment.getSummary(getContext(), getProfile()));
        } else {
            // Hide the new pref item if the feature flag isn't enabled.
            httpsFirstModePref.setVisible(false);

            httpsFirstModeLegacySwitchPref.setOnPreferenceChangeListener(this);
            httpsFirstModeLegacySwitchPref.setManagedPreferenceDelegate(
                    new ChromeManagedPreferenceDelegate(getProfile()) {
                        @Override
                        public boolean isPreferenceControlledByPolicy(Preference preference) {
                            String key = preference.getKey();
                            assert PREF_HTTPS_FIRST_MODE_LEGACY.equals(key)
                                    : "Unexpected preference key: " + key;
                            return UserPrefs.get(getProfile())
                                    .isManagedPreference(Pref.HTTPS_ONLY_MODE_ENABLED);
                        }

                        @Override
                        public boolean isPreferenceClickDisabled(Preference preference) {
                            // Advanced Protection automatically enables HTTPS-Only Mode so
                            // lock the setting.
                            return isPreferenceControlledByPolicy(preference)
                                    || AdvancedProtectionStatusManagerAndroidBridge
                                            .isUnderAdvancedProtection();
                        }
                    });
            httpsFirstModeLegacySwitchPref.setChecked(
                    UserPrefs.get(getProfile()).getBoolean(Pref.HTTPS_ONLY_MODE_ENABLED));
            int summaryId = httpsFirstLegacySummaryId(isAdvancedProtectionEnabled());
            httpsFirstModeLegacySwitchPref.setSummary(getContext().getString(summaryId));
        }

        Preference syncAndServicesLink = findPreference(PREF_SYNC_AND_SERVICES_LINK);
        syncAndServicesLink.setSummary(buildFooterString());

        Preference thirdPartyCookies = findPreference(PREF_THIRD_PARTY_COOKIES);
        if (thirdPartyCookies != null) {
            thirdPartyCookies
                    .getExtras()
                    .putString(SingleCategorySettings.EXTRA_CATEGORY, thirdPartyCookies.getKey());
            thirdPartyCookies
                    .getExtras()
                    .putString(
                            SingleCategorySettings.EXTRA_TITLE,
                            assumeNonNull(thirdPartyCookies.getTitle()).toString());
        }

        Preference javascriptOptimizerPref = findPreference(PREF_JAVASCRIPT_OPTIMIZER);
        javascriptOptimizerPref
                .getExtras()
                .putString(SingleCategorySettings.EXTRA_CATEGORY, javascriptOptimizerPref.getKey());
        javascriptOptimizerPref
                .getExtras()
                .putString(
                        SingleCategorySettings.EXTRA_TITLE,
                        assumeNonNull(javascriptOptimizerPref.getTitle()).toString());

        Bundle arguments = getArguments();
        if (arguments != null
                && arguments
                        .keySet()
                        .contains(
                                PrivacySettingsNavigation
                                        .EXTRA_FOCUS_ADVANCED_PROTECTION_SECTION)) {
            scrollToPreference(PREF_ADVANCED_PROTECTION_INFO);
        }

        boolean universalOptOutSettingsVisible = shouldShowUniversalOptOutSettings(getProfile());
        if (!universalOptOutSettingsVisible) {
            getPreferenceScreen().removePreference(findPreference(PREF_UNIVERSAL_OPT_OUT));
        }
        recordUniversalOptOutSettingsVisibility(universalOptOutSettingsVisible);

        setUpNestedRows();
        updatePreferences();
    }

    // TODO(crbug.com/581503633): Clean up after the SettingsIaReorganization experiment has run.
    /**
     * Shows the rows that SettingsIaReorganization moves here from the top level, and removes the
     * others. Safety check has its own section, which is removed with it.
     */
    private void setUpNestedRows() {
        if (!SettingsIaArmHelper.isNestedInPrivacy(MainSettings.PREF_CONTENT_SETTINGS)) {
            getPreferenceScreen()
                    .removePreference(findPreference(MainSettings.PREF_CONTENT_SETTINGS));
        }

        Preference safetyHub = findPreference(MainSettings.PREF_SAFETY_HUB);
        if (!shouldShowNestedSafetyHub()) {
            getPreferenceScreen().removePreference(safetyHub);
            getPreferenceScreen().removePreference(findPreference(PREF_SAFETY_CHECK_SECTION));
            return;
        }
        // Same metric as the top-level row, so the arms stay comparable.
        safetyHub.setOnPreferenceClickListener(
                preference -> {
                    SafetyHubMetricUtils.recordExternalInteractions(
                            SafetyHubMetricUtils.ExternalInteractions.OPEN_FROM_SETTINGS_PAGE);
                    return false;
                });
    }

    private static boolean shouldShowNestedSafetyHub() {
        return MainSettings.shouldShowSafetyHubPref()
                && SettingsIaArmHelper.isNestedInPrivacy(MainSettings.PREF_SAFETY_HUB);
    }

    private void recordUniversalOptOutSettingsVisibility(boolean universalOptOutSettingsVisible) {
        RecordHistogram.recordBooleanHistogram(
                "Privacy.UniversalOptOut.SettingsVisibility", universalOptOutSettingsVisible);
    }

    private static boolean isAdvancedProtectionEnabled() {
        return AdvancedProtectionStatusManagerAndroidBridge.isUnderAdvancedProtection();
    }

    private static int httpsFirstLegacySummaryId(boolean advancedProtection) {
        if (advancedProtection) {
            return R.string.settings_https_first_mode_with_advanced_protection_summary;
        } else {
            return R.string.settings_https_first_mode_summary;
        }
    }

    @Override
    public MonotonicObservableSupplier<String> getPageTitle() {
        return mPageTitle;
    }

    private SpannableString buildFooterString() {
        ClickableSpan servicesLink =
                new ClickableSpan() {
                    @Override
                    public void onClick(View view) {
                        SettingsNavigationFactory.createSettingsNavigation(requireContext())
                                .startSettings(
                                        getActivity(),
                                        GoogleServicesSettings.class,
                                        /* fragmentArgs= */ null,
                                        /* addToBackStack= */ true);
                    }
                };

        ClickableSpan accountSettingsLink =
                new ClickableSpan() {
                    @Override
                    public void onClick(View view) {
                        SettingsNavigationFactory.createSettingsNavigation(requireContext())
                                .startSettings(
                                        getActivity(),
                                        ManageSyncSettings.class,
                                        /* fragmentArgs= */ null,
                                        /* addToBackStack= */ true);
                    }
                };
        if (assumeNonNull(IdentityServicesProvider.get().getIdentityManager(getProfile()))
                        .getPrimaryAccountInfo()
                == null) {
            // User is signed out, show the string with one link to "Google Services".
            return SpanApplier.applySpans(
                    getString(R.string.privacy_chrome_data_and_google_services_signed_out_footer),
                    new SpanApplier.SpanInfo("<link>", "</link>", servicesLink));
        }
        // Otherwise, show the string with both links to account settings and "Google Services".
        return SpanApplier.applySpans(
                getString(R.string.privacy_chrome_data_and_google_services_footer),
                new SpanApplier.SpanInfo("<link1>", "</link1>", accountSettingsLink),
                new SpanApplier.SpanInfo("<link2>", "</link2>", servicesLink));
    }

    @Override
    public boolean onPreferenceChange(Preference preference, Object newValue) {
        String key = preference.getKey();
        if (PREF_CAN_MAKE_PAYMENT.equals(key)) {
            UserPrefs.get(getProfile())
                    .setBoolean(Pref.CAN_MAKE_PAYMENT_ENABLED, (boolean) newValue);
        } else if (PREF_HTTPS_FIRST_MODE_LEGACY.equals(key)) {
            // TODO(crbug.com/349860796): Remove once new settings are fully rolled out.
            UserPrefs.get(getProfile())
                    .setBoolean(Pref.HTTPS_ONLY_MODE_ENABLED, (boolean) newValue);
        } else if (PREF_PASSWORD_LEAK_DETECTION.equals(key)) {
            UserPrefs.get(getProfile())
                    .setBoolean(Pref.PASSWORD_LEAK_DETECTION_ENABLED, (boolean) newValue);
        }
        return true;
    }

    @Override
    public void onStart() {
        super.onStart();
        updatePreferences();
    }

    /** Updates the preferences. */
    public void updatePreferences() {
        ChromeSwitchPreference passwordLeakTogglePref =
                (ChromeSwitchPreference) findPreference(PREF_PASSWORD_LEAK_DETECTION);
        if (passwordLeakTogglePref != null) {
            passwordLeakTogglePref.setEnabled(
                    !UserPrefs.get(getProfile())
                            .isManagedPreference(Pref.PASSWORD_LEAK_DETECTION_ENABLED));
            passwordLeakTogglePref.setChecked(
                    UserPrefs.get(getProfile()).getBoolean(Pref.PASSWORD_LEAK_DETECTION_ENABLED));
        }

        ChromeSwitchPreference canMakePaymentPref =
                (ChromeSwitchPreference) findPreference(PREF_CAN_MAKE_PAYMENT);
        if (canMakePaymentPref != null) {
            canMakePaymentPref.setChecked(
                    UserPrefs.get(getProfile()).getBoolean(Pref.CAN_MAKE_PAYMENT_ENABLED));
        }

        Preference doNotTrackPref = findPreference(PREF_DO_NOT_TRACK);
        if (doNotTrackPref != null) {
            doNotTrackPref.setSummary(
                    UserPrefs.get(getProfile()).getBoolean(Pref.ENABLE_DO_NOT_TRACK)
                            ? R.string.text_on
                            : R.string.text_off);
        }

        Preference universalOptOutPref = findPreference(PREF_UNIVERSAL_OPT_OUT);
        if (universalOptOutPref != null) {
            universalOptOutPref.setSummary(
                    UserPrefs.get(getProfile()).getBoolean(Pref.UNIVERSAL_OPT_OUT_ENABLED)
                            ? R.string.text_on
                            : R.string.text_off);
        }

        Preference preloadPagesPreference = findPreference(PREF_PRELOAD_PAGES);
        if (preloadPagesPreference != null) {
            preloadPagesPreference.setSummary(
                    PreloadPagesSettingsFragment.getPreloadPagesSummaryString(
                            getContext(), getProfile()));
        }

        Preference secureDnsPref = findPreference(PREF_SECURE_DNS);
        if (secureDnsPref != null && secureDnsPref.isVisible()) {
            secureDnsPref.setSummary(SecureDnsSettings.getSummary(getContext()));
        }

        Preference safeBrowsingPreference = findPreference(PREF_SAFE_BROWSING);
        if (safeBrowsingPreference != null && safeBrowsingPreference.isVisible()) {
            safeBrowsingPreference.setSummary(
                    SafeBrowsingSettingsFragment.getSafeBrowsingSummaryString(
                            getContext(), getProfile()));
        }

        Preference httpsFirstModePreference = findPreference(PREF_HTTPS_FIRST_MODE);
        if (httpsFirstModePreference != null && httpsFirstModePreference.isVisible()) {
            httpsFirstModePreference.setSummary(
                    HttpsFirstModeSettingsFragment.getSummary(getContext(), getProfile()));
        }

        Preference usageStatsPref = findPreference(PREF_USAGE_STATS);
        if (usageStatsPref != null) {
            if (UserPrefs.get(getProfile()).getBoolean(Pref.USAGE_STATS_ENABLED)) {
                usageStatsPref.setOnPreferenceClickListener(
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
                getPreferenceScreen().removePreference(usageStatsPref);
            }
        }

        mIncognitoLockSettings.updateIncognitoReauthPreferenceIfNeeded(getActivity());

        Preference thirdPartyCookies = findPreference(PREF_THIRD_PARTY_COOKIES);
        if (thirdPartyCookies != null) {
            thirdPartyCookies.setSummary(
                    ContentSettingsResources.getThirdPartyCookieListSummary(
                            UserPrefs.get(getProfile()).getInteger(COOKIE_CONTROLS_MODE)));
        }

        Preference javascriptOptimizerPref = findPreference(PREF_JAVASCRIPT_OPTIMIZER);
        javascriptOptimizerPref.setSummary(
                WebsitePreferenceBridge.isCategoryEnabled(
                                getProfile(), ContentSettingsType.JAVASCRIPT_OPTIMIZER)
                        ? R.string.website_settings_category_javascript_optimizer_allowed_list
                        : R.string.website_settings_category_javascript_optimizer_blocked_list);
    }

    /** Shows the advanced-protection-section if needed. */
    private void maybeShowAdvancedProtectionSection() {
        Context context = getContext();
        SafetyHubExpandablePreference advancedProtectionInfoPreference =
                (SafetyHubExpandablePreference) findPreference(PREF_ADVANCED_PROTECTION_INFO);

        if (shouldHideAdvancedProtectionInfoPref()) {
            advancedProtectionInfoPreference.setVisible(false);
            return;
        }

        @Nullable OsAdditionalSecurityProvider additionalSecurityProvider =
                OsAdditionalSecurityUtil.getProviderInstance();
        if (additionalSecurityProvider == null) return;

        @Nullable Drawable additionalSecurityIcon =
                ApiCompatibilityUtils.getDrawable(
                        context.getResources(), R.drawable.gshield_colorful);

        Consumer<Context> androidAdvancedProtectionLinkAction =
                (linkContext) -> {
                    Intent intent =
                            additionalSecurityProvider.getIntentForOsAdvancedProtectionSettings();
                    if (intent != null) {
                        IntentUtils.safeStartActivity(linkContext, intent);
                    }
                };
        Consumer<Context> javascriptOptimizerLinkAction =
                (linkContext) -> {
                    PrivacySettings.onJavascriptOptimizerLinkClicked(linkContext);
                };
        String advancedProtectionSectionMessageTemplate =
                getString(
                        R.string.settings_privacy_and_security_advanced_protection_section_message);
        SpannableStringBuilder spannedText =
                new SpannableStringBuilder(
                        SpanApplier.applySpans(
                                advancedProtectionSectionMessageTemplate,
                                createLink(
                                        context,
                                        "link_android_advanced_protection",
                                        androidAdvancedProtectionLinkAction)));

        appendBullet(spannedText, context, getString(SECURE_CONNECTIONS_MESSAGE_ID));

        appendBullet(
                spannedText,
                context,
                SpanApplier.applySpans(
                        getString(JAVASCRIPT_OPTIMIZER_MESSAGE_ID),
                        createLink(
                                context,
                                "link_javascript_optimizer",
                                javascriptOptimizerLinkAction)));

        if (shouldIncludeWebGPUDescription()) {
            appendBullet(spannedText, context, getString(WEB_GPU_DISABLED_MESSAGE_ID));
        }

        PropertyModel advancedProtectionInfoModel =
                new PropertyModel.Builder(SafetyHubModuleProperties.ALL_KEYS)
                        .with(SafetyHubModuleProperties.ICON, additionalSecurityIcon)
                        .with(
                                SafetyHubModuleProperties.SUMMARY,
                                SpannableString.valueOf(spannedText))
                        .build();
        PropertyModelChangeProcessor.create(
                advancedProtectionInfoModel,
                advancedProtectionInfoPreference,
                SafetyHubModuleViewBinder::bindProperties);
    }

    private static boolean shouldHideAdvancedProtectionInfoPref() {
        @Nullable OsAdditionalSecurityProvider additionalSecurityProvider =
                OsAdditionalSecurityUtil.getProviderInstance();
        return !shouldShowAdvancedProtectionInfo() || additionalSecurityProvider == null;
    }

    private boolean shouldIncludeWebGPUDescription() {
        return ChromeFeatureList.isEnabled(ChromeFeatureList.AAPM_BLOCKS_WEB_GPU);
    }

    /** Returns whether the advanced-protection section should be shown. */
    private static boolean shouldShowAdvancedProtectionInfo() {
        if (!AdvancedProtectionStatusManagerAndroidBridge.isUnderAdvancedProtection()) {
            return false;
        }
        long updateTimeMs =
                ChromeSharedPreferences.getInstance()
                        .readLong(
                                ChromePreferenceKeys.OS_ADVANCED_PROTECTION_SETTING_UPDATED_TIME,
                                0);
        return updateTimeMs == 0
                || ((System.currentTimeMillis() - updateTimeMs) < TimeUnit.DAYS.toMillis(90));
    }

    private static void appendBullet(
            SpannableStringBuilder builder, Context context, CharSequence text) {
        builder.append("\n");
        builder.append(text, new ChromeBulletSpan(context), 0);
    }

    @Override
    public void onCreateOptionsMenu(Menu menu, MenuInflater inflater) {
        menu.clear();
        MenuItem help =
                menu.add(Menu.NONE, R.id.menu_id_targeted_help, Menu.NONE, getHelpMenuStringRes());
        help.setIcon(
                TraceEventVectorDrawableCompat.create(
                        getResources(), R.drawable.ic_help_24dp, getActivity().getTheme()));
    }

    @Override
    public boolean onOptionsItemSelected(MenuItem item) {
        if (item.getItemId() == R.id.menu_id_targeted_help) {
            getHelpAndFeedbackLauncher()
                    .show(getActivity(), getString(R.string.help_context_privacy), null);
            return true;
        }
        return false;
    }

    @Override
    public void onDestroy() {
        if (mIncognitoLockSettings != null) {
            mIncognitoLockSettings.destroy();
        }
        super.onDestroy();
    }

    @Override
    public @SettingsFragment.AnimationType int getAnimationType() {
        return SettingsFragment.AnimationType.PROPERTY;
    }

    @Override
    public @Nullable String getMainMenuKey() {
        return "privacy";
    }

    public static final ChromeBaseSearchIndexProvider SEARCH_INDEX_DATA_PROVIDER =
            new ChromeBaseSearchIndexProvider(
                    PrivacySettings.class.getName(), R.xml.privacy_preferences) {

                @Override
                public void updateDynamicPreferences(
                        Context context, SettingsIndexData indexData, Profile profile) {
                    String frag = PrivacySettings.class.getName();

                    // Remove the summary text as it will be replaced by current status.
                    indexData.updateEntrySummaryForKey(
                            frag, PREF_PRELOAD_PAGES, /* summaryId= */ 0);

                    if (ChromeFeatureList.isEnabled(ChromeFeatureList.HTTPS_FIRST_BALANCED_MODE)) {
                        indexData.removeEntry(getUniqueId(PREF_HTTPS_FIRST_MODE_LEGACY));
                    } else {
                        indexData.removeEntry(getUniqueId(PREF_HTTPS_FIRST_MODE));
                        var textId = httpsFirstLegacySummaryId(isAdvancedProtectionEnabled());
                        indexData.updateEntrySummaryForKey(
                                frag, PREF_HTTPS_FIRST_MODE_LEGACY, textId);
                    }

                    if (!shouldShowUniversalOptOutSettings(profile)) {
                        indexData.removeEntry(getUniqueId(PREF_UNIVERSAL_OPT_OUT));
                    }

                    if (shouldHideAdvancedProtectionInfoPref()) {
                        indexData.removeEntry(getUniqueId(PREF_ADVANCED_PROTECTION_INFO));
                    }

                    // TODO(crbug.com/581503633): Clean up after the SettingsIaReorganization
                    // experiment has run.
                    if (!SettingsIaArmHelper.isNestedInPrivacy(
                            MainSettings.PREF_CONTENT_SETTINGS)) {
                        indexData.removeEntry(getUniqueId(MainSettings.PREF_CONTENT_SETTINGS));
                    }
                    if (!shouldShowNestedSafetyHub()) {
                        indexData.removeEntry(getUniqueId(MainSettings.PREF_SAFETY_HUB));
                    }

                    // The summary in 'Safe Browsing' is a template string. Removes it.
                    indexData.updateEntrySummaryForKey(
                            frag, PREF_SAFE_BROWSING, /* summaryId= */ 0);
                }
            };
}
