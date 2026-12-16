// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.flags;

import android.text.TextUtils;

import androidx.annotation.AnyThread;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JniType;

import org.chromium.base.FeatureMap;
import org.chromium.base.FeatureOverrides;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.firstrun.FirstRunUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatureMap;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.components.browser_ui.media.MediaFeatureList;
import org.chromium.components.browser_ui.media.MediaFeatureMap;
import org.chromium.components.browser_ui.modaldialog.ModalDialogFeatureMap;
import org.chromium.components.browser_ui.notifications.NotificationFeatureMap;
import org.chromium.components.cached_flags.CachedFeatureParam;
import org.chromium.components.cached_flags.CachedFlag;
import org.chromium.components.cached_flags.CachedFlagUtils;
import org.chromium.components.cached_flags.CachedFlagsSafeMode;
import org.chromium.components.omnibox.OmniboxFeatureMap;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.permissions.PermissionsAndroidFeatureList;
import org.chromium.components.permissions.PermissionsAndroidFeatureMap;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.content_public.browser.ContentFeatureMap;
import org.chromium.content_public.browser.JavalessRenderersFeatureList;
import org.chromium.ui.base.UiAndroidFeatureList;
import org.chromium.ui.base.UiAndroidFeatureMap;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;

/** Caches the flags that Chrome might require before native is loaded in a later next run. */
@NullMarked
public class ChromeCachedFlags {
    private static final ChromeCachedFlags INSTANCE = new ChromeCachedFlags();

    @VisibleForTesting
    static final List<FeatureMap> LIST_OF_FEATURE_MAPS =
            List.of(
                    ChromeFeatureMap.getInstance(),
                    ContentFeatureMap.getInstance(),
                    OmniboxFeatureMap.getInstance(),
                    ModalDialogFeatureMap.getInstance(),
                    UiAndroidFeatureMap.getInstance(),
                    SigninFeatureMap.getInstance(),
                    MediaFeatureMap.getInstance(),
                    PermissionsAndroidFeatureMap.getInstance(),
                    NotificationFeatureMap.getInstance());

    // The list of cached flags should be derived from the list of feature maps above.
    static final List<List<CachedFlag>> LISTS_OF_CACHED_FLAGS_FULL_BROWSER =
            List.of(
                    ChromeFeatureList.sFlagsCachedFullBrowser,
                    JavalessRenderersFeatureList.sCachedFlags,
                    ContentFeatureList.sCachedFlags,
                    OmniboxFeatures.getFlagsToCache(),
                    ModalDialogFeatureMap.sCachedFlags,
                    UiAndroidFeatureList.sFlagsCachedUiAndroid,
                    SigninFeatureMap.sCachedFlags,
                    MediaFeatureList.getAllCachedFlags(),
                    NotificationFeatureMap.sCachedFlags);
    static final List<List<CachedFlag>> LISTS_OF_CACHED_FLAGS_MINIMAL_BROWSER =
            List.of(ChromeFeatureList.sFlagsCachedInMinimalBrowser);

    static final List<List<CachedFlag>> LISTS_OF_CACHED_FLAGS =
            List.of(
                    ChromeFeatureList.sFlagsCachedFullBrowser,
                    JavalessRenderersFeatureList.sCachedFlags,
                    ContentFeatureList.sCachedFlags,
                    OmniboxFeatures.getFlagsToCache(),
                    ModalDialogFeatureMap.sCachedFlags,
                    ChromeFeatureList.sFlagsCachedInMinimalBrowser,
                    UiAndroidFeatureList.sFlagsCachedUiAndroid,
                    SigninFeatureMap.sCachedFlags,
                    MediaFeatureList.getAllCachedFlags(),
                    NotificationFeatureMap.sCachedFlags);

    // The list of feature params should be derived from the list of feature maps above.
    static final List<List<CachedFeatureParam<?>>> LISTS_OF_FEATURE_PARAMS_FULL_BROWSER =
            List.of(
                    ChromeFeatureList.sParamsCached,
                    OmniboxFeatures.getFeatureParamsToCache(),
                    PermissionsAndroidFeatureList.getFeatureParamsToCache(),
                    UiAndroidFeatureList.sParamsCached);

    /**
     * A list of feature parameters that will be cached when starting minimal browser mode. See
     * {@link #cacheMinimalBrowserFlags()}.
     */
    static final List<List<CachedFeatureParam<?>>> LISTS_OF_FEATURE_PARAMS_MINIMAL_BROWSER =
            List.of();

    static final List<List<CachedFeatureParam<?>>> LISTS_OF_FEATURE_PARAMS =
            List.of(
                    ChromeFeatureList.sParamsCached,
                    OmniboxFeatures.getFeatureParamsToCache(),
                    PermissionsAndroidFeatureList.getFeatureParamsToCache(),
                    UiAndroidFeatureList.sParamsCached);

    private boolean mIsFinishedCachingNativeFlags;

    /**
     * @return The {@link ChromeCachedFlags} singleton.
     */
    public static ChromeCachedFlags getInstance() {
        return INSTANCE;
    }

