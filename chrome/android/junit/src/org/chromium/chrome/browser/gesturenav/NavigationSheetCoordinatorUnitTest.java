// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.gesturenav;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.graphics.Bitmap;
import android.widget.FrameLayout;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.content_public.browser.NavigationEntry;
import org.chromium.content_public.browser.NavigationHistory;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.util.AttrUtils;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

/** Unit tests for {@link NavigationSheetCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NavigationSheetCoordinatorUnitTest {
    private static final int PARENT_WIDTH_PX = 400;
    private static final int PARENT_HEIGHT_PX = 1000;
    private static final float HANDLEBAR_DRAWABLE_HEIGHT_DP = 4f;
    private static final float RATIO_TOLERANCE = 0.001f;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private BottomSheetController mBottomSheetController;
    @Mock private Profile mProfile;
    @Mock private FaviconHelper.Natives mFaviconHelperJni;
    @Mock private NavigationSheet.Delegate mDelegate;

    private Activity mActivity;
    private FrameLayout mParentView;
    private NavigationSheetCoordinator mCoordinator;

    @Before
    public void setUp() {
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJni);
        when(mFaviconHelperJni.init()).thenReturn(1L);

        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            mActivity = activity;
                            mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
                            mParentView = new FrameLayout(mActivity);
                            mParentView.layout(0, 0, PARENT_WIDTH_PX, PARENT_HEIGHT_PX);
                            mCoordinator =
                                    new NavigationSheetCoordinator(
                                            mParentView,
                                            mActivity,
                                            () -> mBottomSheetController,
                                            mProfile);
                            mCoordinator.setDelegate(mDelegate);
                        });
    }

    @After
    public void tearDown() {
        if (mCoordinator != null) {
            mCoordinator.destroy();
        }
    }

    private void openSheetWithTwoEntries() {
        when(mBottomSheetController.requestShowContent(any(), anyBoolean())).thenReturn(true);
        NavigationHistory history = new NavigationHistory();
        Bitmap favicon = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);
        history.addEntry(
                new NavigationEntry(
                        0,
                        JUnitTestGURLs.EXAMPLE_URL,
                        GURL.emptyGURL(),
                        GURL.emptyGURL(),
                        "Example",
                        favicon,
                        0,
                        0,
                        /* isInitialEntry= */ false));
        history.addEntry(
                new NavigationEntry(
                        1,
                        JUnitTestGURLs.URL_1,
                        GURL.emptyGURL(),
                        GURL.emptyGURL(),
                        "Page 1",
                        favicon,
                        0,
                        0,
                        /* isInitialEntry= */ false));
        when(mDelegate.getHistory(anyBoolean(), anyBoolean())).thenReturn(history);
        assertTrue(mCoordinator.startAndExpand(/* forward= */ false, /* animate= */ false));
    }

    private float computeExpectedFullHeightRatio(int entryCount, int handlebarHeightPx) {
        int itemHeight = AttrUtils.getDimensionPixelSize(mActivity, R.attr.listItemHeightLarge);
        int topPadding =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.navigation_sheet_content_top_padding);
        int bottomPadding =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.navigation_sheet_content_bottom_padding);
        return Math.min(
                        PARENT_HEIGHT_PX,
                        entryCount * itemHeight + topPadding + bottomPadding + handlebarHeightPx)
                / (float) PARENT_HEIGHT_PX;
    }

    @Test
    public void testShowHandlebarAndNullToolbar() {
        assertTrue(mCoordinator.showHandlebar());
        assertNull(mCoordinator.getToolbarView());
    }

    @Test
    public void testGetFullHeightRatio_PhoneHandlebar() {
        when(mBottomSheetController.isLargeFormFactorUiEnabled(mCoordinator)).thenReturn(false);
        openSheetWithTwoEntries();

        int phonePaddingTopPx =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bottom_sheet_handlebar_padding_top);
        int phoneHandlebarHeightPx =
                phonePaddingTopPx + ViewUtils.dpToPx(mActivity, HANDLEBAR_DRAWABLE_HEIGHT_DP);
        float expectedRatio =
                computeExpectedFullHeightRatio(/* entryCount= */ 2, phoneHandlebarHeightPx);
        assertEquals(expectedRatio, mCoordinator.getFullHeightRatio(), RATIO_TOLERANCE);
    }

    @Test
    public void testGetFullHeightRatio_DesktopHandlebar() {
        when(mBottomSheetController.isLargeFormFactorUiEnabled(mCoordinator)).thenReturn(true);
        openSheetWithTwoEntries();

        int desktopPaddingPx =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(
                                R.dimen.bottom_sheet_handlebar_padding_vertical_desktop);
        int desktopHandlebarHeightPx =
                2 * desktopPaddingPx + ViewUtils.dpToPx(mActivity, HANDLEBAR_DRAWABLE_HEIGHT_DP);
        float expectedRatio =
                computeExpectedFullHeightRatio(/* entryCount= */ 2, desktopHandlebarHeightPx);
        assertEquals(expectedRatio, mCoordinator.getFullHeightRatio(), RATIO_TOLERANCE);
    }

    @Test
    public void testGetPeekHeight() {
        when(mBottomSheetController.isSheetOpen()).thenReturn(false);
        int expectedPeekHeight =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.navigation_sheet_peek_height);
        assertEquals(expectedPeekHeight, mCoordinator.getPeekHeight());

        openSheetWithTwoEntries();
        assertEquals(BottomSheetContent.HeightMode.DISABLED, mCoordinator.getPeekHeight());
    }
}
