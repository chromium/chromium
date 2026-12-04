// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download.home.list;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assume.assumeTrue;

import android.content.Context;
import android.content.pm.PackageManager;
import android.content.res.Resources;
import android.text.format.DateUtils;
import android.text.format.Formatter;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Shadows;
import org.robolectric.shadows.ShadowPackageManager;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.download.home.filter.Filters;
import org.chromium.chrome.browser.download.internal.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.components.download.DownloadDangerType;
import org.chromium.components.offline_items_collection.ContentId;
import org.chromium.components.offline_items_collection.FailState;
import org.chromium.components.offline_items_collection.OfflineItem;
import org.chromium.components.offline_items_collection.OfflineItemFilter;
import org.chromium.components.offline_items_collection.OfflineItemState;

import java.util.Calendar;
import java.util.Date;

/** Unit tests for the UiUtils class. */
@RunWith(BaseRobolectricTestRunner.class)
public class UiUtilsTest {
    private Context mContext;
    private ShadowPackageManager mShadowPackageManager;

    @Before
    public void setUp() {
        mContext = ContextUtils.getApplicationContext();
        mShadowPackageManager = Shadows.shadowOf(mContext.getPackageManager());
    }

    @Test
    public void testCanShare_completeLegacyDownload_returnsTrue() {
        assertTrue(
                UiUtils.canShare(
                        createOfflineItem(
                                new ContentId("LEGACY_DOWNLOAD", "A"), OfflineItemState.COMPLETE)));
    }

    @Test
    public void testCanShare_completeLegacyOfflinePage_returnsTrue() {
        assertTrue(
                UiUtils.canShare(
                        createOfflineItem(
                                new ContentId("LEGACY_OFFLINE_PAGE", "A"),
                                OfflineItemState.COMPLETE)));
    }

    @Test
    public void testCanShare_pendingDownload_returnsFalse() {
        assertFalse(
                UiUtils.canShare(
                        createOfflineItem(
                                new ContentId("LEGACY_DOWNLOAD", "A"), OfflineItemState.PENDING)));
    }

    @Test
    public void testCanShare_nonLegacyDownload_returnsFalse() {
        assertFalse(
                UiUtils.canShare(
                        createOfflineItem(new ContentId("test", "A"), OfflineItemState.COMPLETE)));
    }

    @Test
    public void testCanShare_isAutomotive_returnsFalse() {
        mShadowPackageManager.setSystemFeature(
                PackageManager.FEATURE_AUTOMOTIVE, /* supported= */ true);
        assertFalse(
                UiUtils.canShare(
                        createOfflineItem(
                                new ContentId("LEGACY_DOWNLOAD", "A"), OfflineItemState.COMPLETE)));
    }

    @Test
    public void testCanShare_dangerousDownload_returnsFalse() {
        OfflineItem item =
                createOfflineItem(new ContentId("LEGACY_DOWNLOAD", "A"), OfflineItemState.COMPLETE);
        item.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        assertFalse(UiUtils.canShare(item));
    }

    @Test
    public void testGetChipContentDescription_mapsEachFilterToItsPlural() {
        Resources res = mContext.getResources();
        assertEquals(
                res.getQuantityString(R.plurals.accessibility_download_manager_ui_all, 3, 3),
                UiUtils.getChipContentDescription(res, Filters.FilterType.NONE, 3));
        assertEquals(
                res.getQuantityString(R.plurals.accessibility_download_manager_ui_video, 3, 3),
                UiUtils.getChipContentDescription(res, Filters.FilterType.VIDEOS, 3));
        assertEquals(
                res.getQuantityString(R.plurals.accessibility_download_manager_ui_audio, 3, 3),
                UiUtils.getChipContentDescription(res, Filters.FilterType.MUSIC, 3));
        assertEquals(
                res.getQuantityString(R.plurals.accessibility_download_manager_ui_images, 3, 3),
                UiUtils.getChipContentDescription(res, Filters.FilterType.IMAGES, 3));
        assertEquals(
                res.getQuantityString(R.plurals.accessibility_download_manager_ui_pages, 3, 3),
                UiUtils.getChipContentDescription(res, Filters.FilterType.SITES, 3));
        assertEquals(
                res.getQuantityString(R.plurals.accessibility_download_manager_ui_other, 3, 3),
                UiUtils.getChipContentDescription(res, Filters.FilterType.OTHER, 3));
    }

