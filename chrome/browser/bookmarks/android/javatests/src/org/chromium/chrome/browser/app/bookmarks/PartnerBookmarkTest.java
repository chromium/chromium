// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.bookmarks;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.RootMatchers.isPlatformPopup;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.doReturn;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;

import android.view.View;

import androidx.recyclerview.widget.RecyclerView;
import androidx.recyclerview.widget.RecyclerView.ViewHolder;
import androidx.test.filters.MediumTest;

import org.hamcrest.Matchers;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.bookmarks.BookmarkDelegate;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerCoordinator;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerTestingDelegate;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.BookmarkUtils;
import org.chromium.chrome.browser.bookmarks.ImprovedBookmarkRow;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactoryJni;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.util.BookmarkTestRule;
import org.chromium.chrome.test.util.BookmarkTestUtil;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.browser_ui.widget.RecyclerViewTestUtils;
import org.chromium.components.browser_ui.widget.dragreorder.DragReorderableRecyclerViewAdapter;
import org.chromium.components.commerce.core.CommerceFeatureUtils;
import org.chromium.components.commerce.core.CommerceFeatureUtilsJni;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.content_public.browser.test.util.TouchCommon;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.listmenu.ListMenuButton;
import org.chromium.url.GURL;

import java.util.concurrent.atomic.AtomicReference;

