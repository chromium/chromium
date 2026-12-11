// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.search_engines.settings.common;

import android.content.Context;
import android.graphics.Bitmap;

import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.AimEligibilityServiceFactory;
import org.chromium.chrome.browser.search_engines.R;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.search_engines.settings.SearchEngineIconUtils;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.search_engines.SearchEngineAssets;
import org.chromium.components.search_engines.SearchEngineAssets.SearchEngineIcon;
import org.chromium.components.search_engines.SearchEngineSettingsDataProvider;
import org.chromium.components.search_engines.StarterPackId;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.listmenu.ListMenuDelegate;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * A base mediator for Site Search settings pages. Handles standard actions such as observing {@link
 * TemplateUrlService}, cleaning up resources, and generating list items with favicons.
 */
@NullMarked
public abstract class BaseSiteSearchMediator
        implements TemplateUrlService.TemplateUrlServiceObserver {
    protected final Context mContext;
    protected final ModelList mModelList;
    protected final Profile mProfile;
    protected final TemplateUrlService mTemplateUrlService;
    protected final SearchEngineAssets mSearchEngineAssets;
    protected final LargeIconBridge mLargeIconBridge;
    protected final int mFaviconSize;
    protected final Map<GURL, Bitmap> mIconCache = new HashMap<>();
    protected final SearchEngineSettingsDataProvider mSettingsDataProvider;
    private boolean mIsDestroyed;

    /**
     * Constructs the base mediator and initializes core dependencies.
     *
     * @param context The current context.
     * @param modelList The modelList representing the UI list to be populated.
     * @param profile The current user profile.
     * @param settingsDataProvider The provider supplying the search engine lists. Owned by the
     *     settings fragment and shared by all of its sections, so this mediator must not close it.
     */
    public BaseSiteSearchMediator(
            Context context,
            ModelList modelList,
            Profile profile,
            SearchEngineSettingsDataProvider settingsDataProvider) {
        mContext = context;
        mModelList = modelList;
        mProfile = profile;
        mTemplateUrlService = TemplateUrlServiceFactory.getForProfile(profile);
        mSettingsDataProvider = settingsDataProvider;
        mSearchEngineAssets =
                new SearchEngineAssets(
                        SearchEngineIconUtils.createFaviconFetcher(profile),
                        /* useStarterPackVectorIcons= */ false);
        mLargeIconBridge = new LargeIconBridge(profile);
        mFaviconSize =
                context.getResources().getDimensionPixelSize(R.dimen.search_engine_favicon_size);
    }

    /**
     * Initializes the mediator by adding itself as an observer and populating the list. This should
     * be called during the mediator's initialization. We do not call this in the constructor
     * because subclasses may need to initialize their own fields first.
     */
    public void initializeTemplateUrlService() {
        mTemplateUrlService.addObserver(this);
        mTemplateUrlService.runWhenLoaded(
                () -> {
                    refreshList();
                    updatePositions(mModelList);
                });
    }

    /** Cleans up native resources and observers. Must be called when the UI is destroyed. */
    public void destroy() {
        mIsDestroyed = true;
        mTemplateUrlService.removeObserver(this);
        mSearchEngineAssets.destroy();
        mLargeIconBridge.destroy();
        // mSettingsDataProvider is owned and closed by the settings fragment.
    }

    @Override
    public void onTemplateURLServiceChanged() {
        refreshList();
        updatePositions(mModelList);
    }

    /**
     * Creates a standard ListItem for a given search engine. Binds the site name, shortcut,
     * generated menu, and a default/fetched favicon. Note that the caller is responsible to handle
     * the menu delegate.
     *
     * @param url The TemplateUrl representing the search engine.
     * @return A ListItem ready to be added to the ModelList.
     */
    protected ListItem createListItem(TemplateUrl url) {
        PropertyModel model =
                new PropertyModel.Builder(SiteSearchProperties.ALL_KEYS)
                        .with(SiteSearchProperties.SITE_NAME, url.getShortName())
                        .with(SiteSearchProperties.SITE_SHORTCUT, url.getKeyword())
                        .with(SiteSearchProperties.MENU_DELEGATE, createMenuDelegate(url))
                        .with(
                                SiteSearchProperties.ICON,
                                SearchEngineAssets.getSettingsDefaultFavicon())
                        .build();

        fetchFavicon(url, model);
        return new ListItem(SiteSearchProperties.ViewType.SEARCH_ENGINE, model);
    }

    /**
     * Fetches the favicon for the search engine asynchronously and updates the PropertyModel.
     *
     * @param templateUrl The TemplateUrl representing the search engine.
     * @param model The PropertyModel to update once the favicon is fetched.
     */
    protected void fetchFavicon(TemplateUrl templateUrl, PropertyModel model) {
        // Read the origin synchronously so the deferred callback never touches TemplateUrl.
        GURL pageUrl = new GURL(templateUrl.getURL()).getOrigin();
        mSearchEngineAssets.retrieveFavicon(
                mTemplateUrlService,
                templateUrl,
                mFaviconSize,
                icon -> {
                    if (mIsDestroyed) return;
                    if (icon != null) {
                        model.set(SiteSearchProperties.ICON, icon);
                        return;
                    }
                    fetchFallbackIconFromGoogleServer(pageUrl, model);
                });
    }

    private void fetchFallbackIconFromGoogleServer(GURL pageUrl, PropertyModel model) {
        if (GURL.isEmptyOrInvalid(pageUrl)) return;
        Bitmap cachedBitmap = mIconCache.get(pageUrl);
        if (cachedBitmap != null) {
            model.set(SiteSearchProperties.ICON, SearchEngineIcon.fromBitmap(cachedBitmap));
            return;
        }
        SearchEngineIconUtils.fetchIconFromGoogleServer(
                mContext,
                pageUrl,
                mLargeIconBridge,
                mIconCache,
                bitmap -> {
                    if (!mIsDestroyed) {
                        model.set(SiteSearchProperties.ICON, SearchEngineIcon.fromBitmap(bitmap));
                    }
                });
    }

    /**
     * Updates the POSITION property for all items in the ModelList. Call whenever the list content
     * changes, e.g. template urls refreshed, list expanded, etc.
     *
     * @param modelList The ModelList to update.
     */
    @VisibleForTesting
    void updatePositions(ModelList modelList) {
        int size = modelList.size();
        if (size == 0) {
            return;
        }

        if (size == 1) {
            mModelList
                    .get(0)
                    .model
                    .set(SiteSearchProperties.POSITION, SiteSearchProperties.ItemPosition.SINGLE);
            return;
        }

        for (int i = 0; i < size; i++) {
            PropertyModel model = modelList.get(i).model;
            int position;
            if (i == 0) {
                position = SiteSearchProperties.ItemPosition.TOP;
            } else if (i == size - 1) {
                position = SiteSearchProperties.ItemPosition.BOTTOM;
            } else {
                position = SiteSearchProperties.ItemPosition.MIDDLE;
            }
            model.set(SiteSearchProperties.POSITION, position);
        }
    }

    /**
     * Called when the list needs to be repopulated (e.g., on initialization or data change).
     * Subclasses must implement this to clear the {@link ModelList} and add the relevant items.
     */
    protected abstract void refreshList();

    /**
     * Creates the popup menu delegate for a specific search engine item.
     *
     * <p>{@code url} is only valid for the duration of this call. It refers to a native object that
     * the {@link TemplateUrlService} may delete at any later point, whereas the returned delegate,
     * the menu it builds and the menu's click handlers run at times chosen by the user and can
     * outlive the list item they were created for. Implementations must therefore read everything
     * they need from {@code url} right away and must not capture it.
     *
     * @param url The TemplateUrl the menu actions will apply to.
     * @return A ListMenuDelegate to handle menu interactions, or null if no menu is needed.
     */
    protected abstract @Nullable ListMenuDelegate createMenuDelegate(TemplateUrl url);

    /**
     * Filters the list of search engines to exclude disabled starter pack engines.
     *
     * <p>TODO(crbug.com/512766345): Remove duplication with native
     * SearchEngineSettingsDataProvider::GetDisabledStarterPackIdsForAndroid.
     *
     * @param urls The original list of TemplateUrls.
     * @return The filtered list of TemplateUrls.
     */
    protected List<TemplateUrl> filterTemplateUrls(List<TemplateUrl> urls) {
        boolean aimEnabled = AimEligibilityServiceFactory.isAimStarterPackEnabled(mProfile);
        boolean geminiEnabled =
                OmniboxFeatures.sStarterPackExpansion.isEnabled()
                        && UserPrefs.get(mProfile).getInteger(Pref.GEMINI_SETTINGS) == 0;

        List<TemplateUrl> filtered = new ArrayList<>();
        for (TemplateUrl url : urls) {
            int starterPackId = url.getStarterPackId();
            if (starterPackId == StarterPackId.AI_MODE && !aimEnabled) {
                continue;
            }
            if (starterPackId == StarterPackId.GEMINI && !geminiEnabled) {
                continue;
            }
            filtered.add(url);
        }
        return filtered;
    }
}
