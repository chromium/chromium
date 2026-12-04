// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.webapps;

import android.content.Context;
import android.content.pm.webapp.WebAppInstallRequest;
import android.content.pm.webapp.WebAppManager;
import android.content.pm.webapp.WebAppQueryRequest;
import android.os.Build;

import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.Promise;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.task.PostTask;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.function.ObjIntConsumer;

/**
 * Provides functionality related to installing auto-minted TWA for its C++ counterpart,
 * twa_installer.cc.
 */
@JNINamespace("webapps")
@NullMarked
public class TwaInstaller {
    private static final String TAG = "TwaInstaller";

    /** Delegate interface for intercepting auto-minted TWA installation in tests. */
    public interface InstallDelegateForTesting {
        boolean installTwa(
                String title,
                String manifestUrl,
                Runnable installSucceededCallback,
                Runnable installFailedCallback,
                Runnable installCancelledCallback);
    }

    @JniType("::webapps::TwaInstaller")
    interface NativeTwaInstaller extends JniTypeToken {}

    private static boolean sHasWebAppManagerForTesting;
    private static @Nullable WebAppManager sWebAppManagerForTesting;
    private static @Nullable InstallDelegateForTesting sInstallDelegateForTesting;
    private static @Nullable ObjIntConsumer<@Nullable String> sInstallResultObserverForTesting;

    private final JniUniquePtr<NativeTwaInstaller> mNativeInstaller;

    TwaInstaller(JniUniquePtr<NativeTwaInstaller> nativeInstaller) {
        mNativeInstaller = nativeInstaller;
    }

    public static void setWebAppManagerForTesting(@Nullable WebAppManager webAppManager) {
        sHasWebAppManagerForTesting = true;
        sWebAppManagerForTesting = webAppManager;
        ResettersForTesting.register(
                () -> {
                    sHasWebAppManagerForTesting = false;
                    sWebAppManagerForTesting = null;
                });
    }

    /** Overrides TWA installation behavior in tests. */
    public static void setInstallDelegateForTesting(@Nullable InstallDelegateForTesting delegate) {
        sInstallDelegateForTesting = delegate;
        ResettersForTesting.register(() -> sInstallDelegateForTesting = null);
    }

    /**
     * Registers an observer notified of {@code (packageName, resultCode)} from {@link
     * WebAppManager#install} on Chrome's UI thread (via {@link
     * PostTask#getUiUserVisibleExecutor()}). Not invoked when {@link #setInstallDelegateForTesting}
     * intercepts installation.
     */
    public static void setInstallResultObserverForTesting(
            @Nullable ObjIntConsumer<@Nullable String> observer) {
        sInstallResultObserverForTesting = observer;
        ResettersForTesting.register(() -> sInstallResultObserverForTesting = null);
    }

    @RequiresApi(Build.VERSION_CODES.CINNAMON_BUN)
    private static @Nullable WebAppManager getWebAppManager() {
        if (sHasWebAppManagerForTesting) {
            return sWebAppManagerForTesting;
        }
        Context context = ContextUtils.getApplicationContext();
        return context.getSystemService(WebAppManager.class);
    }

    @CalledByNative
    @VisibleForTesting
    static boolean start(
            JniUniquePtr<NativeTwaInstaller> nativeInstaller,
            @JniType("std::u16string") String title,
            @JniType("std::string") String manifestUrl) {
        return new TwaInstaller(nativeInstaller).start(title, manifestUrl);
    }

    private boolean start(String title, String manifestUrl) {
        if (manifestUrl.isEmpty()) {
            Log.e(TAG, "Invalid manifest URL");
            onFlowCompleted(AddToHomescreenEvent.INSTALL_FAILED);
            return false;
        }

        // TODO(crbug.com/468477882): Consider if we should also report INSTALL_STARTED and UI_SHOWN
        // events at some appropriate timing.
        if (!installTwa(
                title,
                manifestUrl,
                /* installSucceededCallback= */ () -> {
                    onFlowCompleted(AddToHomescreenEvent.INSTALL_REQUEST_FINISHED);
                },
                /* installFailedCallback= */ () -> {
                    onFlowCompleted(AddToHomescreenEvent.INSTALL_FAILED);
                },
                /* installCancelledCallback= */ () -> {
                    onFlowCompleted(AddToHomescreenEvent.UI_CANCELLED);
                })) {
            Log.e(TAG, "Failed to call installTwa()");
            onFlowCompleted(AddToHomescreenEvent.INSTALL_FAILED);
            return false;
        }

        return true;
    }

    private static boolean installTwa(
            String title,
            String manifestUrl,
            Runnable installSucceededCallback,
            Runnable installFailedCallback,
            Runnable installCancelledCallback) {
        if (sInstallDelegateForTesting != null) {
            return sInstallDelegateForTesting.installTwa(
                    title,
                    manifestUrl,
                    installSucceededCallback,
                    installFailedCallback,
                    installCancelledCallback);
        }
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.CINNAMON_BUN) {
            return false;
        }
        WebAppManager webAppManager = getWebAppManager();
        if (webAppManager == null) {
            Log.e(TAG, "Failed to get WebAppManager");
            return false;
        }

        var request = new WebAppInstallRequest.Builder(title, manifestUrl).build();
        webAppManager.install(
                request,
                PostTask.getUiUserVisibleExecutor(),
                (packageName, resultCode) -> {
                    switch (resultCode) {
                        case WebAppInstallRequest.RESULT_SUCCESS:
                            installSucceededCallback.run();
                            break;
                        case WebAppInstallRequest.RESULT_CANCELLED_BY_USER:
                            installCancelledCallback.run();
                            break;
                        default:
                            installFailedCallback.run();
                            break;
                    }
                    var observer = sInstallResultObserverForTesting;
                    if (observer != null) {
                        observer.accept(packageName, resultCode);
                    }
                });
        return true;
    }

    static Promise<Boolean> isInstalled(String title) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.CINNAMON_BUN) {
            return Promise.fulfilled(false);
        }
        WebAppManager webAppManager = getWebAppManager();
        if (webAppManager == null) {
            return Promise.fulfilled(false);
        }
        Promise<Boolean> promise = new Promise<>();
        var request = new WebAppQueryRequest(title);
        webAppManager.query(
                request,
                PostTask.getUiUserVisibleExecutor(),
                (resultCode) -> {
                    promise.fulfill(resultCode == WebAppQueryRequest.RESULT_INSTALLED);
                });
        return promise;
    }

    private void onFlowCompleted(@AddToHomescreenEvent int event) {
        TwaInstallerJni.get().onInstallEvent(mNativeInstaller, event);
        mNativeInstaller.destroy();
    }

    @NativeMethods
    interface Natives {
        void onInstallEvent(JniPtr<NativeTwaInstaller> self, int event);
    }
}
