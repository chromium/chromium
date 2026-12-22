// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import android.content.ClipDescription;
import android.os.PersistableBundle;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.UUID;

/**
 * Random per-drag token that prevents external apps from forging internal Chrome drops. Clients
 * must call {@link #beginDrag()} when a drag starts and {@link #endDrag()} when it ends.
 */
@NullMarked
public final class ChromeActiveDragToken {
    private static final String EXTRA_ACTIVE_DRAG_TOKEN =
            "org.chromium.chrome.browser.dragdrop.token";

    /** Token of the active Chrome-started drag, or null if none is in progress. */
    private static @Nullable String sActiveToken;

    private ChromeActiveDragToken() {}

    /**
     * Call once when a drag starts, before building its ClipData. Only one drag can be active, so
     * the previous drag must have been ended with {@link #endDrag()}.
     */
    public static void beginDrag() {
        assert sActiveToken == null : "Previous drag was not ended with endDrag().";
        sActiveToken = UUID.randomUUID().toString();
    }

    /** Call on ACTION_DRAG_ENDED, or if View#startDragAndDrop() fails. */
    public static void endDrag() {
        sActiveToken = null;
    }

    /** Writes the active drag's token into {@code extras}. */
    static void attach(PersistableBundle extras) {
        assert sActiveToken != null : "beginDrag() must be called before building drag ClipData.";
        extras.putString(EXTRA_ACTIVE_DRAG_TOKEN, sActiveToken);
    }

    /**
     * Returns whether {@code desc} belongs to the drag Chrome currently has in progress, i.e. its
     * extras' {@link #EXTRA_ACTIVE_DRAG_TOKEN} value matches the active drag's token.
     */
    static boolean verify(@Nullable ClipDescription desc) {
        if (sActiveToken == null || desc == null || desc.getExtras() == null) return false;
        return sActiveToken.equals(desc.getExtras().getString(EXTRA_ACTIVE_DRAG_TOKEN));
    }
}
