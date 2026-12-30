// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import android.app.Notification;

import androidx.test.filters.SmallTest;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.components.browser_ui.notifications.ThrottlingNotificationScheduler;
import org.chromium.components.offline_items_collection.ContentId;

import java.util.ArrayList;
import java.util.List;
import java.util.UUID;
import java.util.concurrent.atomic.AtomicReference;

/** Tests of {@link SystemDownloadNotifier}. */
@RunWith(BaseJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class SystemDownloadNotifierTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    private final SystemDownloadNotifier mSystemDownloadNotifier = new SystemDownloadNotifier();
    private RecordingDownloadNotificationService mDownloadNotificationService;

    @Mock DownloadManagerService mDownloadManagerService;
    @Mock DownloadForegroundServiceManager mDownloadForegroundServiceManager;

    private static class RecordingDownloadNotificationService
            extends MockDownloadNotificationService {
        private final List<Integer> mUpdatedNotificationIds = new ArrayList<>();

        @Override
        void updateNotification(int id, Notification notification) {
            ThreadUtils.assertOnUiThread();
            super.updateNotification(id, notification);
            mUpdatedNotificationIds.add(id);
        }

        List<Integer> getUpdatedNotificationIds() {
            ThreadUtils.assertOnUiThread();
            return new ArrayList<>(mUpdatedNotificationIds);
        }
    }

    @Before
    public void setUp() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    resetDownloadNotificationState();
                    DownloadManagerService.setDownloadManagerService(mDownloadManagerService);
                    mDownloadNotificationService = new RecordingDownloadNotificationService();
                    mDownloadNotificationService.setDownloadForegroundServiceManager(
                            mDownloadForegroundServiceManager);
                    mSystemDownloadNotifier.setDownloadNotificationService(
                            mDownloadNotificationService);
                });
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    resetDownloadNotificationState();
                    DownloadManagerService.setDownloadManagerService(null);
                });
    }

    private void resetDownloadNotificationState() {
        ThrottlingNotificationScheduler.getInstance().clear();
        DownloadSharedPreferenceHelper helper = DownloadSharedPreferenceHelper.getInstance();
        for (DownloadSharedPreferenceEntry entry : new ArrayList<>(helper.getEntries())) {
            helper.removeSharedPreferenceEntry(entry.id);
        }
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        prefs.removeKey(ChromePreferenceKeys.DOWNLOAD_PENDING_DOWNLOAD_NOTIFICATIONS);
        prefs.removeKey(ChromePreferenceKeys.DOWNLOAD_NEXT_DOWNLOAD_NOTIFICATION_ID);
    }

    private DownloadInfo getDownloadInfo(ContentId id) {
        return getDownloadInfoBuilder(id).build();
    }

    private DownloadInfo.Builder getDownloadInfoBuilder(ContentId id) {
        return new DownloadInfo.Builder()
                .setFileName("foo")
                .setFilePath("/path/to/foo")
                .setBytesReceived(100)
                .setDownloadGuid(UUID.randomUUID().toString())
                .setContentId(id);
    }

    private List<Integer> waitForNotifications(int numberOfNotifications) {
        AtomicReference<List<Integer>> notificationIds = new AtomicReference<>();
        CriteriaHelper.pollUiThread(
                () -> {
                    List<Integer> ids = mDownloadNotificationService.getUpdatedNotificationIds();
                    Criteria.checkThat(ids.size(), Matchers.is(numberOfNotifications));
                    notificationIds.set(ids);
                });
        return notificationIds.get();
    }

    /** Tests that a single notification update will be immediately processed */
    @Test
    @SmallTest
    @Feature({"Download"})
    public void testSingleNotification() {
        List<Integer> notificationIds =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            mSystemDownloadNotifier.notifyDownloadProgress(
                                    getDownloadInfo(new ContentId("download", "1")),
                                    100,
                                    /* canDownloadWhileMetered= */ true);
                            return mDownloadNotificationService.getUpdatedNotificationIds();
                        });
        Assert.assertEquals(1, notificationIds.size());
    }

    /**
     * Tests that consecutive progress notifications can be merged together, and will be handled in
     * order.
     */
    @Test
    @SmallTest
    @Feature({"Download"})
    public void testConsecutiveProgressNotifications() {
        DownloadInfo info = getDownloadInfo(new ContentId("download", "1"));
        List<Integer> initialNotificationIds =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            mSystemDownloadNotifier.notifyDownloadProgress(
                                    info, 100, /* canDownloadWhileMetered= */ true);
                            // Create 2 more progress updates on the same download and one of them
                            // will be skipped.
                            mSystemDownloadNotifier.notifyDownloadProgress(
                                    info, 100, /* canDownloadWhileMetered= */ true);
                            mSystemDownloadNotifier.notifyDownloadProgress(
                                    info, 100, /* canDownloadWhileMetered= */ true);
                            // Create a progress update from a new download, this should create a
                            // new notification.
                            mSystemDownloadNotifier.notifyDownloadProgress(
                                    getDownloadInfo(new ContentId("download", "2")),
                                    100,
                                    /* canDownloadWhileMetered= */ true);
                            return mDownloadNotificationService.getUpdatedNotificationIds();
                        });
        Assert.assertEquals(1, initialNotificationIds.size());
        int notificationId = initialNotificationIds.get(0);

        List<Integer> notificationIds = waitForNotifications(3);
        Assert.assertEquals(notificationId, notificationIds.get(0).intValue());
        Assert.assertEquals(notificationId, notificationIds.get(1).intValue());
        Assert.assertNotEquals(notificationId, notificationIds.get(2).intValue());
    }

    /** Tests that higher priority notification will be handled before progress notification. */
    @Test
    @SmallTest
    @Feature({"Download"})
    public void testNotificationWithDifferentPriorities() {
        DownloadInfo info = getDownloadInfo(new ContentId("download", "1"));
        List<Integer> initialNotificationIds =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            mSystemDownloadNotifier.notifyDownloadProgress(
                                    info, 100, /* canDownloadWhileMetered= */ true);
                            mSystemDownloadNotifier.notifyDownloadProgress(
                                    info, 100, /* canDownloadWhileMetered= */ true);
                            mSystemDownloadNotifier.notifyDownloadSuccessful(
                                    getDownloadInfo(new ContentId("download", "2")),
                                    1,
                                    /* canResolve= */ true,
                                    /* isSupportedMimeType= */ true);
                            return mDownloadNotificationService.getUpdatedNotificationIds();
                        });
        Assert.assertEquals(1, initialNotificationIds.size());
        int notificationId = initialNotificationIds.get(0);

        // The second notification should come from the 2nd download, as it has higher priority.
        List<Integer> notificationIds = waitForNotifications(3);
        Assert.assertEquals(notificationId, notificationIds.get(0).intValue());
        Assert.assertNotEquals(notificationId, notificationIds.get(1).intValue());
        Assert.assertEquals(notificationId, notificationIds.get(2).intValue());
    }
}
