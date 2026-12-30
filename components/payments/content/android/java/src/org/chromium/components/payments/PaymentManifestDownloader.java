// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.payments;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

/** See comment in: components/payments/content/payment_manifest_downloader.h */
@JNINamespace("payments")
@NullMarked
public class PaymentManifestDownloader {
    @JniType("::payments::PaymentManifestDownloaderAndroid")
    interface NativePaymentManifestDownloaderAndroid extends JniTypeToken {}

    /** Interface for the callback to invoke when finished downloading. */
    public interface ManifestDownloadCallback {
        /**
         * Called on successful download of a payment method manifest.
         *
         * @param paymentMethodManifestUrl The URL of the payment method manifest after all
         *     redirects and the optional HTTP Link rel=payment-method-manifest header have been
         *     followed.
         * @param paymentMethodManifestOrigin The origin of the payment method manifest after all
         *     redirects and the optional HTTP Link rel=payment-method-manifest header have been
         *     followed.
         * @param content The successfully downloaded payment method manifest.
         */
        @CalledByNative
        void onPaymentMethodManifestDownloadSuccess(
                @JniType("GURL") GURL paymentMethodManifestUrl,
                @JniType("url::Origin") Origin paymentMethodManifestOrigin,
                @JniType("std::string") String content);

        /**
         * Called on successful download of a web app manifest.
         *
         * @param content The successfully downloaded web app manifest.
         */
        @CalledByNative
        void onWebAppManifestDownloadSuccess(@JniType("std::string") String content);

        /**
         * Called on failed download.
         *
         * @param errorMessage The error message, which could be empty or null.
         */
        @CalledByNative
        void onManifestDownloadFailure(@JniType("std::string") String errorMessage);
    }

    private @Nullable JniUniquePtr<NativePaymentManifestDownloaderAndroid> mNativeObject;
    private @Nullable CSPCheckerBridge mCSPCheckerBridge;

    /**
     * Initializes the native downloader.
     *
     * @param webContents The web contents to use as the context for the downloads. If this goes
     *     away, pending downloads are cancelled.
     * @param renderFrameHost The initiator render frame host.
     * @param cspChecker The Content-Security-Policy (CSP) checker.
     */
    public void initialize(
            WebContents webContents, RenderFrameHost renderFrameHost, CSPChecker cspChecker) {
        ThreadUtils.assertOnUiThread();
        assert mNativeObject == null;
        mCSPCheckerBridge = new CSPCheckerBridge(cspChecker);
        mNativeObject =
                PaymentManifestDownloaderJni.get()
                        .init(
                                webContents,
                                renderFrameHost,
                                mCSPCheckerBridge.getNativeCSPChecker());
    }

    /**
     * @return Whether the native downloader is initialized.
     */
    public boolean isInitialized() {
        ThreadUtils.assertOnUiThread();
        return mNativeObject != null;
    }

    /**
     * Downloads the payment method manifest file asynchronously.
     *
     * @param merchantOrigin The origin of the iframe that invoked the PaymentRequest API.
     * @param methodName The payment method name that is a URI with HTTPS scheme.
     * @param callback The callback to invoke when finished downloading.
     */
    public void downloadPaymentMethodManifest(
            Origin merchantOrigin, GURL methodName, ManifestDownloadCallback callback) {
        ThreadUtils.assertOnUiThread();
        assert mNativeObject != null;
        assert merchantOrigin != null;
        PaymentManifestDownloaderJni.get()
                .downloadPaymentMethodManifest(mNativeObject, merchantOrigin, methodName, callback);
    }

    /**
     * Downloads the web app manifest file asynchronously.
     *
     * @param paymentMethodManifestOrigin The origin of the payment method manifest that is pointing
     *     to this web app manifest.
     * @param webAppManifestUrl The web app manifest URL with HTTPS scheme.
     * @param callback The callback to invoke when finished downloading.
     */
    public void downloadWebAppManifest(
            Origin paymentMethodManifestOrigin,
            GURL webAppManifestUrl,
            ManifestDownloadCallback callback) {
        ThreadUtils.assertOnUiThread();
        assert mNativeObject != null;
        assert paymentMethodManifestOrigin != null;
        PaymentManifestDownloaderJni.get()
                .downloadWebAppManifest(
                        mNativeObject, paymentMethodManifestOrigin, webAppManifestUrl, callback);
    }

    /** Destroys the native downloader. */
    public void destroy() {
        ThreadUtils.assertOnUiThread();
        assert mNativeObject != null;
        mNativeObject.destroy();
        mNativeObject = null;
        if (mCSPCheckerBridge != null) mCSPCheckerBridge.destroy();
    }

    /** @return An opaque origin to be used in tests. */
    public static Origin createOpaqueOriginForTest() {
        return PaymentManifestDownloaderJni.get().createOpaqueOriginForTest();
    }

    @NativeMethods
    interface Natives {
        @Nullable JniUniquePtr<NativePaymentManifestDownloaderAndroid> init(
                @JniType("content::WebContents*") WebContents webContents,
                @JniType("content::RenderFrameHost*") RenderFrameHost renderFrameHost,
                long nativeCSPCheckerAndroid);

        void downloadPaymentMethodManifest(
                JniPtr<NativePaymentManifestDownloaderAndroid> self,
                @JniType("url::Origin") Origin merchantOrigin,
                @JniType("GURL") GURL methodName,
                ManifestDownloadCallback callback);

        void downloadWebAppManifest(
                JniPtr<NativePaymentManifestDownloaderAndroid> self,
                @JniType("url::Origin") Origin paymentMethodManifestOrigin,
                @JniType("GURL") GURL webAppManifestUri,
                ManifestDownloadCallback callback);

        @JniType("url::Origin")
        Origin createOpaqueOriginForTest();
    }
}
