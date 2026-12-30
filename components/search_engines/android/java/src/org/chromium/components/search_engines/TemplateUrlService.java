// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.search_engines;

import android.text.TextUtils;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.ObserverList;
import org.chromium.base.ThreadUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;

/**
 * Android wrapper of the TemplateUrlService which provides access from the Java
 * layer.
 *
 * Only usable from the UI thread as it's primary purpose is for supporting the Android
 * preferences UI.
 *
 * See components/search_engines/template_url_service.h for more details.
 */
@NullMarked
public class TemplateUrlService {
    /** This listener will be notified when template url service is done loading. */
    public interface LoadListener {
        void onTemplateUrlServiceLoaded();
    }

    /** Observer to be notified whenever the set of TemplateURLs are modified. */
    public interface TemplateUrlServiceObserver {
        /** Notification that the template url model has changed in some way. */
        void onTemplateURLServiceChanged();
    }

    private final ObserverList<LoadListener> mLoadListeners = new ObserverList<>();
    private final ObserverList<TemplateUrlServiceObserver> mObservers = new ObserverList<>();
    private long mNativeTemplateUrlServiceAndroid;

    private TemplateUrlService(long nativeTemplateUrlServiceAndroid) {
        // Note that this technically leaks the native object, however, TemplateUrlService
        // is a singleton that lives forever and there's no clean shutdown of Chrome on Android.
        mNativeTemplateUrlServiceAndroid = nativeTemplateUrlServiceAndroid;
    }

    @CalledByNative
    @VisibleForTesting
    static TemplateUrlService create(long nativeTemplateUrlServiceAndroid) {
        return new TemplateUrlService(nativeTemplateUrlServiceAndroid);
    }

    @CalledByNative
    private void clearNativePtr() {
        mNativeTemplateUrlServiceAndroid = 0;
    }

    public boolean isLoaded() {
        ThreadUtils.assertOnUiThread();
        return TemplateUrlServiceJni.get().isLoaded(mNativeTemplateUrlServiceAndroid);
    }

    public void load() {
        ThreadUtils.assertOnUiThread();
        TemplateUrlServiceJni.get().load(mNativeTemplateUrlServiceAndroid);
    }

    /**
     * Ensure the TemplateUrlService is loaded before running the specified action.  If the service
     * is already loaded, then run the action immediately.
     * <p>
     * Because this can introduce an arbitrary delay in the action being executed, ensure the state
     * is still valid in the action before interacting with anything that might no longer be
     * available (i.e. an Activity that has since been destroyed).
     *
     * @param action The action to be run.
     */
    public void runWhenLoaded(final Runnable action) {
        if (isLoaded()) {
            action.run();
        } else {
            registerLoadListener(
                    new LoadListener() {
                        @Override
                        public void onTemplateUrlServiceLoaded() {
                            unregisterLoadListener(this);
                            action.run();
                        }
                    });
            load();
        }
    }

    /** Returns a list of the all available search engines. */
    public List<TemplateUrl> getTemplateUrls() {
        ThreadUtils.assertOnUiThread();
        List<TemplateUrl> templateUrls = new ArrayList<>();
        TemplateUrlServiceJni.get().getTemplateUrls(mNativeTemplateUrlServiceAndroid, templateUrls);
        return templateUrls;
    }

    /**
     * Creates a {@link SearchEngineSettingsDataProvider} instance to prepare data for settings
     * screens. The caller is responsible for calling {@link
     * SearchEngineSettingsDataProvider#close()} when done.
     *
     * <p>Create at most one per settings screen and share it across the screen's sections: the
     * provider records its page load metrics at most once per instance, so a screen backed by
     * several providers would over-report.
     */
    public SearchEngineSettingsDataProvider createSettingsDataProvider() {
        ThreadUtils.assertOnUiThread();
        JniUniquePtr<SearchEngineSettingsDataProvider.NativeSearchEngineSettingsDataProvider>
                nativeProvider =
                        TemplateUrlServiceJni.get()
                                .createSettingsDataProvider(mNativeTemplateUrlServiceAndroid);
        return new SearchEngineSettingsDataProvider(nativeProvider);
    }

