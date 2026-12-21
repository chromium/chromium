// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.partnercustomizations;

import android.content.Context;
import android.content.pm.ApplicationInfo;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;

import org.chromium.base.CommandLine;
import org.chromium.base.ContextUtils;
import org.chromium.base.LocaleUtils;
import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.ThreadUtils;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.base.version_info.VersionInfo;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.url_formatter.UrlFormatter;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;
import java.util.Objects;
import java.util.function.Supplier;

/** Reads and caches partner browser customizations information if it exists. */
@NullMarked
public class PartnerBrowserCustomizations {
    private static final String TAG = "PartnerCustomize";

    /** Default timeout in ms for reading PartnerBrowserCustomizations provider. */
    private static final int DEFAULT_TIMEOUT_MS = 10_000;

    private static final int HOMEPAGE_URL_MAX_LENGTH = 1000;
    private static final String LOCALE_US = "US";
    // Private homepage structure.
    @VisibleForTesting static final String PARTNER_HOMEPAGE_PATH = "homepage";

    @VisibleForTesting
    static final String PARTNER_DISABLE_BOOKMARKS_EDITING_PATH = "disablebookmarksediting";

    @VisibleForTesting
    static final String PARTNER_DISABLE_INCOGNITO_MODE_PATH = "disableincognitomode";

    private static volatile @Nullable PartnerBrowserCustomizations sInstance;

    private volatile @Nullable GURL mHomepage;
    private volatile boolean mIncognitoModeDisabled;
    private volatile boolean mBookmarksEditingDisabled;
    private @Nullable Boolean mIsInitialized;

    /**
     * The {@link PartnerCustomizationsUma} created in {@link #initializeAsync}.
     * Will be {@code null} if {@link PartnerBrowserCustomizations#initializeAsync} hasn't been
     * called at all.
     */
    private @Nullable PartnerCustomizationsUma mPartnerCustomizationsUma;

    private final List<Runnable> mInitializeAsyncCallbacks;
    private @Nullable ObserverList<PartnerHomepageListener> mListeners;

    /** Provider of partner customizations. */
    public interface Provider extends CustomizationProviderDelegate {}

    /** Partner customizations provided by ContentProvider package. */
    public static class ProviderPackage implements Provider {
        CustomizationProviderDelegate mDelegate;

        public ProviderPackage() {
            CustomizationProviderDelegate delegate =
                    ServiceLoaderUtil.maybeCreate(CustomizationProviderDelegate.class);
            if (delegate == null) {
                delegate = new CustomizationProviderDelegateUpstreamImpl();
            }
            mDelegate = delegate;
        }

        @Override
        public @Nullable String getHomepage() {
            return mDelegate.getHomepage();
        }

        @Override
        public boolean isIncognitoModeDisabled() {
            return mDelegate.isIncognitoModeDisabled();
        }

        @Override
        public boolean isBookmarksEditingDisabled() {
            return mDelegate.isBookmarksEditingDisabled();
        }
    }

    /** Interface that listen to homepage URI updates from provider packages. */
    public interface PartnerHomepageListener {
        /**
         * Will be called if homepage have any update after {@link #initializeAsync(Context, long)}.
         */
        void onHomepageUpdate();
    }

    private PartnerBrowserCustomizations() {
        mInitializeAsyncCallbacks = new ArrayList<>();
    }

    /**
     * @return singleton instance of {@link PartnerBrowserCustomizations}.
     */
    public static PartnerBrowserCustomizations getInstance() {
        if (sInstance == null) {
            sInstance = new PartnerBrowserCustomizations();
        }
        return sInstance;
    }

    /**
     * Returns whether the partner homepage is disabled for {@code profileToken}, i.e.
     * DisablePartnerHomepageAndroid is enabled, the country is impacted and the bottom bar is not
     * enabled.
     */
    public static boolean isPartnerHomepageDisabled(ProfileToken profileToken) {
        return ChromeFeatureList.sDisablePartnerHomepageAndroid.isEnabled()
                && isCountryImpacted(
                        ChromeFeatureList.sDisablePartnerHomepageAndroidApplyToAllCountries
                                .getValue())
                && !BottomBarConfigUtils.isBottomBarEnabled(
                        ContextUtils.getApplicationContext(), profileToken);
    }

