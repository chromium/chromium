// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.content;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.Intent;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.browserservices.intents.WebappExtras;
import org.chromium.chrome.browser.customtabs.CustomTabResumeManager;
import org.chromium.chrome.browser.customtabs.CustomTabsConnection;
import org.chromium.chrome.browser.customtabs.apptabs.AppTabsPlaceholder;
import org.chromium.chrome.browser.customtabs.apptabs.TabbedCctAccountUtils;
import org.chromium.chrome.browser.customtabs.features.minimizedcustomtab.CustomTabMinimizationManagerHolder;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.net.NetworkChangeNotifier;

/**
 * Handles the incoming intents: the one that starts the activity, as well as subsequent intents
 * received in onNewIntent.
 */
@NullMarked
public class CustomTabIntentHandler {
    private final CustomTabActivityTabProvider mTabProvider;
    private final BrowserServicesIntentDataProvider mIntentDataProvider;
    private final CustomTabIntentHandlingStrategy mHandlingStrategy;
    private final Context mContext;
    private @Nullable Runnable mOnTabCreatedRunnable;
    private final CustomTabMinimizationManagerHolder mMinimizationManagerHolder;
    private final Runnable mOpenTabSwitcherForEmbedderRunnable;

    public CustomTabIntentHandler(
            CustomTabActivityTabProvider tabProvider,
            BrowserServicesIntentDataProvider intentDataProvider,
            CustomTabIntentHandlingStrategy handlingStrategy,
            Context context,
            CustomTabMinimizationManagerHolder minimizationManagerHolder,
            Runnable openTabSwitcherForEmbedderRunnable) {
        mTabProvider = tabProvider;
        mIntentDataProvider = intentDataProvider;
        mHandlingStrategy = handlingStrategy;
        mContext = context;
        mMinimizationManagerHolder = minimizationManagerHolder;
        mOpenTabSwitcherForEmbedderRunnable = openTabSwitcherForEmbedderRunnable;

        observeInitialTabCreationIfNecessary();
        handleInitialIntent();
    }

    private void observeInitialTabCreationIfNecessary() {
        if (mTabProvider.getTab() != null) {
            return;
        }
        // Note that only one observer and one Runnable exists: if multiple intents arrive before
        // native init, we want to handle only the last one.
        mTabProvider.addObserver(
                new CustomTabActivityTabProvider.Observer() {
                    @Override
                    public void onInitialTabCreated(Tab tab, @TabCreationMode int mode) {
                        if (mOnTabCreatedRunnable != null) {
                            mOnTabCreatedRunnable.run();
                            mOnTabCreatedRunnable = null;
                        }
                        mTabProvider.removeObserver(this);
                    }
                });
    }

    private void handleInitialIntent() {
        runWhenTabCreated(
                () -> {
                    // A switcher-only launch opens the Tab Switcher instead of the launch URL.
                    if (AppTabsPlaceholder.is(mTabProvider.getTab())) return;
                    if (mTabProvider.getInitialTabCreationMode() != TabCreationMode.RESTORED) {
                        mHandlingStrategy.handleInitialIntent(mIntentDataProvider);
                    } else if (mIntentDataProvider.getActivityType() == ActivityType.WEBAPP
                            && NetworkChangeNotifier.isOnline()) {
                        assumeNonNull(mTabProvider.getTab()).reloadIgnoringCache();
                    }
                });
    }

    /**
     * Called from Activity#onNewIntent.
     *
     * @param intentDataProvider Data provider built from the new intent. It's different from the
     *     injectable instance of {@link BrowserServicesIntentDataProvider} - that one is always
     *     built from the initial intent.
     */
    public boolean onNewIntent(BrowserServicesIntentDataProvider intentDataProvider) {
        Intent intent = intentDataProvider.getIntent();
        if (maybeRelaunchForCctResumption(intentDataProvider)) {
            return false;
        }
        SessionHolder session = intentDataProvider.getSession();
        WebappExtras webappExtras = intentDataProvider.getWebappExtras();
        if (webappExtras != null) {
            // Don't navigate if the purpose of the intent was to bring the webapp to the
            // foreground.
            if (!webappExtras.shouldForceNavigation) return false;
        } else if (session == null || !session.equals(mIntentDataProvider.getSession())) {
            assert false : "New intent delivered into a Custom Tab with a different session";
            assumeNonNull(intent);
            int flagsToRemove = Intent.FLAG_ACTIVITY_SINGLE_TOP | Intent.FLAG_ACTIVITY_CLEAR_TOP;
            intent.setFlags((intent.getFlags() & ~flagsToRemove) | Intent.FLAG_ACTIVITY_NEW_TASK);
            mContext.startActivity(intent);
            return false;
        }

        if (IntentHandler.shouldIgnoreIntent(assumeNonNull(intent), mContext, true)) {
            return false;
        }

        // If we receive an intent that's reusing a session id while the tab is minimized, we should
        // close and reopen the Activity to practically 'unminimize' it. Otherwise, a navigation
        // would happen within the minimized tab, making it hard for the user to notice.
        var minimizeDelegate = mMinimizationManagerHolder.getMinimizationManager();
        if (minimizeDelegate != null && minimizeDelegate.isMinimized()) {
            var handler = CustomTabsConnection.getInstance().getEngagementSignalsHandler(session);
            if (handler != null) {
                // We're closing the Custom Tab to be reopened. Notify the Engagement Signals, so
                // that we don't send an onSessionEnded signal while the session is still alive.
                handler.notifyTabWillCloseAndReopenWithSessionReuse();
            }
            minimizeDelegate.dismiss();
            return false;
        }

        if (intentDataProvider.shouldOpenTabSwitcherOnLaunch()) {
            // A Tab Switcher request never loads its placeholder URL in the current tab. The
            // session matched above, so open the switcher here if the account matches too.
            if (!isSameTabbedCctAccount(intentDataProvider)) return false;
            runWhenTabCreated(mOpenTabSwitcherForEmbedderRunnable);
            return true;
        }

        runWhenTabCreated(
                () -> {
                    // A real URL delivered via onNewIntent() replaces any startup placeholder.
                    AppTabsPlaceholder.clear(mTabProvider.getTab());
                    mHandlingStrategy.handleNewIntent(intentDataProvider);
                });

        return true;
    }

    /**
     * Returns whether this Custom Tab is a Tabbed Custom Tab for the same account as {@code
     * newIntentDataProvider}.
     */
    private boolean isSameTabbedCctAccount(
            BrowserServicesIntentDataProvider newIntentDataProvider) {
        return mIntentDataProvider.isTabbedCctEnabled()
                && TabbedCctAccountUtils.isSameAccount(
                        mIntentDataProvider.getTabbedCctAccountId(),
                        newIntentDataProvider.getTabbedCctAccountId());
    }

    private boolean maybeRelaunchForCctResumption(
            BrowserServicesIntentDataProvider intentDataProvider) {
        if (ChromeFeatureList.sCctTabResumption.isEnabled()) {
            Intent intent = intentDataProvider.getIntent();
            if (intent != null
                    && CustomTabResumeManager.shouldForceRelaunchForResumption(
                            intentDataProvider, mIntentDataProvider)) {
                intent.setFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP);
                mContext.startActivity(intent);
                return true;
            }
        }
        return false;
    }

    private void runWhenTabCreated(Runnable runnable) {
        if (mTabProvider.getTab() != null) {
            runnable.run();
        } else {
            mOnTabCreatedRunnable = runnable;
        }
    }
}
