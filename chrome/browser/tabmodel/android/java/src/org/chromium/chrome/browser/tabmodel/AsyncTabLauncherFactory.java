// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import android.app.Activity;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/** Factory for creating {@link AsyncTabLauncher} instances. */
@NullMarked
public interface AsyncTabLauncherFactory {
    /**
     * Creates an {@link AsyncTabLauncher}.
     *
     * @param incognito Whether the launcher creates incognito tabs.
     * @param activity Optional originating {@link Activity} used to start the launch intent.
     * @return A new {@link AsyncTabLauncher}.
     */
    AsyncTabLauncher create(boolean incognito, @Nullable Activity activity);
}