    /**
     * Called from native to populate the list of all available search engines.
     *
     * @param templateUrls The list of {@link TemplateUrl} to be added.
     * @param templateUrl The {@link TemplateUrl} would add to the list.
     */
    @CalledByNative
    private static void addTemplateUrlToList(
            List<TemplateUrl> templateUrls, TemplateUrl templateUrl) {
        templateUrls.add(templateUrl);
    }

    /** Called from native when template URL service is done loading. */
    @CalledByNative
    private void templateUrlServiceLoaded() {
        ThreadUtils.assertOnUiThread();
        for (LoadListener listener : mLoadListeners) {
            listener.onTemplateUrlServiceLoaded();
        }
    }

    @CalledByNative
    private void onTemplateURLServiceChanged() {
        for (TemplateUrlServiceObserver observer : mObservers) {
            observer.onTemplateURLServiceChanged();
        }
    }

    /**
     * @return {@link TemplateUrl} for the default search engine. This can be null if DSEs are
     *     disabled entirely by administrators.
     */
    public @Nullable TemplateUrl getDefaultSearchEngineTemplateUrl() {
        if (!isLoaded()) return null;
        return TemplateUrlServiceJni.get().getDefaultSearchEngine(mNativeTemplateUrlServiceAndroid);
    }

    /**
     * @return The display URL of the search engine (converting {searchTerms} to %s).
     */
    public String getDisplayUrl(TemplateUrl templateUrl) {
        return TemplateUrlServiceJni.get()
                .getDisplayUrl(mNativeTemplateUrlServiceAndroid, templateUrl.getNativePtr());
    }

    public void setSearchEngine(String selectedKeyword, @ChoiceMadeLocation int choiceLocation) {
        ThreadUtils.assertOnUiThread();
        TemplateUrlServiceJni.get()
                .setUserSelectedDefaultSearchProvider(
                        mNativeTemplateUrlServiceAndroid, selectedKeyword, choiceLocation);
    }

    public void setSearchEngine(String selectedKeyword) {
        ThreadUtils.assertOnUiThread();
        TemplateUrlServiceJni.get()
                .setUserSelectedDefaultSearchProvider(
                        mNativeTemplateUrlServiceAndroid,
                        selectedKeyword,
                        ChoiceMadeLocation.OTHER);
    }

    /**
     * @return Whether the default search engine is managed and controlled by policy. If true, the
     *     DSE can not be modified by the user.
     */
    public boolean isDefaultSearchManaged() {
        return TemplateUrlServiceJni.get().isDefaultSearchManaged(mNativeTemplateUrlServiceAndroid);
    }

    /** @return Whether or not the default search engine has search by image support. */
    public boolean isSearchByImageAvailable() {
        ThreadUtils.assertOnUiThread();
        return TemplateUrlServiceJni.get()
                .isSearchByImageAvailable(mNativeTemplateUrlServiceAndroid);
    }

    /**
     * @return Whether or not the default search engine has a logo image to show on NTP or start
     *     surface.
     */
    public boolean doesDefaultSearchEngineHaveLogo() {
        return TemplateUrlServiceJni.get()
                .doesDefaultSearchEngineHaveLogo(mNativeTemplateUrlServiceAndroid);
    }

    /**
     * @return Whether the default configured search engine is for a Google property.
     */
    public boolean isDefaultSearchEngineGoogle() {
        return TemplateUrlServiceJni.get()
                .isDefaultSearchEngineGoogle(mNativeTemplateUrlServiceAndroid);
    }

    /**
     * Checks whether a search result page is from a default search provider.
     * @param url The url for the search result page.
     * @return Whether the search result page with the given url from the default search provider.
     */
    public boolean isSearchResultsPageFromDefaultSearchProvider(GURL url) {
        ThreadUtils.assertOnUiThread();
        return TemplateUrlServiceJni.get()
                .isSearchResultsPageFromDefaultSearchProvider(
                        mNativeTemplateUrlServiceAndroid, url);
    }

    /**
     * Registers a listener for the callback that indicates that the
     * TemplateURLService has loaded.
     */
    public void registerLoadListener(final LoadListener listener) {
        ThreadUtils.assertOnUiThread();
        boolean added = mLoadListeners.addObserver(listener);
        assert added;

        // If the load has already been completed, post a load complete to the observer.  Done
        // as an asynchronous call to keep the client code predictable in the loaded/unloaded state.
        if (isLoaded()) {
            PostTask.postTask(
                    TaskTraits.UI_DEFAULT,
                    () -> {
                        if (!mLoadListeners.hasObserver(listener)) return;

                        listener.onTemplateUrlServiceLoaded();
                    });
        }
    }

