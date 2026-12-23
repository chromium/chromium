// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.verify;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.LooperMode;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.TimeUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.download.DownloadToolbarButtonMetrics.ButtonState;
import org.chromium.chrome.browser.download.DownloadToolbarButtonState.IconState;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider.IncognitoStateObserver;
import org.chromium.components.download.DownloadDangerType;
import org.chromium.components.offline_items_collection.ContentId;
import org.chromium.components.offline_items_collection.LegacyHelpers;
import org.chromium.components.offline_items_collection.OfflineContentProvider;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.offline_items_collection.OfflineItemState;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for {@link DownloadToolbarButtonController}. */
@RunWith(BaseRobolectricTestRunner.class)
@LooperMode(LooperMode.Mode.PAUSED)
public class DownloadToolbarButtonControllerTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public FakeTimeTestRule mFakeTime = new FakeTimeTestRule();

    @Mock private OfflineContentProvider mProvider;
    @Mock private IncognitoStateProvider mIncognitoStateProvider;
    @Captor private ArgumentCaptor<Callback<List<OfflineItem>>> mGetAllItemsCallbackCaptor;
    @Captor private ArgumentCaptor<IncognitoStateObserver> mIncognitoStateObserverCaptor;

    private DownloadStateModel mModel;
    private DownloadToolbarButtonController mController;

    @Before
    public void setUp() {
        // A real model over a mocked provider keeps these tests end to end.
        mModel = new DownloadStateModel(mProvider);
        verify(mProvider).getAllItems(mGetAllItemsCallbackCaptor.capture());
        mController = new DownloadToolbarButtonController(mModel, mIncognitoStateProvider);
        verify(mIncognitoStateProvider)
                .addIncognitoStateObserverAndTrigger(mIncognitoStateObserverCaptor.capture());
    }

    /** Reports the window switching between regular and incognito tabs. */
    private void setIncognitoSelected(boolean isIncognitoSelected) {
        mIncognitoStateObserverCaptor.getValue().onIncognitoStateChanged(isIncognitoSelected);
    }

    private static ContentId id(String guid) {
        return LegacyHelpers.buildLegacyContentId(/* isOfflinePage= */ false, guid);
    }

    private static OfflineItem createItem(String guid, @OfflineItemState int state) {
        OfflineItem item = new OfflineItem();
        item.id = id(guid);
        item.state = state;
        item.creationTimeMs = TimeUtils.currentTimeMillis();
        return item;
    }

    private static OfflineItem createInProgressItem(String guid) {
        return createItem(guid, OfflineItemState.IN_PROGRESS);
    }

    private static OfflineItem createInProgressItem(
            String guid, long receivedBytes, long totalBytes) {
        OfflineItem item = createInProgressItem(guid);
        item.receivedBytes = receivedBytes;
        item.totalSizeBytes = totalBytes;
        return item;
    }

    private static OfflineItem createPausedItem(String guid) {
        return createItem(guid, OfflineItemState.PAUSED);
    }

    private static OfflineItem createCompletedItem(String guid) {
        return createItem(guid, OfflineItemState.COMPLETE);
    }

    private static OfflineItem createIncognitoItem(
            String guid, @OfflineItemState int state, OtrProfileId profileId) {
        OfflineItem item = createItem(guid, state);
        item.isOffTheRecord = true;
        item.otrProfileId = OtrProfileId.serialize(profileId);
        return item;
    }

    private void onAllItemsRetrieved(OfflineItem... items) {
        ArrayList<OfflineItem> list = new ArrayList<>();
        Collections.addAll(list, items);
        mGetAllItemsCallbackCaptor.getValue().onResult(list);
    }

    private void onItemAdded(OfflineItem item) {
        mModel.onItemsAdded(List.of(item));
    }

    private void onItemUpdated(OfflineItem item) {
        mModel.onItemUpdated(item, /* updateDelta= */ null);
    }

    private void onItemRemoved(String guid) {
        mModel.onItemRemoved(id(guid));
    }

    private DownloadToolbarButtonState state() {
        return mController.getStateSupplier().get();
    }

    private boolean shouldShow() {
        return state().shouldShow;
    }

    /** Asserts the button is shown lingering after completions, i.e. with the complete icon. */
    private void assertLingering() {
        assertTrue(shouldShow());
        assertEquals(IconState.COMPLETE, state().iconState);
    }

    /** Asserts the published state field by field so a failure names what differed. */
    private void assertState(DownloadToolbarButtonState expected) {
        DownloadToolbarButtonState actual = state();
        assertEquals("shouldShow", expected.shouldShow, actual.shouldShow);
        assertEquals("iconState", expected.iconState, actual.iconState);
        assertEquals("isActive", expected.isActive, actual.isActive);
        assertEquals("downloadCount", expected.downloadCount, actual.downloadCount);
        assertEquals("progressPercent", expected.progressPercent, actual.progressPercent);
        assertEquals("progressCertain", expected.progressCertain, actual.progressCertain);
    }

    private void advanceTimeMs(long millis) {
        mFakeTime.advanceMillis(millis);
        ShadowLooper.idleMainLooper(millis, TimeUnit.MILLISECONDS);
    }

    // Visibility ---------------------------------------------------------------------------------

    @Test
    public void testAttachedAfterSeed_showsModelStateImmediately() {
        // E.g. a provider that delivers its snapshot synchronously, before the controller exists.
        onAllItemsRetrieved(createInProgressItem("a", 40, 100));
        DownloadToolbarButtonController controller =
                new DownloadToolbarButtonController(mModel, mIncognitoStateProvider);
        assertTrue(controller.getStateSupplier().get().shouldShow);
        assertEquals(40, controller.getStateSupplier().get().progressPercent);
        controller.destroy();
    }

    @Test
    public void testItemCompletedBeforeSeed_activeSnapshotItemCancelsAutoHide() {
        // "a" finishing before the snapshot arrives starts the auto-hide window.
        onItemAdded(createInProgressItem("a"));
        onItemUpdated(createCompletedItem("a"));
        // The snapshot then reveals "b", already in flight (e.g. started in another window).
        onAllItemsRetrieved(createInProgressItem("b"));
        assertEquals(1, state().downloadCount);

        // Removing "b" partway through "a"'s window resumes lingering for the remaining time only.
        long halfWindowMs = DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS / 2;
        advanceTimeMs(halfWindowMs);
        onItemRemoved("b");
        assertTrue("Ended item \"a\" should keep the button visible", shouldShow());
        advanceTimeMs(halfWindowMs - 1);
        assertTrue(shouldShow());
        advanceTimeMs(1);
        assertFalse(shouldShow());
    }

    @Test
    public void testListedTerminalStates_lingerThenHide() {
        onAllItemsRetrieved();
        // Completed and interrupted downloads, which the download UI lists, keep the button for
        // the window, as on desktop. Only a successful completion draws attention.
        for (int state : List.of(OfflineItemState.COMPLETE, OfflineItemState.INTERRUPTED)) {
            onItemAdded(createInProgressItem("a"));
            onItemUpdated(createItem("a", state));
            assertTrue("State " + state + " should linger", shouldShow());
            assertEquals(IconState.COMPLETE, state().iconState);
            assertEquals(
                    "Only COMPLETE should be active",
                    state == OfflineItemState.COMPLETE,
                    state().isActive);

            advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS - 1);
            assertTrue("State " + state + " should still show before the delay", shouldShow());
            advanceTimeMs(1);
            assertFalse("State " + state + " should hide once the delay elapses", shouldShow());
        }
    }

    @Test
    public void testUnlistedTerminalStates_hideImmediately() {
        onAllItemsRetrieved();
        // As on the Downloads page, cancelled and failed downloads aren't listed, so the button
        // doesn't linger to surface them.
        for (int state : List.of(OfflineItemState.CANCELLED, OfflineItemState.FAILED)) {
            onItemAdded(createInProgressItem("a"));
            onItemUpdated(createItem("a", state));
            assertFalse("State " + state + " should not linger", shouldShow());
        }
    }

    @Test
    public void testInterruptedItemCancelled_stopsLingering() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemUpdated(createItem("a", OfflineItemState.INTERRUPTED));
        assertTrue(shouldShow());

        // E.g. cancelled from the Downloads page, so no longer listed.
        onItemUpdated(createItem("a", OfflineItemState.CANCELLED));
        assertFalse(shouldShow());
    }

    @Test
    public void testLastItemRemoved_hidesImmediately() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemRemoved("a");
        assertFalse(shouldShow());
    }

    @Test
    public void testOneOfSeveralCompletes_staysVisibleWithoutTimer() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemAdded(createInProgressItem("b"));

        onItemUpdated(createCompletedItem("a"));
        assertTrue(shouldShow());

        // No auto-hide should be pending while "b" is still active.
        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS);
        assertTrue("Button must stay visible while another item is active", shouldShow());
    }

    @Test
    public void testNewItemDuringAutoHide_cancelsTimer() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemUpdated(createCompletedItem("a"));

        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS / 2);
        onItemAdded(createInProgressItem("b"));

        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS);
        assertTrue("A new active item should cancel the pending auto-hide", shouldShow());
    }

    @Test
    public void testLastEndedItemRemovedDuringAutoHide_hidesImmediately() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemUpdated(createCompletedItem("a"));
        assertTrue(shouldShow());

        // Deleting the only item leaves nothing for the button to surface, so it should not
        // linger for the rest of the window, matching desktop.
        onItemRemoved("a");
        assertFalse(shouldShow());
        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS);
        assertFalse(shouldShow());
    }

    @Test
    public void testOneOfSeveralEndedItemsRemoved_keepsLingeringWithoutExtendingWindow() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemAdded(createInProgressItem("b"));
        onItemUpdated(createCompletedItem("a"));
        onItemUpdated(createCompletedItem("b"));

        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS / 2);
        onItemRemoved("a");
        assertTrue("Another ended item remains, so the button should still linger", shouldShow());

        // Removal must not restart the window: it elapses at the originally scheduled time.
        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS / 2);
        assertFalse(shouldShow());
    }

    @Test
    public void testLastActiveItemRemovedWhileEndedItemRemains_lingersThenHides() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemAdded(createInProgressItem("b"));
        onItemUpdated(createCompletedItem("a"));

        onItemRemoved("b");
        assertTrue("Ended item \"a\" should keep the button visible", shouldShow());
        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS);
        assertFalse(shouldShow());
    }

    @Test
    public void testEndedItemBecomesActiveAgain_isTrackedAsActive() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemUpdated(createItem("a", OfflineItemState.INTERRUPTED));
        // Retrying moves the item back to active and cancels the pending auto-hide.
        onItemUpdated(createInProgressItem("a"));
        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS);
        assertTrue(shouldShow());

        // It is no longer counted as ended, so removing it hides immediately.
        onItemRemoved("a");
        assertFalse(shouldShow());
    }

    @Test
    public void testDestroy_publishesHiddenAndIgnoresLaterEvents() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("active", 50, 100));
        onItemAdded(createInProgressItem("ended"));
        onItemUpdated(createCompletedItem("ended"));
        assertTrue(shouldShow());

        // The model outlives the controller and still holds "active", but retained observers of
        // the supplier must not keep a stale state.
        mController.destroy();
        assertState(DownloadToolbarButtonState.HIDDEN);
        verify(mIncognitoStateProvider).removeObserver(mIncognitoStateObserverCaptor.getValue());

        // Later timers and model events are ignored.
        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS);
        onItemUpdated(createInProgressItem("active", 60, 100));
        onItemAdded(createInProgressItem("b"));
        assertState(DownloadToolbarButtonState.HIDDEN);
    }

    // Published state ----------------------------------------------------------------------------

    @Test
    public void testState_singleDownload_isProgressAndActive() {
        assertState(DownloadToolbarButtonState.HIDDEN);
        onAllItemsRetrieved();
        assertState(DownloadToolbarButtonState.HIDDEN);

        onItemAdded(createInProgressItem("a", 25, 100));
        assertState(
                new DownloadToolbarButtonState(
                        /* shouldShow= */ true,
                        IconState.PROGRESS,
                        /* isActive= */ true,
                        /* downloadCount= */ 1,
                        /* progressPercent= */ 25,
                        /* progressCertain= */ true));
    }

    @Test
    public void testState_progressAggregatesAcrossDownloads() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a", 25, 100));
        onItemAdded(createInProgressItem("b", 75, 100));
        assertEquals(2, state().downloadCount);
        assertEquals("(25 + 75) / (100 + 100)", 50, state().progressPercent);
        assertTrue(state().progressCertain);

        // Progress updates for an existing item replace its contribution rather than adding to it.
        onItemUpdated(createInProgressItem("a", 100, 100));
        assertEquals(2, state().downloadCount);
        assertEquals("(100 + 75) / 200, floored", 87, state().progressPercent);

        // Totals and byte counts outside the expected range must not push the aggregate outside
        // [0, 100].
        onItemUpdated(createInProgressItem("b", 300, 100));
        assertEquals(100, state().progressPercent);
        onItemUpdated(createInProgressItem("b", -300, 100));
        assertEquals(0, state().progressPercent);
    }

    @Test
    public void testState_unknownTotalMakesProgressUncertain() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a", 10, 0));
        assertEquals("No known totals: nothing to report", 0, state().progressPercent);
        assertFalse(state().progressCertain);

        // An item of unknown size is counted but excluded from the percentage, as on desktop.
        onItemAdded(createInProgressItem("b", 50, 100));
        assertEquals(2, state().downloadCount);
        assertFalse(state().progressCertain);
        assertEquals("Only the item with a known total contributes", 50, state().progressPercent);
    }

    @Test
    public void testState_allPaused_isInactive() {
        onAllItemsRetrieved();
        onItemAdded(createPausedItem("a"));
        assertEquals(IconState.PROGRESS, state().iconState);
        assertFalse("A lone paused download should render inactive", state().isActive);
        assertTrue(shouldShow());

        // Any running download alongside the paused one makes the icon active again.
        onItemAdded(createInProgressItem("b"));
        assertTrue(state().isActive);
        assertEquals(2, state().downloadCount);

        onItemUpdated(createPausedItem("b"));
        assertFalse("All downloads paused should render inactive", state().isActive);

        onItemUpdated(createInProgressItem("a"));
        assertTrue("Resuming should render active", state().isActive);
    }

    @Test
    public void testState_lingeringAfterCompletion_isActiveForWindowThenInactive() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a", 100, 100));
        onItemUpdated(createCompletedItem("a"));
        assertState(
                new DownloadToolbarButtonState(
                        /* shouldShow= */ true,
                        IconState.COMPLETE,
                        /* isActive= */ true,
                        /* downloadCount= */ 0,
                        /* progressPercent= */ 0,
                        /* progressCertain= */ true));

        // The active colour lasts for the window, then the button lingers inactive.
        advanceTimeMs(DownloadToolbarButtonController.ACTIVE_AFTER_COMPLETE_MS - 1);
        assertTrue(state().isActive);
        advanceTimeMs(1);
        assertFalse(state().isActive);
        assertEquals(IconState.COMPLETE, state().iconState);
        assertTrue(shouldShow());

        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS);
        assertState(DownloadToolbarButtonState.HIDDEN);
    }

    @Test
    public void testState_removedCompletion_noLongerDrawsAttention() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemAdded(createInProgressItem("b"));
        onItemUpdated(createCompletedItem("a"));
        onItemUpdated(createCompletedItem("b"));
        onItemRemoved("a");
        assertTrue("\"b\" still completed recently", state().isActive);

        // Once the last recent completion is gone, a subsequent interruption within the window
        // must not inherit its accent.
        onItemRemoved("b");
        onItemAdded(createInProgressItem("c"));
        onItemUpdated(createItem("c", OfflineItemState.INTERRUPTED));
        assertEquals(IconState.COMPLETE, state().iconState);
        assertFalse(state().isActive);
    }

    @Test
    public void testMarkAllCompletionsActioned_endsActiveWindowImmediately() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemUpdated(createCompletedItem("a"));
        assertTrue(state().isActive);

        mModel.markAllCompletionsActioned(/* isIncognitoSelected= */ false);
        assertFalse(state().isActive);
        assertTrue("Acting on the button does not hide it", shouldShow());

        // The cancelled window must not flip anything later, and a redundant call is a no-op
        // rather than a republish.
        AtomicInteger notifications = new AtomicInteger();
        mController.getStateSupplier().addSyncObserver(state -> notifications.incrementAndGet());
        advanceTimeMs(DownloadToolbarButtonController.ACTIVE_AFTER_COMPLETE_MS);
        mModel.markAllCompletionsActioned(/* isIncognitoSelected= */ false);
        assertEquals(0, notifications.get());
    }

    @Test
    public void testOldCreationTimeEndedItem_doesNotLingerOrShowOnStartup() {
        long nowMs = TimeUtils.currentTimeMillis();
        // A snapshot item created >24h ago with a recent completion time is excluded from the tray
        // and must not show the toolbar button on startup.
        OfflineItem oldSnapshot = createCompletedItem("oldSnapshot");
        oldSnapshot.creationTimeMs = nowMs - DownloadStateModel.RECENT_WINDOW_MS - 1;
        oldSnapshot.completionTimeMs = nowMs - TimeUnit.MINUTES.toMillis(5);
        HistogramWatcher noRecord =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM)
                        .build();
        onAllItemsRetrieved(oldSnapshot);
        noRecord.assertExpected();
        assertState(DownloadToolbarButtonState.HIDDEN);

        // An in-session completion started >24h ago hides immediately instead of lingering.
        onItemAdded(createInProgressItem("old"));
        OfflineItem completed = createCompletedItem("old");
        completed.creationTimeMs = nowMs - DownloadStateModel.RECENT_WINDOW_MS - 1;
        onItemUpdated(completed);
        assertState(DownloadToolbarButtonState.HIDDEN);
    }

    @Test
    public void testRefreshState_hidesButtonOnceCreationTimePassesRecentWindow() {
        onAllItemsRetrieved();
        long startedAgoMs = DownloadStateModel.RECENT_WINDOW_MS - TimeUnit.SECONDS.toMillis(30);
        OfflineItem item = createInProgressItem("aging");
        item.creationTimeMs = TimeUtils.currentTimeMillis() - startedAgoMs;
        onItemAdded(item);
        OfflineItem completed = createCompletedItem("aging");
        completed.creationTimeMs = item.creationTimeMs;
        onItemUpdated(completed);
        assertTrue(state().isActive);

        // Advance past 24h from creation while still inside the 1-minute active window.
        advanceTimeMs(TimeUnit.SECONDS.toMillis(35));
        // Mirrors ToolbarManager.onDownloadButtonClicked(): toggleFullTray() prunes via
        // getRecentEndedItems() and opens download history before refreshState() runs.
        assertTrue(mModel.getRecentEndedItems(/* isIncognitoSelected= */ false).isEmpty());
        mModel.markAllCompletionsActioned(/* isIncognitoSelected= */ false);
        mController.refreshState();
        assertState(DownloadToolbarButtonState.HIDDEN);
    }

    @Test
    public void testPublishState_activeDeadlineCrossedDuringNotifyStillSchedulesInactive() {
        onAllItemsRetrieved();
        OtrProfileId primary = OtrProfileId.getPrimaryOtrProfileId();
        onItemAdded(createIncognitoItem("incog", OfflineItemState.IN_PROGRESS, primary));
        onItemUpdated(createIncognitoItem("incog", OfflineItemState.COMPLETE, primary));
        advanceTimeMs(DownloadToolbarButtonController.ACTIVE_AFTER_COMPLETE_MS - 1);
        assertState(DownloadToolbarButtonState.HIDDEN);

        // Advance past the active deadline inside the state observer callback; the inactive timer
        // must still be scheduled from the same timestamp used to compute state.isActive.
        boolean[] advanced = {false};
        mController
                .getStateSupplier()
                .addSyncObserver(
                        s -> {
                            if (s.isActive && !advanced[0]) {
                                advanced[0] = true;
                                mFakeTime.advanceMillis(1);
                            }
                        });
        setIncognitoSelected(true);
        assertTrue(advanced[0]);
        assertTrue(state().isActive);

        ShadowLooper.idleMainLooper(1, TimeUnit.MILLISECONDS);
        assertFalse(state().isActive);
        assertTrue(shouldShow());
    }

    @Test
    public void testState_newCompletionRestartsActiveWindow() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemUpdated(createCompletedItem("a"));
        advanceTimeMs(DownloadToolbarButtonController.ACTIVE_AFTER_COMPLETE_MS / 2);

        onItemAdded(createInProgressItem("b"));
        onItemUpdated(createCompletedItem("b"));
        // Past the end of "a"'s window, but "b" restarted it.
        advanceTimeMs(DownloadToolbarButtonController.ACTIVE_AFTER_COMPLETE_MS / 2 + 1);
        assertTrue(state().isActive);
        advanceTimeMs(DownloadToolbarButtonController.ACTIVE_AFTER_COMPLETE_MS / 2);
        assertFalse(state().isActive);
    }

    @Test
    public void testState_completionWhileOthersActive_doesNotAffectProgressActiveness() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemAdded(createPausedItem("b"));
        onItemUpdated(createCompletedItem("a"));
        // While anything is still downloading the progress rules decide the colour, so an
        // all-paused remainder is inactive despite the recent completion.
        assertEquals(IconState.PROGRESS, state().iconState);
        assertFalse(state().isActive);

        // Once the remainder ends within the window the completion accent applies.
        onItemUpdated(createCompletedItem("b"));
        assertEquals(IconState.COMPLETE, state().iconState);
        assertTrue(state().isActive);
    }

    @Test
    public void testState_oneOfSeveralLeaves_staysInProgressWithRemainingItems() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a", 0, 100));
        onItemAdded(createInProgressItem("b", 50, 100));
        onItemAdded(createInProgressItem("c", 100, 100));
        assertEquals(3, state().downloadCount);
        assertEquals(50, state().progressPercent);

        // Whether an item completes or is removed, only the remaining active items count.
        onItemUpdated(createCompletedItem("a"));
        assertEquals(IconState.PROGRESS, state().iconState);
        assertEquals(2, state().downloadCount);
        assertEquals(75, state().progressPercent);

        onItemRemoved("b");
        assertEquals(1, state().downloadCount);
        assertEquals(100, state().progressPercent);
    }

    @Test
    public void testDangerousDownloads_excludedFromButtonState() {
        onAllItemsRetrieved();

        // A lone dangerous download awaiting a warning decision does not show the button.
        OfflineItem dangerous = createInProgressItem("danger", 0, 0);
        dangerous.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        onItemAdded(dangerous);
        assertState(DownloadToolbarButtonState.HIDDEN);

        // Alongside a paused download, the dangerous item does not increment the count, make the
        // button active, or make progress uncertain.
        OfflineItem paused = createPausedItem("paused");
        paused.receivedBytes = 50;
        paused.totalSizeBytes = 100;
        onItemAdded(paused);
        assertState(
                new DownloadToolbarButtonState(
                        /* shouldShow= */ true,
                        IconState.PROGRESS,
                        /* isActive= */ false,
                        /* downloadCount= */ 1,
                        /* progressPercent= */ 50,
                        /* progressCertain= */ true));

        // Discarding the dangerous download leaves the remaining state untouched; removing the
        // paused download hides the button.
        onItemUpdated(createItem("danger", OfflineItemState.CANCELLED));
        assertEquals(1, state().downloadCount);
        onItemRemoved("paused");
        assertState(DownloadToolbarButtonState.HIDDEN);
    }

    @Test
    public void testValidatedDangerousDownload_lingersActive() {
        onAllItemsRetrieved();
        // An active download flagged dangerous mid-download hides immediately; once the user
        // validates it (USER_VALIDATED -> COMPLETE), it lingers with the active completion
        // highlight.
        onItemAdded(createInProgressItem("b", 50, 100));
        assertEquals(1, state().downloadCount);
        OfflineItem flagged = createInProgressItem("b", 100, 100);
        flagged.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        onItemUpdated(flagged);
        assertState(DownloadToolbarButtonState.HIDDEN);

        OfflineItem validatedActive = createInProgressItem("b", 100, 100);
        validatedActive.dangerType = DownloadDangerType.USER_VALIDATED;
        onItemUpdated(validatedActive);
        OfflineItem validatedDone = createCompletedItem("b");
        validatedDone.dangerType = DownloadDangerType.USER_VALIDATED;
        onItemUpdated(validatedDone);
        assertState(
                new DownloadToolbarButtonState(
                        /* shouldShow= */ true,
                        IconState.COMPLETE,
                        /* isActive= */ true,
                        /* downloadCount= */ 0,
                        /* progressPercent= */ 0,
                        /* progressCertain= */ true));
    }

    @Test
    public void testExternallyRemovedDownload_hidesButton() {
        onAllItemsRetrieved();

        // A lingering completion hides immediately when marked externally removed.
        onItemAdded(createInProgressItem("a"));
        onItemUpdated(createCompletedItem("a"));
        assertTrue(state().shouldShow);

        OfflineItem removed = createCompletedItem("a");
        removed.externallyRemoved = true;
        onItemUpdated(removed);
        assertState(DownloadToolbarButtonState.HIDDEN);
    }

    @Test
    public void testState_notRepublishedWhenUnchanged() {
        onAllItemsRetrieved();
        AtomicInteger notifications = new AtomicInteger();
        mController.getStateSupplier().addSyncObserver(state -> notifications.incrementAndGet());

        onItemAdded(createInProgressItem("a", 10, 100));
        assertEquals(1, notifications.get());

        // Same bytes again: nothing observable changed, so observers must not be re-notified.
        onItemUpdated(createInProgressItem("a", 10, 100));
        assertEquals(1, notifications.get());

        // Terminal updates and removals for items never seen active change nothing either.
        onItemUpdated(createCompletedItem("unrelated"));
        onItemRemoved("unrelated");
        assertEquals(1, notifications.get());

        onItemUpdated(createInProgressItem("a", 20, 100));
        assertEquals(2, notifications.get());
    }

    // Incognito -----------------------------------------------------------------------------------

    @Test
    public void testIncognitoDownloads_onlyCountWhileIncognitoTabsAreShown() {
        onAllItemsRetrieved();
        OtrProfileId primary = OtrProfileId.getPrimaryOtrProfileId();
        onItemAdded(createIncognitoItem("incognito", OfflineItemState.IN_PROGRESS, primary));
        // Incognito Custom Tabs use their own profile, which incognito tabs don't show either.
        onItemAdded(
                createIncognitoItem(
                        "cct", OfflineItemState.IN_PROGRESS, new OtrProfileId("CCT:Incognito-1")));
        // Showing regular tabs, incognito downloads don't surface at all.
        assertState(DownloadToolbarButtonState.HIDDEN);

        // Showing incognito tabs, the window's own incognito downloads count, with regular ones.
        setIncognitoSelected(true);
        assertEquals(1, state().downloadCount);
        onItemAdded(createInProgressItem("regular"));
        assertEquals(2, state().downloadCount);

        // Back on regular tabs, only the regular download counts.
        setIncognitoSelected(false);
        assertEquals(1, state().downloadCount);
    }

    @Test
    public void testIncognitoCompletion_isTrackedButOnlySurfacedWhileIncognitoTabsAreShown() {
        onAllItemsRetrieved();
        OtrProfileId primary = OtrProfileId.getPrimaryOtrProfileId();
        onItemAdded(createIncognitoItem("a", OfflineItemState.IN_PROGRESS, primary));
        onItemUpdated(createIncognitoItem("a", OfflineItemState.COMPLETE, primary));
        assertState(DownloadToolbarButtonState.HIDDEN);

        // Switching to incognito tabs within the active window shows the completion as such.
        setIncognitoSelected(true);
        assertState(
                new DownloadToolbarButtonState(
                        /* shouldShow= */ true,
                        IconState.COMPLETE,
                        /* isActive= */ true,
                        /* downloadCount= */ 0,
                        /* progressPercent= */ 0,
                        /* progressCertain= */ true));

        // The active-colour window follows the download, not the window: it elapses even while
        // regular tabs are shown.
        setIncognitoSelected(false);
        advanceTimeMs(DownloadToolbarButtonController.ACTIVE_AFTER_COMPLETE_MS);
        setIncognitoSelected(true);
        assertFalse(state().isActive);
        // The auto-hide window, by contrast, only runs while this window shows the ended item
        // (see testAutoHide_followsTheItemsTheWindowShows).
        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS);
        assertState(DownloadToolbarButtonState.HIDDEN);
    }

    @Test
    public void testAutoHide_followsTheItemsTheWindowShows() {
        onAllItemsRetrieved();
        OtrProfileId primary = OtrProfileId.getPrimaryOtrProfileId();
        onItemAdded(createInProgressItem("regular"));
        onItemAdded(createIncognitoItem("incognito", OfflineItemState.IN_PROGRESS, primary));

        // Regular completes first, incognito halfway through regular's window. Regular hides on
        // time even though the incognito completion is still within its own window.
        long halfWindowMs = DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS / 2;
        onItemUpdated(createCompletedItem("regular"));
        assertLingering();
        advanceTimeMs(halfWindowMs);
        onItemUpdated(createIncognitoItem("incognito", OfflineItemState.COMPLETE, primary));
        advanceTimeMs(halfWindowMs);
        assertState(DownloadToolbarButtonState.HIDDEN);

        // Switching to incognito shows the incognito completion for only its remaining window.
        setIncognitoSelected(true);
        assertLingering();
        advanceTimeMs(halfWindowMs / 2);
        setIncognitoSelected(false);
        assertState(DownloadToolbarButtonState.HIDDEN);
        setIncognitoSelected(true);
        advanceTimeMs(halfWindowMs - halfWindowMs / 2 - 1);
        assertLingering();
        advanceTimeMs(1);
        assertState(DownloadToolbarButtonState.HIDDEN);
    }

    @Test
    public void testRecreatedOrNewWindow_showsLingeringWithRemainingTimers() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemUpdated(createCompletedItem("a"));
        assertTrue(state().isActive);

        // Advance 20 s: 40 s of active highlight and 59m40s of lingering remain.
        long elapsedMs = TimeUnit.SECONDS.toMillis(20);
        advanceTimeMs(elapsedMs);

        // A recreated or newly opened window attaching to the shared model shows the button
        // immediately (recording Shown) with only the remaining active and auto-hide intervals.
        HistogramWatcher shown =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM, /* value= */ 1);
        DownloadToolbarButtonController secondWindow =
                new DownloadToolbarButtonController(mModel, mIncognitoStateProvider);
        shown.assertExpected();
        assertEquals(
                new DownloadToolbarButtonState(true, IconState.COMPLETE, true, 0, 0, true),
                secondWindow.getStateSupplier().get());

        long remainingActiveMs =
                DownloadToolbarButtonController.ACTIVE_AFTER_COMPLETE_MS - elapsedMs;
        advanceTimeMs(remainingActiveMs - 1);
        assertTrue(secondWindow.getStateSupplier().get().isActive);
        advanceTimeMs(1);
        assertEquals(
                new DownloadToolbarButtonState(true, IconState.COMPLETE, false, 0, 0, true),
                secondWindow.getStateSupplier().get());

        long remainingAutoHideMs =
                DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS
                        - DownloadToolbarButtonController.ACTIVE_AFTER_COMPLETE_MS;
        advanceTimeMs(remainingAutoHideMs - 1);
        assertTrue(secondWindow.getStateSupplier().get().shouldShow);
        advanceTimeMs(1);
        assertEquals(DownloadToolbarButtonState.HIDDEN, secondWindow.getStateSupplier().get());
        secondWindow.destroy();
    }

    @Test
    public void testRecreatedOrNewWindow_preservesInterruptedLinger() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        // Interrupted downloads have completionTimeMs == 0; the model records the end time.
        onItemUpdated(createItem("a", OfflineItemState.INTERRUPTED));
        long elapsedMs = TimeUnit.MINUTES.toMillis(15);
        advanceTimeMs(elapsedMs);

        DownloadToolbarButtonController secondWindow =
                new DownloadToolbarButtonController(mModel, mIncognitoStateProvider);
        assertEquals(
                new DownloadToolbarButtonState(true, IconState.COMPLETE, false, 0, 0, true),
                secondWindow.getStateSupplier().get());

        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS - elapsedMs - 1);
        assertTrue(secondWindow.getStateSupplier().get().shouldShow);
        advanceTimeMs(1);
        assertEquals(DownloadToolbarButtonState.HIDDEN, secondWindow.getStateSupplier().get());
        secondWindow.destroy();
    }

    @Test
    public void testMarkAllCompletionsActioned_syncsAcrossWindows() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemUpdated(createCompletedItem("a"));

        DownloadToolbarButtonController secondWindow =
                new DownloadToolbarButtonController(mModel, mIncognitoStateProvider);
        assertTrue(state().isActive);
        assertTrue(secondWindow.getStateSupplier().get().isActive);

        mModel.markAllCompletionsActioned(/* isIncognitoSelected= */ false);
        assertFalse(state().isActive);
        assertFalse(secondWindow.getStateSupplier().get().isActive);
        secondWindow.destroy();
    }

    @Test
    public void testMarkSingleCompletionActioned_keepsActiveUntilLastCompletionActioned() {
        onAllItemsRetrieved();
        onItemAdded(createInProgressItem("a"));
        onItemAdded(createInProgressItem("b"));
        onItemUpdated(createCompletedItem("a"));
        onItemUpdated(createCompletedItem("b"));

        DownloadToolbarButtonController secondWindow =
                new DownloadToolbarButtonController(mModel, mIncognitoStateProvider);
        assertTrue(state().isActive);
        assertTrue(secondWindow.getStateSupplier().get().isActive);

        // Actioning one completion keeps the highlight active while another remains unactioned.
        mModel.markCompletionActioned(id("b"));
        assertTrue(state().isActive);
        assertTrue(secondWindow.getStateSupplier().get().isActive);

        // Actioning the last unactioned completion drops the highlight across all windows.
        mModel.markCompletionActioned(id("a"));
        assertFalse(state().isActive);
        assertFalse(secondWindow.getStateSupplier().get().isActive);
        secondWindow.destroy();
    }

    @Test
    public void testSnapshotCompletedItem_lingersInactiveForRemainingWindow() {
        long nowMs = TimeUtils.currentTimeMillis();
        long elapsedMs = TimeUnit.MINUTES.toMillis(20);
        OfflineItem recent = createCompletedItem("recent");
        recent.creationTimeMs = nowMs - elapsedMs;
        recent.completionTimeMs = nowMs - elapsedMs;

        // Simulates a process restart with a completion 20 minutes ago: shows lingering inactive
        // (not active blue) and records Shown for the remaining 40 minutes.
        HistogramWatcher shown =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM, /* value= */ 1);
        onAllItemsRetrieved(recent);
        shown.assertExpected();
        assertState(new DownloadToolbarButtonState(true, IconState.COMPLETE, false, 0, 0, true));

        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS - elapsedMs - 1);
        assertTrue(shouldShow());
        advanceTimeMs(1);
        assertState(DownloadToolbarButtonState.HIDDEN);
    }

    @Test
    public void testSnapshotCompletedItem_expiredStaysHidden() {
        long expiredMs =
                TimeUtils.currentTimeMillis() - DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS;
        OfflineItem expired = createCompletedItem("expired");
        expired.creationTimeMs = expiredMs;
        expired.completionTimeMs = expiredMs;

        HistogramWatcher noRecord =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM)
                        .build();
        onAllItemsRetrieved(expired);
        noRecord.assertExpected();
        assertState(DownloadToolbarButtonState.HIDDEN);
    }

    // Metrics ------------------------------------------------------------------------------------

    @Test
    public void testMetrics_recordsClickedByButtonState() {
        onAllItemsRetrieved();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                DownloadToolbarButtonMetrics.CLICKED_HISTOGRAM,
                                ButtonState.IN_PROGRESS,
                                ButtonState.IN_PROGRESS,
                                ButtonState.COMPLETE_ACTIVE,
                                ButtonState.COMPLETE_INACTIVE,
                                ButtonState.COMPLETE_INACTIVE)
                        .build();

        // Ignored while hidden.
        mController.recordButtonClicked();

        onItemAdded(createInProgressItem("a", 10, 100));
        mController.recordButtonClicked();

        // All-paused still uses the progress icon state.
        onItemUpdated(createPausedItem("a"));
        mController.recordButtonClicked();

        onItemUpdated(createCompletedItem("a"));
        mController.recordButtonClicked();

        mModel.markAllCompletionsActioned(/* isIncognitoSelected= */ false);
        mController.recordButtonClicked();

        // Lingering on an interrupted download is CompleteInactive without marking actioned.
        onItemRemoved("a");
        onItemAdded(createInProgressItem("b"));
        onItemUpdated(createItem("b", OfflineItemState.INTERRUPTED));
        mController.recordButtonClicked();

        // Ignored after destroy.
        mController.destroy();
        mController.recordButtonClicked();

        watcher.assertExpected();
    }

    @Test
    public void testMetrics_recordsShownOncePerShowCycle() {
        onAllItemsRetrieved();

        // Hidden -> shown records once; progress ticks and completion do not re-record.
        HistogramWatcher firstShow =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM, /* value= */ 1);
        onItemAdded(createInProgressItem("a", 10, 100));
        onItemUpdated(createInProgressItem("a", 50, 100));
        onItemUpdated(createCompletedItem("a"));
        firstShow.assertExpected();

        // After auto-hide, a new download starts a fresh show cycle.
        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS);
        HistogramWatcher secondShow =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM, /* value= */ 1);
        onItemAdded(createInProgressItem("b"));
        secondShow.assertExpected();
    }

    @Test
    public void testMetrics_shownAcrossIncognitoSwitches() {
        onAllItemsRetrieved();
        OtrProfileId primary = OtrProfileId.getPrimaryOtrProfileId();

        // An incognito download started on regular tabs stays hidden until switching to incognito.
        HistogramWatcher noRecord =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM)
                        .build();
        onItemAdded(createIncognitoItem("incog", OfflineItemState.IN_PROGRESS, primary));
        noRecord.assertExpected();

        // First switch to incognito records once; round-tripping through regular (even with a
        // progress tick arriving while on regular) does not double-count.
        HistogramWatcher incognitoShow =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM, /* value= */ 1);
        setIncognitoSelected(true);
        setIncognitoSelected(false);
        OfflineItem tick = createIncognitoItem("incog", OfflineItemState.IN_PROGRESS, primary);
        tick.receivedBytes = 50;
        tick.totalSizeBytes = 100;
        onItemUpdated(tick);
        setIncognitoSelected(true);
        incognitoShow.assertExpected();

        // Once all downloads are gone, a new regular download starts a fresh show cycle — even if
        // a non-primary OTR download (never visible in this window) ended in this session.
        OtrProfileId nonPrimary = new OtrProfileId("CCT:Incognito-1");
        onItemAdded(createIncognitoItem("cct", OfflineItemState.IN_PROGRESS, nonPrimary));
        onItemUpdated(createIncognitoItem("cct", OfflineItemState.COMPLETE, nonPrimary));
        setIncognitoSelected(false);
        onItemRemoved("incog");
        HistogramWatcher regularShow =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM, /* value= */ 1);
        onItemAdded(createInProgressItem("regular"));
        setIncognitoSelected(true);
        regularShow.assertExpected();
    }

    @Test
    public void testMetrics_endedIncognitoItemDoesNotSuppressLaterRegularShowCycles() {
        onAllItemsRetrieved();
        OtrProfileId primary = OtrProfileId.getPrimaryOtrProfileId();

        // Regular completes first, then incognito completes halfway through regular's window.
        // Regular auto-hide expires while the incognito completion still lingers.
        long halfWindowMs = DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS / 2;
        HistogramWatcher firstRegularShow =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM, /* value= */ 1);
        onItemAdded(createInProgressItem("regular1"));
        onItemAdded(createIncognitoItem("incog", OfflineItemState.IN_PROGRESS, primary));
        onItemUpdated(createCompletedItem("regular1"));
        firstRegularShow.assertExpected();
        advanceTimeMs(halfWindowMs);
        onItemUpdated(createIncognitoItem("incog", OfflineItemState.COMPLETE, primary));
        advanceTimeMs(halfWindowMs);
        assertState(DownloadToolbarButtonState.HIDDEN);

        // A later regular download starts a fresh show cycle despite the pending incognito
        // completion; cancelling or removing it also ends the cycle without auto-hide.
        HistogramWatcher secondRegularShow =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM, /* value= */ 1);
        onItemAdded(createInProgressItem("regular2"));
        secondRegularShow.assertExpected();
        onItemUpdated(createItem("regular2", OfflineItemState.CANCELLED));
        assertState(DownloadToolbarButtonState.HIDDEN);

        HistogramWatcher thirdRegularShow =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM, /* value= */ 1);
        onItemAdded(createInProgressItem("regular3"));
        thirdRegularShow.assertExpected();
        onItemRemoved("regular3");
        assertState(DownloadToolbarButtonState.HIDDEN);

        // Switching to incognito surfaces the lingering incognito completion once; round-tripping
        // through regular tabs while it lingers does not double-count.
        HistogramWatcher incognitoShow =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM, /* value= */ 1);
        setIncognitoSelected(true);
        assertLingering();
        setIncognitoSelected(false);
        assertState(DownloadToolbarButtonState.HIDDEN);
        setIncognitoSelected(true);
        assertLingering();
        incognitoShow.assertExpected();

        // Switching to regular while incognito lingers and letting the linger expire ends the
        // cycle, so the next regular download records Shown again.
        setIncognitoSelected(false);
        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS);
        HistogramWatcher postExpiryRegularShow =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM, /* value= */ 1);
        onItemAdded(createInProgressItem("regular4"));
        postExpiryRegularShow.assertExpected();
    }

    @Test
    public void testMetrics_backgroundIncognitoDownloadAfterExpiredLingerStartsFreshCycle() {
        onAllItemsRetrieved();
        OtrProfileId primary = OtrProfileId.getPrimaryOtrProfileId();

        // Show an incognito completion, then switch to regular and let its linger expire.
        setIncognitoSelected(true);
        HistogramWatcher firstShow =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM, /* value= */ 1);
        onItemAdded(createIncognitoItem("incog1", OfflineItemState.IN_PROGRESS, primary));
        onItemUpdated(createIncognitoItem("incog1", OfflineItemState.COMPLETE, primary));
        firstShow.assertExpected();

        setIncognitoSelected(false);
        assertState(DownloadToolbarButtonState.HIDDEN);
        advanceTimeMs(DownloadToolbarButtonController.AUTO_HIDE_DELAY_MS);

        // A new background incognito download arriving while on regular tabs must not suppress
        // recording Shown once the previous linger cycle has already expired.
        onItemAdded(createIncognitoItem("incog2", OfflineItemState.IN_PROGRESS, primary));
        assertState(DownloadToolbarButtonState.HIDDEN);

        HistogramWatcher secondShow =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadToolbarButtonMetrics.SHOWN_HISTOGRAM, /* value= */ 1);
        setIncognitoSelected(true);
        secondShow.assertExpected();
    }
}
