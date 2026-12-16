// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.interaction;

import android.app.Activity;
import android.graphics.Rect;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/** Sample tracked element used in tests; not backed by any actual UI. */
@NullMarked
public class TestTrackedElement extends TrackedElement {
    private boolean mAttachedToWindow;
    private boolean mFrameworkVisible;
    private Rect mBounds;
    private final Activity mActivity;

    @Override
    protected boolean computeFrameworkVisibility() {
        return mFrameworkVisible;
    }

    @Override
    protected Activity getActivity() {
        return mActivity;
    }

    /**
     * Create the element. The secondary ID can be explicitly specified to override the default
     * generation.
     */
    public TestTrackedElement(
            String initialNativeIdentifier,
            @Nullable String secondaryId,
            Activity activity,
            boolean initiallyAttached,
            boolean initiallyVisible) {
        super(initialNativeIdentifier, secondaryId);
        mAttachedToWindow = initiallyAttached;
        mFrameworkVisible = initiallyVisible;
        mActivity = activity;
        mBounds = new Rect();
        if (mAttachedToWindow) {
            register();
        }
    }

    public void setFrameworkVisible(boolean frameworkVisible, boolean sendUpdate) {
        mFrameworkVisible = frameworkVisible;
        if (mAttachedToWindow && sendUpdate) {
            maybeUpdateVisibility();
        }
    }

    public void setAttachedToWindow(boolean attachedToWindow) {
        if (mAttachedToWindow == attachedToWindow) {
            return;
        }
        mAttachedToWindow = attachedToWindow;
        if (attachedToWindow) {
            register();
        } else {
            unregister();
        }
    }

    public void setBoundsRect(Rect bounds) {
        mBounds = bounds;
    }

    @Override
    public Rect getBoundsInScreen() {
        return mBounds;
    }
}
