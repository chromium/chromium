// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.language.settings;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.os.Bundle;
import android.text.TextUtils;

import androidx.annotation.VisibleForTesting;
import androidx.preference.Preference;
import androidx.preference.PreferenceCategory;

import org.chromium.base.ApkInfo;
import org.chromium.base.Log;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.language.AppLocaleUtils;
import org.chromium.chrome.browser.language.GlobalAppLocaleController;
import org.chromium.chrome.browser.language.LanguageSplitInstaller;
import org.chromium.chrome.browser.language.R;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.preferences.PrefServiceUtil;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.ChromeBaseSettingsFragment;
import org.chromium.chrome.browser.settings.ChromeManagedPreferenceDelegate;
import org.chromium.chrome.browser.settings.SettingsHostUtil;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.settings.search.ChromeBaseSearchIndexProvider;
import org.chromium.chrome.browser.settings.search.SettingsIndexDataHolder;
import org.chromium.chrome.browser.translate.TranslateBridge;
import org.chromium.components.browser_ui.settings.ChromeSwitchPreference;
import org.chromium.components.browser_ui.settings.SettingsUtils;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManagerHolder;

/**
 * Settings fragment that displays information about Chrome languages, which allow users to
 * seamlessly find and manage their languages preferences across platforms.
 */
