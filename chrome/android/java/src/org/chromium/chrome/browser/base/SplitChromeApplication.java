// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.base;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.Context;
import android.content.pm.PackageManager;
import android.content.res.AssetManager;
import android.content.res.Resources;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;
import android.util.ArraySet;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.JniZero;

import org.chromium.base.ActivityLifecycleCallbacksAdapter;
import org.chromium.base.BaseSwitches;
import org.chromium.base.BundleUtils;
import org.chromium.base.CommandLine;
import org.chromium.base.ContextUtils;
import org.chromium.base.JavaUtils;
import org.chromium.base.TraceEvent;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.IdentifierNameString;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.init.InitializeFeatureList;
import org.chromium.chrome.modules.on_demand.OnDemandModule;
import org.chromium.components.variations.VariationsSwitches;
import org.chromium.components.variations.firstrun.VariationsSeedFetcher;

import java.util.Set;
import java.util.concurrent.CountDownLatch;

/**
 * Application class for Chrome that knows how to deal with isolated splits. This class will perform
 * any necessary initialization for non-browser processes without loading code from the chrome
 * split. In the browser process, the necessary logic is loaded from the chrome split using
 * reflection.
 */
@NullMarked
public class SplitChromeApplication extends SplitCompatApplication {

    @SuppressWarnings("FieldCanBeFinal") // @IdentifierNameString requires non-final
    private static @IdentifierNameString String sImplClassName =
            "org.chromium.chrome.browser.ChromeApplicationImpl";

    @SuppressWarnings("FieldCanBeFinal") // @IdentifierNameString requires non-final
    private static @IdentifierNameString String sChromePreloadName =
            "org.chromium.chrome.browser.ChromeTabbedActivity$Preload";

    @SuppressWarnings("FieldCanBeFinal") // @IdentifierNameString requires non-final
    private static @IdentifierNameString String sOnDemandPreloadName =
            "org.chromium.chrome.modules.on_demand.OnDemandModuleEntryPointsImpl";

    private static final Object sSplitLock = new Object();
    private static final ArraySet<String> sCachedSplits = new ArraySet<>();

    @SuppressLint("StaticFieldLeak")
    private static @Nullable SplitPreloader sSplitPreloader;

    private final String mChromeApplicationClassName;
    private @Nullable Resources mResources;

    private final CountDownLatch mWarmUpClassLoaderLatch = new CountDownLatch(1);

    public SplitChromeApplication() {
        this(sImplClassName);
    }

    public SplitChromeApplication(String chromeApplicationClassName) {
        mChromeApplicationClassName = chromeApplicationClassName;
    }

    @Override
    public void onCreate() {
        finishPreload(CHROME_SPLIT_NAME);
        super.onCreate();
        // setClassLoader() must be called before any values are queried for it to be used for
        // nested Parcelables & Bundles. The framework queries the bundle before
        // Activity.onCreate(), but not before onActivityPreCreated().
        // https://crbug.com/40877199, https://crbug.com/549795122
        registerActivityLifecycleCallbacks(
                new ActivityLifecycleCallbacksAdapter() {
                    @Override
                    public void onActivityPreCreated(
                            Activity activity, @Nullable Bundle savedInstanceState) {
                        if (savedInstanceState == null) {
                            return;
                        }
                        prepareSavedInstanceState(
                                savedInstanceState, BundleUtils.getSplitCompatClassLoader());
                    }
                });
    }

    @Override
    protected void attachBaseContext(Context context) {
        if (isBrowserProcess()) {
            setImplSupplier(
                    () ->
                            (Impl)
                                    BundleUtils.newInstance(
                                            mChromeApplicationClassName, CHROME_SPLIT_NAME));
        } else {
            setImplSupplier(this::createNonBrowserApplication);
        }
        // We need to call setImplSupplier before continuing attachBaseContext. See
        // crbug.com/395261363 for details.
        super.attachBaseContext(context);
    }

    private static @Nullable String getPreloadClassName(String split) {
        if (split.equals(CHROME_SPLIT_NAME)) {
            return sChromePreloadName;
        }
        if (split.equals(OnDemandModule.SPLIT_NAME)) {
            return sOnDemandPreloadName;
        }
        return null;
    }

