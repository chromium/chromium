// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.logo;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.doesDefaultSearchEngineHaveLogo;

import android.content.Context;
import android.graphics.ImageDecoder;
import android.graphics.drawable.AnimatedImageDrawable;
import android.graphics.drawable.Drawable;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.logo.LogoBridge.Logo;
import org.chromium.chrome.browser.logo.LogoBridge.LogoObserver;
import org.chromium.chrome.browser.logo.LogoCoordinator.VisibilityObserver;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.components.image_fetcher.ImageDataFetchResult;
import org.chromium.components.image_fetcher.ImageFetcher;
import org.chromium.components.image_fetcher.ImageFetcherConfig;
import org.chromium.components.image_fetcher.ImageFetcherFactory;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.search_engines.TemplateUrlService.TemplateUrlServiceObserver;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.net.NetworkTrafficAnnotationTag;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.util.ColorUtils;

import java.io.IOException;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.nio.ByteBuffer;

/** Mediator used to fetch and load logo image for Start surface and NTP. */
@NullMarked
public class LogoMediator implements TemplateUrlServiceObserver {
    @VisibleForTesting
    static final NetworkTrafficAnnotationTag TRAFFIC_ANNOTATION =
            NetworkTrafficAnnotationTag.createComplete(
                    "ntp_animated_logo_android",
                    """
                    semantics {
                        sender: "Animated search logo"
                        description:
                            "Downloads the animation for the search-provider logo displayed "
                            "on Android."
                        trigger:
                            "The user clicks a logo with an animation URL, and the animation "
                            "is not cached."
                        data: "The animation URL provided by the search provider."
                        destination: OTHER
                        destination_other:
                            "The animation server specified by the current search provider."
                        user_data { type: NONE }
                        internal { contacts { owners: "chrome/browser/ui/android/logo/OWNERS" } }
                        last_reviewed: "2026-11-17"
                    }
                    policy {
                        cookies_allowed: NO
                        setting:
                            "The user can avoid playing the animation or choose another "
                            "search engine in Chrome settings."
                        chrome_policy { DefaultSearchProviderEnabled { DefaultSearchProviderEnabled: false } }
                    }
                    """);

    // UMA enum constants. CTA means the "click-to-action" icon.
    private static final String LOGO_SHOWN_UMA_NAME = "NewTabPage.LogoShown";
    private static final String LOGO_SHOWN_FROM_CACHE_UMA_NAME = "NewTabPage.LogoShown.FromCache";
    private static final String LOGO_SHOWN_FRESH_UMA_NAME = "NewTabPage.LogoShown.Fresh";

    private static final String TAG = "Logo";

