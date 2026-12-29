// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static androidx.test.espresso.contrib.RecyclerViewActions.scrollToPosition;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.base.GarbageCollectionTestUtils.canBeGarbageCollected;
import static org.chromium.base.test.transit.ViewFinder.waitForView;

import android.view.View;
import android.widget.ImageView;

import androidx.recyclerview.widget.RecyclerView;
import androidx.test.espresso.NoMatchingViewException;
import androidx.test.espresso.ViewAssertion;
import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.ViewPresence;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.ThumbnailFetcher;
import org.chromium.chrome.browser.tab_ui.ThumbnailProvider.MultiThumbnailMetadata;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.Journeys;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.widget.ViewLookupCachingFrameLayout;

import java.lang.ref.WeakReference;
import java.util.concurrent.atomic.AtomicReference;

/** Tests for the thumbnail view in Grid Tab Switcher. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Restriction(DeviceFormFactor.PHONE)
@Batch(Batch.PER_CLASS)
public class TabSwitcherThumbnailTest {
    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private final ThumbnailFetcher mNullThumbnailFetcher =
            new ThumbnailFetcher(
                    (metadata, thumbnailSize, isSelected, callback) -> callback.onResult(null),
                    MultiThumbnailMetadata.createMetadataForSingleTab(Tab.INVALID_TAB_ID));
    private RegularNewTabPageStation mNtp;

    @Before
    public void setUp() {
        mNtp = mActivityTestRule.startOnNtp();
        TabGridViewBinder.setThumbnailFetcherForTesting(mNullThumbnailFetcher);
    }

    @Test
    @MediumTest
    public void testThumbnailDynamicAspectRatioWhenCaptured_FixedWhenShown() {
        // With this flag bitmap aspect ratios are not applied. Check that the resultant image views
        // still display at the right size.
        int tabCounts = 11;
        Journeys.prepareTabsWithThumbnails(
                mNtp, tabCounts, 0, "about:blank", WebPageStation::newBuilder);
        TabUiTestHelper.enterTabSwitcher(mActivityTestRule.getActivity());
        verifyAllThumbnailHeightWithAspectRatio(tabCounts, 0.85f);

        // With hard cleanup.
        TabUiTestHelper.leaveTabSwitcher(mActivityTestRule.getActivity());
        TabUiTestHelper.enterTabSwitcher(mActivityTestRule.getActivity());
        verifyAllThumbnailHeightWithAspectRatio(tabCounts, 0.85f);
    }

    @Test
    @MediumTest
    public void testThumbnailAspectRatio_point85() {
        int tabCounts = 11;
        Journeys.prepareTabsWithThumbnails(
                mNtp, tabCounts, 0, "about:blank", WebPageStation::newBuilder);
        TabUiTestHelper.enterTabSwitcher(mActivityTestRule.getActivity());
        verifyAllThumbnailHeightWithAspectRatio(tabCounts, 0.85f);
    }

    @Test
    @MediumTest
    public void testThumbnail_withSoftCleanup() {
        int tabCounts = 11;
        Journeys.prepareTabsWithThumbnails(
                mNtp, tabCounts, 0, "about:blank", WebPageStation::newBuilder);
        TabUiTestHelper.enterTabSwitcher(mActivityTestRule.getActivity());
        verifyAllThumbnailHeightWithAspectRatio(tabCounts, .85f);

        // With soft cleanup.
        TabUiTestHelper.leaveTabSwitcher(mActivityTestRule.getActivity());
        TabUiTestHelper.enterTabSwitcher(mActivityTestRule.getActivity());
        // There is a chance this will fail without the current changes. Soft cleanup sets the
        // fetcher to null, which triggers TabGridViewBinder#releaseThumbnail. If the view still
        // under measuring, then its height can be zero after measurement.
        verifyAllThumbnailHeightWithAspectRatio(tabCounts, .85f);
    }

    @Test
    @MediumTest
    public void testHardCleanupWhileDetachedReleasesTabThumbnailView() {
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        Journeys.prepareTabsWithThumbnails(mNtp, 2, 0, "about:blank", WebPageStation::newBuilder);
        TabUiTestHelper.enterTabSwitcher(cta);

        // Hold only a WeakReference to a TabThumbnailView from a separate stack frame so no local
        // strong reference survives into the GC check below.
        WeakReference<View> thumbnailRef = getFirstTabThumbnailWeakRef(cta);

        TabUiTestHelper.leaveTabSwitcher(cta);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var tabSwitcherPane =
                            (TabSwitcherPaneBase)
                                    cta.getHubManagerSupplierForTesting()
                                            .get()
                                            .getPaneManager()
                                            .getFocusedPaneSupplier()
                                            .get();
                    tabSwitcherPane.hardCleanupForTesting();
                });

        assertTrue(
                "TabThumbnailView should be garbage collected after hard cleanup while detached",
                canBeGarbageCollected(thumbnailRef));

        int remainingChildren =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            var tabSwitcherPane =
                                    (TabSwitcherPaneBase)
                                            cta.getHubManagerSupplierForTesting()
                                                    .get()
                                                    .getPaneManager()
                                                    .getFocusedPaneSupplier()
                                                    .get();
                            RecyclerView recyclerView =
                                    tabSwitcherPane
                                            .getRootView()
                                            .findViewById(R.id.tab_list_recycler_view);
                            assertNotNull(recyclerView);
                            return recyclerView.getChildCount();
                        });
        assertEquals(0, remainingChildren);
    }

    private WeakReference<View> getFirstTabThumbnailWeakRef(ChromeTabbedActivity cta) {
        AtomicReference<WeakReference<View>> ref = new AtomicReference<>();
        ViewPresence<View> recyclerView =
                waitForView(
                        isDescendantOfA(withId(TabUiTestHelper.getTabSwitcherAncestorId(cta))),
                        withId(R.id.tab_list_recycler_view));
        recyclerView.check(
                (view, noMatchException) -> {
                    if (noMatchException != null) throw noMatchException;
                    RecyclerView rv = (RecyclerView) view;
                    RecyclerView.ViewHolder holder = rv.findViewHolderForAdapterPosition(0);
                    assertNotNull(holder);
                    ViewLookupCachingFrameLayout tabView =
                            (ViewLookupCachingFrameLayout) holder.itemView;
                    ImageView thumbnail = tabView.fastFindViewById(R.id.tab_thumbnail);
                    assertNotNull(thumbnail);
                    ref.set(new WeakReference<>(thumbnail));
                });
        assertNotNull(ref.get());
        return ref.get();
    }

    private void verifyAllThumbnailHeightWithAspectRatio(int tabCounts, float ratio) {
        // The last tab is currently selected, we are at the bottom of tab switcher when it shows.
        // There is a higher chance for the test to fail with backward counting, because after the
        // view being recycled, its height might have the correct measurement.
        for (int i = tabCounts - 1; i >= 0; i--) {
            ViewPresence<View> recyclerView =
                    waitForView(
                            isDescendantOfA(
                                    withId(
                                            TabUiTestHelper.getTabSwitcherAncestorId(
                                                    mActivityTestRule.getActivity()))),
                            withId(R.id.tab_list_recycler_view));
            recyclerView.performViewAction(scrollToPosition(i));
            recyclerView.check(ThumbnailHeightAssertion.notZeroAt(i));
            recyclerView.check(ThumbnailAspectRatioAssertion.havingAspectRatioAt(ratio, i));
        }
    }

    private static class ThumbnailAspectRatioAssertion implements ViewAssertion {
        public static ThumbnailAspectRatioAssertion havingAspectRatioAt(float ratio, int position) {
            return new ThumbnailAspectRatioAssertion(ratio, position);
        }

        private final int mPosition;
        private final float mExpectedRatio;

        ThumbnailAspectRatioAssertion(float ratio, int position) {
            mExpectedRatio = ratio;
            mPosition = position;
        }

        @Override
        public void check(View view, NoMatchingViewException noMatchException) {
            if (noMatchException != null) throw noMatchException;

            RecyclerView recyclerView = (RecyclerView) view;
            RecyclerView.ViewHolder viewHolder =
                    recyclerView.findViewHolderForAdapterPosition(mPosition);
            if (viewHolder != null) {
                ViewLookupCachingFrameLayout tabView =
                        (ViewLookupCachingFrameLayout) viewHolder.itemView;
                ImageView thumbnail = tabView.fastFindViewById(R.id.tab_thumbnail);
                float thumbnailRatio = thumbnail.getWidth() * 1.f / thumbnail.getHeight();
                assertEquals(mExpectedRatio, thumbnailRatio, 0.01);
            }
        }
    }

    private static class ThumbnailHeightAssertion implements ViewAssertion {
        public static ThumbnailHeightAssertion notZeroAt(int position) {
            return new ThumbnailHeightAssertion(position);
        }

        private final int mPosition;

        ThumbnailHeightAssertion(int position) {
            mPosition = position;
        }

        @Override
        public void check(View view, NoMatchingViewException noMatchException) {
            if (noMatchException != null) throw noMatchException;

            RecyclerView recyclerView = (RecyclerView) view;
            RecyclerView.ViewHolder viewHolder =
                    recyclerView.findViewHolderForAdapterPosition(mPosition);
            if (viewHolder != null) {
                ViewLookupCachingFrameLayout tabView =
                        (ViewLookupCachingFrameLayout) viewHolder.itemView;
                ImageView thumbnail = tabView.fastFindViewById(R.id.tab_thumbnail);
                assertNotEquals("Thumbnail's height should not be zero", 0, thumbnail.getHeight());
            }
        }
    }
}
