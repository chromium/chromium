// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.common;

import static java.lang.annotation.ElementType.TYPE_USE;

import android.content.SharedPreferences;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.BaseFeatures;
import org.chromium.base.FeatureList;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.services.tracing.TracingServiceFeatures;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

/**
 * This class provides a mechanism for accessing flags before native initialization. It uses
 * SharedPreferences to cache feature flags and feature params. Once they're read from disk at
 * startup, the disk caches are deleted immediately so that if a crash happens, we don't use the
 * same flag configuration on the next startup. Once startup is completed, we write new values for
 * each flag to disk by querying finch.
 *
 * <p>To use this class, add your feature to the Map in init. You can then query your feature's
 * value in code using {@code WebViewCachedFlags.get().isCachedFeatureEnabled(FEATURE_NAME);}. Note:
 * if you use a feature through the cached mechanism you must not query its value through finch as
 * the two may differ in their values.
 */
@JNINamespace("android_webview")
@NullMarked
public class WebViewCachedFlags {
    private static final String CACHED_ENABLED_FLAGS_PREF = "CachedFlagsEnabled";
    private static final String CACHED_DISABLED_FLAGS_PREF = "CachedFlagsDisabled";
    private static final String CACHED_PARAMS_PREF = "CachedParams";

    /**
     * The delay param of AwFeatures.WEBVIEW_LOWER_WARM_UP_PROCESS_PRIORITY. Defaults to 10 seconds.
     * 0 lowers the warm-up renderer right away. A negative value disables lowering.
     */
    public static final String LOWER_PRIORITY_DELAY_MS_PARAM = "lower_priority_delay_ms";

    private static final String CACHED_FLAGS_EXIST_HISTOGRAM_NAME =
            "Android.WebView.CachedFlagsExist";

    @IntDef({DefaultState.DISABLED, DefaultState.ENABLED})
    @Retention(RetentionPolicy.SOURCE)
    @Target(TYPE_USE)
    @VisibleForTesting
    public @interface DefaultState {
        int DISABLED = 0;
        int ENABLED = 1;
    }

    private static @Nullable WebViewCachedFlags sInstance;
    private static final Object sLock = new Object();

    private final SharedPreferences mPrefs;
    private final Map<String, @DefaultState Integer> mDefaults;
    private final Set<String> mOverrideEnabled;
    private final Set<String> mOverrideDisabled;
    private final Map<String, String> mDefaultParams;
    private final Map<String, String> mOverrideParams;
    private final boolean mLogEarlyAccess;
    private volatile boolean mIsStartupComplete;

    /*
     * These sets keep track of which features have been logged to the UMA histograms
     * "Variations.FeatureAccess" and "Variations.FeatureAccessEarly", respectively.
     * This ensures that we only log each feature access once per process lifetime.
     * This is done for performance reasons, to avoid hashing the feature name on every access.
     */
    private final Set<String> mFeaturesLoggedGeneral = Collections.synchronizedSet(new HashSet<>());
    private final Set<String> mFeaturesLoggedEarly = Collections.synchronizedSet(new HashSet<>());

    /*
     * ThreadLocal to hold a MessageDigest instance for hashing feature names. This is used to avoid
     * the cost of creating a new MessageDigest instance on every access. It needs to be a
     * ThreadLocal because MessageDigest object is not thread-safe.
     */
    private static final ThreadLocal<MessageDigest> sMessageDigest =
            new ThreadLocal<MessageDigest>() {
                @Override
                protected MessageDigest initialValue() {
                    try {
                        return MessageDigest.getInstance("SHA-1");
                    } catch (NoSuchAlgorithmException e) {
                        throw new RuntimeException("SHA-1 not supported", e);
                    }
                }
            };

