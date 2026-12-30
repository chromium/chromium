// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.usage_stats;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doReturn;

import android.content.Context;
import android.content.Intent;
import android.media.AudioManager;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.IntentUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.ChromeTabbedActivity2;
import org.chromium.chrome.browser.MockSafeBrowsingApiHandler;
import org.chromium.chrome.browser.customtabs.CustomTabActivityTestRule;
import org.chromium.chrome.browser.customtabs.CustomTabsIntentTestUtils;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.multiwindow.MultiWindowTestHelper;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ChromeTriggers;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.hub.RegularTabSwitcherStation;
import org.chromium.chrome.test.transit.page.CctPageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.tabmodel.TabCountChangedCondition;
import org.chromium.components.safe_browsing.SafeBrowsingApiBridge;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.media.MediaSwitches;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.PageTransition;

import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeoutException;

/** Integration tests for {@link PageViewObserver} and {@link SuspendedTab} */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({
    ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE,
    // Direct all hostnames to EmbeddedTestServer running on 127.0.0.1.
    ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1",
    "ignore-certificate-errors",
    MediaSwitches.AUTOPLAY_NO_GESTURE_REQUIRED_POLICY
})
public class TabSuspensionTest {
    private static final String STARTING_FQDN = "example.com";
    private static final String DIFFERENT_FQDN = "www.google.com";

    private static final String MEDIA_FILE_TEST_PATH =
            "/content/test/data/media/session/media-session.html";
    private static final String VIDEO_ID = "long-video";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule
    public CustomTabActivityTestRule mCustomTabActivityTestRule = new CustomTabActivityTestRule();

    @Mock private UsageStatsBridge.Natives mUsageStatsNativeMock;
    @Mock private UsageStatsBridge mUsageStatsBridge;
    @Mock private SuspensionTracker mSuspensionTracker;

    private ChromeTabbedActivity mActivity;
    private CtaPageStation mPage;
    private PageViewObserver mPageViewObserver;
    private PageViewObserver mPageViewObserver2;
    private TokenTracker mTokenTracker;
    private EventTracker mEventTracker;
    private Tab mTab;
    private EmbeddedTestServer mTestServer;
    private String mStartingUrl;
    private String mDifferentUrl;
    private final MockSafeBrowsingApiHandler mSafeBrowsingApiHandler =
            new MockSafeBrowsingApiHandler();

