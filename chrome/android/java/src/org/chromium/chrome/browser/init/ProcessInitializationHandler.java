// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.init;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.Intent;
import android.icu.text.PluralRules;
import android.os.Build;
import android.os.Process;
import android.text.format.DateUtils;

import androidx.annotation.CallSuper;
import androidx.annotation.WorkerThread;

import com.google.android.material.color.DynamicColors;

import org.jni_zero.CalledByNative;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.FileProviderUtils;
import org.chromium.base.FileUtils;
import org.chromium.base.Log;
import org.chromium.base.PathUtils;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.SysUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.task.ChainedTasks;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.AppHooks;
import org.chromium.chrome.browser.BrowserExitReasonTracker;
import org.chromium.chrome.browser.ChromeActivitySessionTracker;
import org.chromium.chrome.browser.ChromeStrictMode;
import org.chromium.chrome.browser.DeferredStartupHandler;
import org.chromium.chrome.browser.DevToolsServer;
import org.chromium.chrome.browser.FileProviderHelper;
import org.chromium.chrome.browser.accessibility.settings.AccessibilitySettingsBridge;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceManager;
import org.chromium.chrome.browser.app.bluetooth.BluetoothNotificationService;
import org.chromium.chrome.browser.app.flags.ChromeCachedFlags;
import org.chromium.chrome.browser.app.usb.UsbNotificationService;
import org.chromium.chrome.browser.backup.ChromeBackupAgentImpl;
import org.chromium.chrome.browser.bluetooth.BluetoothNotificationManager;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarkswidget.BookmarkWidgetProvider;
import org.chromium.chrome.browser.contacts_picker.ContactsPickerDelegateProvider;
import org.chromium.chrome.browser.content_capture.ContentCaptureHistoryDeletionObserver;
import org.chromium.chrome.browser.crash.CrashUploadCountStore;
import org.chromium.chrome.browser.crash.LogcatExtractionRunnable;
import org.chromium.chrome.browser.crash.MinidumpUploadServiceImpl;
import org.chromium.chrome.browser.download.DownloadManagerService;
import org.chromium.chrome.browser.download.OfflineContentAvailabilityStatusProvider;
import org.chromium.chrome.browser.feedback.FeedbackPolicyManager;
import org.chromium.chrome.browser.firstrun.TosDialogBehaviorSharedPrefInvalidator;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.history.HistoryDeletionBridge;
import org.chromium.chrome.browser.homepage.HomepageManager;
import org.chromium.chrome.browser.incognito.IncognitoTabLauncher;
import org.chromium.chrome.browser.language.GlobalAppLocaleController;
import org.chromium.chrome.browser.lifetime.ApplicationLifetime;
import org.chromium.chrome.browser.media.MediaCaptureNotificationServiceImpl;
import org.chromium.chrome.browser.media.MediaViewerUtils;
import org.chromium.chrome.browser.metrics.LaunchMetrics;
import org.chromium.chrome.browser.metrics.UmaUtils;
import org.chromium.chrome.browser.night_mode.GlobalNightModeStateProviderHolder;
import org.chromium.chrome.browser.notifications.NotificationUmaTracker;
import org.chromium.chrome.browser.notifications.TrampolineActivityTracker;
import org.chromium.chrome.browser.notifications.channels.ChannelsUpdater;
import org.chromium.chrome.browser.optimization_guide.OptimizationGuideBridge;
import org.chromium.chrome.browser.optimization_guide.OptimizationGuideBridgeFactory;
import org.chromium.chrome.browser.partnercustomizations.PartnerBrowserCustomizations;
import org.chromium.chrome.browser.pdf.PdfUtils;
import org.chromium.chrome.browser.photo_picker.DecoderService;
import org.chromium.chrome.browser.preferences.AllPreferenceKeyRegistries;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.SharedPreferencesMetrics;
import org.chromium.chrome.browser.prefs.LocalStatePrefs;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManagerImpl;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap.ProfileSelection;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileManagerUtils;
import org.chromium.chrome.browser.quickactionsearchwidget.QuickActionSearchWidgetProvider;
import org.chromium.chrome.browser.rlz.RevenueStats;
import org.chromium.chrome.browser.searchwidget.SearchWidgetProvider;
import org.chromium.chrome.browser.share.send_tab_to_self.OtherDevicesShortcutControllerFactory;
import org.chromium.chrome.browser.sync.SyncErrorNotifier;
import org.chromium.chrome.browser.tab.state.PersistedTabData;
import org.chromium.chrome.browser.tab.state.ShoppingPersistedTabData;
import org.chromium.chrome.browser.tabmodel.TabPersistentStoreImpl;
import org.chromium.chrome.browser.tips.TipsPromoHandlerRegistrar;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.browser.ui.bottombar.BottomBarEducationUtils;
import org.chromium.chrome.browser.ui.cars.DrivingRestrictionsManager;
import org.chromium.chrome.browser.ui.hats.SurveyClientFactory;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityPreferencesManager;
import org.chromium.chrome.browser.usb.UsbNotificationManager;
import org.chromium.chrome.browser.util.AfterStartupTaskUtils;
import org.chromium.chrome.browser.webapps.ChromeWebApkHost;
import org.chromium.chrome.browser.webapps.WebApkUninstallTracker;
import org.chromium.chrome.browser.webapps.WebappRegistry;
import org.chromium.components.background_task_scheduler.BackgroundTaskSchedulerFactory;
import org.chromium.components.browser_ui.accessibility.PageZoomUtils;
import org.chromium.components.browser_ui.photo_picker.DecoderServiceHost;
import org.chromium.components.browser_ui.share.ClipboardImageFileProvider;
import org.chromium.components.browser_ui.share.ShareImageFileUtils;
import org.chromium.components.content_capture.PlatformContentCaptureController;
import org.chromium.components.crash.browser.ChildProcessCrashObserver;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.minidump_uploader.CrashFileManager;
import org.chromium.components.optimization_guide.proto.HintsProto.OptimizationType;
import org.chromium.components.policy.CombinedPolicyProvider;
import org.chromium.components.policy.EnterpriseInfo;
import org.chromium.components.safe_browsing.SafeBrowsingApiBridge;
import org.chromium.components.supervised_user.ContentFiltersObserverBridge;
import org.chromium.components.webapps.AppBannerManager;
import org.chromium.components.webapps.AppDetailsDelegate;
import org.chromium.content_public.browser.ChildProcessLauncherHelper;
import org.chromium.content_public.browser.DeviceUtils;
import org.chromium.content_public.browser.SpeechRecognition;
import org.chromium.net.NetworkChangeNotifier;
import org.chromium.net.RegistrationPolicyApplicationStatus;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.accessibility.ApplicationStatusAccessibilityStateVisibilityManager;
import org.chromium.ui.base.Clipboard;
import org.chromium.ui.base.SelectFileDialog;
import org.chromium.ui.native_theme.OsSettingsProviderAndroidBridge;
import org.chromium.url.GURL;
import org.chromium.window.WindowApiCheck;

