// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import static org.mockito.Mockito.when;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.profile_metrics.BrowserProfileType;

/** Unit tests for {@link DownloadMetrics}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DownloadMetricsUnitTest {
    private static final String OPEN_SOURCE_HISTOGRAM = "Android.DownloadPage.OpenSource";
    private static final String PER_PROFILE_TYPE_HISTOGRAM =
            "Download.OpenDownloads.PerProfileType";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Tab mTab;
    @Mock private Profile mProfile;

    @Test
    public void testRecordDownloadPageOpen_OpenedWebUi_SkipsPerProfileType() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(OPEN_SOURCE_HISTOGRAM, DownloadOpenSource.MENU)
                        .expectNoRecords(PER_PROFILE_TYPE_HISTOGRAM)
                        .build();

        DownloadMetrics.recordDownloadPageOpen(
                DownloadOpenSource.MENU, mTab, /* openedWebUi= */ true);

        watcher.assertExpected();
    }

    @Test
    public void testRecordDownloadPageOpen_NativeDownloadHome_RecordsBoth() {
        when(mTab.getProfile()).thenReturn(mProfile);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(OPEN_SOURCE_HISTOGRAM, DownloadOpenSource.MENU)
                        .expectIntRecord(PER_PROFILE_TYPE_HISTOGRAM, BrowserProfileType.REGULAR)
                        .build();

        DownloadMetrics.recordDownloadPageOpen(
                DownloadOpenSource.MENU, mTab, /* openedWebUi= */ false);

        watcher.assertExpected();
    }
}
