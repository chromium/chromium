// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.sync;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.Espresso.pressBack;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.CoreMatchers.allOf;

import static org.chromium.chrome.browser.layouts.LayoutTestUtils.waitForBrowsingLayout;

import android.content.pm.ActivityInfo;
import android.content.pm.ResolveInfo;

import androidx.recyclerview.widget.RecyclerView;
import androidx.test.filters.LargeTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManagerSupplier;
import org.chromium.chrome.browser.init.AsyncInitializationActivity;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.share.send_tab_to_self.NotificationManager;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridge;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.proto.SendTabToSelfPersistedTabData.SendTabToSelfPersistedTabDataProto;
import org.chromium.chrome.browser.tab.state.PersistedTabDataConfiguration;
import org.chromium.chrome.browser.tab.state.PersistedTabDataStorage;
import org.chromium.chrome.browser.tab.state.SendTabToSelfTabCardLabelData;
import org.chromium.chrome.browser.tab.state.Serializer;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.hub.TabSwitcherStation;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.chrome.test.util.browser.sync.SyncTestUtil;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.MockNotificationManagerProxy;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.messages.DismissReason;
import org.chromium.components.messages.ManagedMessageDispatcher;
import org.chromium.components.messages.MessageDispatcherProvider;
import org.chromium.components.sync.protocol.EntitySpecifics;
import org.chromium.components.sync.protocol.SendTabToSelfSpecifics;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.RenderTestRule.Component;

import java.nio.ByteBuffer;
import java.util.concurrent.TimeUnit;