    /**
     * Unregisters a listener for the callback that indicates that the
     * TemplateURLService has loaded.
     */
    public void unregisterLoadListener(LoadListener listener) {
        ThreadUtils.assertOnUiThread();
        boolean removed = mLoadListeners.removeObserver(listener);
        assert removed;
    }

    /**
     * Adds an observer to be notified on changes to the template URLs.
     * @param observer The observer to be added.
     */
    public void addObserver(TemplateUrlServiceObserver observer) {
        mObservers.addObserver(observer);
    }

    /**
     * Removes an observer for changes to the template URLs.
     * @param observer The observer to be removed.
     */
    public void removeObserver(TemplateUrlServiceObserver observer) {
        mObservers.removeObserver(observer);
    }

    /**
     * Finds the default search engine for the default provider and returns the url query
     * {@link String} for {@code query}.
     * @param query The {@link String} that represents the text query the search url should
     *              represent.
     * @return      A {@link String} that contains the url of the default search engine with
     *              {@code query} inserted as the search parameter.
     */
    public String getUrlForSearchQuery(String query) {
        return getUrlForSearchQuery(query, null);
    }

    /**
     * Finds the default search engine for the default provider and returns the url query {@link
     * String} for {@code query}.
     *
     * @param query The {@link String} that represents the text query the search url should
     *     represent.
     * @param searchParams A list of search params to be appended to the query.
     * @return A {@link String} that contains the url of the default search engine with {@code
     *     query} inserted as the search parameter.
     */
    public String getUrlForSearchQuery(String query, @Nullable List<String> searchParams) {
        return TemplateUrlServiceJni.get()
                .getUrlForSearchQuery(mNativeTemplateUrlServiceAndroid, query, searchParams);
    }

    /**
     * See {@link #getSearchQueryForUrl(GURL)}.
     *
     * @deprecated Please use {@link #getSearchQueryForUrl(GURL)} instead.
     */
    @Deprecated
    public String getSearchQueryForUrl(String url) {
        return getSearchQueryForUrl(new GURL(url));
    }

    /** Finds the query in the url, if any. Returns empty if no query is present. */
    public String getSearchQueryForUrl(GURL url) {
        return TemplateUrlServiceJni.get()
                .getSearchQueryForUrl(mNativeTemplateUrlServiceAndroid, url);
    }

    /**
     * Returns the URL for the composeplate button, null if the default search engine isn't Google.
     */
    public @Nullable GURL getComposeplateUrl() {
        return TemplateUrlServiceJni.get()
                .getComposeplateUrl(mNativeTemplateUrlServiceAndroid, this);
    }

    /**
     * Expands the {@code urlTemplate} by substituting {@code query} for {searchTerms}.
     *
     * @param urlTemplate The URL template containing search terms placeholders.
     * @param query The search query to substitute into the template.
     * @return The expanded GURL, or null if the service is not loaded, the template is empty, or
     *     the URL is invalid.
     */
    public @Nullable GURL expandUrlTemplate(String urlTemplate, String query) {
        if (!isLoaded() || TextUtils.isEmpty(urlTemplate)) return null;
        GURL url =
                TemplateUrlServiceJni.get()
                        .expandUrlTemplate(mNativeTemplateUrlServiceAndroid, urlTemplate, query);
        return url.isValid() ? url : null;
    }

    /**
     * Finds the default search engine for the default provider and returns the url query {@link
     * String} for {@code query} with voice input source param set.
     *
     * @param query The {@link String} that represents the text query the search url should
     *     represent.
     * @return A {@link String} that contains the url of the default search engine with {@code
     *     query} inserted as the search parameter and voice input source param set.
     */
    public GURL getUrlForVoiceSearchQuery(String query) {
        return TemplateUrlServiceJni.get()
                .getUrlForVoiceSearchQuery(mNativeTemplateUrlServiceAndroid, query);
    }

