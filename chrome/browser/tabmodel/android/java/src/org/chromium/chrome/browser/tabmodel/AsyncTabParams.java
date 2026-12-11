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

/** Interface for handling tab related async operations over multiple activities. */
@NullMarked
public interface AsyncTabParams {
    /** Returned by {@link #getRecreationToken()} for params not parked for a recreation. */
    long NO_RECREATION_TOKEN = 0;

    /** Returns the {@link LoadUrlParams} associated with the initial URL to load. */
    @Nullable LoadUrlParams getLoadUrlParams();

    /** Returns the request ID (tab ID) for this {@link AsyncTabParams}. */
    @Nullable Integer getRequestId();

    /** Returns the {@link ComponentName} that should handle this Intent. */
    @Nullable ComponentName getComponentName();

    /** Returns the tab that would be reparenting through this {@link AsyncTabParams}. */
    @Nullable Tab getTabToReparent();

    /**
     * Returns whether the tab to reparent should be reloaded once attached during activity
     * recreation.
     */
    boolean shouldReload();

    /** Returns the callback to run once tab reparenting has finished, if any. */
    @Nullable Runnable getFinalizeCallback();

    /**
     * Returns the token of the activity recreation the tab is parked for, or {@link
     * #NO_RECREATION_TOKEN}. If the recreation is abandoned, the activity holding the same token
     * destroys the tab.
     */
    default long getRecreationToken() {
        return NO_RECREATION_TOKEN;
    }

    /**
     * Returns whether these params will detach the tab from {@code selector} on finalize/destroy,
     * so {@code selector} can defer detaching on {@code onActivityAttachmentChanged(null)}.
     */
    default boolean defersDetachFrom(TabModelSelector selector) {
        return false;
    }

    /** Detaches the tab to reparent from its source {@link TabModelSelector}, if still pending. */
    void detachFromOriginalModel();

    /**
     * Destroy any internal fields if it is necessary.
     *
     * @return How the tab to reparent, if any, was shut down. {@link TabDestroyStatus#NO_SHUTDOWN}
     *     if there is no tab to reparent.
     */
    @TabDestroyStatus
    int destroy();
}