    // Add new CachedFlags here along with their default state.
    private static final Map<String, @DefaultState Integer> FLAG_DEFINITIONS =
            Map.ofEntries(
                    Map.entry(AwFeatures.WEBVIEW_BACKGROUND_CLASS_PRELOADING, DefaultState.ENABLED),
                    Map.entry(
                            AwFeatures.WEBVIEW_SKIP_CACHED_FLAGS_EARLY_ACCESS_LOGGING,
                            DefaultState.ENABLED),
                    Map.entry(AwFeatures.WEBVIEW_AW_CLASS_PRELOADER, DefaultState.ENABLED),
                    Map.entry(AwFeatures.WEBVIEW_MOVE_WORK_TO_PROVIDER_INIT, DefaultState.DISABLED),
                    Map.entry(
                            AwFeatures.WEBVIEW_MOVE_WORK_TO_PROVIDER_INIT_THREAD_POOL,
                            DefaultState.DISABLED),
                    Map.entry(AwFeatures.WEBVIEW_EARLY_TRACING_INIT, DefaultState.DISABLED),
                    Map.entry(AwFeatures.WEBVIEW_BACKGROUND_TRACING_INIT, DefaultState.DISABLED),
                    Map.entry(AwFeatures.WEBVIEW_EARLY_STARTUP_TRACING, DefaultState.DISABLED),
                    Map.entry(AwFeatures.WEBVIEW_REDUCED_SEED_EXPIRATION, DefaultState.ENABLED),
                    Map.entry(AwFeatures.WEBVIEW_REDUCED_SEED_REQUEST_PERIOD, DefaultState.ENABLED),
                    Map.entry(
                            TracingServiceFeatures.ENABLE_PERFETTO_SYSTEM_TRACING,
                            DefaultState.DISABLED),
                    Map.entry(
                            AwFeatures.WEBVIEW_MULTI_PROFILE_SKIP_DEFAULT_PROFILE,
                            DefaultState.ENABLED),
                    Map.entry(
                            AwFeatures.WEBVIEW_OPT_IN_TO_GMS_BIND_SERVICE_OPTIMIZATION,
                            DefaultState.DISABLED),
                    Map.entry(
                            AwFeatures.WEBVIEW_ENABLE_API_CALL_USER_ACTIONS, DefaultState.DISABLED),
                    Map.entry(
                            AwFeatures.WEBVIEW_FASTER_GET_DEFAULT_USER_AGENT,
                            DefaultState.DISABLED),
                    Map.entry(
                            BaseFeatures.SHUTDOWN_PRE_NATIVE_THREAD_POOL_AFTER_STARTUP,
                            DefaultState.DISABLED),
                    Map.entry(
                            AwFeatures.STARTUP_NON_BLOCKING_WEBVIEW_CONSTRUCTOR,
                            DefaultState.DISABLED),
                    Map.entry(
                            AwFeatures.POST_CHROMIUM_STARTUP_IN_WEBVIEW_CONSTRUCTOR,
                            DefaultState.DISABLED),
                    Map.entry(
                            AwFeatures.WEBVIEW_STATIC_METHODS_NOT_TRIGGER_STARTUP,
                            DefaultState.DISABLED),
                    Map.entry(AwFeatures.WEBVIEW_REMOVE_INSTANT_APP_SUPPORT, DefaultState.DISABLED),
                    Map.entry(
                            AwFeatures.WEBVIEW_PROFILE_STORE_NOT_TRIGGER_STARTUP,
                            DefaultState.DISABLED),
                    Map.entry(AwFeatures.WEBVIEW_USE_WVLES_FOR_LAYERED_STUDY, DefaultState.ENABLED),
                    Map.entry(
                            AwFeatures.WEBVIEW_COOKIE_MANAGER_SIMPLER_URL_FIXUPS,
                            DefaultState.DISABLED),
                    Map.entry(
                            AwFeatures.WEBVIEW_NONEMBEDDED_LOW_ENTROPY_SOURCE_KILL_SWITCH,
                            DefaultState.DISABLED),
                    Map.entry(AwFeatures.WEBVIEW_DEV_UI_PARAMS, DefaultState.ENABLED),
                    Map.entry(AwFeatures.WEBVIEW_CROSS_ORIGIN_ALLOWLIST_API, DefaultState.ENABLED),
                    Map.entry(AwFeatures.WEBVIEW_INIT_IN_CONSTRUCTOR, DefaultState.DISABLED),
                    Map.entry(AwFeatures.WEBVIEW_RELAX_DATA_DIR_LOCKING, DefaultState.DISABLED),
                    Map.entry(AwFeatures.WEBVIEW_WEB_GRAPHICS_SWITCH_ENABLED, DefaultState.ENABLED),
                    Map.entry(
                            AwFeatures.WEBVIEW_LOWER_WARM_UP_PROCESS_PRIORITY,
                            DefaultState.DISABLED));

