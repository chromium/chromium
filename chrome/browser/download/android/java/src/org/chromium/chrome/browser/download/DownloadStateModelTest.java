// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.TimeUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.download.items.OfflineContentAggregatorFactory;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.components.download.DownloadDangerType;
import org.chromium.components.offline_items_collection.ContentId;
import org.chromium.components.offline_items_collection.LegacyHelpers;
import org.chromium.components.offline_items_collection.OfflineContentProvider;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.offline_items_collection.OfflineItemState;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link DownloadStateModel}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DownloadStateModelTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public FakeTimeTestRule mFakeTime = new FakeTimeTestRule();

    @Mock private OfflineContentProvider mProvider;
    @Mock private DownloadStateModel.Observer mObserver;
    @Captor private ArgumentCaptor<Callback<List<OfflineItem>>> mGetAllItemsCallbackCaptor;

    private DownloadStateModel mModel;

    @Before
    public void setUp() {
        mModel = new DownloadStateModel(mProvider);
        verify(mProvider).addObserver(mModel);
        verify(mProvider).getAllItems(mGetAllItemsCallbackCaptor.capture());
        mModel.addObserver(mObserver);
    }

    private static ContentId id(String guid) {
        return LegacyHelpers.buildLegacyContentId(/* isOfflinePage= */ false, guid);
    }

    private static OfflineItem createItem(String guid, @OfflineItemState int state) {
        OfflineItem item = new OfflineItem();
        item.id = id(guid);
        item.state = state;
        return item;
    }

    /**
     * Creates an item that started {@code startedAgoMs} before now and has ended in {@code state}.
     */
    private static OfflineItem createEndedItem(
            String guid, @OfflineItemState int state, long startedAgoMs) {
        OfflineItem item = createItem(guid, state);
        long nowMs = TimeUtils.currentTimeMillis();
        item.creationTimeMs = nowMs - startedAgoMs;
        item.completionTimeMs = nowMs;
        return item;
    }

    /** Creates a completed item that started {@code startedAgoMs} before now. */
    private static OfflineItem createCompletedItem(String guid, long startedAgoMs) {
        return createEndedItem(guid, OfflineItemState.COMPLETE, startedAgoMs);
    }

    private static List<ContentId> ids(List<OfflineItem> items) {
        List<ContentId> ids = new ArrayList<>(items.size());
        for (OfflineItem item : items) {
            ids.add(item.id);
        }
        return ids;
    }

    private void onAllItemsRetrieved(OfflineItem... items) {
        mGetAllItemsCallbackCaptor.getValue().onResult(new ArrayList<>(List.of(items)));
    }

    private List<OfflineItem> activeItems() {
        return new ArrayList<>(mModel.getActiveItems());
    }

    /** Returns the recent ended items a regular window lists. */
    private List<OfflineItem> recentItems() {
        return mModel.getRecentEndedItems(/* isIncognitoSelected= */ false);
    }

    @Test
    public void testItemLifecycle_cachesLatestActiveDataAndReportsPrevious() {
        OfflineItem started = createItem("a", OfflineItemState.IN_PROGRESS);
        mModel.onItemsAdded(List.of(started));
        verify(mObserver).onItemChanged(started, null);
        assertEquals(List.of(started), activeItems());

        OfflineItem paused = createItem("a", OfflineItemState.PAUSED);
        mModel.onItemUpdated(paused, /* updateDelta= */ null);
        verify(mObserver).onItemChanged(paused, started);
        assertEquals("Updates replace the cached data", List.of(paused), activeItems());

        OfflineItem completed = createItem("a", OfflineItemState.COMPLETE);
        mModel.onItemUpdated(completed, /* updateDelta= */ null);
        verify(mObserver).onItemChanged(completed, paused);
        assertTrue("Terminal items leave the cache", activeItems().isEmpty());

        mModel.onItemRemoved(id("a"));
        verify(mObserver).onItemRemoved(id("a"), null);
    }

    @Test
    public void testActiveItemRemoved_reportsPrevious() {
        OfflineItem item = createItem("a", OfflineItemState.PENDING);
        mModel.onItemsAdded(List.of(item));

        mModel.onItemRemoved(id("a"));
        verify(mObserver).onItemRemoved(id("a"), item);
        assertTrue(activeItems().isEmpty());
    }

    @Test
    public void testUntrackableItems_areIgnored() {
        OfflineItem transientItem = createItem("transient", OfflineItemState.IN_PROGRESS);
        transientItem.isTransient = true;
        OfflineItem suggestedItem = createItem("suggested", OfflineItemState.IN_PROGRESS);
        suggestedItem.isSuggested = true;
        OfflineItem noIdItem = createItem("x", OfflineItemState.IN_PROGRESS);
        noIdItem.id = null;

        mModel.onItemsAdded(List.of(transientItem, suggestedItem, noIdItem));
        onAllItemsRetrieved(transientItem, suggestedItem, noIdItem);
        assertTrue(activeItems().isEmpty());
        verify(mObserver).onSnapshotLoaded();
        verifyNoMoreInteractions(mObserver);
    }

    @Test
    public void testSnapshot_seedsActiveItemsAsNewAndEndedOnesSilently() {
        OfflineItem active = createItem("active", OfflineItemState.IN_PROGRESS);
        OfflineItem done = createCompletedItem("done", /* startedAgoMs= */ 0);
        OfflineItem doneNoTime = createCompletedItem("doneNoTime", /* startedAgoMs= */ 1);
        doneNoTime.completionTimeMs = 0;
        // Advance so interrupted has a newer completionTimeMs than done while still starting
        // earlier, verifying getLastEndedTimeMs() ignores non-COMPLETE snapshot items.
        mFakeTime.advanceMillis(1);
        OfflineItem interrupted =
                createEndedItem("interrupted", OfflineItemState.INTERRUPTED, /* startedAgoMs= */ 3);
        onAllItemsRetrieved(
                done,
                active,
                doneNoTime,
                interrupted,
                createItem("cancelled", OfflineItemState.CANCELLED));
        assertEquals(List.of(active), activeItems());
        assertEquals(List.of(done, doneNoTime, interrupted), recentItems());
        assertEquals(done.completionTimeMs, mModel.getLastEndedTimeMs(false));
        assertEquals(0, mModel.getLastUnactionedCompletionTimeMs(false));
        verify(mObserver).onItemChanged(active, null);
        verify(mObserver).onSnapshotLoaded();
        verifyNoMoreInteractions(mObserver);
    }

    @Test
    public void testSnapshot_doesNotResurrectItemsReportedBeforeIt() {
        // Callbacks that arrive before the (older) snapshot are fresher and win.
        mModel.onItemUpdated(
                createCompletedItem("completed", /* startedAgoMs= */ 0), /* updateDelta= */ null);
        mModel.onItemRemoved(id("removed"));
        onAllItemsRetrieved(
                createItem("completed", OfflineItemState.IN_PROGRESS),
                createItem("removed", OfflineItemState.IN_PROGRESS));
        assertTrue(activeItems().isEmpty());
        assertEquals(List.of(id("completed")), ids(recentItems()));
    }

    @Test
    public void testRemoveObserver_stopsCallbacks() {
        mModel.removeObserver(mObserver);
        mModel.onItemsAdded(List.of(createItem("a", OfflineItemState.IN_PROGRESS)));
        mModel.onItemRemoved(id("a"));
        onAllItemsRetrieved(createItem("b", OfflineItemState.IN_PROGRESS));
        verifyNoInteractions(mObserver);
    }

    @Test
    public void testDestroy_unregistersAndCancelsPendingSnapshot() {
        mModel.onItemsAdded(List.of(createItem("a", OfflineItemState.IN_PROGRESS)));
        mModel.onItemUpdated(
                createCompletedItem("b", /* startedAgoMs= */ 0), /* updateDelta= */ null);
        mModel.destroy();
        verify(mProvider).removeObserver(mModel);
        assertTrue(activeItems().isEmpty());
        assertTrue(recentItems().isEmpty());

        // The snapshot request is still outstanding; its late result must be dropped.
        onAllItemsRetrieved(
                createItem("c", OfflineItemState.IN_PROGRESS),
                createCompletedItem("d", /* startedAgoMs= */ 0));
        assertTrue(activeItems().isEmpty());
        assertTrue(recentItems().isEmpty());
    }

    @Test
    public void testRecentEndedItems_withinWindowMostRecentFirst() {
        onAllItemsRetrieved(
                createCompletedItem("older", TimeUnit.HOURS.toMillis(3)),
                createCompletedItem("newest", TimeUnit.MINUTES.toMillis(5)),
                createCompletedItem("tooOld", DownloadStateModel.RECENT_WINDOW_MS + 1),
                createCompletedItem("middle", TimeUnit.HOURS.toMillis(1)));
        assertEquals(List.of(id("newest"), id("middle"), id("older")), ids(recentItems()));

        // Items age out of the recent list as time passes, and linger timestamps expire too.
        mFakeTime.advanceMillis(DownloadStateModel.RECENT_WINDOW_MS - TimeUnit.HOURS.toMillis(2));
        assertEquals(List.of(id("newest"), id("middle")), ids(recentItems()));
        mFakeTime.advanceMillis(TimeUnit.HOURS.toMillis(2));
        assertTrue(recentItems().isEmpty());
        assertEquals(0, mModel.getLastEndedTimeMs(false));
    }

    @Test
    public void testRecentEndedItems_cappedToNewest() {
        int extra = 3;
        OfflineItem[] items = new OfflineItem[DownloadStateModel.MAX_RECENT_ITEMS + extra];
        for (int i = 0; i < items.length; i++) {
            // Item 0 is the oldest, so it and the next few are the ones dropped.
            items[i] = createCompletedItem("item" + i, TimeUnit.MINUTES.toMillis(items.length - i));
        }
        onAllItemsRetrieved(items);

        List<ContentId> recent = ids(recentItems());
        assertEquals(DownloadStateModel.MAX_RECENT_ITEMS, recent.size());
        assertEquals(id("item" + (items.length - 1)), recent.get(0));
        assertEquals(id("item" + extra), recent.get(recent.size() - 1));
    }

    @Test
    public void testRecentEndedItems_followSessionChanges() {
        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("b", OfflineItemState.IN_PROGRESS),
                        createItem("c", OfflineItemState.IN_PROGRESS)));
        // Completed and interrupted downloads are listed; failed (and cancelled) ones aren't.
        mModel.onItemUpdated(
                createCompletedItem("a", /* startedAgoMs= */ 0), /* updateDelta= */ null);
        mModel.onItemUpdated(
                createEndedItem("b", OfflineItemState.INTERRUPTED, /* startedAgoMs= */ 1),
                /* updateDelta= */ null);
        mModel.onItemUpdated(createItem("c", OfflineItemState.FAILED), /* updateDelta= */ null);
        assertEquals(List.of(id("a"), id("b")), ids(recentItems()));

        // An interrupted download later cancelled, e.g. from the Downloads page, leaves the list.
        mModel.onItemUpdated(createItem("b", OfflineItemState.CANCELLED), /* updateDelta= */ null);
        assertEquals(List.of(id("a")), ids(recentItems()));

        // Later updates replace the data, e.g. after a rename.
        OfflineItem renamed = createCompletedItem("a", /* startedAgoMs= */ 0);
        renamed.title = "renamed";
        mModel.onItemUpdated(renamed, /* updateDelta= */ null);
        assertEquals("renamed", recentItems().get(0).title);

        // A completion that becomes active again (e.g. re-downloaded) leaves the list until it
        // completes again; a removed one leaves it for good.
        mModel.onItemUpdated(
                createItem("a", OfflineItemState.IN_PROGRESS), /* updateDelta= */ null);
        assertTrue(recentItems().isEmpty());
        mModel.onItemUpdated(
                createCompletedItem("a", /* startedAgoMs= */ 0), /* updateDelta= */ null);
        mModel.onItemRemoved(id("a"));
        assertTrue(recentItems().isEmpty());
    }

    @Test
    public void testRecentEndedItems_cappedPerWindow() {
        // Many newer incognito downloads must not crowd a regular window's own out of its list.
        OfflineItem[] items = new OfflineItem[DownloadStateModel.MAX_RECENT_ITEMS + 1];
        items[0] = createCompletedItem("regular", TimeUnit.HOURS.toMillis(1));
        for (int i = 1; i < items.length; i++) {
            items[i] = createCompletedItem("incognito" + i, TimeUnit.MINUTES.toMillis(i));
            items[i].isOffTheRecord = true;
            items[i].otrProfileId = OtrProfileId.serialize(OtrProfileId.getPrimaryOtrProfileId());
        }
        onAllItemsRetrieved(items);

        assertEquals(List.of(id("regular")), ids(recentItems()));
        List<ContentId> incognitoWindow =
                ids(mModel.getRecentEndedItems(/* isIncognitoSelected= */ true));
        assertEquals(DownloadStateModel.MAX_RECENT_ITEMS, incognitoWindow.size());
        assertFalse(incognitoWindow.contains(id("regular")));
    }

    @Test
    public void testIsVisibleInWindow() {
        OfflineItem regular = createItem("regular", OfflineItemState.IN_PROGRESS);
        OfflineItem incognito = createItem("incognito", OfflineItemState.IN_PROGRESS);
        incognito.isOffTheRecord = true;
        incognito.otrProfileId = OtrProfileId.serialize(OtrProfileId.getPrimaryOtrProfileId());
        OfflineItem customTab = createItem("cct", OfflineItemState.IN_PROGRESS);
        customTab.isOffTheRecord = true;
        customTab.otrProfileId = OtrProfileId.serialize(new OtrProfileId("CCT:Incognito-1"));
        OfflineItem unknownProfile = createItem("unknown", OfflineItemState.IN_PROGRESS);
        unknownProfile.isOffTheRecord = true;

        // Regular downloads show everywhere; incognito ones only with incognito tabs, and only
        // from the primary off-the-record profile those tabs use.
        assertTrue(DownloadStateModel.isVisibleInWindow(regular, /* isIncognitoSelected= */ false));
        assertTrue(DownloadStateModel.isVisibleInWindow(regular, /* isIncognitoSelected= */ true));
        assertFalse(
                DownloadStateModel.isVisibleInWindow(incognito, /* isIncognitoSelected= */ false));
        assertTrue(
                DownloadStateModel.isVisibleInWindow(incognito, /* isIncognitoSelected= */ true));
        assertFalse(
                DownloadStateModel.isVisibleInWindow(customTab, /* isIncognitoSelected= */ true));
        assertFalse(
                DownloadStateModel.isVisibleInWindow(
                        unknownProfile, /* isIncognitoSelected= */ true));
    }

    @Test
    public void testMarkAllCompletionsActioned_respectsWindowProfileAndNotifiesObservers() {
        onAllItemsRetrieved();
        OtrProfileId primary = OtrProfileId.getPrimaryOtrProfileId();

        OfflineItem regActive = createItem("reg", OfflineItemState.IN_PROGRESS);
        OfflineItem incogActive = createItem("incog", OfflineItemState.IN_PROGRESS);
        incogActive.isOffTheRecord = true;
        incogActive.otrProfileId = OtrProfileId.serialize(primary);
        mModel.onItemsAdded(List.of(regActive, incogActive));

        OfflineItem regDone = createCompletedItem("reg", /* startedAgoMs= */ 0);
        mModel.onItemUpdated(regDone, /* updateDelta= */ null);
        mFakeTime.advanceMillis(1000);
        OfflineItem incogDone = createCompletedItem("incog", /* startedAgoMs= */ 0);
        incogDone.isOffTheRecord = true;
        incogDone.otrProfileId = OtrProfileId.serialize(primary);
        mModel.onItemUpdated(incogDone, /* updateDelta= */ null);

        assertEquals(regDone.completionTimeMs, mModel.getLastUnactionedCompletionTimeMs(false));
        assertEquals(incogDone.completionTimeMs, mModel.getLastUnactionedCompletionTimeMs(true));

        // Actioning in a regular window clears only regular completions; incognito stays pending.
        clearInvocations(mObserver);
        mModel.markAllCompletionsActioned(/* isIncognitoSelected= */ false);
        assertEquals(0, mModel.getLastUnactionedCompletionTimeMs(false));
        assertEquals(incogDone.completionTimeMs, mModel.getLastUnactionedCompletionTimeMs(true));
        verify(mObserver).onCompletionsActioned();

        // Actioning again with nothing visible left is a no-op and does not notify observers.
        mModel.markAllCompletionsActioned(/* isIncognitoSelected= */ false);
        verifyNoMoreInteractions(mObserver);

        mModel.markAllCompletionsActioned(/* isIncognitoSelected= */ true);
        assertEquals(0, mModel.getLastUnactionedCompletionTimeMs(true));
        verify(mObserver, times(2)).onCompletionsActioned();
    }

    @Test
    public void testIsCompletionUnactioned_andPerIdMarkActioned() {
        onAllItemsRetrieved(createCompletedItem("snapshot", /* startedAgoMs= */ 0));
        assertFalse(mModel.isCompletionUnactioned(id("snapshot")));
        assertFalse(mModel.isCompletionUnactioned(id("missing")));

        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("b", OfflineItemState.IN_PROGRESS)));
        mModel.onItemUpdated(
                createCompletedItem("a", /* startedAgoMs= */ 0), /* updateDelta= */ null);
        mModel.onItemUpdated(
                createCompletedItem("b", /* startedAgoMs= */ 0), /* updateDelta= */ null);
        assertTrue(mModel.isCompletionUnactioned(id("a")));
        assertTrue(mModel.isCompletionUnactioned(id("b")));

        // Single-id action clears only that id and notifies observers once.
        clearInvocations(mObserver);
        mModel.markCompletionActioned(id("a"));
        assertFalse(mModel.isCompletionUnactioned(id("a")));
        assertTrue(mModel.isCompletionUnactioned(id("b")));
        verify(mObserver).onCompletionsActioned();

        // Re-actioning an already-actioned id is a no-op.
        mModel.markCompletionActioned(id("a"));
        verifyNoMoreInteractions(mObserver);

        // Unactioned status expires after RECENT_WINDOW_MS.
        mFakeTime.advanceMillis(DownloadStateModel.RECENT_WINDOW_MS);
        assertFalse(mModel.isCompletionUnactioned(id("b")));
    }

    @Test
    public void testLingerTracking_excludesOldOrZeroCreationTime() {
        // Snapshot item created >24h ago with a recent completion time is excluded from both the
        // tray's recent list and linger tracking.
        OfflineItem oldSnapshot =
                createCompletedItem("oldSnapshot", DownloadStateModel.RECENT_WINDOW_MS + 1);
        onAllItemsRetrieved(oldSnapshot);
        assertTrue(recentItems().isEmpty());
        assertEquals(0, mModel.getLastEndedTimeMs(false));

        // An in-session completion or interruption started >24h ago neither enters the tray list
        // nor lingers or records an unactioned completion.
        mModel.onItemsAdded(List.of(createItem("oldActive", OfflineItemState.IN_PROGRESS)));
        OfflineItem oldDone =
                createCompletedItem("oldActive", DownloadStateModel.RECENT_WINDOW_MS + 1);
        mModel.onItemUpdated(oldDone, /* updateDelta= */ null);
        assertTrue(recentItems().isEmpty());
        assertEquals(0, mModel.getLastEndedTimeMs(false));
        assertEquals(0, mModel.getLastUnactionedCompletionTimeMs(false));

        mModel.onItemsAdded(List.of(createItem("oldInterrupted", OfflineItemState.IN_PROGRESS)));
        OfflineItem oldInterrupted =
                createEndedItem(
                        "oldInterrupted",
                        OfflineItemState.INTERRUPTED,
                        DownloadStateModel.RECENT_WINDOW_MS + 1);
        mModel.onItemUpdated(oldInterrupted, /* updateDelta= */ null);
        assertTrue(recentItems().isEmpty());
        assertEquals(0, mModel.getLastEndedTimeMs(false));

        // A missing creation time (0) is also excluded, matching desktop's DownloadUIModelIsRecent.
        mModel.onItemsAdded(List.of(createItem("noCreationTime", OfflineItemState.IN_PROGRESS)));
        OfflineItem zeroCreation = createItem("noCreationTime", OfflineItemState.COMPLETE);
        zeroCreation.completionTimeMs = TimeUtils.currentTimeMillis();
        mModel.onItemUpdated(zeroCreation, /* updateDelta= */ null);
        assertTrue(recentItems().isEmpty());
        assertEquals(0, mModel.getLastEndedTimeMs(false));
        assertEquals(0, mModel.getLastUnactionedCompletionTimeMs(false));
    }

    @Test
    public void testLingerTracking_expiresWithCreationTimeCutoff() {
        onAllItemsRetrieved();
        long oneHourMs = TimeUnit.HOURS.toMillis(1);
        mModel.onItemsAdded(List.of(createItem("fresh", OfflineItemState.IN_PROGRESS)));
        OfflineItem freshDone = createCompletedItem("fresh", /* startedAgoMs= */ oneHourMs);
        mModel.onItemUpdated(freshDone, /* updateDelta= */ null);

        // At exactly 24h from creation, the item is still in both the tray list and linger state.
        mFakeTime.advanceMillis(DownloadStateModel.RECENT_WINDOW_MS - oneHourMs);
        assertEquals(List.of(id("fresh")), ids(recentItems()));
        assertEquals(freshDone.completionTimeMs, mModel.getLastEndedTimeMs(false));
        assertEquals(freshDone.completionTimeMs, mModel.getLastUnactionedCompletionTimeMs(false));

        // 1ms past 24h from creation (even while still within 24h of completion), both tray and
        // linger/unactioned state drop the item together.
        mFakeTime.advanceMillis(1);
        assertEquals(0, mModel.getLastEndedTimeMs(false));
        assertEquals(0, mModel.getLastUnactionedCompletionTimeMs(false));
        assertTrue(recentItems().isEmpty());

        // Calling markAllCompletionsActioned() on a newly expired item before any getter must
        // prune silently without notifying observers.
        mModel.onItemsAdded(List.of(createItem("fresh2", OfflineItemState.IN_PROGRESS)));
        OfflineItem fresh2Done = createCompletedItem("fresh2", DownloadStateModel.RECENT_WINDOW_MS);
        mModel.onItemUpdated(fresh2Done, /* updateDelta= */ null);
        mFakeTime.advanceMillis(1);
        clearInvocations(mObserver);
        mModel.markAllCompletionsActioned(/* isIncognitoSelected= */ false);
        verifyNoInteractions(mObserver);
    }

    @Test
    public void testGetInstance_returnsSharedInstanceAndResetsForTesting() {
        OfflineContentProvider provider = mock(OfflineContentProvider.class);
        OfflineContentAggregatorFactory.setOfflineContentProviderForTests(provider);
        DownloadStateModel.setInstanceForTesting(null);

        DownloadStateModel first = DownloadStateModel.getInstance();
        assertSame(first, DownloadStateModel.getInstance());

        // Resetting clears the cached singleton so the next call creates a fresh instance;
        // destroying it directly also clears sInstance without double-destroying on teardown.
        DownloadStateModel.setInstanceForTesting(null);
        DownloadStateModel second = DownloadStateModel.getInstance();
        assertNotSame(first, second);
        second.destroy();
    }

    @Test
    public void testDangerousItems_excludedFromSnapshot() {
        OfflineItem snapDangerousActive = createItem("snapActive", OfflineItemState.IN_PROGRESS);
        snapDangerousActive.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        OfflineItem snapDangerousDone = createCompletedItem("snapDone", /* startedAgoMs= */ 0);
        snapDangerousDone.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        OfflineItem snapDangerousInterrupted =
                createEndedItem(
                        "snapInterrupted", OfflineItemState.INTERRUPTED, /* startedAgoMs= */ 0);
        snapDangerousInterrupted.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        onAllItemsRetrieved(snapDangerousActive, snapDangerousDone, snapDangerousInterrupted);
        assertTrue(activeItems().isEmpty());
        assertTrue(recentItems().isEmpty());
        assertEquals(0, mModel.getLastEndedTimeMs(false));
        assertEquals(0, mModel.getLastUnactionedCompletionTimeMs(false));
        verify(mObserver).onSnapshotLoaded();
        verifyNoMoreInteractions(mObserver);
    }

    @Test
    public void testItemFlaggedDangerous_leavesActiveAndRecent() {
        onAllItemsRetrieved();
        // An active item flagged dangerous mid-download leaves activeItems() and reports previous.
        OfflineItem started = createItem("a", OfflineItemState.IN_PROGRESS);
        mModel.onItemsAdded(List.of(started));
        OfflineItem flagged = createItem("a", OfflineItemState.IN_PROGRESS);
        flagged.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        mModel.onItemUpdated(flagged, /* updateDelta= */ null);
        assertTrue(activeItems().isEmpty());
        verify(mObserver).onItemChanged(flagged, started);

        // A completed item later flagged dangerous leaves recentItems() and linger tracking.
        mModel.onItemsAdded(List.of(createItem("b", OfflineItemState.IN_PROGRESS)));
        mModel.onItemUpdated(
                createCompletedItem("b", /* startedAgoMs= */ 0), /* updateDelta= */ null);
        assertEquals(List.of(id("b")), ids(recentItems()));
        OfflineItem dangerousDone = createCompletedItem("b", /* startedAgoMs= */ 0);
        dangerousDone.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        mModel.onItemUpdated(dangerousDone, /* updateDelta= */ null);
        assertTrue(recentItems().isEmpty());
        assertEquals(0, mModel.getLastEndedTimeMs(false));
        assertEquals(0, mModel.getLastUnactionedCompletionTimeMs(false));
    }

    @Test
    public void testValidatedDangerousItem_reentersActiveAndLingers() {
        onAllItemsRetrieved();
        mModel.onItemsAdded(List.of(createItem("a", OfflineItemState.IN_PROGRESS)));
        OfflineItem flagged = createItem("a", OfflineItemState.IN_PROGRESS);
        flagged.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        mModel.onItemUpdated(flagged, /* updateDelta= */ null);
        assertTrue(activeItems().isEmpty());

        // Validating a dangerous download re-enters active, then completes into recent and linger.
        OfflineItem validatedActive = createItem("a", OfflineItemState.IN_PROGRESS);
        validatedActive.dangerType = DownloadDangerType.USER_VALIDATED;
        mModel.onItemUpdated(validatedActive, /* updateDelta= */ null);
        assertEquals(List.of(validatedActive), activeItems());
        OfflineItem validatedDone = createCompletedItem("a", /* startedAgoMs= */ 0);
        validatedDone.dangerType = DownloadDangerType.USER_VALIDATED;
        mModel.onItemUpdated(validatedDone, /* updateDelta= */ null);
        assertTrue(activeItems().isEmpty());
        assertEquals(List.of(id("a")), ids(recentItems()));
        assertEquals(validatedDone.completionTimeMs, mModel.getLastEndedTimeMs(false));
        assertEquals(
                validatedDone.completionTimeMs, mModel.getLastUnactionedCompletionTimeMs(false));
    }

    @Test
    public void testExternallyRemovedItems_excludedFromSnapshotAndRecent() {
        OfflineItem snapRemoved = createCompletedItem("snapRemoved", /* startedAgoMs= */ 0);
        snapRemoved.externallyRemoved = true;
        onAllItemsRetrieved(snapRemoved);
        assertTrue(recentItems().isEmpty());
        assertEquals(0, mModel.getLastEndedTimeMs(false));
        assertEquals(0, mModel.getLastUnactionedCompletionTimeMs(false));

        // A completed item later marked externally removed leaves recentItems() and linger state.
        mModel.onItemsAdded(List.of(createItem("a", OfflineItemState.IN_PROGRESS)));
        mModel.onItemUpdated(
                createCompletedItem("a", /* startedAgoMs= */ 0), /* updateDelta= */ null);
        assertEquals(List.of(id("a")), ids(recentItems()));
        assertTrue(mModel.isCompletionUnactioned(id("a")));

        OfflineItem removed = createCompletedItem("a", /* startedAgoMs= */ 0);
        removed.externallyRemoved = true;
        mModel.onItemUpdated(removed, /* updateDelta= */ null);
        assertTrue(recentItems().isEmpty());
        assertEquals(0, mModel.getLastEndedTimeMs(false));
        assertEquals(0, mModel.getLastUnactionedCompletionTimeMs(false));
        assertFalse(mModel.isCompletionUnactioned(id("a")));
    }

    @Test
    public void testDownloadActions_forwardToProvider() {
        ContentId itemId = id("a");
        mModel.pauseDownload(itemId);
        mModel.resumeDownload(itemId);
        mModel.cancelDownload(itemId);

        verify(mProvider).pauseDownload(itemId);
        verify(mProvider).resumeDownload(itemId);
        verify(mProvider).cancelDownload(itemId);
    }
}