    // This enum must match the numbering for NewTabPageLogoShown in enums.xml and
    // LogoImpressionType in ntp_user_data_logger.h, which records the same histograms
    // from the Android WebUI NTP and must therefore use an identical bucket layout.
    // LINT.IfChange(LogoShownId)
    @IntDef({
        LogoShownId.STATIC_LOGO_SHOWN,
        LogoShownId.CTA_IMAGE_SHOWN,
        LogoShownId.ANIMATED_LOGO_SHOWN,
        LogoShownId.LOGO_SHOWN_COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface LogoShownId {
        int STATIC_LOGO_SHOWN = 0;
        int CTA_IMAGE_SHOWN = 1;
        int ANIMATED_LOGO_SHOWN = 2;
        int LOGO_SHOWN_COUNT = 3;
    }

    // LINT.ThenChange(//chrome/browser/ui/search/ntp_user_data_logger.h:LogoImpressionType,
    // //tools/metrics/histograms/metadata/new_tab_page/enums.xml:NewTabPageLogoShown)

    private static final String LOGO_SHOWN_TIME_UMA_NAME = "NewTabPage.LogoShownTime2";

    private static final String LOGO_CLICK_UMA_NAME = "NewTabPage.LogoClick";

    @IntDef({
        LogoClickId.STATIC_LOGO_CLICKED,
        LogoClickId.CTA_IMAGE_CLICKED,
        LogoClickId.ANIMATED_LOGO_CLICKED
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface LogoClickId {
        int STATIC_LOGO_CLICKED = 0;
        int CTA_IMAGE_CLICKED = 1;
        int ANIMATED_LOGO_CLICKED = 2;
    }

    private final boolean mIsNightMode;
    private final PropertyModel mLogoModel;
    private @Nullable Profile mProfile;
    private @Nullable LogoBridge mLogoBridge;
    private @Nullable ImageFetcher mImageFetcher;
    private final Callback<LoadUrlParams> mLogoClickedCallback;
    private boolean mHasLogoLoadedForCurrentSearchEngine;
    private final LogoCoordinator.@Nullable VisibilityObserver mVisibilityObserver;
    private @Nullable Drawable mDefaultGoogleLogoDrawable;
    private boolean mShouldShowLogo;
    private boolean mIsDefaultSearchEngineGoogle;
    private boolean mIsLoadPending;
    private boolean mIsDestroyed;
    private @Nullable String mOnLogoClickUrl;
    private @Nullable String mAnimatedLogoUrl;
    private boolean mShouldRecordLoadTime = true;
    private @Nullable String mSearchEngineKeyword;
    private @Nullable String mRecordedImpressionUrl;

    private final ObserverList<LogoCoordinator.VisibilityObserver> mVisibilityObservers =
            new ObserverList<>();

    /**
     * Creates a LogoMediator object.
     *
     * @param context Used to check night mode.
     * @param logoClickedCallback Supplies the StartSurface's parent tab.
     * @param logoModel The model that is required to build the logo on start surface or ntp.
     * @param onLogoAvailableCallback The callback for when logo is available.
     * @param visibilityObserver Observer object monitoring logo visibility.
     * @param defaultGoogleLogoDrawable The google logo drawable shared across all NTPs when Google
     *     is the default search engine.
     */
    LogoMediator(
            Context context,
            Callback<LoadUrlParams> logoClickedCallback,
            PropertyModel logoModel,
            Callback<Logo> onLogoAvailableCallback,
            @Nullable VisibilityObserver visibilityObserver,
            @Nullable Drawable defaultGoogleLogoDrawable) {
        mIsNightMode = ColorUtils.inNightMode(context);
        mLogoModel = logoModel;
        mLogoClickedCallback = logoClickedCallback;
        mVisibilityObserver = visibilityObserver;
        if (mVisibilityObserver != null) {
            mVisibilityObservers.addObserver(mVisibilityObserver);
        }
        mDefaultGoogleLogoDrawable = defaultGoogleLogoDrawable;
        mLogoModel.set(LogoProperties.LOGO_AVAILABLE_CALLBACK, onLogoAvailableCallback);
    }

    /**
     * Initialize the mediator with the components that had native initialization dependencies, i.e.
     * Profile..
     *
     * @param profile The Profile associated with this Logo component.
     */
    void initWithNative(Profile profile) {
        if (mProfile != null) {
            assert false : "Attempting to initialize LogoMediator twice";
            return;
        }

        mProfile = profile;

        TemplateUrlService templateUrlService = TemplateUrlServiceFactory.getForProfile(mProfile);
        mIsDefaultSearchEngineGoogle = templateUrlService.isDefaultSearchEngineGoogle();
        TemplateUrl templateUrl = templateUrlService.getDefaultSearchEngineTemplateUrl();
        if (templateUrl != null) {
            mSearchEngineKeyword = templateUrl.getKeyword();
        }

        updateVisibility();

        if (mShouldShowLogo) {
            showSearchProviderInitialView();
            if (mIsLoadPending) loadSearchProviderLogo(/* animationEnabled= */ false);
        }

        templateUrlService.addObserver(this);
    }

    /** Update the logo based on default search engine changes. */
    @Override
    public void onTemplateURLServiceChanged() {
        TemplateUrlService templateUrlService =
                TemplateUrlServiceFactory.getForProfile(assumeNonNull(mProfile));
        TemplateUrl defaultSearchEngineTemplateUrl =
                mProfile == null ? null : templateUrlService.getDefaultSearchEngineTemplateUrl();
        mIsDefaultSearchEngineGoogle = templateUrlService.isDefaultSearchEngineGoogle();

        if (defaultSearchEngineTemplateUrl != null) {
            String currentSearchEngineKeyword = defaultSearchEngineTemplateUrl.getKeyword();
            if (mSearchEngineKeyword != null
                    && mSearchEngineKeyword.equals(currentSearchEngineKeyword)) {
                return;
            }
            mSearchEngineKeyword = currentSearchEngineKeyword;
        }

        mHasLogoLoadedForCurrentSearchEngine = false;
        loadSearchProviderLogoWithAnimation();
    }

    /** Force to load the search provider logo with animation enabled. */
    void loadSearchProviderLogoWithAnimation() {
        updateVisibility(/* animationEnabled= */ true);
    }

    /**
     * Loads the search provider logo.
     *
     * @param animationEnabled Whether to enable the fade in animation.
     */
    void updateVisibility(boolean animationEnabled) {
        updateVisibility();

        if (mShouldShowLogo) {
            if (mProfile != null) {
                loadSearchProviderLogo(animationEnabled);
            } else {
                mIsLoadPending = true;
            }
        }
    }

    /** Cleans up any code as necessary. */
    void destroy() {
        if (mIsDestroyed) return;

        mIsDestroyed = true;
        cleanUp();

        if (mProfile != null) {
            TemplateUrlServiceFactory.getForProfile(mProfile).removeObserver(this);
        }

        if (mVisibilityObserver != null) {
            mVisibilityObservers.removeObserver(mVisibilityObserver);
        }
    }

    private void cleanUp() {
        if (mLogoBridge != null) {
            mLogoBridge.destroy();
            mLogoBridge = null;
        }
        if (mImageFetcher != null) {
            mImageFetcher.destroy();
            mImageFetcher = null;
        }
    }

    /** Returns whether LogoView is visible.*/
    boolean isLogoVisible() {
        return mShouldShowLogo && mLogoModel.get(LogoProperties.VISIBILITY);
    }

    /** Returns whether the default Google Logo is shown. */
    boolean isDefaultGoogleLogoShown() {
        return mIsDefaultSearchEngineGoogle
                && mShouldShowLogo
                && mLogoModel.get(LogoProperties.VISIBILITY)
                && mLogoModel.get(LogoProperties.LOGO) == null;
    }

    /**
     * Load the search provider logo on Start surface.
     *
     * @param animationEnabled Whether to enable the fade in animation.
     */
    private void loadSearchProviderLogo(boolean animationEnabled) {
        // If logo is already updated for the current search provider, or profile is null or off the
        // record, don't bother loading the logo image.
        if (mHasLogoLoadedForCurrentSearchEngine || mProfile == null || !mShouldShowLogo) return;

        if (mLogoBridge == null) {
            mLogoBridge = new LogoBridge(mProfile);
        }

        @Nullable Logo cachedDoodle =
                DoodleCache.getForProfile(mProfile).getCachedDoodle(mSearchEngineKeyword);
        boolean isCacheHit = cachedDoodle != null;

        mHasLogoLoadedForCurrentSearchEngine = true;
        // Disable animation if it's a cache hit.
        mLogoModel.set(LogoProperties.ANIMATION_ENABLED, animationEnabled && !isCacheHit);

        if (isCacheHit) {
            mOnLogoClickUrl = assumeNonNull(cachedDoodle).onClickUrl;
            mAnimatedLogoUrl = getAnimatedLogoUrl(cachedDoodle);
            updateModelWithLogo(cachedDoodle);
            int logoType =
                    mAnimatedLogoUrl == null
                            ? LogoShownId.STATIC_LOGO_SHOWN
                            : LogoShownId.CTA_IMAGE_SHOWN;
            RecordHistogram.recordEnumeratedHistogram(
                    LOGO_SHOWN_UMA_NAME, logoType, LogoShownId.LOGO_SHOWN_COUNT);
            RecordHistogram.recordEnumeratedHistogram(
                    LOGO_SHOWN_FROM_CACHE_UMA_NAME, logoType, LogoShownId.LOGO_SHOWN_COUNT);

            recordImpression(cachedDoodle);
            return;
        }

        showSearchProviderInitialView();

        getSearchProviderLogo(
                new LogoBridge.LogoObserver() {
                    @Override
                    public void onLogoAvailable(LogoBridge.Logo logo, boolean fromCache) {
                        if (logo == null) {
                            // When internet is disconnected, logo given by the LogoService is
                            // null.
                            NtpCustomizationConfigManager.getInstance()
                                    .setDefaultSearchEngineLogoBitmap(null);

                            if (fromCache) {
                                // There is no cached logo. Wait until we know whether there's a
                                // fresh one before making any further decisions.
                                return;
                            }

                            mLogoModel.set(
                                    LogoProperties.DEFAULT_GOOGLE_LOGO_DRAWABLE,
                                    getDefaultGoogleLogoDrawable());
                        }
                        updateModelWithLogo(logo);
                        DoodleCache.getForProfile(assumeNonNull(mProfile))
                                .updateCachedDoodle(logo, mSearchEngineKeyword);
                    }
                });
    }

    /**
     * Updates the model with the provided logo and sets the click handler.
     *
     * @param logo The logo to set in the model.
     */
    private void updateModelWithLogo(@Nullable Logo logo) {
        mLogoModel.set(LogoProperties.LOGO_CLICK_HANDLER, LogoMediator.this::onLogoClicked);
        mLogoModel.set(LogoProperties.IS_NIGHT_MODE, mIsNightMode);
        mLogoModel.set(LogoProperties.LOGO, logo);
    }

    private void showSearchProviderInitialView() {
        mLogoModel.set(LogoProperties.DEFAULT_GOOGLE_LOGO_DRAWABLE, getDefaultGoogleLogoDrawable());
        mLogoModel.set(LogoProperties.LOGO, null);
        mLogoModel.set(LogoProperties.SHOW_SEARCH_PROVIDER_INITIAL_VIEW, true);
    }

    private void updateVisibility() {
        mShouldShowLogo = doesDefaultSearchEngineHaveLogo(mProfile);
        mLogoModel.set(LogoProperties.VISIBILITY, mShouldShowLogo);
        for (LogoCoordinator.VisibilityObserver observer : mVisibilityObservers) {
            observer.onLogoVisibilityChanged();
        }
    }

    /**
     * Get the default Google logo drawable if available.
     *
     * @return The default Google logo drawable.
     */
    @VisibleForTesting
    @Nullable Drawable getDefaultGoogleLogoDrawable() {
        if (mProfile == null
                || !TemplateUrlServiceFactory.getForProfile(mProfile)
                        .isDefaultSearchEngineGoogle()) {
            return null;
        }

        return mDefaultGoogleLogoDrawable;
    }

    /**
     * Updates the drawable of the LogoView and show it.
     *
     * @param drawable The updated drawable for default Google logo.
     */
    void updateDefaultGoogleLogo(Drawable drawable) {
        assert mLogoModel.get(LogoProperties.LOGO) == null;

        mDefaultGoogleLogoDrawable = drawable;
        mLogoModel.set(LogoProperties.DEFAULT_GOOGLE_LOGO_DRAWABLE, mDefaultGoogleLogoDrawable);
        mLogoModel.set(LogoProperties.SHOW_DEFAULT_GOOGLE_LOGO, true);
    }

    public void onLogoClicked(boolean isAnimatedLogoShowing) {
        if (mIsDestroyed) return;

        if (!isAnimatedLogoShowing && mAnimatedLogoUrl != null) {
            RecordHistogram.recordSparseHistogram(
                    LOGO_CLICK_UMA_NAME, LogoClickId.CTA_IMAGE_CLICKED);
            mLogoModel.set(LogoProperties.SHOW_LOADING_VIEW, true);

            fetchAnimatedLogo();
        } else if (mOnLogoClickUrl != null) {
            RecordHistogram.recordSparseHistogram(
                    LOGO_CLICK_UMA_NAME,
                    isAnimatedLogoShowing
                            ? LogoClickId.ANIMATED_LOGO_CLICKED
                            : LogoClickId.STATIC_LOGO_CLICKED);
            mLogoClickedCallback.onResult(new LoadUrlParams(mOnLogoClickUrl, PageTransition.LINK));
        }
    }

    private void fetchAnimatedLogo() {
        if (mAnimatedLogoUrl == null) return;

        if (mImageFetcher == null) {
            mImageFetcher =
                    ImageFetcherFactory.createImageFetcher(
                            ImageFetcherConfig.DISK_CACHE_ONLY,
                            assumeNonNull(mProfile).getProfileKey());
        }

        mImageFetcher.fetchGif(
                ImageFetcher.Params.createFromTrustedSource(
                        mAnimatedLogoUrl,
                        ImageFetcher.NTP_ANIMATED_LOGO_UMA_CLIENT_NAME,
                        TRAFFIC_ANNOTATION),
                (ImageDataFetchResult animatedLogoImageFetchResult) -> {
                    if (mLogoBridge == null || animatedLogoImageFetchResult.imageData == null) {
                        return;
                    }

                    new AsyncTask<@Nullable AnimatedImageDrawable>() {
                        @Override
                        protected @Nullable AnimatedImageDrawable doInBackground() {
                            try {
                                Drawable drawable =
                                        ImageDecoder.decodeDrawable(
                                                ImageDecoder.createSource(
                                                        ByteBuffer.wrap(
                                                                animatedLogoImageFetchResult
                                                                        .imageData)));
                                if (!(drawable instanceof AnimatedImageDrawable)) {
                                    Log.e(TAG, "Drawable is not animated.", drawable);
                                    return null;
                                }
                                return (AnimatedImageDrawable) drawable;
                            } catch (IOException ex) {
                                Log.e(TAG, "Failed to parse logo", ex);
                                return null;
                            }
                        }

                        @Override
                        protected void onPostExecute(@Nullable AnimatedImageDrawable result) {
                            if (result == null) return;
                            mLogoModel.set(LogoProperties.ANIMATED_LOGO, result);
                        }
                    }.executeWithTaskTraits(TaskTraits.USER_VISIBLE);
                });
    }

    private void getSearchProviderLogo(final LogoObserver logoObserver) {
        assert mLogoBridge != null;

        final long loadTimeStart = System.currentTimeMillis();

        LogoObserver wrapperCallback =
                new LogoObserver() {
                    @Override
                    public void onLogoAvailable(Logo logo, boolean fromCache) {
                        if (mLogoBridge == null) return;

                        if (logo != null) {
                            int logoType =
                                    logo.animatedLogoUrl == null
                                            ? LogoShownId.STATIC_LOGO_SHOWN
                                            : LogoShownId.CTA_IMAGE_SHOWN;
                            RecordHistogram.recordEnumeratedHistogram(
                                    LOGO_SHOWN_UMA_NAME, logoType, LogoShownId.LOGO_SHOWN_COUNT);
                            if (fromCache) {
                                RecordHistogram.recordEnumeratedHistogram(
                                        LOGO_SHOWN_FROM_CACHE_UMA_NAME,
                                        logoType,
                                        LogoShownId.LOGO_SHOWN_COUNT);
                            } else {
                                RecordHistogram.recordEnumeratedHistogram(
                                        LOGO_SHOWN_FRESH_UMA_NAME,
                                        logoType,
                                        LogoShownId.LOGO_SHOWN_COUNT);
                            }
                            if (mShouldRecordLoadTime) {
                                long loadTime = System.currentTimeMillis() - loadTimeStart;
                                RecordHistogram.deprecatedRecordMediumTimesHistogram(
                                        LOGO_SHOWN_TIME_UMA_NAME, loadTime);
                                // Only record the load time once per NTP, for the first logo we
                                // got, whether that came from cache or not.
                                mShouldRecordLoadTime = false;
                            }
                        } else if (!fromCache) {
                            // If we got a fresh (i.e. not from cache) null logo, don't record any
                            // load time even if we get another update later.
                            mShouldRecordLoadTime = false;
                        }

                        mOnLogoClickUrl = logo != null ? logo.onClickUrl : null;
                        mAnimatedLogoUrl = getAnimatedLogoUrl(logo);

                        recordImpression(logo);

                        logoObserver.onLogoAvailable(logo, fromCache);
                    }
                };

        mLogoBridge.getCurrentLogo(wrapperCallback);
    }

    /**
     * Resolves the impression log URL corresponding to the current visual state of the doodle logo.
     *
     * <p>In night mode, dark mode URLs are preferred ({@code darkCtaLogUrl}, then {@code
     * darkLogUrl}). If no dark mode URLs are provided, or if in light mode, it falls back to light
     * mode URLs ({@code ctaLogUrl}, then {@code logUrl}).
     *
     * @param logo The doodle logo containing impression URLs, or null.
     * @return The impression URL string to ping, or null if unpopulated.
     */
    @VisibleForTesting
    @Nullable
    String getImpressionLogUrl(@Nullable Logo logo) {
        if (logo == null) return null;

        if (mIsNightMode) {
            if (logo.darkCtaLogUrl != null) return logo.darkCtaLogUrl;
            if (logo.darkLogUrl != null) return logo.darkLogUrl;
        }

        if (logo.ctaLogUrl != null) return logo.ctaLogUrl;
        return logo.logUrl;
    }

    /**
     * Records an impression for the given doodle logo if an impression URL is available and has not
     * already been recorded in the current session.
     *
     * <p>Deduplicates impression pings across in-memory cache hits, C++ disk cache callbacks, and
     * network fetch callbacks to ensure we record at most one impression per NTP session.
     *
     * @param logo The doodle logo struct containing impression URLs, or null.
     */
    private void recordImpression(@Nullable Logo logo) {
        if (mLogoBridge == null || logo == null) return;

        String impressionLogUrl = getImpressionLogUrl(logo);
        if (impressionLogUrl != null && !impressionLogUrl.equals(mRecordedImpressionUrl)) {
            mLogoBridge.recordImpression(
                    impressionLogUrl,
                    (targetUrlParams, interactionLogUrl) -> {
                        // TODO(crbug.com/184090721): Use click-tracking data on doodle click.
                    });
            mRecordedImpressionUrl = impressionLogUrl;
        }
    }

    private @Nullable String getAnimatedLogoUrl(@Nullable Logo logo) {
        if (logo == null) return null;

        return mIsNightMode && logo.darkAnimatedLogoUrl != null
                ? logo.darkAnimatedLogoUrl
                : logo.animatedLogoUrl;
    }

    // TODO(crbug.com/40881870): Remove the following ForTesting methods if possible.
    void setHasLogoLoadedForCurrentSearchEngineForTesting(
            boolean hasLogoLoadedForCurrentSearchEngine) {
        mHasLogoLoadedForCurrentSearchEngine = hasLogoLoadedForCurrentSearchEngine;
    }

    void setLogoBridgeForTesting(LogoBridge logoBridge) {
        mLogoBridge = logoBridge;
    }

    void setImageFetcherForTesting(ImageFetcher imageFetcher) {
        mImageFetcher = imageFetcher;
    }

    @Nullable ImageFetcher getImageFetcherForTesting() {
        return mImageFetcher;
    }

    void setAnimatedLogoUrlForTesting(String animatedLogoUrl) {
        mAnimatedLogoUrl = animatedLogoUrl;
    }

    @Nullable String getAnimatedLogoUrlForTesting() {
        return mAnimatedLogoUrl;
    }

    void setOnLogoClickUrlForTesting(String onLogoClickUrl) {
        mOnLogoClickUrl = onLogoClickUrl;
    }

    void resetSearchEngineKeywordForTesting() {
        mSearchEngineKeyword = null;
    }

    boolean getIsLoadPendingForTesting() {
        return mIsLoadPending;
    }

    public void setShouldShowLogoForTesting(boolean shouldShowLogo) {
        mShouldShowLogo = shouldShowLogo;
    }
}
