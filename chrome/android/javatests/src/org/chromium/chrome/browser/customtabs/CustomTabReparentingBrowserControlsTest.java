// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.hamcrest.Matchers.greaterThan;
import static org.hamcrest.Matchers.is;
import static org.hamcrest.Matchers.notNullValue;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Intent;
import android.graphics.RectF;
import android.util.Pair;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.LargeTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Restriction;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.fullscreen.FullscreenManagerTestUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBrowserControlsConstraintsHelper;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.RenderCoordinates;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.net.test.util.TestWebServer;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Integration tests verifying browser controls visibility locks survive reparenting a Custom Tab
 * into {@link ChromeTabbedActivity}.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(
        reason =
                "Reparents a Custom Tab into ChromeTabbedActivity and overrides the application"
                        + " Context PackageManager.")
@CommandLineFlags.Add({
    ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE,
    ChromeSwitches.DISABLE_MINIMUM_SHOW_DURATION
})
@Restriction({DeviceFormFactor.PHONE, DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
public class CustomTabReparentingBrowserControlsTest {
    private static final long CONTROLS_UNLOCK_TIMEOUT_MS = 10_000L;
    private static final long RESPONSE_WAIT_TIMEOUT_SECONDS = 30L;
    private static final long FRAME_WAIT_TIMEOUT_SECONDS = 10L;
    private static final int MAX_SCROLL_ATTEMPTS = 3;

    @Rule
    public CustomTabActivityTestRule mCustomTabActivityTestRule = new CustomTabActivityTestRule();

    private TestWebServer mInitialServer;
    private TestWebServer mCrossOriginServer;
    private ChromeTabbedActivity mReparentedActivity;

    @Before
    public void setUp() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(() -> FirstRunStatus.setFirstRunFlowComplete(true));
        FullscreenManagerTestUtils.disableBrowserOverrides();
        LibraryLoader.getInstance().ensureInitialized();

        ContextUtils.initApplicationContextForTests(
                CustomTabsTestUtils.createDefaultBrowserOverridingContext(
                        ContextUtils.getApplicationContext()));

        mInitialServer = TestWebServer.start();
        mCrossOriginServer = TestWebServer.startAdditional();
    }

    @After
    public void tearDown() {
        try {
            if (mReparentedActivity != null) {
                ApplicationTestUtils.finishActivity(mReparentedActivity);
            }
        } finally {
            if (mCrossOriginServer != null) {
                mCrossOriginServer.shutdown();
            }
            if (mInitialServer != null) {
                mInitialServer.shutdown();
            }
            ThreadUtils.runOnUiThreadBlocking(() -> FirstRunStatus.setFirstRunFlowComplete(false));
        }
    }

    private static @BrowserControlsState int getConstraintsOnUiThread(Tab tab) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> TabBrowserControlsConstraintsHelper.getConstraints(tab));
    }

    private static void waitForControlsUnlocked(Tab tab) {
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                TabBrowserControlsConstraintsHelper.getConstraints(tab),
                                is(BrowserControlsState.BOTH)),
                CONTROLS_UNLOCK_TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    private static void waitForFramePresented(Tab tab) throws TimeoutException {
        CallbackHelper frameCallback = new CallbackHelper();
        // Wait for two compositor frames so the first frame is ACKed by Viz before injecting touch.
        for (int i = 0; i < 2; i++) {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            tab.getWebContents()
                                    .getMainFrame()
                                    .insertVisualStateCallback(
                                            result -> frameCallback.notifyCalled()));
            frameCallback.waitForNext(FRAME_WAIT_TIMEOUT_SECONDS, TimeUnit.SECONDS);
        }
    }

    private static void dragUpUntilScrolled(ChromeTabbedActivity chromeActivity, Tab tab) {
        for (int attempt = 1; ; attempt++) {
            FullscreenManagerTestUtils.dragVerticallyInVisibleViewport(
                    chromeActivity, /* dragDown= */ false);
            try {
                CriteriaHelper.pollUiThread(
                        () ->
                                Criteria.checkThat(
                                        RenderCoordinates.fromWebContents(tab.getWebContents())
                                                .getScrollYPixInt(),
                                        greaterThan(0)));
                return;
            } catch (CriteriaHelper.TimeoutException e) {
                if (attempt == MAX_SCROLL_ATTEMPTS) throw e;
            }
        }
    }

    private ChromeTabbedActivity reparentAndVerifyTab(Tab tabToBeReparented) {
        Instrumentation instrumentation = InstrumentationRegistry.getInstrumentation();
        Instrumentation.ActivityMonitor monitor =
                instrumentation.addMonitor(
                        ChromeTabbedActivity.class.getName(), /* result= */ null, false);
        try {
            CustomTabActivity customTabActivity = mCustomTabActivityTestRule.getActivity();
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        assertTrue(
                                customTabActivity
                                        .getCustomTabActivityNavigationController()
                                        .openCurrentUrlInBrowser());
                        assertNull(customTabActivity.getActivityTab());
                    });
            Activity launchedActivity =
                    monitor.waitForActivityWithTimeout(
                            CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL_LONG);
            assertNotNull(
                    "Monitor did not receive ChromeTabbedActivity before timeout",
                    launchedActivity);
            assertTrue(
                    "Expected ChromeTabbedActivity, got " + launchedActivity.getClass().getName(),
                    launchedActivity instanceof ChromeTabbedActivity);
            ChromeTabbedActivity chromeActivity = (ChromeTabbedActivity) launchedActivity;
            mReparentedActivity = chromeActivity;

            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(chromeActivity.getActivityTab(), notNullValue());
                        Criteria.checkThat(chromeActivity.getActivityTab(), is(tabToBeReparented));
                    });
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        assertEquals(
                                chromeActivity.getWindowAndroid(),
                                tabToBeReparented.getWindowAndroid());
                        assertFalse(
                                TabTestUtils.getDelegateFactory(tabToBeReparented)
                                        instanceof CustomTabDelegateFactory);
                        assertFalse(TabTestUtils.isCustomTab(tabToBeReparented));
                    });
            return chromeActivity;
        } finally {
            instrumentation.removeMonitor(monitor);
        }
    }

    @Test
    @LargeTest
    public void testReparentingDuringPendingCrossOriginNavigationKeepsControlsLocked()
            throws Exception {
        CountDownLatch requestReceivedLatch = new CountDownLatch(1);
        CountDownLatch releaseResponseLatch = new CountDownLatch(1);
        String crossOriginUrl =
                mCrossOriginServer.setResponseWithRunnableAction(
                        "/slow.html",
                        "<!DOCTYPE html><html><body><p>Cross-origin destination</p></body></html>",
                        List.of(Pair.create("Content-Type", "text/html")),
                        () -> {
                            requestReceivedLatch.countDown();
                            try {
                                releaseResponseLatch.await(
                                        RESPONSE_WAIT_TIMEOUT_SECONDS, TimeUnit.SECONDS);
                            } catch (InterruptedException e) {
                                Thread.currentThread().interrupt();
                            }
                        });
        String initialPageHtml =
                "<!DOCTYPE html><html><body style='margin:0;height:4000px;'>"
                        + "<a id='cross_origin_link' href='"
                        + crossOriginUrl
                        + "' style='display:block;padding:40px;font-size:32px;'>"
                        + "Navigate cross-origin</a>"
                        + "</body></html>";
        String initialUrl =
                mInitialServer.setResponse(
                        "/tall.html",
                        initialPageHtml,
                        List.of(Pair.create("Content-Type", "text/html")));

        try {
            Intent intent =
                    CustomTabsIntentTestUtils.createCustomTabIntent(
                            ApplicationProvider.getApplicationContext(),
                            initialUrl,
                            /* launchAsNewTask= */ true,
                            builder -> builder.setUrlBarHidingEnabled(true));
            mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

            Tab activeTab = mCustomTabActivityTestRule.getActivityTab();
            FullscreenManagerTestUtils.waitForPageToBeScrollable(activeTab);

            // Wait for the initial page-load lockout to expire before starting the cross-origin
            // navigation so constraints start unlocked (BOTH).
            waitForControlsUnlocked(activeTab);

            CallbackHelper navStartedHelper = new CallbackHelper();
            CallbackHelper navFinishedHelper = new CallbackHelper();
            AtomicBoolean navCommitted = new AtomicBoolean();
            AtomicInteger constraintsAtNavFinish = new AtomicInteger(BrowserControlsState.BOTH);
            TabObserver navObserver =
                    new TabObserver() {
                        @Override
                        public void onActivityAttachmentChanged(
                                Tab observedTab, WindowAndroid window) {
                            // Keep observing across CustomTab -> ChromeTabbedActivity reparenting;
                            // TabObserver's default implementation removes itself on detachment.
                        }

                        @Override
                        public void onDidStartNavigationInPrimaryMainFrame(
                                Tab observedTab, NavigationHandle navigation) {
                            if (!navigation.isSameDocument()
                                    && crossOriginUrl.equals(navigation.getUrl().getSpec())) {
                                navStartedHelper.notifyCalled();
                            }
                        }

                        @Override
                        public void onDidFinishNavigationInPrimaryMainFrame(
                                Tab observedTab, NavigationHandle navigation) {
                            if (!navigation.isSameDocument()
                                    && crossOriginUrl.equals(navigation.getUrl().getSpec())) {
                                navCommitted.set(navigation.hasCommitted());
                                constraintsAtNavFinish.set(
                                        TabBrowserControlsConstraintsHelper.getConstraints(
                                                observedTab));
                                navFinishedHelper.notifyCalled();
                            }
                        }
                    };
            ThreadUtils.runOnUiThreadBlocking(() -> activeTab.addObserver(navObserver));
            try {
                // Start a cross-origin navigation whose HTTP response stays pending.
                DOMUtils.clickNode(
                        mCustomTabActivityTestRule.getWebContents(), "cross_origin_link");
                navStartedHelper.waitForCallback(0);
                assertTrue(
                        "Timed out waiting for cross-origin request to reach test server",
                        requestReceivedLatch.await(10, TimeUnit.SECONDS));
                assertEquals(BrowserControlsState.SHOWN, getConstraintsOnUiThread(activeTab));

                // Reparent the Custom Tab into ChromeTabbedActivity while the navigation is
                // pending.
                ChromeTabbedActivity chromeActivity = reparentAndVerifyTab(activeTab);
                assertEquals(
                        "Cross-origin navigation should still be pending after reparenting",
                        0,
                        navFinishedHelper.getCallCount());

                CriteriaHelper.pollUiThread(
                        () -> {
                            Criteria.checkThat(chromeActivity.hasWindowFocus(), is(true));
                            Criteria.checkThat(activeTab.isUserInteractable(), is(true));
                            Criteria.checkThat(
                                    chromeActivity
                                            .getBrowserControlsManager()
                                            .getTopControlsHeight(),
                                    greaterThan(0));
                            CompositorViewHolder compositorViewHolder =
                                    chromeActivity.getCompositorViewHolderForTesting();
                            Criteria.checkThat(compositorViewHolder, notNullValue());
                            RectF viewport = new RectF();
                            compositorViewHolder.getVisibleViewport(viewport);
                            Criteria.checkThat(viewport.height(), greaterThan(0f));
                        });
                waitForFramePresented(activeTab);

                assertEquals(
                        "Browser controls constraints must remain SHOWN after reparenting during a"
                                + " pending cross-origin navigation",
                        BrowserControlsState.SHOWN,
                        getConstraintsOnUiThread(activeTab));

                // Perform a real upward scroll drag inside the visible viewport and verify the
                // page scrolls while the toolbar remains locked at topControlOffset == 0.
                dragUpUntilScrolled(chromeActivity, activeTab);
                assertEquals(
                        "Top controls must stay locked visible during pending cross-origin"
                                + " navigation",
                        0,
                        (int)
                                ThreadUtils.runOnUiThreadBlocking(
                                        () ->
                                                chromeActivity
                                                        .getBrowserControlsManager()
                                                        .getTopControlOffset()));
                assertEquals(BrowserControlsState.SHOWN, getConstraintsOnUiThread(activeTab));

                // Release the response, confirm commit, and verify controls unlock after load
                // delay.
                releaseResponseLatch.countDown();
                navFinishedHelper.waitForCallback(0);
                assertTrue("Cross-origin navigation should commit", navCommitted.get());
                assertEquals(BrowserControlsState.SHOWN, constraintsAtNavFinish.get());

                waitForControlsUnlocked(activeTab);
            } finally {
                ThreadUtils.runOnUiThreadBlocking(() -> activeTab.removeObserver(navObserver));
            }
        } finally {
            releaseResponseLatch.countDown();
        }
    }
}
