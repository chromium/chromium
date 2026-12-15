// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.home.list;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.util.Pair;
import android.view.View;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.download.home.DownloadManagerUiConfig;
import org.chromium.chrome.browser.download.home.filter.Filters.FilterType;
import org.chromium.chrome.browser.download.home.list.ListItem.CardDividerListItem;
import org.chromium.chrome.browser.download.home.list.ListItem.CardDividerListItem.Position;
import org.chromium.chrome.browser.download.home.list.ListItem.CardFooterListItem;
import org.chromium.chrome.browser.download.home.list.ListItem.CardHeaderListItem;
import org.chromium.chrome.browser.download.home.list.ListItem.OfflineItemListItem;
import org.chromium.chrome.browser.download.home.list.ListItem.PaginationListItem;
import org.chromium.chrome.browser.download.home.list.ListItem.SectionHeaderListItem;
import org.chromium.chrome.browser.download.home.list.ListItem.SectionHeaderType;
import org.chromium.chrome.browser.download.home.list.ListItem.ViewListItem;
import org.chromium.chrome.browser.download.home.list.ListUtils.ViewType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.components.download.DownloadDangerType;
import org.chromium.components.offline_items_collection.ContentId;
import org.chromium.components.offline_items_collection.FailState;
import org.chromium.components.offline_items_collection.LegacyHelpers;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.offline_items_collection.OfflineItemFilter;
import org.chromium.components.offline_items_collection.OfflineItemState;

import java.util.Calendar;
import java.util.Collections;
import java.util.Date;
import java.util.List;

