// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.junit.Assert.assertFalse;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;

import android.view.View;
import android.widget.CompoundButton;

import androidx.test.espresso.Espresso;
import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.commerce.PriceTrackingUtils;
import org.chromium.chrome.browser.commerce.PriceTrackingUtilsJni;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.sync.SyncTestRule;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.util.BookmarkTestUtil;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetFeatureMap;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetTestSupport;
import org.chromium.components.commerce.core.CommerceSubscription;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.power_bookmarks.PowerBookmarkMeta;
import org.chromium.components.power_bookmarks.ShoppingSpecifics;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.url.GURL;

import java.io.IOException;
import java.util.concurrent.ExecutionException;

/** Tests for the bookmark save flow. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
// TODO(crbug.com/40743432): Once SyncTestRule supports batching, investigate batching this suite.
@DoNotBatch(reason = "SyncTestRule doesn't support batching.")
public class BookmarkSaveFlowTest {
    @Rule(order = 0)
    public final SyncTestRule mSyncTestRule = new SyncTestRule();

    @Rule(order = 1)
    public final FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setBugComponent(ChromeRenderTestRule.Component.UI_BROWSER_BOOKMARKS)
                    .setRevision(3)
                    .build();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ShoppingService mShoppingService;
    @Mock private PriceTrackingUtils.Natives mMockPriceTrackingUtilsJni;
    @Mock private IdentityManager mIdentityManager;
    @Mock private PriceDropNotificationManager mPriceDropNotificationManager;

    private ChromeTabbedActivity mActivity;
    private BookmarkSaveFlowCoordinator mBookmarkSaveFlowCoordinator;
    private BottomSheetController mBottomSheetController;
    private BottomSheetTestSupport mBottomSheetTestSupport;
    private BookmarkModel mBookmarkModel;

    @Before
    public void setUp() throws ExecutionException {
        mCtaTestRule.startOnBlankPage();
        mSyncTestRule.setUpAccountAndSignInForTesting();
        mActivity = mCtaTestRule.getActivity();

        // Setup mocks.
        PriceTrackingUtilsJni.setInstanceForTesting(mMockPriceTrackingUtilsJni);
        doReturn(TestAccounts.ACCOUNT1).when(mIdentityManager).getPrimaryAccountInfo();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mBottomSheetController =
                            mActivity.getRootUiCoordinatorForTesting().getBottomSheetController();
                    mBottomSheetTestSupport = new BottomSheetTestSupport(mBottomSheetController);
                    mBookmarkModel = mActivity.getBookmarkModelForTesting();
                    mBookmarkSaveFlowCoordinator =
                            new BookmarkSaveFlowCoordinator(
                                    mActivity,
                                    mBottomSheetController,
                                    mShoppingService,
                                    ProfileManager.getLastUsedRegularProfile(),
                                    mIdentityManager,
                                    new BookmarkManagerOpenerImpl(),
                                    mPriceDropNotificationManager);
                });

        loadBookmarkModel();
        doAnswer(
                        (invocation) -> {
                            Callback<Boolean> callback = invocation.getArgument(3);
                            callback.onResult(true);
                            return null;
                        })
                .when(mMockPriceTrackingUtilsJni)
                .setPriceTrackingStateForBookmark(
                        any(Profile.class), anyLong(), anyBoolean(), any(), anyBoolean());
        doAnswer(
                        (invocation) -> {
                            Callback<Boolean> callback = invocation.getArgument(1);
                            callback.onResult(true);
                            return null;
                        })
                .when(mShoppingService)
                .subscribe(any(CommerceSubscription.class), any());
        doAnswer(
                        (invocation) -> {
                            Callback<Boolean> callback = invocation.getArgument(1);
                            callback.onResult(true);
                            return null;
                        })
                .when(mShoppingService)
                .unsubscribe(any(CommerceSubscription.class), any());
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testBookmarkSaveFlow() throws IOException {
        View view =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            BookmarkId id = addBookmark("Test bookmark", new GURL("http://a.com"));
                            mBookmarkSaveFlowCoordinator.show(id);
                            return mBookmarkSaveFlowCoordinator
                                    .getViewForTesting()
                                    .findViewById(R.id.container);
                        });
        mRenderTestRule.render(view, "bookmark_save_flow");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testBookmarkSaveFlow_improvedBookmarks_accountBookmarksEnabled()
            throws IOException {
        CriteriaHelper.pollUiThread(() -> mBookmarkModel.getAccountMobileFolderId() != null);
        View view =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            BookmarkId id = addBookmark("Test bookmark", new GURL("http://a.com"));
                            mBookmarkSaveFlowCoordinator.show(id);
                            return mBookmarkSaveFlowCoordinator
                                    .getViewForTesting()
                                    .findViewById(R.id.container);
                        });
        mRenderTestRule.render(view, "bookmark_save_flow_improved_account");
    }

    @Test
    @MediumTest
    public void testBookmarkSaveFlow_DestroyAfterHidden() throws IOException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkId id = addBookmark("Test bookmark", new GURL("http://a.com"));
                    mBookmarkSaveFlowCoordinator.show(id);
                    mBookmarkSaveFlowCoordinator.close();
                    return null;
                });
        CriteriaHelper.pollUiThread(
                () -> mBookmarkSaveFlowCoordinator.getIsDestroyedForTesting(),
                "Save flow coordinator not destroyed.");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testBookmarkSaveFlow_BookmarkMoved() throws IOException {
        View view =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            BookmarkId id = addBookmark("Test bookmark", new GURL("http://a.com"));
                            mBookmarkSaveFlowCoordinator.show(
                                    id,
                                    /* fromExplicitTrackUi= */ false,
                                    /* wasBookmarkMoved= */ true,
                                    /* isNewBookmark= */ false);
                            return mBookmarkSaveFlowCoordinator
                                    .getViewForTesting()
                                    .findViewById(R.id.container);
                        });
        mRenderTestRule.render(view, "bookmark_save_flow_bookmark_moved");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testBookmarkSaveFlow_WithShoppingListItem() throws IOException {
        View view =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            BookmarkId id = addBookmark("Test bookmark", new GURL("http://a.com"));
                            PowerBookmarkMeta.Builder meta =
                                    PowerBookmarkMeta.newBuilder()
                                            .setShoppingSpecifics(
                                                    ShoppingSpecifics.newBuilder()
                                                            .setProductClusterId(1234L)
                                                            .build());
                            mBookmarkModel.setPowerBookmarkMeta(id, meta.build());
                            mBookmarkSaveFlowCoordinator.show(
                                    id,
                                    /* fromExplicitTrackUi= */ false,
                                    /* wasBookmarkMoved= */ false,
                                    /* isNewBookmark= */ true,
                                    meta.build());
                            return mBookmarkSaveFlowCoordinator
                                    .getViewForTesting()
                                    .findViewById(R.id.container);
                        });
        mRenderTestRule.render(view, "bookmark_save_flow_shopping_list_item");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testBookmarkSaveFlow_WithShoppingListItem_fromHeuristicEntryPoint()
            throws IOException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkId id = addBookmark("Test bookmark", new GURL("http://a.com"));
                    PowerBookmarkMeta.Builder meta =
                            PowerBookmarkMeta.newBuilder()
                                    .setShoppingSpecifics(
                                            ShoppingSpecifics.newBuilder()
                                                    .setProductClusterId(1234L)
                                                    .build());
                    mBookmarkModel.setPowerBookmarkMeta(id, meta.build());

                    doAnswer(
                                    args -> {
                                        Callback<Boolean> callback = args.getArgument(2);
                                        callback.onResult(true);
                                        return null;
                                    })
                            .when(mMockPriceTrackingUtilsJni)
                            .isBookmarkPriceTracked(any(), anyLong(), any());

                    mBookmarkSaveFlowCoordinator.show(
                            id,
                            /* fromExplicitTrackUi= */ true,
                            /* wasBookmarkMoved= */ false,
                            /* isNewBookmark= */ false,
                            meta.build());
                    return null;
                });

        CriteriaHelper.pollUiThread(
                () -> {
                    CompoundButton toggle =
                            mBookmarkSaveFlowCoordinator
                                    .getViewForTesting()
                                    .findViewById(R.id.price_tracking_switch);
                    return toggle.isChecked();
                });

        View view =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                mBookmarkSaveFlowCoordinator
                                        .getViewForTesting()
                                        .findViewById(R.id.container));
        mRenderTestRule.render(view, "bookmark_save_flow_shopping_list_item_from_heuristic");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testBookmarkSaveFlow_WithShoppingListItem_fromHeuristicEntryPoint_saveFailed()
            throws IOException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkId id = addBookmark("Test bookmark", new GURL("http://a.com"));
                    PowerBookmarkMeta.Builder meta =
                            PowerBookmarkMeta.newBuilder()
                                    .setShoppingSpecifics(
                                            ShoppingSpecifics.newBuilder()
                                                    .setProductClusterId(1234L));
                    mBookmarkModel.setPowerBookmarkMeta(id, meta.build());

                    doAnswer(
                                    args -> {
                                        Callback<Boolean> callback = args.getArgument(2);
                                        callback.onResult(false);
                                        return null;
                                    })
                            .when(mMockPriceTrackingUtilsJni)
                            .isBookmarkPriceTracked(any(), anyLong(), any());

                    mBookmarkSaveFlowCoordinator.show(
                            id,
                            /* fromExplicitTrackUi= */ false,
                            /* wasBookmarkMoved= */ false,
                            /* isNewBookmark= */ false,
                            meta.build());
                    return null;
                });

        doAnswer(
                        (invocation) -> {
                            Callback<Boolean> callback = invocation.getArgument(3);
                            callback.onResult(false);
                            return null;
                        })
                .when(mMockPriceTrackingUtilsJni)
                .setPriceTrackingStateForBookmark(
                        any(Profile.class), anyLong(), anyBoolean(), any(), anyBoolean());
        doAnswer(
                        (invocation) -> {
                            Callback<Boolean> callback = invocation.getArgument(1);
                            callback.onResult(false);
                            return null;
                        })
                .when(mShoppingService)
                .subscribe(any(CommerceSubscription.class), any());
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);
        onView(withId(R.id.price_tracking_switch)).perform(click());

        // The failed save disables the price tracking row, so wait for that rather than the
        // unchecked switch, which is already unchecked before the click.
        CriteriaHelper.pollUiThread(
                () -> {
                    View root = mBookmarkSaveFlowCoordinator.getViewForTesting();
                    CompoundButton toggle = root.findViewById(R.id.price_tracking_switch);
                    return !toggle.isChecked()
                            && !root.findViewById(R.id.price_tracking_container).isEnabled();
                });

        View view =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                mBookmarkSaveFlowCoordinator
                                        .getViewForTesting()
                                        .findViewById(R.id.container));
        mRenderTestRule.render(
                view, "bookmark_save_flow_shopping_list_item_from_heuristic_save_failed");
    }

    @Test
    @MediumTest
    @EnableFeatures(BottomSheetFeatureMap.BOTTOM_SHEET_TYPES)
    public void testBookmarkSaveFlow_DoesNotShowScrim() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkId id = addBookmark("Test bookmark", new GURL("http://a.com"));
                    mBookmarkSaveFlowCoordinator.show(id);
                    return null;
                });
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        // The scrim is shown in onSheetOpened() for modal sheets, so it would be visible by now.
        boolean isShowingScrim =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                mBottomSheetController
                                        .getScrimManager()
                                        .getScrimVisibilitySupplier()
                                        .get());
        assertFalse("The save flow should not dim the page behind it.", isShowingScrim);
    }

    @Test
    @MediumTest
    public void testBookmarkSaveFlowEdit() throws IOException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BookmarkId id = addBookmark("Test bookmark", new GURL("http://a.com"));
                    mBookmarkSaveFlowCoordinator.show(
                            id,
                            /* fromExplicitTrackUi= */ false,
                            /* wasBookmarkMoved= */ false,
                            /* isNewBookmark= */ true);
                    return null;
                });

        onView(withId(R.id.edit_chev)).perform(click());
        onView(withText(mActivity.getResources().getString(R.string.edit_bookmark)))
                .check(matches(isDisplayed()));

        // Dismiss the activity.
        Espresso.pressBack();
    }

    private void loadBookmarkModel() {
        // Do not read partner bookmarks in setUp(), so that the lazy reading is covered.
        BookmarkTestUtil.readPartnerBookmarks(mCtaTestRule.getActivityTestRule());
        BookmarkTestUtil.waitForBookmarkModelLoaded();
    }

    private BookmarkId addBookmark(final String title, final GURL url) throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mBookmarkModel.addBookmark(
                                mBookmarkModel.getDefaultBookmarkFolder(), 0, title, url));
    }
}
