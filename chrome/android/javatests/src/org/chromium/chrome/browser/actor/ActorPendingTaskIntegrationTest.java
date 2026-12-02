// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor;

import static org.mockito.Mockito.mock;

import android.app.Notification;
import android.content.Intent;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceManager;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.ChromeTabbedActivityTestRule;
import org.chromium.components.embedder_support.util.UrlUtilities;

/**
 * Starts pending actor tasks through the opt-in notification and the pending-task intent, and
 * checks the new tab and the "preparing" snackbar that follow.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@EnableFeatures({ChromeFeatureList.GLIC, ChromeFeatureList.TAB_BOTTOM_SHEET})
@DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL)
@DoNotBatch(reason = "Tests intent handling which involves activity startup.")
public class ActorPendingTaskIntegrationTest {
    @Rule
    public ChromeTabbedActivityTestRule mActivityTestRule = new ChromeTabbedActivityTestRule();

    @Before
    public void setUp() {
        GlicEnabling.setEnabledForTesting(true);
        ActorKeyedServiceFactory.setForTesting(mock(ActorKeyedService.class));
        GlicKeyedServiceFactory.setForTesting(mock(GlicKeyedService.class));
    }

    @After
    public void tearDown() {
        // Clear the singleton's reference to the mocked ActorKeyedService so LeakCanary does not
        // trace Mockito's invocation history to the finished activity.
        ActorForegroundServiceManager.resetInstanceForTesting();
    }

    @Test
    @MediumTest
    public void testPendingTaskIntent_AfterActivityFinished_ShowsPreparingSnackbar()
            throws Exception {
        mActivityTestRule.startMainActivityOnBlankPage();
        int tabCount = mActivityTestRule.tabsCount(/* incognito= */ false);
        ThreadUtils.runOnUiThreadBlocking(() -> mActivityTestRule.getActivity().saveState());
        ApplicationTestUtils.finishActivity(mActivityTestRule.getActivity());
        Intent intent =
                ActorForegroundServiceController.get().createTrustedPendingActorTaskNewTabIntent();

        mActivityTestRule.startMainActivityFromIntent(intent, null);

        waitForNewNtpTab(tabCount + 1);
        waitForSnackbar(R.string.actor_notification_title_preparing_to_start_task);
    }

    @Test
    @MediumTest
    public void testOptInNotificationTap_OpensNewTabAndShowsPreparingSnackbar() throws Exception {
        mActivityTestRule.startMainActivityOnBlankPage();
        int tabCount = mActivityTestRule.tabsCount(/* incognito= */ false);
        Notification optInNotification =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                ActorNotificationFactory.buildOptInNotification(
                                                /* isPinned= */ true, /* isSilent= */ false)
                                        .getNotification());

        optInNotification.contentIntent.send();

        waitForNewNtpTab(tabCount + 1);
        waitForSnackbar(R.string.actor_notification_title_preparing_to_start_task);
    }

    private void waitForNewNtpTab(int expectedTabCount) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Tab tab = mActivityTestRule.getActivityTab();
                    return mActivityTestRule.tabsCount(/* incognito= */ false) == expectedTabCount
                            && tab != null
                            && UrlUtilities.isNtpUrl(tab.getUrl());
                });
    }

    private void waitForSnackbar(int messageId) {
        String message = ContextUtils.getApplicationContext().getString(messageId);
        CriteriaHelper.pollUiThread(
                () -> {
                    Snackbar snackbar =
                            mActivityTestRule
                                    .getActivity()
                                    .getSnackbarManager()
                                    .getCurrentSnackbarForTesting();
                    return snackbar != null
                            && snackbar.getIdentifierForTesting()
                                    == Snackbar.UMA_ACTOR_EXTERNAL_TRIGGER
                            && message.contentEquals(snackbar.getTextForTesting());
                });
    }
}