    /**
     * Finds the default search engine for the default provider and returns the url query {@link
     * String} for {@code query} with the contextual search version param set.
     *
     * @param query The search term to use as the main query in the returned search url.
     * @param alternateTerm The alternate search term to use as an alternate suggestion.
     * @param shouldPrefetch Whether the returned url should include a prefetch parameter.
     * @param protocolVersion The version of the Contextual Search API protocol to use.
     * @return A {@link String} that contains the url of the default search engine with {@code
     *     query} and {@code alternateTerm} inserted as parameters and contextual search and
     *     prefetch parameters conditionally set.
     */
    public GURL getUrlForContextualSearchQuery(
            @Nullable String query,
            @Nullable String alternateTerm,
            boolean shouldPrefetch,
            String protocolVersion) {
        return TemplateUrlServiceJni.get()
                .getUrlForContextualSearchQuery(
                        mNativeTemplateUrlServiceAndroid,
                        query,
                        alternateTerm,
                        shouldPrefetch,
                        protocolVersion);
    }

    /**
     * Finds the TemplateUrl for the search engine for the given keyword.
     *
     * @param keyword The templateUrl keyword to look up.
     * @return A {@link TemplateUrl} of the specified search engine, or null if not found.
     */
    public @Nullable TemplateUrl getTemplateUrlForKeyword(String keyword) {
        return TemplateUrlServiceJni.get()
                .getTemplateUrlForKeyword(mNativeTemplateUrlServiceAndroid, keyword);
    }

    /**
     * Finds the URL for the search engine for the given keyword.
     *
     * @param keyword The templateUrl keyword to look up.
     * @return A {@link String} that contains the url of the specified search engine.
     */
    public String getSearchEngineUrlFromTemplateUrl(String keyword) {
        return TemplateUrlServiceJni.get()
                .getSearchEngineUrlFromTemplateUrl(mNativeTemplateUrlServiceAndroid, keyword);
    }

    /**
     * Finds the search engine type for the given keyword.
     *
     * @param keyword The templateUrl keyword to look up.
     * @return The search engine type of the specified search engine that contains the keyword.
     */
    public int getSearchEngineTypeFromTemplateUrl(String keyword) {
        return TemplateUrlServiceJni.get()
                .getSearchEngineTypeFromTemplateUrl(mNativeTemplateUrlServiceAndroid, keyword);
    }

    /**
     * Finds the full name for the given keyword.
     *
     * @param keyword The templateUrl keyword to look up.
     * @return The full name of the specified search engine that contains the keyword.
     */
    public @Nullable String getFullNameFromTemplateUrl(String keyword) {
        String fullName =
                TemplateUrlServiceJni.get()
                        .getFullNameFromTemplateUrl(mNativeTemplateUrlServiceAndroid, keyword);
        return fullName.isEmpty() ? null : fullName;
    }

    /**
     * Adds a search engine, set by Play API.
     *
     * @param name The name of the search engine to be added.
     * @param keyword The keyword of the search engine to be added.
     * @param searchUrl Search url of the search engine to be added.
     * @param suggestUrl Url for retrieving search suggestions.
     * @param faviconUrl Favicon url of the search engine to be added.
     * @param newTabUrl Url to be shown on a new tab.
     * @param imageUrl Url for reverse image search.
     * @param imageUrlPostParams The POST param name to use for the image payload transmitted.
     * @param prepopulatedId Chrome's prepopulated engine ID (> 0) for the chosen engine, or null if
     *     unknown.
     * @return True if search engine was successfully added, false if search engine from Play API
     *     with such keyword already existed (e.g. from previous attempt to set search engine).
     */
    public boolean setPlayAPISearchEngine(
            String name,
            String keyword,
            String searchUrl,
            @Nullable String suggestUrl,
            @Nullable String faviconUrl,
            @Nullable String newTabUrl,
            @Nullable String imageUrl,
            @Nullable String imageUrlPostParams,
            @Nullable Integer prepopulatedId) {
        return TemplateUrlServiceJni.get()
                .setPlayAPISearchEngine(
                        mNativeTemplateUrlServiceAndroid,
                        name,
                        keyword,
                        searchUrl,
                        suggestUrl,
                        faviconUrl,
                        newTabUrl,
                        imageUrl,
                        imageUrlPostParams,
                        prepopulatedId);
    }