    /** Returns true if all countries are impacted, or the default country code is impacted. */
    public static boolean isCountryImpacted(boolean applyToAllCountries) {
        return applyToAllCountries || LocaleUtils.getDefaultCountryCode().equals(LOCALE_US);
    }

    /**
     * @return True if the partner homepage content provider exists and enabled for {@code
     *     profileToken}. Note that The data this method reads is not initialized until the
     *     asynchronous initialization of this class has been completed.
     */
    public boolean isHomepageProviderAvailableAndEnabled(ProfileToken profileToken) {
        // Pretend this capability is not available if the partner homepage is disabled.
        if (isPartnerHomepageDisabled(profileToken)) {
            return false;
        }
        GURL homepageUrl = getHomePageUrl();
        return homepageUrl != null && !homepageUrl.isEmpty();
    }

    /**
     * {@link #isHomepageProviderAvailableAndEnabled(ProfileToken)} but for zero tabs state
     * decisions.
     */
    public boolean isHomepageProviderAvailableAndEnabledForZeroTabs(ProfileToken profileToken) {
        // Pretend this capability is not available if the partner homepage is disabled for zero
        // tabs.
        if (isPartnerHomepageDisabled(profileToken)
                && ChromeFeatureList.sDisablePartnerHomepageAndroidForZeroTabs.getValue()) {
            return false;
        }
        GURL homepageUrl = getHomePageUrl();
        return homepageUrl != null && !homepageUrl.isEmpty();
    }

    /**
     * @return Whether incognito mode is disabled by the partner.
     */
    @CalledByNative
    public static boolean isIncognitoDisabled() {
        return getInstance().isIncognitoModeDisabled();
    }

    /**
     * Adds a listener that will receive updates when partner provided homepage changes.
     *
     * @param listener {@link PartnerHomepageListener} that will receive update when partner
     *     provided homepage changes.
     */
    public void addPartnerHomepageListener(PartnerHomepageListener listener) {
        ThreadUtils.assertOnUiThread();
        if (mListeners == null) {
            mListeners = new ObserverList<>();
        }
        mListeners.addObserver(listener);
    }

    /** Removes a previously added {@link PartnerHomepageListener}. */
    public void removePartnerHomepageListener(PartnerHomepageListener listener) {
        if (mListeners != null) {
            mListeners.removeObserver(listener);
        }
    }

    /**
     * @return Whether incognito mode is disabled by the partner.
     */
    public boolean isIncognitoModeDisabled() {
        return mIncognitoModeDisabled;
    }

    /**
     * @return Whether partner bookmarks editing is disabled by the partner.
     */
    public boolean isBookmarksEditingDisabled() {
        return mBookmarksEditingDisabled;
    }

    /**
     * @return True, if initialization is finished. Checking that there is no provider, or failing
     * to read provider is also considered initialization.
     */
    public boolean isInitialized() {
        return mIsInitialized != null && mIsInitialized;
    }

    /**
     * Constructs an async task that reads PartnerBrowserCustomization provider.
     *
     * @param context   The current application context.
     */
    public void initializeAsync(final Context context) {
        initializeAsync(context, DEFAULT_TIMEOUT_MS);
    }

