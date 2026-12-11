// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multiwindow;

import android.app.Activity;
import android.content.Intent;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/** Stateless delegate for multi-window intent routing and capability checks. */
@NullMarked
public interface MultiWindowIntentDelegate {
    /**
     * Attempts to launch {@code intent} in an existing Chrome window instance.
     *
     * @param intent The intent to dispatch.
     * @param instanceId The target window instance ID.
     * @return Whether the intent was handled by an existing instance.
     */
    boolean launchIntentInInstance(Intent intent, int instanceId);

    /**
     * Configures {@code intent} with multi-window target activity, flags, and extras for opening in
     * a new or other window.
     *
     * @param intent The intent to configure.
     * @param sourceActivity The originating activity.
     */
    void prepareNewWindowIntent(Intent intent, Activity sourceActivity);

    /**
     * Returns whether opening a link or bookmark in a new or other window is supported.
     *
     * @param activity The originating activity, if available.
     * @return Whether opening in a new window is supported.
     */
    boolean isOpenInNewWindowSupported(@Nullable Activity activity);
}
