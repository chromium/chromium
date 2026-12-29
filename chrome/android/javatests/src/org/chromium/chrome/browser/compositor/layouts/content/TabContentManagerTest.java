// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.layouts.content;

import android.graphics.Bitmap;
import android.os.Handler;
import android.os.Looper;
import android.util.Size;
import android.view.PixelCopy;
import android.view.SurfaceView;

import androidx.test.filters.MediumTest;

import org.junit.Assert;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.Callback;
import org.chromium.base.Holder;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.compositor.CompositorView;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.TabCardThemeUtil;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.ui.test.util.RenderTestRule;

import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

/** Tests for the {@link TabContentManager}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class TabContentManagerTest {
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Rule
    public RenderTestRule mRenderTestRule =
            new RenderTestRule.Builder()
                    .setCorpus(RenderTestRule.Corpus.ANDROID_RENDER_TESTS_PUBLIC)
                    .setBugComponent(RenderTestRule.Component.UI_BROWSER_THUMBNAIL)
                    .setRevision(1)
                    .setDescription("Initial test creation")
                    .build();

    /**
     * With {@link ChromeFeatureList.THUMBNAIL_CACHE_REFACTOR} enabled the live layer is vended to
     * the compositor via a pull mechanism rather than a push mechanism. Ensure the tab still draws
     * its live layer.
     */
    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @DisabledTest(message = "crbug.com/331664814")
    public void testLiveLayerDraws() throws Exception {
        final String testHttpsUrl1 =
                mActivityTestRule.getTestServer().getURL("/chrome/test/data/android/test.html");
        mActivityTestRule.loadUrlInNewTab(testHttpsUrl1);
        mRenderTestRule.compareForResult(captureBitmap(), "contentViewTab1");

        final String testHttpsUrl2 =
                mActivityTestRule.getTestServer().getURL("/chrome/test/data/android/google.html");
        mActivityTestRule.loadUrlInNewTab(testHttpsUrl2);
        mRenderTestRule.compareForResult(captureBitmap(), "contentViewTab2");
    }

    @Test
    @MediumTest
    public void testJpegRefetch() throws Exception {
        final String testHttpsUrl1 =
                mActivityTestRule.getTestServer().getURL("/chrome/test/data/android/google.html");
        mActivityTestRule.loadUrlInNewTab(testHttpsUrl1);

        // Sometimes loadUrlInNewTab returns before the tab is actually loaded. Confirm again.
        final Tab currentTab = mActivityTestRule.getActivityTab();
        CriteriaHelper.pollUiThread(() -> !currentTab.isLoading());

        final CallbackHelper helper = new CallbackHelper();
        final Holder<@Nullable Bitmap> bitmapHolder = new Holder<>(null);
        Callback<Bitmap> bitmapCallback =
                (bitmap) -> {
                    bitmapHolder.value = bitmap;
                    helper.notifyCalled();
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    final TabContentManager tabContentManager =
                            mActivityTestRule.getActivity().getTabContentManagerSupplier().get();
                    final int height = 100;
                    final int width =
                            Math.round(
                                    height
                                            * TabCardThemeUtil.getTabThumbnailAspectRatio(
                                                    mActivityTestRule.getActivity(),
                                                    mActivityTestRule
                                                            .getActivity()
                                                            .getBrowserControlsManager()));
                    tabContentManager.cacheTabThumbnail(
                            currentTab, /* deferUntilNextFrame= */ false);
                    tabContentManager.getTabThumbnailWithCallback(
                            currentTab.getId(), new Size(width, height), bitmapCallback);
                });

        helper.waitForOnly();
        Assert.assertNotNull(bitmapHolder.value);
    }

    /**
     * Generate a bitmap of the {@link SurfaceView} using {@link PixelCopy} as the normal path for
     * capturing bitmaps doesn't work for GPU accelerated content.
     */
    private Bitmap captureBitmap() throws Exception {
        CallbackHelper helper = new CallbackHelper();
        AtomicReference<@Nullable Bitmap> bitmapHolder = new AtomicReference<>();
        CompositorView compositorView =
                ((CompositorViewHolder)
                                mActivityTestRule
                                        .getActivity()
                                        .findViewById(R.id.compositor_view_holder))
                        .getCompositorView();
        Assert.assertNotNull(compositorView);
        final Handler handler = new Handler(Looper.getMainLooper());
        final AtomicBoolean cancelled = new AtomicBoolean(false);
        try {
            // Put the compositor view in a mode that supports readback (this is used by the
            // magnifier normally). Note that this might fail if surface control isn't supported by
            // the GPU under test.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        compositorView.onSelectionHandlesStateChanged(true);
                    });
            // Wait for the SurfaceView to become active, sized, and valid before starting
            // PixelCopy.
            CriteriaHelper.pollUiThread(
                    () -> {
                        SurfaceView surfaceView =
                                (SurfaceView) compositorView.getActiveSurfaceView();
                        return surfaceView != null
                                && surfaceView.getWidth() > 0
                                && surfaceView.getHeight() > 0
                                && surfaceView.getHolder().getSurface() != null
                                && surfaceView.getHolder().getSurface().isValid();
                    });
            // Capture the surface using PixelCopy repeating until it works.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        captureBitmapInner(
                                compositorView, bitmapHolder, helper, handler, cancelled);
                    });
            helper.waitForOnly();
        } finally {
            cancelled.set(true);
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        handler.removeCallbacksAndMessages(null);
                        compositorView.onSelectionHandlesStateChanged(false);
                    });
        }
        Bitmap bitmap = bitmapHolder.get();
        Assert.assertNotNull(bitmap);
        return bitmap;
    }

    private void captureBitmapInner(
            CompositorView compositorView,
            AtomicReference<@Nullable Bitmap> bitmapHolder,
            CallbackHelper helper,
            Handler handler,
            AtomicBoolean cancelled) {
        if (cancelled.get()) return;
        Runnable scheduleRetry =
                () ->
                        handler.postDelayed(
                                () -> {
                                    captureBitmapInner(
                                            compositorView,
                                            bitmapHolder,
                                            helper,
                                            handler,
                                            cancelled);
                                },
                                500);
        SurfaceView surfaceView = (SurfaceView) compositorView.getActiveSurfaceView();
        if (surfaceView == null
                || surfaceView.getWidth() <= 0
                || surfaceView.getHeight() <= 0
                || surfaceView.getHolder().getSurface() == null
                || !surfaceView.getHolder().getSurface().isValid()) {
            scheduleRetry.run();
            return;
        }
        // Assume surface view size will be constant and only allocate the bitmap once.
        Bitmap bitmap = bitmapHolder.get();
        if (bitmap == null
                || bitmap.getWidth() != surfaceView.getWidth()
                || bitmap.getHeight() != surfaceView.getHeight()) {
            bitmap =
                    Bitmap.createBitmap(
                            surfaceView.getWidth(),
                            surfaceView.getHeight(),
                            Bitmap.Config.ARGB_8888);
            bitmapHolder.set(bitmap);
        }
        PixelCopy.OnPixelCopyFinishedListener listener =
                new PixelCopy.OnPixelCopyFinishedListener() {
                    @Override
                    public void onPixelCopyFinished(int copyResult) {
                        if (cancelled.get()) return;
                        if (copyResult == PixelCopy.SUCCESS) {
                            helper.notifyCalled();
                            return;
                        }
                        // Backoff if the surface buffer isn't working yet. The test will time out
                        // if this takes too long.
                        scheduleRetry.run();
                    }
                };
        PixelCopy.request(surfaceView, bitmap, listener, handler);
    }
}
