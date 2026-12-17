// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.webapps;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.text.TextUtils;
import android.util.LongSparseArray;

import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.base.ContextUtils;
import org.chromium.base.PackageUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.WebContents;

import java.util.concurrent.CopyOnWriteArraySet;

/**
 * Manages an AppBannerInfoBar for a WebContents.
 *
 * <p>The AppBannerManager is responsible for fetching details about native apps to display in the
 * banner. The actual observation of the WebContents (which triggers the automatic creation and
 * removal of banners, among other things) is done by the native-side AppBannerManagerAndroid.
 */
@JNINamespace("webapps")
@NullMarked
public class AppBannerManager {
    @JniType("::webapps::AppBannerManagerAndroid")
    interface NativeAppBannerManagerAndroid extends JniTypeToken {}

    /**
     * A struct containing the string resources IDs for the strings to show in the install dialog
     * (both the dialog title and the accept button).
     */
    public static class InstallStringPair {
        public final @StringRes int titleTextId;
        public final @StringRes int buttonTextId;

        public InstallStringPair(@StringRes int titleText, @StringRes int buttonText) {
            titleTextId = titleText;
            buttonTextId = buttonText;
        }
    }

    public interface Observer {
        void onInstallabilityUpdated(AppBannerManager manager);
    }

    public static final InstallStringPair PWA_PAIR =
            new InstallStringPair(R.string.menu_install_webapp, R.string.app_banner_install);

    /** Retrieves information about a given package. */
    private static @Nullable AppDetailsDelegate sAppDetailsDelegate;

    // Strong map from object ID to AppBannerManager, replacing a per-instance
    // native ScopedJavaGlobalRef to reduce JNI GlobalRef table pressure.
    // TODO(b/597831028): Consider removing the Java object instance
    // entirely in favor of static WebContents-keyed methods once callers and
    // tests are migrated off AppBannerManager.forWebContents().
    private static final LongSparseArray<AppBannerManager> sBannerManagers =
            new LongSparseArray<>();
    private static long sNextObjectId = 1;

    /** Pointer to the native side AppBannerManager. */
    private @Nullable JniRawPtr<NativeAppBannerManagerAndroid> mNativePointer;

    private static final CopyOnWriteArraySet<Observer> sObservers = new CopyOnWriteArraySet<>();

    /** Whether add to home screen is permitted by the system. */
    private static @Nullable Boolean sIsSupported;

    /**
     * Checks if the add to home screen intent is supported.
     *
     * @return true if add to home screen is supported, false otherwise.
     */
    @CalledByNative
    private static boolean isSupported() {
        if (sIsSupported == null) {
            sIsSupported = WebappsUtils.isAddToHomeIntentSupported();
        }
        return sIsSupported;
    }

    /** Overrides whether the system supports add to home screen. Used in testing. */
    @VisibleForTesting
    public static void setIsSupported(boolean state) {
        sIsSupported = state;
    }

    /**
     * Sets the delegate that provides information about a given package.
     *
     * @param delegate Delegate to use. Previously set ones are destroyed.
     */
    public static void setAppDetailsDelegate(AppDetailsDelegate delegate) {
        if (sAppDetailsDelegate != null) sAppDetailsDelegate.destroy();
        sAppDetailsDelegate = delegate;
    }

    public static void addObserver(Observer observer) {
        sObservers.add(observer);
    }

    public static void removeObserver(Observer observer) {
        sObservers.remove(observer);
    }

    /**
     * Constructs an AppBannerManager.
     *
     * @param nativePointer the native-side object that owns this AppBannerManager.
     */
    private AppBannerManager(JniRawPtr<NativeAppBannerManagerAndroid> nativePointer) {
        mNativePointer = nativePointer;
    }

    @CalledByNative
    private static long createAndGetObjectId(
            JniRawPtr<NativeAppBannerManagerAndroid> nativePointer) {
        ThreadUtils.assertOnUiThread();
        long objectId = sNextObjectId++;
        assert sBannerManagers.get(objectId) == null;
        sBannerManagers.put(objectId, new AppBannerManager(nativePointer));
        return objectId;
    }

