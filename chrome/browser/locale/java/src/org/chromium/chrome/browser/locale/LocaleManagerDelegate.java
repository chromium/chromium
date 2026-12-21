// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.locale;

import android.app.Activity;
import android.content.Context;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap.ProfileSelection;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.search_engines.DefaultSearchEngineDialogCoordinator;
import org.chromium.chrome.browser.search_engines.DefaultSearchEngineDialogHelper;
import org.chromium.chrome.browser.search_engines.SearchEnginePromoState;
import org.chromium.chrome.browser.search_engines.SearchEnginePromoType;
import org.chromium.chrome.browser.search_engines.SearchEngineType;
import org.chromium.chrome.browser.search_engines.SogouPromoDialog;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.search_engines.settings.SearchEngineSettings;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.SnackbarController;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.ui.base.PageTransition;

import java.lang.ref.WeakReference;
import java.util.List;
import java.util.Objects;

/**
 * Base class for defining methods where different behavior is required by downstream targets.
 *
 * <p>The correct version of {@link LocaleManagerDelegate} will be determined at runtime by
 * ServiceLoader.
 */
@NullMarked
public class LocaleManagerDelegate {
    private static final String SPECIAL_LOCALE_ID = "US";

    private static final int SNACKBAR_DURATION_MS = 6000;

    private boolean mSearchEnginePromoCompleted;
    private boolean mSearchEnginePromoShownThisSession;
    private boolean mSearchEnginePromoCheckedThisSession;

    // LocaleManager is a singleton and it should not have strong reference to UI objects.
    // SnackbarManager is owned by ChromeActivity and is not null as long as the activity is alive.
    private WeakReference<@Nullable SnackbarManager> mSnackbarManager = new WeakReference<>(null);

    /**
     * Stores the prepopulate ID of a search engine for which we need to show a snackbar notifying
     * the user that the default search engine changed. This is set only if the {@link
     * #mSnackbarManager} is not available when we attempt to show the snackbar. See {@link
     * #showSnackbarForDeviceSearchEngineUpdate()}.
     */
    private @SearchEngineType int mIsSnackbarQueuedForDeviceSearchEngineType =
            SearchEngineType.SEARCH_ENGINE_UNKNOWN;

    private final ProfileKeyedMap<LocaleTemplateUrlLoader> mLocaleTemplateUrlLoaders =
            new ProfileKeyedMap<>(
                    ProfileSelection.REDIRECTED_TO_ORIGINAL, LocaleTemplateUrlLoader::destroy);
    private DefaultSearchEngineDialogHelper.Delegate mSearchEngineHelperDelegate;

    private final SnackbarController mSnackbarController =
            new SnackbarController() {
                @Override
                public void onDismissNoAction(@Nullable Object actionData) {}

                @Override
                public void onAction(@Nullable Object actionData) {
                    Context context = ContextUtils.getApplicationContext();
                    SettingsNavigationFactory.createSettingsNavigation()
                            .startSettings(context, SearchEngineSettings.class);
                    if (Objects.equals(
                            actionData, Snackbar.UMA_SEARCH_ENGINE_CHANGED_NOTIFICATION)) {
                        RecordHistogram.recordBooleanHistogram(
                                "Search.SearchEngineChangedSnackbar.SettingsTapped", true);
                    }
                }
            };

    /** Default constructor. */
    public LocaleManagerDelegate() {
        @SearchEnginePromoState
        int state =
                ChromeSharedPreferences.getInstance()
                        .readInt(
                                ChromePreferenceKeys.LOCALE_MANAGER_SEARCH_ENGINE_PROMO_SHOW_STATE,
                                SearchEnginePromoState.SHOULD_CHECK);
        mSearchEnginePromoCompleted = state == SearchEnginePromoState.CHECKED_AND_SHOWN;
    }

    /**
     * Sets the delegate for {@link DefaultSearchEngineDialogHelper}.
     *
     * @param delegate Delegate used to select/notify the default search engine.
     */
    @Initializer
    public void setDefaultSearchEngineDelegate(DefaultSearchEngineDialogHelper.Delegate delegate) {
        mSearchEngineHelperDelegate = delegate;
    }

    /** @see LocaleManager#startObservingPhoneChanges */
    public void startObservingPhoneChanges() {
        maybeAutoSwitchSearchEngine();
    }

    /** @see LocaleManager#stopObservingPhoneChanges */
    public void stopObservingPhoneChanges() {}

    /** Returns whether the Chrome instance is running in a special locale. */
    @VisibleForTesting
    protected boolean isSpecialLocaleEnabled() {
        return false;
    }

    /** @return The country id of the special locale. */
    @VisibleForTesting
    protected String getSpecialLocaleId() {
        return SPECIAL_LOCALE_ID;
    }

