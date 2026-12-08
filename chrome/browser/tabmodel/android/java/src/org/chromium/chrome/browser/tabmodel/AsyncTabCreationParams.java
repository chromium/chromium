// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import android.content.ComponentName;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.content_public.browser.LoadUrlParams;

/**
 * Data that will be used later when a Tab is opened via an intent. Often only the necessary subset
 * of the data will be set. All data is removed once the Tab finishes initializing.
 */
@NullMarked
public class AsyncTabCreationParams implements AsyncTabParams {
    /** Parameters used for opening a URL in the new Tab. */
    private final LoadUrlParams mLoadUrlParams;

    /** The tab launch request ID from the ServiceTabLauncher. */
    private final @Nullable Integer mRequestId;

    /** Specifies which component to fire the Intent at. */
    private final @Nullable ComponentName mComponentName;

    /** Create parameters for creating a Tab asynchronously. */
    public AsyncTabCreationParams(LoadUrlParams loadUrlParams) {
        this(loadUrlParams, /* requestId= */ null, /* componentName= */ null);
    }

    /** Called by ServiceTabLauncher to create tabs via service workers. */
    public AsyncTabCreationParams(LoadUrlParams loadUrlParams, Integer requestId) {
        this(loadUrlParams, requestId, /* componentName= */ null);
        assert requestId != null;
    }

    /** Called by OfflinePageDownloadBridge to create tabs for Offline Pages. */
    public AsyncTabCreationParams(LoadUrlParams loadUrlParams, ComponentName name) {
        this(loadUrlParams, /* requestId= */ null, name);
        assert name != null;
    }

    @Override
    public LoadUrlParams getLoadUrlParams() {
        return mLoadUrlParams;
    }

    @Override
    public @Nullable Integer getRequestId() {
        return mRequestId;
    }

    @Override
    public @Nullable ComponentName getComponentName() {
        return mComponentName;
    }

    private AsyncTabCreationParams(
            LoadUrlParams loadUrlParams,
            @Nullable Integer requestId,
            @Nullable ComponentName componentName) {
        assert loadUrlParams != null;

        // These parameters are set in very, very specific and exclusive circumstances.
        assert requestId == null || componentName == null
                : "requestId and componentName are mutually exclusive.";

        mLoadUrlParams = loadUrlParams;
        mRequestId = requestId;
        mComponentName = componentName;
    }

    @Override
    public @Nullable Tab getTabToReparent() {
        return null;
    }

    @Override
    public boolean shouldReload() {
        return false;
    }

    @Override
    public @Nullable Runnable getFinalizeCallback() {
        return null;
    }

    @Override
    public void detachFromOriginalModel() {}

    @Override
    public @TabDestroyStatus int destroy() {
        mLoadUrlParams.destroyAdditionalNavigationParams();
        return TabDestroyStatus.NO_SHUTDOWN;
    }
}