    @CalledByNative
    private static void destroy(long objectId) {
        ThreadUtils.assertOnUiThread();
        AppBannerManager manager = assertNonNull(sBannerManagers.get(objectId));
        sBannerManagers.remove(objectId);
        if (manager.mNativePointer != null) {
            manager.mNativePointer.release();
            manager.mNativePointer = null;
        }
    }

    /**
     * Grabs package information for the banner asynchronously.
     *
     * @param objectId ID of the AppBannerManager object in {@link #sBannerManagers}.
     * @param url URL for the page that is triggering the banner.
     * @param packageName Name of the package that is being advertised.
     */
    @CalledByNative
    private static void fetchAppDetails(
            long objectId,
            int requestId,
            @JniType("std::string") String url,
            @JniType("std::string") String packageName,
            @JniType("std::string") String referrer,
            int iconSizeInDp) {
        ThreadUtils.assertOnUiThread();
        if (sAppDetailsDelegate == null) return;

        AppBannerManager manager = assertNonNull(sBannerManagers.get(objectId));
        Context context = ContextUtils.getApplicationContext();
        int iconSizeInPx =
                Math.round(context.getResources().getDisplayMetrics().density * iconSizeInDp);
        sAppDetailsDelegate.getAppDetailsAsynchronously(
                manager.createAppDetailsObserver(requestId),
                url,
                packageName,
                referrer,
                iconSizeInPx);
    }

    private static @Nullable Boolean sIsRelatedNonWebAppInstalledForTesting;

    public static void setIsRelatedNonWebAppInstalledForTesting(Boolean installed) {
        sIsRelatedNonWebAppInstalledForTesting = installed;
    }

    @CalledByNative
    private static boolean isRelatedNonWebAppInstalled(
            @JniType("std::u16string") String packageName) {
        if (sIsRelatedNonWebAppInstalledForTesting != null) {
            return sIsRelatedNonWebAppInstalledForTesting;
        }
        return PackageUtils.isPackageInstalled(packageName);
    }

    private AppDetailsDelegate.Observer createAppDetailsObserver(int requestId) {
        return new AppDetailsDelegate.Observer() {
            /**
             * Called when data about the package has been retrieved, which includes the url for the
             * app's icon but not the icon Bitmap itself.
             *
             * @param data Data about the app. Null if the task failed.
             */
            @Override
            public void onAppDetailsRetrieved(AppData data) {
                if (data == null || mNativePointer == null) return;

                String imageUrl = data.imageUrl();
                if (TextUtils.isEmpty(imageUrl)) return;

                AppBannerManagerJni.get()
                        .onAppDetailsRetrieved(
                                mNativePointer,
                                requestId,
                                data,
                                data.title(),
                                data.packageName(),
                                data.imageUrl());
            }
        };
    }

    /**
     * Returns the manifest id if the current page is installable, otherwise returns the empty
     * string.
     */
    public static @Nullable String maybeGetManifestId(
            @JniType("content::WebContents*") WebContents webContents) {
        AppBannerManager manager =
                webContents != null ? AppBannerManager.forWebContents(webContents) : null;
        if (manager != null) {
            return manager.getManifestId(webContents);
        }
        return null;
    }

    /** Returns true if the web app can be promoted into an installable application. */
    public static boolean isProbablyPromotable(
            @JniType("content::WebContents*") WebContents webContents) {
        return AppBannerManagerJni.get().isProbablyPromotable(webContents);
    }

    /** Sets the app-banner-showing logic to ignore the Chrome channel. */
    public static void ignoreChromeChannelForTesting() {
        AppBannerManagerJni.get().ignoreChromeChannelForTesting();
    }

    public void recheckInstallability() {
        if (mNativePointer != null) {
            AppBannerManagerJni.get().recheckInstallability(mNativePointer);
        }
    }

    /** Returns whether the native AppBannerManager is working. */
    public boolean isRunningForTesting() {
        return AppBannerManagerJni.get().isRunningForTesting(assumeNonNull(mNativePointer));
    }

