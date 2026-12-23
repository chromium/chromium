// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.base;

import android.app.ActivityManager;
import android.app.Application;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.os.Build;
import android.os.Bundle;
import android.os.Process;

import androidx.annotation.CallSuper;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ApplicationState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.BundleUtils;
import org.chromium.base.CommandLineInitUtil;
import org.chromium.base.ContextUtils;
import org.chromium.base.EarlyTraceEvent;
import org.chromium.base.IntentUtils;
import org.chromium.base.LocaleUtils;
import org.chromium.base.Log;
import org.chromium.base.PackageUtils;
import org.chromium.base.PathUtils;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.TraceEvent;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.library_loader.LibraryProcessType;
import org.chromium.base.memory.MemoryPressureMonitor;
import org.chromium.base.task.AsyncTask;
import org.chromium.build.BuildConfig;
import org.chromium.build.NativeLibraries;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.crash.ApplicationStatusTracker;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.language.AppLocaleUtils;
import org.chromium.chrome.browser.language.GlobalAppLocaleController;
import org.chromium.chrome.browser.metrics.UmaUtils;
import org.chromium.components.crash.CustomAssertionHandler;
import org.chromium.components.crash.PureJavaExceptionHandler;
import org.chromium.components.crash.PureJavaExceptionHandler.JavaExceptionReporter;
import org.chromium.components.crash.PureJavaExceptionHandler.JavaExceptionReporterFactory;
import org.chromium.components.module_installer.util.ModuleUtil;
import org.chromium.components.policy.PolicyCache;

import java.nio.charset.StandardCharsets;
import java.util.function.Supplier;

/**
 * Application base class which will call through to the given {@link Impl}. Application classes
 * which extend this class should also extend {@link Impl}, and call {@link #setImpl(Impl)} before
 * calling {@link attachBaseContext(Context)}.
 *
 * <p>This is the base class of all Chrome applications. Logic specific to isolated splits should go
 * in {@link SplitChromeApplication}.
 */
@NullMarked
public class SplitCompatApplication extends Application {
    public static final String CHROME_SPLIT_NAME = "chrome";
    public static final String ON_DEMAND_SPLIT_NAME = "on_demand";
    private static final String TAG = "SplitCompatApp";
    private static final String COMMAND_LINE_FILE = "chrome-command-line";
    private static final String ATTACH_BASE_CONTEXT_EVENT = "ChromeApplication.attachBaseContext";
    // Public to allow use in ChromeBackupAgent
    public static final String PRIVATE_DATA_DIRECTORY_SUFFIX = "chrome";

    @VisibleForTesting
    public static final String LAUNCH_FAILED_ACTIVITY_CLASS_NAME =
            "org.chromium.chrome.browser.init.LaunchFailedActivity";

    private Supplier<Impl> mImplSupplier;
    private @Nullable Impl mImpl;

    // See createLaunchContext() for why this field exists.
    private @Nullable Context mLaunchContext;

    /**
     * Holds the implementation of application logic. Will be called by {@link
     * SplitCompatApplication}.
     */
    public static class Impl {
        private SplitCompatApplication mApplication;

        @Initializer
        private void setApplication(SplitCompatApplication application) {
            mApplication = application;
        }

        protected final SplitCompatApplication getApplication() {
            return mApplication;
        }

        @CallSuper
        public void startActivity(Intent intent, @Nullable Bundle options) {
            mApplication.superStartActivity(intent, options);
        }

        public void onCreate() {}

        public void onTrimMemory(int level) {}

        public void onConfigurationChanged(Configuration newConfig) {}
    }

    @Initializer
    public final void setImplSupplier(Supplier<Impl> implSupplier) {
        assert mImpl == null;
        assert mImplSupplier == null;
        mImplSupplier = implSupplier;
    }

    private Impl getImpl() {
        if (mImpl == null) {
            mImpl = mImplSupplier.get();
            mImpl.setApplication(this);
        }
        return mImpl;
    }

    /**
     * This exposes the super method so it can be called inside the Impl class code instead of just
     * at the start.
     */
    private void superStartActivity(Intent intent, @Nullable Bundle options) {
        if (mLaunchContext != null) {
            mLaunchContext.startActivity(intent, options);
            return;
        }
        super.startActivity(intent, options);
    }

