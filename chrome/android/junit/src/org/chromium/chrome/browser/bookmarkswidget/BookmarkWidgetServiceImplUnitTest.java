// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarkswidget;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Application;
import android.content.Context;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.BookmarkModelObserver;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.favicon.LargeIconBridgeJni;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.url.GURL;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link BookmarkWidgetServiceImpl} multi-profile lifecycle safety. */
@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkWidgetServiceImplUnitTest {
    private static final int WIDGET_ID = 7;
    private static final long NATIVE_BRIDGE_PTR = 101L;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ChromeBrowserInitializer mChromeBrowserInitializer;
    @Mock private LargeIconBridge.Natives mLargeIconBridgeJni;
    @Mock private BookmarkModel mBookmarkModel;
    @Captor private ArgumentCaptor<BookmarkModelObserver> mBookmarkObserverCaptor;
    @Captor private ArgumentCaptor<Runnable> mLoadCallbackCaptor;

    private Context mContext;
    private TestProfile mDefaultProfile;
    private TestProfile mSecondaryProfile;
    private BookmarkWidgetServiceImpl.BookmarkAdapter mAdapter;
    private ExecutorService mBackgroundExecutor;

    @Before
    public void setUp() {
        mContext = ApplicationProvider.getApplicationContext();
        ChromeBrowserInitializer.setForTesting(mChromeBrowserInitializer);
        LargeIconBridgeJni.setInstanceForTesting(mLargeIconBridgeJni);
        BookmarkModel.setInstanceForTesting(mBookmarkModel);
        mDefaultProfile = TestProfile.createRegular("Default");
        mSecondaryProfile = TestProfile.createRegular("Profile 1");
        UserPrefs.setPrefServiceForTesting(mSecondaryProfile, PrefService.createForTesting());
        ProfileManager.setLastUsedProfileForTesting(mSecondaryProfile);
        mBackgroundExecutor = Executors.newSingleThreadExecutor();
    }

    @After
    public void tearDown() throws InterruptedException {
        if (mAdapter != null) {
            mAdapter.onDestroy();
            ShadowLooper.idleMainLooper();
        }
        mBackgroundExecutor.shutdownNow();
        mBackgroundExecutor.awaitTermination(/* timeout= */ 2, TimeUnit.SECONDS);
        ProfileManager.resetForTesting();
    }

    @Test
    public void testOnProfileDestroyed_tearsDownResourcesAndIgnoresUnrelatedProfile() {
        createBoundAdapter();
        verify(mBookmarkModel).addObserver(mBookmarkObserverCaptor.capture());

        // Destroying an unrelated profile must not tear down the bound profile's resources.
        ProfileManager.onProfileDestroyed(mDefaultProfile);
        verify(mLargeIconBridgeJni, never()).destroy(anyLong());
        verify(mBookmarkModel, never()).removeObserver(any());

        // Destroying the bound profile removes observers and destroys LargeIconBridge once.
        ProfileManager.onProfileDestroyed(mSecondaryProfile);
        verify(mBookmarkModel, times(1)).removeObserver(mBookmarkObserverCaptor.getValue());
        verify(mLargeIconBridgeJni, times(1)).destroy(NATIVE_BRIDGE_PTR);

        // Post-teardown refresh returns empty and must not broadcast a refreshWidget storm.
        shadowOf((Application) mContext).clearBroadcastIntents();
        mAdapter.onDataSetChanged();
        mAdapter.onSystemNightModeChanged();
        assertEquals(0, mAdapter.getCount());
        ShadowLooper.idleMainLooper();
        assertTrue(shadowOf((Application) mContext).getBroadcastIntents().isEmpty());
        verify(mBookmarkModel, never()).finishLoadingBookmarkModel(any());

        // Later onDestroy() must be idempotent and not double-destroy native resources.
        mAdapter.onDestroy();
        ShadowLooper.idleMainLooper();
        verify(mLargeIconBridgeJni, times(1)).destroy(NATIVE_BRIDGE_PTR);
        verify(mBookmarkModel, times(1)).removeObserver(mBookmarkObserverCaptor.getValue());
    }

    @Test
    public void testOnProfileDestroyed_cancelsInFlightLoadWithoutDeadlock() throws Exception {
        CountDownLatch loadStarted = new CountDownLatch(1);
        doAnswer(
                        invocation -> {
                            loadStarted.countDown();
                            return false;
                        })
                .when(mBookmarkModel)
                .finishLoadingBookmarkModel(any());
        createBoundAdapter();

        Future<?> refreshFuture = mBackgroundExecutor.submit(() -> mAdapter.onDataSetChanged());
        awaitLatchDrainingMainLooper(loadStarted);
        verify(mBookmarkModel).finishLoadingBookmarkModel(mLoadCallbackCaptor.capture());

        ProfileManager.onProfileDestroyed(mSecondaryProfile);
        refreshFuture.get(/* timeout= */ 2, TimeUnit.SECONDS);
        assertEquals(0, mAdapter.getCount());

        mLoadCallbackCaptor.getValue().run();
        verify(mBookmarkModel, never()).getDefaultBookmarkFolder();
    }

    @Test
    public void testOnProfileDestroyed_unblocksInFlightFaviconLoad() throws Exception {
        CountDownLatch faviconStarted = new CountDownLatch(1);
        doAnswer(
                        invocation -> {
                            faviconStarted.countDown();
                            return true;
                        })
                .when(mLargeIconBridgeJni)
                .getLargeIconForURL(anyLong(), any(), any(), anyInt(), anyInt(), any());
        createBoundAdapter();

        Future<Object> faviconFuture =
                mBackgroundExecutor.submit(
                        () -> mAdapter.loadFavicon(new GURL("https://example.com")));
        awaitLatchDrainingMainLooper(faviconStarted);

        ProfileManager.onProfileDestroyed(mSecondaryProfile);
        assertNull(faviconFuture.get(/* timeout= */ 2, TimeUnit.SECONDS));

        // Post-teardown favicon fetch returns null without calling into destroyed native bridge.
        CountDownLatch postTeardownDone = new CountDownLatch(1);
        AtomicReference<Object> postTeardownResult = new AtomicReference<>(new Object());
        mBackgroundExecutor.submit(
                () -> {
                    postTeardownResult.set(mAdapter.loadFavicon(new GURL("https://example.org")));
                    postTeardownDone.countDown();
                });
        awaitLatchDrainingMainLooper(postTeardownDone);
        assertNull(postTeardownResult.get());
        verify(mLargeIconBridgeJni, times(1))
                .getLargeIconForURL(anyLong(), any(), any(), anyInt(), anyInt(), any());
    }

    @Test
    public void testLoadBookmarks_interruptedSecondLoadCancelsPreviousLoader() throws Exception {
        CountDownLatch[] loadLatches = {new CountDownLatch(1), new CountDownLatch(1)};
        AtomicInteger callCount = new AtomicInteger();
        doAnswer(
                        invocation -> {
                            int idx = callCount.getAndIncrement();
                            if (idx < loadLatches.length) loadLatches[idx].countDown();
                            return false;
                        })
                .when(mBookmarkModel)
                .finishLoadingBookmarkModel(any());
        createBoundAdapter();

        CountDownLatch firstFinished = new CountDownLatch(1);
        AtomicBoolean wasInterrupted = new AtomicBoolean();
        Future<?> firstFuture =
                mBackgroundExecutor.submit(
                        () -> {
                            mAdapter.onDataSetChanged();
                            wasInterrupted.set(Thread.interrupted());
                            firstFinished.countDown();
                        });
        awaitLatchDrainingMainLooper(loadLatches[0]);
        firstFuture.cancel(/* mayInterruptIfRunning= */ true);
        assertTrue(firstFinished.await(/* timeout= */ 2, TimeUnit.SECONDS));
        assertTrue(wasInterrupted.get());

        Future<?> secondFuture = mBackgroundExecutor.submit(() -> mAdapter.onDataSetChanged());
        awaitLatchDrainingMainLooper(loadLatches[1]);
        verify(mBookmarkModel, times(2)).finishLoadingBookmarkModel(mLoadCallbackCaptor.capture());

        // First loader was cancelled when the second started; running its callback must be a no-op.
        mLoadCallbackCaptor.getAllValues().get(0).run();
        verify(mBookmarkModel, never()).getDefaultBookmarkFolder();

        ProfileManager.onProfileDestroyed(mSecondaryProfile);
        secondFuture.get(/* timeout= */ 2, TimeUnit.SECONDS);
        assertEquals(0, mAdapter.getCount());
    }

    private void createBoundAdapter() {
        when(mLargeIconBridgeJni.init()).thenReturn(NATIVE_BRIDGE_PTR);
        mAdapter = new BookmarkWidgetServiceImpl.BookmarkAdapter(mContext, WIDGET_ID);
        mAdapter.onCreate();
    }

    private static void awaitLatchDrainingMainLooper(CountDownLatch latch) throws Exception {
        long deadlineNanos = System.nanoTime() + TimeUnit.SECONDS.toNanos(2);
        while (!latch.await(/* timeout= */ 5, TimeUnit.MILLISECONDS)
                && System.nanoTime() - deadlineNanos < 0) {
            ShadowLooper.idleMainLooper();
        }
        assertEquals(0, latch.getCount());
    }

    @Test
    public void testShutdownStartedProfile_skipsBindingAndReturnsEmpty() {
        TestProfile shuttingDownProfile = spy(TestProfile.createRegular("Profile 2"));
        doReturn(true).when(shuttingDownProfile).shutdownStarted();
        ProfileManager.setLastUsedProfileForTesting(shuttingDownProfile);

        mAdapter = new BookmarkWidgetServiceImpl.BookmarkAdapter(mContext, WIDGET_ID);
        mAdapter.onCreate();
        mAdapter.onDataSetChanged();

        assertEquals(0, mAdapter.getCount());
        verify(mLargeIconBridgeJni, never()).init();
        verify(mBookmarkModel, never()).addObserver(any());
    }
}
