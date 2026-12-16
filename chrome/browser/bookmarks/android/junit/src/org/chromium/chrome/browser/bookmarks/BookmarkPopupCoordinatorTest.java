// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.verify;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.pm.ApplicationInfo;
import android.graphics.Rect;
import android.os.Build;
import android.util.DisplayMetrics;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.widget.FrameLayout;

import androidx.appcompat.content.res.AppCompatResources;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.BookmarkPopupCoordinator.BookmarkPopupLaunchType;
import org.chromium.chrome.browser.page_image_service.ImageServiceBridge;
import org.chromium.chrome.browser.page_image_service.ImageServiceBridgeJni;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.commerce.core.ShoppingService;

/** Unit tests for {@link BookmarkPopupCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkPopupCoordinatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;

    @Mock private ShoppingService mShoppingService;
    @Mock private PriceDropNotificationManager mPriceDropNotificationManager;

    @Mock private BookmarkManagerOpener mBookmarkManagerOpener;
    @Mock private BookmarkModel mBookmarkModel;
    @Mock private FaviconHelperJni mFaviconHelperJni;
    @Mock private ImageServiceBridge.Natives mImageServiceBridgeJni;

    private Activity mActivity;
    private BookmarkPopupCoordinator mCoordinator;
    private View mAnchor;

    @Before
    public void setUp() {
        ActivityController<Activity> activityController = Robolectric.buildActivity(Activity.class);
        // Robolectric's synthesized ApplicationInfo omits android:supportsRtl="true".
        activityController.get().getApplicationInfo().flags |= ApplicationInfo.FLAG_SUPPORTS_RTL;
        mActivity = activityController.setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        BookmarkModel.setInstanceForTesting(mBookmarkModel);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJni);
        Mockito.doReturn(1L).when(mFaviconHelperJni).init();
        ImageServiceBridgeJni.setInstanceForTesting(mImageServiceBridgeJni);
        mAnchor = new View(mActivity);
        mActivity.setContentView(mAnchor);

        mCoordinator =
                new BookmarkPopupCoordinator(
                        mActivity,
                        mProfile,
                        mAnchor,
                        /* omniboxView= */ null,
                        mBookmarkManagerOpener,
                        mShoppingService,
                        mPriceDropNotificationManager);
    }

    @Test
    public void testShow() {
        BookmarkId bookmarkId = new BookmarkId(1, BookmarkType.NORMAL);
        mCoordinator.show(bookmarkId, BookmarkPopupLaunchType.BOOKMARK, /* isNewBookmark= */ true);

        assertTrue(mCoordinator.getPopupWindowForTesting().isShowing());
        verify(mBookmarkModel).finishLoadingBookmarkModel(/* runAfterModelLoaded= */ any());

        mCoordinator.destroy();
        assertFalse(mCoordinator.getPopupWindowForTesting().isShowing());
    }

    @Test
    public void testPopupDismissesOnScreenSizeChange() {
        BookmarkId bookmarkId = new BookmarkId(1, BookmarkType.NORMAL);
        mCoordinator.show(bookmarkId, BookmarkPopupLaunchType.BOOKMARK, /* isNewBookmark= */ true);
        assertTrue(mCoordinator.getPopupWindowForTesting().isShowing());

        mAnchor.layout(0, 0, 500, 500);
        ShadowLooper.idleMainLooper();

        assertFalse(mCoordinator.getPopupWindowForTesting().isShowing());
    }

    @Test
    public void testNarrowWindowHidesImage() {
        DisplayMetrics displayMetrics = mActivity.getResources().getDisplayMetrics();
        displayMetrics.widthPixels = 400;

        BookmarkPopupCoordinator coordinator =
                new BookmarkPopupCoordinator(
                        mActivity,
                        mProfile,
                        mAnchor,
                        /* omniboxView= */ null,
                        mBookmarkManagerOpener,
                        mShoppingService,
                        mPriceDropNotificationManager);

        assertFalse(
                coordinator
                        .getPropertyModelForTesting()
                        .get(BookmarkPopupProperties.IMAGE_VISIBLE));
    }

    @Test
    public void testWideWindowShowsImage() {
        DisplayMetrics displayMetrics = mActivity.getResources().getDisplayMetrics();
        displayMetrics.widthPixels = 600;

        BookmarkPopupCoordinator coordinator =
                new BookmarkPopupCoordinator(
                        mActivity,
                        mProfile,
                        mAnchor,
                        /* omniboxView= */ null,
                        mBookmarkManagerOpener,
                        mShoppingService,
                        mPriceDropNotificationManager);

        assertTrue(
                coordinator
                        .getPropertyModelForTesting()
                        .get(BookmarkPopupProperties.IMAGE_VISIBLE));
    }

    @Test
    public void testShow_BookmarkMissingOnSyncModelLoad_DoesNotShowAndRemovesObserver() {
        BookmarkId bookmarkId = new BookmarkId(1, BookmarkType.NORMAL);
        doAnswer(
                        invocation -> {
                            Runnable r = invocation.getArgument(0);
                            r.run();
                            return null;
                        })
                .when(mBookmarkModel)
                .finishLoadingBookmarkModel(any());

        mCoordinator.show(bookmarkId, BookmarkPopupLaunchType.BOOKMARK, /* isNewBookmark= */ false);

        assertFalse(mCoordinator.getPopupWindowForTesting().isShowing());
        verify(mBookmarkModel).removeObserver(any());
    }

    @Test
    public void testShow_PopupFailsToShow_DestroysAndRemovesObserver() {
        View detachedAnchor = new View(mActivity);
        BookmarkPopupCoordinator coordinator =
                new BookmarkPopupCoordinator(
                        mActivity,
                        mProfile,
                        detachedAnchor,
                        /* omniboxView= */ null,
                        mBookmarkManagerOpener,
                        mShoppingService,
                        mPriceDropNotificationManager);

        coordinator.show(
                new BookmarkId(1, BookmarkType.NORMAL),
                BookmarkPopupLaunchType.BOOKMARK,
                /* isNewBookmark= */ false);

        assertFalse(coordinator.getPopupWindowForTesting().isShowing());
        verify(mBookmarkModel).removeObserver(any());
    }

    @Test
    @Config(qualifiers = "w1280dp-h800dp")
    public void testShow_withOmnibox_alignsEndAndTopEdges() {
        FrameLayout root = new FrameLayout(mActivity);
        FrameLayout omnibox = addOmnibox(root, /* left= */ 100, /* height= */ 48);
        View starAnchor = addStarAnchor(omnibox, /* left= */ 740);
        View rightHalfAnchor = addAnchor(root, /* left= */ 1000, /* width= */ 48);
        rightHalfAnchor.setPadding(/* left= */ 8, /* top= */ 0, /* right= */ 6, /* bottom= */ 0);
        View leftHalfAnchor = addAnchor(root, /* left= */ 500, /* width= */ 48);
        mActivity.setContentView(root);
        ShadowLooper.idleMainLooper();

        showAndAssertAligned(starAnchor, omnibox, /* expectedEndX= */ 900).destroy();
        showAndAssertAligned(rightHalfAnchor, omnibox, /* expectedEndX= */ 1042).destroy();
        showAndAssertAligned(leftHalfAnchor, omnibox, /* expectedEndX= */ 548).destroy();
    }

    @Test
    @Config(qualifiers = "ar-ldrtl-w1280dp-h800dp")
    public void testShow_withOmnibox_rtl_alignsEndAndTopEdges() {
        FrameLayout root = new FrameLayout(mActivity);
        FrameLayout omnibox = addOmnibox(root, /* left= */ 380, /* height= */ 48);
        View starAnchor = addStarAnchor(omnibox, /* left= */ 20);
        View leftHalfAnchor = addAnchor(root, /* left= */ 200, /* width= */ 52);
        leftHalfAnchor.setPaddingRelative(
                /* start= */ 14, /* top= */ 0, /* end= */ 2, /* bottom= */ 0);
        View rightHalfAnchor = addAnchor(root, /* left= */ 700, /* width= */ 52);
        rightHalfAnchor.setPaddingRelative(
                /* start= */ 14, /* top= */ 0, /* end= */ 2, /* bottom= */ 0);
        mActivity.setContentView(root);
        ShadowLooper.idleMainLooper();

        showAndAssertAligned(starAnchor, omnibox, /* expectedEndX= */ 380).destroy();
        showAndAssertAligned(leftHalfAnchor, omnibox, /* expectedEndX= */ 202).destroy();
        showAndAssertAligned(rightHalfAnchor, omnibox, /* expectedEndX= */ 702).destroy();
    }

    @Test
    @Config(qualifiers = "w1280dp-h800dp")
    public void testShow_withoutOmnibox_positionsBelowAnchor() {
        FrameLayout root = new FrameLayout(mActivity);
        View anchor = addAnchor(root, /* left= */ 500, /* width= */ 48);
        mActivity.setContentView(root);
        ShadowLooper.idleMainLooper();

        BookmarkPopupCoordinator coordinator = createAndShowPopup(anchor, /* omnibox= */ null);

        Rect bgPadding = new Rect();
        assumeNonNull(AppCompatResources.getDrawable(mActivity, R.drawable.menu_bg_tinted))
                .getPadding(bgPadding);
        int[] anchorLocation = new int[2];
        anchor.getLocationOnScreen(anchorLocation);
        int[] popupLocation = new int[2];
        coordinator.getViewForTesting().getLocationOnScreen(popupLocation);

        assertEquals(anchorLocation[0] + bgPadding.left, popupLocation[0]);
        assertEquals(anchorLocation[1] + anchor.getHeight() + bgPadding.top, popupLocation[1]);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            WindowManager.LayoutParams layoutParams =
                    (WindowManager.LayoutParams)
                            coordinator.getViewForTesting().getRootView().getLayoutParams();
            assertEquals(WindowInsets.Type.systemBars(), layoutParams.getFitInsetsTypes());
        }
        coordinator.destroy();
    }

    @Test
    @Config(qualifiers = "w1280dp-h800dp")
    public void testShow_withOmnibox_updatesPositionWhenOmniboxResizes() {
        FrameLayout root = new FrameLayout(mActivity);
        FrameLayout omnibox = addOmnibox(root, /* left= */ 100, /* height= */ 96);
        View menuAnchor = addAnchor(root, /* left= */ 1000, /* width= */ 48);
        mActivity.setContentView(root);
        ShadowLooper.idleMainLooper();

        BookmarkPopupCoordinator coordinator =
                showAndAssertAligned(menuAnchor, omnibox, /* expectedEndX= */ 1048);

        // Collapse the omnibox (e.g. focused toolbar Fusebox collapsing when popup steals focus).
        FrameLayout.LayoutParams params = (FrameLayout.LayoutParams) omnibox.getLayoutParams();
        params.height = 48;
        omnibox.setLayoutParams(params);
        ShadowLooper.idleMainLooper();
        menuAnchor.getViewTreeObserver().dispatchOnPreDraw();
        ShadowLooper.idleMainLooper();

        assertPopupTopAlignedWithOmnibox(omnibox, coordinator.getViewForTesting());
        coordinator.destroy();
    }

    // Robolectric's 9-patch menu_bg_tinted reports zero padding, so verify non-zero shadow padding
    // compensation directly across both LTR (star in omnibox) and RTL (padded toolbar button).
    @Test
    public void testComputeOmniboxAlignedRect_appliesBackgroundPadding() {
        FrameLayout root = new FrameLayout(mActivity);
        FrameLayout omnibox = new FrameLayout(mActivity);
        View starAnchor = new View(mActivity);
        omnibox.addView(starAnchor);
        View buttonAnchor = new View(mActivity);
        buttonAnchor.setPaddingRelative(
                /* start= */ 14, /* top= */ 0, /* end= */ 2, /* bottom= */ 0);
        root.addView(omnibox);
        root.addView(buttonAnchor);
        mActivity.setContentView(root);
        ShadowLooper.idleMainLooper();

        Rect bgPadding = new Rect(/* left= */ 11, /* top= */ 7, /* right= */ 13, /* bottom= */ 19);
        int verticalOffset = 5;
        int popupWidth = 412;
        int expectedBottom = 58 - verticalOffset - bgPadding.top;
        Rect outRect = new Rect();

        BookmarkPopupCoordinator.computeOmniboxAlignedRect(
                starAnchor,
                omnibox,
                new Rect(/* left= */ 840, /* top= */ 10, /* right= */ 880, /* bottom= */ 58),
                new Rect(/* left= */ 100, /* top= */ 10, /* right= */ 900, /* bottom= */ 58),
                bgPadding,
                verticalOffset,
                popupWidth,
                outRect);
        assertEquals(
                new Rect(
                        /* left= */ 900 + bgPadding.right - popupWidth,
                        /* top= */ 10,
                        /* right= */ 900 + bgPadding.right,
                        expectedBottom),
                outRect);

        root.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
        ShadowLooper.idleMainLooper();
        BookmarkPopupCoordinator.computeOmniboxAlignedRect(
                buttonAnchor,
                omnibox,
                new Rect(/* left= */ 200, /* top= */ 4, /* right= */ 252, /* bottom= */ 64),
                new Rect(/* left= */ 380, /* top= */ 10, /* right= */ 1180, /* bottom= */ 58),
                bgPadding,
                verticalOffset,
                popupWidth,
                outRect);
        assertEquals(
                new Rect(
                        /* left= */ 202 - bgPadding.left,
                        /* top= */ 4,
                        /* right= */ 202 - bgPadding.left + popupWidth,
                        expectedBottom),
                outRect);
    }

    private BookmarkPopupCoordinator createAndShowPopup(View anchor, @Nullable View omnibox) {
        BookmarkPopupCoordinator coordinator =
                new BookmarkPopupCoordinator(
                        mActivity,
                        mProfile,
                        anchor,
                        omnibox,
                        mBookmarkManagerOpener,
                        mShoppingService,
                        mPriceDropNotificationManager);
        coordinator.show(
                new BookmarkId(/* id= */ 1, BookmarkType.NORMAL),
                BookmarkPopupLaunchType.BOOKMARK,
                /* isNewBookmark= */ true);
        ShadowLooper.idleMainLooper();
        assertTrue(coordinator.getPopupWindowForTesting().isShowing());
        return coordinator;
    }

    private BookmarkPopupCoordinator showAndAssertAligned(
            View anchor, View omnibox, int expectedEndX) {
        BookmarkPopupCoordinator coordinator = createAndShowPopup(anchor, omnibox);
        View popupView = coordinator.getViewForTesting();
        int[] popupLocation = new int[2];
        popupView.getLocationOnScreen(popupLocation);
        boolean isRtl = anchor.getLayoutDirection() == View.LAYOUT_DIRECTION_RTL;
        int actualEndX = isRtl ? popupLocation[0] : popupLocation[0] + popupView.getWidth();

        assertEquals(expectedEndX, actualEndX);
        assertPopupTopAlignedWithOmnibox(omnibox, popupView);
        if (isRtl) {
            assertEquals(View.LAYOUT_DIRECTION_RTL, popupView.getLayoutDirection());
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            WindowManager.LayoutParams layoutParams =
                    (WindowManager.LayoutParams) popupView.getRootView().getLayoutParams();
            assertEquals(
                    WindowInsets.Type.systemBars() & ~WindowInsets.Type.captionBar(),
                    layoutParams.getFitInsetsTypes());
        }
        return coordinator;
    }

    private void assertPopupTopAlignedWithOmnibox(View omnibox, View popupView) {
        int[] omniboxLocation = new int[2];
        omnibox.getLocationOnScreen(omniboxLocation);
        int[] popupLocation = new int[2];
        popupView.getLocationOnScreen(popupLocation);
        int pillOffset =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.modern_toolbar_background_vertical_offset);
        assertEquals(omniboxLocation[1] + omnibox.getHeight() - pillOffset, popupLocation[1]);
    }

    private FrameLayout addOmnibox(FrameLayout root, int left, int height) {
        return addView(
                root, new FrameLayout(mActivity), left, /* top= */ 10, /* width= */ 800, height);
    }

    private View addStarAnchor(FrameLayout omnibox, int left) {
        return addView(
                omnibox,
                new View(mActivity),
                left,
                /* top= */ 0,
                /* width= */ 40,
                /* height= */ 48);
    }

    private View addAnchor(ViewGroup parent, int left, int width) {
        return addView(parent, new View(mActivity), left, /* top= */ 4, width, /* height= */ 60);
    }

    private static <T extends View> T addView(
            ViewGroup parent, T view, int left, int top, int width, int height) {
        FrameLayout.LayoutParams params =
                new FrameLayout.LayoutParams(width, height, Gravity.TOP | Gravity.LEFT);
        params.leftMargin = left;
        params.topMargin = top;
        parent.addView(view, params);
        return view;
    }
}