    @VisibleForTesting
    void initLaunchContext() {
        mLaunchContext = createLaunchContext(this);
    }

    /**
     * Snapshots a display-unassociated {@link Context} for launching activities.
     *
     * <p>When a window created from a view whose Context wraps the Application (e.g. a tooltip
     * shown from a tab's ContentView) attaches to a display, the framework associates the
     * Application context with that display and never clears it. On Android 16+, {@code
     * ContextImpl#startActivity} injects that display as the {@code launchDisplayId} of launches
     * whose options are {@code null} or name no launch target container, redirecting launches to a
     * still-valid tainted display or failing with a {@link SecurityException} once the display is
     * removed.
     *
     * <p>{@link Context#createAttributionContext} returns a distinct {@code ContextImpl} sharing
     * resources with its own {@code mOuterContext} (preventing recursion) and independent display
     * state, so later {@code updateDisplay()} calls on the Application context never taint
     * launches.
     *
     * @param appContext The Application context to snapshot from.
     * @return A distinct context to forward launches to, or {@code null} below Android 16 or if the
     *     framework did not return a context with a distinct base context.
     */
    @VisibleForTesting
    static @Nullable Context createLaunchContext(Context appContext) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.BAKLAVA) return null;
        Context launchContext = appContext.createAttributionContext(appContext.getAttributionTag());
        if (ContextUtils.getBaseContext(launchContext) == ContextUtils.getBaseContext(appContext)) {
            Log.w(TAG, "createAttributionContext did not return a distinct base context.");
            return null;
        }
        return launchContext;
    }

    // Called by the framework for ALL processes. Runs before ContentProviders are created.
    // Quirk: context.getApplicationContext() returns null during this method.
    @Override
    protected void attachBaseContext(Context context) {
        boolean isIsolatedProcess = ContextUtils.isIsolatedProcess();
        boolean isBrowserProcess = isBrowserProcess();

        if (isBrowserProcess) {
            UmaUtils.recordMainEntryPointTime();

            // *** The Application Context should not be used before the locale override is set ***
            if (GlobalAppLocaleController.getInstance().init(context)) {
                // If the app locale override preference is set, create a new override
                // context to use as the base context for the application.
                // Must be initialized early to override Application level localizations.
                Configuration config =
                        GlobalAppLocaleController.getInstance().getOverrideConfig(context);
                LocaleUtils.setDefaultLocalesFromConfiguration(config);
                context = context.createConfigurationContext(config);
            }
        }

        super.attachBaseContext(context);
        // Perform initialization of globals common to all processes.
        ContextUtils.initApplicationContext(this);

        // Do not call ApkInfo here, as child processes do not receive ApkInfo from the parent
        // process until later.
        String versionName = "";
        long versionCode = BuildConfig.ORIGINAL_VERSION_CODE;
        if (!isIsolatedProcess) {
            try {
                PackageInfo pi =
                        context.getPackageManager().getPackageInfo(context.getPackageName(), 0);
                if (pi != null) {
                    versionName = pi.versionName != null ? pi.versionName : "";
                    versionCode = PackageUtils.packageVersionCode(pi);
                }
            } catch (PackageManager.NameNotFoundException e) {
                // Ignore.
            }
        }

        Log.i(
                TAG,
                "version=%s (%s) minSdkVersion=%s processName=%s isIsolatedProcess=%s splits=%s",
                versionName,
                versionCode,
                BuildConfig.MIN_SDK_VERSION,
                ContextUtils.getProcessName(),
                isIsolatedProcess,
                // BundleUtils uses getApplicationContext, so logging after we init it.
                BundleUtils.getInstalledSplitNamesForLogging());

        if (isBrowserProcess) {
            // This must come as early as possible to avoid early loading of the native library from
            // failing unnoticed.
            LibraryLoader.sLoadFailedCallback =
                    unsatisfiedLinkError -> {
                        Intent newIntent = new Intent();
                        newIntent.setComponent(
                                new ComponentName(
                                        ContextUtils.getApplicationContext(),
                                        LAUNCH_FAILED_ACTIVITY_CLASS_NAME));
                        newIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                        IntentUtils.safeStartActivity(
                                ContextUtils.getApplicationContext(), newIntent);
                        if (cannotLoadIn64Bit()) {
                            throw new RuntimeException(
                                    "Starting in 64-bit mode requires the 64-bit native library. If"
                                            + " the device is 64-bit only, see alternatives here: "
                                            + "https://crbug.com/40217494#comment8.",
                                    unsatisfiedLinkError);
                        } else if (cannotLoadIn32Bit()) {
                            throw new RuntimeException(
                                    "Starting in 32-bit mode requires the 32-bit native library.",
                                    unsatisfiedLinkError);
                        }
                        throw unsatisfiedLinkError;
                    };

            // These shared preference objects are needed later when we initialize the feature list.
            // Constructing the objects now will kick start a background thread to read the relevant
            // file on disk, which will speed up the feature list initialization later.
            ContextUtils.getAppSharedPreferences();
            PolicyCache.get().getSharedPreferences();
        }

        maybeInitProcessType();

        if (isBrowserProcess) {
            // Renderer and GPU processes have command line passed to them via IPC
            // (see ChildProcessService.java).
            CommandLineInitUtil.initCommandLine(
                    COMMAND_LINE_FILE, SplitCompatApplication::shouldUseDebugFlags);
            PathUtils.setPrivateDataDirectorySuffix(PRIVATE_DATA_DIRECTORY_SUFFIX);
            // Register for activity lifecycle callbacks. Must be done before any activities are
            // created and is needed only by processes that use the ApplicationStatus api (which
            // for Chrome is just the browser process).
            ApplicationStatus.initialize(this);
            // Feature list initialization depends on locale, so do this before the feature list
            // initialization in performBrowserProcessPreloading().
            if (AppLocaleUtils.shouldUseSystemManagedLocale()) {
                AppLocaleUtils.maybeMigrateOverrideLanguage();
            }
            // Process state summary must be set before the potentially slow
            // performBrowserProcessPreloading(). Otherwise ANRs in this function will not be
            // reported.
            setProcessStateSummaryForAnrs(versionName);
            performBrowserProcessPreloading(context);
        }

        AsyncTask.takeOverAndroidThreadPool();

        if (!isBrowserProcess) {
            EarlyTraceEvent.earlyEnableInChildWithoutCommandLine();
            TraceEvent.begin(ATTACH_BASE_CONTEXT_EVENT);
        } else {
            checkAppBeingReplaced();
            DexFixer.scheduleDexFix();

            TraceEvent.maybeEnableEarlyTracing(/* readCommandLine= */ true);
            TraceEvent.begin(ATTACH_BASE_CONTEXT_EVENT);

            ColdStartTracker.initialize();

            // Register and initialize application status listener for crashes, this needs to be
            // done as early as possible so that this value is set before any crashes are
            // reported.
            ApplicationStatusTracker tracker = new ApplicationStatusTracker();
            tracker.onApplicationStateChange(ApplicationStatus.getStateForApplication());
            ApplicationStatus.registerApplicationStateListener(tracker);

            // Disable MemoryPressureMonitor polling when Chrome goes to the background.
            ApplicationStatus.registerApplicationStateListener(
                    SplitCompatApplication::updateMemoryPressurePolling);
        }

        // Write installed modules to crash keys.
        ModuleUtil.updateCrashKeys();

        // WebView installs its own PureJavaExceptionHandler.
        if (!isIsolatedProcess && !isWebViewProcess()) {
            JavaExceptionReporterFactory factory =
                    () -> {
                        // ChromePureJavaExceptionReporter may be in the chrome module, so load
                        // by reflection from there.
                        return (JavaExceptionReporter)
                                BundleUtils.newInstance(
                                        "org.chromium.chrome.browser.crash.ChromePureJavaExceptionReporter",
                                        CHROME_SPLIT_NAME);
                    };
            PureJavaExceptionHandler.installHandler(factory);
            CustomAssertionHandler.installPreNativeHandler(factory);
        }

        ApplicationInitHook initHook = ServiceLoaderUtil.maybeCreate(ApplicationInitHook.class);
        if (initHook != null) {
            initHook.onAttachBaseContext(isBrowserProcess, isIsolatedProcess);
        }

        TraceEvent.end(ATTACH_BASE_CONTEXT_EVENT);
    }

    @Override
    public void onCreate() {
        super.onCreate();
        if (isBrowserProcess()) {
            initLaunchContext();
        }
        // These can't go in attachBaseContext because Context.getApplicationContext() (which
        // they use under-the-hood) does not work until after it returns.
        MemoryPressureMonitor.INSTANCE.registerComponentCallbacks();
        getImpl().onCreate();
    }

    @Override
    public void onTrimMemory(int level) {
        super.onTrimMemory(level);
        getImpl().onTrimMemory(level);
    }

    /** Forward all startActivity() calls to the two argument version. */
    @Override
    public void startActivity(Intent intent) {
        startActivity(intent, null);
    }

    @Override
    public void startActivity(Intent intent, @Nullable Bundle options) {
        getImpl().startActivity(intent, options);
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        getImpl().onConfigurationChanged(newConfig);
    }

    /**
     * Called right after main entry point time is recorded in the browser process. This is called
     * as early as possible to maximize preload time.
     */
    protected void performBrowserProcessPreloading(Context context) {}

    public boolean isWebViewProcess() {
        return false;
    }

    public static boolean isBrowserProcess() {
        return !ContextUtils.getProcessName().contains(":");
    }

    public static boolean cannotLoadIn64Bit() {
        if (LibraryLoader.sOverrideNativeLibraryCannotBeLoadedForTesting) {
            return true;
        }
        return Process.is64Bit() && !NativeLibraries.sSupport64Bit;
    }

    public static boolean cannotLoadIn32Bit() {
        return !Process.is64Bit() && !NativeLibraries.sSupport32Bit;
    }

    private void maybeInitProcessType() {
        if (isBrowserProcess()) {
            LibraryLoader.getInstance().setLibraryProcessType(LibraryProcessType.PROCESS_BROWSER);
            return;
        }
        // WebView initialization sets the correct process type.
        if (isWebViewProcess()) return;

        // Child processes set their own process type when bound.
        String processName = ContextUtils.getProcessName();
        if (processName.contains("privileged_process")
                || processName.contains("sandboxed_process")
                || processName.contains("sandboxed_gpu_process")) {
            return;
        }

        // We must be in an isolated service process.
        LibraryLoader.getInstance().setLibraryProcessType(LibraryProcessType.PROCESS_CHILD);
    }

    private static Boolean shouldUseDebugFlags() {
        return ChromeFeatureList.sCommandLineOnNonRooted.isEnabled();
    }

    /**
     * Stores the version in the process state summary, for use in ANR reports.
     *
     * <p>{@code ActivityManager#setProcessStateSummary()} saves up to 128 bytes. Use it to store
     * the version early in startup. Android returns it in the {@code ApplicationExitInfo} of this
     * process after exit.
     *
     * <p>Later in startup {@code AnrCollector#saveVariations()} replaces the summary with one that
     * also holds the Build ID of the native library and an MD5 of the variations state (the list of
     * Finch experiments).
     *
     * <p>A later run of Chrome reads the summary back in {@code AnrCollector} and attaches it to
     * the ANR report. It discards ANRs that have no summary, because it cannot tell which version
     * they happened on.
     */
    private static void setProcessStateSummaryForAnrs(String versionName) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return;
        ActivityManager am =
                ContextUtils.getApplicationContext().getSystemService(ActivityManager.class);
        am.setProcessStateSummary(versionName.getBytes(StandardCharsets.UTF_8));
    }

    private static void updateMemoryPressurePolling(@ApplicationState int newState) {
        if (newState == ApplicationState.HAS_RUNNING_ACTIVITIES) {
            MemoryPressureMonitor.INSTANCE.enablePolling();
        } else if (newState == ApplicationState.HAS_STOPPED_ACTIVITIES) {
            MemoryPressureMonitor.INSTANCE.disablePolling();
        }
    }

    /** Ensure this application object is not out-of-date. */
    private static void checkAppBeingReplaced() {
        // During app update the old apk can still be triggered by broadcasts and spin up an
        // out-of-date application. Kill old applications in this bad state. See
        // http://crbug.com/41282225 for more context and http://b.android.com/56296 for the bug.
        if (ContextUtils.getApplicationContext().getAssets() == null) {
            throw new RuntimeException("App out of date, getResources() null, closing app.");
        }
    }
}