    @Test
    public void testGeneratePrefetchTimestamp_sameDayClampsToAtLeastOneHour() {
        long now = System.currentTimeMillis();
        Date oneMinuteAgo = new Date(now - DateUtils.MINUTE_IN_MILLIS);
        assumeSameDay(now, oneMinuteAgo.getTime());

        assertEquals(
                mContext.getResources().getQuantityString(R.plurals.download_manager_n_hours, 1, 1),
                UiUtils.generatePrefetchTimestamp(oneMinuteAgo).toString());
    }

    @Test
    public void testGeneratePrefetchTimestamp_sameDayReportsElapsedHours() {
        long now = System.currentTimeMillis();
        Date threeHoursAgo = new Date(now - 3 * DateUtils.HOUR_IN_MILLIS);
        assumeSameDay(now, threeHoursAgo.getTime());

        assertEquals(
                mContext.getResources().getQuantityString(R.plurals.download_manager_n_hours, 3, 3),
                UiUtils.generatePrefetchTimestamp(threeHoursAgo).toString());
    }

    @Test
    public void testGeneratePrefetchTimestamp_otherDayShowsDate() {
        Date lastWeek = new Date(System.currentTimeMillis() - 7 * DateUtils.DAY_IN_MILLIS);
        assertEquals(
                DateUtils.formatDateTime(mContext, lastWeek.getTime(), DateUtils.FORMAT_SHOW_YEAR),
                UiUtils.generatePrefetchTimestamp(lastWeek).toString());
    }

    @Test
    public void testGenerateGenericCaption_dangerousDownloadShowsBlockedWarning() {
        OfflineItem item = createItem(OfflineItemState.COMPLETE);
        item.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        item.totalSizeBytes = 1024;
        assertEquals(
                mContext.getString(R.string.download_manager_dangerous_blocked),
                UiUtils.generateGenericCaption(item).toString());
    }

    @Test
    public void testGenerateGenericCaption_sensitiveBlockedDownloadShowsBlockedMessage() {
        OfflineItem item = createItem(OfflineItemState.FAILED);
        item.failState = FailState.FILE_BLOCKED;
        item.dangerType = DownloadDangerType.BLOCKED_TOO_LARGE;
        assertEquals(
                mContext.getString(R.string.download_message_single_download_blocked),
                UiUtils.generateGenericCaption(item).toString());
    }

    @Test
    public void testGenerateGenericCaption_noUrlAndNoSizeIsEmpty() {
        OfflineItem item = createItem(OfflineItemState.COMPLETE);
        item.totalSizeBytes = 0;
        assertEquals("", UiUtils.generateGenericCaption(item).toString());
    }

