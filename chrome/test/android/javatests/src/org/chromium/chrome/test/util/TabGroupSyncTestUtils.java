// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.util;

import org.mockito.Mockito;

import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.content_public.browser.BrowserStartupController;

/** Test utilities for {@link TabGroupSyncService}. */
@NullMarked
public final class TabGroupSyncTestUtils {
    private TabGroupSyncTestUtils() {}

    /**
     * Removes all saved tab groups from every loaded regular profile's {@link TabGroupSyncService}.
     *
     * <p>Closing a window hides its tab groups instead of deleting them, so they stay in the
     * profile-keyed {@link TabGroupSyncService} for the rest of the process, e.g. later tests in a
     * batch. Does nothing if native or full browser is not initialized, or if a service was
     * replaced with a mock.
     */
    public static void removeAllSavedGroups() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (!ProfileManager.isInitialized()
                            || !BrowserStartupController.getInstance().isFullBrowserStarted()) {
                        return;
                    }
                    for (Profile profile : ProfileManager.getLoadedProfiles()) {
                        TabGroupSyncService service =
                                TabGroupSyncServiceFactory.getForProfile(profile);
                        if (service == null || Mockito.mockingDetails(service).isMock()) continue;
                        for (String syncId : service.getAllGroupIds()) {
                            service.removeGroup(syncId);
                        }
                    }
                });
    }
}
