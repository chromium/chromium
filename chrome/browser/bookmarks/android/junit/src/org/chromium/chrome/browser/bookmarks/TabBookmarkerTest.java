// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;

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
import org.robolectric.Robolectric;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;

import java.util.Collections;

/** Unit tests for {@link TabBookmarker}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabBookmarkerTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BookmarkModel mBookmarkModel;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private BookmarkManagerOpener mBookmarkManagerOpener;
    @Mock private PriceDropNotificationManager mPriceDropNotificationManager;
    @Mock private Tab mTab;
    @Captor private ArgumentCaptor<Runnable> mModelLoadedCaptor;

    private Activity mActivity;
    private SettableNullableObservableSupplier<BookmarkModel> mBookmarkModelSupplier;
    private TabBookmarker mTabBookmarker;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        mBookmarkModelSupplier = ObservableSuppliers.createNullable(mBookmarkModel);
        mTabBookmarker =
                new TabBookmarker(
                        mActivity,
                        mBookmarkModelSupplier,
                        () -> mBottomSheetController,
                        () -> mSnackbarManager,
                        mBookmarkManagerOpener,
                        () -> mPriceDropNotificationManager,
                        () -> false,
                        (bookmarkId, tab) -> {});
    }

    @Test
    public void testPriceTracking_nullTabOrBookmarkModel_noOp() {
        mTabBookmarker.startOrModifyPriceTracking(/* currentTab= */ null, /* anchorView= */ null);
        mBookmarkModelSupplier.set(null);
        mTabBookmarker.startOrModifyPriceTracking(mTab, /* anchorView= */ null);
        mTabBookmarker.showPriceTrackingManagePopup(mTab, new View(mActivity));

        verifyNoInteractions(mBookmarkModel, mBottomSheetController, mBookmarkManagerOpener);
    }

    @Test
    public void testAddOrEditBookmarkAndReadingList_nullOrEmptyInput_noOp() {
        mTabBookmarker.addOrEditBookmark(/* tabToBookmark= */ (Tab) null, /* anchorView= */ null);
        mTabBookmarker.addToReadingList(/* tabToAdd= */ (Tab) null);
        mTabBookmarker.addOrEditBookmark(Collections.emptyList());

        verifyNoInteractions(mBookmarkModel);
    }

    @Test
    public void testAddOrEditBookmark_deferredModelLoadWithNullTabInList_noOp() {
        when(mBookmarkModel.isEditBookmarksEnabled()).thenReturn(true);

        mTabBookmarker.addOrEditBookmark(Collections.singletonList(null));

        verify(mBookmarkModel).finishLoadingBookmarkModel(mModelLoadedCaptor.capture());
        mModelLoadedCaptor.getValue().run();
        verify(mBookmarkModel, never()).getUserBookmarkIdForTab(any());
    }
}