    private static final Map<String, String> PARAM_DEFINITIONS =
            Map.ofEntries(
                    param(
                            AwFeatures.WEBVIEW_LOWER_WARM_UP_PROCESS_PRIORITY,
                            LOWER_PRIORITY_DELAY_MS_PARAM,
                            "10000"));

    /**
     * Initializes the singleton instance and reads the cached values from prefs. This method must
     * be called before get().
     *
     * @param prefs the SharedPreferences from which to initialize the caches.
     */
    public static void init(SharedPreferences prefs) {
        synchronized (sLock) {
            assert sInstance == null : "Cannot call WebViewCachedFlags.init more than once.";
            initInternal(prefs, false);
        }
    }

    /**
     * Initializes cached flags singleton instance and uses the default values for all experiments.
     *
     * @param prefs the SharedPreferences which will be cleared during initialization.
     */
    public static void initWithDefaults(SharedPreferences prefs) {
        synchronized (sLock) {
            assert sInstance == null : "Cannot call WebViewCachedFlags.init more than once.";
            initInternal(prefs, true);
        }
    }

    /**
     * Initializes the singleton instance and reads the cached values from prefs. This method must
     * be called before get(). This method allows reinitialization for testing purposes. Must be
     * used for testing only.
     *
     * @param prefs the SharedPreferences from which to initialize the caches.
     */
    public static void initForTesting(SharedPreferences prefs) {
        initInternal(prefs, false);
        ResettersForTesting.register(() -> resetForTesting());
    }

    /** Resets the singleton instance for testing. */
    public static void resetForTesting() {
        synchronized (sLock) {
            sInstance = null;
        }
    }

    private static void initInternal(SharedPreferences prefs, boolean forceDefaults) {
        synchronized (sLock) {
            sInstance =
                    new WebViewCachedFlags(
                            prefs, FLAG_DEFINITIONS, PARAM_DEFINITIONS, forceDefaults);
        }
    }

    /** Returns the singleton instance of this class. */
    public static WebViewCachedFlags get() {
        synchronized (sLock) {
            if (sInstance == null) {
                throw new IllegalStateException(
                        "Can't get WebViewCachedFlags instance before init is called");
            }
            return sInstance;
        }
    }

    private void logFeatureAccess(String feature) {
        int featureHash = 0;
        boolean featureHashInitialized = false;

        // We always log "Variations.FeatureAccess" for every feature access, regardless of when it
        // happens. This matches the behavior of the C++ base::FeatureList.
        if (mFeaturesLoggedGeneral.add(feature)) {
            featureHash = hashFieldTrialName(feature);
            featureHashInitialized = true;
            RecordHistogram.recordSparseHistogram("Variations.FeatureAccess", featureHash);
        }

        // Cached flags are not logged to "Variations.FeatureAccessEarly" by default, even though
        // they are read before startup completes. That histogram means that Finch had no effect on
        // the read. A cached flag holds the Finch state saved by the previous run, so Finch still
        // controls it, one launch later. The WebViewSkipCachedFlagsEarlyAccessLogging kill switch
        // restores the old logging.
        if (mLogEarlyAccess && !mIsStartupComplete && mFeaturesLoggedEarly.add(feature)) {
            if (!featureHashInitialized) {
                featureHash = hashFieldTrialName(feature);
            }
            RecordHistogram.recordSparseHistogram("Variations.FeatureAccessEarly", featureHash);
        }
    }