import java.io.File;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Date;
import java.util.List;
import java.util.Locale;

/**
 * Handles the initialization dependencies of the browser process. This is meant to handle the
 * initialization that is not tied to any particular Activity, and the logic that should only be
 * triggered a single time for the lifetime of the browser process.
 */
@NullMarked
public class ProcessInitializationHandler {
    private static final String TAG = "ProcessInitHandler";

    private static final String DEV_TOOLS_SERVER_SOCKET_PREFIX = "chrome";

    /** Prevents race conditions when deleting snapshot database. */
    private static final Object SNAPSHOT_DATABASE_LOCK = new Object();

    private static final String SNAPSHOT_DATABASE_NAME = "snapshots.db";

    /**
     * Directory name MostVisitedSitesMetadataUtils passed to Context.getDir() for its tile cache.
     */
    private static final String TOP_SITES_CACHE_DIRECTORY_NAME = "top_sites";

    private static @MonotonicNonNull ProcessInitializationHandler sInstance;

    private boolean mInitializedPreNative;
    private boolean mInitializedPreNativeLibraryLoad;
    private boolean mInitializedPostNative;
    private boolean mInitializedPostNativeFollowingActivityInit;
    private boolean mInitializedDeferredStartupTasks;
    private boolean mNetworkChangeNotifierInitializationComplete;

    private @MonotonicNonNull DevToolsServer mDevToolsServer;

    private final ProfileKeyedMap<Boolean> mStartupProfileTasksCompleted =
            new ProfileKeyedMap<>(
                    ProfileSelection.REDIRECTED_TO_ORIGINAL,
                    ProfileKeyedMap.noRequiredCleanupAction());

    /**
     * @return The ProcessInitializationHandler for use during the lifetime of the browser process.
     */
    public static ProcessInitializationHandler getInstance() {
        ThreadUtils.checkUiThread();
        if (sInstance == null) {
            ProcessInitializationHandler instance =
                    ServiceLoaderUtil.maybeCreate(ProcessInitializationHandler.class);
            if (instance == null) {
                instance = new ProcessInitializationHandler();
            }
            sInstance = instance;
        }
        return sInstance;
    }

    /**
     * Initializes the dependencies that are required and used before native library loading.
     *
     * <p>If a dependency should be initialized early but only is utilizes when the native library
     * has been loaded, then add that dependency in {@link
     * #handlePreNativeLibraryLoadInitialization()}.
     *
     * <p>Adding anything expensive to this must be avoided as it would delay the Chrome startup
     * path.
     *
     * <p>All entry points that do not rely on {@link ChromeBrowserInitializer} must call this on
     * startup.
     */
    public final void initializePreNative() {
        try (TraceEvent _ =
                TraceEvent.scoped("ProcessInitializationHandler.initializePreNative()")) {
            ThreadUtils.checkUiThread();
            if (mInitializedPreNative) return;
            handlePreNativeInitialization();
            mInitializedPreNative = true;
        }
    }

    /** Performs the shared class initialization. */
    @CallSuper
    protected void handlePreNativeInitialization() {
        ChromeCachedFlags.getInstance().setFullListOfFlags();

        PostTask.setShutdownPostTaskPreNativeThreadPoolEnabled(
                ChromeFeatureList.sShutdownPreNativeThreadPoolAfterStartup.isEnabled());
    }

    /**
     * Initializes the dependencies that must occur before native library has been loaded.
     *
     * <p>Adding anything expensive to this must be avoided as it would delay the Chrome startup
     * path.
     *
     * <p>All entry points that do not rely on {@link ChromeBrowserInitializer} must call this on
     * startup.
     */
    public final void initializePreNativeLibraryLoad() {
        try (TraceEvent _ =
                TraceEvent.scoped(
                        "ProcessInitializationHandler.initializePreNativeLibraryLoad()")) {
            ThreadUtils.checkUiThread();
            if (mInitializedPreNativeLibraryLoad) return;
            handlePreNativeLibraryLoadInitialization();
            mInitializedPreNativeLibraryLoad = true;
        }
    }

