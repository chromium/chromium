// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.price_tracking;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.os.Looper;
import android.view.View;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;

import org.chromium.base.Callback;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.commerce.PriceTrackingUtils;
import org.chromium.chrome.browser.commerce.PriceTrackingUtilsJni;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonData;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonData.ButtonSpec;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonDataProvider;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonDataProvider.ButtonDataObserver;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.test.util.MockitoHelper;

import java.util.function.Supplier;

/** Unit test for {@link PriceTrackingButtonController}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PriceTrackingButtonControllerUnitTest {

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    private Activity mActivity;
    private NonNullObservableSupplier<Profile> mProfileSupplier;
    private SettableNullableObservableSupplier<BookmarkModel> mBookmarkModelSupplier;
    private SettableNullableObservableSupplier<Tab> mTabSupplier;
    private SettableNonNullObservableSupplier<Boolean> mPriceTrackingStateSupplier;
    @Mock private Tab mMockTab;
    @Mock private Supplier<TabBookmarker> mMockTabBookmarkerSupplier;
    @Mock private TabBookmarker mMockTabBookmarker;
    @Mock private BottomSheetController mMockBottomSheetController;
    @Mock private ModalDialogManager mMockModalDialogManager;
    @Mock private SnackbarManager mMockSnackbarManager;
    @Mock private Profile mMockProfile;
    @Mock private BookmarkModel mMockBookmarkModel;
    @Mock PriceTrackingUtils.Natives mMockPriceTrackingUtilsJni;
    @Mock private Tracker mMockTracker;
    @Captor private ArgumentCaptor<BottomSheetObserver> mBottomSheetObserverCaptor;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        PriceTrackingUtilsJni.setInstanceForTesting(mMockPriceTrackingUtilsJni);
        TrackerFactory.setTrackerForTests(mMockTracker);
        mPriceTrackingStateSupplier = ObservableSuppliers.createNonNull(false);
        mProfileSupplier = ObservableSuppliers.createNonNull(mMockProfile);
        mBookmarkModelSupplier = ObservableSuppliers.createNullable(mMockBookmarkModel);
        mTabSupplier = ObservableSuppliers.createNullable(mMockTab);
        when(mMockTab.getContext()).thenReturn(mActivity);
        when(mMockTabBookmarkerSupplier.get()).thenReturn(mMockTabBookmarker);
        when(mMockBookmarkModel.isEditBookmarksEnabled()).thenReturn(true);
    }

    private PriceTrackingButtonController createButtonController() {
        return new PriceTrackingButtonController(
                mActivity,
                mTabSupplier,
                mMockModalDialogManager,
                mMockBottomSheetController,
                mMockSnackbarManager,
                mMockTabBookmarkerSupplier,
                mProfileSupplier,
                mBookmarkModelSupplier,
                mPriceTrackingStateSupplier);
    }

    @Test
    public void testButtonShouldUpdateOnPriceTrackingChange() {
        ButtonDataObserver mockButtonObserver = mock(ButtonDataObserver.class);
        PriceTrackingButtonController priceTrackingButtonController = createButtonController();
        priceTrackingButtonController.addObserver(mockButtonObserver);

        ButtonSpec originalButtonSpec = priceTrackingButtonController.get(mMockTab).getButtonSpec();

        mPriceTrackingStateSupplier.set(true);
        verify(mockButtonObserver).buttonDataChanged(true);
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        ButtonSpec updatedButtonSpec = priceTrackingButtonController.get(mMockTab).getButtonSpec();

        Assert.assertNotEquals(
                originalButtonSpec.getContentDescription(),
                updatedButtonSpec.getContentDescription());
        Assert.assertNotEquals(originalButtonSpec.getDrawable(), updatedButtonSpec.getDrawable());
    }

    @Test
    public void testPriceTrackingButtonClick() {
        View view = new View(mActivity);
        PriceTrackingButtonController priceTrackingButtonController = createButtonController();
        ButtonData buttonData = priceTrackingButtonController.get(mMockTab);

        buttonData.getButtonSpec().getOnClickListener().onClick(view);

        verify(mMockTabBookmarker).startOrModifyPriceTracking(mMockTab, view);
        verify(mMockTracker).notifyEvent(EventConstants.SHOPPING_LIST_PRICE_TRACK_FROM_TOOLBAR);
    }

    @Test
    public void testPriceTrackingButtonClick_nullActiveTabOrBookmarkModel_noOp() {
        View view = new View(mActivity);
        PriceTrackingButtonController priceTrackingButtonController = createButtonController();
        ButtonData buttonData = priceTrackingButtonController.get(mMockTab);

        mTabSupplier.set(null);
        buttonData.getButtonSpec().getOnClickListener().onClick(view);

        mTabSupplier.set(mMockTab);
        mBookmarkModelSupplier.set(null);
        buttonData.getButtonSpec().getOnClickListener().onClick(view);

        verify(mMockTabBookmarker, never()).startOrModifyPriceTracking(any(), any());
        verify(mMockTracker, never()).notifyEvent(any());
    }

    @Test
    public void testPriceTrackingButtonClick_shouldRemoveTrackingWhenAlreadyTracking() {
        View view = new View(mActivity);

        BookmarkId bookmarkId = new BookmarkId(1234, BookmarkType.NORMAL);
        when(mMockBookmarkModel.getUserBookmarkIdForTab(mMockTab)).thenReturn(bookmarkId);
        ArgumentCaptor<Callback<Boolean>> jniCallbackArgumentCaptor =
                MockitoHelper.callbackCaptor();

        PriceTrackingButtonController priceTrackingButtonController = createButtonController();
        mPriceTrackingStateSupplier.set(true);

        ButtonData buttonData = priceTrackingButtonController.get(mMockTab);
        Assert.assertEquals(
                mActivity.getString(R.string.disable_price_tracking_menu_item),
                buttonData.getButtonSpec().getContentDescription());

        buttonData.getButtonSpec().getOnClickListener().onClick(view);

        verify(mMockTabBookmarker, never()).startOrModifyPriceTracking(any(), any());
        verify(mMockTracker, never())
                .notifyEvent(EventConstants.SHOPPING_LIST_PRICE_TRACK_FROM_TOOLBAR);
        verify(mMockPriceTrackingUtilsJni)
                .setPriceTrackingStateForBookmark(
                        eq(mMockProfile),
                        eq(bookmarkId.getId()),
                        /* enabled= */ eq(false),
                        jniCallbackArgumentCaptor.capture(),
                        /* bookmarkCreatedForPriceTracking= */ eq(false));

        jniCallbackArgumentCaptor.getValue().onResult(/* result= */ true);

        verify(mMockSnackbarManager).showSnackbar(any());
    }

    @Test
    public void testPriceTrackingButtonClick_editSpecShown_opensPopupEvenIfPopupGatingChanged() {
        View view = new View(mActivity);
        when(mMockTabBookmarker.shouldUseBookmarkPopup()).thenReturn(true);

        PriceTrackingButtonController priceTrackingButtonController = createButtonController();
        mPriceTrackingStateSupplier.set(true);
        ButtonData buttonData = priceTrackingButtonController.get(mMockTab);
        Assert.assertEquals(
                mActivity.getString(R.string.edit_price_tracking_button_description),
                buttonData.getButtonSpec().getContentDescription());

        // The click must follow the shown "Edit" label, not re-evaluated popup gating.
        when(mMockTabBookmarker.shouldUseBookmarkPopup()).thenReturn(false);
        buttonData.getButtonSpec().getOnClickListener().onClick(view);

        verify(mMockTabBookmarker).showPriceTrackingManagePopup(mMockTab, view);
        verify(mMockTabBookmarker, never()).startOrModifyPriceTracking(any(), any());
        verify(mMockTracker, never()).notifyEvent(any());
        verify(mMockPriceTrackingUtilsJni, never())
                .setPriceTrackingStateForBookmark(
                        /* profile= */ any(),
                        /* bookmarkId= */ anyLong(),
                        /* enabled= */ anyBoolean(),
                        /* callback= */ any(),
                        /* bookmarkCreatedForPriceTracking= */ anyBoolean());
    }

    @Test
    public void testPriceTrackingButtonClick_desktopEditBookmarksDisabled_untracksWithoutPopup() {
        View view = new View(mActivity);
        BookmarkId bookmarkId = new BookmarkId(1234, BookmarkType.NORMAL);
        when(mMockBookmarkModel.getUserBookmarkIdForTab(mMockTab)).thenReturn(bookmarkId);
        when(mMockBookmarkModel.isEditBookmarksEnabled()).thenReturn(false);
        when(mMockTabBookmarker.shouldUseBookmarkPopup()).thenReturn(true);

        PriceTrackingButtonController priceTrackingButtonController = createButtonController();
        mPriceTrackingStateSupplier.set(true);
        ButtonData buttonData = priceTrackingButtonController.get(mMockTab);
        Assert.assertEquals(
                mActivity.getString(R.string.disable_price_tracking_menu_item),
                buttonData.getButtonSpec().getContentDescription());

        buttonData.getButtonSpec().getOnClickListener().onClick(view);

        // The popup would let the user edit or remove the bookmark, which the policy forbids.
        verify(mMockTabBookmarker, never()).showPriceTrackingManagePopup(any(), any());
        verify(mMockTabBookmarker, never()).startOrModifyPriceTracking(any(), any());
        verify(mMockPriceTrackingUtilsJni)
                .setPriceTrackingStateForBookmark(
                        eq(mMockProfile),
                        eq(bookmarkId.getId()),
                        /* enabled= */ eq(false),
                        /* callback= */ any(),
                        /* bookmarkCreatedForPriceTracking= */ eq(false));
    }

    @Test
    public void testPriceTrackingButton_IsDisabledWhenBottomSheetAppears() {
        PriceTrackingButtonController priceTrackingButtonController = createButtonController();
        ButtonDataProvider.ButtonDataObserver buttonDataObserver =
                Mockito.mock(ButtonDataProvider.ButtonDataObserver.class);
        priceTrackingButtonController.addObserver(buttonDataObserver);
        ButtonData buttonData = priceTrackingButtonController.get(mMockTab);

        // The controller should have registered an observer to listen to bottom sheet events.
        verify(mMockBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());

        mBottomSheetObserverCaptor
                .getValue()
                .onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);

        Assert.assertFalse(buttonData.isEnabled());
        verify(buttonDataObserver).buttonDataChanged(true);
    }

    @Test
    public void testPriceTrackingButton_IsReenabledWhenBottomSheetDismissed() {
        PriceTrackingButtonController priceTrackingButtonController = createButtonController();

        ButtonDataProvider.ButtonDataObserver buttonDataObserver =
                Mockito.mock(ButtonDataProvider.ButtonDataObserver.class);
        priceTrackingButtonController.addObserver(buttonDataObserver);
        ButtonData buttonData = priceTrackingButtonController.get(mMockTab);

        // The controller should have registered an observer to listen to bottom sheet events.
        verify(mMockBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());

        // Show bottom sheet to disable button.
        mBottomSheetObserverCaptor
                .getValue()
                .onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);

        // Close the bottom sheet, button should be enabled again.
        mBottomSheetObserverCaptor
                .getValue()
                .onSheetStateChanged(SheetState.HIDDEN, StateChangeReason.NONE);

        // After the bottom sheet is closed the button should be enabled.
        Assert.assertTrue(buttonData.isEnabled());
        // We should have notified of changes twice (when disabled and when enabled again).
        verify(buttonDataObserver, times(2)).buttonDataChanged(true);
    }

    @Test
    public void testPriceTrackingButton_testIsCheckedState() {
        PriceTrackingButtonController priceTrackingButtonController = createButtonController();
        // Initialize to false.
        mPriceTrackingStateSupplier.set(false);
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        ButtonData buttonData = priceTrackingButtonController.get(mMockTab);
        Assert.assertFalse(buttonData.getButtonSpec().isChecked());

        // Setting this value to true will trigger PriceTrackingButtonController#updateButtonIcon ->
        // AdaptiveToolbarButtonController#buttonDataChanged  ->
        // OptionalBrowsingModeButtonController#updateCurrentOptionalButton ->
        // AdaptiveToolbarButtonController#get.

        mPriceTrackingStateSupplier.set(true);
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        ButtonData buttonDataNew = priceTrackingButtonController.get(mMockTab);
        Assert.assertTrue(buttonDataNew.getButtonSpec().isChecked());
    }
}