    private Context createContextForSplitNoWait(String name) {
        synchronized (sSplitLock) {
            boolean shouldRecordHistogram = !sCachedSplits.contains(name);
            try {
                long startTime = SystemClock.uptimeMillis();
                Context context = super.createContextForSplit(name);
                if (shouldRecordHistogram) {
                    // It is possible that the framework will load the split for us and cache the
                    // ClassLoader, making this unnaturally quick. Locally we could not reproduce
                    // this, but these entry points almost certainly exist.
                    RecordHistogram.recordTimesHistogram(
                            "Android.IsolatedSplits.ContextCreateTime2." + name,
                            SystemClock.uptimeMillis() - startTime);
                    sCachedSplits.add(name);
                    String preloadClass = getPreloadClassName(name);
                    if (preloadClass != null) {
                        long loadStartTime = SystemClock.uptimeMillis();
                        try {
                            context.getClassLoader().loadClass(preloadClass);
                        } catch (ReflectiveOperationException e) {
                            throw new RuntimeException(
                                    "Preload of "
                                            + preloadClass
                                            + " for split "
                                            + name
                                            + " failed.");
                        }
                        long endTime = SystemClock.uptimeMillis();
                        RecordHistogram.recordTimesHistogram(
                                "Android.IsolatedSplits.LoadFirstClassTime." + name,
                                endTime - loadStartTime);
                        RecordHistogram.recordTimesHistogram(
                                "Android.IsolatedSplits.ContextCreateTime3." + name,
                                endTime - startTime);
                    }
                }
                return context;
            } catch (PackageManager.NameNotFoundException e) {
                throw JavaUtils.throwUnchecked(e);
            }
        }
    }

    /**
     * From a reading of Android's source code, it appears that the only calls to this function from
     * the framework are when installing a Content Provider, handling a Broadcast Receiver, or
     * creating a Service. We only care about this method being called for 2 reasons - first, that
     * we can finish our preload (which won't happen in the case of the framework starting us) and
     * second because we emit an UMA histogram we're interested in (where these instances are rare
     * enough relative to typical startups that we are fine just getting UMA for typical startups).
     */
    @Override
    public Context createContextForSplit(String name) {
        try (TraceEvent te = TraceEvent.scoped("SplitChromeApplication.createContextForSplit")) {
            // Wait for any splits that are preloading so the framework does not have a race
            // condition when updating its class loader cache (b/172602571).
            finishPreload(name);
            return createContextForSplitNoWait(name);
        }
    }

    private void loadNativeLibraryAndInitFeatureList() {
        if (CommandLine.getInstance().hasSwitch(BaseSwitches.DISABLE_NATIVE_INITIALIZATION)) {
            return;
        }

        // Set up the Linker to load the library in the main process. Without it
        // the LibraryLoader.ensureInitialized() will not use
        // PreferAddress.FIND_RESERVED, which would silently disable some RELRO
        // sharing.
        LibraryLoader.getInstance().getMediator().ensureInitializedInMainProcess();

        // Load the native library.
        LibraryLoader.getInstance().ensureInitialized();

        if (BuildConfig.IS_FOR_TEST) {
            ContextUtils.sDoFeatureListInitHookForTesting =
                    () -> {
                        // When --variations-server-url is set, match the first-run seed-fetch path
                        // so tests can exercise early-LocalState-only startup before FeatureList
                        // init.
                        if (CommandLine.getInstance()
                                .hasSwitch(VariationsSwitches.VARIATIONS_SERVER_URL)) {
                            InitializeFeatureList.initializeLocalState();
                        } else {
                            // For test builds, we should initialize the feature list early to apply
                            // the fieldtrial_testing_config.json.
                            InitializeFeatureList.initializeFeatureList();
                        }
                    };
        } else if (shouldWaitForFirstRunSeed()) {
            // The FeatureList must wait for the first run variations seed, but Local State does
            // not depend on it.
            InitializeFeatureList.initializeLocalState();
        } else {
            // For non-Chrome branded builds, we should initialize the feature list early to
            // apply the fieldtrial_testing_config.json, unless --variations-server-url is set.
            // Otherwise, we should initialize the feature list early when we are not fetching the
            // first run variations seed, e.g. in non-first run or with --disable-fre.
            long startTimeMs = SystemClock.uptimeMillis();
            InitializeFeatureList.initializeFeatureList();
            long endTimeMs = SystemClock.uptimeMillis();
            RecordHistogram.recordTimesHistogram(
                    "Startup.Android.InitializeFeatureListTime", endTimeMs - startTimeMs);
        }
    }

