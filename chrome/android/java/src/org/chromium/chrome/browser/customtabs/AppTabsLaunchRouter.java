// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import android.app.Activity;
import android.content.Intent;
import android.text.TextUtils;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.IntentUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModelOrchestrator;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;

/**
 * Routes a Tabbed Custom Tabs launch that asks for the Tab Switcher (for example, from the client
 * app's Tabs button) to a Custom Tab of the same app and account that is still alive in the
 * background, instead of starting a second Custom Tab.
 */
@NullMarked
public final class AppTabsLaunchRouter {
    private AppTabsLaunchRouter() {}

    /**
     * Opens the Tab Switcher in a live Custom Tab of the launching app and account, if any.
     *
     * @return Whether the launch was handled. If not, the caller launches a new Custom Tab.
     */
    public static boolean maybeOpenTabSwitcherInLiveCustomTab(Activity launcher, Intent intent) {
        @Nullable SessionHolder session = SessionHolder.getSessionHolderFromIntent(intent);
        if (!CustomTabIntentDataProvider.shouldOpenTabSwitcherOnLaunch(intent, session)) {
            return false;
        }
        String clientPackageName =
                CustomTabIntentDataProvider.getClientPackageNameFromSessionOrCallingActivity(
                        intent, session);
        if (TextUtils.isEmpty(clientPackageName)) return false;
        String accountId =
                IntentUtils.safeGetStringExtra(
                        intent, CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID);
        return openTabSwitcherIn(
                launcher,
                CustomTabAppTabModelOrchestrator.getMostRecentLiveActivity(
                        clientPackageName, accountId),
                session);
    }

    @VisibleForTesting
    static boolean openTabSwitcherIn(
            Activity launcher,
            @Nullable BaseCustomTabActivity activity,
            @Nullable SessionHolder session) {
        if (!(activity instanceof CustomTabActivity customTab)) return false;
        // Like CustomTabIntentHandler, close a minimized Custom Tab (its tabs are kept) so the new
        // launch reopens it full size, with the switcher.
        if (customTab.dismissIfMinimized(session)) return false;
        // Only a Custom Tab in another task can be brought to the front. In the launcher's own
        // task, the client app's activity may cover it, and dismissing the switcher would send the
        // client app's task to the back.
        if (customTab.getTaskId() == launcher.getTaskId()) return false;
        // The Custom Tab is in another task, so canceling the switcher moves its task to the back
        // (returning to the client app while keeping this Custom Tab alive).
        ApiCompatibilityUtils.moveTaskToFront(launcher, customTab.getTaskId(), 0);
        customTab.openTabSwitcherForEmbedder(/* moveTaskToBackOnCancel= */ true);
        return true;
    }
}
