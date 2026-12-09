// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import android.content.Context;
import android.content.Intent;
import android.net.Uri;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/** Builds internal media viewer intents for modular download code. */
@NullMarked
public interface MediaViewerIntentHelper {
    /**
     * Creates an {@link Intent} that opens the given file in an internal media viewer.
     *
     * @param displayUri {@link Uri} to display to the user, ideally in file:// form.
     * @param contentUri content:// {@link Uri} pointing at the file.
     * @param mimeType MIME type of the file.
     * @param allowExternalAppHandlers Whether the viewer should allow opening with another app.
     * @param allowShareAction Whether the viewer should allow the share action.
     * @param isIncognito Whether the file belongs to an incognito profile.
     * @param context {@link Context} used to construct the intent.
     * @return {@link Intent} that can be fired to open the file.
     */
    Intent getMediaViewerIntent(
            @Nullable Uri displayUri,
            @Nullable Uri contentUri,
            @Nullable String mimeType,
            boolean allowExternalAppHandlers,
            boolean allowShareAction,
            boolean isIncognito,
            Context context);
}