/** Unit tests for {@link ListUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ListUtilsTest {
    private DownloadManagerUiConfig mDefaultConfig;
    private DownloadManagerUiConfig mGenericConfig;

    @Before
    public void setUp() {
        mDefaultConfig =
                new DownloadManagerUiConfig.Builder()
                        .setUseGenericViewTypes(/* useGenericViewTypes= */ false)
                        .build();
        mGenericConfig =
                new DownloadManagerUiConfig.Builder()
                        .setUseGenericViewTypes(/* useGenericViewTypes= */ true)
                        .build();
    }

    @Test
    public void testToOfflineItems_filtersNonOfflineItemsAndPreservesOrder() {
        assertTrue(ListUtils.toOfflineItems(Collections.emptyList()).isEmpty());

        OfflineItem first = createOfflineItem("ns", "1");
        OfflineItem second = createOfflineItem("ns", "2");
        List<ListItem> items =
                List.of(
                        new SectionHeaderListItem(1000L, SectionHeaderType.DATE),
                        new OfflineItemListItem(first),
                        new PaginationListItem(),
                        new OfflineItemListItem(second));

        assertEquals(List.of(first, second), ListUtils.toOfflineItems(items));
    }

    @Test
    public void testGetViewTypeForItem_nonOfflineListItems() {
        View customView = new View(ContextUtils.getApplicationContext());
        Pair<Date, String> dateAndDomain = Pair.create(new Date(1000L), "example.com");

        assertEquals(ViewType.CUSTOM_VIEW, viewType(new ViewListItem(1L, customView)));
        assertEquals(
                ViewType.SECTION_HEADER,
                viewType(new SectionHeaderListItem(1000L, SectionHeaderType.DATE)));
        assertEquals(ViewType.PAGINATION_HEADER, viewType(new PaginationListItem()));
        assertEquals(
                ViewType.GROUP_CARD_HEADER,
                viewType(new CardHeaderListItem(dateAndDomain, "https://example.com/favicon.ico")));
        assertEquals(ViewType.GROUP_CARD_FOOTER, viewType(new CardFooterListItem(dateAndDomain)));
        assertEquals(
                ViewType.GROUP_CARD_DIVIDER_TOP,
                viewType(new CardDividerListItem(2L, Position.TOP)));
        assertEquals(
                ViewType.GROUP_CARD_DIVIDER_MIDDLE,
                viewType(new CardDividerListItem(3L, Position.MIDDLE)));
        assertEquals(
                ViewType.GROUP_CARD_DIVIDER_BOTTOM,
                viewType(new CardDividerListItem(4L, Position.BOTTOM)));
    }

    @Test
    public void testGetViewTypeForItem_dangerousAndBlockedSensitiveUseGeneric() {
        OfflineItemListItem dangerous =
                listItem(OfflineItemFilter.VIDEO, OfflineItemState.COMPLETE);
        dangerous.item.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        dangerous.isGrouped = true;
        assertEquals(ViewType.GENERIC, viewType(dangerous));

        OfflineItemListItem blocked = listItem(OfflineItemFilter.IMAGE, OfflineItemState.FAILED);
        blocked.item.failState = FailState.FILE_BLOCKED;
        blocked.item.dangerType = DownloadDangerType.BLOCKED_TOO_LARGE;
        blocked.isGrouped = true;
        assertEquals(ViewType.GENERIC, viewType(blocked));
    }

    @Test
    public void testGetViewTypeForItem_groupedItem() {
        OfflineItemListItem grouped = listItem(OfflineItemFilter.VIDEO, OfflineItemState.COMPLETE);
        grouped.isGrouped = true;
        assertEquals(ViewType.GROUP_CARD_ITEM, viewType(grouped));
    }

    @Test
    public void testGetViewTypeForItem_useGenericViewTypes() {
        int[] inProgressStates =
                new int[] {
                    OfflineItemState.IN_PROGRESS,
                    OfflineItemState.PAUSED,
                    OfflineItemState.INTERRUPTED,
                    OfflineItemState.PENDING,
                    OfflineItemState.FAILED
                };
        for (int state : inProgressStates) {
            assertEquals(
                    ViewType.IN_PROGRESS,
                    ListUtils.getViewTypeForItem(
                            listItem(OfflineItemFilter.VIDEO, state), mGenericConfig));
        }

        assertEquals(
                ViewType.GENERIC,
                ListUtils.getViewTypeForItem(
                        listItem(OfflineItemFilter.IMAGE, OfflineItemState.COMPLETE),
                        mGenericConfig));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SHOW_DOWNLOAD_SCANNING_STATE)
    public void testGetViewTypeForItem_scanningStateUsesInProgress() {
        OfflineItemListItem scanningVideo =
                listItem(OfflineItemFilter.VIDEO, OfflineItemState.IN_PROGRESS);
        scanningVideo.item.dangerType = DownloadDangerType.ASYNC_SCANNING;
        assertEquals(ViewType.IN_PROGRESS, viewType(scanningVideo));
    }

    @Test
    public void testGetViewTypeForItem_suggestedItems() {
        OfflineItemListItem suggestedPage =
                listItem(OfflineItemFilter.PAGE, OfflineItemState.COMPLETE);
        suggestedPage.item.isSuggested = true;
        assertEquals(ViewType.PREFETCH_ARTICLE, viewType(suggestedPage));

        OfflineItemListItem suggestedAudio =
                listItem(OfflineItemFilter.AUDIO, OfflineItemState.COMPLETE);
        suggestedAudio.item.isSuggested = true;
        assertEquals(ViewType.AUDIO, viewType(suggestedAudio));
    }

    @Test
    public void testGetViewTypeForItem_filtersAndSpanFullWidth() {
        assertEquals(
                ViewType.VIDEO,
                viewType(listItem(OfflineItemFilter.VIDEO, OfflineItemState.COMPLETE)));
        assertEquals(
                ViewType.IN_PROGRESS_VIDEO,
                viewType(listItem(OfflineItemFilter.VIDEO, OfflineItemState.IN_PROGRESS)));
        assertEquals(
                ViewType.IMAGE,
                viewType(listItem(OfflineItemFilter.IMAGE, OfflineItemState.COMPLETE)));

        OfflineItemListItem fullWidthImage =
                listItem(OfflineItemFilter.IMAGE, OfflineItemState.COMPLETE);
        fullWidthImage.spanFullWidth = true;
        assertEquals(ViewType.IMAGE_FULL_WIDTH, viewType(fullWidthImage));

        OfflineItemListItem inProgressImage =
                listItem(OfflineItemFilter.IMAGE, OfflineItemState.PAUSED);
        inProgressImage.spanFullWidth = true;
        assertEquals(ViewType.IN_PROGRESS_IMAGE, viewType(inProgressImage));

        assertEquals(
                ViewType.GENERIC,
                viewType(listItem(OfflineItemFilter.DOCUMENT, OfflineItemState.COMPLETE)));
        assertEquals(
                ViewType.IN_PROGRESS,
                viewType(listItem(OfflineItemFilter.OTHER, OfflineItemState.PENDING)));
    }

    @Test
    public void testCanGroup() {
        assertFalse(ListUtils.canGroup(null));
        assertFalse(ListUtils.canGroup(new PaginationListItem()));

        OfflineItem contentIndexed =
                createOfflineItem(LegacyHelpers.LEGACY_CONTENT_INDEX_NAMESPACE, "1");
        assertTrue(ListUtils.canGroup(new OfflineItemListItem(contentIndexed)));

        OfflineItem regularDownload =
                createOfflineItem(LegacyHelpers.LEGACY_DOWNLOAD_NAMESPACE, "2");
        assertFalse(ListUtils.canGroup(new OfflineItemListItem(regularDownload)));
    }

    @Test
    public void testGetSpanSize() {
        int spanCount = 3;

        OfflineItemListItem image = listItem(OfflineItemFilter.IMAGE, OfflineItemState.COMPLETE);
        assertEquals(1, ListUtils.getSpanSize(image, mDefaultConfig, spanCount));
        assertEquals(spanCount, ListUtils.getSpanSize(image, mGenericConfig, spanCount));

        OfflineItemListItem inProgressImage =
                listItem(OfflineItemFilter.IMAGE, OfflineItemState.IN_PROGRESS);
        assertEquals(1, ListUtils.getSpanSize(inProgressImage, mDefaultConfig, spanCount));

        OfflineItemListItem video = listItem(OfflineItemFilter.VIDEO, OfflineItemState.COMPLETE);
        assertEquals(spanCount, ListUtils.getSpanSize(video, mDefaultConfig, spanCount));
    }

    @Test
    public void testCompareFilterTypesTo() {
        assertEquals(0, ListUtils.compareFilterTypesTo(FilterType.VIDEOS, FilterType.VIDEOS));
        assertEquals(-1, ListUtils.compareFilterTypesTo(FilterType.NONE, FilterType.VIDEOS));
        assertEquals(1, ListUtils.compareFilterTypesTo(FilterType.PREFETCHED, FilterType.DOCUMENT));
    }

    @Test
    public void testCompareItemByDate() {
        OfflineItem morning = createOfflineItem("ns", "1");
        morning.creationTimeMs = makeTimestamp(2024, Calendar.JUNE, 15, 8, 0);

        OfflineItem evening = createOfflineItem("ns", "2");
        evening.creationTimeMs = makeTimestamp(2024, Calendar.JUNE, 15, 20, 0);

        OfflineItem previousDay = createOfflineItem("ns", "3");
        previousDay.creationTimeMs = makeTimestamp(2024, Calendar.JUNE, 14, 23, 59);

        assertEquals(0, ListUtils.compareItemByDate(morning, evening));
        assertTrue(ListUtils.compareItemByDate(morning, previousDay) < 0);
        assertTrue(ListUtils.compareItemByDate(previousDay, evening) > 0);
    }

    @Test
    public void testCompareItemByTimestamp() {
        OfflineItem older = createOfflineItem("ns", "1");
        older.creationTimeMs = 1000L;

        OfflineItem same = createOfflineItem("ns", "2");
        same.creationTimeMs = 1000L;

        OfflineItem newer = createOfflineItem("ns", "3");
        newer.creationTimeMs = 2000L;

        assertEquals(0, ListUtils.compareItemByTimestamp(older, same));
        assertTrue(ListUtils.compareItemByTimestamp(newer, older) < 0);
        assertTrue(ListUtils.compareItemByTimestamp(older, newer) > 0);
    }

    @Test
    public void testCompareItemByID_handlesNullsNamespacesAndIds() {
        OfflineItem nullIdA = new OfflineItem();
        nullIdA.id = null;
        OfflineItem nullIdB = new OfflineItem();
        nullIdB.id = null;
        OfflineItem nullNamespaceNullId = createOfflineItem(null, null);
        OfflineItem nullNamespaceIdA = createOfflineItem(null, "a");
        OfflineItem nsAlphaNullId = createOfflineItem("alpha", null);
        OfflineItem nsAlphaIdA = createOfflineItem("alpha", "a");
        OfflineItem nsAlphaIdB = createOfflineItem("alpha", "b");
        OfflineItem nsBetaIdA = createOfflineItem("beta", "a");

        assertEquals(0, ListUtils.compareItemByID(nullIdA, nullIdB));
        assertEquals(-1, ListUtils.compareItemByID(nullIdA, nsAlphaIdA));
        assertEquals(1, ListUtils.compareItemByID(nsAlphaIdA, nullIdA));

        assertEquals(-1, ListUtils.compareItemByID(nullNamespaceNullId, nullNamespaceIdA));
        assertEquals(-1, ListUtils.compareItemByID(nullNamespaceIdA, nsAlphaNullId));
        assertEquals(1, ListUtils.compareItemByID(nsAlphaNullId, nullNamespaceIdA));

        assertEquals(0, ListUtils.compareItemByID(nsAlphaIdA, createOfflineItem("alpha", "a")));
        assertTrue(ListUtils.compareItemByID(nsAlphaIdA, nsAlphaIdB) < 0);
        assertTrue(ListUtils.compareItemByID(nsAlphaIdB, nsBetaIdA) < 0);
    }

    private @ViewType int viewType(ListItem item) {
        return ListUtils.getViewTypeForItem(item, mDefaultConfig);
    }

    private static OfflineItemListItem listItem(
            @OfflineItemFilter int filter, @OfflineItemState int state) {
        OfflineItem item = createOfflineItem("test", "id");
        item.filter = filter;
        item.state = state;
        return new OfflineItemListItem(item);
    }

    private static OfflineItem createOfflineItem(String namespace, String id) {
        OfflineItem item = new OfflineItem();
        ContentId contentId = new ContentId();
        contentId.namespace = namespace;
        contentId.id = id;
        item.id = contentId;
        return item;
    }

    private static long makeTimestamp(int year, int month, int day, int hour, int minute) {
        Calendar calendar = Calendar.getInstance();
        calendar.clear();
        calendar.set(year, month, day, hour, minute, 0);
        return calendar.getTimeInMillis();
    }
}
