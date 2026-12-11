// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import android.content.ComponentName;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.content_public.browser.LoadUrlParams;

import java.lang.ref.WeakReference;

/** Class for handling tab reparenting operations across multiple activities. */
@NullMarked
public class TabReparentingParams implements AsyncTabParams {
    private final Tab mTabToReparent;
    private final @Nullable WeakReference<TabModelSelector> mSourceSelector;
    private final boolean mShouldReload;
    private final @Nullable Runnable mFinalizeCallback;
    private final long mRecreationToken;

    /**
     * Constructs parameters for reparenting a tab across activities.
     *
     * @param tabToReparent The tab being moved to another activity.
     * @param sourceSelector The {@link TabModelSelector} the tab is still attached to. Non-null
     *     only when that selector is in reparenting mode (activity recreation; see {@link
     *     TabModelSelector#isReparentingInProgress()}), where removing the tab from its model is
     *     deferred until reparenting finishes or these params are destroyed. Null in all other
     *     cases, where the selector removes the tab from its model as soon as it is detached.
     * @param shouldReload Whether the tab should be reloaded once attached during activity
     *     recreation in {@code ChromeTabCreator#createFrozenTab()}. Typically {@code false} except
     *     when an in-progress load was interrupted for activity recreation: cross-activity
     *     reparenting keeps existing {@code WebContents} state, unloaded/discarded background tabs
     *     stay deferred, and any active/foreground tab needing a reload restores naturally via
     *     {@code Tab#show} when selected.
     * @param finalizeCallback Run once reparenting has finished. Null if there is nothing to do.
     * @param recreationToken The token of the activity recreation the tab is parked for, or {@link
     *     AsyncTabParams#NO_RECREATION_TOKEN} if this is not an activity recreation. See {@link
     *     AsyncTabParams#getRecreationToken()}.
     */
    public TabReparentingParams(
            Tab tabToReparent,
            @Nullable TabModelSelector sourceSelector,
            boolean shouldReload,
            @Nullable Runnable finalizeCallback,
            long recreationToken) {
        mTabToReparent = tabToReparent;
        mSourceSelector = sourceSelector != null ? new WeakReference<>(sourceSelector) : null;
        mShouldReload = shouldReload;
        mRecreationToken = recreationToken;
        mFinalizeCallback =
                sourceSelector == null
                        ? finalizeCallback
                        : () -> {
                            if (finalizeCallback != null) finalizeCallback.run();
                            detachFromOriginalModel();
                        };
    }

    @Override
    public @Nullable LoadUrlParams getLoadUrlParams() {
        return null;
    }

    @Override
    public @Nullable Integer getRequestId() {
        return null;
    }

    @Override
    public @Nullable ComponentName getComponentName() {
        return null;
    }

    @Override
    public Tab getTabToReparent() {
        return mTabToReparent;
    }

    @Override
    public boolean shouldReload() {
        return mShouldReload;
    }

    @Override
    public @Nullable Runnable getFinalizeCallback() {
        return mFinalizeCallback;
    }

    @Override
    public long getRecreationToken() {
        return mRecreationToken;
    }

    @Override
    public boolean defersDetachFrom(TabModelSelector selector) {
        return mSourceSelector != null && mSourceSelector.get() == selector;
    }

    @Override
    public void detachFromOriginalModel() {
        if (mSourceSelector == null) return;
        TabModelSelector selector = mSourceSelector.get();
        mSourceSelector.clear();
        if (selector != null) {
            selector.detachTabForReparenting(mTabToReparent);
        }
    }

    @Override
    public @TabDestroyStatus int destroy() {
        detachFromOriginalModel();
        return mTabToReparent.destroy();
    }
}