    /**
     * Returns the cached state of a feature without logging the access: the cached override if
     * there is one, otherwise the registered default, or null if the feature is not registered.
     */
    private @Nullable Boolean getCachedState(String feature) {
        if (mOverrideEnabled.contains(feature)) {
            return true;
        } else if (mOverrideDisabled.contains(feature)) {
            return false;
        } else if (mDefaults.containsKey(feature)) {
            return mDefaults.get(feature) == DefaultState.ENABLED;
        }
        return null;
    }

    /**
     * @param feature the name of the feature to query.
     * @return true if feature is enabled in the cache, false if it is disabled and the default
     *     value from mDefaults otherwise. Throws IllegalArgumentException if the flag is not
     *     registered in mDefaults or one of the caches.
     */
    public boolean isCachedFeatureEnabled(String feature) {
        logFeatureAccess(feature);
        Boolean state = getCachedState(feature);
        if (state == null) {
            throw new IllegalArgumentException("Cached feature not registered");
        }
        return state;
    }

    /**
     * @param feature the name of the feature to query.
     * @return true if feature is overridden in the cache i.e the client was actually in one of the
     *     experiment arms, false if it is not overridden.
     */
    @VisibleForTesting
    public boolean isCachedFeatureOverridden(String feature) {
        return mOverrideEnabled.contains(feature) || mOverrideDisabled.contains(feature);
    }

    /** Helper method to be called by native to check feature values without the instance. */
    @CalledByNative
    private static boolean isFeatureOverridden(@JniType("std::string") String feature) {
        return get().isCachedFeatureOverridden(feature);
    }

    public int getCachedFeatureParamAsInt(String feature, String paramName) {
        return Integer.parseInt(getRegisteredParamValue(feature, paramName));
    }

    public boolean getCachedFeatureParamAsBoolean(String feature, String paramName) {
        return Boolean.parseBoolean(getRegisteredParamValue(feature, paramName));
    }

    public double getCachedFeatureParamAsDouble(String feature, String paramName) {
        return Double.parseDouble(getRegisteredParamValue(feature, paramName));
    }

    public String getCachedFeatureParamAsString(String feature, String paramName) {
        return getRegisteredParamValue(feature, paramName);
    }

    /** Writes new finch values to prefs. This method should be called from a background thread. */
    public void onStartupCompleted() {
        mIsStartupComplete = true;

        // Process feature flags
        Set<String> newEnabledSet = new HashSet<>();
        Set<String> newDisabledSet = new HashSet<>();
        mDefaults.forEach(
                (String feature, @DefaultState Integer value) -> {
                    Boolean overrideState = getStateIfOverridden(feature);
                    if (overrideState != null) {
                        if (overrideState) {
                            newEnabledSet.add(feature);
                        } else {
                            newDisabledSet.add(feature);
                        }
                    }
                });

        // Process feature params
        Set<String> newParamsSet = new HashSet<>();
        mDefaultParams.forEach(
                (String key, String _) -> {
                    String[] parts = key.split(":");
                    String valStr =
                            AwFeatureMap.getInstance()
                                    .getFieldTrialParamByFeature(parts[0], parts[1]);
                    if (!valStr.isEmpty()) {
                        newParamsSet.add(key + ":" + valStr);
                    }
                });

        mPrefs.edit()
                .putStringSet(CACHED_ENABLED_FLAGS_PREF, newEnabledSet)
                .putStringSet(CACHED_DISABLED_FLAGS_PREF, newDisabledSet)
                .putStringSet(CACHED_PARAMS_PREF, newParamsSet)
                .apply();
    }

