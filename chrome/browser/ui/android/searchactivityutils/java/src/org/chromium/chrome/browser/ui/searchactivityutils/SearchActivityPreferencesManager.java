// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.searchactivityutils;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.SEARCH_WIDGET_ACCOUNT_EMAIL;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.SEARCH_WIDGET_IS_AI_MODE_AVAILABLE;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.SEARCH_WIDGET_IS_GOOGLE_LENS_AVAILABLE;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.SEARCH_WIDGET_IS_INCOGNITO_AVAILABLE;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.SEARCH_WIDGET_IS_VOICE_SEARCH_AVAILABLE;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.SEARCH_WIDGET_SEARCH_ENGINE_SHORTNAME;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.SEARCH_WIDGET_SEARCH_ENGINE_URL;

import android.content.Context;
import android.text.TextUtils;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.ObserverList;
import org.chromium.base.ThreadUtils;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.composeplate.ComposeplateUtils;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.lens.LensController;
import org.chromium.chrome.browser.lens.LensEntryPoint;
import org.chromium.chrome.browser.lens.LensQueryParams;
import org.chromium.chrome.browser.omnibox.voice.VoiceRecognitionUtil;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.preferences.PrefServiceUtil;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.search_engines.TemplateUrlService.LoadListener;
import org.chromium.components.search_engines.TemplateUrlService.TemplateUrlServiceObserver;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.permissions.ActivityAndroidPermissionDelegate;
import org.chromium.ui.permissions.AndroidPermissionDelegate;
import org.chromium.url.GURL;

import java.lang.ref.WeakReference;
import java.util.function.Consumer;

