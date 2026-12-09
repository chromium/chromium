// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util.multidisplay;

import android.hardware.display.DisplayManager;
import android.os.Handler;
import android.os.HandlerThread;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.HashSet;
import java.util.Set;

/**
 * Watches {@link DisplayManager} for as long as a {@link SimulatedDisplayRule} is active.
 *
 * <p>It records which displays have been announced, so a caller can wait for a display that
 * appeared after it wrote the overlay setting. Callbacks arrive on a dedicated thread, so they
 * don't depend on the UI thread being idle.
 */
@NullMarked
final class DisplayMonitor implements DisplayManager.DisplayListener {
    private static final String TAG = "SimDisplayMonitor";

    private final DisplayManager mDisplayManager;
    private final Object mLock = new Object();

    /** Display ids announced through {@link #onDisplayAdded} since {@link #start}. */
    private final Set<Integer> mAnnounced = new HashSet<>();

    private @Nullable HandlerThread mThread;

    DisplayMonitor(DisplayManager displayManager) {
        mDisplayManager = displayManager;
    }

    /** Starts listening. */
    void start() {
        assert mThread == null;
        HandlerThread thread = new HandlerThread(TAG);
        thread.start();
        mThread = thread;
        mDisplayManager.registerDisplayListener(this, new Handler(thread.getLooper()));
    }

    /** Stops listening and forgets everything recorded. Safe to call when not started. */
    void stop() {
        HandlerThread thread = mThread;
        if (thread == null) return;
        mDisplayManager.unregisterDisplayListener(this);
        thread.quitSafely();
        mThread = null;
        synchronized (mLock) {
            mAnnounced.clear();
        }
    }

    /** Returns a copy of the display ids announced since {@link #start}. */
    Set<Integer> getAnnounced() {
        synchronized (mLock) {
            return new HashSet<>(mAnnounced);
        }
    }

    @Override
    public void onDisplayAdded(int displayId) {
        synchronized (mLock) {
            mAnnounced.add(displayId);
        }
    }

    @Override
    public void onDisplayRemoved(int displayId) {
        synchronized (mLock) {
            mAnnounced.remove(displayId);
        }
    }

    @Override
    public void onDisplayChanged(int displayId) {}
}
