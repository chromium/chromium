// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview;

import androidx.annotation.AnyThread;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.Page;
import org.chromium.content_public.browser.PageState;
import org.chromium.url.GURL;

import java.util.function.BiFunction;

/** Represents a Page and is exposed to embedders. See also AwNavigationListener */
@NullMarked
public class AwPage extends AwSupportLibIsomorphic {
    private final Page mPage;
    private final BiFunction<AwPage, PageState, @Nullable AwPageState> mPageStateProvider;

    public AwPage(
            Page page, BiFunction<AwPage, PageState, @Nullable AwPageState> pageStateProvider) {
        mPage = page;
        mPageStateProvider = pageStateProvider;
    }

    public String getUrl() {
        return mPage.getUrl().getSpec();
    }

    /**
     * Asynchronously fetches the canonical URL for this page and passes it to {@code callback}, or
     * {@code null} if unavailable (e.g., none is set, invalid, non-HTTP(S), or the page was
     * destroyed). Note that the URL may be cross-origin and should not be considered trustworthy.
     */
    public void getCanonicalUrl(Callback<@Nullable String> callback) {
        mPage.getCanonicalUrl(
                (@Nullable GURL canonicalUrl) -> {
                    if (canonicalUrl == null || !canonicalUrl.isValid()) {
                        callback.onResult(null);
                        return;
                    }
                    callback.onResult(canonicalUrl.getSpec());
                });
    }

    public @Nullable AwPageState snapshotState() {
        return mPageStateProvider.apply(this, getMostRecentPageState());
    }

    @AnyThread
    public PageState getMostRecentPageState() {
        return mPage.getMostRecentPageState();
    }

    public Page getInternalPageForTesting() {
        return mPage;
    }
}