    @VisibleForTesting
    public WebViewCachedFlags(
            SharedPreferences prefs,
            Map<String, @DefaultState Integer> defaults,
            Map<String, String> params,
            boolean forceDefaults) {
        mPrefs = prefs;
        boolean flagsExist =
                prefs.contains(CACHED_ENABLED_FLAGS_PREF)
                        && prefs.contains(CACHED_DISABLED_FLAGS_PREF);
        RecordHistogram.recordBooleanHistogram(CACHED_FLAGS_EXIST_HISTOGRAM_NAME, flagsExist);

        mDefaults = defaults;
        mDefaultParams = params;

        if (forceDefaults) {
            mOverrideEnabled = Collections.emptySet();
            mOverrideDisabled = Collections.emptySet();
            mOverrideParams = Collections.emptyMap();
        } else {
            mOverrideEnabled =
                    prefs.getStringSet(CACHED_ENABLED_FLAGS_PREF, Collections.emptySet());
            mOverrideDisabled =
                    prefs.getStringSet(CACHED_DISABLED_FLAGS_PREF, Collections.emptySet());

            mOverrideParams = new HashMap<>();
            Set<String> cachedParams =
                    prefs.getStringSet(CACHED_PARAMS_PREF, Collections.emptySet());
            for (String cached : cachedParams) {
                String[] parts = cached.split(":", 3);
                mOverrideParams.put(toParamKey(parts[0], parts[1]), parts[2]);
            }
        }

        // Read without logging, since this flag only controls the logging itself. Unregistered
        // (e.g. in tests) means the default, i.e. no early access logging.
        Boolean skipEarlyAccessLogging =
                getCachedState(AwFeatures.WEBVIEW_SKIP_CACHED_FLAGS_EARLY_ACCESS_LOGGING);
        mLogEarlyAccess = skipEarlyAccessLogging != null && !skipEarlyAccessLogging;

        prefs.edit()
                .remove(CACHED_ENABLED_FLAGS_PREF)
                .remove(CACHED_DISABLED_FLAGS_PREF)
                .remove(CACHED_PARAMS_PREF)
                .apply();
    }

    private String getRegisteredParamValue(String feature, String paramName) {
        String key = toParamKey(feature, paramName);
        String override = mOverrideParams.get(key);
        if (override != null) {
            return override;
        }
        String defVal = mDefaultParams.get(key);
        if (defVal != null) {
            return defVal;
        }
        throw new IllegalArgumentException("Parameter not registered: " + key);
    }

    /** Helper method to be called by native to check feature values without the instance. */
    @CalledByNative
    private static boolean isFeatureEnabled(@JniType("std::string") String feature) {
        return get().isCachedFeatureEnabled(feature);
    }

    /**
     * @param feature the name of the feature to query.
     * @return null if the feature is not overridden, which means that the client is not a part of
     *     the study. Otherwise returns true if the feature is enabled or false if it is disabled.
     */
    private @Nullable Boolean getStateIfOverridden(String feature) {
        if (!FeatureList.isNativeInitialized()) {
            return FeatureOverrides.getTestValueForFeature(feature);
        }

        return WebViewCachedFlagsJni.get().getStateIfOverridden(feature);
    }

    /**
     * Computes the hash of a feature name. This must be kept in sync with base::HashFieldTrialName
     * in base/metrics/metrics_hashes.cc.
     *
     * <p>Note: RecordHistogram calls are buffered until native is initialized. Since we are
     * providing the logged value directly to the histogram here, we need to compute it in Java.
     */
    @VisibleForTesting
    public static int hashFieldTrialName(String feature) {
        byte[] featureBytes = feature.getBytes(StandardCharsets.UTF_8);
        byte[] hash = sMessageDigest.get().digest(featureBytes);
        // Read the first 4 bytes as a little-endian 32-bit integer.
        return (hash[0] & 0xFF)
                | ((hash[1] & 0xFF) << 8)
                | ((hash[2] & 0xFF) << 16)
                | ((hash[3] & 0xFF) << 24);
    }

    private static String toParamKey(String feature, String name) {
        // Feature and parameter names are guaranteed to not contain colons since they are
        // derived from C++ variable names which cannot contain colons.
        assert !feature.contains(":") : "Feature name cannot contain a colon";
        assert !name.contains(":") : "Parameter name cannot contain a colon";
        return feature + ":" + name;
    }

    /**
     * Returns an immutable Map.Entry representing the given feature-parameter pair and its default.
     */
    @VisibleForTesting
    public static Map.Entry<String, String> param(
            String feature, String name, String defaultValue) {
        return Map.entry(toParamKey(feature, name), defaultValue);
    }

    @NativeMethods
    interface Natives {
        @JniType("std::optional<bool>")
        @Nullable Boolean getStateIfOverridden(@JniType("std::string") String feature);
    }
}
