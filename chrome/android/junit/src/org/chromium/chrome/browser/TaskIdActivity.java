// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import android.app.Activity;

import org.chromium.build.annotations.NullMarked;

/**
 * {@link Activity} subclass with a configurable {@link #getTaskId()} for Robolectric tests, since
 * Robolectric's ShadowActivity always returns 0 and has no setter.
 */
@NullMarked
public class TaskIdActivity extends Activity {
    private int mTaskId;

    public void setTaskId(int taskId) {
        mTaskId = taskId;
    }

    @Override
    public int getTaskId() {
        return mTaskId;
    }
}
