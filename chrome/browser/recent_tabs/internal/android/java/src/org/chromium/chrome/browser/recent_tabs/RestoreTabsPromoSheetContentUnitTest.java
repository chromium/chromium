// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static org.mockito.Mockito.verify;

import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.CURRENT_SCREEN;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.ScreenType.DEVICE_SCREEN;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.ScreenType.HOME_SCREEN;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.ScreenType.REVIEW_TABS_SCREEN;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.VISIBLE;

import android.content.Context;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ScrollView;

import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for the RestoreTabsPromoSheetContent class. */
@RunWith(BaseRobolectricTestRunner.class)
public class RestoreTabsPromoSheetContentUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private BottomSheetController mBottomSheetController;
    @Captor private ArgumentCaptor<BottomSheetObserver> mBottomSheetObserverCaptor;

    private final View mContentView = new View(ContextUtils.getApplicationContext());
    private final RecyclerView mRecyclerView =
            new RecyclerView(ContextUtils.getApplicationContext());
    private final ScrollView mScrollView = new ScrollView(ContextUtils.getApplicationContext());
    private RestoreTabsPromoSheetContent mSheetContent;
    private final PropertyModel mModel = RestoreTabsProperties.createDefaultModel();

    @Before
    public void setUp() {
        mSheetContent =
                new RestoreTabsPromoSheetContent(mContentView, mModel, mBottomSheetController);
    }

    @After
    public void tearDown() {
        mSheetContent.destroy();
    }

    @Test
    public void testSheetContent_getContentView() {
        Assert.assertEquals(mContentView, mSheetContent.getContentView());
    }

    @Test
    public void testSheetContent_getToolbarView() {
        Assert.assertNull(mSheetContent.getToolbarView());
    }

    @Test
    public void testSheetContent_getVerticalScrollOffsetDefault() {
        Assert.assertEquals(0, mSheetContent.getVerticalScrollOffset());
    }

    @Test
    public void testSheetContent_getVerticalScrollOffsetRecyclerView() {
        mSheetContent.setRecyclerViewForTesting(mRecyclerView);
        mModel.set(CURRENT_SCREEN, DEVICE_SCREEN);
        mRecyclerView.setLayoutManager(
                new LinearLayoutManager(ContextUtils.getApplicationContext()));
        mRecyclerView.setAdapter(
                new RecyclerView.Adapter<RecyclerView.ViewHolder>() {
                    @Override
                    public RecyclerView.ViewHolder onCreateViewHolder(
                            ViewGroup parent, int viewType) {
                        View view = new View(parent.getContext());
                        view.setLayoutParams(
                                new RecyclerView.LayoutParams(
                                        ViewGroup.LayoutParams.MATCH_PARENT, 100));
                        return new RecyclerView.ViewHolder(view) {};
                    }

                    @Override
                    public void onBindViewHolder(RecyclerView.ViewHolder holder, int position) {}

                    @Override
                    public int getItemCount() {
                        return 3;
                    }
                });
        mRecyclerView.setPadding(0, 1, 0, 0);
        mRecyclerView.measure(
                View.MeasureSpec.makeMeasureSpec(100, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(100, View.MeasureSpec.EXACTLY));
        mRecyclerView.layout(0, 0, 100, 100);
        Assert.assertEquals(0, mSheetContent.getVerticalScrollOffset());

        // Scroll so that the first child's top is 1px above the top padding.
        mRecyclerView.scrollBy(0, 1);
        Assert.assertEquals(1, mSheetContent.getVerticalScrollOffset());
        mSheetContent.setRecyclerViewForTesting(null);
    }

    @Test
    public void testSheetContent_getVerticalScrollOffsetScrollView() {
        mSheetContent.setScrollViewForTesting(mScrollView);
        mModel.set(CURRENT_SCREEN, HOME_SCREEN);
        View child = new View(ContextUtils.getApplicationContext());
        mScrollView.addView(child);
        mScrollView.layout(0, 0, 100, 100);
        child.layout(0, 0, 100, 200);
        mScrollView.setScrollY(1);
        Assert.assertEquals(1, mSheetContent.getVerticalScrollOffset());
        mSheetContent.setScrollViewForTesting(null);
    }

    @Test
    public void testSheetContent_getPriority() {
        Assert.assertEquals(BottomSheetContent.ContentPriority.HIGH, mSheetContent.getPriority());
    }

    @Test
    public void testSheetContent_getPeekHeight() {
        Assert.assertEquals(BottomSheetContent.HeightMode.DISABLED, mSheetContent.getPeekHeight());
    }

    @Test
    public void testSheetContent_getFullHeightRatio() {
        Assert.assertEquals(
                BottomSheetContent.HeightMode.WRAP_CONTENT,
                mSheetContent.getFullHeightRatio(),
                0.05);
    }

    @Test
    public void testSheetContent_handleBackPressDeviceScreen() {
        mModel.set(CURRENT_SCREEN, DEVICE_SCREEN);
        Assert.assertTrue(mSheetContent.handleBackPress());
        Assert.assertEquals(HOME_SCREEN, mModel.get(CURRENT_SCREEN));
    }

    @Test
    public void testSheetContent_handleBackPressReviewTabsScreen() {
        mModel.set(CURRENT_SCREEN, REVIEW_TABS_SCREEN);
        Assert.assertTrue(mSheetContent.handleBackPress());
        Assert.assertEquals(HOME_SCREEN, mModel.get(CURRENT_SCREEN));
    }

    @Test
    public void testSheetContent_handleBackPressHomeScreen() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        mModel.set(CURRENT_SCREEN, HOME_SCREEN);
        Assert.assertTrue(mSheetContent.handleBackPress());
        Assert.assertFalse(mModel.get(VISIBLE));
        RestoreTabsMetricsHelper.setPromoShownCount(0);
    }

    @Test
    public void testSheetContent_handleBackPressUninitializedScreen() {
        Assert.assertFalse(mSheetContent.handleBackPress());
    }

    @Test
    public void testSheetContent_onBackPressedDeviceScreen() {
        mModel.set(CURRENT_SCREEN, DEVICE_SCREEN);
        mSheetContent.onBackPressed();
        Assert.assertEquals(HOME_SCREEN, mModel.get(CURRENT_SCREEN));
    }

    @Test
    public void testSheetContent_onBackPressedReviewTabsScreen() {
        mModel.set(CURRENT_SCREEN, REVIEW_TABS_SCREEN);
        mSheetContent.onBackPressed();
        Assert.assertEquals(HOME_SCREEN, mModel.get(CURRENT_SCREEN));
    }

    @Test
    public void testSheetContent_onBackPressedHomeScreen() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        mModel.set(CURRENT_SCREEN, HOME_SCREEN);
        mSheetContent.onBackPressed();
        Assert.assertFalse(mModel.get(VISIBLE));
        RestoreTabsMetricsHelper.setPromoShownCount(0);
    }

    @Test
    public void testSheetContent_onBackPressedUninitializedScreen() {
        mSheetContent.onBackPressed();
    }

    @Test
    public void testSheetContent_swipeToDismissEnabled() {
        Assert.assertTrue(mSheetContent.swipeToDismissEnabled());
    }

    @Test
    public void testSheetContent_getSheetContentDescription() {
        Context context = ApplicationProvider.getApplicationContext();
        Assert.assertEquals(
                context.getString(R.string.restore_tabs_content_description),
                mSheetContent.getSheetContentDescription(context));
    }

    @Test
    public void testSheetContent_getSheetClosedAccessibilityStringId() {
        Assert.assertEquals(
                R.string.restore_tabs_sheet_closed,
                mSheetContent.getSheetClosedAccessibilityStringId());
    }

    @Test
    public void testSheetContent_getSheetHalfHeightAccessibilityStringId() {
        Assert.assertEquals(
                R.string.restore_tabs_content_description,
                mSheetContent.getSheetHalfHeightAccessibilityStringId());
    }

    @Test
    public void testSheetContent_getSheetFullHeightAccessibilityStringId() {
        Assert.assertEquals(
                R.string.restore_tabs_content_description,
                mSheetContent.getSheetFullHeightAccessibilityStringId());
    }

    @Test
    public void testSheetContent_destroyRemovesObserver() {
        verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());

        mBottomSheetObserverCaptor
                .getValue()
                .onSheetOpened(BottomSheetController.StateChangeReason.NONE);
        Assert.assertTrue(mSheetContent.getBackPressStateChangedSupplier().get());

        mSheetContent.destroy();
        Assert.assertFalse(mSheetContent.getBackPressStateChangedSupplier().get());
        verify(mBottomSheetController).removeObserver(mBottomSheetObserverCaptor.getValue());
    }
}