    /** Adds local search engines for special locale. */
    private void addSpecialSearchEngines(Profile profile) {
        if (!isSpecialLocaleEnabled()) return;
        getOrCreateLocaleTemplateUrlLoader(profile).loadTemplateUrls();
    }

    /** Removes local search engines for special locale. */
    private void removeSpecialSearchEngines(Profile profile) {
        if (isSpecialLocaleEnabled()) return;
        // Use the non-creating lookup so leaving the special locale (for example, in a fresh
        // process where no local engines were added) does not allocate a native loader.
        LocaleTemplateUrlLoader loader = mLocaleTemplateUrlLoaders.getForProfile(profile);
        if (loader != null) loader.removeTemplateUrls();
    }

    /**
     * Overrides the default search engine to a different search engine we designate. This is a
     * no-op if the user has manually changed DSP settings.
     */
    private void overrideDefaultSearchEngine(Profile profile) {
        if (!isSearchEngineAutoSwitchEnabled() || !isSpecialLocaleEnabled()) return;
        if (getOrCreateLocaleTemplateUrlLoader(profile).overrideDefaultSearchProvider()) {
            showSnackbarForSpecialLocale(
                    ContextUtils.getApplicationContext().getString(R.string.using_sogou));
        }
    }

    /**
     * Reverts the temporary change made in {@link #overrideDefaultSearchEngine(Profile)}. This is a
     * no-op if the user has manually changed DSP settings.
     */
    private void revertDefaultSearchEngineOverride(Profile profile) {
        if (!isSearchEngineAutoSwitchEnabled() || isSpecialLocaleEnabled()) return;
        if (getOrCreateLocaleTemplateUrlLoader(profile).setGoogleAsDefaultSearch()) {
            showSnackbarForSpecialLocale(
                    ContextUtils.getApplicationContext().getString(R.string.using_google));
        }
    }

    protected void maybeAutoSwitchSearchEngine() {
        // TODO(crbug.com/598079648): Pass the caller's Profile instead of calling
        // getLastUsedRegularProfile().
        Profile profile = ProfileManager.getLastUsedRegularProfile();
        if (profile.shutdownStarted()) return;
        var preferences = ChromeSharedPreferences.getInstance();
        boolean wasInSpecialLocale =
                preferences.readBoolean(
                        ChromePreferenceKeys.LOCALE_MANAGER_WAS_IN_SPECIAL_LOCALE, false);
        boolean isInSpecialLocale = isSpecialLocaleEnabled();
        if (wasInSpecialLocale && !isInSpecialLocale) {
            revertDefaultSearchEngineOverride(profile);
            removeSpecialSearchEngines(profile);
        } else if (isInSpecialLocale && !wasInSpecialLocale) {
            addSpecialSearchEngines(profile);
            overrideDefaultSearchEngine(profile);
        } else if (isInSpecialLocale) {
            // As long as the user is in the special locale, special engines should be in the list.
            addSpecialSearchEngines(profile);
        }
        preferences.writeBoolean(
                ChromePreferenceKeys.LOCALE_MANAGER_WAS_IN_SPECIAL_LOCALE, isInSpecialLocale);
    }

    /**
     * @see LocaleManager#showSearchEnginePromoIfNeeded
     */
    public void showSearchEnginePromoIfNeeded(
            final Activity activity,
            Profile profile,
            final @Nullable Callback<Boolean> onSearchEngineFinalized) {
        assert LibraryLoader.getInstance().isInitialized();
        TemplateUrlService templateUrlService = TemplateUrlServiceFactory.getForProfile(profile);
        templateUrlService.runWhenLoaded(
                () -> {
                    handleSearchEnginePromoWithTemplateUrlsLoaded(
                            activity, templateUrlService, onSearchEngineFinalized);
                });
    }