    /**
     * Returns whether the Feature List must wait for the first run variations seed. If so, only
     * Local State is initialized early, and the FeatureList is initialized later in content main.
     */
    static boolean shouldWaitForFirstRunSeed() {
        CommandLine commandLine = CommandLine.getInstance();
        if (!BuildConfig.IS_CHROME_BRANDED
                && !commandLine.hasSwitch(VariationsSwitches.VARIATIONS_SERVER_URL)) {
            return false;
        }
        // With --disable-fre, the first run variations seed is never fetched, so there is nothing
        // to wait for.
        if (commandLine.hasSwitch(ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE)) {
            return false;
        }
        return VariationsSeedFetcher.shouldFetchSeed();
    }

    private void warmUpClassLoader(Context chromeContext) {
        // A new thread is started here because we do not want to delay returning the chrome
        // Context, since that slows down startup. This thread must be a HandlerThread because
        // AsyncInitializationActivity (a base class of ChromeTabbedActivity) creates a Handler,
        // so needs to have a Looper prepared.
        HandlerThread thread = new HandlerThread("ActivityPreload");
        thread.start();
        new Handler(thread.getLooper())
                .post(
                        () -> {
                            try {
                                mWarmUpClassLoaderLatch.await();
                            } catch (InterruptedException e) {
                                throw new RuntimeException(e);
                            }
                            try {
                                // Create a throwaway instance of ChromeTabbedActivity. This will
                                // warm up the chrome ClassLoader, and perform loading of classes
                                // used early in startup in the background.
                                // As of Sept 2026, the `newInstance()` improves startup performance
                                // by roughly 0.5%.
                                var _ =
                                        chromeContext
                                                .getClassLoader()
                                                .loadClass(sChromePreloadName)
                                                .newInstance();
                            } catch (ReflectiveOperationException e) {
                                throw new RuntimeException(e);
                            }
                            thread.quit();
                        });
    }

    @Override
    protected void performBrowserProcessPreloading(Context context) {
        // The chrome split has a large amount of code, which can slow down startup. Loading
        // this in the background allows us to do this in parallel with startup tasks which do
        // not depend on code in the chrome split.
        sSplitPreloader = new SplitPreloader(context);
        // If the chrome module is not enabled or isolated splits are not supported (e.g. in Android
        // N), the onComplete function will run immediately so it must handle the case where the
        // base context of the application has not been set yet.
        sSplitPreloader.preload(
                CHROME_SPLIT_NAME,
                new SplitPreloader.PreloadHooks() {
                    @Override
                    public void runImmediatelyInBackgroundThread(Context chromeContext) {
                        warmUpClassLoader(chromeContext);
                    }

                    @Override
                    public void runInUiThread(Context chromeContext) {
                        // If the chrome module is not enabled or isolated splits are not supported,
                        // chromeContext will have the same ClassLoader as the base context, so no
                        // need to replace the ClassLoaders here.
                        if (!context.getClassLoader().equals(chromeContext.getClassLoader())) {
                            // Replace the application Context's ClassLoader with the chrome
                            // ClassLoader, because the application ClassLoader is expected to be
                            // able to access all chrome classes.
                            BundleUtils.replaceClassLoader(
                                    SplitChromeApplication.this, chromeContext.getClassLoader());
                            JniZero.setJniClassLoader(BundleUtils.getSplitCompatClassLoader());
                            // Resources holds a reference to a ClassLoader. Make our Application's
                            // getResources() return a reference to the Chrome split's resources
                            // since there are a spots where ContextUtils.getApplicationContext()
                            // is used to retrieve resources (https://crbug.com/40815958).
                            mResources = chromeContext.getResources();
                        }
                    }

                    @Override
                    public Context createIsolatedSplitContext(String name) {
                        return createContextForSplitNoWait(name);
                    }
                });

        loadNativeLibraryAndInitFeatureList();

        // Warm up the class loader after initializing the feature list, because the constructor of
        // ChromeTabbedActivity may query flags.
        mWarmUpClassLoaderLatch.countDown();
    }

