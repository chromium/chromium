// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.activity;

import android.content.Context;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.SnackbarManageable;

/** Delegate for showing a Glic task-in-progress snackbar when a {@code SnackbarActivity} starts. */
@NullMarked
public interface GlicTaskSnackbarDelegate {
    /** Shows a Glic task-in-progress snackbar if applicable for the given profile and activity. */
    void maybeShowForSnackbarActivity(
            SnackbarManageable snackbarManageable, Profile profile, Context context);
}