    private void handleSearchEnginePromoWithTemplateUrlsLoaded(
            final Activity activity,
            TemplateUrlService templateUrlService,
            final @Nullable Callback<Boolean> onSearchEngineFinalized) {
        assert templateUrlService.isLoaded();

        final Callback<Boolean> finalizeInternalCallback =
                (result) -> {
                    if (result != null && result) {
                        mSearchEnginePromoCheckedThisSession = true;
                    } else {
                        @SearchEnginePromoType int promoType = getSearchEnginePromoShowType();
                        if (promoType == SearchEnginePromoType.SHOW_EXISTING
                                || promoType == SearchEnginePromoType.SHOW_NEW) {
                            onUserLeavePromoDialogWithNoConfirmedChoice(promoType);
                        }
                    }
                    if (onSearchEngineFinalized != null) onSearchEngineFinalized.onResult(result);
                };
        if (templateUrlService.isDefaultSearchManaged() || DeviceInfo.isRetailDemoMode()) {
            finalizeInternalCallback.onResult(true);
            return;
        }

        final @SearchEnginePromoType int shouldShow = getSearchEnginePromoShowType();
        Runnable dialogPresenter;

        switch (shouldShow) {
            case SearchEnginePromoType.DONT_SHOW:
                finalizeInternalCallback.onResult(true);
                return;
            case SearchEnginePromoType.SHOW_SOGOU:
                dialogPresenter =
                        () ->
                                new SogouPromoDialog(
                                                activity,
                                                this::onSelectSearchEngine,
                                                finalizeInternalCallback)
                                        .show();
                break;
            case SearchEnginePromoType.SHOW_EXISTING:
            case SearchEnginePromoType.SHOW_NEW:
                dialogPresenter =
                        () ->
                                new DefaultSearchEngineDialogCoordinator(
                                                activity,
                                                mSearchEngineHelperDelegate,
                                                shouldShow,
                                                finalizeInternalCallback)
                                        .show();
                break;
            default:
                assert false;
                finalizeInternalCallback.onResult(true);
                return;
        }

        // If the activity has been destroyed by the time the TemplateUrlService has
        // loaded, then do not attempt to show the dialog.
        if (ApplicationStatus.getStateForActivity(activity) == ActivityState.DESTROYED) {
            finalizeInternalCallback.onResult(false);
            return;
        }
        dialogPresenter.run();
        mSearchEnginePromoShownThisSession = true;
    }

    /**
     * Called when search engine to use is selected on SogouPromoDialog.
     *
     * @param useSogou {@code true} if Sogou engine is chosen.
     */
    private void onSelectSearchEngine(boolean useSogou) {
        setSearchEngineAutoSwitch(useSogou);
        // TODO(crbug.com/598079648): Pass the caller's Profile instead of calling
        // getLastUsedRegularProfile().
        Profile profile = ProfileManager.getLastUsedRegularProfile();
        if (profile.shutdownStarted()) return;
        addSpecialSearchEngines(profile);
        if (useSogou) overrideDefaultSearchEngine(profile);
    }

    /**
     * @return Whether auto switch for search engine is enabled.
     */
    private boolean isSearchEngineAutoSwitchEnabled() {
        return ChromeSharedPreferences.getInstance()
                .readBoolean(ChromePreferenceKeys.LOCALE_MANAGER_AUTO_SWITCH, false);
    }