    /**
     * @deprecated Use the overload that takes {@code prepopulatedId}. The image translate params
     *     are ignored.
     */
    // TODO(crbug.com/530129524): Remove once internal callers use the new overload.
    @Deprecated
    public boolean setPlayAPISearchEngine(
            String name,
            String keyword,
            String searchUrl,
            @Nullable String suggestUrl,
            @Nullable String faviconUrl,
            @Nullable String newTabUrl,
            @Nullable String imageUrl,
            @Nullable String imageUrlPostParams,
            @Nullable String imageTranslateUrl,
            @Nullable String imageTranslateSourceLanguageParamKey,
            @Nullable String imageTranslateTargetLanguageParamKey) {
        return setPlayAPISearchEngine(
                name,
                keyword,
                searchUrl,
                suggestUrl,
                faviconUrl,
                newTabUrl,
                imageUrl,
                imageUrlPostParams,
                /* prepopulatedId= */ null);
    }

    public String addSearchEngineForTesting(String keyword, int ageInDays) {
        return TemplateUrlServiceJni.get()
                .addSearchEngineForTesting(mNativeTemplateUrlServiceAndroid, keyword, ageInDays);
    }

    /**
     * Finds the image search url for the search engine used and the post content type for the
     * image.
     *
     * @return An array of size 2 with the first element being the image search url, the second
     *     being the post content type.
     */
    public String[] getImageUrlAndPostContent() {
        return TemplateUrlServiceJni.get()
                .getImageUrlAndPostContent(mNativeTemplateUrlServiceAndroid);
    }

    /**
     * Removes the search engine by keyword.
     *
     * @param keyword The keyword of the search engine to be removed.
     * @return True if search engine was successfully removed, false if remove failed (e.g. search
     *     engine not found or it is the default search engine)
     */
    public boolean removeSearchEngine(String keyword) {
        ThreadUtils.assertOnUiThread();
        return TemplateUrlServiceJni.get()
                .removeSearchEngine(mNativeTemplateUrlServiceAndroid, keyword);
    }

    /**
     * Adds a search engine. The search engine is active by default.
     *
     * @param shortName The short name of the search engine to be added.
     * @param keyword The keyword of the search engine to be added.
     * @param searchUrl The search url of the search engine to be added.
     * @return True if search engine was successfully added, false if add failed (e.g. search engine
     *     with such keyword already exists).
     */
    public boolean addSearchEngine(String shortName, String keyword, String searchUrl) {
        ThreadUtils.assertOnUiThread();
        return TemplateUrlServiceJni.get()
                .addSearchEngine(mNativeTemplateUrlServiceAndroid, shortName, keyword, searchUrl);
    }

    /**
     * Edits the search engine by keyword.
     *
     * @param keyword The keyword of the search engine to be edited.
     * @param shortName The short name of the search engine to be edited.
     * @param newKeyword The new keyword of the search engine to be edited.
     * @param searchUrl The search url of the search engine to be edited.
     * @return True if search engine was successfully edited, false if edit failed (e.g. search
     *     engine not found or try to edit the url of the prepopulated search engine).
     */
    public boolean editSearchEngine(
            String keyword, String shortName, String newKeyword, String searchUrl) {
        ThreadUtils.assertOnUiThread();
        return TemplateUrlServiceJni.get()
                .editSearchEngine(
                        mNativeTemplateUrlServiceAndroid,
                        keyword,
                        shortName,
                        newKeyword,
                        searchUrl);
    }

    /**
     * Activates the search engine with the given keyword.
     *
     * @param keyword The keyword of the search engine to be activated.
     */
    public void activateSearchEngine(String keyword) {
        ThreadUtils.assertOnUiThread();
        TemplateUrlServiceJni.get().activateSearchEngine(mNativeTemplateUrlServiceAndroid, keyword);
    }

    /**
     * Deactivates the search engine with the given keyword.
     *
     * @param keyword The keyword of the search engine to be deactivated.
     */
    public void deactivateSearchEngine(String keyword) {
        ThreadUtils.assertOnUiThread();
        TemplateUrlServiceJni.get()
                .deactivateSearchEngine(mNativeTemplateUrlServiceAndroid, keyword);
    }

