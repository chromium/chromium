// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.media.immersive_playback;

import android.content.Context;

import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.xr.scenecore.XrSurfaceEntityHolder;
import org.chromium.ui.xr.scenecore.XrSurfaceEntityView;

/** Test {@link XrSurfaceEntityView} returning a caller-supplied {@link XrSurfaceEntityHolder}. */
@NullMarked
public class TestSurfaceEntityView extends XrSurfaceEntityView {
    private final XrSurfaceEntityHolder mHolder;

    public TestSurfaceEntityView(Context context, XrSurfaceEntityHolder holder) {
        super(context);
        mHolder = holder;
    }

    @Override
    public XrSurfaceEntityHolder getHolder() {
        return mHolder;
    }
}
