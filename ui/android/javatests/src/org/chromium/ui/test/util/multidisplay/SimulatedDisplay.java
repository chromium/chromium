// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util.multidisplay;

import android.content.Context;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.view.Display;

import org.chromium.base.ContextUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.Locale;

/**
 * A display created by {@link SimulatedDisplayRule#addDisplay}. It is the test's handle to that
 * display: helpers take its display id, and {@link SimulatedDisplayRule#remove} takes the handle.
 */
@NullMarked
public final class SimulatedDisplay {
    private final int mDisplayId;
    private final DisplaySpec mSpec;
    private final String mUniqueId;

    SimulatedDisplay(int displayId, DisplaySpec spec, String uniqueId) {
        mDisplayId = displayId;
        mSpec = spec;
        mUniqueId = uniqueId;
    }

    /** Returns the id the OS gave the display. */
    public int getDisplayId() {
        return mDisplayId;
    }

    /** Returns the spec the display was created with. */
    public DisplaySpec getSpec() {
        return mSpec;
    }

    /**
     * Returns the {@link Display}, read from {@link DisplayManager} when this is called, or null if
     * the display no longer exists.
     */
    public @Nullable Display getDisplay() {
        Context context = ContextUtils.getApplicationContext();
        return context.getSystemService(DisplayManager.class).getDisplay(mDisplayId);
    }

    /** Returns the display's bounds in its own pixel coordinates: its origin is (0, 0). */
    public Rect getBounds() {
        return new Rect(0, 0, mSpec.getWidthPx(), mSpec.getHeightPx());
    }

    /** Returns the {@code unique_id} the display was created with. */
    String getUniqueId() {
        return mUniqueId;
    }

    @Override
    public String toString() {
        return String.format(
                Locale.US,
                "SimulatedDisplay{id=%d, %s, unique_id=%s}",
                mDisplayId,
                mSpec,
                mUniqueId);
    }
}