    /** Returns the state of the current pipeline. */
    public int getPipelineStatusForTesting() {
        return AppBannerManagerJni.get().getPipelineStatusForTesting(assumeNonNull(mNativePointer));
    }

    /** Returns the state of the ambient badge. */
    public int getBadgeStatusForTesting() {
        return AppBannerManagerJni.get().getBadgeStatusForTesting(assumeNonNull(mNativePointer));
    }

    /** Sets constants (in days) the banner should be blocked for after dismissing and ignoring. */
    public static void setDaysAfterDismissAndIgnoreForTesting(int dismissDays, int ignoreDays) {
        AppBannerManagerJni.get().setDaysAfterDismissAndIgnoreToTrigger(dismissDays, ignoreDays);
    }

    /** Sets a constant (in days) that gets added to the time when the current time is requested. */
    public static void setTimeDeltaForTesting(int days) {
        AppBannerManagerJni.get().setTimeDeltaForTesting(days);
    }

    /** Sets the install promo result from segmentation service for testing purpose. */
    public static void setOverrideSegmentationResultForTesting(boolean show) {
        AppBannerManagerJni.get().setOverrideSegmentationResultForTesting(show);
    }

    /** Returns the AppBannerManager object. This is owned by the C++ banner manager. */
    public static @Nullable AppBannerManager forWebContents(
            @JniType("content::WebContents*") WebContents contents) {
        ThreadUtils.assertOnUiThread();
        long objectId =
                AppBannerManagerJni.get().getJavaBannerManagerObjectIdForWebContents(contents);
        return objectId == 0 ? null : assertNonNull(sBannerManagers.get(objectId));
    }

    public static long registerObjectForTesting(AppBannerManager manager) {
        ThreadUtils.assertOnUiThread();
        long objectId = sNextObjectId++;
        sBannerManagers.put(objectId, manager);
        ResettersForTesting.register(() -> sBannerManagers.remove(objectId));
        return objectId;
    }

    public static int getObjectCountForTesting() {
        ThreadUtils.assertOnUiThread();
        return sBannerManagers.size();
    }

    public String getManifestId(@JniType("content::WebContents*") WebContents contents) {
        return AppBannerManagerJni.get().getInstallableWebAppManifestId(contents);
    }

    /** Called every time the web contents updates its installability status. */
    @CalledByNative
    private static void onInstallabilityUpdated(long objectId) {
        ThreadUtils.assertOnUiThread();
        AppBannerManager manager = assertNonNull(sBannerManagers.get(objectId));
        for (Observer observer : sObservers) {
            observer.onInstallabilityUpdated(manager);
        }
    }

    @NativeMethods
    @VisibleForTesting
    public interface Natives {
        long getJavaBannerManagerObjectIdForWebContents(
                @JniType("content::WebContents*") WebContents webContents);

        @JniType("std::string")
        String getInstallableWebAppManifestId(
                @JniType("content::WebContents*") WebContents webContents);

        void onAppDetailsRetrieved(
                JniPtr<NativeAppBannerManagerAndroid> self,
                int requestId,
                AppData data,
                @JniType("std::u16string") @Nullable String title,
                @JniType("std::string") String packageName,
                @JniType("std::string") @Nullable String imageUrl);

        // Testing methods.
        void ignoreChromeChannelForTesting();

        boolean isRunningForTesting(JniPtr<NativeAppBannerManagerAndroid> self);

        int getPipelineStatusForTesting(JniPtr<NativeAppBannerManagerAndroid> self);

        int getBadgeStatusForTesting(JniPtr<NativeAppBannerManagerAndroid> self);

        void setDaysAfterDismissAndIgnoreToTrigger(int dismissDays, int ignoreDays);

        void setTimeDeltaForTesting(int days);

        void setOverrideSegmentationResultForTesting(boolean show);

        void recheckInstallability(JniPtr<NativeAppBannerManagerAndroid> self);

        boolean isProbablyPromotable(@JniType("content::WebContents*") WebContents contents);
    }
}