/** Facilitates access to and updates of the cached SearchActivityPreferences. */
@NullMarked
public class SearchActivityPreferencesManager
        implements LoadListener, TemplateUrlServiceObserver, ProfileManager.Observer {
    private static @Nullable SearchActivityPreferencesManager sInstance;
    private final ObserverList<Consumer<SearchActivityPreferences>> mObservers =
            new ObserverList<>();

    private @Nullable SearchActivityPreferences mCurrentlyLoadedPreferences;
    private @Nullable PrefChangeRegistrar mPrefChangeRegistrar;

    // The default Profile and its TemplateUrlService; null until the default Profile is loaded.
    private @Nullable Profile mProfile;
    private @Nullable TemplateUrlService mTemplateUrlService;
    private boolean mIsLoadListenerRegistered;

    /**
     * Initialize instance of SearchActivityPreferencesManager. Note that the class operates as a
     * singleton, because it may - and will be invoked from multiple independent contexts.
     */
    private SearchActivityPreferencesManager() {}

    /** Returns the instance of the SearchActivityPreferencesManager singleton. */
    public static SearchActivityPreferencesManager get() {
        ThreadUtils.assertOnUiThread();
        if (sInstance == null) {
            sInstance = new SearchActivityPreferencesManager();
            initializeFromCache();
        }
        return sInstance;
    }

    /** Returns current knowh SharedActivityPreferences values. */
    public static SearchActivityPreferences getCurrent() {
        SearchActivityPreferences ret = get().mCurrentlyLoadedPreferences;
        assert ret != null;
        return ret;
    }

    /**
     * Fetch previously cached Search Widget details, if any. When no previous values were found,
     * the code will initialize values to safe defaults.
     *
     * <p>If stored values are different than current values, the update will be propagated to
     * registered listeners.
     */
    private static void initializeFromCache() {
        SharedPreferencesManager manager = ChromeSharedPreferences.getInstance();
        String encodedUrl = manager.readString(SEARCH_WIDGET_SEARCH_ENGINE_URL, null);

        boolean shouldUpdateStorageToSaveSerializedGurl = false;
        GURL url = GURL.emptyGURL();
        if (!TextUtils.isEmpty(encodedUrl)) {
            url = GURL.deserialize(encodedUrl);
            // Deserializing may fail if the URL is not a serialized GURL.
            if (url.isEmpty()) {
                // This will be slow once, as it will attempt to initialize part of native library.
                url = new GURL(encodedUrl);
                shouldUpdateStorageToSaveSerializedGurl = true;
            }
        }

        SearchActivityPreferences preferences =
                new SearchActivityPreferences.Builder()
                        .setAccountEmail(manager.readString(SEARCH_WIDGET_ACCOUNT_EMAIL, null))
                        .setSearchEngineName(
                                manager.readString(SEARCH_WIDGET_SEARCH_ENGINE_SHORTNAME, null))
                        .setSearchEngineUrl(url)
                        .setVoiceSearchAvailable(
                                manager.readBoolean(
                                        SEARCH_WIDGET_IS_VOICE_SEARCH_AVAILABLE,
                                        SearchActivityPreferences
                                                .DEFAULT_VOICE_SEARCH_AVAILABILITY))
                        .setGoogleLensAvailable(
                                manager.readBoolean(
                                        SEARCH_WIDGET_IS_GOOGLE_LENS_AVAILABLE,
                                        SearchActivityPreferences.DEFAULT_GOOGLE_LENS_AVAILABILITY))
                        .setIncognitoAvailable(
                                manager.readBoolean(
                                        SEARCH_WIDGET_IS_INCOGNITO_AVAILABLE,
                                        SearchActivityPreferences.DEFAULT_INCOGNITO_AVAILABILITY))
                        .setAiModeAvailable(
                                manager.readBoolean(
                                        SEARCH_WIDGET_IS_AI_MODE_AVAILABLE,
                                        SearchActivityPreferences.DEFAULT_AI_MODE_AVAILABILITY))
                        .build();
        setCurrentlyLoadedPreferences(preferences, shouldUpdateStorageToSaveSerializedGurl);
    }

    /**
     * Clear all cached preferences. If reset values are different than current values, the update
     * will be propagated to registered listeners.
     */
    public static void resetCachedValues() {
        SharedPreferencesManager manager = ChromeSharedPreferences.getInstance();
        manager.removeKey(SEARCH_WIDGET_ACCOUNT_EMAIL);
        manager.removeKey(SEARCH_WIDGET_SEARCH_ENGINE_SHORTNAME);
        manager.removeKey(SEARCH_WIDGET_SEARCH_ENGINE_URL);
        manager.removeKey(SEARCH_WIDGET_IS_VOICE_SEARCH_AVAILABLE);
        manager.removeKey(SEARCH_WIDGET_IS_GOOGLE_LENS_AVAILABLE);
        manager.removeKey(SEARCH_WIDGET_IS_INCOGNITO_AVAILABLE);
        manager.removeKey(SEARCH_WIDGET_IS_AI_MODE_AVAILABLE);
        initializeFromCache();
    }

    /**
     * Specify current SearchActivityPreferences values. If the supplied values are different than
     * current values, the update will be propagated to registered listeners.
     *
     * @param prefs Current preferences.
     * @param updateStorage Whether to update on-disk cache.
     */
    @VisibleForTesting
    public static void setCurrentlyLoadedPreferences(
            SearchActivityPreferences prefs, boolean updateStorage) {
        SearchActivityPreferencesManager self = get();
        if (self.mCurrentlyLoadedPreferences != null
                && prefs.equals(self.mCurrentlyLoadedPreferences)) return;
        self.mCurrentlyLoadedPreferences = prefs;

        // Notify all listeners about update.
        PostTask.postTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    // Note: it takes about 6.5ms to update a single property on debug-enabled
                    // builds.
                    if (updateStorage) {
                        SharedPreferencesManager manager = ChromeSharedPreferences.getInstance();
                        manager.writeString(SEARCH_WIDGET_ACCOUNT_EMAIL, prefs.accountEmail);
                        manager.writeString(
                                SEARCH_WIDGET_SEARCH_ENGINE_SHORTNAME, prefs.searchEngineName);
                        manager.writeString(
                                SEARCH_WIDGET_SEARCH_ENGINE_URL, prefs.searchEngineUrl.serialize());
                        manager.writeBoolean(
                                SEARCH_WIDGET_IS_VOICE_SEARCH_AVAILABLE,
                                prefs.voiceSearchAvailable);
                        manager.writeBoolean(
                                SEARCH_WIDGET_IS_GOOGLE_LENS_AVAILABLE, prefs.googleLensAvailable);
                        manager.writeBoolean(
                                SEARCH_WIDGET_IS_INCOGNITO_AVAILABLE, prefs.incognitoAvailable);
                        manager.writeBoolean(
                                SEARCH_WIDGET_IS_AI_MODE_AVAILABLE, prefs.aiModeAvailable);
                    }

                    for (Consumer<SearchActivityPreferences> observer : self.mObservers) {
                        observer.accept(prefs);
                    }
                });
    }

    /**
     * Add a new preference change observer. This method guarantees that the newly added observer
     * will instantly receive information about current preferences.
     *
     * @param observer The observer to be added.
     */
    public static void addObserver(Consumer<SearchActivityPreferences> observer) {
        ThreadUtils.assertOnUiThread();
        SearchActivityPreferencesManager self = get();
        if (self.mObservers.addObserver(observer)) {
            if (self.mCurrentlyLoadedPreferences != null) {
                observer.accept(self.mCurrentlyLoadedPreferences);
            }
        }
    }

    /**
     * Creates the observer that will monitor for search engine changes. The native library and the
     * browser process must have been fully loaded before calling this.
     */
    public static void onNativeLibraryReady() {
        SearchActivityPreferencesManager self = get();
        // The default Profile may not be loaded yet, e.g. when Chrome starts in another Profile.
        ProfileManager.addObserver(self);
        Profile profile = ProfileManager.getDefaultProfile();
        if (profile != null && self.mProfile == null) {
            self.attachToProfile(profile);
        }
    }

    @Override
    public void onProfileAdded(Profile profile) {
        if (mProfile == null && profile == ProfileManager.getDefaultProfile()) {
            attachToProfile(profile);
        }
    }

    @Override
    public void onProfileDestroyed(Profile profile) {
        if (profile == mProfile) {
            detachFromProfile();
        }
    }

    private void attachToProfile(Profile profile) {
        mProfile = profile;
        mTemplateUrlService = TemplateUrlServiceFactory.getForProfile(profile);
        mTemplateUrlService.registerLoadListener(this);
        mIsLoadListenerRegistered = true;
        mTemplateUrlService.addObserver(this);
        if (!mTemplateUrlService.isLoaded()) {
            mTemplateUrlService.load();
        }

        mPrefChangeRegistrar = PrefServiceUtil.createFor(profile);
        mPrefChangeRegistrar.addObserver(
                Pref.AUDIO_CAPTURE_ALLOWED, this::onVoiceSearchAvailabilityChanged);
        onVoiceSearchAvailabilityChanged();
    }

    private void detachFromProfile() {
        if (mTemplateUrlService != null) {
            if (mIsLoadListenerRegistered) {
                mTemplateUrlService.unregisterLoadListener(this);
                mIsLoadListenerRegistered = false;
            }
            mTemplateUrlService.removeObserver(this);
            mTemplateUrlService = null;
        }
        if (mPrefChangeRegistrar != null) {
            mPrefChangeRegistrar.destroy();
            mPrefChangeRegistrar = null;
        }
        mProfile = null;
    }

    @VisibleForTesting
    void onVoiceSearchAvailabilityChanged() {
        AndroidPermissionDelegate permissionDelegate =
                new ActivityAndroidPermissionDelegate(
                        new WeakReference<>(ApplicationStatus.getLastTrackedFocusedActivity()));
        assumeNonNull(mCurrentlyLoadedPreferences);
        setCurrentlyLoadedPreferences(
                mCurrentlyLoadedPreferences.toBuilder()
                        .setVoiceSearchAvailable(
                                VoiceRecognitionUtil.isVoiceSearchEnabled(
                                        permissionDelegate, mProfile))
                        .build(),
                /* updateStorage= */ true);
    }

    /**
     * Update feature availability. Retrieves availability information from multiple sources and
     * updates local cache. Does nothing until the default Profile is loaded.
     *
     * @param context Current context.
     * @param permissionDelegate The delegate serving permission information.
     */
    public static void updateFeatureAvailability(
            Context context, AndroidPermissionDelegate permissionDelegate) {
        SearchActivityPreferencesManager self = get();
        Profile profile = self.mProfile;
        if (profile == null) return;

        SearchActivityPreferences currentPreferences =
                getCurrent().toBuilder()
                        .setAccountEmail(getPrimaryAccountEmail(profile))
                        .setVoiceSearchAvailable(
                                VoiceRecognitionUtil.isVoiceSearchEnabled(
                                        permissionDelegate, profile))
                        .setGoogleLensAvailable(
                                isLensEnabled(context, assumeNonNull(self.mTemplateUrlService)))
                        .setIncognitoAvailable(IncognitoUtils.isIncognitoModeEnabled(profile))
                        .setAiModeAvailable(ComposeplateUtils.isComposeplateEnabled(profile))
                        .build();
        setCurrentlyLoadedPreferences(currentPreferences, true);
    }

    private static @Nullable String getPrimaryAccountEmail(Profile profile) {
        IdentityManager identityManager =
                IdentityServicesProvider.get().getIdentityManager(profile);
        if (identityManager == null) return null;

        AccountInfo accountInfo = identityManager.getPrimaryAccountInfo();
        return (accountInfo != null && !TextUtils.isEmpty(accountInfo.getEmail()))
                ? accountInfo.getEmail()
                : null;
    }

    private static boolean isLensEnabled(Context context, TemplateUrlService templateUrlService) {
        LensQueryParams params =
                new LensQueryParams.Builder(
                                LensEntryPoint.QUICK_ACTION_SEARCH_WIDGET,
                                /* isIncognito= */ false,
                                DeviceFormFactor.isNonMultiDisplayContextOnTablet(context))
                        .withTemplateUrlService(templateUrlService)
                        .build();
        return LensController.getInstance().isLensEnabled(params);
    }

    /**
     * Retrieve the current search engine name and URL and update cached preferences. Requires that
     * the Native libraries are initialized.
     */
    private void updateDefaultSearchEngineInfo() {
        Profile profile = assumeNonNull(mProfile);
        TemplateUrlService service = assumeNonNull(mTemplateUrlService);

        // Update the URL that we show for zero-suggest.
        TemplateUrl dseTemplateUrl = service.getDefaultSearchEngineTemplateUrl();
        if (dseTemplateUrl == null) return;

        GURL url = new GURL(service.getSearchEngineUrlFromTemplateUrl(dseTemplateUrl.getKeyword()));

        assumeNonNull(mCurrentlyLoadedPreferences);
        setCurrentlyLoadedPreferences(
                mCurrentlyLoadedPreferences.toBuilder()
                        .setSearchEngineName(dseTemplateUrl.getShortName())
                        .setSearchEngineUrl(url.getOrigin())
                        .setAiModeAvailable(ComposeplateUtils.isComposeplateEnabled(profile))
                        .build(),
                true);
    }

    @Override
    public void onTemplateUrlServiceLoaded() {
        mIsLoadListenerRegistered = false;
        assumeNonNull(mTemplateUrlService).unregisterLoadListener(this);
        updateDefaultSearchEngineInfo();
    }

    @Override
    public void onTemplateURLServiceChanged() {
        updateDefaultSearchEngineInfo();
    }

    /**
     * Reset the global instance of the SearchActivityPreferencesManager for the purpose of testing.
     */
    static void resetForTesting() {
        if (sInstance != null) {
            ProfileManager.removeObserver(sInstance);
            sInstance.detachFromProfile();
        }
        sInstance = null;
    }
}