/** Test suite for the Send Tab To Self sync data type. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@DoNotBatch(reason = "Manages sign-in state, which is global.")
public class SendTabToSelfReceiverTest {
    @Rule(order = 0)
    public final SyncTestRule mSyncTestRule = new SyncTestRule();

    @Rule(order = 1)
    public final FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule
    public ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setBugComponent(Component.SERVICES_SYNC)
                    .setRevision(1)
                    .build();

    private static final long UNIX_TO_WINDOWS_EPOCH_SECONDS = 11644473600L;

    private static long getCurrentTimeSinceWindowsEpochMicros() {
        return (System.currentTimeMillis() + UNIX_TO_WINDOWS_EPOCH_SECONDS * 1000) * 1000;
    }

    private String mLocalCacheGuid;
    private Profile mProfile;

    @Before
    public void setUp() {
        mCtaTestRule.startOnBlankPage();
        mProfile = mCtaTestRule.getProfile(/* incognito= */ false);
        AsyncInitializationActivity.interceptMoveTaskToBackForTesting();
        PersistedTabDataConfiguration.setUseTestConfig(true);
        BaseNotificationManagerProxyFactory.setInstanceForTesting(
                new MockNotificationManagerProxy());
        mSyncTestRule.setUpAccountAndSignInForTesting();

        mLocalCacheGuid = mSyncTestRule.getFakeServerHelper().getLocalCacheGuid();
        long now = getCurrentTimeSinceWindowsEpochMicros();
        mSyncTestRule
                .getFakeServerHelper()
                .injectDeviceInfoEntity(mLocalCacheGuid, "Pixel 10", now, now);
    }

    private void injectSendTabToSelfEntity(
            String guid, String url, String title, String deviceName, long sharedTime) {
        SendTabToSelfSpecifics sttsSpecifics =
                SendTabToSelfSpecifics.newBuilder()
                        .setGuid(guid)
                        .setUrl(url)
                        .setTitle(title)
                        .setDeviceName(deviceName)
                        .setTargetDeviceSyncCacheGuid(mLocalCacheGuid)
                        .setSharedTimeUsec(sharedTime)
                        .build();

        EntitySpecifics specifics =
                EntitySpecifics.newBuilder().setSendTabToSelf(sttsSpecifics).build();

        mSyncTestRule.getFakeServerHelper().injectUniqueClientEntity(guid, guid, specifics);
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @DisableIf.Device(DeviceFormFactor.DESKTOP) // https://crbug.com/595246595
    public void testSendTabToSelfAutoOpenMultipleTabs() {
        long now = getCurrentTimeSinceWindowsEpochMicros();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    injectSendTabToSelfEntity(
                            "stts_test_guid_1",
                            "https://www.example1.com",
                            "Example 1",
                            "Example Phone 1",
                            now);
                    injectSendTabToSelfEntity(
                            "stts_test_guid_2",
                            "https://www.example2.com",
                            "Example 2",
                            "Example Phone 2",
                            now + 1000);
                });
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 3, 0);

        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        Assert.assertEquals(
                0, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        Tab bgTab1 = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(1));
        Assert.assertEquals(
                "https://www.example1.com/",
                ThreadUtils.runOnUiThreadBlocking(() -> bgTab1.getUrl().getSpec()));

        Tab bgTab2 = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(2));
        Assert.assertEquals(
                "https://www.example2.com/",
                ThreadUtils.runOnUiThreadBlocking(() -> bgTab2.getUrl().getSpec()));
    }

    @Test
    @LargeTest
    @Feature({"Sync", "RenderTest"})
    public void testSendTabToSelfMessageBanner() throws Exception {
        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid", "https://www.example1.com", "Example", "Example Phone", now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);

        // Verify that the message banner is displayed.
        onView(withId(R.id.message_primary_button)).check(matches(isDisplayed()));

        mRenderTestRule.render(
                mCtaTestRule.getActivity().findViewById(R.id.message_container),
                "stts_message_banner");
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testSendTabToSelfMessageBanner_BottomControls() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BrowserControlsManager browserControlsManager =
                            BrowserControlsManagerSupplier.getValueOrNullFrom(
                                    mCtaTestRule.getActivity().getWindowAndroid());
                    Assert.assertNotNull(browserControlsManager);
                    int controlsHeight = browserControlsManager.getTopControlsHeight();
                    int controlsMinHeight = browserControlsManager.getTopControlsMinHeight();
                    browserControlsManager.setControlsPosition(
                            ControlsPosition.BOTTOM, 0, 0, 0, controlsHeight, controlsMinHeight, 0);
                });

        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid", "https://www.example.com", "Example", "Example Phone", now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);

        // Verify that the message banner is displayed with bottom controls.
        onView(withId(R.id.message_primary_button)).check(matches(isDisplayed()));
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testSendTabToSelfMessageBannerClickOpensSingleTab() {
        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid", "https://www.example1.com", "Example", "Example Phone", now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);

        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        // Verify index is 0 initially (background tab is index 1).
        Assert.assertEquals(
                0, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Verify that the message banner is displayed.
        onView(withId(R.id.message_primary_button)).check(matches(isDisplayed()));

        // Click on the message banner primary button.
        onView(withId(R.id.message_primary_button)).perform(click());

        // Verify that the browsing layout remains active (no navigation to the Hub).
        Assert.assertEquals(
                LayoutType.BROWSING,
                mCtaTestRule.getActivity().getLayoutManager().getActiveLayoutType());

        // Verify that the new tab (index 1) is selected and focused.
        Assert.assertEquals(
                1, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Verify that the message banner goes away.
        onView(withId(R.id.message_primary_button)).check(doesNotExist());
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testSendTabToSelfMessageBannerClickOpensNewestTabForMultipleTabs() {
        long now = getCurrentTimeSinceWindowsEpochMicros();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    injectSendTabToSelfEntity(
                            "stts_test_guid_1",
                            "https://www.example1.com",
                            "Example 1",
                            "Example Phone 1",
                            now);
                    injectSendTabToSelfEntity(
                            "stts_test_guid_2",
                            "https://www.example2.com",
                            "Example 2",
                            "Example Phone 2",
                            now + 1000);
                });
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 3, 0);

        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        // Verify index is 0 initially.
        Assert.assertEquals(
                0, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Verify that the message banner is displayed.
        onView(withId(R.id.message_primary_button)).check(matches(isDisplayed()));

        // Click on the message banner primary button.
        onView(withId(R.id.message_primary_button)).perform(click());

        // Verify that the browsing layout remains active (no navigation to the Hub).
        Assert.assertEquals(
                LayoutType.BROWSING,
                mCtaTestRule.getActivity().getLayoutManager().getActiveLayoutType());

        // Verify that the newest tab (index 2, which corresponds to stts_test_guid_2) is selected.
        Assert.assertEquals(
                2, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Verify that the message banner goes away.
        onView(withId(R.id.message_primary_button)).check(doesNotExist());
    }

    // Verifies that an expired 15-day-old entry does not open or show a message banner.
    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testNoSendTabToSelfMessageBannerForExpiredEntry() {
        long now = getCurrentTimeSinceWindowsEpochMicros();
        // Set the shared time to 15 days ago, exceeding both 10-day and 14-day TTLs.
        long sharedTime = now - TimeUnit.DAYS.toMicros(15);
        injectSendTabToSelfEntity(
                "stts_test_guid",
                "https://www.example.com",
                "Example",
                "Example Phone",
                sharedTime);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        // Verify that the STTS entry is not opened in a new tab.
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 1, 0);

        // Verify that the message banner is not displayed.
        onView(withId(R.id.message_primary_button)).check(doesNotExist());
    }

    @Test
    @LargeTest
    @Feature({"Sync", "RenderTest"})
    public void testSendTabToSelfReceivedTabCardLabel() throws Exception {
        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid", "https://www.example.com", "Example", "Example Phone", now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        // Verify that the tab is opened in the background
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);

        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        // Verify the active tab is STILL the initial tab (index 0), proving the new tab opened in
        // the background
        Assert.assertEquals(
                0, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());
        Tab bgTab = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(1));
        Assert.assertEquals(
                "https://www.example.com/",
                ThreadUtils.runOnUiThreadBlocking(() -> bgTab.getUrl().getSpec()));

        // Open the Tab Switcher
        TabSwitcherStation tabSwitcher =
                TabUiTestHelper.enterTabSwitcher(mCtaTestRule.getActivity());

        // Verify the tab card label is displayed and compare golden screenshot
        onView(withText("From Example Phone")).check(matches(isDisplayed()));
        RecyclerView recyclerView = tabSwitcher.recyclerViewElement.value();
        TabUiTestHelper.waitForThumbnailToFetch(recyclerView, 0);
        mRenderTestRule.render(recyclerView, "stts_tab_card_label");
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testSendTabToSelfLabelRemovalOnInteraction() {
        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid", "https://www.example.com", "Example", "Example Phone", now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);

        // Open the Tab Switcher
        TabUiTestHelper.enterTabSwitcher(mCtaTestRule.getActivity());
        onView(withText("From Example Phone")).check(matches(isDisplayed()));

        // Click on the STTS tab card to select/interact with it
        TabUiTestHelper.clickNthCardFromTabSwitcher(mCtaTestRule.getActivity(), 1);
        waitForBrowsingLayout(mCtaTestRule.getActivity());

        // Re-open the Tab Switcher to verify the label is gone
        TabUiTestHelper.enterTabSwitcher(mCtaTestRule.getActivity());
        onView(withText("From Example Phone")).check(doesNotExist());
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testSendTabToSelfTabCardLabelLoadsFromPersistentStorage() {
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 1, 0);
        Tab tab =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                mCtaTestRule
                                        .getActivity()
                                        .getTabModelSelector()
                                        .getModel(false)
                                        .getTabAt(0));

        // Explicitly save a label data for `tab` in MockPersistedTabDataStorage.
        PersistedTabDataStorage storage =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> PersistedTabDataConfiguration.TEST_CONFIG.getStorage(tab.getProfile()));
        String deviceName = "Example Phone";
        String guid = "stts_test_guid";
        SendTabToSelfPersistedTabDataProto proto =
                SendTabToSelfPersistedTabDataProto.newBuilder()
                        .setGuid(guid)
                        .setSenderDeviceName(deviceName)
                        .setAdditionTimestampMs(System.currentTimeMillis())
                        .build();
        ByteBuffer byteBuffer = proto.toByteString().asReadOnlyByteBuffer();
        Serializer<ByteBuffer> serializer = () -> byteBuffer;
        storage.save(
                tab.getId(),
                PersistedTabDataConfiguration.SEND_TAB_TO_SELF_TAB_CARD_LABEL_DATA.getId(),
                serializer);

        // Open the Tab Switcher.
        TabUiTestHelper.enterTabSwitcher(mCtaTestRule.getActivity());

        // Verify the card label is displayed.
        onView(withText("From Example Phone")).check(matches(isDisplayed()));
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testSendTabToSelfPersistedData() {
        long startTime = System.currentTimeMillis();
        long now = getCurrentTimeSinceWindowsEpochMicros();
        String guid = "stts_test_guid";
        String deviceName = "Example Phone";
        injectSendTabToSelfEntity(guid, "https://www.example.com", "Example", deviceName, now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        // Verify that the tab is opened in the background
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);

        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        Tab bgTab = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(1));

        // Retrieve the persisted data
        SendTabToSelfTabCardLabelData data =
                ThreadUtils.runOnUiThreadBlocking(() -> SendTabToSelfTabCardLabelData.get(bgTab));

        Assert.assertNotNull(data);
        // Verify all fields of the persisted data
        Assert.assertEquals(guid, ThreadUtils.runOnUiThreadBlocking(() -> data.getGuid()));
        Assert.assertEquals(
                deviceName,
                ThreadUtils.runOnUiThreadBlocking(() -> data.getSenderDeviceNameForTesting()));

        long additionTimestamp =
                ThreadUtils.runOnUiThreadBlocking(() -> data.getAdditionTimestampMs());
        Assert.assertTrue(
                "Addition timestamp should be after test start", additionTimestamp >= startTime);
        Assert.assertTrue(
                "Addition timestamp should be before or equal to current time",
                additionTimestamp <= System.currentTimeMillis());
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testSendTabToSelfActivationLoggingAfterRestart() {
        long startTime = System.currentTimeMillis();
        long now = getCurrentTimeSinceWindowsEpochMicros();
        String guid = "stts_test_guid";
        String deviceName = "Example Phone";

        // Inject the entity. This will trigger auto-open in the background.
        injectSendTabToSelfEntity(guid, "https://www.example.com", "Example", deviceName, now);

        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        // Verify that the tab is opened in the background (we now have 2 tabs).
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);

        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        Tab bgTab = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(1));

        // Verify data is initially loaded in memory.
        SendTabToSelfTabCardLabelData data =
                ThreadUtils.runOnUiThreadBlocking(() -> SendTabToSelfTabCardLabelData.get(bgTab));
        Assert.assertNotNull(data);

        // Simulate restart by evicting the Java-side in-memory data.
        // This removes it from UserDataHost and calls destroy() (unregistering the observer).
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        bgTab.getUserDataHost()
                                .removeUserData(SendTabToSelfTabCardLabelData.class)
                                .destroy());

        // Verify it is gone from memory.
        Assert.assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                bgTab.getUserDataHost()
                                        .getUserData(SendTabToSelfTabCardLabelData.class)));

        // Start watching for the expected histograms.
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord("Sharing.SendTabToSelf.TimeOpenedToActivated")
                        // ShareActivatedEntryPoint.TAB_STRIP is 4
                        .expectIntRecord("Sharing.SendTabToSelf.ActivatedEntryPoint", 4)
                        .build();

        // Open the Tab Switcher. This should trigger reloading the data from disk.
        TabUiTestHelper.enterTabSwitcher(mCtaTestRule.getActivity());

        // Verify the card label is displayed (meaning it was loaded from disk).
        onView(withText("From Example Phone")).check(matches(isDisplayed()));

        // Click on the tab card to activate it.
        // Note: The auto-opened tab is at index 1. Index 0 is the default tab.
        TabUiTestHelper.clickNthCardFromTabSwitcher(mCtaTestRule.getActivity(), 1);
        waitForBrowsingLayout(mCtaTestRule.getActivity());

        // Verify that the histograms were logged.
        watcher.assertExpected();

        // Verify that the data was removed after activation.
        Assert.assertNull(
                ThreadUtils.runOnUiThreadBlocking(() -> SendTabToSelfTabCardLabelData.get(bgTab)));
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testSendTabToSelfClosedWithoutActivationLogging() {
        long now = getCurrentTimeSinceWindowsEpochMicros();
        String guid = "stts_test_guid";
        String deviceName = "Example Phone";

        // Inject the entity. This will trigger auto-open in the background.
        injectSendTabToSelfEntity(guid, "https://www.example.com", "Example", deviceName, now);

        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        // Verify that the tab is opened in the background (we now have 2 tabs).
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);

        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        Tab bgTab = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(1));

        // Verify data is initially loaded in memory.
        SendTabToSelfTabCardLabelData data =
                ThreadUtils.runOnUiThreadBlocking(() -> SendTabToSelfTabCardLabelData.get(bgTab));
        Assert.assertNotNull(data);

        // Start watching for the expected histograms.
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        // ShareActivatedEntryPoint.TAB_OR_BROWSER_CLOSED_WITHOUT_ACTIVATION is 6
                        .expectIntRecord("Sharing.SendTabToSelf.ActivatedEntryPoint", 6)
                        .build();

        // Close the tab.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        tabModel.getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(bgTab).allowUndo(false).build(),
                                        /* allowDialog= */ false));

        // Verify that the histograms were logged.
        watcher.assertExpected();
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @EnableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_SUPPORT_AUTO_OPEN_IN_TAB_GRID)
    public void testSendTabToSelfReceivedInTabSwitcher_GetsLabelImmediately_NoMessageBanner() {
        // Enter Tab Switcher.
        TabUiTestHelper.enterTabSwitcher(mCtaTestRule.getActivity());

        // Inject STTS entity.
        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid_switcher",
                "https://www.example.com",
                "Example",
                "Example Phone",
                now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        // Verify that the tab is auto-opened immediately (because Chrome is in foreground, even if
        // in switcher).
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);

        // Verify that the active tab index remains 0 (opened in background).
        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        Assert.assertEquals(
                0, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Verify that the tab card label is visible immediately.
        onView(withText("From Example Phone")).check(matches(isDisplayed()));

        // Verify that the message banner is NOT displayed.
        onView(withId(R.id.message_primary_button)).check(doesNotExist());
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @EnableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_SUPPORT_AUTO_OPEN_IN_TAB_GRID)
    public void testSendTabToSelfReceivedInTabSwitcher_LabelAttachedSynchronously() {
        // Enter Tab Switcher.
        TabUiTestHelper.enterTabSwitcher(mCtaTestRule.getActivity());

        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        Tab tab = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(0));

        // Attach label via JNI bridge on the UI thread and verify instant synchronous
        // inflation/update before the UI thread looper yields or processes posted tasks.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SendTabToSelfAndroidBridge.attachTabLabel(
                            tab, "stts_test_guid_sync", "Test Device");

                    androidx.recyclerview.widget.RecyclerView recyclerView =
                            mCtaTestRule.getActivity().findViewById(R.id.tab_list_recycler_view);
                    Assert.assertNotNull(recyclerView);

                    android.view.View cardView =
                            recyclerView.getLayoutManager().findViewByPosition(0);
                    Assert.assertNotNull(cardView);

                    android.view.View labelView = cardView.findViewById(R.id.tab_card_label);
                    Assert.assertNotNull(labelView);
                    Assert.assertEquals(android.view.View.VISIBLE, labelView.getVisibility());
                });

        // Also verify via Espresso.
        onView(withText("From Test Device")).check(matches(isDisplayed()));
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @EnableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_SUPPORT_AUTO_OPEN_IN_TAB_GRID)
    public void testSendTabToSelfOpenedAdjacentToActiveTab() {
        // Start with 1 tab.
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 1, 0);

        // Open a second tab. This tab will be at index 1.
        mCtaTestRule.loadUrlInNewTab("chrome://version/");
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);

        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);

        // Set the active tab back to index 0.
        ThreadUtils.runOnUiThreadBlocking(() -> tabModel.setIndex(0, TabSelectionType.FROM_USER));
        Assert.assertEquals(
                0, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Inject STTS entity. This should open in background adjacent to the active tab (index 0).
        // So the new tab should be inserted at index 1.
        // The old tab at index 1 (chrome://version/) should move to index 2.
        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid", "https://www.example.com", "Example", "Example Phone", now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        // Verify tab count is now 3.
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 3, 0);

        // Verify that the active tab is STILL index 0.
        Assert.assertEquals(
                0, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Verify the tab at index 1 is the newly received tab.
        Tab tab1 = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(1));
        Assert.assertEquals(
                "https://www.example.com/",
                ThreadUtils.runOnUiThreadBlocking(() -> tab1.getUrl().getSpec()));

        // Verify the tab at index 2 is the previously opened tab (chrome://version/).
        Tab tab2 = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(2));
        Assert.assertEquals(
                "chrome://version/",
                ThreadUtils.runOnUiThreadBlocking(() -> tab2.getUrl().getSpec()));
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @EnableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_SUPPORT_AUTO_OPEN_IN_TAB_GRID)
    public void testAutoOpenOnActivationAfterReceivedInBackground() {
        ChromeTabbedActivity activity = mCtaTestRule.getActivity();

        // Start with 1 tab.
        TabUiTestHelper.verifyTabModelTabCount(activity, 1, 0);

        // Simulate app going to background by mocking Activity state in ApplicationStatus.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ApplicationStatus.onStateChangeForTesting(activity, ActivityState.STOPPED);
                });

        // Inject STTS entity. This normally triggers auto-open if in foreground.
        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid", "https://www.example.com", "Example", "Example Phone", now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        // Verify that the tab is NOT opened (still 1 tab) because app is in background.
        TabUiTestHelper.verifyTabModelTabCount(activity, 1, 0);

        // Simulate app returning to foreground (activation).
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ApplicationStatus.onStateChangeForTesting(activity, ActivityState.STARTED);
                    ApplicationStatus.onStateChangeForTesting(activity, ActivityState.RESUMED);
                });

        // Verify that the tab is now auto-opened (2 tabs) upon activation.
        TabUiTestHelper.verifyTabModelTabCount(activity, 2, 0);

        // Verify that the message banner is displayed.
        onView(withId(R.id.message_primary_button)).check(matches(isDisplayed()));
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @EnableFeatures({
        ChromeFeatureList.SEND_TAB_TO_SELF_SUPPORT_AUTO_OPEN_IN_TAB_GRID,
        ChromeFeatureList.SEND_TAB_TO_SELF_OPEN_NATIVE_APP
    })
    public void testSendTabToSelfOpenNativeApp_MessageBannerShownWhenSelectedFromTabSwitcher() {
        ResolveInfo resolveInfo = new ResolveInfo();
        resolveInfo.activityInfo = new ActivityInfo();
        resolveInfo.activityInfo.packageName = mCtaTestRule.getActivity().getPackageName();
        resolveInfo.activityInfo.name = "org.chromium.chrome.browser.ChromeTabbedActivity";
        resolveInfo.activityInfo.applicationInfo = mCtaTestRule.getActivity().getApplicationInfo();
        NotificationManager.setResolveInfoForTesting(resolveInfo);

        // Open the Tab Switcher.
        TabUiTestHelper.enterTabSwitcher(mCtaTestRule.getActivity());

        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid", "https://www.example.com", "Example", "Example Phone", now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);
        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        Tab bgTab = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(1));

        // Verify the card label is displayed.
        onView(withText("From Example Phone")).check(matches(isDisplayed()));

        // Click on the tab card to activate it.
        TabUiTestHelper.clickNthCardFromTabSwitcher(mCtaTestRule.getActivity(), 1);
        waitForBrowsingLayout(mCtaTestRule.getActivity());

        // Verify that the data was removed after activation.
        Assert.assertNull(
                ThreadUtils.runOnUiThreadBlocking(() -> SendTabToSelfTabCardLabelData.get(bgTab)));

        // Verify that the message banner is displayed because a matching native app exists.
        onView(withId(R.id.message_primary_button)).check(matches(isDisplayed()));
        onView(withText("From Example Phone")).check(matches(isDisplayed()));
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @EnableFeatures({
        ChromeFeatureList.SEND_TAB_TO_SELF_SUPPORT_AUTO_OPEN_IN_TAB_GRID,
        ChromeFeatureList.SEND_TAB_TO_SELF_OPEN_NATIVE_APP
    })
    public void testSendTabToSelfOpenNativeApp_MessageBannerShownAfterRestartFromTabSwitcher() {
        ResolveInfo resolveInfo = new ResolveInfo();
        resolveInfo.activityInfo = new ActivityInfo();
        resolveInfo.activityInfo.packageName = mCtaTestRule.getActivity().getPackageName();
        resolveInfo.activityInfo.name = "org.chromium.chrome.browser.ChromeTabbedActivity";
        resolveInfo.activityInfo.applicationInfo = mCtaTestRule.getActivity().getApplicationInfo();
        NotificationManager.setResolveInfoForTesting(resolveInfo);

        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid", "https://www.example.com", "Example", "Example Phone", now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);
        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        Tab bgTab = ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getTabAt(1));

        // Simulate restart by evicting the Java-side in-memory data and dismissing in-memory
        // messages.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    bgTab.getUserDataHost()
                            .removeUserData(SendTabToSelfTabCardLabelData.class)
                            .destroy();
                    ManagedMessageDispatcher dispatcher =
                            (ManagedMessageDispatcher)
                                    MessageDispatcherProvider.from(
                                            mCtaTestRule.getActivity().getWindowAndroid());
                    if (dispatcher != null) {
                        dispatcher.dismissAllMessages(DismissReason.DISMISSED_BY_FEATURE);
                    }
                });

        // Open the Tab Switcher. This triggers deserialization from disk.
        TabUiTestHelper.enterTabSwitcher(mCtaTestRule.getActivity());

        // Verify the card label is displayed.
        onView(withText("From Example Phone")).check(matches(isDisplayed()));

        // Click on the tab card to activate it.
        TabUiTestHelper.clickNthCardFromTabSwitcher(mCtaTestRule.getActivity(), 1);
        waitForBrowsingLayout(mCtaTestRule.getActivity());

        // Verify that the data was removed after activation upon showing the tab.
        Assert.assertNull(
                ThreadUtils.runOnUiThreadBlocking(() -> SendTabToSelfTabCardLabelData.get(bgTab)));

        // Verify that the message banner is displayed after restart when selecting the restored
        // tab.
        onView(withId(R.id.message_primary_button)).check(matches(isDisplayed()));
        onView(withText("From Example Phone")).check(matches(isDisplayed()));
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @EnableFeatures({
        ChromeFeatureList.SEND_TAB_TO_SELF_SUPPORT_AUTO_OPEN_IN_TAB_GRID,
        ChromeFeatureList.SEND_TAB_TO_SELF_OPEN_NATIVE_APP
    })
    public void testSendTabToSelfOpenNativeApp_MultipleTabs_MessageBannerShownOnPrimaryAction() {
        ResolveInfo resolveInfo = new ResolveInfo();
        resolveInfo.activityInfo = new ActivityInfo();
        resolveInfo.activityInfo.packageName = mCtaTestRule.getActivity().getPackageName();
        resolveInfo.activityInfo.name = "org.chromium.chrome.browser.ChromeTabbedActivity";
        resolveInfo.activityInfo.applicationInfo = mCtaTestRule.getActivity().getApplicationInfo();
        NotificationManager.setResolveInfoForTesting(resolveInfo);

        long now = getCurrentTimeSinceWindowsEpochMicros();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    injectSendTabToSelfEntity(
                            "stts_test_guid_1",
                            "https://www.example1.com",
                            "Example 1",
                            "Example Phone 1",
                            now);
                    injectSendTabToSelfEntity(
                            "stts_test_guid_2",
                            "https://www.example2.com",
                            "Example 2",
                            "Example Phone 2",
                            now + 1000);
                });
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 3, 0);

        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        // Verify index is 0 initially.
        Assert.assertEquals(
                0, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Verify that the initial multi-tab message banner is displayed.
        onView(allOf(withId(R.id.message_title), withText("2 links received")))
                .check(matches(isDisplayed()));
        onView(allOf(withId(R.id.message_primary_button), withText("Open")))
                .check(matches(isDisplayed()));

        // Click on the message banner primary button ("Open").
        onView(withId(R.id.message_primary_button)).perform(click());

        // Verify that the newest tab (index 2, corresponding to stts_test_guid_2) is selected.
        Assert.assertEquals(
                2, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Verify that the secondary message banner offering to open in the native app is displayed.
        ChromeTabbedActivity activity = mCtaTestRule.getActivity();
        CharSequence appLabel =
                activity.getPackageManager().getApplicationLabel(activity.getApplicationInfo());
        String expectedSecondaryTitle =
                activity.getString(R.string.external_navigation_continue_to_title, appLabel);
        onView(allOf(withId(R.id.message_title), withText(expectedSecondaryTitle)))
                .check(matches(isDisplayed()));
        onView(allOf(withId(R.id.message_description), withText("From Example Phone 2")))
                .check(matches(isDisplayed()));
        onView(allOf(withId(R.id.message_primary_button), withText("Open")))
                .check(matches(isDisplayed()));
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @EnableFeatures({ChromeFeatureList.SEND_TAB_TO_SELF_SWITCH_TO_PARENT_ON_BACK})
    // On desktop Android, back gestures follow desktop conventions (see
    // ChromeFeatureList.BACK_GESTURE_REFLECTS_DESKTOP_BEHAVIOR) and do not switch or close tabs
    // when history is exhausted.
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void
            testSendTabToSelfMessageBannerClick_BackGestureSwitchesToPreviousTabWithoutClosing() {
        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid", "https://www.example1.com", "Example 1", "Example Phone", now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        // Verify that the tab is opened in the background (total 2 tabs).
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);

        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        // Verify index is initially 0 (initial tab).
        Assert.assertEquals(
                0, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Verify that the message banner is displayed.
        onView(withId(R.id.message_primary_button)).check(matches(isDisplayed()));
        onView(withText("Open")).check(matches(isDisplayed()));

        // Click on the message banner primary button ("Open").
        onView(withId(R.id.message_primary_button)).perform(click());

        // Verify that the received tab (index 1) is selected.
        Assert.assertEquals(
                1, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Perform back gesture.
        pressBack();

        // Verify that the received tab remains open (tab count remains 2) and
        // active tab is index 0.
        CriteriaHelper.pollUiThread(() -> tabModel.index() == 0);
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);
        Assert.assertFalse(
                "Chrome activity should remain active after back gesture",
                mCtaTestRule.getActivity().isFinishing());
        Assert.assertFalse(
                "Chrome activity should not be minimized on first back press",
                AsyncInitializationActivity.wasMoveTaskToBackInterceptedForTesting());

        // Switch back to the STTS tab (index 1).
        ThreadUtils.runOnUiThreadBlocking(() -> tabModel.setIndex(1, TabSelectionType.FROM_USER));
        Assert.assertEquals(
                1, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Perform a second back gesture to verify the handler has reset and Chrome handles it
        // according to standard tab behavior (the tab closes and its parent is selected).
        pressBack();
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 1, 0);
        CriteriaHelper.pollUiThread(() -> tabModel.index() == 0);
        Assert.assertFalse(
                "Chrome activity should not be minimized after second back gesture",
                AsyncInitializationActivity.wasMoveTaskToBackInterceptedForTesting());
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @EnableFeatures({ChromeFeatureList.SEND_TAB_TO_SELF_SWITCH_TO_PARENT_ON_BACK})
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void testSendTabToSelfTabGridOpen_BackGestureFollowsStandardBehavior() {
        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid", "https://www.example1.com", "Example 1", "Example Phone", now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        // Verify that the tab is opened in the background (total 2 tabs).
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);

        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);
        // Verify index is initially 0 (initial tab).
        Assert.assertEquals(
                0, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Dismiss the message banner so it doesn't interfere.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ManagedMessageDispatcher dispatcher =
                            (ManagedMessageDispatcher)
                                    MessageDispatcherProvider.from(
                                            mCtaTestRule.getActivity().getWindowAndroid());
                    if (dispatcher != null) {
                        dispatcher.dismissAllMessages(DismissReason.DISMISSED_BY_FEATURE);
                    }
                });

        // Open the Tab Switcher.
        TabUiTestHelper.enterTabSwitcher(mCtaTestRule.getActivity());

        // Click on the received tab card (index 1) from the tab switcher.
        TabUiTestHelper.clickNthCardFromTabSwitcher(mCtaTestRule.getActivity(), 1);
        waitForBrowsingLayout(mCtaTestRule.getActivity());

        // Verify that the received tab (index 1) is selected.
        Assert.assertEquals(
                1, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Perform back gesture on a tab that was not opened from the message banner.
        pressBack();

        // Verify that standard tab behavior applies: the received tab closes and its parent
        // (index 0) is selected, without minimizing Chrome.
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 1, 0);
        CriteriaHelper.pollUiThread(() -> tabModel.index() == 0);
        Assert.assertFalse(
                "Chrome activity should not be minimized after back gesture",
                AsyncInitializationActivity.wasMoveTaskToBackInterceptedForTesting());
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @EnableFeatures({ChromeFeatureList.SEND_TAB_TO_SELF_SWITCH_TO_PARENT_ON_BACK})
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void
            testSendTabToSelfMessageBannerClick_AlreadyOnTab_BackGestureFollowsStandardBehavior() {
        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid", "https://www.example1.com", "Example 1", "Example Phone", now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        // Verify that the tab is opened in the background (total 2 tabs).
        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 2, 0);

        TabModel tabModel = mCtaTestRule.getActivity().getTabModelSelector().getModel(false);

        // Switch to the STTS tab before clicking the banner.
        ThreadUtils.runOnUiThreadBlocking(() -> tabModel.setIndex(1, TabSelectionType.FROM_USER));
        Assert.assertEquals(
                1, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Verify that the message banner is displayed.
        onView(withId(R.id.message_primary_button)).check(matches(isDisplayed()));
        onView(withText("Open")).check(matches(isDisplayed()));

        // Click on the message banner primary button ("Open") while already on the tab.
        onView(withId(R.id.message_primary_button)).perform(click());

        // Verify that the active tab is still index 1.
        Assert.assertEquals(
                1, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Selecting the tab above showed it, which makes SendTabToSelfTabCardLabelData's
        // onShown() observer remove the label data. onMessageBannerPrimaryAction() then finds
        // no labelled tab, leaves newestNewTabIndex at INVALID_TAB_INDEX and never reaches
        // enable(), so the back gesture follows standard tab behavior: the tab closes and its
        // parent is selected.
        pressBack();

        TabUiTestHelper.verifyTabModelTabCount(mCtaTestRule.getActivity(), 1, 0);
        CriteriaHelper.pollUiThread(() -> tabModel.index() == 0);
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @EnableFeatures({
        ChromeFeatureList.SEND_TAB_TO_SELF_SWITCH_TO_PARENT_ON_BACK,
        ChromeFeatureList.BACK_GESTURE_REFLECTS_DESKTOP_BEHAVIOR
    })
    @Restriction(DeviceFormFactor.DESKTOP)
    public void testSendTabToSelfMessageBannerClick_DesktopBackGestureDoesNotCloseOrSwitchTab() {
        long now = getCurrentTimeSinceWindowsEpochMicros();
        injectSendTabToSelfEntity(
                "stts_test_guid", "https://www.example1.com", "Example 1", "Example Phone", now);
        SyncTestUtil.triggerSyncAndWaitForCompletion(mProfile);

        // Verify that the tab is opened in the background (total 2 tabs).
        ChromeTabbedActivity activity = mCtaTestRule.getActivity();
        TabUiTestHelper.verifyTabModelTabCount(activity, 2, 0);

        TabModel tabModel = activity.getTabModelSelector().getModel(false);
        // Verify index is initially 0 (initial tab).
        Assert.assertEquals(
                0, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // Verify that the message banner is displayed.
        onView(withId(R.id.message_primary_button)).check(matches(isDisplayed()));
        onView(withText("Open")).check(matches(isDisplayed()));

        // Click on the message banner primary button ("Open").
        onView(withId(R.id.message_primary_button)).perform(click());

        // Verify that the received tab (index 1) is selected.
        Assert.assertEquals(
                1, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());

        // On desktop Android, neither SendTabToSelfBackPressHandler nor
        // MinimizeAppAndCloseTabBackPressHandler is registered, and BackPressManager does not
        // intercept back presses when history is exhausted. Dispatch directly through
        // BackPressManager rather than Espresso.pressBack() so Android system back does not
        // background or finish the test activity.
        BackPressManager backPressManager = activity.getBackPressManagerForTesting();
        Assert.assertNull(activity.getSendTabToSelfBackPressHandler());
        Assert.assertFalse(backPressManager.has(BackPressHandler.Type.SEND_TAB_TO_SELF));
        Assert.assertFalse(backPressManager.has(BackPressHandler.Type.MINIMIZE_APP_AND_CLOSE_TAB));
        Assert.assertFalse(
                "BackPressManager should not intercept back on desktop when history is exhausted",
                ThreadUtils.runOnUiThreadBlocking(
                        () -> backPressManager.getCallback().isEnabled()));

        ThreadUtils.runOnUiThreadBlocking(
                () -> backPressManager.getCallback().handleOnBackPressed());

        // Verify that no handler consumed the back press and the received tab remains open and
        // selected.
        Assert.assertEquals(-1, backPressManager.getLastCalledHandlerForTesting());
        Assert.assertEquals(
                1, ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index()).intValue());
        TabUiTestHelper.verifyTabModelTabCount(activity, 2, 0);
        Assert.assertFalse(
                "Chrome activity should remain active after back gesture", activity.isFinishing());
    }
}
