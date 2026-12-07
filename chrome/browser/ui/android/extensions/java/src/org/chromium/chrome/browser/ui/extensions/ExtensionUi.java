// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.extensions;

import android.graphics.Bitmap;

import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.mojom.WindowOpenDisposition;

/**
 * A collection of utility functions common to the extension UI.
 *
 * <p>This interface is always compiled regardless of whether the underlying extension system in C++
 * is compiled or not.
 */
@NullMarked
public class ExtensionUi {
    private static @Nullable ExtensionUiBackend sBackend = ExtensionUiBackend.maybeCreate();

    private ExtensionUi() {}

    /** Injects a backend for testing. The previous backend is restored after the test. */
    public static void setBackendForTesting(@Nullable ExtensionUiBackend backend) {
        ExtensionUiBackend oldBackend = sBackend;
        sBackend = backend;
        ResettersForTesting.register(() -> sBackend = oldBackend);
    }

    /**
     * Returns whether the extension UI should be enabled for the given profile.
     *
     * <p>You can assume that the return value never changes for the lifetime of the profile.
     */
    public static boolean isEnabled(Profile profile) {
        if (sBackend == null) {
            return false;
        }
        return sBackend.isEnabled(profile);
    }

    /**
     * Fetches the omnibox icon for a given extension ID.
     *
     * @param profile The current Profile.
     * @param extensionId The extension ID.
     * @return The extension's icon as a Bitmap, or null if not found.
     */
    public static @Nullable Bitmap getExtensionOmniboxIcon(Profile profile, String extensionId) {
        if (sBackend == null) {
            return null;
        }
        return sBackend.getExtensionOmniboxIcon(profile, extensionId);
    }

    /**
     * Executes the extension match action.
     *
     * @param webContents The web contents.
     * @param url The extension URL.
     * @param disposition The {@link WindowOpenDisposition} for the omnibox input.
     */
    public static void onOmniboxExtensionInputEntered(
            WebContents webContents, String url, @WindowOpenDisposition.EnumType int disposition) {
        if (sBackend == null) {
            return;
        }
        sBackend.onOmniboxExtensionInputEntered(webContents, url, disposition);
    }
}
