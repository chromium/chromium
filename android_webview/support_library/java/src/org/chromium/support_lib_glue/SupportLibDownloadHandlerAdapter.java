// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.support_lib_glue;

import android.webkit.WebView;

import org.chromium.android_webview.AwContents;
import org.chromium.android_webview.AwDownloadHandler;
import org.chromium.android_webview.AwWebDownload;
import org.chromium.android_webview.AwWebDownloadDangerType;
import org.chromium.android_webview.common.Lifetime;
import org.chromium.base.TraceEvent;
import org.chromium.build.annotations.NullMarked;
import org.chromium.support_lib_boundary.DownloadHandlerBoundaryInterface;
import org.chromium.support_lib_boundary.DownloadHandlerBoundaryInterface.DangerType;
import org.chromium.support_lib_boundary.util.BoundaryInterfaceReflectionUtil;
import org.chromium.support_lib_boundary.util.Features;

import java.lang.reflect.InvocationHandler;
import java.util.concurrent.Executor;

/** Support library glue AwDownloadHandler, which passes each download to an AndroidX handler. */
@Lifetime.WebView
@NullMarked
class SupportLibDownloadHandlerAdapter implements AwDownloadHandler {
    // The AwContents this handler is set on, which owns this object.
    private final AwContents mAwContents;
    private final Executor mExecutor;
    private final DownloadHandlerBoundaryInterface mImpl;
    private final String[] mSupportedFeatures;

    SupportLibDownloadHandlerAdapter(
            AwContents awContents,
            Executor executor,
            /* DownloadHandler */ InvocationHandler handler) {
        mAwContents = awContents;
        mExecutor = executor;
        mImpl =
                BoundaryInterfaceReflectionUtil.castToSuppLibClass(
                        DownloadHandlerBoundaryInterface.class, handler);
        mSupportedFeatures = mImpl.getSupportedFeatures();
    }

    @Override
    public void onDownloadRequested(AwWebDownload download) {
        // Looked up for each download, since the AwContents can be moved to another WebView.
        WebView webView = (WebView) mAwContents.getPrimaryContainerView();
        /* WebDownload */ InvocationHandler webDownload =
                BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                        new SupportLibWebDownloadAdapter(download));
        mExecutor.execute(() -> callHandler(webView, webDownload));
    }

    @Override
    public void onDangerousDownloadRequested(
            AwWebDownload download, @AwWebDownloadDangerType int dangerType) {
        if (!BoundaryInterfaceReflectionUtil.containsFeature(
                mSupportedFeatures, Features.DANGEROUS_DOWNLOAD_HANDLER)) {
            download.cancel();
            return;
        }
        @DangerType int boundaryDangerType;
        switch (dangerType) {
            case AwWebDownloadDangerType.INSECURE -> boundaryDangerType = DangerType.INSECURE;
            case AwWebDownloadDangerType.DANGEROUS_FILE_TYPE ->
                    boundaryDangerType = DangerType.DANGEROUS_FILE_TYPE;
            default -> {
                // Fail closed if native produces a danger type this adapter does not support.
                download.cancel();
                return;
            }
        }
        // Looked up for each download, since the AwContents can be moved to another WebView.
        WebView webView = (WebView) mAwContents.getPrimaryContainerView();
        /* WebDownload */ InvocationHandler webDownload =
                BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                        new SupportLibWebDownloadAdapter(download));
        mExecutor.execute(
                () -> {
                    try (TraceEvent event =
                            TraceEvent.scoped(
                                    "WebView.APICallback.AndroidX.ON_DANGEROUS_DOWNLOAD_REQUESTED")) {
                        mImpl.onDangerousDownloadRequested(
                                webView, webDownload, boundaryDangerType);
                    }
                });
    }

    private void callHandler(WebView webView, /* WebDownload */ InvocationHandler download) {
        try (TraceEvent event =
                TraceEvent.scoped("WebView.APICallback.AndroidX.ON_DOWNLOAD_REQUESTED")) {
            mImpl.onDownloadRequested(webView, download);
        }
    }
}