    /**
     * Constructs an async task that reads PartnerBrowserCustomization provider.
     *
     * @param context   The current application context.
     * @param timeoutMs If initializing takes more than this time, cancels it. The unit is ms.
     */
    @VisibleForTesting
    void initializeAsync(final Context context, long timeoutMs) {
        if (mIsInitialized != null && !mIsInitialized) {
            Log.w(TAG, "Another initializeAsync is already in progress.");
            return;
        }

        final PartnerCustomizationsUma partnerCustomizationsUma = new PartnerCustomizationsUma();
        mIsInitialized = false;
        // Setup an initializing async task.
        final AsyncTask<Void> initializeAsyncTask =
                new AsyncTask<>() {
                    private boolean mHomepageUriChanged;

                    @Override
                    protected Void doInBackground() {
                        try {
                            boolean systemOrPreStable =
                                    (context.getApplicationInfo().flags
                                                            & ApplicationInfo.FLAG_SYSTEM)
                                                    == 1
                                            || !VersionInfo.isStableBuild();
                            if (!systemOrPreStable) {
                                // Only allow partner customization if this browser is a system
                                // package, or is in pre-stable channels.
                                Log.w(
                                        TAG,
                                        "Partner customization skipped: not a system package or"
                                                + " pre-stable build.");
                                return null;
                            }

                            partnerCustomizationsUma.logAsyncInitStarted();
                            if (isCancelled()) return null;

                            CustomizationProviderDelegate delegate =
                                    ServiceLoaderUtil.maybeCreate(
                                            CustomizationProviderDelegate.class);
                            if (delegate == null) {
                                delegate = new CustomizationProviderDelegateUpstreamImpl();
                            }

                            // Refresh the homepage first, as it has potential impact on the URL to
                            // use for the initial tab.
                            if (isCancelled()) return null;
                            mHomepageUriChanged = refreshHomepage(delegate);

                            if (isCancelled()) return null;
                            refreshIncognitoModeDisabled(delegate);

                            if (isCancelled()) return null;
                            refreshBookmarksEditingDisabled(delegate);
                        } catch (Exception e) {
                            Log.w(TAG, "Fetching partner customizations failed", e);
                            partnerCustomizationsUma.logAsyncInitException();
                        }
                        return null;
                    }

                    @Override
                    protected void onPostExecute(Void result) {
                        partnerCustomizationsUma.logAsyncInitCompleted();
                        onFinalized();
                    }

                    @Override
                    protected void onCancelled(@Nullable Void result) {
                        partnerCustomizationsUma.logAsyncInitCancelled();
                        onFinalized();
                    }

                    private void onFinalized() {
                        assert mIsInitialized != null;
                        assert !mIsInitialized;

                        mIsInitialized = true;
                        for (Runnable callback : mInitializeAsyncCallbacks) {
                            callback.run();
                        }
                        mInitializeAsyncCallbacks.clear();

                        if (mHomepageUriChanged && mListeners != null) {
                            for (PartnerHomepageListener listener : mListeners) {
                                listener.onHomepageUpdate();
                            }
                        }
                        partnerCustomizationsUma.logAsyncInitFinalized(mHomepageUriChanged);
                    }
                };

        initializeAsyncTask.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);