    /**
     * Checks if the search engine name is valid to use.
     *
     * @param name The search engine name to check.
     * @return True if the name is valid.
     */
    public boolean isSearchEngineNameValid(String name) {
        ThreadUtils.assertOnUiThread();
        return TemplateUrlServiceJni.get()
                .isSearchEngineNameValid(mNativeTemplateUrlServiceAndroid, name);
    }

    /**
     * Checks if a new search engine keyword is valid to use for adding a new search engine.
     *
     * @param keyword The keyword to check.
     * @return True if the keyword is valid for a new search engine.
     */
    public boolean isSearchEngineKeywordValidToAdd(String keyword) {
        ThreadUtils.assertOnUiThread();
        return TemplateUrlServiceJni.get()
                .isSearchEngineKeywordValidToAdd(mNativeTemplateUrlServiceAndroid, keyword);
    }

    /**
     * Checks if a new search engine keyword is valid to use for the search engine with the given
     * keyword.
     *
     * @param newKeyword The new keyword to check.
     * @param currentKeyword The current keyword of the search engine being edited.
     * @return True if the keyword is valid for the existing search engine.
     */
    public boolean isSearchEngineKeywordValidToEdit(String newKeyword, String currentKeyword) {
        ThreadUtils.assertOnUiThread();
        return TemplateUrlServiceJni.get()
                .isSearchEngineKeywordValidToEdit(
                        mNativeTemplateUrlServiceAndroid, newKeyword, currentKeyword);
    }

    /**
     * Checks if a new search engine url is valid to use for adding a new search engine.
     *
     * @param url The search engine url to check.
     * @return True if the url is valid.
     */
    public boolean isSearchEngineUrlValidToAdd(String url) {
        ThreadUtils.assertOnUiThread();
        return TemplateUrlServiceJni.get()
                .isSearchEngineUrlValidToAdd(mNativeTemplateUrlServiceAndroid, url);
    }

    /**
     * Checks if a new search engine url is valid to use for the search engine with the given
     * keyword.
     *
     * @param url The search engine url to check.
     * @param currentKeyword The current keyword of the search engine being edited.
     * @return True if the url is valid.
     */
    public boolean isSearchEngineUrlValidToEdit(String url, String currentKeyword) {
        ThreadUtils.assertOnUiThread();
        return TemplateUrlServiceJni.get()
                .isSearchEngineUrlValidToEdit(
                        mNativeTemplateUrlServiceAndroid, url, currentKeyword);
    }

    @NativeMethods
    public interface Natives {
        void load(long nativeTemplateUrlServiceAndroid);

        boolean isLoaded(long nativeTemplateUrlServiceAndroid);

        void setUserSelectedDefaultSearchProvider(
                long nativeTemplateUrlServiceAndroid,
                @JniType("std::u16string") String selectedKeyword,
                int choiceLocation);

        boolean removeSearchEngine(
                long nativeTemplateUrlServiceAndroid, @JniType("std::u16string") String keyword);

        boolean addSearchEngine(
                long nativeTemplateUrlServiceAndroid,
                @JniType("std::u16string") String shortName,
                @JniType("std::u16string") String keyword,
                @JniType("std::string") String searchUrl);

        boolean editSearchEngine(
                long nativeTemplateUrlServiceAndroid,
                @JniType("std::u16string") String keyword,
                @JniType("std::u16string") String shortName,
                @JniType("std::u16string") String newKeyword,
                @JniType("std::string") String searchUrl);

        boolean isSearchEngineNameValid(
                long nativeTemplateUrlServiceAndroid, @JniType("std::u16string") String name);

        boolean isSearchEngineKeywordValidToAdd(
                long nativeTemplateUrlServiceAndroid, @JniType("std::u16string") String newKeyword);

        boolean isSearchEngineKeywordValidToEdit(
                long nativeTemplateUrlServiceAndroid,
                @JniType("std::u16string") String newKeyword,
                @JniType("std::u16string") String currentKeyword);

        boolean isSearchEngineUrlValidToAdd(
                long nativeTemplateUrlServiceAndroid, @JniType("std::string") String url);

        boolean isSearchEngineUrlValidToEdit(
                long nativeTemplateUrlServiceAndroid,
                @JniType("std::string") String url,
                @JniType("std::u16string") String currentKeyword);

