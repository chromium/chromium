// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.bubble;

import org.chromium.base.UnownedUserDataKey;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;

/** Binds a {@link BubbleManager} to a {@link WindowAndroid}. */
@NullMarked
public final class BubbleManagerProvider {
    private static final UnownedUserDataKey<BubbleManager> KEY = new UnownedUserDataKey<>();

    private BubbleManagerProvider() {}

    /**
     * Returns the {@link BubbleManager} attached to {@code windowAndroid}, or null if none is
     * attached (e.g., on form factors or embedders that do not host bubbles).
     */
    public static @Nullable BubbleManager from(@Nullable WindowAndroid windowAndroid) {
        if (windowAndroid == null) return null;
        return KEY.retrieveDataFromHost(windowAndroid.getUnownedUserDataHost());
    }

    /** Attaches {@code manager} to {@code windowAndroid}. */
    public static void attach(WindowAndroid windowAndroid, BubbleManager manager) {
        KEY.attachToHost(windowAndroid.getUnownedUserDataHost(), manager);
    }

    /** Detaches {@code manager} from all windows it was attached to. */
    public static void detach(BubbleManager manager) {
        KEY.detachFromAllHosts(manager);
    }
}