    /**
     * Performs the shared class initialization of dependencies that need to be initialized
     * immediately before native library loading and initialization.
     */
    @CallSuper
    protected void handlePreNativeLibraryLoadInitialization() {
        new Thread(SafeBrowsingApiBridge::ensureSafetyNetApiInitialized).start();
        new Thread(SafeBrowsingApiBridge::initSafeBrowsingApi).start();

        // Ensure critical files are available, so they aren't blocked on the file-system
        // behind long-running accesses in next phase.
        // Don't do any large file access here!
        ChromeStrictMode.configureStrictMode();
        ChromeWebApkHost.init();

        // In ENABLE_ASSERTS builds, initialize SharedPreferences key registry checking.
        if (BuildConfig.ENABLE_ASSERTS) {
            AllPreferenceKeyRegistries.initializeKnownRegistries();
        }
        // Time this call takes in background from test devices:
        // - Pixel 2: ~10 ms
        // - Nokia 1 (Android Go): 20-200 ms
        warmUpSharedPrefs();
        // Pre-warm the primary downloads directory off the UI thread before native loads so
        // post-native callers hit the cached path instead of blocking on StorageManager Binder IPC.
        // Uses USER_VISIBLE_MAY_BLOCK so the task is not startup-fenced if migrated to the native
        // ThreadPool before running.
        PostTask.postTask(TaskTraits.USER_VISIBLE_MAY_BLOCK, PathUtils::getDownloadsDirectory);
        if (ChromeFeatureList.sAndroidPrewarmPluralRules.isEnabled()) {
            // Pre-warm ICU plural rules off the UI thread so startup getQuantityString() calls hit
            // ICU's cache. Call PluralRules directly because getQuantityString() holds the static
            // ResourcesImpl lock.
            PostTask.postTask(
                    TaskTraits.USER_VISIBLE_MAY_BLOCK,
                    () -> PluralRules.forLocale(Locale.getDefault()));
        }
        ContentFiltersObserverBridge.warmUp();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU
                && ChromeFeatureList.sClankStartupTabOptimizations.isEnabled()) {
            PostTask.postTask(TaskTraits.USER_VISIBLE, WindowApiCheck::isAvailable);
        }

