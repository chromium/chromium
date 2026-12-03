// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/** A critical action to show in the "Gemini actions" panel of a history item. */
@NullMarked
public final class CriticalActionItem {
    /** Localized label of the action. */
    public final String label;

    /**
     * Tooltip of the action's row, also announced as its click action, e.g. "Go to downloads". Only
     * used when the row is clickable.
     */
    public final @Nullable String tooltip;

    /** Opens the surface where the action can be reviewed, or null if there's none. */
    public final @Nullable Runnable onClick;

    public CriticalActionItem(String label, @Nullable String tooltip, @Nullable Runnable onClick) {
        this.label = label;
        this.tooltip = tooltip;
        this.onClick = onClick;
    }
}