/** Tests for the bookmark manager which include partner bookmarks. */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "Uses FreshCtaTransitTestRule and loads fake partner bookmarks.")
@DisableIf.Device(DeviceFormFactor.AUTOMOTIVE) // crbug.com/462590301
public class PartnerBookmarkTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule public BookmarkTestRule mBookmarkTestRule = new BookmarkTestRule();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ShoppingService mShoppingService;
    @Mock private CommerceFeatureUtils.Natives mCommerceFeatureUtilsJniMock;
    @Mock private ShoppingServiceFactory.Natives mShoppingServiceFactoryJniMock;

    private BookmarkModel mBookmarkModel;
    private BookmarkManagerCoordinator mBookmarkManagerCoordinator;
    private RecyclerView mItemsContainer;
    private BookmarkDelegate mBookmarkDelegate;
    private BookmarkManagerTestingDelegate mBookmarkManagerTestingDelegate;
    private DragReorderableRecyclerViewAdapter mAdapter;

    @Before
    public void setUp() {
        // Setup the shopping service.
        ShoppingServiceFactoryJni.setInstanceForTesting(mShoppingServiceFactoryJniMock);
        doReturn(mShoppingService).when(mShoppingServiceFactoryJniMock).getForProfile(any());
        CommerceFeatureUtilsJni.setInstanceForTesting(mCommerceFeatureUtilsJniMock);
        doReturn(false).when(mCommerceFeatureUtilsJniMock).isShoppingListEligible(anyLong());

        mActivityTestRule.startOnBlankPage();
        runOnUiThreadBlocking(
                () -> {
                    mBookmarkModel =
                            BookmarkModel.getForProfile(
                                    mActivityTestRule.getProfile(/* incognito= */ false));
                    mBookmarkModel.loadFakePartnerBookmarkShimForTesting();
                });
        BookmarkTestUtil.waitForBookmarkModelLoaded(mBookmarkModel);

        mBookmarkManagerCoordinator =
                mBookmarkTestRule.showBookmarkManager(mActivityTestRule.getActivity());
        mBookmarkDelegate = mBookmarkManagerCoordinator.getBookmarkDelegateForTesting();
        mBookmarkManagerTestingDelegate = mBookmarkManagerCoordinator.getTestingDelegate();
        mItemsContainer = mBookmarkManagerCoordinator.getRecyclerViewForTesting();
        mAdapter = (DragReorderableRecyclerViewAdapter) mItemsContainer.getAdapter();
    }

    @Test
    @MediumTest
    public void testMoveButtonsGoneForPartnerBookmarks() {
        // Open partner bookmarks folder.
        BookmarkId partnerFolder = runOnUiThreadBlocking(() -> mBookmarkModel.getPartnerFolderId());
        mBookmarkTestRule.openFolder(partnerFolder);

        assertEquals(
                "Wrong number of items in partner bookmark folder.",
                2,
                (int)
                        runOnUiThreadBlocking(
                                () -> mBookmarkManagerTestingDelegate.getBookmarkCount()));

        // Verify that bookmark 1 is editable (so more button can be triggered) but not movable.
        BookmarkId partnerBookmarkId1 =
                runOnUiThreadBlocking(
                        () -> mBookmarkManagerTestingDelegate.getBookmarkIdByPositionForTesting(0));
        runOnUiThreadBlocking(
                () -> {
                    BookmarkItem partnerBookmarkItem1 =
                            mBookmarkModel.getBookmarkById(partnerBookmarkId1);
                    partnerBookmarkItem1.forceEditableForTesting();
                    assertEquals(
                            "Incorrect bookmark type for item 1",
                            BookmarkType.PARTNER,
                            partnerBookmarkId1.getType());
                    assertFalse(
                            "Partner item 1 should not be movable",
                            BookmarkUtils.isMovable(mBookmarkModel, partnerBookmarkItem1));
                    assertTrue(
                            "Partner item 1 should be editable", partnerBookmarkItem1.isEditable());
                });

        // Verify that bookmark 1 does not have move up/down items.
        assertMoreButtonGone(0);

        // Verify that bookmark 2 is not movable.
        BookmarkId partnerBookmarkId2 =
                runOnUiThreadBlocking(
                        () -> mBookmarkManagerTestingDelegate.getBookmarkIdByPositionForTesting(1));
        runOnUiThreadBlocking(
                () -> {
                    BookmarkItem partnerBookmarkItem2 =
                            mBookmarkModel.getBookmarkById(partnerBookmarkId2);
                    partnerBookmarkItem2.forceEditableForTesting();
                    assertEquals(
                            "Incorrect bookmark type for item 2",
                            BookmarkType.PARTNER,
                            partnerBookmarkId2.getType());
                    assertFalse(
                            "Partner item 2 should not be movable",
                            BookmarkUtils.isMovable(mBookmarkModel, partnerBookmarkItem2));
                    assertTrue(
                            "Partner item 2 should be editable", partnerBookmarkItem2.isEditable());
                });

        // Verify that bookmark 2 does not have move up/down items.
        assertMoreButtonGone(1);
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    public void testMoveDownGoneForBottomElement() {
        runOnUiThreadBlocking(
                () -> {
                    mBookmarkModel.addBookmark(
                            mBookmarkTestRule.getMobileFolder(),
                            0,
                            "The Google",
                            new GURL("http://a.com"));
                    mBookmarkModel.addFolder(mBookmarkTestRule.getMobileFolder(), 0, "Test folder");
                });
        mBookmarkTestRule.openFolder(mBookmarkTestRule.getMobileFolder());

        runOnUiThreadBlocking(
                () -> {
                    assertEquals(3, mBookmarkManagerTestingDelegate.getBookmarkCount());
                    BookmarkId partnerId =
                            mBookmarkManagerTestingDelegate.getBookmarkIdByPositionForTesting(2);
                    assertNotNull(partnerId);
                    assertEquals(BookmarkType.PARTNER, partnerId.getType());

                    ImprovedBookmarkRow google =
                            mBookmarkManagerTestingDelegate.getBookmarkRowByPosition(1);
                    assertNotNull(google);
                    assertEquals(
                            "Wrong bookmark item selected.",
                            "The Google",
                            google.getTitleForTesting());
                    ListMenuButton more = google.findViewById(R.id.more);
                    assertTrue(more.isAttachedToWindow());
                    more.callOnClick();
                    assertTrue(more.getHost().isMenuShowing());
                });
        onView(withId(R.id.menu_list)).inRoot(isPlatformPopup()).check(matches(isDisplayed()));
        onView(withText("Move down")).inRoot(isPlatformPopup()).check(doesNotExist());
    }

    @Test
    @MediumTest
    @DisabledTest(message = "https://crbug.com/443216305")
    public void testCannotSelectPartner() throws Exception {
        mBookmarkTestRule.openFolder(mBookmarkTestRule.getMobileFolder());
        View partner = mBookmarkManagerTestingDelegate.getBookmarkViewHolderByPosition(0).itemView;
        TouchCommon.longPressView(partner);
        RecyclerViewTestUtils.waitForStableMvcRecyclerView(mItemsContainer);

        assertFalse(
                "Expected that we would not be in selection mode "
                        + "after long pressing on partner bookmark.",
                mBookmarkDelegate.getSelectionDelegate().isSelectionEnabled());
    }

    @Test
    @MediumTest
    public void testPartnerFolderDraggability() throws Exception {
        mBookmarkTestRule.openFolder(mBookmarkTestRule.getMobileFolder());
        AtomicReference<ViewHolder> partnerRef = new AtomicReference<>();
        CriteriaHelper.pollUiThread(
                () -> {
                    ViewHolder viewHolder =
                            mBookmarkManagerTestingDelegate.getBookmarkViewHolderByPosition(
                                    /* position= */ 0);
                    Criteria.checkThat(viewHolder, Matchers.notNullValue());
                    Criteria.checkThat(viewHolder.itemView.getParent(), Matchers.notNullValue());
                    partnerRef.set(viewHolder);
                });
        ViewHolder partner = partnerRef.get();

        assertFalse(
                "Partner bookmarks folder should not be passively draggable",
                isViewHolderPassivelyDraggable(partner));
        assertFalse(
                "Partner bookmarks folder should not be actively draggable",
                isViewHoldersActivelyDraggable(partner));
    }

    private void assertMoreButtonGone(int position) {
        CriteriaHelper.pollUiThread(
                () -> {
                    View row = mBookmarkManagerTestingDelegate.getBookmarkRowByPosition(position);
                    Criteria.checkThat(row, Matchers.notNullValue());
                    Criteria.checkThat(row.getParent(), Matchers.notNullValue());
                    View more = row.findViewById(R.id.more);
                    assertNotNull(more);
                    assertEquals(View.GONE, more.getVisibility());
                });
    }

    private boolean isViewHolderPassivelyDraggable(ViewHolder viewHolder) {
        return runOnUiThreadBlocking(
                () -> mAdapter.getDragTouchHandlerForTest().isPassivelyDraggable(viewHolder));
    }

    private boolean isViewHoldersActivelyDraggable(ViewHolder viewHolder) {
        return runOnUiThreadBlocking(
                () -> mAdapter.getDragTouchHandlerForTest().isActivelyDraggable(viewHolder));
    }
}
