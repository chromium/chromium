// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.payments;

import android.graphics.Bitmap;
import android.util.Pair;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.ThreadUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.payments.PaymentFeatureList;
import org.chromium.content_public.browser.WebContents;
import org.chromium.payments.mojom.PaymentEventResponseType;
import org.chromium.url.GURL;

import java.util.HashMap;
import java.util.Map;

/** Native bridge for interacting with service worker based payment apps. */
@NullMarked
public class ServiceWorkerPaymentAppBridge {
    /** The interface for checking whether there is an installed SW payment app. */
    public interface HasServiceWorkerPaymentAppsCallback {
        /**
         * Called to return checking result.
         *
         * @param hasPaymentApps Indicates whether there is an installed SW payment app.
         */
        void onHasServiceWorkerPaymentAppsResponse(boolean hasPaymentApps);
    }

    /** The interface for getting all installed SW payment apps' information. */
    public interface GetServiceWorkerPaymentAppsInfoCallback {
        /**
         * Called to return installed SW payment apps' information.
         *
         * @param appsInfo Contains all installed SW payment apps' information.
         */
        void onGetServiceWorkerPaymentAppsInfo(
                Map<String, Pair<String, @Nullable Bitmap>> appsInfo);
    }

    /* package */ ServiceWorkerPaymentAppBridge() {}

    /**
     * Checks whether there is a installed SW payment app in the profile.
     *
     * @param profile The profile for which the installed SW payment app will be checked for.
     * @param callback The callback to return result.
     */
    public static void hasServiceWorkerPaymentApps(
            Profile profile, HasServiceWorkerPaymentAppsCallback callback) {
        ThreadUtils.assertOnUiThread();

        if (!PaymentFeatureList.isEnabled(PaymentFeatureList.SERVICE_WORKER_PAYMENT_APPS)) {
            PostTask.postTask(
                    TaskTraits.UI_DEFAULT,
                    () -> callback.onHasServiceWorkerPaymentAppsResponse(false));
            return;
        }
        ServiceWorkerPaymentAppBridgeJni.get().hasServiceWorkerPaymentApps(profile, callback);
    }

    /**
     * Gets all installed SW payment apps' information in the profile.
     *
     * @param profile The profile for which the installed SW payment apps will be checked for.
     * @param callback The callback to return result.
     */
    public static void getServiceWorkerPaymentAppsInfo(
            Profile profile, GetServiceWorkerPaymentAppsInfoCallback callback) {
        ThreadUtils.assertOnUiThread();

        if (!PaymentFeatureList.isEnabled(PaymentFeatureList.SERVICE_WORKER_PAYMENT_APPS)) {
            PostTask.postTask(
                    TaskTraits.UI_DEFAULT,
                    () -> callback.onGetServiceWorkerPaymentAppsInfo(new HashMap<>()));
            return;
        }
        ServiceWorkerPaymentAppBridgeJni.get().getServiceWorkerPaymentAppsInfo(profile, callback);
    }

    /**
     * Notify closing the opened payment app window.
     *
     * @param paymentRequestWebContents The web contents in the opened window. Can be null.
     * @param responseType The type of response for payment event, used to decide the user-visible
     *     error message, defined in {@link PaymentEventResponseType}.
     */
    public static void onClosingPaymentAppWindow(
            @Nullable WebContents paymentRequestWebContents, int responseType) {
        if (paymentRequestWebContents == null || paymentRequestWebContents.isDestroyed()) return;
        ServiceWorkerPaymentAppBridgeJni.get()
                .onClosingPaymentAppWindow(paymentRequestWebContents, responseType);
    }

    /**
     * Called when payment handler's window is being opened.
     *
     * @param paymentRequestWebContents The web contents of the merchant's frame, cannot be null.
     * @param paymentHandlerWebContents The web contents of the payment handler, cannot be null.
     */
    public static void onOpeningPaymentAppWindow(
            WebContents paymentRequestWebContents, WebContents paymentHandlerWebContents) {
        if (paymentRequestWebContents == null || paymentRequestWebContents.isDestroyed()) return;
        if (paymentHandlerWebContents == null || paymentHandlerWebContents.isDestroyed()) return;
        ServiceWorkerPaymentAppBridgeJni.get()
                .onOpeningPaymentAppWindow(
                        /* paymentRequestWebContents= */ paymentRequestWebContents,
                        /* paymentHandlerWebContents= */ paymentHandlerWebContents);
    }

    /**
     * Get the ukm source id for the invoked payment app.
     * @param swScope The scope of the invoked payment app.
     */
    public static long getSourceIdForPaymentAppFromScope(GURL swScope) {
        return ServiceWorkerPaymentAppBridgeJni.get().getSourceIdForPaymentAppFromScope(swScope);
    }

    @CalledByNative
    private static void onHasServiceWorkerPaymentApps(
            HasServiceWorkerPaymentAppsCallback callback, boolean hasPaymentApps) {
        ThreadUtils.assertOnUiThread();

        callback.onHasServiceWorkerPaymentAppsResponse(hasPaymentApps);
    }

    @CalledByNative
    private static Map<String, Pair<String, @Nullable Bitmap>> createPaymentAppsInfo() {
        return new HashMap<>();
    }

    @CalledByNative
    private static void addPaymentAppInfo(
            Map<String, Pair<String, @Nullable Bitmap>> appsInfo,
            @JniType("std::string") String scope,
            @JniType("std::string") String name,
            @Nullable Bitmap icon) {
        appsInfo.put(scope, new Pair<>(name, icon));
    }

    @CalledByNative
    private static void onGetServiceWorkerPaymentAppsInfo(
            GetServiceWorkerPaymentAppsInfoCallback callback,
            Map<String, Pair<String, @Nullable Bitmap>> appsInfo) {
        ThreadUtils.assertOnUiThread();

        callback.onGetServiceWorkerPaymentAppsInfo(appsInfo);
    }

    @NativeMethods
    interface Natives {
        void hasServiceWorkerPaymentApps(
                @JniType("Profile*") Profile profile, HasServiceWorkerPaymentAppsCallback callback);

        void getServiceWorkerPaymentAppsInfo(
                @JniType("Profile*") Profile profile,
                GetServiceWorkerPaymentAppsInfoCallback callback);

        void onClosingPaymentAppWindow(
                @JniType("content::WebContents*") WebContents paymentRequestWebContents,
                int reason);

        void onOpeningPaymentAppWindow(
                @JniType("content::WebContents*") WebContents paymentRequestWebContents,
                @JniType("content::WebContents*") WebContents paymentHandlerWebContents);

        long getSourceIdForPaymentAppFromScope(@JniType("GURL") GURL swScope);
    }
}