    /** @see LocaleManager#setSearchEngineAutoSwitch */
    public void setSearchEngineAutoSwitch(boolean isEnabled) {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.LOCALE_MANAGER_AUTO_SWITCH, isEnabled);
    }

    /**
     * This method will immediately show a snackbar notifying the user that the default search
     * engine has changed if it's pending.
     *
     * @see LocaleManager#setSnackbarManager
     */
    public void setSnackbarManager(@Nullable SnackbarManager manager) {
        mSnackbarManager = new WeakReference<>(manager);
        if (mIsSnackbarQueuedForDeviceSearchEngineType != SearchEngineType.SEARCH_ENGINE_UNKNOWN) {
            showSnackbarForDeviceSearchEngineUpdate();
        }
    }

    /**
     * Shows a snackbar that the default search engine has changed. If {@link SnackbarManager} is
     * not set, will queue the snackbar to be shown when it's set.
     */
    public void showSnackbarForDeviceSearchEngineUpdate() {
        TemplateUrlService templateUrlService =
                TemplateUrlServiceFactory.getForProfile(ProfileManager.getLastUsedRegularProfile());
        TemplateUrl searchEngineUrl = templateUrlService.getDefaultSearchEngineTemplateUrl();
        if (searchEngineUrl == null) return;

        SnackbarManager manager = mSnackbarManager.get();
        if (manager == null) {
            mIsSnackbarQueuedForDeviceSearchEngineType =
                    templateUrlService.getSearchEngineTypeFromTemplateUrl(
                            searchEngineUrl.getKeyword());
            return;
        }

        if (mIsSnackbarQueuedForDeviceSearchEngineType != SearchEngineType.SEARCH_ENGINE_UNKNOWN) {
            int queuedSearchEngineType = mIsSnackbarQueuedForDeviceSearchEngineType;
            mIsSnackbarQueuedForDeviceSearchEngineType = SearchEngineType.SEARCH_ENGINE_UNKNOWN;
            if (queuedSearchEngineType
                    != templateUrlService.getSearchEngineTypeFromTemplateUrl(
                            searchEngineUrl.getKeyword())) {
                return;
            }
        }

        Context context = ContextUtils.getApplicationContext();
        Snackbar snackbar =
                Snackbar.make(
                                context.getString(
                                        R.string.search_engine_choice_notification_snackbar,
                                        searchEngineUrl.getShortName()),
                                mSnackbarController,
                                Snackbar.TYPE_NOTIFICATION,
                                Snackbar.UMA_SEARCH_ENGINE_CHANGED_NOTIFICATION)
                        .setAction(
                                context.getString(R.string.settings),
                                Snackbar.UMA_SEARCH_ENGINE_CHANGED_NOTIFICATION)
                        .setDuration(SNACKBAR_DURATION_MS);
        manager.showSnackbar(snackbar);
    }

    private void showSnackbarForSpecialLocale(CharSequence title) {
        SnackbarManager manager = mSnackbarManager.get();
        if (manager == null) return;

        Context context = ContextUtils.getApplicationContext();
        Snackbar snackbar =
                Snackbar.make(
                        title,
                        mSnackbarController,
                        Snackbar.TYPE_NOTIFICATION,
                        Snackbar.UMA_SPECIAL_LOCALE);
        snackbar.setDuration(SNACKBAR_DURATION_MS);
        snackbar.setAction(context.getString(R.string.settings), null);
        manager.showSnackbar(snackbar);
    }

    /** @see LocaleManager#getSearchEnginePromoShowType */
    public @SearchEnginePromoType int getSearchEnginePromoShowType() {
        if (!isSpecialLocaleEnabled()) return SearchEnginePromoType.DONT_SHOW;
        var preferences = ChromeSharedPreferences.getInstance();
        if (preferences.readBoolean(ChromePreferenceKeys.LOCALE_MANAGER_PROMO_SHOWN, false)) {
            return SearchEnginePromoType.DONT_SHOW;
        }
        return SearchEnginePromoType.SHOW_SOGOU;
    }

    /** @see LocaleManager#getYandexReferralId */
    public String getYandexReferralId() {
        return "";
    }

    /** @see LocaleManager#getMailRUReferralId */
    public String getMailRUReferralId() {
        return "";
    }

    /** @see LocaleManager#getSearchEnginesForPromoDialog  */
    public List<TemplateUrl> getSearchEnginesForPromoDialog(@SearchEnginePromoType int promoType) {
        throw new IllegalStateException(
                "Not applicable unless existing or new promos are required");
    }

    /** @see LocaleManager#onUserSearchEngineChoice */
    public void onUserSearchEngineChoiceFromPromoDialog(
            @SearchEnginePromoType int type, List<String> keywords, String keyword) {
        TemplateUrlServiceFactory.getForProfile(ProfileManager.getLastUsedRegularProfile())
                .setSearchEngine(keyword);
        ChromeSharedPreferences.getInstance()
                .writeInt(
                        ChromePreferenceKeys.LOCALE_MANAGER_SEARCH_ENGINE_PROMO_SHOW_STATE,
                        SearchEnginePromoState.CHECKED_AND_SHOWN);
        mSearchEnginePromoCompleted = true;
    }

    /**
     * To be called when the search engine promo dialog is dismissed without the user confirming a
     * valid search engine selection.
     */
    protected void onUserLeavePromoDialogWithNoConfirmedChoice(@SearchEnginePromoType int type) {}

    private LocaleTemplateUrlLoader getOrCreateLocaleTemplateUrlLoader(Profile profile) {
        return mLocaleTemplateUrlLoaders.getForProfile(
                profile, this::createLocaleTemplateUrlLoader);
    }

    @VisibleForTesting
    LocaleTemplateUrlLoader createLocaleTemplateUrlLoader(Profile profile) {
        return new LocaleTemplateUrlLoader(getSpecialLocaleId(), profile);
    }

    /**
     *  Returns whether the search engine promo has been shown and the user selected a valid option
     *         and successfully completed the promo.
     */
    protected boolean hasCompletedSearchEnginePromo() {
        return mSearchEnginePromoCompleted;
    }

    /** @see LocaleManager#hasShownSearchEnginePromoThisSession */
    public boolean hasShownSearchEnginePromoThisSession() {
        return mSearchEnginePromoShownThisSession;
    }

    /** @see LocaleManager#needToCheckForSearchEnginePromo */
    public boolean needToCheckForSearchEnginePromo() {
        @SearchEnginePromoState
        int state =
                ChromeSharedPreferences.getInstance()
                        .readInt(
                                ChromePreferenceKeys.LOCALE_MANAGER_SEARCH_ENGINE_PROMO_SHOW_STATE,
                                SearchEnginePromoState.SHOULD_CHECK);
        return !mSearchEnginePromoCheckedThisSession
                && state == SearchEnginePromoState.SHOULD_CHECK;
    }

    /** @see LocaleManager#recordLocaleBasedSearchMetrics */
    public void recordLocaleBasedSearchMetrics(
            boolean isFromSearchWidget, String url, @PageTransition int transition) {}
}
