// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.SharedPreferences;
import android.text.TextUtils;
import android.text.format.DateUtils;
import android.util.Pair;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.ObserverList;
import org.chromium.base.PackageUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.SequencedTaskRunner;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browserservices.TwaValidator;
import org.chromium.chrome.browser.browserservices.intents.WebappIntentUtils;
import org.chromium.chrome.browser.browserservices.metrics.WebApkUmaRecorder;
import org.chromium.chrome.browser.browserservices.permissiondelegation.InstalledWebappPermissionStore;
import org.chromium.chrome.browser.browsing_data.UrlFilter;
import org.chromium.chrome.browser.browsing_data.UrlFilterBridge;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.webapps.AppBannerManager;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;
import org.chromium.webapk.lib.common.WebApkConstants;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Iterator;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Singleton class which tracks web apps backed by a SharedPreferences file (abstracted by the
 * WebappDataStorage class). This class must be used on the main thread, except when warming
 * SharedPreferences.
 *
 * <p>Aside from web app registration, which is asynchronous as a new SharedPreferences file must be
 * opened, {@link #queryIsAppInstalledForUrl}, which runs PackageManager IPCs on a background
 * sequence, and {@link #loadStoragesAsync}, which starts the first full load on a worker thread,
 * all methods in this class are synchronous. All web app SharedPreferences known to WebappRegistry
 * are pre-warmed in deferred startup, or earlier on demand by {@link #loadStoragesAsync}, whilst
 * registering a new web app will automatically cache the new SharedPreferences after it is created.
 *
 * <p>This class is not a comprehensive list of installed web apps because it is impossible to know
 * when the user removes a web app from the home screen. The WebappDataStorage.wasUsedRecently()
 * heuristic attempts to compensate for this.
 */
@NullMarked
public class WebappRegistry {
    /**
     * Observer for changes in the list of installed or pending web apps, and for the end of the
     * first full load of the storages.
     */
    public interface Observer {
        /**
         * Called when the installed web apps (WebAPKs, or TWAs in InstalledWebappPermissionStore)
         * or their stored data can have changed. Also called at the end of the first full load of
         * the storages ({@link WebappRegistry#areStoragesLoaded}), even if it loaded no storage.
         */
        void onOriginsWithInstalledAppChanged();

        default void onPendingAppInstallStatusChanged() {}
    }

    private @Nullable ObserverList<Observer> mObservers;

    private ObserverList<Observer> getObservers() {
        if (mObservers == null) {
            mObservers = new ObserverList<>();
        }
        return mObservers;
    }

    public void registerObserver(Observer observer) {
        ThreadUtils.assertOnUiThread();
        getObservers().addObserver(observer);
    }

    public void unregisterObserver(Observer observer) {
        ThreadUtils.assertOnUiThread();
        getObservers().removeObserver(observer);
    }

    public void notifyOriginsWithInstalledAppChanged() {
        ThreadUtils.assertOnUiThread();
        for (Observer observer : getObservers()) {
            observer.onOriginsWithInstalledAppChanged();
        }
    }

    public void notifyPendingAppInstallStatusChanged() {
        ThreadUtils.assertOnUiThread();
        for (Observer observer : getObservers()) {
            observer.onPendingAppInstallStatusChanged();
        }
    }

    static final String REGISTRY_FILE_NAME = "webapp_registry";
    static final String KEY_WEBAPP_SET = "webapp_set";
    static final String KEY_LAST_CLEANUP = "last_cleanup";

    /** Represents a period of 4 weeks in milliseconds */
    static final long FULL_CLEANUP_DURATION = DateUtils.WEEK_IN_MILLIS * 4;

    /** Represents a period of 13 weeks in milliseconds */
    static final long WEBAPP_UNOPENED_CLEANUP_DURATION = DateUtils.WEEK_IN_MILLIS * 13;

    /** Initialization-on-demand holder. This exists for thread-safe lazy initialization. */
    private static class Holder {
        // Not final for testing.
        private static volatile WebappRegistry sInstance = new WebappRegistry();
    }

    /**
     * Whether the first full load started. Set on the thread that calls {@link #initStorages},
     * before {@link #mStorages} is filled. Per-id warm-ups do not set it. Atomic, because full
     * loads can start on several threads at the same time.
     */
    private final AtomicBoolean mIsInitialized = new AtomicBoolean();

    /** Whether {@link #loadStoragesAsync} posted a full load. UI thread only. */
    private boolean mIsLoadRequested;

    /**
     * Whether the first full load ended. Set on the UI thread after {@link #mStorages} is filled,
     * before observers are notified.
     */
    private boolean mAreStoragesLoaded;

    /** Maps webapp ids to storages. */
    private final Map<String, WebappDataStorage> mStorages;

    public static final String PENDING_PACKAGE_NAME_PLACEHOLDER = "pending_placeholder";

    /**
     * Maps a WebAPK's manifest ID to its package name for installations that are in progress. This
     * in-memory map helps detect concurrent installation requests for the same manifest and allows
     * internal services to block duplicate installation attempts before the package is fully
     * registered in the system.
     */
    private final Map<String, String> mPendingManifestIdToPackageName = new HashMap<>();

    private final SharedPreferences mPreferences;
    private volatile InstalledWebappPermissionStore mPermissionStore;

    /**
     * Runs the PackageManager IPCs of {@link #queryIsAppInstalledForUrl} one at a time, so that a
     * stuck PackageManager blocks at most one pool thread.
     */
    private final SequencedTaskRunner mQueryTaskRunner =
            PostTask.createSequencedTaskRunner(TaskTraits.USER_VISIBLE_MAY_BLOCK);

    /**
     * Callback run when a WebappDataStorage object is registered for the first time. The storage
     * parameter will never be null.
     */
    public interface FetchWebappDataStorageCallback {
        void onWebappDataStorageRetrieved(WebappDataStorage storage);
    }

    private WebappRegistry() {
        mPreferences = openSharedPreferences();
        mStorages = new HashMap<>();
        mPermissionStore = new InstalledWebappPermissionStore();
        mPermissionStore.setListener(this::notifyOriginsWithInstalledAppChanged);
    }

    /** Returns the singleton WebappRegistry instance. Creates the instance on first call. */
    public static WebappRegistry getInstance() {
        return Holder.sInstance;
    }

    /**
     * Warm up the WebappRegistry and a specific WebappDataStorage SharedPreferences. Can be called
     * from any thread.
     * @param id The web app id to warm up in addition to the WebappRegistry.
     */
    public static void warmUpSharedPrefsForId(String id) {
        getInstance().initStorages(id);
    }

    /**
     * Warm up the WebappRegistry and all WebappDataStorage SharedPreferences. Can be called from
     * any thread.
     */
    public static void warmUpSharedPrefs() {
        getInstance().initStorages(null);
    }

    public static void refreshSharedPrefsForTesting() {
        Holder.sInstance = new WebappRegistry();
        getInstance().clearStoragesForTesting();
        getInstance().initStorages(null);
    }

    /** Replaces the instance with a new one that has not loaded its storages yet. */
    static void resetWithoutLoadingForTesting() {
        setInstanceForTests(new WebappRegistry());
    }

    /**
     * Returns whether the first full load of the web app storages ended (see {@link
     * #warmUpSharedPrefs}). It runs in deferred startup, or earlier on demand ({@link
     * #loadStoragesAsync}). Before it, {@link #getAppInstallStateKeyForUrl} and {@link
     * #queryIsAppInstalledForUrl} can miss registered WebAPKs. Its end calls {@link
     * Observer#onOriginsWithInstalledAppChanged}, also if no storage loaded.
     */
    public boolean areStoragesLoaded() {
        ThreadUtils.assertOnUiThread();
        return mAreStoragesLoaded;
    }

    /**
     * Starts the first full load on a worker thread. Does nothing if a full load already started or
     * was requested. Must be called on the UI thread.
     */
    public void loadStoragesAsync() {
        ThreadUtils.assertOnUiThread();
        if (mIsLoadRequested || mIsInitialized.get()) return;
        mIsLoadRequested = true;
        PostTask.postTask(
                TaskTraits.USER_VISIBLE_MAY_BLOCK,
                () -> {
                    // Deferred startup can start the first full load before this task runs.
                    if (!mIsInitialized.get()) initStorages(null);
                });
    }

    public static void setInstanceForTests(WebappRegistry registry) {
        var oldValue = Holder.sInstance;
        Holder.sInstance = registry;
        ResettersForTesting.register(() -> Holder.sInstance = oldValue);
    }

    /**
     * Registers the existence of a web app, creates a SharedPreference entry for it, and runs the
     * supplied callback (if not null) on the UI thread with the resulting WebappDataStorage object.
     *
     * @param webappId The id of the web app to register.
     * @param callback The callback to run with the WebappDataStorage argument.
     */
    public void register(final String webappId, final FetchWebappDataStorageCallback callback) {
        new AsyncTask<WebappDataStorage>() {
            @Override
            protected WebappDataStorage doInBackground() {
                // Create the WebappDataStorage on the background thread, as this must create and
                // open a new SharedPreferences.
                WebappDataStorage storage = WebappDataStorage.open(webappId);
                // Access the WebappDataStorage to force it to finish loading. A strict mode
                // exception is thrown if the WebappDataStorage is accessed on the UI thread prior
                // to the storage being fully loaded.
                storage.getLastUsedTimeMs();
                return storage;
            }

            @Override
            protected void onPostExecute(WebappDataStorage storage) {
                // Update the last used time in order to prevent
                // {@link WebappRegistry@unregisterOldWebapps()} from deleting the
                // WebappDataStorage. Must be run on the main thread as
                // SharedPreferences.Editor.apply() is called.
                mStorages.put(webappId, storage);
                mPreferences.edit().putStringSet(KEY_WEBAPP_SET, mStorages.keySet()).apply();
                storage.updateLastUsedTime();
                if (storage.getId() != null
                        && storage.getId().startsWith(WebApkConstants.WEBAPK_ID_PREFIX)) {
                    storage.resetWebApkUninstallTimestamp();
                }
                if (callback != null) callback.onWebappDataStorageRetrieved(storage);

                String manifestId = storage.getWebApkManifestId();
                if (manifestId != null) {
                    mPendingManifestIdToPackageName.remove(manifestId);
                    notifyPendingAppInstallStatusChanged();
                }
                notifyOriginsWithInstalledAppChanged();
            }
        }.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
    }

    /**
     * Returns the WebappDataStorage object for webappId, or null if one cannot be found.
     *
     * @param webappId The id of the web app.
     * @return The storage object for the web app, or null if webappId is not registered.
     */
    public @Nullable WebappDataStorage getWebappDataStorage(@Nullable String webappId) {
        return mStorages.get(webappId);
    }

    /**
     * Returns the WebappDataStorage object for the specified WebAPK package name, or null if one
     * cannot be found.
     *
     * @param packageName The package name of the WebAPK to look up.
     * @return The storage object for the WebAPK, or null if one cannot be found.
     */
    public @Nullable WebappDataStorage getWebappDataStorageForPackage(
            @Nullable String packageName) {
        if (packageName == null) return null;
        for (WebappDataStorage storage : mStorages.values()) {
            if (packageName.equals(storage.getWebApkPackageName())) {
                return storage;
            }
        }
        return null;
    }

    /**
     * Returns the WebappDataStorage object whose scope most closely matches the provided URL, or
     * null if a matching web app cannot be found. The most closely matching scope is the longest
     * scope which has the same prefix as the URL to open. Note: this function skips any storage
     * object associated with WebAPKs.
     *
     * @param url The URL to search for.
     * @return The storage object for the web app, or null if one cannot be found.
     */
    public @Nullable WebappDataStorage getWebappDataStorageForUrl(final String url) {
        WebappDataStorage bestMatch = null;
        int largestOverlap = 0;
        for (WebappDataStorage storage : mStorages.values()) {
            if (storage.getId().startsWith(WebApkConstants.WEBAPK_ID_PREFIX)) continue;

            String scope = storage.getScope();
            if (url.startsWith(scope) && scope.length() > largestOverlap) {
                bestMatch = storage;
                largestOverlap = scope.length();
            }
        }
        return bestMatch;
    }

    /**
     * Returns a string representation of the WebAPK scope URL, or the empty string if the storage
     * is not for a WebAPK.
     * @param storage The storage to extract the scope URL from.
     */
    private String getWebApkScopeFromStorage(WebappDataStorage storage) {
        if (!storage.getId().startsWith(WebApkConstants.WEBAPK_ID_PREFIX)) {
            return "";
        }

        String scope = storage.getScope();

        return scope;
    }

    /**
     * Returns true if an installed WebAPK is found whose scope has the same origin as {@code
     * targetOrigin}.
     *
     * @param targetOrigin The origin to search a WebAPK for.
     */
    public boolean hasAtLeastOneWebApkForOrigin(@Nullable Origin targetOrigin) {
        return hasAtLeastOneWebApkForOrigin(targetOrigin, true);
    }

    /**
     * Returns true if an installed WebAPK is found whose scope has the same origin as {@code
     * origin}.
     *
     * @param origin The origin to search a WebAPK for.
     */
    public boolean hasAtLeastOneWebApkForOrigin(@Nullable String origin) {
        return hasAtLeastOneWebApkForOrigin(origin, true);
    }

    /**
     * Returns true if a WebAPK is registered whose scope matches {@code origin}, without checking
     * whether the WebAPK package is still installed.
     *
     * @param origin The origin to search a WebAPK for.
     */
    public boolean hasAtLeastOneWebApkForOriginWithoutPackageCheck(@Nullable String origin) {
        return hasAtLeastOneWebApkForOrigin(origin, false);
    }

    private boolean hasAtLeastOneWebApkForOrigin(
            @Nullable String origin, boolean checkPackageInstalled) {
        if (TextUtils.isEmpty(origin)) {
            return false;
        }
        return hasAtLeastOneWebApkForOrigin(Origin.create(origin), checkPackageInstalled);
    }

    private boolean hasAtLeastOneWebApkForOrigin(
            @Nullable Origin targetOrigin, boolean checkPackageInstalled) {
        ThreadUtils.assertOnUiThread();
        if (targetOrigin == null) {
            return false;
        }

        for (WebappDataStorage storage : mStorages.values()) {
            String scope = getWebApkScopeFromStorage(storage);
            if (scope.isEmpty()) continue;
            if (storage.getWebApkUninstallTimestamp() > 0) continue;

            Origin scopeOrigin = Origin.create(scope);
            if (scopeOrigin == null) continue;
            if (!targetOrigin.equals(scopeOrigin)) continue;

            String webApkPackageName = storage.getWebApkPackageName();
            if (webApkPackageName == null) continue;
            if (!checkPackageInstalled) return true;

            if (PackageUtils.isPackageInstalled(webApkPackageName)) {
                return true;
            }
        }
        return false;
    }

    /**
     * Returns a Set of all origins that have an installed WebAPK.
     *
     * <p>Note: Unlike {@link #hasAtLeastOneWebApkForOrigin}, this method checks only the uninstall
     * timestamp and avoids verifying {@link PackageUtils#isPackageInstalled} for each storage entry
     * to avoid repetitive PackageManager IPCs across all registered WebAPKs.
     */
    private Set<String> getOriginsWithWebApk() {
        Set<String> origins = new HashSet<>();
        for (WebappDataStorage storage : mStorages.values()) {
            String scope = getWebApkScopeFromStorage(storage);
            if (scope.isEmpty()) continue;
            if (storage.getWebApkUninstallTimestamp() > 0) continue;

            Origin origin = Origin.create(scope);
            if (origin != null) {
                origins.add(origin.toString());
            }
        }
        return origins;
    }

    /** Returns an array of all origins that have an installed WebAPK. */
    @CalledByNative
    private static @JniType("std::vector<std::string>") String[] getOriginsWithWebApkAsArray() {
        Set<String> origins = WebappRegistry.getInstance().getOriginsWithWebApk();
        String[] originsArray = new String[origins.size()];
        return origins.toArray(originsArray);
    }

    /** Returns all origins that have a WebAPK or TWA installed. */
    public Set<String> getOriginsWithInstalledApp() {
        Set<String> origins = new HashSet<>();
        origins.addAll(getOriginsWithWebApk());
        origins.addAll(mPermissionStore.getStoredOrigins());
        return origins;
    }

    /**
     * Checks whether an installed WebAPK or TWA exists for the specified GURL.
     *
     * <p>A WebAPK is considered installed for the URL only if the URL is within the WebAPK's scope
     * (same origin and the scope path is a prefix of the URL path). Multiple WebAPKs with distinct
     * scopes may coexist on one origin, so origin equality alone is not sufficient (see
     * crbug.com/568841400).
     *
     * <p>Must be called on the UI thread, because it reads the registered WebAPKs. It also makes
     * blocking PackageManager IPCs, so prefer {@link #queryIsAppInstalledForUrl}, which runs them
     * on a background sequence.
     *
     * @param url The page GURL to check.
     * @return True if a WebAPK or TWA is installed for this URL.
     */
    public boolean isAppInstalledForUrl(GURL url) {
        ThreadUtils.assertOnUiThread();
        if (getInstallableOrigin(url) == null) return false;
        if (isAnyPackageInstalled(getWebApkPackageNamesForUrl(url))) {
            return true;
        }
        return TwaValidator.isTwaInstalledForUrl(url);
    }

    /**
     * Asynchronous version of {@link #isAppInstalledForUrl}: the PackageManager IPCs run on a
     * background sequence. Must be called on the UI thread.
     *
     * @param url The page GURL to check.
     * @param callback Run asynchronously on the UI thread with whether an app is installed.
     */
    public void queryIsAppInstalledForUrl(GURL url, Callback<Boolean> callback) {
        ThreadUtils.assertOnUiThread();
        Origin origin = getInstallableOrigin(url);
        if (origin == null) {
            PostTask.postTask(TaskTraits.UI_DEFAULT, callback.bind(false));
            return;
        }
        // mStorages is not thread-safe, so find the in-scope WebAPKs on the UI thread. The worker
        // thread reads only the permission store, which is safe on any thread.
        List<String> webApkPackageNames = getWebApkPackageNamesForUrl(url);
        mQueryTaskRunner.execute(
                () -> {
                    boolean isInstalled = false;
                    try {
                        isInstalled =
                                isAnyPackageInstalled(webApkPackageNames)
                                        || TwaValidator.isTwaInstalledForUrl(url);
                    } catch (Exception e) {
                        // Guard against unexpected PackageManager or binder errors so the callback
                        // always runs on the UI thread.
                    } finally {
                        PostTask.postTask(TaskTraits.UI_DEFAULT, callback.bind(isInstalled));
                    }
                });
    }

    /**
     * Returns a cache key for whether an app (WebAPK or TWA) is installed for {@code url}. It is
     * meant for callers, such as the omnibox install button, that cache the result of {@link
     * #queryIsAppInstalledForUrl} and keep it while the key stays the same. It is about installed
     * apps, not about whether the page is installable.
     *
     * <p>URLs with equal keys usually get the same {@link #isAppInstalledForUrl} result. There are
     * two exceptions: an app that is installed or removed in a way only PackageManager knows about,
     * and a TWA whose intent filters cover only some paths of the origin. So callers query again
     * when the URL changes. The key is the origin (TWAs are verified per origin), the number of
     * TWAs verified for the origin, and the sorted package names of registered WebAPKs whose scope
     * contains the URL. So a registry change that can make an app installed for the URL changes its
     * key. Makes no IPC calls. Must be called on the UI thread.
     *
     * <p>The TWA count is the number of delegate apps that {@link TwaValidator} checks. The key
     * does not use {@code mPermissionStore.hasOrigin()}, because WebAPK permission updates also add
     * their origin to the store.
     *
     * <p>Example keys, in the form "origin|TWA count|WebAPK package names":
     *
     * <ul>
     *   <li>"https://example.com|0|" for no app.
     *   <li>"https://example.com|0|org.chromium.webapk.a" for one in-scope WebAPK.
     *   <li>"https://example.com|2|org.chromium.webapk.a,org.chromium.webapk.b" for two TWAs and
     *       two in-scope WebAPKs.
     * </ul>
     *
     * @param url The page GURL to get the key for.
     * @return The key, or null if no app can be installed for the URL, e.g. for non-http(s) URLs.
     */
    public @Nullable String getAppInstallStateKeyForUrl(GURL url) {
        ThreadUtils.assertOnUiThread();
        Origin origin = getInstallableOrigin(url);
        if (origin == null) return null;
        int twaCount = mPermissionStore.getDelegateAppCount(origin);
        List<String> webApkPackageNames = getWebApkPackageNamesForUrl(url);
        Collections.sort(webApkPackageNames);
        return origin + "|" + twaCount + "|" + TextUtils.join(",", webApkPackageNames);
    }

    private static @Nullable Origin getInstallableOrigin(GURL url) {
        // Called on navigations, which include internal urls like about:blank or chrome://. Only
        // http(s) URLs can have an installed app, and TwaValidator uses Origin.createOrThrow(), so
        // bail out early for anything else.
        // Tab.getUrl() can be built from a raw string (pending load params or saved tab state),
        // so it can be invalid. This check also keeps getSpec() from asserting.
        if (GURL.isEmptyOrInvalid(url)) return null;
        return Origin.create(url.getSpec());
    }

    /**
     * Returns the package names of registered, not uninstalled WebAPKs whose scope contains {@code
     * url}. Does not check whether the packages are installed, so it makes no IPC calls.
     *
     * <p>Unlike {@link #hasAtLeastOneWebApkForOrigin(Origin)}, this matches at scope granularity so
     * that several WebAPKs installed on the same origin are told apart. Scope matching uses the
     * same predicate as WebApkVerifier.
     */
    private List<String> getWebApkPackageNamesForUrl(GURL url) {
        List<String> packageNames = new ArrayList<>();
        String urlSpec = url.getSpec();
        for (WebappDataStorage storage : mStorages.values()) {
            String scope = getWebApkScopeFromStorage(storage);
            if (scope.isEmpty()) continue;
            if (storage.getWebApkUninstallTimestamp() > 0) continue;
            if (!UrlUtilities.isUrlWithinScope(urlSpec, scope)) continue;

            String webApkPackageName = storage.getWebApkPackageName();
            if (webApkPackageName != null) packageNames.add(webApkPackageName);
        }
        return packageNames;
    }

    /**
     * Returns whether any of {@code packageNames} is installed. Makes IPC calls, and can be used on
     * any thread.
     */
    private static boolean isAnyPackageInstalled(List<String> packageNames) {
        for (String packageName : packageNames) {
            if (PackageUtils.isPackageInstalled(packageName)) return true;
        }
        return false;
    }

    /** Returns an array of all origins that have a WebAPK or TWA installed. */
    @CalledByNative
    public static @JniType("std::vector<std::string>") String[]
            getOriginsWithInstalledAppAsArray() {
        Set<String> origins = WebappRegistry.getInstance().getOriginsWithInstalledApp();
        String[] originsArray = new String[origins.size()];
        return origins.toArray(originsArray);
    }

    /**
     * Returns the list of WebAPK IDs with pending updates. Filters out WebAPKs which have been
     * uninstalled.
     */
    public List<String> findWebApksWithPendingUpdate() {
        List<String> webApkIdsWithPendingUpdate = new ArrayList<>();
        for (Map.Entry<String, WebappDataStorage> entry : mStorages.entrySet()) {
            WebappDataStorage storage = entry.getValue();
            String webApkPackageName = storage.getWebApkPackageName();
            assumeNonNull(webApkPackageName);
            if (!TextUtils.isEmpty(storage.getPendingUpdateRequestPath())
                    && PackageUtils.isPackageInstalled(webApkPackageName)) {
                webApkIdsWithPendingUpdate.add(entry.getKey());
            }
        }
        return webApkIdsWithPendingUpdate;
    }

    public void registerPendingWebApk(String manifestId, String packageName) {
        ThreadUtils.assertOnUiThread();
        mPendingManifestIdToPackageName.put(manifestId, packageName);
        notifyPendingAppInstallStatusChanged();
    }

    public void removePendingWebApk(String manifestId) {
        ThreadUtils.assertOnUiThread();
        if (mPendingManifestIdToPackageName.remove(manifestId) != null) {
            notifyPendingAppInstallStatusChanged();
        }
    }

    /** Returns whether there is a pending WebAPK installation for the given manifest ID. */
    public boolean isWebApkPending(@Nullable String manifestId) {
        if (manifestId == null) return false;
        return mPendingManifestIdToPackageName.containsKey(manifestId);
    }

    /** Returns whether a WebAPK with the given manifest ID was recently installed. */
    public boolean wasWebApkRecentlyInstalled(@Nullable String manifestId, long maxAgeMs) {
        if (manifestId == null) return false;

        String packageName = findWebApkWithManifestId(manifestId);
        if (packageName == null) return false;

        String webappId = WebappIntentUtils.getIdForWebApkPackage(packageName);
        WebappDataStorage storage = getWebappDataStorage(webappId);
        if (storage == null) return false;

        long registrationTime = storage.getLocalRegistrationTimestamp();
        long age = TimeUtils.currentTimeMillis() - registrationTime;
        return age < maxAgeMs;
    }

    /**
     * Returns the newest WebAPK PackageName whose manifestId matches the provided one. If multiple
     * WebAPKs match, the newest one is returned. It checks both pending installations and fully
     * registered apps. Returns null if no matches.
     *
     * @param manifestId The manifestId to search for.
     * @return The package name for the newest WebAPK, or null if one cannot be found.
     */
    public @Nullable String findWebApkWithManifestId(@Nullable String manifestId) {
        if (manifestId == null) return null;

        String pendingInstallPackageName = mPendingManifestIdToPackageName.get(manifestId);
        if (pendingInstallPackageName != null
                && !PENDING_PACKAGE_NAME_PLACEHOLDER.equals(pendingInstallPackageName)) {
            return pendingInstallPackageName;
        }

        String newestPackageName = null;
        long newestRegistrationTime = -1;
        for (WebappDataStorage storage : mStorages.values()) {
            if (!storage.getId().startsWith(WebApkConstants.WEBAPK_ID_PREFIX)) continue;
            if (storage.getWebApkUninstallTimestamp() > 0) continue;
            String registeredManifestId = storage.getWebApkManifestId();
            if (TextUtils.equals(manifestId, registeredManifestId)) {
                String packageName = storage.getWebApkPackageName();
                if (packageName == null || !PackageUtils.isPackageInstalled(packageName)) {
                    continue;
                }
                long registrationTime = storage.getLocalRegistrationTimestamp();
                if (registrationTime > newestRegistrationTime) {
                    newestRegistrationTime = registrationTime;
                    newestPackageName = packageName;
                }
            }
        }
        return newestPackageName;
    }

    /**
     * Returns the WebappDataStorage object whose manifestId matches the provided manifestId. Note:
     * this function skips any storage object associated with WebAPKs.
     *
     * @param manifestId The manifestId to search for.
     * @return The storage object for the WebAPK, or null if one cannot be found.
     */
    @Nullable WebappDataStorage getWebappDataStorageForManifestId(
            final @Nullable String manifestId) {
        if (TextUtils.isEmpty(manifestId)) return null;

        for (WebappDataStorage storage : mStorages.values()) {
            if (!storage.getId().startsWith(WebApkConstants.WEBAPK_ID_PREFIX)) continue;

            if (TextUtils.equals(storage.getWebApkManifestId(), manifestId)) {
                return storage;
            }
        }
        return null;
    }

    /** Returns the list of web app IDs which are written to SharedPreferences. */
    public static Set<String> getRegisteredWebappIdsForTesting() {
        // Wrap with unmodifiableSet to ensure it's never modified. See crbug.com/40448581.
        return Collections.unmodifiableSet(
                openSharedPreferences().getStringSet(KEY_WEBAPP_SET, Collections.emptySet()));
    }

    public void clearForTesting() {
        mPendingManifestIdToPackageName.clear();
        Iterator<Map.Entry<String, WebappDataStorage>> it = mStorages.entrySet().iterator();
        while (it.hasNext()) {
            it.next().getValue().delete();
            it.remove();
        }
        mPreferences.edit().putStringSet(KEY_WEBAPP_SET, mStorages.keySet()).apply();
    }

    /**
     * Deletes the data for all "old" web apps, as well as all WebAPKs that have been uninstalled in
     * the last month. "Old" web apps have not been opened by the user in the last 3 months, or have
     * had their last used time set to 0 by the user clearing their history. Cleanup is run, at
     * most, once a month.
     *
     * @param currentTime The current time which will be checked to decide if the task should be run
     *     and if a web app should be cleaned up.
     */
    public void unregisterOldWebapps(long currentTime) {
        if ((currentTime - mPreferences.getLong(KEY_LAST_CLEANUP, 0)) < FULL_CLEANUP_DURATION) {
            return;
        }

        boolean deleted = false;
        Iterator<Map.Entry<String, WebappDataStorage>> it = mStorages.entrySet().iterator();
        while (it.hasNext()) {
            Map.Entry<String, WebappDataStorage> entry = it.next();
            WebappDataStorage storage = entry.getValue();
            String webApkPackage = storage.getWebApkPackageName();
            if (webApkPackage != null) {
                if (!shouldDeleteStorageForWebApk(entry.getKey(), webApkPackage)) {
                    continue;
                }
            } else if ((currentTime - storage.getLastUsedTimeMs())
                    < WEBAPP_UNOPENED_CLEANUP_DURATION) {
                continue;
            }
            storage.delete();
            it.remove();
            deleted = true;
        }

        mPreferences
                .edit()
                .putLong(KEY_LAST_CLEANUP, currentTime)
                .putStringSet(KEY_WEBAPP_SET, mStorages.keySet())
                .apply();

        if (deleted) {
            notifyOriginsWithInstalledAppChanged();
        }
    }

    /**
     * Returns whether the {@link WebappDataStorage} should be deleted for the passed-in WebAPK
     * package.
     */
    private static boolean shouldDeleteStorageForWebApk(String id, String webApkPackageName) {
        // Prefix check that the key matches the current scheme instead of an old deprecated naming
        // scheme. This is necessary as we migrate away from the old naming scheme and garbage
        // collect.
        if (!id.startsWith(WebApkConstants.WEBAPK_ID_PREFIX)) return true;

        // Do not delete WebappDataStorage if we still need it for UKM logging.
        Set<String> webApkPackagesWithPendingUkm =
                ChromeSharedPreferences.getInstance()
                        .readStringSet(ChromePreferenceKeys.WEBAPK_UNINSTALLED_PACKAGES);
        if (webApkPackagesWithPendingUkm.contains(webApkPackageName)) return false;

        return !PackageUtils.isPackageInstalled(webApkPackageName);
    }

    public InstalledWebappPermissionStore getPermissionStore() {
        return mPermissionStore;
    }

    public void setPermissionStoreForTesting(InstalledWebappPermissionStore store) {
        var oldValue = mPermissionStore;
        mPermissionStore = store;
        ResettersForTesting.register(() -> mPermissionStore = oldValue);
    }

    /**
     * Deletes the data of all web apps whose url matches {@code urlFilter}.
     *
     * @param urlFilter The filter object to check URLs.
     */
    @VisibleForTesting
    void unregisterWebappsForUrlsImpl(UrlFilter urlFilter) {
        boolean deleted = false;
        Iterator<Map.Entry<String, WebappDataStorage>> it = mStorages.entrySet().iterator();
        while (it.hasNext()) {
            Map.Entry<String, WebappDataStorage> entry = it.next();
            WebappDataStorage storage = entry.getValue();
            if (urlFilter.matchesUrl(storage.getUrl())) {
                storage.delete();
                it.remove();
                deleted = true;
            }
        }

        if (mStorages.isEmpty()) {
            mPreferences.edit().clear().apply();
        } else {
            mPreferences.edit().putStringSet(KEY_WEBAPP_SET, mStorages.keySet()).apply();
        }

        if (deleted) {
            notifyOriginsWithInstalledAppChanged();
        }
    }

    @CalledByNative
    static void unregisterWebappsForUrls(UrlFilterBridge urlFilter) {
        WebappRegistry.getInstance().unregisterWebappsForUrlsImpl(urlFilter);
        urlFilter.destroy();
    }

    /**
     * Deletes the URL and scope, and sets the last used time to 0 for all web apps whose url
     * matches {@code urlFilter}.
     *
     * @param urlFilter The filter object to check URLs.
     */
    @VisibleForTesting
    void clearWebappHistoryForUrlsImpl(UrlFilter urlFilter) {
        for (WebappDataStorage storage : mStorages.values()) {
            if (urlFilter.matchesUrl(storage.getUrl())) {
                storage.clearHistory();
            }
        }
    }

    @CalledByNative
    static void clearWebappHistoryForUrls(UrlFilterBridge urlFilter) {
        WebappRegistry.getInstance().clearWebappHistoryForUrlsImpl(urlFilter);
        urlFilter.destroy();
    }

    private static SharedPreferences openSharedPreferences() {
        return ContextUtils.getApplicationContext()
                .getSharedPreferences(REGISTRY_FILE_NAME, Context.MODE_PRIVATE);
    }

    private void clearStoragesForTesting() {
        ThreadUtils.assertOnUiThread();
        mStorages.clear();
    }

    private void initStorages(@Nullable String idToInitialize) {
        Set<String> webapps = mPreferences.getStringSet(KEY_WEBAPP_SET, Collections.emptySet());
        boolean initAll = (idToInitialize == null || idToInitialize.isEmpty());
        // Only one full load is the first, so the WebAPK count is recorded once.
        boolean initializing = initAll && mIsInitialized.compareAndSet(false, true);
        if (initializing) {
            mPermissionStore.initStorage();
        }

        // This can run off the UI thread, and mStorages is not thread-safe, so do not read it
        // here. initStoragesOnUiThread() skips the storages that mStorages already has.
        List<Pair<String, WebappDataStorage>> initedStorages = new ArrayList<>();
        if (initAll) {
            for (String id : webapps) {
                // See crbug.com/40676347 for details on bug which caused this scenario to occur.
                if (id == null) {
                    id = "";
                }
                initedStorages.add(Pair.create(id, openStorage(id)));
            }
        } else {
            assumeNonNull(idToInitialize);
            if (webapps.contains(idToInitialize)) {
                initedStorages.add(Pair.create(idToInitialize, openStorage(idToInitialize)));
            }
        }

        PostTask.runOrPostTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    initStoragesOnUiThread(initedStorages, initializing);
                });
    }

    /**
     * Opens the storage of {@code id}. SharedPreferences load the file on another thread, and the
     * first read waits for that load. Off the UI thread, wait for the load here, so the UI thread
     * does not wait later, for example for the WebAPK count at the end of the first full load or
     * for the omnibox install state. On the UI thread, do not wait: some callers there do not read
     * the file right away, for example shortcut launches (the splash icon loads on a worker).
     */
    private static WebappDataStorage openStorage(String id) {
        WebappDataStorage storage = WebappDataStorage.open(id);
        if (!ThreadUtils.runningOnUiThread()) storage.getScope();
        return storage;
    }

    private void initStoragesOnUiThread(
            List<Pair<String, WebappDataStorage>> initedStorages, boolean isInitalizing) {
        ThreadUtils.assertOnUiThread();

        boolean added = false;
        for (Pair<String, WebappDataStorage> initedStorage : initedStorages) {
            // Keep the storage that mStorages has, because callers can hold it.
            if (mStorages.putIfAbsent(initedStorage.first, initedStorage.second) == null) {
                added = true;
            }
        }
        if (isInitalizing) {
            WebApkUmaRecorder.recordWebApksCount(getOriginsWithWebApk().size());
            mAreStoragesLoaded = true;
        }
        // On the first full load, notify also if nothing was added: observers wait for it.
        if (added || isInitalizing) {
            notifyOriginsWithInstalledAppChanged();
        }
    }

    /** Resolves the manifest ID for the given tab, falling back to the tab's URL if empty. */
    public static String getManifestIdOrUrl(Tab tab) {
        @Nullable WebContents webContents = tab.getWebContents();
        String manifestId =
                webContents != null ? AppBannerManager.maybeGetManifestId(webContents) : null;
        if (TextUtils.isEmpty(manifestId)) {
            manifestId = tab.getUrl().getSpec();
        }
        return manifestId;
    }
}