@NullMarked
public class LanguageSettings extends ChromeBaseSettingsFragment
        implements SelectLanguageFragment.Launcher {
    // Return codes from launching Intents on preferences.
    private static final int REQUEST_CODE_ADD_ACCEPT_LANGUAGE = 1;
    private static final int REQUEST_CODE_CHANGE_APP_LANGUAGE = 2;
    private static final int REQUEST_CODE_CHANGE_TARGET_LANGUAGE = 3;

    // The keys for each preference shown on the languages page.
    static final String APP_LANGUAGE_SECTION_KEY = "app_language_section";
    static final String APP_LANGUAGE_PREFERENCE_KEY = "app_language_preference";
    static final String PREFERRED_LANGUAGES_KEY = "preferred_languages";
    static final String CONTENT_LANGUAGES_KEY = "content_languages_preference";
    static final String TRANSLATE_SWITCH_KEY = "translate_switch";

    static final String TRANSLATION_ADVANCED_SECTION = "translation_advanced_settings_section";
    static final String TARGET_LANGUAGE_KEY = "translate_settings_target_language";
    static final String ALWAYS_LANGUAGES_KEY = "translate_settings_always_languages";
    static final String NEVER_LANGUAGES_KEY = "translate_settings_never_languages";

    private static final String TAG = "LanguageSettings";

    private final AppLanguagePreferenceDelegate mAppLanguageDelegate =
            new AppLanguagePreferenceDelegate();
    private PrefChangeRegistrar mPrefChangeRegistrar;
    private @Nullable ContentLanguagesPreference mContentLanguagesPreference;
    private final SettableMonotonicObservableSupplier<String> mPageTitle =
            ObservableSuppliers.createMonotonic();

    @Override
    public void onCreatePreferences(@Nullable Bundle savedInstanceState, @Nullable String rootKey) {
        mPageTitle.set(getString(R.string.language_settings));
        mPrefChangeRegistrar = PrefServiceUtil.createFor(getProfile());

        // Create the correct version of language settings.
        boolean detailed = shouldShowDetailedPreferences();
        if (detailed) {
            createDetailedPreferences();
        } else {
            createBasicPreferences();
        }

        listenForSelectedLanguages(detailed);

        LanguagesManager.recordImpression(LanguagesManager.LanguageSettingsPageType.PAGE_MAIN);
    }

    /**
     * Listens for each kind of language this page asks the picker for.
     *
     * <p>Listening here, rather than when the picker is opened, is what lets the selection arrive
     * under Url navigation: the picker occupies this page's navigation entry, so by the time it has
     * a selection this instance is gone and a new one has been created to receive it. Each picker
     * has its own key, so a selection can only be applied as what it was asked for.
     *
     * @param detailed Whether the detailed preferences were created. Only they have an app language
     *     and a translate target to apply a selection to.
     */
    private void listenForSelectedLanguages(boolean detailed) {
        if (!SelectLanguageFragment.usesUrlNavigation(this)) return;

        listenForSelectedLanguage(
                SelectLanguageFragment.ContentLanguagePickerFragment.class,
                REQUEST_CODE_ADD_ACCEPT_LANGUAGE);
        if (!detailed) return;

        listenForSelectedLanguage(
                SelectLanguageFragment.AppLanguagePickerFragment.class,
                REQUEST_CODE_CHANGE_APP_LANGUAGE);
        listenForSelectedLanguage(
                SelectLanguageFragment.TranslateTargetLanguagePickerFragment.class,
                REQUEST_CODE_CHANGE_TARGET_LANGUAGE);
    }

    private void listenForSelectedLanguage(
            Class<? extends SelectLanguageFragment> picker, int requestCode) {
        getParentFragmentManager()
                .setFragmentResultListener(
                        SelectLanguageFragment.resultKey(picker),
                        this,
                        (String requestKey, Bundle result) -> {
                            String code =
                                    result.getString(SelectLanguageFragment.KEY_SELECTED_LANGUAGE);
                            assumeNonNull(code);
                            onSelectLanguageResult(requestCode, code);
                        });
    }

    @Override
    public MonotonicObservableSupplier<String> getPageTitle() {
        return mPageTitle;
    }

    /**
     * The detailed language preferences should be shown if the flag to enable them or the app
     * language prompt is enabled. If neither flag is enabled, but an override language is set the
     * detailed language preferences should still be shown.
     *
     * @return Whether or not to show the detailed language preferences.
     */
    private static boolean shouldShowDetailedPreferences() {
        return ChromeFeatureList.isEnabled(ChromeFeatureList.DETAILED_LANGUAGE_SETTINGS)
                || GlobalAppLocaleController.getInstance().isOverridden();
    }

    /** Create the old language and translate settings page. Delete once no longer used. */
    private void createBasicPreferences() {
        SettingsUtils.addPreferencesFromResource(this, R.xml.languages_preferences);

        ContentLanguagesPreference languageListPref =
                (ContentLanguagesPreference) findPreference(PREFERRED_LANGUAGES_KEY);
        initializeContentLanguages(languageListPref);

        ChromeSwitchPreference translateSwitch =
                (ChromeSwitchPreference) findPreference(TRANSLATE_SWITCH_KEY);
        boolean isTranslateEnabled = getPrefService().getBoolean(Pref.OFFER_TRANSLATE_ENABLED);
        translateSwitch.setChecked(isTranslateEnabled);

        translateSwitch.setOnPreferenceChangeListener(
                new Preference.OnPreferenceChangeListener() {
                    @Override
                    public boolean onPreferenceChange(Preference preference, Object newValue) {
                        boolean enabled = (boolean) newValue;
                        getPrefService().setBoolean(Pref.OFFER_TRANSLATE_ENABLED, enabled);
                        languageListPref.notifyPrefChanged();
                        LanguagesManager.recordAction(
                                enabled
                                        ? LanguagesManager.LanguageSettingsActionType
                                                .ENABLE_TRANSLATE_GLOBALLY
                                        : LanguagesManager.LanguageSettingsActionType
                                                .DISABLE_TRANSLATE_GLOBALLY);
                        return true;
                    }
                });
        translateSwitch.setManagedPreferenceDelegate(
                new ChromeManagedPreferenceDelegate(getProfile()) {
                    @Override
                    public boolean isPreferenceControlledByPolicy(Preference preference) {
                        return getPrefService().isManagedPreference(Pref.OFFER_TRANSLATE_ENABLED);
                    }
                });
    }

    /**
     * Create the new language and translate settings page. With options to change the app language,
     * translate target language, and detailed translate preferences.
     */
    private void createDetailedPreferences() {
        // Log currently installed language splits.
        String installedLanguages =
                TextUtils.join(",", LanguageSplitInstaller.getInstance().getInstalledLanguages());
        Log.i(TAG, TextUtils.concat("Installed Languages: ", installedLanguages).toString());

        SettingsUtils.addPreferencesFromResource(this, R.xml.languages_detailed_preferences);

        setupAppLanguageSection();

        ContentLanguagesPreference languageListPref =
                (ContentLanguagesPreference) findPreference(CONTENT_LANGUAGES_KEY);
        initializeContentLanguages(languageListPref);

        setupTranslateSection(languageListPref);
    }

    private void initializeContentLanguages(ContentLanguagesPreference languageListPref) {
        mContentLanguagesPreference = languageListPref;
        languageListPref.initialize(
                this,
                getProfile(),
                getPrefService(),
                () ->
                        getActivity() instanceof ModalDialogManagerHolder holder
                                ? holder.getModalDialogManager()
                                : null,
                SettingsHostUtil.isShownInTab(this)
                        ? ModalDialogManager.ModalDialogType.TAB
                        : ModalDialogManager.ModalDialogType.APP);
        mPrefChangeRegistrar.addObserver(
                Pref.ACCEPT_LANGUAGES, languageListPref::notifyPrefChanged);
        mPrefChangeRegistrar.addObserver(
                Pref.FORCED_LANGUAGES, languageListPref::notifyPrefChanged);
    }

    /** Setup the App Language section with a title and preference to choose the app language. */
    private void setupAppLanguageSection() {
        // Set title to include current app name.
        PreferenceCategory appLanguageTitle =
                (PreferenceCategory) findPreference(APP_LANGUAGE_SECTION_KEY);
        String appName = ApkInfo.getHostPackageLabel();
        appLanguageTitle.setTitle(getResources().getString(R.string.app_language_title, appName));

        LanguageItemPickerPreference appLanguagePreference =
                (LanguageItemPickerPreference) findPreference(APP_LANGUAGE_PREFERENCE_KEY);
        appLanguagePreference.setLanguageItem(getProfile(), AppLocaleUtils.getAppLanguagePref());
        appLanguagePreference.useLanguageItemForTitle(true);
        setSelectLanguageLauncher(
                appLanguagePreference,
                SelectLanguageFragment.AppLanguagePickerFragment.class,
                REQUEST_CODE_CHANGE_APP_LANGUAGE,
                LanguagesManager.LanguageSettingsPageType.CHANGE_CHROME_LANGUAGE);

        mAppLanguageDelegate.setup(this, appLanguagePreference, getProfile());
    }

    /**
     * Setup the translate preferences section. A switch preferences controls if translate is
     * enabled/disabled and will hide all advanced settings when disabled.
     *
     * @param contentLanguagesPreference ContentLanguagesPreference reference to update about state
     *     changes.
     */
    private void setupTranslateSection(ContentLanguagesPreference contentLanguagesPreference) {
        // Setup expandable advanced settings section.
        PreferenceCategory translationAdvancedSection =
                (PreferenceCategory) findPreference(TRANSLATION_ADVANCED_SECTION);
        translationAdvancedSection.setOnExpandButtonClickListener(
                () -> {
                    // Lambda for PreferenceGroup.OnExpandButtonClickListener.
                    LanguagesManager.recordImpression(
                            LanguagesManager.LanguageSettingsPageType.ADVANCED_LANGUAGE_SETTINGS);
                });
        translationAdvancedSection.setVisible(
                getPrefService().getBoolean(Pref.OFFER_TRANSLATE_ENABLED));

        // Setup target language preference.
        LanguageItemPickerPreference targetLanguagePreference =
                (LanguageItemPickerPreference) findPreference(TARGET_LANGUAGE_KEY);
        targetLanguagePreference.setLanguageItem(
                getProfile(), TranslateBridge.getTargetLanguageForChromium(getProfile()));
        setSelectLanguageLauncher(
                targetLanguagePreference,
                SelectLanguageFragment.TranslateTargetLanguagePickerFragment.class,
                REQUEST_CODE_CHANGE_TARGET_LANGUAGE,
                LanguagesManager.LanguageSettingsPageType.CHANGE_TARGET_LANGUAGE);
        mPrefChangeRegistrar.addObserver(
                Pref.PREF_TRANSLATE_RECENT_TARGET,
                () -> {
                    targetLanguagePreference.setLanguageItem(
                            getProfile(),
                            TranslateBridge.getTargetLanguageForChromium(getProfile()));
                });

        // Setup always translate preference.
        LanguageItemListPreference alwaysTranslatePreference =
                (LanguageItemListPreference) findPreference(ALWAYS_LANGUAGES_KEY);
        alwaysTranslatePreference.setFragmentListDelegate(
                new AlwaysTranslateListFragment.ListDelegate(getProfile()));
        mPrefChangeRegistrar.addObserver(
                Pref.PREF_ALWAYS_TRANSLATE_LIST, alwaysTranslatePreference);
        setLanguageListPreferenceClickListener(alwaysTranslatePreference);

        // Setup never translate preference.
        LanguageItemListPreference neverTranslatePreference =
                (LanguageItemListPreference) findPreference(NEVER_LANGUAGES_KEY);
        neverTranslatePreference.setFragmentListDelegate(
                new NeverTranslateListFragment.ListDelegate(getProfile()));
        mPrefChangeRegistrar.addObserver(Pref.BLOCKED_LANGUAGES, neverTranslatePreference);
        setLanguageListPreferenceClickListener(neverTranslatePreference);

        // Setup translate switch to toggle advanced section on and off.
        ChromeSwitchPreference translateSwitch =
                (ChromeSwitchPreference) findPreference(TRANSLATE_SWITCH_KEY);
        boolean isTranslateEnabled = getPrefService().getBoolean(Pref.OFFER_TRANSLATE_ENABLED);
        translateSwitch.setChecked(isTranslateEnabled);

        translateSwitch.setOnPreferenceChangeListener(
                new Preference.OnPreferenceChangeListener() {
                    @Override
                    public boolean onPreferenceChange(Preference preference, Object newValue) {
                        boolean enabled = (boolean) newValue;
                        getPrefService().setBoolean(Pref.OFFER_TRANSLATE_ENABLED, enabled);
                        SettingsIndexData indexData =
                                SettingsIndexDataHolder.getForProfile(getProfile());
                        if (!indexData.needsIndexing()) {
                            updateTranslateAdvancedSectionIndex(
                                    indexData, enabled, /* refreshResult= */ true);
                        }
                        contentLanguagesPreference.notifyPrefChanged();
                        translationAdvancedSection.setVisible(enabled);
                        notifyPreferencesUpdated();
                        LanguagesManager.recordAction(
                                enabled
                                        ? LanguagesManager.LanguageSettingsActionType
                                                .ENABLE_TRANSLATE_GLOBALLY
                                        : LanguagesManager.LanguageSettingsActionType
                                                .DISABLE_TRANSLATE_GLOBALLY);
                        return true;
                    }
                });
        translateSwitch.setManagedPreferenceDelegate(
                new ChromeManagedPreferenceDelegate(getProfile()) {
                    @Override
                    public boolean isPreferenceControlledByPolicy(Preference preference) {
                        return getPrefService().isManagedPreference(Pref.OFFER_TRANSLATE_ENABLED);
                    }
                });
    }

    @Override
    public void onStart() {
        super.onStart();
        mAppLanguageDelegate.maybeShowSnackbar();
    }

    @Override
    public void onDetach() {
        if (mContentLanguagesPreference != null) {
            mContentLanguagesPreference.destroy();
            mContentLanguagesPreference = null;
        }
        super.onDetach();
        LanguagesManager.recycle();
        mAppLanguageDelegate.destroy();
        mPrefChangeRegistrar.destroy();
    }

    private void onSelectLanguageResult(int requestCode, String code) {
        switch (requestCode) {
            case REQUEST_CODE_ADD_ACCEPT_LANGUAGE:
                onAddAcceptLanguage(code);
                break;
            case REQUEST_CODE_CHANGE_APP_LANGUAGE:
                onChangeAppLanguage(code);
                break;
            case REQUEST_CODE_CHANGE_TARGET_LANGUAGE:
                onChangeTargetLanguage(code);
                break;
            default:
                throw new IllegalArgumentException("Unknown requestCode: " + requestCode);
        }
    }

    private void onAddAcceptLanguage(String code) {
        LanguagesManager.getForProfile(getProfile()).addToAcceptLanguages(code);
        LanguagesManager.recordAction(LanguagesManager.LanguageSettingsActionType.LANGUAGE_ADDED);
    }

    private void onChangeAppLanguage(String code) {
        LanguagesManager.recordAction(
                LanguagesManager.LanguageSettingsActionType.CHANGE_CHROME_LANGUAGE);
        mAppLanguageDelegate.startLanguageSplitDownload(code);
        if (AppLocaleUtils.isFollowSystemLanguage(code)) {
            // Get the actual default system language to set as target language.
            code = GlobalAppLocaleController.getInstance().getOriginalSystemLocale().getLanguage();
        }
        // Set the default target language to match the new app language.
        TranslateBridge.setDefaultTargetLanguage(getProfile(), code);
    }

    private void onChangeTargetLanguage(String code) {
        LanguageItemPickerPreference targetLanguagePreference =
                (LanguageItemPickerPreference) findPreference(TARGET_LANGUAGE_KEY);
        targetLanguagePreference.setLanguageItem(getProfile(), code);
        TranslateBridge.setDefaultTargetLanguage(getProfile(), code);
        LanguagesManager.recordAction(
                LanguagesManager.LanguageSettingsActionType.CHANGE_TARGET_LANGUAGE);
    }

    /**
     * Overrides SelectLanguageFragment.Launcher.launchAddLanguage to handle click events on the
     * Add Language button inside the ContentLanguagesPreference.
     */
    @Override
    public void launchAddLanguage() {
        LanguagesManager.recordImpression(
                LanguagesManager.LanguageSettingsPageType.CONTENT_LANGUAGE_ADD_LANGUAGE);
        launchSelectLanguage(
                SelectLanguageFragment.ContentLanguagePickerFragment.class,
                REQUEST_CODE_ADD_ACCEPT_LANGUAGE);
    }

    /** Set the action to restart Chrome for the App Language Snackbar. */
    public void setRestartAction(AppLanguagePreferenceDelegate.RestartAction action) {
        AppLanguagePreferenceDelegate.RestartAction wrappedAction =
                () -> {
                    LanguagesManager.recordAction(
                            LanguagesManager.LanguageSettingsActionType.RESTART_CHROME);
                    action.restart();
                };
        mAppLanguageDelegate.setRestartAction(wrappedAction);
    }

    /**
     * Set preference's OnPreferenceClickListener to launch the Select Language Fragment.
     *
     * @param preference The Preference to set listener on.
     * @param picker The picker to launch, which determines the selectable languages.
     * @param requestCode The code to return from the select language fragment with.
     * @param pageType The LanguageSettingsPageType to record impression for.
     */
    private void setSelectLanguageLauncher(
            Preference preference,
            Class<? extends SelectLanguageFragment> picker,
            int requestCode,
            @LanguagesManager.LanguageSettingsPageType int pageType) {
        preference.setOnPreferenceClickListener(
                new Preference.OnPreferenceClickListener() {
                    @Override
                    public boolean onPreferenceClick(Preference preference) {
                        LanguagesManager.recordImpression(pageType);
                        launchSelectLanguage(picker, requestCode);
                        return true;
                    }
                });
    }

    /**
     * Launch a SelectLanguageFragment with launch and request codes to select a single language.
     *
     * @param picker The picker to launch, which determines the selectable languages.
     * @param requestCode The code to return from the select language fragment with.
     */
    private void launchSelectLanguage(
            Class<? extends SelectLanguageFragment> picker, final int requestCode) {
        if (SelectLanguageFragment.usesUrlNavigation(this)) {
            // The selection comes back through the listener registered in onCreatePreferences(),
            // so this page does not need to survive to receive it.
            SettingsNavigationFactory.createSettingsNavigation(getContext())
                    .startSettings(
                            getActivity(),
                            picker,
                            /* fragmentArgs= */ null,
                            /* addToBackStack= */ true);
            return;
        }

        // On using fragment, the result is received via this result listener.
        var fragmentManager = getFragmentManager();
        assumeNonNull(fragmentManager);
        fragmentManager.setFragmentResultListener(
                SelectLanguageFragment.FRAGMENT_RESULT_TAG,
                this,
                (String requestKey, Bundle result) -> {
                    String code = result.getString(SelectLanguageFragment.KEY_SELECTED_LANGUAGE);
                    assumeNonNull(code);
                    onSelectLanguageResult(requestCode, code);
                });
        // Deliberately uses the non-tab-scoped navigation. Language selection relies on the
        // androidx Fragment Result API, which requires this fragment to stay alive on the fragment
        // back stack until SelectLanguageFragment pops itself.
        SettingsNavigationFactory.createSettingsNavigation()
                .startSettings(
                        getActivity(),
                        picker,
                        /* fragmentArgs= */ null,
                        /* addToBackStack= */ true);
    }

    /**
     * Sets the PreferenceClickListener on a {@link LanguageItemListPreference} to launch an intent
     * for {@link LanguageItemListFragment}.
     * @param listPreference LanguageItemListPreference to set preference click listener on.
     */
    private void setLanguageListPreferenceClickListener(LanguageItemListPreference listPreference) {
        listPreference.setOnPreferenceClickListener(
                preference -> {
                    if (SelectLanguageFragment.usesUrlNavigation(this)) {
                        SettingsNavigationFactory.createSettingsNavigation(getContext())
                                .startSettings(
                                        getActivity(),
                                        listPreference.getFragmentClass(),
                                        /* fragmentArgs= */ null,
                                        /* addToBackStack= */ true);
                        return true;
                    }

                    // Deliberately uses the non-tab-scoped navigation so the list page is pushed
                    // onto the fragment back stack. SelectLanguageFragment, launched from that
                    // page, returns its result by popping the back stack, so the list page must be
                    // on it. See the comment in launchSelectLanguage().
                    SettingsNavigationFactory.createSettingsNavigation()
                            .startSettings(
                                    getActivity(),
                                    listPreference.getFragmentClass(),
                                    /* fragmentArgs= */ null,
                                    /* addToBackStack= */ true);
                    return true;
                });
    }

    @VisibleForTesting
    PrefService getPrefService() {
        return UserPrefs.get(getProfile());
    }

    @Override
    public @AnimationType int getAnimationType() {
        return AnimationType.PROPERTY;
    }

    @Override
    public @Nullable String getMainMenuKey() {
        return "languages";
    }

    public static final ChromeBaseSearchIndexProvider SEARCH_INDEX_DATA_PROVIDER =
            new ChromeBaseSearchIndexProvider(
                    LanguageSettings.class.getName(),
                    shouldShowDetailedPreferences()
                            ? R.xml.languages_detailed_preferences
                            : R.xml.languages_preferences) {

                @Override
                public void updateDynamicPreferences(
                        Context context, SettingsIndexData indexData, Profile profile) {
                    if (shouldShowDetailedPreferences()) {
                        indexData.updateEntryForKey(
                                LanguageSettings.class.getName(),
                                APP_LANGUAGE_PREFERENCE_KEY,
                                R.string.default_lang_subtitle);
                        if (!UserPrefs.get(profile).getBoolean(Pref.OFFER_TRANSLATE_ENABLED)) {
                            updateTranslateAdvancedSectionIndex(
                                    indexData, false, /* refreshResult= */ false);
                        }
                    }
                }
            };

    private static void updateTranslateAdvancedSectionIndex(
            SettingsIndexData indexData, boolean enabled, boolean refreshResult) {
        String prefFrag = LanguageSettings.class.getName();
        if (enabled) {
            indexData.addEntryForKey(
                    prefFrag, TARGET_LANGUAGE_KEY, R.string.languages_settings_target);
            indexData.addEntryForKey(
                    prefFrag, ALWAYS_LANGUAGES_KEY, R.string.languages_settings_automatic);
            indexData.addEntryForKey(
                    prefFrag, NEVER_LANGUAGES_KEY, R.string.languages_settings_dont_offer_langs);
            indexData.resolveIndex(); // Restores the header of the added entries.
        } else {
            indexData.removeEntryForKey(prefFrag, TARGET_LANGUAGE_KEY);
            indexData.removeEntryForKey(prefFrag, ALWAYS_LANGUAGES_KEY);
            indexData.removeEntryForKey(prefFrag, NEVER_LANGUAGES_KEY);
        }
        if (refreshResult) indexData.setRefreshResult(true);
    }
}
