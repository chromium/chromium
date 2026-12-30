// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_bottom_sheet;

import android.view.View;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.WebContents;

/** Lightweight host for auxiliary WebContents (e.g. top toolbar, overlay scrim). */
@NullMarked
interface AuxiliaryWebContentsHost {
    void setWebContents(@Nullable WebContents webContents);

    @Nullable View getView();

    @Nullable WebContents getWebContents();

    void destroy();
}
