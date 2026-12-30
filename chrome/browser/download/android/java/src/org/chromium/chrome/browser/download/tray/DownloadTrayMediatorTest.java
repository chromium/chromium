// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.tray;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.nullable;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.view.View;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.Callback;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.TimeUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.download.DownloadStateModel;
import org.chromium.chrome.browser.download.R;
import org.chromium.chrome.browser.download.tray.DownloadTrayItemProperties.ActionButton;
import org.chromium.chrome.browser.download.tray.DownloadTrayMetrics.Action;
import org.chromium.chrome.browser.download.tray.DownloadTrayMetrics.CompletionPopupNotShownReason;
import org.chromium.chrome.browser.download.tray.DownloadTrayMetrics.Surface;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.components.download.DownloadDangerType;
import org.chromium.components.offline_items_collection.ContentId;
import org.chromium.components.offline_items_collection.LegacyHelpers;
import org.chromium.components.offline_items_collection.OfflineContentProvider;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.offline_items_collection.OfflineItemState;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link DownloadTrayMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DownloadTrayMediatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public FakeTimeTestRule mFakeTime = new FakeTimeTestRule();

    @Mock private OfflineContentProvider mProvider;
    @Mock private DownloadTrayMediator.PopupController mPopupController;
    @Mock private DownloadTrayDelegate mDelegate;
    @Captor private ArgumentCaptor<Callback<List<OfflineItem>>> mGetAllItemsCallbackCaptor;
    @Captor private ArgumentCaptor<ModelList> mRowsCaptor;

    private Activity mActivity;
    private View mAnchor;
    private DownloadStateModel mModel;
    private DownloadTrayMediator mMediator;
    private boolean mIsWindowFocused = true;
    private boolean mIsWindowBFocused;
    private boolean mIsIncognitoSelected;
    private View mCurrentAnchor;

    private int mItemCount;

    @Before
    public void setUp() {
        // A real, attached view so isShown() behaves as in production.
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mAnchor = new View(mActivity);
        mActivity.setContentView(mAnchor);
        mCurrentAnchor = mAnchor;
        doReturn(true).when(mPopupController).showCompletions(any(), any(), anyBoolean());
        // Like the real popup, the full tray replaces (and so dismisses) a showing completion
        // popup.
        doAnswer(
                        invocation -> {
                            mMediator.onDismissed();
                            return true;
                        })
                .when(mPopupController)
                .showFullTray(any(), any(), anyBoolean(), anyBoolean());
        mModel = new DownloadStateModel(mProvider);
        verify(mProvider).getAllItems(mGetAllItemsCallbackCaptor.capture());
        mMediator =
                new DownloadTrayMediator(
                        mActivity,
                        mModel,
                        () -> mCurrentAnchor,
                        () -> mIsWindowFocused,
                        () -> mIsIncognitoSelected,
                        mDelegate,
                        mPopupController);
    }

    private static ContentId id(String guid) {
        return LegacyHelpers.buildLegacyContentId(/* isOfflinePage= */ false, guid);
    }

    private OfflineItem createItem(String guid, @OfflineItemState int state) {
        OfflineItem item = new OfflineItem();
        item.id = id(guid);
        item.title = guid + ".pdf";
        item.state = state;
        item.totalSizeBytes = 4_300_000;
        // Started now, each later than the one before, so the list order is defined.
        item.creationTimeMs = TimeUtils.currentTimeMillis() + mItemCount++;
        return item;
    }

    private OfflineItem createIncognitoItem(
            String guid, @OfflineItemState int state, OtrProfileId profileId) {
        OfflineItem item = createItem(guid, state);
        item.isOffTheRecord = true;
        item.otrProfileId = OtrProfileId.serialize(profileId);
        return item;
    }

    /** Reports {@code guid} in progress, then in {@code endState}; returns the final item. */
    private OfflineItem runToState(String guid, @OfflineItemState int endState) {
        mModel.onItemsAdded(List.of(createItem(guid, OfflineItemState.IN_PROGRESS)));
        OfflineItem ended = createItem(guid, endState);
        mModel.onItemUpdated(ended, /* updateDelta= */ null);
        return ended;
    }

    /** Reports {@code guid} started {@code hoursAgo} hours ago completing now. */
    private void addCompletionStartedHoursAgo(String guid, int hoursAgo) {
        OfflineItem item = createItem(guid, OfflineItemState.IN_PROGRESS);
        item.creationTimeMs = TimeUtils.currentTimeMillis() - TimeUnit.HOURS.toMillis(hoursAgo);
        mModel.onItemsAdded(List.of(item));
        OfflineItem completed = item.clone();
        completed.state = OfflineItemState.COMPLETE;
        mModel.onItemUpdated(completed, /* updateDelta= */ null);
    }

    /** Simulates the popup closing, e.g. auto-dismissing, and the min interval passing. */
    private void dismissAndWait() {
        mMediator.onDismissed();
        mFakeTime.advanceMillis(DownloadTrayMediator.MIN_SHOW_INTERVAL_MS);
    }

    /** Returns the rows of the most recently shown popup. */
    private ModelList captureShownRows() {
        verify(mPopupController, atLeastOnce())
                .showCompletions(eq(mAnchor), mRowsCaptor.capture(), anyBoolean());
        return mRowsCaptor.getValue();
    }

    private PropertyModel captureShownRow() {
        ModelList rows = captureShownRows();
        assertEquals(1, rows.size());
        return rows.get(0).model;
    }

    /** Returns the rows of the most recently shown full tray. */
    private ModelList captureFullTrayRows() {
        verify(mPopupController, atLeastOnce())
                .showFullTray(eq(mAnchor), mRowsCaptor.capture(), anyBoolean(), anyBoolean());
        return mRowsCaptor.getValue();
    }

    private static List<CharSequence> titles(ModelList rows) {
        List<CharSequence> titles = new ArrayList<>();
        for (ListItem row : rows) {
            titles.add(row.model.get(DownloadTrayItemProperties.TITLE));
        }
        return titles;
    }

    private static void assertButton(
            ActionButton button, int iconRes, int labelRes, int titledLabelRes) {
        assertNotNull(button);
        assertEquals(iconRes, button.mIconRes);
        assertEquals(labelRes, button.mDescriptionRes);
        assertEquals(titledLabelRes, button.mTitledDescriptionRes);
    }

    @Test
    public void testCompletion_showsRow() {
        runToState("report", OfflineItemState.COMPLETE);

        PropertyModel row = captureShownRow();
        assertEquals(R.drawable.ic_drive_file_24dp, row.get(DownloadTrayItemProperties.ICON));
        assertEquals("report.pdf", row.get(DownloadTrayItemProperties.TITLE));
        assertEquals("4.30 MB • Done", row.get(DownloadTrayItemProperties.DESCRIPTION));
    }

    @Test
    public void testNoPopup_unlessFocusedWindowSawItCompleteSafely() {
        // Unsuccessful ends.
        runToState("cancelled", OfflineItemState.CANCELLED);
        runToState("failed", OfflineItemState.FAILED);
        runToState("interrupted", OfflineItemState.INTERRUPTED);
        // Completions the model never saw in progress, e.g. from the initial snapshot.
        mGetAllItemsCallbackCaptor
                .getValue()
                .onResult(new ArrayList<>(List.of(createItem("old", OfflineItemState.COMPLETE))));
        mModel.onItemUpdated(
                createItem("unseen", OfflineItemState.COMPLETE), /* updateDelta= */ null);
        // Dangerous downloads, which have their own warning UI.
        mModel.onItemsAdded(List.of(createItem("dangerous", OfflineItemState.IN_PROGRESS)));
        OfflineItem dangerous = createItem("dangerous", OfflineItemState.COMPLETE);
        dangerous.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        mModel.onItemUpdated(dangerous, /* updateDelta= */ null);
        // Unfocused window, missing anchor, hidden anchor.
        mIsWindowFocused = false;
        runToState("unfocused", OfflineItemState.COMPLETE);
        mIsWindowFocused = true;
        mCurrentAnchor = null;
        runToState("no-anchor", OfflineItemState.COMPLETE);
        mCurrentAnchor = mAnchor;
        mAnchor.setVisibility(View.GONE);
        runToState("hidden-anchor", OfflineItemState.COMPLETE);

        verify(mPopupController, never()).showCompletions(any(), any(), anyBoolean());
    }

    @Test
    public void testCompletionWhileOthersDownloading_waitsUntilAllDoneThenListsBoth() {
        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("b", OfflineItemState.IN_PROGRESS)));
        mModel.onItemUpdated(createItem("a", OfflineItemState.COMPLETE), /* updateDelta= */ null);
        verify(mPopupController, never()).showCompletions(any(), any(), anyBoolean());

        // Most recently started first, as on desktop.
        mModel.onItemUpdated(createItem("b", OfflineItemState.COMPLETE), /* updateDelta= */ null);
        assertEquals(List.of("b.pdf", "a.pdf"), titles(captureShownRows()));
    }

    @Test
    public void testPausedPendingOrDangerousDownloads_doNotDelayPopup() {
        // As on desktop, paused downloads, pending ones (waiting to auto-resume) and dangerous ones
        // awaiting a decision don't block.
        OfflineItem dangerous = createItem("dangerous", OfflineItemState.IN_PROGRESS);
        dangerous.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("paused", OfflineItemState.PAUSED),
                        createItem("pending", OfflineItemState.PENDING),
                        dangerous));
        mModel.onItemUpdated(createItem("a", OfflineItemState.COMPLETE), /* updateDelta= */ null);
        assertEquals("a.pdf", captureShownRow().get(DownloadTrayItemProperties.TITLE));
    }

    @Test
    public void testLastActiveDownloadPausedThenFlaggedDangerous_showsWaitingCompletion() {
        // "a" completes while "b" runs.
        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("b", OfflineItemState.IN_PROGRESS)));
        mModel.onItemUpdated(createItem("a", OfflineItemState.COMPLETE), /* updateDelta= */ null);

        // As on desktop, pausing "b" doesn't end it, so "a" keeps waiting.
        mModel.onItemUpdated(createItem("b", OfflineItemState.PAUSED), /* updateDelta= */ null);
        verify(mPopupController, never()).showCompletions(any(), any(), anyBoolean());

        // Once resumed, "b" being flagged as dangerous ends it, as on desktop.
        mModel.onItemUpdated(
                createItem("b", OfflineItemState.IN_PROGRESS), /* updateDelta= */ null);
        OfflineItem dangerous = createItem("b", OfflineItemState.IN_PROGRESS);
        dangerous.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        mModel.onItemUpdated(dangerous, /* updateDelta= */ null);
        assertEquals("a.pdf", captureShownRow().get(DownloadTrayItemProperties.TITLE));
    }

    @Test
    public void testValidatedDangerousDownload_showsCompletionPopup() {
        mModel.onItemsAdded(List.of(createItem("a", OfflineItemState.IN_PROGRESS)));
        OfflineItem dangerous = createItem("a", OfflineItemState.IN_PROGRESS);
        dangerous.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        mModel.onItemUpdated(dangerous, /* updateDelta= */ null);
        verify(mPopupController, never()).showCompletions(any(), any(), anyBoolean());

        // Mirrors DownloadItemImpl::ValidateDangerousDownload(): USER_VALIDATED while IN_PROGRESS,
        // then COMPLETE.
        OfflineItem validatedActive = createItem("a", OfflineItemState.IN_PROGRESS);
        validatedActive.dangerType = DownloadDangerType.USER_VALIDATED;
        mModel.onItemUpdated(validatedActive, /* updateDelta= */ null);
        OfflineItem validatedDone = createItem("a", OfflineItemState.COMPLETE);
        validatedDone.dangerType = DownloadDangerType.USER_VALIDATED;
        mModel.onItemUpdated(validatedDone, /* updateDelta= */ null);
        assertEquals("a.pdf", captureShownRow().get(DownloadTrayItemProperties.TITLE));
    }

    @Test
    public void testLastActiveDownloadFailingOrRemoved_showsWaitingCompletions() {
        // "a" completes while "b" runs; "b" then fails.
        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("b", OfflineItemState.IN_PROGRESS)));
        mModel.onItemUpdated(createItem("a", OfflineItemState.COMPLETE), /* updateDelta= */ null);
        mModel.onItemUpdated(createItem("b", OfflineItemState.FAILED), /* updateDelta= */ null);
        assertEquals("a.pdf", captureShownRow().get(DownloadTrayItemProperties.TITLE));

        // "c" completes while "d" runs; "d" is then removed, e.g. cancelled. "a", not acted on, is
        // listed again, as on desktop.
        dismissAndWait();
        mModel.onItemsAdded(
                List.of(
                        createItem("c", OfflineItemState.IN_PROGRESS),
                        createItem("d", OfflineItemState.IN_PROGRESS)));
        mModel.onItemUpdated(createItem("c", OfflineItemState.COMPLETE), /* updateDelta= */ null);
        mModel.onItemRemoved(id("d"));
        assertEquals(List.of("c.pdf", "a.pdf"), titles(captureShownRows()));
    }

    @Test
    public void testIncognitoDownloads_onlyShownWhileIncognitoTabsAreShown() {
        OtrProfileId primary = OtrProfileId.getPrimaryOtrProfileId();
        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("b", OfflineItemState.IN_PROGRESS),
                        createIncognitoItem("c", OfflineItemState.IN_PROGRESS, primary),
                        createIncognitoItem("d", OfflineItemState.IN_PROGRESS, primary)));

        // Showing regular tabs, an incognito download is neither listed with a waiting regular one
        // nor holds it back.
        mModel.onItemUpdated(createItem("a", OfflineItemState.COMPLETE), /* updateDelta= */ null);
        mModel.onItemUpdated(
                createIncognitoItem("c", OfflineItemState.COMPLETE, primary),
                /* updateDelta= */ null);
        mModel.onItemUpdated(createItem("b", OfflineItemState.FAILED), /* updateDelta= */ null);
        assertEquals("a.pdf", captureShownRow().get(DownloadTrayItemProperties.TITLE));
        verify(mPopupController).showCompletions(eq(mAnchor), any(), eq(false));

        // Showing incognito tabs, downloads from their profile and regular ones show (as desktop's
        // incognito bubble), and other incognito profiles' (e.g. incognito Custom Tabs') don't hold
        // them back.
        dismissAndWait();
        mIsIncognitoSelected = true;
        mModel.onItemsAdded(
                List.of(
                        createIncognitoItem(
                                "cct",
                                OfflineItemState.IN_PROGRESS,
                                new OtrProfileId("CCT:Incognito-1"))));
        mModel.onItemUpdated(
                createIncognitoItem("d", OfflineItemState.COMPLETE, primary),
                /* updateDelta= */ null);
        assertEquals(List.of("d.pdf", "c.pdf", "a.pdf"), titles(captureShownRows()));
        verify(mPopupController).showCompletions(eq(mAnchor), any(), eq(true));
    }

    @Test
    public void testSwitchingToRegularTabsBeforeShowing_dropsIncognitoCompletion() {
        OtrProfileId primary = OtrProfileId.getPrimaryOtrProfileId();
        mIsIncognitoSelected = true;
        mModel.onItemsAdded(
                List.of(
                        createIncognitoItem("a", OfflineItemState.IN_PROGRESS, primary),
                        createItem("b", OfflineItemState.IN_PROGRESS)));
        mModel.onItemUpdated(
                createIncognitoItem("a", OfflineItemState.COMPLETE, primary),
                /* updateDelta= */ null);

        mIsIncognitoSelected = false;
        mModel.onItemUpdated(createItem("b", OfflineItemState.FAILED), /* updateDelta= */ null);
        verify(mPopupController, never()).showCompletions(any(), any(), anyBoolean());
    }

    @Test
    public void testWaitingCompletionRemovedOrRetried_isNotShown() {
        // An earlier, un-actioned completion alone doesn't warrant a popup: only a new one does.
        runToState("earlier", OfflineItemState.COMPLETE);
        dismissAndWait();

        // "a" completes while "b" runs, then is removed; "c" completes, then is retried and fails.
        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("b", OfflineItemState.IN_PROGRESS),
                        createItem("c", OfflineItemState.IN_PROGRESS)));
        mModel.onItemUpdated(createItem("a", OfflineItemState.COMPLETE), /* updateDelta= */ null);
        mModel.onItemRemoved(id("a"));
        mModel.onItemUpdated(createItem("c", OfflineItemState.COMPLETE), /* updateDelta= */ null);
        mModel.onItemUpdated(
                createItem("c", OfflineItemState.IN_PROGRESS), /* updateDelta= */ null);
        mModel.onItemUpdated(createItem("c", OfflineItemState.FAILED), /* updateDelta= */ null);
        mModel.onItemUpdated(createItem("b", OfflineItemState.FAILED), /* updateDelta= */ null);
        verify(mPopupController, times(1)).showCompletions(any(), any(), anyBoolean());
    }

    @Test
    public void testOpen_marksActionedDismissesAndOpens() {
        OfflineItem item = runToState("report", OfflineItemState.COMPLETE);

        captureShownRow().get(DownloadTrayItemProperties.ON_OPEN).onClick(mAnchor);

        assertFalse(mModel.isCompletionUnactioned(item.id));
        InOrder inOrder = inOrder(mPopupController, mDelegate);
        inOrder.verify(mPopupController).dismiss();
        inOrder.verify(mDelegate).openItem(item);

        // Acted on, it isn't listed with the next completion.
        dismissAndWait();
        runToState("next", OfflineItemState.COMPLETE);
        assertEquals("next.pdf", captureShownRow().get(DownloadTrayItemProperties.TITLE));
    }

    @Test
    public void testCompletionsWithinMinInterval_showOnce() {
        runToState("a", OfflineItemState.COMPLETE);
        mMediator.onDismissed();
        mFakeTime.advanceMillis(DownloadTrayMediator.MIN_SHOW_INTERVAL_MS - 1);
        runToState("b", OfflineItemState.COMPLETE);
        verify(mPopupController, times(1)).showCompletions(any(), any(), anyBoolean());

        // Once allowed again, the completion that was held back is listed too.
        mFakeTime.advanceMillis(1);
        runToState("c", OfflineItemState.COMPLETE);
        assertEquals(List.of("c.pdf", "b.pdf", "a.pdf"), titles(captureShownRows()));
    }

    @Test
    public void testCompletionWhilePopupShowing_isListedNextTime() {
        runToState("a", OfflineItemState.COMPLETE);

        // As on desktop, the showing popup isn't replaced, even once the min interval has passed.
        mFakeTime.advanceMillis(DownloadTrayMediator.MIN_SHOW_INTERVAL_MS);
        runToState("b", OfflineItemState.COMPLETE);
        verify(mPopupController, times(1)).showCompletions(any(), any(), anyBoolean());

        dismissAndWait();
        runToState("c", OfflineItemState.COMPLETE);
        assertEquals(List.of("c.pdf", "b.pdf", "a.pdf"), titles(captureShownRows()));
    }

    @Test
    public void testCompletionNoLongerRecent_isForgotten() {
        runToState("a", OfflineItemState.COMPLETE);

        // Past the model's recent window, "a" is no longer listed and, as on desktop, counts as
        // acted on from then on.
        dismissAndWait();
        mFakeTime.advanceMillis(TimeUnit.HOURS.toMillis(24));
        runToState("b", OfflineItemState.COMPLETE);
        assertEquals("b.pdf", captureShownRow().get(DownloadTrayItemProperties.TITLE));
    }

    @Test
    public void testPopupThatCouldNotShow_doesNotStartMinInterval() {
        // E.g. no room for the popup: the next completion must not be rate-limited.
        doReturn(false).when(mPopupController).showCompletions(any(), any(), anyBoolean());
        runToState("a", OfflineItemState.COMPLETE);
        mModel.onItemRemoved(id("a"));
        verify(mPopupController, never()).dismiss();

        doReturn(true).when(mPopupController).showCompletions(any(), any(), anyBoolean());
        runToState("b", OfflineItemState.COMPLETE);
        verify(mPopupController, times(2)).showCompletions(any(), any(), anyBoolean());
    }

    @Test
    public void testShownRows_updateInPlaceAndRemovalDismissesOnceEmpty() {
        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("b", OfflineItemState.IN_PROGRESS)));
        mModel.onItemUpdated(createItem("a", OfflineItemState.COMPLETE), /* updateDelta= */ null);
        mModel.onItemUpdated(createItem("b", OfflineItemState.COMPLETE), /* updateDelta= */ null);
        ModelList rows = captureShownRows();
        assertEquals(List.of("b.pdf", "a.pdf"), titles(rows));

        // E.g. renamed from the Downloads page while the popup is showing.
        OfflineItem renamed = createItem("a", OfflineItemState.COMPLETE);
        renamed.title = "renamed.pdf";
        mModel.onItemUpdated(renamed, /* updateDelta= */ null);
        assertEquals(List.of("b.pdf", "renamed.pdf"), titles(rows));

        // E.g. retried, so no longer a completed download, or deleted from the Downloads page;
        // the popup closes once nothing is left in it.
        mModel.onItemUpdated(
                createItem("b", OfflineItemState.IN_PROGRESS), /* updateDelta= */ null);
        mModel.onItemRemoved(id("other"));
        assertEquals(List.of("renamed.pdf"), titles(rows));
        verify(mPopupController, never()).dismiss();
        mModel.onItemRemoved(id("a"));
        verify(mPopupController).dismiss();

        // Once dismissed, a later removal of the same item doesn't dismiss again.
        clearInvocations(mPopupController);
        mMediator.onDismissed();
        mModel.onItemRemoved(id("a"));
        verify(mPopupController, never()).dismiss();
    }

    @Test
    public void testDestroy_dismissesAndStopsObserving() {
        runToState("a", OfflineItemState.COMPLETE);

        // A showing popup must not outlive the mediator (and the window it is anchored to).
        mMediator.destroy();
        verify(mPopupController).dismiss();

        dismissAndWait();
        runToState("b", OfflineItemState.COMPLETE);
        verify(mPopupController, times(1)).showCompletions(any(), any(), anyBoolean());
    }

    @Test
    public void testFullTray_listsAllRecentNewestFirstAndToggles() {
        // "a" was shown and not acted on; "b" was opened from its popup (which lists both).
        runToState("a", OfflineItemState.COMPLETE);
        dismissAndWait();
        runToState("b", OfflineItemState.COMPLETE);
        captureShownRows().get(0).model.get(DownloadTrayItemProperties.ON_OPEN).onClick(mAnchor);
        dismissAndWait();

        // The full tray lists both, newest first, and needs no new completion to open.
        mCurrentAnchor = null;
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        verify(mPopupController, never()).showFullTray(any(), any(), anyBoolean(), anyBoolean());
        mCurrentAnchor = mAnchor;
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        assertEquals(List.of("b.pdf", "a.pdf"), titles(captureFullTrayRows()));

        // Toggling again closes it.
        clearInvocations(mPopupController);
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        verify(mPopupController).dismiss();
    }

    @Test
    public void testFullTray_forwardsOpenedByTouch() {
        runToState("a", OfflineItemState.COMPLETE);
        mMediator.toggleFullTray(/* openedByTouch= */ true);
        verify(mPopupController).showFullTray(eq(mAnchor), any(), eq(true), eq(false));
    }

    @Test
    public void testFullTray_listsInterruptedDownloadsUntilCancelled() {
        runToState("done", OfflineItemState.COMPLETE);
        dismissAndWait();
        runToState("interrupted", OfflineItemState.INTERRUPTED);
        runToState("failed", OfflineItemState.FAILED);
        runToState("cancelled", OfflineItemState.CANCELLED);

        // As on the Downloads page, interrupted downloads are listed, failed and cancelled ones
        // aren't. With no file to open, the row only says the download failed.
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        ModelList rows = captureFullTrayRows();
        assertEquals(List.of("interrupted.pdf", "done.pdf"), titles(rows));
        PropertyModel interrupted = rows.get(0).model;
        assertEquals(
                R.drawable.ic_file_download_off_24dp,
                interrupted.get(DownloadTrayItemProperties.ICON));
        assertEquals(
                mActivity.getString(R.string.download_tray_item_status_failed),
                interrupted.get(DownloadTrayItemProperties.DESCRIPTION));
        assertNull(interrupted.get(DownloadTrayItemProperties.ON_OPEN));

        // Retried, its row shows the download in progress where it is; cancelled, it leaves the
        // tray.
        mModel.onItemUpdated(
                createItem("interrupted", OfflineItemState.IN_PROGRESS), /* updateDelta= */ null);
        assertEquals(List.of("interrupted.pdf", "done.pdf"), titles(rows));
        assertTrue(interrupted.get(DownloadTrayItemProperties.IS_IN_PROGRESS));
        mModel.onItemUpdated(
                createItem("interrupted", OfflineItemState.CANCELLED), /* updateDelta= */ null);
        assertEquals(List.of("done.pdf"), titles(rows));
    }

    @Test
    public void testFullTray_listsRunningThenPausedThenEndedDownloads() {
        runToState("done", OfflineItemState.COMPLETE);
        dismissAndWait();
        OfflineItem dangerous = createItem("dangerous", OfflineItemState.IN_PROGRESS);
        dangerous.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("paused", OfflineItemState.PAUSED),
                        createItem("pending", OfflineItemState.PENDING),
                        createItem("b", OfflineItemState.IN_PROGRESS),
                        dangerous,
                        createIncognitoItem(
                                "incognito",
                                OfflineItemState.IN_PROGRESS,
                                OtrProfileId.getPrimaryOtrProfileId())));

        // As on desktop: running (or waiting to), then paused, then ended, each most recently
        // started first. Dangerous downloads and ones the window doesn't show aren't listed.
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        ModelList rows = captureFullTrayRows();
        assertEquals(
                List.of("b.pdf", "pending.pdf", "a.pdf", "paused.pdf", "done.pdf"), titles(rows));
    }

    @Test
    public void testFullTray_capsRowsAcrossInProgressAndEndedDownloads() {
        runToState("older", OfflineItemState.COMPLETE);
        mMediator.onDismissed();
        runToState("newer", OfflineItemState.COMPLETE);
        mMediator.onDismissed();
        List<OfflineItem> active = new ArrayList<>();
        for (int i = 0; i < DownloadStateModel.MAX_RECENT_ITEMS - 1; i++) {
            active.add(createItem("active" + i, OfflineItemState.IN_PROGRESS));
        }
        mModel.onItemsAdded(active);

        // As on desktop, one cap covers all rows, so only the newer ended download fits.
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        ModelList rows = captureFullTrayRows();
        assertEquals(DownloadStateModel.MAX_RECENT_ITEMS, rows.size());
        assertEquals(
                "newer.pdf", rows.get(rows.size() - 1).model.get(DownloadTrayItemProperties.TITLE));
    }

    @Test
    public void testInProgressRow_showsProgressAndFollowsDownload() {
        OfflineItem item = createItem("a", OfflineItemState.IN_PROGRESS);
        item.receivedBytes = 2_150_000;
        item.timeRemainingMs = TimeUnit.SECONDS.toMillis(15);
        mModel.onItemsAdded(List.of(item));
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        PropertyModel row = captureFullTrayRows().get(0).model;
        assertEquals(
                "2.15 MB / 4.30 MB • 15 secs left",
                row.get(DownloadTrayItemProperties.DESCRIPTION));
        assertEquals(50, row.get(DownloadTrayItemProperties.PROGRESS));
        assertFalse(row.get(DownloadTrayItemProperties.IS_PAUSED));
        assertNull(row.get(DownloadTrayItemProperties.ON_OPEN)); // Nothing to open yet.

        List<PropertyKey> changedKeys = new ArrayList<>();
        row.addObserver((_, key) -> changedKeys.add(key));

        // The row follows the download while the tray is open. Without a time left, as on the
        // Downloads page, only the sizes show. Progress ticks only notify changed properties.
        item = createItem("a", OfflineItemState.IN_PROGRESS);
        item.receivedBytes = 3_440_000;
        mModel.onItemUpdated(item, /* updateDelta= */ null);
        assertEquals("3.44 MB / 4.30 MB", row.get(DownloadTrayItemProperties.DESCRIPTION));
        assertEquals(80, row.get(DownloadTrayItemProperties.PROGRESS));
        assertEquals(
                List.of(
                        DownloadTrayItemProperties.DESCRIPTION,
                        DownloadTrayItemProperties.PROGRESS),
                changedKeys);

        // Fractional percentages round to the nearest integer (3.60 / 4.30 is ~83.7%).
        item = createItem("a", OfflineItemState.IN_PROGRESS);
        item.receivedBytes = 3_600_000;
        mModel.onItemUpdated(item, /* updateDelta= */ null);
        assertEquals(84, row.get(DownloadTrayItemProperties.PROGRESS));

        // More than the announced size fills the bar, no further.
        item = createItem("a", OfflineItemState.IN_PROGRESS);
        item.receivedBytes = 5_000_000;
        mModel.onItemUpdated(item, /* updateDelta= */ null);
        assertEquals(100, row.get(DownloadTrayItemProperties.PROGRESS));

        item = createItem("a", OfflineItemState.PAUSED);
        item.receivedBytes = 3_440_000;
        mModel.onItemUpdated(item, /* updateDelta= */ null);
        assertEquals("3.44 MB / 4.30 MB • Paused", row.get(DownloadTrayItemProperties.DESCRIPTION));
        assertTrue(row.get(DownloadTrayItemProperties.IS_PAUSED));

        // With no size known, the bar animates only while downloading, and a download that has
        // received nothing shows its state alone.
        item = createItem("a", OfflineItemState.IN_PROGRESS);
        item.totalSizeBytes = 0;
        item.receivedBytes = 1_500_000;
        mModel.onItemUpdated(item, /* updateDelta= */ null);
        assertEquals("1.50 MB / ?", row.get(DownloadTrayItemProperties.DESCRIPTION));
        assertEquals(
                DownloadTrayItemProperties.PROGRESS_INDETERMINATE,
                row.get(DownloadTrayItemProperties.PROGRESS));

        item = createItem("a", OfflineItemState.PENDING);
        item.totalSizeBytes = 0;
        mModel.onItemUpdated(item, /* updateDelta= */ null);
        assertEquals("Pending", row.get(DownloadTrayItemProperties.DESCRIPTION));
        assertEquals(0, row.get(DownloadTrayItemProperties.PROGRESS));
    }

    @Test
    public void testInProgressRow_becomesEndedRowInPlaceOrLeavesTheTray() {
        runToState("done", OfflineItemState.COMPLETE);
        mMediator.onDismissed();
        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("b", OfflineItemState.IN_PROGRESS)));
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        ModelList rows = captureFullTrayRows();
        assertEquals(List.of("b.pdf", "a.pdf", "done.pdf"), titles(rows));

        // Completing while the tray is open, "b" keeps its place as an ended row. As on desktop, a
        // download started meanwhile isn't added.
        OfflineItem completed = createItem("b", OfflineItemState.COMPLETE);
        mModel.onItemUpdated(completed, /* updateDelta= */ null);
        mModel.onItemsAdded(List.of(createItem("late", OfflineItemState.PAUSED)));
        assertEquals(List.of("b.pdf", "a.pdf", "done.pdf"), titles(rows));
        assertFalse(rows.get(0).model.get(DownloadTrayItemProperties.IS_IN_PROGRESS));
        assertEquals(
                "4.30 MB • Done", rows.get(0).model.get(DownloadTrayItemProperties.DESCRIPTION));

        // Flagged as dangerous, "a" gets its own warning UI instead of a row. Nothing is
        // downloading any more, yet as on desktop no completion popup replaces the open tray.
        OfflineItem dangerous = createItem("a", OfflineItemState.IN_PROGRESS);
        dangerous.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        mModel.onItemUpdated(dangerous, /* updateDelta= */ null);
        assertEquals(List.of("b.pdf", "done.pdf"), titles(rows));
        verify(mPopupController, times(1)).showCompletions(any(), any(), anyBoolean());

        rows.get(0).model.get(DownloadTrayItemProperties.ON_OPEN).onClick(mAnchor);
        verify(mDelegate).openItem(completed);
    }

    @Test
    public void testFullTray_skipsDangerousDownloads() {
        runToState("safe", OfflineItemState.COMPLETE);
        OfflineItem dangerous = runToState("dangerous", OfflineItemState.COMPLETE);
        dangerous.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        mModel.onItemUpdated(dangerous, /* updateDelta= */ null);
        dismissAndWait();

        // Dangerous downloads have their own warning UI rather than a row.
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        assertEquals(List.of("safe.pdf"), titles(captureFullTrayRows()));
    }

    @Test
    public void testFullTray_skipsExternallyRemovedAndDropsRowWhenRemoved() {
        runToState("present", OfflineItemState.COMPLETE);
        OfflineItem alreadyRemoved = runToState("gone", OfflineItemState.COMPLETE);
        alreadyRemoved.externallyRemoved = true;
        mModel.onItemUpdated(alreadyRemoved, /* updateDelta= */ null);
        dismissAndWait();

        mMediator.toggleFullTray(/* openedByTouch= */ false);
        assertEquals(List.of("present.pdf"), titles(captureFullTrayRows()));
        verify(mDelegate).checkForExternallyRemovedDownloads(/* otrProfileId= */ null);

        // Marking the last shown row as externally removed drops it and closes the tray.
        OfflineItem nowRemoved = createItem("present", OfflineItemState.COMPLETE);
        nowRemoved.externallyRemoved = true;
        mModel.onItemUpdated(nowRemoved, /* updateDelta= */ null);
        assertEquals(0, captureFullTrayRows().size());
        verify(mPopupController).dismiss();
    }

    @Test
    public void testFullTray_checkForExternallyRemovedDownloads_scopedToCompletedLegacyRows() {
        // Active, paused, interrupted, and completed non-legacy items do not trigger a check.
        OfflineItem offlinePage = createItem("page", OfflineItemState.COMPLETE);
        offlinePage.id = LegacyHelpers.buildLegacyContentId(/* isOfflinePage= */ true, "page");
        OtrProfileId primary = OtrProfileId.getPrimaryOtrProfileId();
        mGetAllItemsCallbackCaptor
                .getValue()
                .onResult(
                        new ArrayList<>(
                                List.of(
                                        createItem("active", OfflineItemState.IN_PROGRESS),
                                        createItem("paused", OfflineItemState.PAUSED),
                                        createItem("interrupted", OfflineItemState.INTERRUPTED),
                                        offlinePage,
                                        createIncognitoItem(
                                                "incog", OfflineItemState.COMPLETE, primary))));

        mMediator.toggleFullTray(/* openedByTouch= */ false);
        verify(mDelegate, never()).checkForExternallyRemovedDownloads(nullable(OtrProfileId.class));
        mMediator.onDismissed();

        // In incognito mode with only an incognito completed legacy row, only primary OTR checks.
        mIsIncognitoSelected = true;
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        verify(mDelegate).checkForExternallyRemovedDownloads(primary);
        verify(mDelegate, never()).checkForExternallyRemovedDownloads(/* otrProfileId= */ null);
        mMediator.onDismissed();
        clearInvocations(mDelegate);

        // Adding a regular completed legacy row: regular mode checks only regular; incognito
        // checks both regular and primary OTR.
        runToState("reg", OfflineItemState.COMPLETE);
        mMediator.onDismissed();

        mIsIncognitoSelected = false;
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        verify(mDelegate).checkForExternallyRemovedDownloads(/* otrProfileId= */ null);
        verify(mDelegate, never()).checkForExternallyRemovedDownloads(primary);
        mMediator.onDismissed();
        clearInvocations(mDelegate);

        mIsIncognitoSelected = true;
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        verify(mDelegate).checkForExternallyRemovedDownloads(/* otrProfileId= */ null);
        verify(mDelegate).checkForExternallyRemovedDownloads(primary);
    }

    @Test
    public void testFullTray_replacesCompletionPopupAndClosesOnceEmpty() {
        runToState("a", OfflineItemState.COMPLETE);

        // Opening the tray replaces the completion popup.
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        assertEquals(List.of("a.pdf"), titles(captureFullTrayRows()));

        // As on desktop, the tray closes once its last row is gone.
        verify(mPopupController, never()).dismiss();
        mModel.onItemRemoved(id("a"));
        assertEquals(0, captureFullTrayRows().size());
        verify(mPopupController).dismiss();
    }

    @Test
    public void testFullTray_withNothingToList_opensDownloadManagerForWindowProfile() {
        // As on desktop, the button opens the full download history rather than an empty tray.
        mIsIncognitoSelected = true;
        mMediator.toggleFullTray(/* openedByTouch= */ false);

        verify(mPopupController, never()).showFullTray(any(), any(), anyBoolean(), anyBoolean());
        verify(mDelegate).showDownloadManager(/* isIncognito= */ true);
    }

    @Test
    public void testFullTray_letsNextCompletionPopupShowWithoutWaiting() {
        runToState("a", OfflineItemState.COMPLETE);
        mMediator.onDismissed();

        // As on desktop, opening the tray resets the minimum interval between completion popups.
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        mMediator.onDismissed();
        runToState("b", OfflineItemState.COMPLETE);

        verify(mPopupController, times(2)).showCompletions(any(), any(), anyBoolean());
        assertEquals("b.pdf", captureShownRow().get(DownloadTrayItemProperties.TITLE));
    }

    @Test
    public void testFullTrayThatCouldNotShow_changesNothing() {
        runToState("a", OfflineItemState.COMPLETE);
        mMediator.onDismissed();
        doReturn(false)
                .when(mPopupController)
                .showFullTray(any(), any(), anyBoolean(), anyBoolean());

        // Not showing, e.g. for lack of room, the tray isn't taken to be open, so the next press
        // tries to open it again rather than close it.
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        verify(mPopupController, times(2)).showFullTray(any(), any(), anyBoolean(), anyBoolean());
        verify(mPopupController, never()).dismiss();

        // Nor does the download it would have listed count as acted on.
        runToState("b", OfflineItemState.COMPLETE);
        assertEquals(List.of("b.pdf", "a.pdf"), titles(captureShownRows()));
    }

    @Test
    public void testFullTray_listsAndActionsOnlyDownloadsTheWindowShows() {
        // A regular download, then an incognito one while regular tabs are shown.
        runToState("a", OfflineItemState.COMPLETE);
        OtrProfileId primary = OtrProfileId.getPrimaryOtrProfileId();
        mModel.onItemsAdded(
                List.of(createIncognitoItem("b", OfflineItemState.IN_PROGRESS, primary)));
        mModel.onItemUpdated(
                createIncognitoItem("b", OfflineItemState.COMPLETE, primary),
                /* updateDelta= */ null);
        mMediator.onDismissed();

        mMediator.toggleFullTray(/* openedByTouch= */ false);
        assertEquals(List.of("a.pdf"), titles(captureFullTrayRows()));
        verify(mPopupController).showFullTray(eq(mAnchor), any(), eq(false), eq(false));
        mMediator.onDismissed();

        // Only downloads this window shows count as acted on, so once incognito tabs are
        // shown the next completion popup still lists the incognito one.
        mIsIncognitoSelected = true;
        runToState("c", OfflineItemState.COMPLETE);
        assertEquals(List.of("c.pdf", "b.pdf"), titles(captureShownRows()));
        verify(mPopupController).showCompletions(eq(mAnchor), any(), eq(true));

        // With incognito tabs shown, the tray lists and actions both profiles' downloads.
        mMediator.onDismissed();
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        assertEquals(List.of("c.pdf", "b.pdf", "a.pdf"), titles(captureFullTrayRows()));
        verify(mPopupController).showFullTray(eq(mAnchor), any(), eq(false), eq(true));
        assertFalse(mModel.isCompletionUnactioned(id("b")));
        assertFalse(mModel.isCompletionUnactioned(id("c")));
    }

    @Test
    public void testOpenDownloadHistory_marksVisibleCompletionsActioned() {
        // Empty-tray fallback: opens download history while leaving incognito completions
        // untouched.
        OtrProfileId primary = OtrProfileId.getPrimaryOtrProfileId();
        mModel.onItemsAdded(
                List.of(createIncognitoItem("incog", OfflineItemState.IN_PROGRESS, primary)));
        mModel.onItemUpdated(
                createIncognitoItem("incog", OfflineItemState.COMPLETE, primary),
                /* updateDelta= */ null);

        mMediator.toggleFullTray(/* openedByTouch= */ false);
        assertTrue(mModel.isCompletionUnactioned(id("incog")));
        verify(mDelegate).showDownloadManager(/* isIncognito= */ false);
        verify(mDelegate, never()).checkForExternallyRemovedDownloads(nullable(OtrProfileId.class));

        // Opening full history from an open tray clears completions that arrived while it was open,
        // still leaving incognito completions untouched.
        runToState("a", OfflineItemState.COMPLETE);
        mMediator.onDismissed();
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        runToState("b", OfflineItemState.COMPLETE);
        assertTrue(mModel.isCompletionUnactioned(id("b")));

        mMediator.onFullHistoryClicked();
        mMediator.onDismissed();
        assertFalse(mModel.isCompletionUnactioned(id("b")));
        assertTrue(mModel.isCompletionUnactioned(id("incog")));
        verify(mDelegate, times(2)).showDownloadManager(/* isIncognito= */ false);
    }

    @Test
    public void testFullTray_closingDoesNotActionNewCompletions() {
        runToState("a", OfflineItemState.COMPLETE);
        mMediator.onDismissed();
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        runToState("b", OfflineItemState.COMPLETE);
        assertTrue(mModel.isCompletionUnactioned(id("b")));

        mMediator.toggleFullTray(/* openedByTouch= */ false);
        mMediator.onDismissed();
        assertTrue(mModel.isCompletionUnactioned(id("b")));
    }

    @Test
    public void testFullTray_actionsUnlistedVisibleCompletionOnShow() {
        runToState("older", OfflineItemState.COMPLETE);
        mMediator.onDismissed();
        List<OfflineItem> active = new ArrayList<>();
        for (int i = 0; i < DownloadStateModel.MAX_RECENT_ITEMS; i++) {
            active.add(createItem("active" + i, OfflineItemState.IN_PROGRESS));
        }
        mModel.onItemsAdded(active);
        assertTrue(mModel.isCompletionUnactioned(id("older")));

        DownloadStateModel.Observer observer = mock(DownloadStateModel.Observer.class);
        mModel.addObserver(observer);
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        mModel.removeObserver(observer);

        ModelList rows = captureFullTrayRows();
        assertEquals(DownloadStateModel.MAX_RECENT_ITEMS, rows.size());
        assertFalse(titles(rows).contains("older.pdf"));
        assertFalse(mModel.isCompletionUnactioned(id("older")));
        verify(observer).onCompletionsActioned();
        verify(mDelegate, never()).checkForExternallyRemovedDownloads(nullable(OtrProfileId.class));
    }

    @Test
    public void testDescription_showsTimeSinceCompletionAfterAMinute() {
        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("b", OfflineItemState.IN_PROGRESS)));
        OfflineItem justDone = createItem("a", OfflineItemState.COMPLETE);
        justDone.completionTimeMs = TimeUtils.currentTimeMillis() - TimeUnit.SECONDS.toMillis(59);
        mModel.onItemUpdated(justDone, /* updateDelta= */ null);
        OfflineItem earlier = createItem("b", OfflineItemState.COMPLETE);
        earlier.completionTimeMs = TimeUtils.currentTimeMillis() - TimeUnit.MINUTES.toMillis(3);
        mModel.onItemUpdated(earlier, /* updateDelta= */ null);

        ModelList rows = captureShownRows();
        assertEquals(
                "4.30 MB • 3 minutes ago",
                rows.get(0).model.get(DownloadTrayItemProperties.DESCRIPTION));
        assertEquals(
                "4.30 MB • Done", rows.get(1).model.get(DownloadTrayItemProperties.DESCRIPTION));
    }

    @Test
    public void testDescription_keepsSizesLeftToRightInRightToLeftLocales() {
        Locale defaultLocale = Locale.getDefault();
        Locale.setDefault(new Locale("he"));
        try {
            OfflineItem item = createItem("a", OfflineItemState.PAUSED);
            item.receivedBytes = 2_150_000;
            mModel.onItemsAdded(List.of(item));
            mMediator.toggleFullTray(/* openedByTouch= */ false);
            PropertyModel row = captureFullTrayRows().get(0).model;

            // The sizes are embedded as left-to-right text (U+202A ... U+202C), as on desktop.
            String description = row.get(DownloadTrayItemProperties.DESCRIPTION).toString();
            assertTrue(description, description.contains("\u202A2.15 MB / 4.30 MB\u202C"));
        } finally {
            Locale.setDefault(defaultLocale);
        }
    }

    @Test
    public void testDescription_unknownTotalUsesReceivedBytes() {
        mModel.onItemsAdded(List.of(createItem("a", OfflineItemState.IN_PROGRESS)));
        OfflineItem item = createItem("a", OfflineItemState.COMPLETE);
        item.totalSizeBytes = 0;
        item.receivedBytes = 1_500_000;
        mModel.onItemUpdated(item, /* updateDelta= */ null);

        assertEquals(
                "1.50 MB • Done", captureShownRow().get(DownloadTrayItemProperties.DESCRIPTION));
    }

    @Test
    public void testFullTray_rowsOfferTheActionsForTheirState() {
        OfflineItem runningItem = createItem("running", OfflineItemState.IN_PROGRESS);
        mGetAllItemsCallbackCaptor
                .getValue()
                .onResult(
                        new ArrayList<>(
                                List.of(
                                        runningItem,
                                        createItem("pending", OfflineItemState.PENDING),
                                        createItem("paused", OfflineItemState.PAUSED),
                                        createItem("interrupted", OfflineItemState.INTERRUPTED),
                                        createItem("complete", OfflineItemState.COMPLETE))));
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        ModelList rows = captureFullTrayRows();
        // Downloading rows come first, then paused ones, then ended ones, each newest first.
        PropertyModel pending = rows.get(0).model;
        PropertyModel running = rows.get(1).model;
        PropertyModel paused = rows.get(2).model;
        PropertyModel complete = rows.get(3).model;
        PropertyModel interrupted = rows.get(4).model;
        int resume = R.string.download_notification_resume_button;
        int resumeWithTitle = R.string.download_tray_item_resume_accessibility;

        // Downloading, or waiting to: Pause and Cancel.
        for (PropertyModel row : List.of(running, pending)) {
            assertButton(
                    row.get(DownloadTrayItemProperties.PRIMARY_ACTION),
                    R.drawable.ic_pause_white_24dp,
                    R.string.download_notification_pause_button,
                    R.string.download_tray_item_pause_accessibility);
            assertButton(
                    row.get(DownloadTrayItemProperties.SECONDARY_ACTION),
                    R.drawable.material_ic_close_24dp,
                    R.string.download_notification_cancel_button,
                    R.string.download_tray_item_cancel_accessibility);
        }
        // Rows share action button instances so PropertyModel equality avoids rebinding.
        assertSame(
                running.get(DownloadTrayItemProperties.PRIMARY_ACTION),
                pending.get(DownloadTrayItemProperties.PRIMARY_ACTION));
        assertSame(
                running.get(DownloadTrayItemProperties.SECONDARY_ACTION),
                paused.get(DownloadTrayItemProperties.SECONDARY_ACTION));
        ContentId runningId = running.get(DownloadTrayItemProperties.ITEM_ID);
        assertEquals(id("running"), runningId);
        running.get(DownloadTrayItemProperties.PRIMARY_ACTION).mOnClick.onResult(runningId);
        verify(mProvider).pauseDownload(id("running"));
        running.get(DownloadTrayItemProperties.SECONDARY_ACTION).mOnClick.onResult(runningId);
        verify(mProvider).cancelDownload(id("running"));

        // Paused: Resume and Cancel.
        ActionButton resumeButton = paused.get(DownloadTrayItemProperties.PRIMARY_ACTION);
        assertButton(resumeButton, R.drawable.ic_play_arrow_white_24dp, resume, resumeWithTitle);
        resumeButton.mOnClick.onResult(paused.get(DownloadTrayItemProperties.ITEM_ID));
        verify(mProvider).resumeDownload(id("paused"));
        assertNotNull(paused.get(DownloadTrayItemProperties.SECONDARY_ACTION));

        // Interrupted: Retry, which resumes as on the Downloads page, and Cancel.
        ActionButton retryButton = interrupted.get(DownloadTrayItemProperties.PRIMARY_ACTION);
        assertButton(
                retryButton,
                R.drawable.ic_refresh_24dp,
                R.string.try_again,
                R.string.download_tray_item_retry_accessibility);
        retryButton.mOnClick.onResult(interrupted.get(DownloadTrayItemProperties.ITEM_ID));
        verify(mProvider).resumeDownload(id("interrupted"));
        interrupted
                .get(DownloadTrayItemProperties.SECONDARY_ACTION)
                .mOnClick
                .onResult(interrupted.get(DownloadTrayItemProperties.ITEM_ID));
        verify(mProvider).cancelDownload(id("interrupted"));

        // Completed: none. And an action does not close the tray.
        assertNull(complete.get(DownloadTrayItemProperties.PRIMARY_ACTION));
        assertNull(complete.get(DownloadTrayItemProperties.SECONDARY_ACTION));
        verify(mPopupController, never()).dismiss();

        // A row's actions follow its download, here as it is paused and then completes.
        runningItem = runningItem.clone();
        runningItem.state = OfflineItemState.PAUSED;
        mModel.onItemUpdated(runningItem, /* updateDelta= */ null);
        assertButton(
                running.get(DownloadTrayItemProperties.PRIMARY_ACTION),
                R.drawable.ic_play_arrow_white_24dp,
                resume,
                resumeWithTitle);
        runningItem = runningItem.clone();
        runningItem.state = OfflineItemState.COMPLETE;
        mModel.onItemUpdated(runningItem, /* updateDelta= */ null);
        assertNull(running.get(DownloadTrayItemProperties.PRIMARY_ACTION));
        assertNull(running.get(DownloadTrayItemProperties.SECONDARY_ACTION));
    }

    @Test
    public void testMetrics_recordsShownOnlyWhenPopupActuallyShows() {
        // Empty-tray fallback opens download history without showing the tray or recording.
        HistogramWatcher noRecord =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(DownloadTrayMetrics.SHOWN_HISTOGRAM)
                        .expectNoRecords(DownloadTrayMetrics.ACTION_HISTOGRAM)
                        .build();
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        noRecord.assertExpected();

        // Failed completion popup show doesn't record.
        doReturn(false).when(mPopupController).showCompletions(any(), any(), anyBoolean());
        noRecord =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(DownloadTrayMetrics.SHOWN_HISTOGRAM)
                        .build();
        runToState("a", OfflineItemState.COMPLETE);
        noRecord.assertExpected();

        // Successful completion popup show records COMPLETION_POPUP once.
        doReturn(true).when(mPopupController).showCompletions(any(), any(), anyBoolean());
        HistogramWatcher completionShown =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadTrayMetrics.SHOWN_HISTOGRAM, Surface.COMPLETION_POPUP);
        runToState("b", OfflineItemState.COMPLETE);
        completionShown.assertExpected();

        // Failed full tray show doesn't record.
        doReturn(false)
                .when(mPopupController)
                .showFullTray(any(), any(), anyBoolean(), anyBoolean());
        noRecord =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(DownloadTrayMetrics.SHOWN_HISTOGRAM)
                        .build();
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        noRecord.assertExpected();

        // Successful full tray show records FULL_TRAY once, and progress ticks don't record.
        doReturn(true)
                .when(mPopupController)
                .showFullTray(any(), any(), anyBoolean(), anyBoolean());
        OfflineItem active = createItem("c", OfflineItemState.IN_PROGRESS);
        mModel.onItemsAdded(List.of(active));
        HistogramWatcher fullTrayShown =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadTrayMetrics.SHOWN_HISTOGRAM, Surface.FULL_TRAY);
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        OfflineItem tick = active.clone();
        tick.receivedBytes = 500;
        mModel.onItemUpdated(tick, /* updateDelta= */ null);
        fullTrayShown.assertExpected();
    }

    @Test
    public void testMetrics_recordsAllActions() {
        mGetAllItemsCallbackCaptor
                .getValue()
                .onResult(
                        new ArrayList<>(
                                List.of(
                                        createItem("running", OfflineItemState.IN_PROGRESS),
                                        createItem("paused", OfflineItemState.PAUSED),
                                        createItem("interrupted", OfflineItemState.INTERRUPTED),
                                        createItem("complete", OfflineItemState.COMPLETE))));
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        ModelList rows = captureFullTrayRows();
        PropertyModel running = rows.get(0).model;
        PropertyModel paused = rows.get(1).model;
        PropertyModel complete = rows.get(2).model;
        PropertyModel interrupted = rows.get(3).model;

        HistogramWatcher actions =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                DownloadTrayMetrics.ACTION_HISTOGRAM,
                                Action.PAUSE,
                                Action.RESUME,
                                Action.RETRY,
                                Action.CANCEL,
                                Action.OPEN,
                                Action.FULL_HISTORY)
                        .build();
        running.get(DownloadTrayItemProperties.PRIMARY_ACTION)
                .mOnClick
                .onResult(running.get(DownloadTrayItemProperties.ITEM_ID));
        paused.get(DownloadTrayItemProperties.PRIMARY_ACTION)
                .mOnClick
                .onResult(paused.get(DownloadTrayItemProperties.ITEM_ID));
        interrupted
                .get(DownloadTrayItemProperties.PRIMARY_ACTION)
                .mOnClick
                .onResult(interrupted.get(DownloadTrayItemProperties.ITEM_ID));
        running.get(DownloadTrayItemProperties.SECONDARY_ACTION)
                .mOnClick
                .onResult(running.get(DownloadTrayItemProperties.ITEM_ID));
        complete.get(DownloadTrayItemProperties.ON_OPEN).onClick(mAnchor);
        mMediator.onFullHistoryClicked();
        actions.assertExpected();
    }

    @Test
    public void testMetrics_recordsFullTrayRowCount() {
        // Empty-tray fallback records 0.
        HistogramWatcher emptyCount =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadTrayMetrics.FULL_TRAY_ROW_COUNT_HISTOGRAM, 0);
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        emptyCount.assertExpected();

        mGetAllItemsCallbackCaptor
                .getValue()
                .onResult(
                        new ArrayList<>(
                                List.of(
                                        createItem("a", OfflineItemState.IN_PROGRESS),
                                        createItem("b", OfflineItemState.COMPLETE))));

        // Failed showFullTray does not record.
        doReturn(false)
                .when(mPopupController)
                .showFullTray(any(), any(), anyBoolean(), anyBoolean());
        HistogramWatcher noRecord =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(DownloadTrayMetrics.FULL_TRAY_ROW_COUNT_HISTOGRAM)
                        .build();
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        noRecord.assertExpected();

        // Successful full tray records the number of shown rows.
        doReturn(true)
                .when(mPopupController)
                .showFullTray(any(), any(), anyBoolean(), anyBoolean());
        HistogramWatcher twoRows =
                HistogramWatcher.newSingleRecordWatcher(
                        DownloadTrayMetrics.FULL_TRAY_ROW_COUNT_HISTOGRAM, 2);
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        twoRows.assertExpected();
    }

    @Test
    public void testMetrics_recordsCompletionPopupNotShownReasons() {
        HistogramWatcher reasons =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                DownloadTrayMetrics.COMPLETION_POPUP_NOT_SHOWN_REASON_HISTOGRAM,
                                CompletionPopupNotShownReason.NOTHING_NEW,
                                CompletionPopupNotShownReason.ALREADY_SHOWING,
                                CompletionPopupNotShownReason.TOO_SOON,
                                CompletionPopupNotShownReason.WINDOW_UNFOCUSED,
                                CompletionPopupNotShownReason.WINDOW_NOT_VISIBLE,
                                CompletionPopupNotShownReason.WINDOW_NOT_VISIBLE,
                                CompletionPopupNotShownReason.ANCHOR_HIDDEN,
                                CompletionPopupNotShownReason.ANCHOR_HIDDEN,
                                CompletionPopupNotShownReason.SHOW_FAILED)
                        .build();

        // NOTHING_NEW: completed item started over 24 h ago is excluded from the recent list,
        // even if the toolbar button hides synchronously before the mediator runs.
        mAnchor.setVisibility(View.GONE);
        addCompletionStartedHoursAgo("old", 25);
        mAnchor.setVisibility(View.VISIBLE);

        // ALREADY_SHOWING: "a" shows the popup; "b" completes while it is up.
        runToState("a", OfflineItemState.COMPLETE);
        runToState("b", OfflineItemState.COMPLETE);
        mMediator.onDismissed();

        // TOO_SOON: completes within the 15-second minimum interval.
        runToState("c", OfflineItemState.COMPLETE);
        mFakeTime.advanceMillis(DownloadTrayMediator.MIN_SHOW_INTERVAL_MS);

        // WINDOW_UNFOCUSED: e.g. Custom Tab or another Chrome window has focus.
        mIsWindowFocused = false;
        runToState("d", OfflineItemState.COMPLETE);
        mIsWindowFocused = true;

        // WINDOW_NOT_VISIBLE: stopped window (e.g. Chrome in the background) or detached anchor.
        mActivity.getWindow().getDecorView().setVisibility(View.INVISIBLE);
        runToState("e", OfflineItemState.COMPLETE);
        mActivity.getWindow().getDecorView().setVisibility(View.VISIBLE);
        mCurrentAnchor = new View(mActivity);
        runToState("e2", OfflineItemState.COMPLETE);
        mCurrentAnchor = mAnchor;

        // ANCHOR_HIDDEN: anchor hidden while window is visible (e.g. fullscreen) or null.
        mAnchor.setVisibility(View.GONE);
        runToState("f", OfflineItemState.COMPLETE);
        mAnchor.setVisibility(View.VISIBLE);
        mCurrentAnchor = null;
        runToState("g", OfflineItemState.COMPLETE);
        mCurrentAnchor = mAnchor;

        // SHOW_FAILED: popup controller declines to show.
        doReturn(false).when(mPopupController).showCompletions(any(), any(), anyBoolean());
        runToState("h", OfflineItemState.COMPLETE);

        reasons.assertExpected();
    }

    private DownloadTrayMediator createOtherWindowMediator(
            DownloadTrayMediator.PopupController popup) {
        doReturn(true).when(popup).showCompletions(any(), any(), anyBoolean());
        return new DownloadTrayMediator(
                mActivity,
                mModel,
                () -> mAnchor,
                () -> mIsWindowBFocused,
                () -> false,
                mDelegate,
                popup);
    }

    @Test
    public void testMultiWindow_fullTrayInWindowAMarksActionedForWindowB() {
        DownloadTrayMediator.PopupController popupB =
                mock(DownloadTrayMediator.PopupController.class);
        DownloadTrayMediator mediatorB = createOtherWindowMediator(popupB);

        // "a" completes and the user opens the full tray in Window A.
        runToState("a", OfflineItemState.COMPLETE);
        mMediator.onDismissed();
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        mMediator.onDismissed();

        // Focus switches to Window B; when "b" completes, "a" is already actioned so only "b"
        // appears in Window B's completion popup.
        mIsWindowFocused = false;
        mIsWindowBFocused = true;
        runToState("b", OfflineItemState.COMPLETE);

        ArgumentCaptor<ModelList> rowsBCaptor = ArgumentCaptor.forClass(ModelList.class);
        verify(popupB).showCompletions(eq(mAnchor), rowsBCaptor.capture(), anyBoolean());
        assertEquals(List.of("b.pdf"), titles(rowsBCaptor.getValue()));
        mediatorB.destroy();
    }

    @Test
    public void testMultiWindow_openingSingleItemInWindowAMarksOnlyThatItemActioned() {
        DownloadTrayMediator.PopupController popupB =
                mock(DownloadTrayMediator.PopupController.class);
        DownloadTrayMediator mediatorB = createOtherWindowMediator(popupB);

        // "a" and "b" complete together; Window A's completion popup lists both.
        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("b", OfflineItemState.IN_PROGRESS)));
        mModel.onItemUpdated(createItem("a", OfflineItemState.COMPLETE), /* updateDelta= */ null);
        mModel.onItemUpdated(createItem("b", OfflineItemState.COMPLETE), /* updateDelta= */ null);
        ModelList rowsA = captureShownRows();
        assertEquals(List.of("b.pdf", "a.pdf"), titles(rowsA));

        // User opens only "b" in Window A.
        rowsA.get(0).model.get(DownloadTrayItemProperties.ON_OPEN).onClick(mAnchor);
        mMediator.onDismissed();

        // Focus switches to Window B; when "c" completes, "a" (still unactioned) is listed
        // alongside "c", while "b" is not.
        mIsWindowFocused = false;
        mIsWindowBFocused = true;
        runToState("c", OfflineItemState.COMPLETE);

        ArgumentCaptor<ModelList> rowsBCaptor = ArgumentCaptor.forClass(ModelList.class);
        verify(popupB).showCompletions(eq(mAnchor), rowsBCaptor.capture(), anyBoolean());
        assertEquals(List.of("c.pdf", "a.pdf"), titles(rowsBCaptor.getValue()));
        mediatorB.destroy();
    }

    @Test
    public void testMultiWindow_windowCreatedAfterCompletionListsUnactionedItem() {
        // "a" completes in Window A and is not actioned.
        runToState("a", OfflineItemState.COMPLETE);
        mMediator.onDismissed();

        // Window B is created afterwards (or recreated) and receives focus.
        mIsWindowFocused = false;
        mIsWindowBFocused = true;
        DownloadTrayMediator.PopupController popupB =
                mock(DownloadTrayMediator.PopupController.class);
        DownloadTrayMediator mediatorB = createOtherWindowMediator(popupB);

        runToState("b", OfflineItemState.COMPLETE);

        ArgumentCaptor<ModelList> rowsBCaptor = ArgumentCaptor.forClass(ModelList.class);
        verify(popupB).showCompletions(eq(mAnchor), rowsBCaptor.capture(), anyBoolean());
        assertEquals(List.of("b.pdf", "a.pdf"), titles(rowsBCaptor.getValue()));
        mediatorB.destroy();
    }

    @Test
    public void testMultiWindow_actionedWhilePendingInOtherWindowSuppressesPopup() {
        DownloadTrayMediator.PopupController popupB =
                mock(DownloadTrayMediator.PopupController.class);
        DownloadTrayMediator mediatorB = createOtherWindowMediator(popupB);

        // "a" completes while "b" is still in progress (so Window B queues "a" as pending).
        mModel.onItemsAdded(
                List.of(
                        createItem("a", OfflineItemState.IN_PROGRESS),
                        createItem("b", OfflineItemState.IN_PROGRESS)));
        mModel.onItemUpdated(createItem("a", OfflineItemState.COMPLETE), /* updateDelta= */ null);

        // Window A opens the full tray, marking "a" actioned.
        mMediator.toggleFullTray(/* openedByTouch= */ false);
        mMediator.onDismissed();

        // Focus moves to Window B and "b" fails: no popup and no spurious NOTHING_NEW metric.
        mIsWindowFocused = false;
        mIsWindowBFocused = true;
        HistogramWatcher noNotShownReason =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                DownloadTrayMetrics.COMPLETION_POPUP_NOT_SHOWN_REASON_HISTOGRAM)
                        .build();
        mModel.onItemUpdated(createItem("b", OfflineItemState.FAILED), /* updateDelta= */ null);

        verify(popupB, never()).showCompletions(any(), any(), anyBoolean());
        noNotShownReason.assertExpected();
        mediatorB.destroy();
    }
}