    @Before
    public void setUp() throws InterruptedException {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        SafeBrowsingApiBridge.setSafeBrowsingApiHandlerForTesting(
                                mSafeBrowsingApiHandler));
        UsageStatsBridgeJni.setInstanceForTesting(mUsageStatsNativeMock);
        doReturn(123456L).when(mUsageStatsNativeMock).init(any(), any());
        // TokenTracker and EventTracker hold a promise, and Promises can only be used on a single
        // thread, so we have to initialize them on the thread where they will be used.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTokenTracker = new TokenTracker(mUsageStatsBridge);
                    mEventTracker = new EventTracker(mUsageStatsBridge);
                });
        mTestServer =
                EmbeddedTestServer.createAndStartServer(
                        ApplicationProvider.getApplicationContext());
        mStartingUrl = mTestServer.getURLWithHostName(STARTING_FQDN, "/defaultresponse");
        mDifferentUrl = mTestServer.getURLWithHostName(DIFFERENT_FQDN, "/defaultresponse");

        mPage = mActivityTestRule.startOnBlankPage();
        mActivity = mPage.getActivity();
        mTab = mPage.getTab();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    UsageStatsService.getForProfile(mTab.getProfile()).destroy();
                    mPageViewObserver =
                            new PageViewObserver(
                                    mActivity,
                                    mActivity.getActivityTabProvider().asObservable(),
                                    mEventTracker,
                                    mTokenTracker,
                                    mSuspensionTracker,
                                    mActivity.getTabContentManagerSupplier());
                });
    }

    @After
    public void tearDown() {
        // PageViewObserver no longer self-registers with the ActivityLifecycleDispatcher; the
        // caller is responsible for destroying it. Doing so here also releases references to the
        // owning Activity so it can be GC'd. See the leak path documented on the
        // PageViewObserver fields.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mPageViewObserver != null) mPageViewObserver.destroy();
                    if (mPageViewObserver2 != null) mPageViewObserver2.destroy();
                });
    }

    @Test
    @MediumTest
    public void testNavigateToSuspended() {
        doReturn(true).when(mSuspensionTracker).isWebsiteSuspended(STARTING_FQDN);
        startLoadingUrl(mTab, mStartingUrl);
        waitForSuspendedTabToShow(mTab, STARTING_FQDN);

        mPage = mPage.loadWebPageProgrammatically(mDifferentUrl);
        assertSuspendedTabHidden(mTab);
    }

    @Test
    @MediumTest
    public void testNavigateToSuspendedDomain_differentPage() {
        doReturn(true).when(mSuspensionTracker).isWebsiteSuspended(STARTING_FQDN);
        startLoadingUrl(mTab, mStartingUrl);
        waitForSuspendedTabToShow(mTab, STARTING_FQDN);

        startLoadingUrl(mTab, mStartingUrl + "foo.html");
        assertSuspendedTabShowing(mTab, STARTING_FQDN);
    }

    @Test
    @MediumTest
    public void testNewTabSuspended() {
        mPage = mPage.loadWebPageProgrammatically(mStartingUrl);

        doReturn(true).when(mSuspensionTracker).isWebsiteSuspended(DIFFERENT_FQDN);
        // We can't use loadUrlInNewTab because the site being suspended will prevent loading from
        // completing, and loadUrlInNewTab expects loading to succeed.
        mPage = mPage.openNewTabFast();
        Tab tab2 = mPage.getTab();

        startLoadingUrl(tab2, mDifferentUrl);
        waitForSuspendedTabToShow(tab2, DIFFERENT_FQDN);
    }

    @Test
    @MediumTest
    public void testTabSwitchBackToSuspended() {
        mActivityTestRule.loadUrl(mStartingUrl);
        final int originalTabIndex =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return mActivity.getTabModelSelector().getCurrentModel().indexOf(mTab);
                        });
        mActivityTestRule.loadUrlInNewTab(mDifferentUrl);

        doReturn(true).when(mSuspensionTracker).isWebsiteSuspended(STARTING_FQDN);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivity
                            .getTabModelSelector()
                            .getCurrentModel()
                            .setIndex(originalTabIndex, TabSelectionType.FROM_USER);
                });
        waitForSuspendedTabToShow(mTab, STARTING_FQDN);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "https://crbug.com/40232211")
    public void testEagerSuspension() {
        mActivityTestRule.loadUrl(mStartingUrl);
        CriteriaHelper.pollUiThread(() -> !mTab.isLoading());
        suspendDomain(STARTING_FQDN);
        waitForSuspendedTabToShow(mTab, STARTING_FQDN);

        // Suspending again shouldn't crash or otherwise affect the state of the world.
        suspendDomain(STARTING_FQDN);
        assertSuspendedTabShowing(mTab, STARTING_FQDN);

        // A single un-suspend should be sufficient even though we triggered suspension twice.
        unsuspendDomain(STARTING_FQDN);
        assertSuspendedTabHidden(mTab);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "https://crbug.com/40112684")
    public void testMediaSuspension() throws TimeoutException {
        mActivityTestRule.loadUrl(
                mTestServer.getURLWithHostName(STARTING_FQDN, MEDIA_FILE_TEST_PATH));
        assertTrue(DOMUtils.isMediaPaused(mTab.getWebContents(), VIDEO_ID));
        DOMUtils.playMedia(mTab.getWebContents(), VIDEO_ID);
        DOMUtils.waitForMediaPlay(mTab.getWebContents(), VIDEO_ID);
        AudioManager audioManager =
                (AudioManager)
                        mActivityTestRule
                                .getActivity()
                                .getApplicationContext()
                                .getSystemService(Context.AUDIO_SERVICE);
        assertTrue(audioManager.isMusicActive());

        suspendDomain(STARTING_FQDN);
        waitForSuspendedTabToShow(mTab, STARTING_FQDN);
        DOMUtils.waitForMediaPauseBeforeEnd(mTab.getWebContents(), VIDEO_ID);
        CriteriaHelper.pollUiThread(
                () -> {
                    return !audioManager.isMusicActive();
                },
                "No audio should be playing",
                5000,
                50);

        unsuspendDomain(STARTING_FQDN);
        assertSuspendedTabHidden(mTab);
        DOMUtils.waitForMediaPlay(mTab.getWebContents(), VIDEO_ID);
        CriteriaHelper.pollUiThread(
                () -> {
                    return audioManager.isMusicActive();
                },
                "Audio should play after un-suspension",
                5000,
                50);
    }

    @Test
    @MediumTest
    @DisabledTest(message = "https://crbug.com/40232211")
    public void testMultiWindow() {
        mActivityTestRule.loadUrl(mStartingUrl);
        Tab tab2 = mActivityTestRule.loadUrlInNewTab(mDifferentUrl);
        CriteriaHelper.pollUiThread(() -> !tab2.isLoading());
        suspendDomain(DIFFERENT_FQDN);
        doReturn(true).when(mSuspensionTracker).isWebsiteSuspended(DIFFERENT_FQDN);
        waitForSuspendedTabToShow(tab2, DIFFERENT_FQDN);

        MultiWindowUtils.getInstance().setIsInMultiWindowModeForTesting(true);

        ChromeTriggers.invokeCustomMenuAction(R.id.move_to_other_window_menu_id, mActivity);
        final ChromeTabbedActivity2 activity2 =
                MultiWindowTestHelper.waitForSecondChromeTabbedActivity();
        // Each PageViewObserver is associated with a single ChromeTabbedActivity, so we need to
        // create a new one for the other window. This needs to be done on the UI thread since it
        // can trigger view manipulation.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mPageViewObserver2 =
                            new PageViewObserver(
                                    activity2,
                                    activity2.getActivityTabProvider().asObservable(),
                                    mEventTracker,
                                    mTokenTracker,
                                    mSuspensionTracker,
                                    activity2.getTabContentManagerSupplier());
                });

        MultiWindowTestHelper.waitForTabs(
                "CTA", activity2, /* expectedTotalTabCount= */ 1, tab2.getId());
        waitForSuspendedTabToShow(tab2, DIFFERENT_FQDN);

        doReturn(true).when(mSuspensionTracker).isWebsiteSuspended(STARTING_FQDN);
        suspendDomain(STARTING_FQDN);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mPageViewObserver2.notifySiteSuspensionChanged(DIFFERENT_FQDN, false);
                });
        // Suspending and un-suspending should work in both activities/windows.
        assertSuspendedTabHidden(tab2);
        MultiWindowTestHelper.moveActivityToFront(mActivity);
        waitForSuspendedTabToShow(mTab, STARTING_FQDN);
    }

    @Test
    @MediumTest
    @DisableIf.Build(sdk_is_greater_than = 30, message = "https://crbug.com/40112684")
    public void testTabAddedFromCustomTab() {
        Intent intent =
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                        ApplicationProvider.getApplicationContext(), mStartingUrl);
        IntentUtils.addTrustedIntentExtras(intent);
        CctPageStation cctPage =
                mPage.runTo(
                                () ->
                                        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                                                intent))
                        .reach(CctPageStation.newBuilder().inNewWindow());
        doReturn(true).when(mSuspensionTracker).isWebsiteSuspended(STARTING_FQDN);

        ChromeTriggers.invokeCustomMenuActionTo(R.id.open_in_browser_id, cctPage)
                .waitFor(new TabCountChangedCondition(mPage.getTabModel(), +1));
        waitForSuspendedTabToShow(
                ThreadUtils.runOnUiThreadBlocking(() -> mActivity.getActivityTab()), STARTING_FQDN);
    }

    @Test
    @MediumTest
    public void testTabAddedInBackground() throws ExecutionException {
        Tab bgTab =
                mPage.runOnUiThreadTo(
                                () ->
                                        mActivity
                                                .getCurrentTabCreator()
                                                .createNewTab(
                                                        new LoadUrlParams(mStartingUrl),
                                                        TabLaunchType.FROM_LONGPRESS_BACKGROUND,
                                                        mTab))
                        .reach(mPage.backgroundTabLoaded(mStartingUrl));

        suspendDomain(STARTING_FQDN);
        assertSuspendedTabHidden(bgTab);
    }

    @Test
    @MediumTest
    public void testTabUnsuspendedInBackground() {
        mActivityTestRule.loadUrl(mStartingUrl);
        doReturn(true).when(mSuspensionTracker).isWebsiteSuspended(STARTING_FQDN);
        startLoadingUrl(mTab, mStartingUrl);
        waitForSuspendedTabToShow(mTab, STARTING_FQDN);
        waitForTabToFinishLoading(mTab);
        final int originalTabIndex =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivity.getTabModelSelector().getCurrentModel().indexOf(mTab));
        mActivityTestRule.loadUrlInNewTab(mDifferentUrl);
        waitForTabToFinishLoading(mTab);
        assertTrue(ThreadUtils.runOnUiThreadBlocking(mTab::isHidden));
        assertSuspendedTabShowing(mTab, STARTING_FQDN);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    doReturn(false).when(mSuspensionTracker).isWebsiteSuspended(STARTING_FQDN);
                    mPageViewObserver.notifySiteSuspensionChanged(STARTING_FQDN, false);
                    mActivity
                            .getTabModelSelector()
                            .getCurrentModel()
                            .setIndex(originalTabIndex, TabSelectionType.FROM_USER);
                });

        waitForTabToFinishLoading(mTab);
        waitForSuspendedTabToHide(mTab);
        assertEquals(
                mStartingUrl, ThreadUtils.runOnUiThreadBlocking(() -> mTab.getUrl().getSpec()));
    }

    @Test
    @MediumTest
    public void testNavigationFromSuspendedTabToInterstitial() {
        doReturn(true).when(mSuspensionTracker).isWebsiteSuspended(STARTING_FQDN);
        startLoadingUrl(mTab, mStartingUrl);
        waitForSuspendedTabToShow(mTab, STARTING_FQDN);

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mSafeBrowsingApiHandler.addMockResponse(
                                mDifferentUrl, MockSafeBrowsingApiHandler.SOCIAL_ENGINEERING_CODE));
        startLoadingUrl(mTab, mDifferentUrl);

        waitForSuspendedTabToHide(mTab);
        CriteriaHelper.pollUiThread(
                () -> {
                    var webContents = mTab.getWebContents();
                    return webContents != null && "Security error".equals(webContents.getTitle());
                },
                "Interstitial should be shown");
        assertSuspendedTabHidden(mTab);
    }

    @Test
    @MediumTest
    public void testRendererCrashOnSuspendedTab() {
        doReturn(true).when(mSuspensionTracker).isWebsiteSuspended(STARTING_FQDN);
        startLoadingUrl(mTab, mStartingUrl);
        waitForSuspendedTabToShow(mTab, STARTING_FQDN);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabTestUtils.simulateCrash(mTab, true);
                    assertSuspendedTabHidden(mTab);
                });
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    @DisableIf.Device(DeviceFormFactor.ONLY_TABLET) // crbug.com/339003346
    public void testSuspendNullCurrentTab() {
        mPage = mPage.loadWebPageProgrammatically(mStartingUrl);
        RegularTabSwitcherStation tabSwitcher = ChromeTriggers.closeAllTabsProgrammatically(mPage);

        doReturn(true).when(mSuspensionTracker).isWebsiteSuspended(STARTING_FQDN);
        suspendDomain(STARTING_FQDN);

        // We can't use loadUrlInNewTab because the site being suspended will prevent loading from
        // completing, and loadUrlInNewTab expects loading to succeed.
        mPage = tabSwitcher.openNewTabFast();
        Tab tab2 = mPage.getTab();

        startLoadingUrl(tab2, mStartingUrl);
        waitForSuspendedTabToShow(tab2, STARTING_FQDN);
    }

    private void startLoadingUrl(Tab tab, String url) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.loadUrl(new LoadUrlParams(url, PageTransition.TYPED));
                });
    }

    private void assertSuspendedTabHidden(Tab tab) {
        assertSuspendedTabState(tab, false, null);
    }

    private void assertSuspendedTabShowing(Tab tab, String fqdn) {
        assertSuspendedTabState(tab, true, fqdn);
    }

    private void assertSuspendedTabState(Tab tab, boolean showing, String fqdn) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SuspendedTab suspendedTab = SuspendedTab.from(tab);
                    assertEquals(suspendedTab.isShowing(), showing);
                    assertEquals(suspendedTab.isViewAttached(), showing);
                    assertTrue(
                            (suspendedTab.getFqdn() == null && fqdn == null)
                                    || fqdn.equals(suspendedTab.getFqdn()));
                });
    }

    private void suspendDomain(String domain) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mPageViewObserver.notifySiteSuspensionChanged(domain, true);
                });
    }

    private void unsuspendDomain(String domain) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mPageViewObserver.notifySiteSuspensionChanged(domain, false);
                });
    }

    private void waitForSuspendedTabToShow(Tab tab, String fqdn) {
        CriteriaHelper.pollUiThread(
                () -> {
                    return SuspendedTab.from(tab).isShowing();
                },
                "Suspended tab should be showing",
                10000,
                50);

        assertSuspendedTabShowing(tab, fqdn);
    }

    private void waitForSuspendedTabToHide(Tab tab) {
        CriteriaHelper.pollUiThread(
                () -> !SuspendedTab.from(tab).isShowing(),
                "Suspended tab should be hidden",
                10000,
                50);
        assertSuspendedTabHidden(tab);
    }

    private void waitForTabToFinishLoading(Tab tab) {
        CriteriaHelper.pollUiThread(() -> !tab.isLoading(), "Tab should finish loading", 10000, 50);
    }
}