    /**
     * Pass the full list of CachedFlags and CachedFeatureParams to CachedFlagUtils. This is needed
     * before calling CachedFlagUtils.cacheNativeFlagsImmediately() and
     * CachedFlagUtils.cacheFeatureParamsImmediately().
     */
    public void setFullListOfFlags() {
        CachedFlagUtils.setFullListOfFlags(LISTS_OF_CACHED_FLAGS);
        CachedFlagUtils.setFullListOfFeatureParams(LISTS_OF_FEATURE_PARAMS);
    }

    /**
     * Caches flags that are needed by Activities that launch before the native library is loaded
     * and stores them in SharedPreferences. Because this function is called during launch after the
     * library has loaded, any flags that have already been accessed won't reflect the most recent
     * server configuration state until the next launch after Chrome is restarted.
     */
    public void cacheNativeFlags() {
        if (mIsFinishedCachingNativeFlags) return;
        FirstRunUtils.cacheFirstRunPrefs();

        CachedFlagUtils.cacheNativeFlags(LISTS_OF_CACHED_FLAGS_FULL_BROWSER);

        tryToCatchMissingParameters();
        CachedFlagUtils.cacheFeatureParams(LISTS_OF_FEATURE_PARAMS_FULL_BROWSER);

        CachedFlagsSafeMode.getInstance().onEndCheckpoint();
        mIsFinishedCachingNativeFlags = true;
    }

    private void tryToCatchMissingParameters() {
        if (!BuildConfig.ENABLE_ASSERTS) return;

        var paramsFullBrowser = new ArrayList<CachedFeatureParam<?>>();
        for (List<CachedFeatureParam<?>> list : LISTS_OF_FEATURE_PARAMS_FULL_BROWSER) {
            paramsFullBrowser.addAll(list);
        }
        var paramsMinimalBrowser = new ArrayList<CachedFeatureParam<?>>();
        for (List<CachedFeatureParam<?>> list : LISTS_OF_FEATURE_PARAMS_MINIMAL_BROWSER) {
            paramsMinimalBrowser.addAll(list);
        }

        // All instances of CachedFeatureParam should be manually passed to
        // CachedFeatureFlags.cacheFeatureParams(). The following checking is a best-effort
        // attempt to try to catch accidental omissions. It cannot replace the list because some
        // instances might not be instantiated if the classes they belong to are not accessed yet.
        List<String> omissions = new ArrayList<>();
        Set<CachedFeatureParam<?>> params = CachedFeatureParam.getAllInstances();
        assert params != null;
        for (CachedFeatureParam<?> param : params) {
            if (paramsFullBrowser.contains(param)) continue;
            if (paramsMinimalBrowser.contains(param)) continue;
            omissions.add(param.getFeatureName() + ":" + param.getName());
        }
        assert omissions.isEmpty()
                : "The following params are not correctly cached: "
                        + TextUtils.join(", ", omissions);
    }

    /**
     * Caches flags that are enabled in minimal browser mode and must take effect on startup but are
     * set via native code. This function needs to be called in minimal browser mode to mark these
     * field trials as active, otherwise histogram data recorded in minimal browser mode won't be
     * tagged with their corresponding field trial experiments.
     */
    public void cacheMinimalBrowserFlags() {
        cacheMinimalBrowserFlagsTimeFromNativeTime();
        CachedFlagUtils.cacheNativeFlags(LISTS_OF_CACHED_FLAGS_MINIMAL_BROWSER);
        CachedFlagUtils.cacheFeatureParams(LISTS_OF_FEATURE_PARAMS_MINIMAL_BROWSER);
    }

    @VisibleForTesting
    static void cacheMinimalBrowserFlagsTimeFromNativeTime() {
        ChromeSharedPreferences.getInstance()
                .writeLong(
                        ChromePreferenceKeys.FLAGS_LAST_CACHED_MINIMAL_BROWSER_FLAGS_TIME_MILLIS,
                        System.currentTimeMillis());
    }

    public static long getLastCachedMinimalBrowserFlagsTimeMillis() {
        return ChromeSharedPreferences.getInstance()
                .readLong(
                        ChromePreferenceKeys.FLAGS_LAST_CACHED_MINIMAL_BROWSER_FLAGS_TIME_MILLIS,
                        0);
    }

    @CalledByNative
    @AnyThread
    static boolean isEnabled(@JniType("std::string") String featureName) {
        CachedFlag cachedFlag = ChromeFeatureList.sAllCachedFlags.get(featureName);
        assert cachedFlag != null;

        return cachedFlag.isEnabled();
    }

    @CalledByNativeForTesting
    static boolean hasOverrideForTesting(@JniType("std::string") String featureName) {
        return FeatureOverrides.hasTestFeature(featureName);
    }

    @CalledByNativeForTesting
    static boolean getOverrideForTesting(@JniType("std::string") String featureName) {
        Boolean value = FeatureOverrides.getTestValueForFeature(featureName);
        assert value != null;
        return value;
    }

    @CalledByNativeForTesting
    static void setOverrideForTesting(@JniType("std::string") String featureName, boolean enabled) {
        FeatureOverrides.overrideFlag(featureName, enabled);
    }

    @CalledByNativeForTesting
    static void removeOverrideForTesting(@JniType("std::string") String featureName) {
        FeatureOverrides.removeFlagOverride(featureName);
    }
}