        // Cancel the initialization if it reaches timeout.
        PostTask.postDelayedTask(
                TaskTraits.UI_DEFAULT, () -> initializeAsyncTask.cancel(true), timeoutMs);
        mPartnerCustomizationsUma = partnerCustomizationsUma;
    }

    /**
     * Called when Chrome creates an initial tab. This notifies the UMA instance so it tracks how
     * much initialization progresses relative to initial Tab creation.
     *
     * @param homepageUrlCreated The URL of the initial Tab that was created or {@code null} if
     *     something other than a Homepage was used for an initial Tab.
     * @param activityLifecycleDispatcher The {@link ActivityLifecycleDispatcher} to use to wait for
     *     native initialization.
     * @param homepageCharacterizationHelper A supplier to characterize a Homepage.
     */
    public void onCreateInitialTab(
            @Nullable String homepageUrlCreated,
            ActivityLifecycleDispatcher activityLifecycleDispatcher,
            Supplier<HomepageCharacterizationHelper> homepageCharacterizationHelper) {
        if (mPartnerCustomizationsUma != null) {
            mPartnerCustomizationsUma.onCreateInitialTab(
                    isInitialized(),
                    homepageUrlCreated,
                    activityLifecycleDispatcher,
                    homepageCharacterizationHelper);
        }
    }

    @VisibleForTesting
    boolean refreshHomepage(CustomizationProviderDelegate delegate) {
        boolean retVal = false;
        try {
            String homepageUrl = delegate.getHomepage();
            GURL homepageGurl;

            // Loosely check the scheme. We call fixupUrl to handle about: schemes correctly, and
            // also to keep consistent with previous behavior, where chrome: urls were fixed up when
            // checking for NTP in isValidHomepage.
            if (homepageUrl != null
                    && (homepageUrl.startsWith(ContentUrlConstants.ABOUT_URL_SHORT_PREFIX)
                            || homepageUrl.startsWith(UrlConstants.CHROME_URL_SHORT_PREFIX))) {
                homepageGurl = UrlFormatter.fixupUrl(homepageUrl);
            } else {
                homepageGurl = new GURL(homepageUrl);
            }

            if (!isValidHomepage(homepageGurl)) {
                homepageGurl = null;
            }
            if (!Objects.equals(mHomepage, homepageGurl)) {
                retVal = true;
            }
            mHomepage = homepageGurl;
            String valueToWrite =
                    mHomepage == null ? GURL.emptyGURL().serialize() : mHomepage.serialize();
            ChromeSharedPreferences.getInstance()
                    .writeString(
                            ChromePreferenceKeys.HOMEPAGE_PARTNER_CUSTOMIZED_DEFAULT_GURL,
                            valueToWrite);
        } catch (Exception e) {
            Log.w(TAG, "Partner homepage delegate URL read failed : ", e);
        }

        return retVal;
    }

    @VisibleForTesting
    void refreshIncognitoModeDisabled(CustomizationProviderDelegate delegate) {
        try {
            mIncognitoModeDisabled = delegate.isIncognitoModeDisabled();
        } catch (Exception e) {
            Log.w(TAG, "Partner disable incognito mode read failed : ", e);
        }
    }

    @VisibleForTesting
    void refreshBookmarksEditingDisabled(CustomizationProviderDelegate delegate) {
        try {
            mBookmarksEditingDisabled = delegate.isBookmarksEditingDisabled();
        } catch (Exception e) {
            Log.w(TAG, "Partner disable bookmarks editing read failed : ", e);
        }
    }

    /**
     * Sets a callback that will be executed when the initialization is done.
     *
     * @param callback  This is called when the initialization is done.
     */
    public void setOnInitializeAsyncFinished(final Runnable callback) {
        if (isInitialized()) {
            PostTask.postTask(TaskTraits.UI_DEFAULT, callback);
        } else {
            mInitializeAsyncCallbacks.add(callback);
        }
    }

    /**
     * Sets a callback that will be executed when the initialization is done.
     *
     * @param callback This is called when the initialization is done.
     * @param timeoutMs If initializing takes more than this time since this function is called,
     * force run |callback| early. The unit is ms.
     */
    public void setOnInitializeAsyncFinished(final Runnable callback, long timeoutMs) {
        mInitializeAsyncCallbacks.add(callback);

        PostTask.postDelayedTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    if (mInitializeAsyncCallbacks.remove(callback)) {
                        if (!isInitialized()) {
                            Log.w(TAG, "mInitializeAsyncCallbacks executed as timeout expired.");
                        }
                        callback.run();
                    }
                },
                isInitialized() ? 0 : timeoutMs);
    }

    public static void destroy() {
        getInstance().destroyInternal();
        sInstance = null;
    }

    private void destroyInternal() {
        mInitializeAsyncCallbacks.clear();
        mPartnerCustomizationsUma = null;
        if (mListeners != null) {
            mListeners.clear();
        }
    }

    /**
     * @return Home page URL from Android provider. If null, that means either there is no homepage
     * provider or provider set it to null to disable homepage.
     */
    public @Nullable GURL getHomePageUrl() {
        CommandLine commandLine = CommandLine.getInstance();
        if (commandLine.hasSwitch(ChromeSwitches.PARTNER_HOMEPAGE_FOR_TESTING)) {
            return new GURL(
                    commandLine.getSwitchValue(ChromeSwitches.PARTNER_HOMEPAGE_FOR_TESTING));
        }
        return mHomepage;
    }

    @VisibleForTesting
    static boolean isValidHomepage(GURL url) {
        if (url == null) {
            return false;
        }

        if (!url.isValid() || (!UrlUtilities.isHttpOrHttps(url) && !UrlUtilities.isNtpUrl(url))) {
            Log.w(
                    TAG,
                    "Partner homepage must be HTTP(S) or NewTabPage. " + "Got invalid URL \"%s\"",
                    url.getPossiblyInvalidSpec());
            return false;
        }
        if (url.getSpec().length() > HOMEPAGE_URL_MAX_LENGTH) {
            Log.w(TAG, "The homepage URL \"%s\" is too long.", url.getSpec());
            return false;
        }
        return true;
    }

    public static void setInstanceForTesting(PartnerBrowserCustomizations instance) {
        var oldValue = sInstance;
        sInstance = instance;
        ResettersForTesting.register(() -> sInstance = oldValue);
    }
}