        boolean isDefaultSearchManaged(long nativeTemplateUrlServiceAndroid);

        boolean isSearchResultsPageFromDefaultSearchProvider(
                long nativeTemplateUrlServiceAndroid, @JniType("GURL") GURL url);

        boolean isSearchByImageAvailable(long nativeTemplateUrlServiceAndroid);

        boolean doesDefaultSearchEngineHaveLogo(long nativeTemplateUrlServiceAndroid);

        boolean isDefaultSearchEngineGoogle(long nativeTemplateUrlServiceAndroid);

        @JniType("std::string")
        String getUrlForSearchQuery(
                long nativeTemplateUrlServiceAndroid,
                @JniType("std::u16string") String query,
                @JniType("std::vector<std::string>") @Nullable List<String> searchParams);

        @JniType("std::u16string")
        String getSearchQueryForUrl(
                long nativeTemplateUrlServiceAndroid, @JniType("GURL") GURL url);

        @JniType("GURL")
        GURL getUrlForVoiceSearchQuery(
                long nativeTemplateUrlServiceAndroid, @JniType("std::u16string") String query);

        GURL getComposeplateUrl(long nativeTemplateUrlServiceAndroid, TemplateUrlService caller);

        @JniType("GURL")
        GURL expandUrlTemplate(
                long nativeTemplateUrlServiceAndroid,
                @JniType("std::string") String urlTemplate,
                @JniType("std::u16string") String query);

        @JniType("GURL")
        GURL getUrlForContextualSearchQuery(
                long nativeTemplateUrlServiceAndroid,
                @JniType("std::u16string") @Nullable String query,
                @JniType("std::string") @Nullable String alternateTerm,
                boolean shouldPrefetch,
                @JniType("std::string") String protocolVersion);

        TemplateUrl getTemplateUrlForKeyword(
                long nativeTemplateUrlServiceAndroid, @JniType("std::u16string") String keyword);

        @JniType("std::string")
        String getSearchEngineUrlFromTemplateUrl(
                long nativeTemplateUrlServiceAndroid, @JniType("std::u16string") String keyword);

        int getSearchEngineTypeFromTemplateUrl(
                long nativeTemplateUrlServiceAndroid, @JniType("std::u16string") String keyword);

        @JniType("std::u16string")
        String getFullNameFromTemplateUrl(
                long nativeTemplateUrlServiceAndroid, @JniType("std::u16string") String keyword);

        @JniType("std::u16string")
        String addSearchEngineForTesting(
                long nativeTemplateUrlServiceAndroid,
                @JniType("std::u16string") String keyword,
                int offset);

        boolean setPlayAPISearchEngine(
                long nativeTemplateUrlServiceAndroid,
                @JniType("std::u16string") String name,
                @JniType("std::u16string") String keyword,
                @JniType("std::string") String searchUrl,
                @JniType("std::string") @Nullable String suggestUrl,
                @JniType("std::string") @Nullable String faviconUrl,
                @JniType("std::string") @Nullable String newTabUrl,
                @JniType("std::string") @Nullable String imageUrl,
                @JniType("std::string") @Nullable String imageUrlPostParams,
                @JniType("std::optional<int>") @Nullable Integer prepopulatedId);

        void getTemplateUrls(long nativeTemplateUrlServiceAndroid, List<TemplateUrl> templateUrls);

        JniUniquePtr<SearchEngineSettingsDataProvider.NativeSearchEngineSettingsDataProvider>
                createSettingsDataProvider(long nativeTemplateUrlServiceAndroid);

        TemplateUrl getDefaultSearchEngine(long nativeTemplateUrlServiceAndroid);

        @JniType("std::u16string")
        String getDisplayUrl(long nativeTemplateUrlServiceAndroid, long templateUrlPtr);

        @JniType("std::vector<std::string>")
        String[] getImageUrlAndPostContent(long nativeTemplateUrlServiceAndroid);

        void activateSearchEngine(
                long nativeTemplateUrlServiceAndroid, @JniType("std::u16string") String keyword);

        void deactivateSearchEngine(
                long nativeTemplateUrlServiceAndroid, @JniType("std::u16string") String keyword);
    }
}