    @Test
    public void testGenerateGenericCaption_noUrlShowsOnlySize() {
        OfflineItem item = createItem(OfflineItemState.COMPLETE);
        item.totalSizeBytes = 2048;
        assertEquals(
                Formatter.formatFileSize(mContext, 2048),
                UiUtils.generateGenericCaption(item).toString());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SHOW_DOWNLOAD_SCANNING_STATE)
    public void testFormatGenericItemTitle_abbreviatesLongNamesKeepingExtension() {
        OfflineItem item = createItem(OfflineItemState.IN_PROGRESS);
        item.title = "a_really_long_file_name_that_does_not_fit_in_a_row.pdf";

        String title = UiUtils.formatGenericItemTitle(item).toString();

        assertTrue(title, title.length() < item.title.length());
        assertTrue(title, title.endsWith(".pdf"));
        assertTrue(title, title.startsWith("a_really_long"));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SHOW_DOWNLOAD_SCANNING_STATE)
    public void testFormatGenericItemTitle_shortNameUnchanged() {
        OfflineItem item = createItem(OfflineItemState.COMPLETE);
        item.title = "photo.jpg";
        assertEquals("photo.jpg", UiUtils.formatGenericItemTitle(item).toString());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SHOW_DOWNLOAD_SCANNING_STATE)
    public void testFormatGenericItemTitle_scanningItemUsesScanningTitle() {
        OfflineItem item = createScanningItem();
        item.title = "photo.jpg";
        assertEquals(
                mContext.getString(R.string.download_manager_async_scanning_title, "photo.jpg"),
                UiUtils.formatGenericItemTitle(item).toString());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SHOW_DOWNLOAD_SCANNING_STATE)
    public void testShouldShowScanningStateOnUI_requiresFeature() {
        assertFalse(UiUtils.shouldShowScanningStateOnUI(createScanningItem()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SHOW_DOWNLOAD_SCANNING_STATE)
    public void testShouldShowScanningStateOnUI_requiresInProgressAndAsyncScanning() {
        assertTrue(UiUtils.shouldShowScanningStateOnUI(createScanningItem()));

        OfflineItem paused = createScanningItem();
        paused.state = OfflineItemState.PAUSED;
        assertFalse(UiUtils.shouldShowScanningStateOnUI(paused));

        OfflineItem notScanning = createScanningItem();
        notScanning.dangerType = DownloadDangerType.NOT_DANGEROUS;
        assertFalse(UiUtils.shouldShowScanningStateOnUI(notScanning));
    }

    @Test
    public void testCanHaveThumbnails_onlyForVisualMediaFilters() {
        assertTrue(UiUtils.canHaveThumbnails(createItemWithFilter(OfflineItemFilter.PAGE)));
        assertTrue(UiUtils.canHaveThumbnails(createItemWithFilter(OfflineItemFilter.VIDEO)));
        assertTrue(UiUtils.canHaveThumbnails(createItemWithFilter(OfflineItemFilter.IMAGE)));
        assertTrue(UiUtils.canHaveThumbnails(createItemWithFilter(OfflineItemFilter.AUDIO)));
        assertFalse(UiUtils.canHaveThumbnails(createItemWithFilter(OfflineItemFilter.DOCUMENT)));
        assertFalse(UiUtils.canHaveThumbnails(createItemWithFilter(OfflineItemFilter.OTHER)));
    }

    @Test
    public void testCanHaveThumbnails_dangerousImageHasNoThumbnail() {
        OfflineItem item = createItemWithFilter(OfflineItemFilter.IMAGE);
        item.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        assertFalse(UiUtils.canHaveThumbnails(item));
    }

    @Test
    public void testGetIconColorForItem_dangerousUsesErrorTint() {
        OfflineItem item = createItem(OfflineItemState.COMPLETE);
        assertEquals(R.color.default_icon_color_tint_list, UiUtils.getIconColorForItem(item));

        item.dangerType = DownloadDangerType.DANGEROUS_CONTENT;
        assertEquals(R.color.error_icon_color_tint_list, UiUtils.getIconColorForItem(item));

        // Cancelled dangerous downloads are no longer shown as dangerous.
        item.state = OfflineItemState.CANCELLED;
        assertEquals(R.color.default_icon_color_tint_list, UiUtils.getIconColorForItem(item));
    }

    @Test
    public void testGetMediaPlayIconForPrefetchCards_onlyForPlayableMedia() {
        assertEquals(
                R.drawable.ic_play_circle_filled_24dp,
                UiUtils.getMediaPlayIconForPrefetchCards(
                        createItemWithFilter(OfflineItemFilter.VIDEO)));
        assertEquals(
                R.drawable.ic_play_circle_filled_24dp,
                UiUtils.getMediaPlayIconForPrefetchCards(
                        createItemWithFilter(OfflineItemFilter.AUDIO)));
        assertEquals(
                0,
                UiUtils.getMediaPlayIconForPrefetchCards(
                        createItemWithFilter(OfflineItemFilter.IMAGE)));
    }

    private static void assumeSameDay(long a, long b) {
        Calendar ca = Calendar.getInstance();
        ca.setTimeInMillis(a);
        Calendar cb = Calendar.getInstance();
        cb.setTimeInMillis(b);
        assumeTrue(
                ca.get(Calendar.YEAR) == cb.get(Calendar.YEAR)
                        && ca.get(Calendar.DAY_OF_YEAR) == cb.get(Calendar.DAY_OF_YEAR));
    }

    private static OfflineItem createScanningItem() {
        OfflineItem item = createItem(OfflineItemState.IN_PROGRESS);
        item.dangerType = DownloadDangerType.ASYNC_SCANNING;
        return item;
    }

    private static OfflineItem createItemWithFilter(@OfflineItemFilter int filter) {
        OfflineItem item = createItem(OfflineItemState.COMPLETE);
        item.filter = filter;
        return item;
    }

    private static OfflineItem createItem(@OfflineItemState int state) {
        OfflineItem item = createOfflineItem(new ContentId("test", "A"), state);
        item.title = "file.txt";
        assertNull(item.url);
        return item;
    }

    private static OfflineItem createOfflineItem(ContentId id, @OfflineItemState int state) {
        OfflineItem item = new OfflineItem();
        item.id = id;
        item.state = state;
        return item;
    }
}
