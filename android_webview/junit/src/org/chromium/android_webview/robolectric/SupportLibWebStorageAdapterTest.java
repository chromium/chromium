// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.robolectric;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verify;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.android_webview.AwQuotaManagerBridge;
import org.chromium.android_webview.AwQuotaManagerBridge.BrowsingDataSite;
import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.build.annotations.Nullable;
import org.chromium.support_lib_boundary.WebStorageBoundaryInterface.BrowsingDataSiteField;
import org.chromium.support_lib_boundary.WebStorageBoundaryInterface.DeleteBrowsingDataOptionsField;
import org.chromium.support_lib_glue.SupportLibWebStorageAdapter;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.Executor;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.BiConsumer;
import java.util.function.Consumer;

/** Tests for {@link SupportLibWebStorageAdapter}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SupportLibWebStorageAdapterTest {
    private AwQuotaManagerBridge mMockQuotaManagerBridge;
    private SupportLibWebStorageAdapter mAdapter;

    @Before
    public void setUp() {
        mMockQuotaManagerBridge = mock(AwQuotaManagerBridge.class);
        mAdapter = new SupportLibWebStorageAdapter(mMockQuotaManagerBridge);
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testDeleteBrowsingDataWithOptions_Defaults() {
        List<Runnable> executedTasks = new ArrayList<>();
        Executor recordingExecutor = executedTasks::add;
        AtomicBoolean doneCalled = new AtomicBoolean();

        doAnswer(
                        invocation -> {
                            Callback<Boolean> callback = invocation.getArgument(4);
                            callback.onResult(true);
                            return null;
                        })
                .when(mMockQuotaManagerBridge)
                .deleteBrowsingDataWithOptions(any(), anyBoolean(), anyLong(), anyLong(), any());

        mAdapter.deleteBrowsingData(
                optionsConsumer -> {}, recordingExecutor, () -> doneCalled.set(true));

        verify(mMockQuotaManagerBridge)
                .deleteBrowsingDataWithOptions(
                        eq(Collections.emptySet()), eq(true), eq(0L), eq(Long.MAX_VALUE), any());
        Assert.assertFalse(doneCalled.get());
        Assert.assertEquals(1, executedTasks.size());
        executedTasks.get(0).run();
        Assert.assertTrue(doneCalled.get());
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testDeleteBrowsingDataWithOptions_IncludedSitesAndTimeRange() {
        Set<String> included = Set.of("example.com", "foo.org");
        mAdapter.deleteBrowsingData(
                optionsConsumer -> {
                    optionsConsumer.accept(DeleteBrowsingDataOptionsField.INCLUDED_SITES, included);
                    optionsConsumer.accept(
                            DeleteBrowsingDataOptionsField.START_TIME_MILLIS, 1_000L);
                    optionsConsumer.accept(DeleteBrowsingDataOptionsField.END_TIME_MILLIS, 5_000L);
                },
                Runnable::run,
                () -> {});

        verify(mMockQuotaManagerBridge)
                .deleteBrowsingDataWithOptions(
                        eq(included), eq(false), eq(1_000L), eq(5_000L), any());
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testDeleteBrowsingDataWithOptions_ExcludedSites() {
        Set<String> excluded = Set.of("example.org");
        mAdapter.deleteBrowsingData(
                optionsConsumer -> {
                    optionsConsumer.accept(
                            DeleteBrowsingDataOptionsField.INCLUDED_SITES, Collections.emptySet());
                    optionsConsumer.accept(DeleteBrowsingDataOptionsField.EXCLUDED_SITES, excluded);
                },
                Runnable::run,
                () -> {});

        verify(mMockQuotaManagerBridge)
                .deleteBrowsingDataWithOptions(
                        eq(excluded), eq(true), eq(0L), eq(Long.MAX_VALUE), any());
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testDeleteBrowsingDataWithOptions_BothIncludedAndExcludedThrows() {
        Assert.assertThrows(
                IllegalStateException.class,
                () ->
                        mAdapter.deleteBrowsingData(
                                optionsConsumer -> {
                                    optionsConsumer.accept(
                                            DeleteBrowsingDataOptionsField.INCLUDED_SITES,
                                            Set.of("example.com"));
                                    optionsConsumer.accept(
                                            DeleteBrowsingDataOptionsField.EXCLUDED_SITES,
                                            Set.of("example.org"));
                                },
                                Runnable::run,
                                () -> {}));
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testDeleteBrowsingDataWithOptions_UnknownNegativeKeyThrows() {
        Assert.assertThrows(
                UnsupportedOperationException.class,
                () ->
                        mAdapter.deleteBrowsingData(
                                optionsConsumer -> optionsConsumer.accept(-1, "mandatory"),
                                Runnable::run,
                                () -> {}));
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testDeleteBrowsingDataWithOptions_UnknownPositiveKeyIgnored() {
        mAdapter.deleteBrowsingData(
                optionsConsumer -> optionsConsumer.accept(999, "optional"),
                Runnable::run,
                () -> {});

        verify(mMockQuotaManagerBridge)
                .deleteBrowsingDataWithOptions(
                        eq(Collections.emptySet()), eq(true), eq(0L), eq(Long.MAX_VALUE), any());
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testDeleteBrowsingDataWithOptions_InvalidValueTypesThrow() {
        Assert.assertThrows(
                IllegalArgumentException.class,
                () ->
                        mAdapter.deleteBrowsingData(
                                optionsConsumer ->
                                        optionsConsumer.accept(
                                                DeleteBrowsingDataOptionsField.INCLUDED_SITES,
                                                "not-a-set"),
                                Runnable::run,
                                () -> {}));
        Assert.assertThrows(
                IllegalArgumentException.class,
                () ->
                        mAdapter.deleteBrowsingData(
                                optionsConsumer ->
                                        optionsConsumer.accept(
                                                DeleteBrowsingDataOptionsField.EXCLUDED_SITES,
                                                "not-a-set"),
                                Runnable::run,
                                () -> {}));
        Assert.assertThrows(
                IllegalArgumentException.class,
                () ->
                        mAdapter.deleteBrowsingData(
                                optionsConsumer ->
                                        optionsConsumer.accept(
                                                DeleteBrowsingDataOptionsField.START_TIME_MILLIS,
                                                123),
                                Runnable::run,
                                () -> {}));
        Assert.assertThrows(
                IllegalArgumentException.class,
                () ->
                        mAdapter.deleteBrowsingData(
                                optionsConsumer ->
                                        optionsConsumer.accept(
                                                DeleteBrowsingDataOptionsField.END_TIME_MILLIS,
                                                "not-a-long"),
                                Runnable::run,
                                () -> {}));
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testGetBrowsingDataSites_SerializesSitesOnExecutor() {
        List<Runnable> executedTasks = new ArrayList<>();
        Executor recordingExecutor = executedTasks::add;

        doAnswer(
                        invocation -> {
                            Callback<List<BrowsingDataSite>> callback = invocation.getArgument(0);
                            callback.onResult(
                                    List.of(
                                            new BrowsingDataSite("example.com", 4096L),
                                            new BrowsingDataSite("example.org", 0L)));
                            return null;
                        })
                .when(mMockQuotaManagerBridge)
                .getBrowsingDataSites(any());

        AtomicReference<Consumer<BiConsumer<@BrowsingDataSiteField Integer, @Nullable Object>>>
                received = new AtomicReference<>();
        mAdapter.getBrowsingDataSites(recordingExecutor, received::set);

        Assert.assertNull(received.get());
        Assert.assertEquals(1, executedTasks.size());
        executedTasks.get(0).run();

        Consumer<BiConsumer<@BrowsingDataSiteField Integer, @Nullable Object>> resultStream =
                received.get();
        Assert.assertNotNull(resultStream);

        Map<String, Long> deserialized = new HashMap<>();
        AtomicReference<String> currentSite = new AtomicReference<>();
        AtomicReference<Long> currentSize = new AtomicReference<>();
        resultStream.accept(
                (key, value) -> {
                    switch (key) {
                        case BrowsingDataSiteField.SITE:
                            currentSite.set((String) value);
                            break;
                        case BrowsingDataSiteField.STORAGE_SIZE_BYTES:
                            currentSize.set((Long) value);
                            break;
                        case BrowsingDataSiteField.END_OF_OBJECT:
                            Assert.assertNull(value);
                            Assert.assertNotNull(currentSite.get());
                            Assert.assertNotNull(currentSize.get());
                            deserialized.put(
                                    currentSite.getAndSet(null), currentSize.getAndSet(null));
                            break;
                        default:
                            Assert.fail("Unexpected field key: " + key);
                    }
                });
        Assert.assertNull(currentSite.get());
        Assert.assertNull(currentSize.get());
        Assert.assertEquals(Map.of("example.com", 4096L, "example.org", 0L), deserialized);
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testGetBrowsingDataSites_EmptyList() {
        doAnswer(
                        invocation -> {
                            Callback<List<BrowsingDataSite>> callback = invocation.getArgument(0);
                            callback.onResult(Collections.emptyList());
                            return null;
                        })
                .when(mMockQuotaManagerBridge)
                .getBrowsingDataSites(any());

        AtomicReference<Consumer<BiConsumer<@BrowsingDataSiteField Integer, @Nullable Object>>>
                received = new AtomicReference<>();
        mAdapter.getBrowsingDataSites(Runnable::run, received::set);

        Assert.assertNotNull(received.get());
        AtomicBoolean anyFieldEmitted = new AtomicBoolean();
        received.get().accept((key, value) -> anyFieldEmitted.set(true));
        Assert.assertFalse(anyFieldEmitted.get());
    }
}