        DeviceUtils.updateDeviceSpecificUserAgentSwitch(ContextUtils.getApplicationContext());
        // ChromeLifetimeController is pure Java and safe to initialize pre-native so that
        // ApplicationLifetime.terminate() always has an active observer.
        ChromeLifetimeController.initialize();
        ApplicationStatus.registerStateListenerForAllActivities(
                (_, newState) -> {
                    if (newState == ActivityState.CREATED || newState == ActivityState.DESTROYED) {
                        maybeTerminateForLocaleChange(/* forceKill= */ false);
                    }
                });
    }

    /**
     * Checks whether the default locale has changed since early native initialization froze {@code
     * VariationsFieldTrialCreator::application_locale_}. If so, restarts or kills the process to
     * prevent {@code VariationsService::EnsureLocaleEquals()} crashes (https://crbug.com/591092637)
     * and stale natively-loaded resources (http://crbug.com/41215786). Returns {@code false} when
     * {@link InitializeFeatureList#getInitialLocale()} is {@code null} (e.g., {@code
     * --disable-native-initialization} or tests without early native init).
     *
     * @param forceKill If true, skips the app-locale override check and always kills via {@link
     *     Process#killProcess} rather than restarting (used right before native LoadLocalState() to
     *     prevent EnsureLocaleEquals() crashes; requires early native init to have captured {@link
     *     InitializeFeatureList#getInitialLocale()}).
     * @return Whether process termination/restart was triggered.
     */
    @CalledByNative
    static boolean maybeTerminateForLocaleChange(boolean forceKill) {
        ThreadUtils.checkUiThread();
        // When the app locale is overridden a change in system locale will not affect Chrome's UI
        // language. There is a race condition where the initial locale may not equal the
        // overridden default locale (https://crbug.com/40188103).
        if (!forceKill && GlobalAppLocaleController.getInstance().isOverridden()) return false;
        Locale initialLocale = InitializeFeatureList.getInitialLocale();
        // Can be null when early native init is skipped (e.g. --disable-native-initialization
        // tests), but must be initialized before forceKill is invoked from native.
        if (initialLocale == null) {
            assert !forceKill;
            return false;
        }
        if (initialLocale.equals(Locale.getDefault())) return false;

        // See http://crbug.com/545907093 for why we restart when the user changes the locale
        // within Chrome.
        if (!forceKill
                && ApplicationLifetime.shouldRestartForLocaleSwitch()
                && ChromeBrowserInitializer.getInstance().isFullBrowserInitialized()) {
            Log.e(TAG, "Restarting process because of settings locale change.");
            ApplicationLifetime.terminate(/* restart= */ true);
        } else {
            // Ideally we would restart the process, but killing avoids risking an infinite
            // restart loop when native startup has not completed.
            Log.e(TAG, "Killing process because of OS locale change.");
            Process.killProcess(Process.myPid());
        }
        return true;
    }

    /**
     * Pre-load shared prefs to avoid being blocked on the disk access async task in the future.
     * Running in an AsyncTask as pre-loading itself may cause I/O.
     */
    private void warmUpSharedPrefs() {
        PostTask.postTask(
                TaskTraits.BEST_EFFORT_MAY_BLOCK, DownloadManagerService::warmUpSharedPrefs);
    }

    /**
     * Sets up the background thread pool field trial after native has been loaded and before
     * startChromeBrowserProcessesAsync or startChromeBrowserProcessesSync is called. This ensures
     * that the command line flags are setup before ContentMainRunner is initialized.
     */
    public final void onPostNativeStartup() {
        InitializeFeatureList.setupBackgroundThreadPoolFieldTrial();
    }

    /**
     * Enqueues tasks that should be run before any Activity (or similar Android entry point) begins
     * their respective post native initialization.
     *
     * <p>There is no guarantee that these tasks are completed, so each task should individually
     * track their own corresponding completeness status and ensure subsequent calls only run the
     * required work.
     *
     * @param tasks The ordered list of startup tasks to be run.
     * @param minimalBrowserMode Whether this is being started in minimal mode.
     */
    public final void enqueuePostNativeTasksToRunBeforeActivityNativeInit(
            ChainedTasks tasks, boolean minimalBrowserMode) {
        ThreadUtils.checkUiThread();

        // If full browser process is not going to be launched, it is up to individual service to
        // launch its required components.
        if (!minimalBrowserMode && !mInitializedPostNative) {
            tasks.add(
                    TaskTraits.UI_DEFAULT,
                    () -> {
                        if (mInitializedPostNative) return;
                        handlePostNativeInitialization();
                        mInitializedPostNative = true;
                    });
        }

        if (!mNetworkChangeNotifierInitializationComplete) {
            tasks.add(TaskTraits.UI_DEFAULT, this::initNetworkChangeNotifier);
        }
    }

    /**
     * Enqueues tasks that should be run after any Activity (or similar Android entry point)
     * completes their respective post native initialization.
     *
     * <p>There is no guarantee that these tasks are completed, so each task should individually
     * track their own corresponding completeness status and ensure subsequent calls only run the
     * required work.
     *
     * @param tasks The ordered list of startup tasks to be run.
     */
    public final void enqueuePostNativeTasksToRunAfterActivityNativeInit(ChainedTasks tasks) {
        if (!mInitializedPostNativeFollowingActivityInit) {
            tasks.add(
                    TaskTraits.UI_DEFAULT,
                    () -> {
                        if (mInitializedPostNativeFollowingActivityInit) return;
                        handlePostNativeInitializationFollowingActivityInit();
                        mInitializedPostNativeFollowingActivityInit = true;
                    });
        }
    }

    /** Performs the post native initialization. */
    @CallSuper
    protected void handlePostNativeInitialization() {
        // Must run before cacheNativeFlags() overwrites this start's cached bottom bar params.
        // TODO(crbug.com/582747594): Remove once AndroidBottomBar is enabled by default.
        BottomBarConfigUtils.cacheStartupFlags();
        // Triggered early in post native startup to allow any flags that have not be accessed to
        // use the most up to date flag state from the server
        // (see ChromeCachedFlags#cacheNativeFlags for more details).
        ChromeCachedFlags.getInstance().cacheNativeFlags();

        if (ApplicationStatus.hasVisibleActivities()
                && ChromeFeatureList.isEnabled(
                        ChromeFeatureList.ANDROID_PREWARM_ACCESSIBILITY_STATE)) {
            AccessibilityState.warmUp();
        }

        ChromeActivitySessionTracker.getInstance().initializeWithNative();
        ProfileManagerUtils.removeSessionCookiesForAllProfiles();
        AppBannerManager.setAppDetailsDelegate(
                assumeNonNull(ServiceLoaderUtil.maybeCreate(AppDetailsDelegate.class)));
        Clipboard.getInstance().setImageFileProvider(new ClipboardImageFileProvider());

        DecoderServiceHost.setIntentSupplier(
                () -> new Intent(ContextUtils.getApplicationContext(), DecoderService.class));

        SelectFileDialog.setPhotoPickerDelegate(new PhotoPickerDelegateImpl());

        ContactsPickerDelegateProvider.initialize();

        SearchActivityPreferencesManager.onNativeLibraryReady();

        PrivacyPreferencesManagerImpl.getInstance().onNativeInitialized();

        // Give BookmarkModel a provider of PartnerBookmark.BookmarkIterator so that
        // PartnerBookmarksShim can be loaded lazily when BookmarkModel is needed.
        BookmarkModel.setPartnerBookmarkIteratorProvider(
                AppHooks.get()::requestPartnerBookmarkIterator);

        List<Profile> profiles = ProfileManager.getLoadedProfiles();
        assert !profiles.isEmpty()
                : "At least one Profile should be loaded before post native init.";
        for (Profile profile : profiles) {
            handleProfileDependentPostNativeInitialization(profile);
        }
        ProfileManager.addObserver(
                new ProfileManager.Observer() {
                    @Override
                    public void onProfileAdded(Profile profile) {
                        if (profile.isOffTheRecord()) return;
                        handleProfileDependentPostNativeInitialization(profile);
                    }

                    @Override
                    public void onProfileDestroyed(Profile profile) {}
                });

        // When the NTB WebUI is enabled this already ran from native PreProfileInit, in which case
        // it is a no-op.
        pushInitialOsThemeSettings();
        GlobalNightModeStateProviderHolder.getInstance()
                .addObserver(
                        () -> {
                            boolean isDark =
                                    GlobalNightModeStateProviderHolder.getInstance()
                                            .isInNightMode();
                            OsSettingsProviderAndroidBridge.setPreferredColorScheme(isDark);
                        });

        if (DeviceInfo.isAutomotive()) {
            DrivingRestrictionsManager.initialize();
        }

        // Initialize UMA settings for survey component.
        SurveyClientFactory.initialize(PrivacyPreferencesManagerImpl.getInstance());

        AppHooks.get().registerPolicyProviders(CombinedPolicyProvider.get());
        SpeechRecognition.initialize();
        TrampolineActivityTracker.getInstance().onNativeInitialized();

        // Register feature-owned tips promo handlers before any activity can show a tips promo or
        // schedule a tips notification.
        TipsPromoHandlerRegistrar.registerAll();

        if (GlicEnabling.isEnabledByFlags()) {
            ActorForegroundServiceManager.initialize();
        }
    }

    /**
     * Pushes the initial night mode and system accent color to the native OS settings provider.
     * Idempotent: repeated calls with unchanged values don't notify native observers.
     */
    @CalledByNative
    static void pushInitialOsThemeSettings() {
        OsSettingsProviderAndroidBridge.setPreferredColorScheme(
                GlobalNightModeStateProviderHolder.getInstance().isInNightMode());
        if (DynamicColors.isDynamicColorAvailable()) {
            OsSettingsProviderAndroidBridge.registerSystemAccentColorObserver();
        }
    }

    /**
     * Handles additional post native initialization that should be run after the triggering
     * Activity (or other Android entry point) has completed their native init.
     */
    @CallSuper
    protected void handlePostNativeInitializationFollowingActivityInit() {
        FileProviderUtils.setFileProviderUtil(new FileProviderHelper());

        // When a child process crashes, search for the most recent minidump for the child's process
        // ID and attach a logcat to it. Then upload it to the crash server. Note that the logcat
        // extraction might fail. This is ok; in that case, the minidump will be found and uploaded
        // upon the next browser launch.
        ChildProcessCrashObserver.registerCrashCallback(
                (pid, extraLogs) -> {
                    CrashFileManager crashFileManager =
                            new CrashFileManager(
                                    ContextUtils.getApplicationContext().getCacheDir());

                    File minidump = crashFileManager.getMinidumpSansLogcatForPid(pid);
                    if (minidump != null) {
                        AsyncTask.THREAD_POOL_EXECUTOR.execute(
                                new LogcatExtractionRunnable(minidump, extraLogs));
                    } else {
                        Log.e(TAG, "Missing dump for child %d", pid);
                    }
                });

        UmaUtils.recordBackgroundRestrictions();

        // Needed for field trial metrics to be properly collected in minimal browser mode.
        ChromeCachedFlags.getInstance().cacheMinimalBrowserFlags();

        DeferredStartupHandler.getInstance()
                .addDeferredTask(
                        () -> {
                            SearchWidgetProvider.initialize();
                            QuickActionSearchWidgetProvider.initialize();
                        });
    }

    public final void initNetworkChangeNotifier() {
        if (mNetworkChangeNotifierInitializationComplete) return;
        mNetworkChangeNotifierInitializationComplete = true;

        ThreadUtils.assertOnUiThread();
        TraceEvent.begin("NetworkChangeNotifier.init");
        // Enable auto-detection of network connectivity state changes.
        NetworkChangeNotifier.init();
        NetworkChangeNotifier.setAutoDetectConnectivityState(
                new RegistrationPolicyApplicationStatus());
        TraceEvent.end("NetworkChangeNotifier.init");
    }

    /**
     * Handle per-{@link Profile} post native initialization.
     *
     * <p>This will be called for each non-incognito {@link Profile} that is loaded and initialized.
     */
    @CallSuper
    protected void handleProfileDependentPostNativeInitialization(Profile profile) {
        HistoryDeletionBridge.getForProfile(profile)
                .addObserver(
                        new ContentCaptureHistoryDeletionObserver(
                                () ->
                                        assumeNonNull(
                                                PlatformContentCaptureController.getInstance())));
        PageZoomUtils.recordFeatureUsage(profile);
        RecordHistogram.recordBooleanHistogram(
                AccessibilitySettingsBridge.ACCESSIBILITY_CARET_BROWSING_ENABLED_HISTOGRAM,
                AccessibilitySettingsBridge.isCaretBrowsingEnabled(profile));
        // TODO(crbug.com/582747594): Remove once AndroidBottomBar is enabled by default.
        BottomBarConfigUtils.maybePinDefaultUserEnabled(profile);
        BottomBarEducationUtils.maybeBackfillEducationSeen(profile);
    }

    /**
     * Handle application level deferred startup tasks that can be lazily done after all the
     * necessary initialization has been completed. Should only be triggered once per browser
     * process lifetime. Any calls requiring network access should probably go here.
     *
     * <p>Keep these tasks short and break up long tasks into multiple smaller tasks, as they run on
     * the UI thread and are blocking. Remember to follow RAIL guidelines, as much as possible, and
     * that most devices are quite slow, so leave enough buffer.
     *
     * @param profile The profile associated with deferred startup.
     */
    public final void initializeDeferredStartupTasks(Profile profile) {
        ThreadUtils.checkUiThread();
        if (mInitializedDeferredStartupTasks) return;
        mInitializedDeferredStartupTasks = true;

        DeferredStartupHandler deferredStartupHandler = DeferredStartupHandler.getInstance();
        List<Runnable> deferredTasks = new ArrayList<>();
        addPerApplicationStartupDeferredTasks(deferredTasks, profile);
        deferredStartupHandler.addDeferredTasks(deferredTasks);
    }

    /**
     * Handle per-profile level deferred startup tasks that can be lazily done after all the
     * necessary initialization has been completed. Should only be triggered once per profile
     * lifetime. Any calls requiring network access should probably go here.
     *
     * @param profile The Profile associated with the startup tasks.
     * @see #initializeDeferredStartupTasks(Profile) for timing considerations.
     */
    public final void initializeProfileDependentDeferredStartupTasks(Profile profile) {
        ThreadUtils.checkUiThread();

        // Ignore the return value as ProfileKeyedMap is used to track that these actions are
        // handled at most once per Profile.
        mStartupProfileTasksCompleted.getForProfile(
                profile, this::handlePerProfileDeferredStartupTasksInitialization);
    }

    private boolean handlePerProfileDeferredStartupTasksInitialization(Profile profile) {
        DeferredStartupHandler deferredStartupHandler = DeferredStartupHandler.getInstance();
        List<Runnable> deferredTasks = new ArrayList<>();
        addPerProfileStartupDeferredTasks(profile, deferredTasks);
        deferredStartupHandler.addDeferredTasks(deferredTasks);

        return true; // Return a non-null value to ensure ProfileKeyedMap tracks this was completed.
    }

    /**
     * Adds all the deferred startup tasks that should be called exactly once for the lifetime of
     * the application.
     *
     * @param tasks The list where new tasks should be added.
     * @param profile The profile associated with deferred startup.
     */
    @CallSuper
    protected void addPerApplicationStartupDeferredTasks(List<Runnable> tasks, Profile profile) {
        tasks.add(
                () -> {
                    BrowserExitReasonTracker.initForegroundBrowserProcess();

                    initAsyncDiskTask();

                    AfterStartupTaskUtils.setStartupComplete();

                    PartnerBrowserCustomizations.getInstance()
                            .setOnInitializeAsyncFinished(
                                    () -> {
                                        if (profile.shutdownStarted()) return;
                                        HomepageManager homepageManager =
                                                HomepageManager.getForProfile(profile);
                                        GURL homepageGurl =
                                                homepageManager.getHomepageGurl(
                                                        profile.isOffTheRecord());
                                        LaunchMetrics.recordHomePageLaunchMetrics(
                                                homepageManager.isHomepageEnabled(),
                                                UrlUtilities.isNtpUrl(homepageGurl),
                                                homepageGurl);
                                    });

                    ShareImageFileUtils.clearSharedImages();

                    SelectFileDialog.clearCapturedCameraFiles();

                    if (ChannelsUpdater.getInstance().shouldUpdateChannels()) {
                        initChannelsAsync();
                    }
                });

        tasks.add(
                () -> {
                    // Clear notifications that existed when Chrome was last killed.
                    MediaCaptureNotificationServiceImpl.clearMediaNotifications();
                    BluetoothNotificationManager.clearBluetoothNotifications(
                            BluetoothNotificationService.class);
                    UsbNotificationManager.clearUsbNotifications(UsbNotificationService.class);

                    startBindingManagementIfNeeded();
                });

        tasks.add(() -> NotificationUmaTracker.getInstance().recordStartupMetrics());

        tasks.add(
                () -> {
                    if (profile.shutdownStarted()) return;
                    HomepageManager homepageManager = HomepageManager.getForProfile(profile);
                    homepageManager.recordHomepageButtonStatus();
                    homepageManager.recordHomepageLocationTypeIfEnabled();
                });

        // Record the saved restore state in a histogram
        tasks.add(ChromeBackupAgentImpl::recordRestoreHistogram);

        tasks.add(RevenueStats::getInstance);

        tasks.add(
                () -> {
                    mDevToolsServer =
                            new DevToolsServer(
                                    DEV_TOOLS_SERVER_SOCKET_PREFIX, LocalStatePrefs.get());
                    mDevToolsServer.setRemoteDebuggingEnabled(
                            true, DevToolsServer.Security.ALLOW_DEBUG_PERMISSION);
                });

        tasks.add(() -> BackgroundTaskSchedulerFactory.getScheduler().doMaintenance());

        tasks.add(PdfUtils::updatePdfLauncherActivityEnabled);
        tasks.add(MediaViewerUtils::updateMediaLauncherActivityEnabled);

        tasks.add(WebApkUninstallTracker::runDeferredTasks);

        tasks.add(OfflineContentAvailabilityStatusProvider::getInstance);
        tasks.add(() -> EnterpriseInfo.getInstance().logDeviceEnterpriseInfo());
        tasks.add(TosDialogBehaviorSharedPrefInvalidator::refreshSharedPreferenceIfTosSkipped);
        tasks.add(
                () -> {
                    GlobalAppLocaleController.getInstance().maybeSetupLocaleManager();
                    GlobalAppLocaleController.getInstance().recordOverrideLanguageMetrics();
                });
        tasks.add(PersistedTabData::onDeferredStartup);

        // Asynchronously query system accessibility state so it is ready for clients.
        tasks.add(
                () -> {
                    AccessibilityState.initializeOnStartup(
                            new ApplicationStatusAccessibilityStateVisibilityManager());
                });
        tasks.add(TabPersistentStoreImpl::onDeferredStartup);
    }

    /**
     * Adds all the deferred startup tasks that should be called exactly once for the lifetime of a
     * profile.
     *
     * @param profile The profile triggering the startup tasks.
     * @param tasks The list where new tasks should be added.
     */
    @CallSuper
    protected void addPerProfileStartupDeferredTasks(Profile profile, List<Runnable> tasks) {
        // TODO(crbug.com/40254448): Determine how IncognitoTabLauncher should support multiple
        // concurrent profiles. Currently, the enabled state will change based on the Profile
        // initialization order.
        tasks.add(() -> IncognitoTabLauncher.updateComponentEnabledState(profile));

        // SyncErrorNotifier must be explicitly initialized.
        // TODO(crbug.com/40736034): Move the initializations elsewhere.
        tasks.add(() -> SyncErrorNotifier.getForProfile(profile));

        // Initialize the OtherDevicesShortcutController.
        tasks.add(() -> OtherDevicesShortcutControllerFactory.getForProfile(profile));

        tasks.add(
                () -> {
                    OptimizationGuideBridge optimizationGuideBridge =
                            OptimizationGuideBridgeFactory.getForProfile(profile);
                    if (optimizationGuideBridge != null) {
                        // OptimizationTypes which we give a guarantee will be registered when we
                        // pass the onDeferredStartup() signal to OptimizationGuide.
                        optimizationGuideBridge.registerOptimizationTypes(
                                List.of(OptimizationType.PRICE_TRACKING));
                        optimizationGuideBridge.onDeferredStartup();
                    }
                    // TODO(crbug.com/40236066) Move to PersistedTabData.onDeferredStartup
                    if (PriceTrackingFeatures.isPriceAnnotationsEligible(profile)) {
                        ShoppingPersistedTabData.onDeferredStartup();
                    }
                });

        tasks.add(() -> FeedbackPolicyManager.getInstance().onFinishNativeInitialization(profile));
    }

    private void initChannelsAsync() {
        PostTask.postTask(
                TaskTraits.BEST_EFFORT_MAY_BLOCK,
                () -> ChannelsUpdater.getInstance().updateChannels());
    }

    private void initAsyncDiskTask() {
        new AsyncTask<Void>() {
            /**
             * The threshold after which it's no longer appropriate to try to attach logcat output
             * to a minidump file.
             *
             * <p>Note: This threshold of 12 hours was chosen fairly imprecisely, based on the
             * following intuition: On the one hand, Chrome can only access its own logcat output,
             * so the most recent lines should be relevant when available. On a typical device,
             * multiple hours of logcat output are available. On the other hand, it's important to
             * provide an escape hatch in case the logcat extraction code itself crashes, as
             * described in the doesCrashMinidumpNeedLogcat() documentation. Since this is a fairly
             * small and relatively frequently-executed piece of code, crashes are expected to be
             * unlikely; so it's okay for the escape hatch to be hard to use -- it's intended as an
             * extreme last resort.
             */
            private static final long LOGCAT_RELEVANCE_THRESHOLD_IN_HOURS = 12;

            @Override
            protected Void doInBackground() {
                try {
                    TraceEvent.begin("ChromeBrowserInitializer.onDeferredStartup.doInBackground");
                    initCrashReporting();

                    // Initialize the WebappRegistry if it's not already initialized. Must be in
                    // async task due to shared preferences disk access on N.
                    WebappRegistry.getInstance();

                    // Force a widget refresh in order to wake up any possible zombie widgets.
                    // This is needed to ensure the right behavior when the process is suddenly
                    // killed.
                    BookmarkWidgetProvider.refreshAllWidgets();

                    removeSnapshotDatabase();
                    removeTopSitesCacheDirectory();

                    // Warm up all web app shared prefs. This must be run after the WebappRegistry
                    // instance is initialized.
                    WebappRegistry.warmUpSharedPrefs();

                    SharedPreferencesMetrics.recordAppSharedPreferencesMetrics();

                    return null;
                } finally {
                    TraceEvent.end("ChromeBrowserInitializer.onDeferredStartup.doInBackground");
                }
            }

            @Override
            protected void onPostExecute(Void params) {
                // Must be run on the UI thread after the WebappRegistry has been completely warmed.
                WebappRegistry.getInstance().unregisterOldWebapps(System.currentTimeMillis());
            }

            /**
             * Initializes the crash reporting system. More specifically, enables the crash
             * reporting system if it is user-permitted, and initiates uploading of any pending
             * crash reports. Also updates some UMA metrics and performs cleanup in the local crash
             * minidump storage directory.
             */
            private void initCrashReporting() {
                // Crash reports can be uploaded as part of a background service even while the main
                // Chrome activity is not running, and hence regular metrics reporting is not
                // possible. Instead, metrics are temporarily written to prefs; export those prefs
                // to UMA metrics here.
                MinidumpUploadServiceImpl.storeBreakpadUploadStatsInUma(
                        CrashUploadCountStore.getInstance());

                // Likewise, this is a good time to process and clean up any pending or stale crash
                // reports left behind by previous runs.
                CrashFileManager crashFileManager =
                        new CrashFileManager(ContextUtils.getApplicationContext().getCacheDir());
                crashFileManager.cleanOutAllNonFreshMinidumpFiles();

                // ANR collection is only available on R+.
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    crashFileManager.collectAndWriteAnrs();
                }
                // Next, identify any minidumps that lack logcat output, and are too old to add
                // logcat output to. Mark these as ready for upload. If there is a fresh minidump
                // that still needs logcat output to be attached, stash it for now.
                File minidumpMissingLogcat = processMinidumpsSansLogcat(crashFileManager);

                // Now, upload all pending crash reports that are not still in need of logcat data.
                File[] minidumps =
                        crashFileManager.getMinidumpsReadyForUpload(
                                MinidumpUploadServiceImpl.MAX_TRIES_ALLOWED);
                if (minidumps.length > 0) {
                    Log.i(
                            TAG,
                            "Attempting to upload %d accumulated crash dumps.",
                            minidumps.length);
                    MinidumpUploadServiceImpl.scheduleUploadJob();
                }

                // Finally, if there is a minidump that still needs logcat output to be attached, do
                // so now. Note: It's important to do this strictly after calling
                // |crashFileManager.getMinidumpsReadyForUpload()|. Otherwise, there is a race
                // between appending the logcat and getting the results from that call, as the
                // minidump will be renamed to be a valid file for upload upon logcat extraction
                // success.
                if (minidumpMissingLogcat != null) {
                    // Note: When using the JobScheduler API to schedule uploads, this call might
                    // result in a duplicate request to schedule minidump uploads -- if the call
                    // succeeds, and there were also other pending minidumps found above. This is
                    // fine; the job scheduler is robust to such duplicate calls.
                    AsyncTask.THREAD_POOL_EXECUTOR.execute(
                            new LogcatExtractionRunnable(
                                    minidumpMissingLogcat, Collections.emptyList()));
                }
            }

            /**
             * Process all pending minidump files that lack logcat output. As a simplifying
             * assumption, assume that logcat output would only be relevant to the most recent
             * pending minidump, if there are multiple. As of Chrome version 58, about 50% of
             * startups that had *any* pending minidumps had at least one pending minidump without
             * any logcat output. About 5% had multiple minidumps without any logcat output.
             *
             * <p>TODO(isherman): This is the simplest approach to resolving the complexity of
             * correctly attributing logcat output to the correct crash. However, it would be better
             * to attach logcat output to each minidump file that lacks it, if the relevant output
             * is still available. We can look at timestamps to correlate logcat lines with the
             * minidumps they correspond to.
             *
             * @return A single fresh minidump that should have logcat attached to it, or null if no
             *     such minidump exists.
             */
            private @Nullable File processMinidumpsSansLogcat(CrashFileManager crashFileManager) {
                File[] minidumpsSansLogcat = crashFileManager.getMinidumpsSansLogcat();

                // If there are multiple minidumps present that are missing logcat output, only
                // append it to the most recent one. Upload the rest as-is.
                if (minidumpsSansLogcat.length > 1) {
                    for (int i = 1; i < minidumpsSansLogcat.length; ++i) {
                        CrashFileManager.trySetReadyForUpload(minidumpsSansLogcat[i]);
                    }
                }

                // Try to identify a single fresh minidump that should have logcat output appended
                // to it.
                if (minidumpsSansLogcat.length > 0) {
                    File mostRecentMinidumpSansLogcat = minidumpsSansLogcat[0];
                    if (doesCrashMinidumpNeedLogcat(mostRecentMinidumpSansLogcat)) {
                        return mostRecentMinidumpSansLogcat;
                    } else {
                        CrashFileManager.trySetReadyForUpload(mostRecentMinidumpSansLogcat);
                    }
                }
                return null;
            }

            /**
             * Returns whether or not it's appropriate to try to extract recent logcat output and
             * include that logcat output alongside the given {@code minidump} in a crash report.
             * Logcat output should only be extracted if (a) it hasn't already been extracted for
             * this minidump file, and (b) the minidump is fairly fresh. The freshness check is
             * important for two reasons: (1) First of all, it helps avoid including irrelevant
             * logcat output for a crash report. (2) Secondly, it provides an escape hatch that can
             * help circumvent a possible infinite crash loop, if the code responsible for
             * extracting and appending the logcat content is itself crashing. That is, the user can
             * wait 12 hours prior to relaunching Chrome, at which point this potential crash loop
             * would be circumvented.
             *
             * @return Whether to try to include logcat output in the crash report corresponding to
             *     the given minidump.
             */
            private boolean doesCrashMinidumpNeedLogcat(File minidump) {
                if (!CrashFileManager.isMinidumpSansLogcat(minidump.getName())) return false;

                long ageInMillis = new Date().getTime() - minidump.lastModified();
                long ageInHours = ageInMillis / DateUtils.HOUR_IN_MILLIS;
                return ageInHours < LOGCAT_RELEVANCE_THRESHOLD_IN_HOURS;
            }
        }.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
    }

    /**
     * Deletes the snapshot database which is no longer used because the feature has been removed in
     * Chrome M41.
     */
    @WorkerThread
    private void removeSnapshotDatabase() {
        synchronized (SNAPSHOT_DATABASE_LOCK) {
            SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
            if (!prefs.readBoolean(ChromePreferenceKeys.SNAPSHOT_DATABASE_REMOVED, false)) {
                ContextUtils.getApplicationContext().deleteDatabase(SNAPSHOT_DATABASE_NAME);
                prefs.writeBoolean(ChromePreferenceKeys.SNAPSHOT_DATABASE_REMOVED, true);
            }
        }
    }

    /**
     * Deletes the most visited tiles cache, which nothing has read since the Instant Start cleanup
     * and nothing writes since MostVisitedSitesMetadataUtils was removed.
     */
    @WorkerThread
    private void removeTopSitesCacheDirectory() {
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        if (!prefs.readBoolean(ChromePreferenceKeys.TOP_SITES_CACHE_REMOVED, false)) {
            // Locates the directory the same way MostVisitedSitesMetadataUtils did.
            File directory =
                    ContextUtils.getApplicationContext()
                            .getDir(TOP_SITES_CACHE_DIRECTORY_NAME, Context.MODE_PRIVATE);
            FileUtils.recursivelyDeleteFile(directory, FileUtils.DELETE_ALL);
            prefs.writeBoolean(ChromePreferenceKeys.TOP_SITES_CACHE_REMOVED, true);
        }
    }

    private void startBindingManagementIfNeeded() {
        ChildProcessLauncherHelper.initialize();
        // ProtectRecentlyVisibleTab feature disables BindingManager and ProcessRankPolicyAndroid in
        // performance manager manages it instead.
        // TODO(crbug.com/467504869): Remove desktop check once the feature is launched on Android.
        boolean isProtectRecentlyVisibleTabEnabled =
                DeviceInfo.isDesktop() || ChromeFeatures.ProtectRecentlyVisibleTab.isEnabled();
        // Moderate binding doesn't apply to low end devices.
        if (SysUtils.isLowEndDevice() || isProtectRecentlyVisibleTabEnabled) {
            return;
        }
        ChildProcessLauncherHelper.startBindingManagement(ContextUtils.getApplicationContext());
    }
}
