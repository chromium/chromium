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

import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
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
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_DOWNLOADS)
    public void testRecordDownloadPageOpen_DesktopWebUiEnabled_SkipsPerProfileType() {
        DeviceInfo.setIsDesktopForTesting(true);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(OPEN_SOURCE_HISTOGRAM, DownloadOpenSource.MENU)
                        .expectNoRecords(PER_PROFILE_TYPE_HISTOGRAM)
                        .build();

        DownloadMetrics.recordDownloadPageOpen(DownloadOpenSource.MENU, mTab);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_DOWNLOADS)
    public void testRecordDownloadPageOpen_NonDesktop_RecordsBoth() {
        DeviceInfo.setIsDesktopForTesting(false);
        assertRecordsBoth();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_DESKTOP_WEB_UI_DOWNLOADS)
    public void testRecordDownloadPageOpen_FeatureDisabled_RecordsBoth() {
        DeviceInfo.setIsDesktopForTesting(true);
        assertRecordsBoth();
    }

    private void assertRecordsBoth() {
        when(mTab.getProfile()).thenReturn(mProfile);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(OPEN_SOURCE_HISTOGRAM, DownloadOpenSource.MENU)
                        .expectIntRecord(PER_PROFILE_TYPE_HISTOGRAM, BrowserProfileType.REGULAR)
                        .build();

        DownloadMetrics.recordDownloadPageOpen(DownloadOpenSource.MENU, mTab);

        watcher.assertExpected();
    }
}
