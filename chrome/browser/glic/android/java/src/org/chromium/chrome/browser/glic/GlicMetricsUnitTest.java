// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic;

import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.profiles.Profile;

/** Unit tests for {@link GlicMetrics}. */
@RunWith(BaseRobolectricTestRunner.class)
public class GlicMetricsUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Profile mConsumerProfile;
    @Mock private Profile mEnterpriseProfile;
    @Mock private GlicMetrics.Natives mGlicMetricsJni;

    @Before
    public void setUp() {
        GlicMetricsJni.setInstanceForTesting(mGlicMetricsJni);
    }

    @Test
    public void testRecordEntryPointClick_consumerOther() {
        when(mGlicMetricsJni.getMetricsInfix(mConsumerProfile)).thenReturn("Consumer");
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK)
                        .expectIntRecord(
                                "Glic.Consumer.EntryPoint.Click.Other",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK)
                        .expectNoRecords("Glic.Enterprise.EntryPoint.Click.Other")
                        .build();

        GlicMetrics.recordEntryPointClick(
                mConsumerProfile,
                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK,
                /* isNtp= */ false);

        watcher.assertExpected();
    }

    @Test
    public void testRecordEntryPointClick_enterpriseNtp() {
        when(mGlicMetricsJni.getMetricsInfix(mEnterpriseProfile)).thenReturn("Enterprise");
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Glic.EntryPoint.Click.Ntp",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_PAGE)
                        .expectIntRecord(
                                "Glic.Enterprise.EntryPoint.Click.Ntp",
                                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_PAGE)
                        .expectNoRecords("Glic.Consumer.EntryPoint.Click.Ntp")
                        .build();

        GlicMetrics.recordEntryPointClick(
                mEnterpriseProfile,
                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_PAGE,
                /* isNtp= */ true);

        watcher.assertExpected();
    }

    @Test
    public void testRecordWebContentsContextMenuResult_nullProfileFallsBackToConsumer() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Glic.WebContentsContextMenu.Image", 1)
                        .expectIntRecord("Glic.Consumer.WebContentsContextMenu.Image", 1)
                        .expectNoRecords("Glic.Enterprise.WebContentsContextMenu.Image")
                        .build();

        GlicMetrics.recordWebContentsContextMenuResult(
                /* profile= */ null, GlicInvocationSource.SHARED_IMAGE, /* executed= */ true);

        watcher.assertExpected();
    }

    @Test
    public void testRecordWebContentsContextMenuResult_enterpriseExecuted() {
        when(mGlicMetricsJni.getMetricsInfix(mEnterpriseProfile)).thenReturn("Enterprise");
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Glic.WebContentsContextMenu.Link", 1)
                        .expectIntRecord("Glic.Enterprise.WebContentsContextMenu.Link", 1)
                        .expectNoRecords("Glic.Consumer.WebContentsContextMenu.Link")
                        .build();

        GlicMetrics.recordWebContentsContextMenuResult(
                mEnterpriseProfile,
                GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK,
                /* executed= */ true);

        watcher.assertExpected();
    }

    @Test
    public void testRecordSendSelectedTextSucceeded_enterprise() {
        when(mGlicMetricsJni.getMetricsInfix(mEnterpriseProfile)).thenReturn("Enterprise");
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Glic.EntryPoint.SendSelectedTextSucceeded", true)
                        .expectBooleanRecord(
                                "Glic.Enterprise.EntryPoint.SendSelectedTextSucceeded", true)
                        .expectNoRecords("Glic.Consumer.EntryPoint.SendSelectedTextSucceeded")
                        .build();

        GlicMetrics.recordSendSelectedTextSucceeded(mEnterpriseProfile, /* succeeded= */ true);

        watcher.assertExpected();
    }
}
