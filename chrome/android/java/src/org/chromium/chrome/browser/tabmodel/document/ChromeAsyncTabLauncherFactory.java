// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel.document;

import android.app.Activity;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.ServiceImpl;
import org.chromium.chrome.browser.tabmodel.AsyncTabLauncher;
import org.chromium.chrome.browser.tabmodel.AsyncTabLauncherFactory;

/** {@link ServiceImpl} implementation of {@link AsyncTabLauncherFactory}. */
@NullMarked
@ServiceImpl(AsyncTabLauncherFactory.class)
public final class ChromeAsyncTabLauncherFactory implements AsyncTabLauncherFactory {
    @Override
    public AsyncTabLauncher create(boolean incognito, @Nullable Activity activity) {
        return new ChromeAsyncTabLauncher(incognito, activity);
    }
}
