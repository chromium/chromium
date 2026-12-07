// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.support_lib_glue;

import static org.chromium.support_lib_glue.SupportLibWebViewChromiumFactory.recordApiCall;

import org.jspecify.annotations.Nullable;

import org.chromium.android_webview.AwPage;
import org.chromium.android_webview.common.Lifetime;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.support_lib_boundary.WebViewPageBoundaryInterface;
import org.chromium.support_lib_boundary.util.BoundaryInterfaceReflectionUtil;
import org.chromium.support_lib_glue.SupportLibWebViewChromiumFactory.ApiCall;

import java.lang.reflect.InvocationHandler;
import java.util.concurrent.Callable;
import java.util.concurrent.Executor;
import java.util.function.Consumer;

/**
 * Adapter between WebViewPageBoundaryInterface and Page.
 *
 * <p>Once created, instances are kept alive by the peer Page.
 */
@Lifetime.Temporary
class SupportLibWebViewPageAdapter implements WebViewPageBoundaryInterface {
    private final AwPage mPage;

    SupportLibWebViewPageAdapter(AwPage page) {
        mPage = page;
    }

    @Override
    public Object getOrCreatePeer(Callable<Object> creationCallable) {
        return mPage.getOrCreateSupportLibObject(creationCallable);
    }

    @Override
    public String getUrl() {
        try (TraceEvent event = TraceEvent.scoped("WebView.APICall.AndroidX.PAGE_GET_URL")) {
            recordApiCall(ApiCall.PAGE_GET_URL);
            return mPage.getUrl();
        }
    }

    @Override
    public /* PageState */ InvocationHandler snapshotState() {
        try (TraceEvent event = TraceEvent.scoped("WebView.APICall.AndroidX.PAGE_SNAPSHOT_STATE")) {
            recordApiCall(ApiCall.PAGE_SNAPSHOT_STATE);
            return BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                    new SupportLibWebViewPageStateAdapter(mPage.snapshotState()));
        }
    }

    @Override
    public void getCanonicalUrl(Executor executor, Consumer<@Nullable String> callback) {
        ThreadUtils.checkUiThread();
        if (executor == null || callback == null) {
            throw new IllegalArgumentException("Executor and callback must not be null");
        }
        try (TraceEvent event =
                TraceEvent.scoped("WebView.APICall.AndroidX.PAGE_GET_CANONICAL_URL")) {
            recordApiCall(ApiCall.PAGE_GET_CANONICAL_URL);
            mPage.getCanonicalUrl(
                    canonicalUrl -> executor.execute(() -> callback.accept(canonicalUrl)));
        }
    }
}