    @Override
    public Resources getResources() {
        // If the cached resources from the Chrome split are available use those. Note that
        // retrieving resources will use resources from the base split until the Chrome split is
        // fully loaded. We don't want to ensure the Chrome split is loaded here because resources
        // may be accessed early in startup, and forcing a load here will reduce the benefits of
        // preloading the Chrome split in the background.
        if (mResources != null) {
            return mResources;
        }
        return getBaseContext().getResources();
    }

    @Override
    public AssetManager getAssets() {
        // Keep asset access consistent with the active Resources, including with isolated splits.
        // For example, WebView adds provider assets through getAssets() and resolves their package
        // ID through getResources(), which fails if they use different AssetManagers.
        return getResources().getAssets();
    }

    /** Waits for the specified split to finish preloading if necessary. */
    public static void finishPreload(String name) {
        if (sSplitPreloader != null) {
            sSplitPreloader.wait(name);
        }
    }

    protected Impl createNonBrowserApplication() {
        return new Impl();
    }

    @VisibleForTesting
    static void prepareSavedInstanceState(Bundle savedInstanceState, ClassLoader splitClassLoader) {
        savedInstanceState.setClassLoader(splitClassLoader);
        BundleUtils.restoreLoadedSplits(savedInstanceState);
        // https://cs.android.com/search?q=Activity.java%20symbol:onRestoreInstanceState
        Bundle windowState = savedInstanceState.getBundle("android:viewHierarchyState");
        if (windowState != null) {
            windowState.setClassLoader(splitClassLoader);
        }
        // Eager unmarshalling is required for classes using AndroidX's SavedState, since it
        // overrides the ClassLoader that we set here. AndroidX FragmentManager and SavedStateHandle
        // store their state under SavedStateRegistry's key rather than at the top level.
        // https://crbug.com/527604007#comment17, https://crbug.com/588001226
        Bundle savedStateRegistry =
                savedInstanceState.getBundle("androidx.lifecycle.BundlableSavedStateRegistry.key");
        if (savedStateRegistry != null) {
            forceInflateBundleValues(savedStateRegistry, splitClassLoader);
        }
    }

    /**
     * Sets the ClassLoader on {@code bundle} and all nested bundles, and eagerly unmarshals their
     * values as a best-effort warm-up.
     *
     * <p>Ignores unmarshalling errors so one failure does not abort inflation of other entries or
     * crash on state that is never read.
     */
    private static void forceInflateBundleValues(Bundle bundle, ClassLoader classLoader) {
        bundle.setClassLoader(classLoader);
        Set<String> keys;
        try {
            keys = bundle.keySet();
        } catch (Exception e) {
            // Best-effort warm-up: skip this bundle so any sibling bundles still inflate. On
            // API < 33, BaseBundle.unparcel() recycles mParcelledData in finally, so any unparsed
            // entries in this failing bundle are dropped rather than crashing startup.
            return;
        }
        for (String key : keys) {
            Object value;
            try {
                // Caveat: on API 33+, untyped get() unwraps Parcelable[] lazy values as
                // Parcelable[] rather than T[], which would cause a ClassCastException if a caller
                // later uses Bundle.getParcelableArray(key, T.class) or
                // SavedStateReader.getSavedStateArray(). No such caller currently exists in Chrome
                // or AndroidX for SavedStateRegistry state.
                value = bundle.get(key);
            } catch (Exception e) {
                // Best-effort warm-up: skip this entry so remaining entries still inflate. On
                // API 33+, the failing lazy value stays intact and will throw again if accessed.
                continue;
            }
            // Bundles could also be nested in: Bundle[], List<?>, SparseArray<?>, but that has so
            // far not come up.
            if (value instanceof Bundle b) {
                forceInflateBundleValues(b, classLoader);
            }
        }
    }
}
