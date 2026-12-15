// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeast;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.ui.test.util.MockitoHelper.doCallback;
import static org.chromium.ui.test.util.MockitoHelper.doRunnable;

import android.app.Activity;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.drawable.Drawable;
import android.os.Bundle;
import android.util.Pair;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.ViewGroup;

import androidx.annotation.ColorInt;
import androidx.annotation.StringRes;
import androidx.lifecycle.LifecycleOwner;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;
import androidx.recyclerview.widget.RecyclerView.OnScrollListener;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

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
import org.robolectric.ParameterizedRobolectricTestRunner;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameters;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.bookmarks.BookmarkListEntry.ViewType;
import org.chromium.chrome.browser.bookmarks.BookmarkMetrics.BookmarkManagerFilter;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs.BookmarkRowDisplayPref;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs.BookmarkRowSortOrder;
import org.chromium.chrome.browser.bookmarks.BookmarkUiState.BookmarkUiMode;
import org.chromium.chrome.browser.bookmarks.ImprovedBookmarkRow.Location;
import org.chromium.chrome.browser.bookmarks.ImprovedBookmarkRowProperties.ImageVisibility;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils;
import org.chromium.chrome.browser.commerce.PriceTrackingUtils;
import org.chromium.chrome.browser.commerce.PriceTrackingUtilsJni;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactoryJni;
import org.chromium.chrome.browser.device_reauth.BiometricStatus;
import org.chromium.chrome.browser.device_reauth.DeviceAuthAvailabilityCheckerBridge;
import org.chromium.chrome.browser.device_reauth.ReauthenticatorBridge;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.incognito.IncognitoUtilsJni;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileResolver;
import org.chromium.chrome.browser.profiles.ProfileResolverJni;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.native_page.BasicNativePage;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.dragreorder.DragReorderableRecyclerViewAdapter;
import org.chromium.components.browser_ui.widget.dragreorder.DragStateDelegate;
import org.chromium.components.browser_ui.widget.dragreorder.DragTouchHandler;
import org.chromium.components.browser_ui.widget.dragreorder.DragTouchHandler.DragListener;
import org.chromium.components.browser_ui.widget.dragreorder.DragTouchHandler.DraggabilityProvider;
import org.chromium.components.browser_ui.widget.search.SearchBoxProperties;
import org.chromium.components.browser_ui.widget.selectable_list.SelectableListLayout;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate.SelectionObserver;
import org.chromium.components.commerce.core.CommerceFeatureUtils;
import org.chromium.components.commerce.core.CommerceFeatureUtilsJni;
import org.chromium.components.commerce.core.CommerceSubscription;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.commerce.core.SubscriptionsObserver;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.payments.ui.CurrencyFormatter;
import org.chromium.components.payments.ui.CurrencyFormatterJni;
import org.chromium.components.power_bookmarks.PowerBookmarkMeta;
import org.chromium.components.power_bookmarks.ProductPrice;
import org.chromium.components.power_bookmarks.ShoppingSpecifics;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.sync.DataType;
import org.chromium.components.sync.LocalDataDescription;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.SyncService.SyncStateChangedListener;
import org.chromium.components.url_formatter.SchemeDisplay;
import org.chromium.components.url_formatter.UrlFormatter;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.Clipboard;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.listmenu.BasicListMenu;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.ListObservable;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Set;
import java.util.function.BooleanSupplier;
import java.util.function.Consumer;

/**
 * Unit tests for {@link BookmarkManagerMediator}.
 *
 * <p>TODO(crbug.com/493130564): Revert to regular runner after
 * MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS launch.
 *
 * <p>TODO(crbug.com/493130564): Revert static initialization of GURLs after
 * MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS launch. More details here:
 * https://crrev.com/c/7637775/comment/33ae0a47_b5b73afc
 */
@RunWith(ParameterizedRobolectricTestRunner.class)
@DisableFeatures({
    ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT,
    ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP,
    ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG
})
public class BookmarkManagerMediatorTest {
    /**
     * Minimal subclass to control back-press supplier and handling without needing to inflate and
     * configure a full {@link SelectableListToolbar}.
     */
    private static class TestSelectableListLayout extends SelectableListLayout<BookmarkId> {
        private final SettableNonNullObservableSupplier<Boolean> mBackPressSupplier =
                ObservableSuppliers.createNonNull(false);

        TestSelectableListLayout(Context context) {
            super(context, /* attrs= */ null);
        }

        void setHandleBackPress(boolean handleBackPress) {
            mBackPressSupplier.set(handleBackPress);
        }

        @Override
        public boolean onBackPressed() {
            if (mBackPressSupplier.get()) {
                mBackPressSupplier.set(false);
                return true;
            }
            return false;
        }

        @Override
        public NonNullObservableSupplier<Boolean> getHandleBackPressChangedSupplier() {
            return mBackPressSupplier;
        }
    }

    @Parameters(name = "{index}_isIdentityMgr={0}")
    public static Collection parameters() {
        return Arrays.asList(false, true);
    }

    @Rule(order = Rule.DEFAULT_ORDER - 1)
    public final BaseRobolectricTestRule mBaseRule = new BaseRobolectricTestRule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Rule public AccountManagerTestRule mAccountManagerTestRule = new AccountManagerTestRule();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.LENIENT);

    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private BookmarkModel mBookmarkModel;
    @Mock private BookmarkOpener mBookmarkOpener;
    @Mock private SelectionDelegate<BookmarkId> mSelectionDelegate;
    @Mock private BookmarkUiObserver mBookmarkUiObserver;
    @Mock private Profile mProfile;
    @Mock private Profile mOriginalProfile;
    @Mock private ProfileResolver.Natives mProfileResolverNatives;
    @Mock private SyncService mSyncService;
    @Mock private IdentityServicesProvider mIdentityServicesProvider;
    @Mock private SigninManager mSigninManager;
    @Mock private IdentityManager mIdentityManager;
    @Mock private BookmarkUndoController mBookmarkUndoController;
    @Mock private Runnable mHideKeyboardRunnable;
    @Mock private CurrencyFormatter.Natives mCurrencyFormatterJniMock;
    @Mock private IncognitoUtils.Natives mIncognitoUtilsNatives;
    @Mock private Tracker mTracker;
    @Mock private BookmarkImageFetcher mBookmarkImageFetcher;
    @Mock private Drawable mDrawable;
    @Mock private ShoppingServiceFactory.Natives mShoppingServiceFactoryJniMock;
    @Mock private ShoppingService mShoppingService;
    @Mock private CommerceFeatureUtils.Natives mCommerceFeatureUtilsJniMock;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private Clipboard mClipboard;
    @Mock private BooleanSupplier mCanShowPromo;
    @Mock private PriceTrackingUtils.Natives mPriceTrackingUtilsJniMock;
    @Mock private ListObservable.ListObserver<Void> mListObserver;
    @Mock private Consumer<OnScrollListener> mOnScrollListenerConsumer;
    @Mock private BasicNativePage mNativePage;
    @Mock private ReauthenticatorBridge mReauthenticatorMock;
    @Mock private BookmarkManagerOpener mBookmarkManagerOpener;
    @Mock private PriceDropNotificationManager mPriceDropNotificationManager;

    @Captor private ArgumentCaptor<BookmarkModelObserver> mBookmarkModelObserverArgumentCaptor;
    @Captor private ArgumentCaptor<SelectionObserver<BookmarkId>> mSelectionObserver;
    @Captor private ArgumentCaptor<DragListener> mDragListenerArgumentCaptor;
    @Captor private ArgumentCaptor<SyncStateChangedListener> mSyncStateChangedListenerCaptor;
    @Captor private ArgumentCaptor<Runnable> mFinishLoadingBookmarkModelCaptor;
    @Captor private ArgumentCaptor<OnScrollListener> mOnScrollListenerCaptor;
    @Captor private ArgumentCaptor<SubscriptionsObserver> mSubscriptionsObserver;
    @Captor private ArgumentCaptor<Snackbar> mSnackbarCaptor;
    @Captor private ArgumentCaptor<Callback<List<BookmarkId>>> mPriceTrackedBookmarksCallbackCaptor;

    private GURL mExampleUrl;
    private String mExampleUrlFormatted;
    private int mId = 1;
    private final SettableNonNullObservableSupplier<Boolean> mBackPressStateSupplier =
            ObservableSuppliers.createNonNull(false);
    private final BookmarkId mRootFolderId = new BookmarkId(mId++, BookmarkType.NORMAL);
    private final BookmarkId mDesktopFolderId = new BookmarkId(mId++, BookmarkType.NORMAL);
    private final BookmarkId mMobileFolderId = new BookmarkId(mId++, BookmarkType.NORMAL);
    private final BookmarkId mOtherFolderId = new BookmarkId(mId++, BookmarkType.NORMAL);
    private final BookmarkId mFolderId1 = new BookmarkId(mId++, BookmarkType.NORMAL);
    private final BookmarkId mFolderId2 = new BookmarkId(mId++, BookmarkType.NORMAL);
    private final BookmarkId mFolderId3 = new BookmarkId(mId++, BookmarkType.NORMAL);
    private final BookmarkId mBookmarkId21 = new BookmarkId(mId++, BookmarkType.NORMAL);
    private final BookmarkId mReadingListFolderId =
            new BookmarkId(mId++, BookmarkType.READING_LIST);
    private final BookmarkId mReadingListId = new BookmarkId(mId++, BookmarkType.READING_LIST);
    private final BookmarkId mPriceTrackedBookmarkId = new BookmarkId(mId++, BookmarkType.NORMAL);
    private final BookmarkId mPartnerBookmarkFolderId = new BookmarkId(mId++, BookmarkType.PARTNER);

    private BookmarkItem mDesktopFolderItem;
    private BookmarkItem mMobileFolderItem;
    private BookmarkItem mOtherFolderItem;
    private BookmarkItem mFolderItem1;
    private BookmarkItem mFolderItem2;
    private BookmarkItem mFolderItem3;
    private BookmarkItem mBookmarkItem21;
    private BookmarkItem mReadingListFolderItem;
    private BookmarkItem mReadingListItem;
    private BookmarkItem mPriceTrackedBookmarkItem;
    private BookmarkItem mPartnerBookmarkFolderItem;

    private final ModelList mModelList = new ModelList();
    private Bitmap mBitmap;

    private BookmarkUiPrefs mBookmarkUiPrefs;
    private Activity mActivity;
    private TestSelectableListLayout mSelectableListLayout;
    private RecyclerView mRecyclerView;
    private Boolean mInTouchModeOverride;
    private LinearLayoutManager mLayoutManager;
    private BookmarkManagerMediator mMediator;
    private DragReorderableRecyclerViewAdapter mDragReorderableRecyclerViewAdapter;
    private DragTouchHandler mDragTouchHandler;
    private final boolean mIsIdentityManagerSourceOfAccounts;

    public BookmarkManagerMediatorTest(boolean isIdentityManagerSourceOfAccounts) {
        mIsIdentityManagerSourceOfAccounts = isIdentityManagerSourceOfAccounts;
    }

    @Before
    public void setUp() {
        FeatureOverrides.overrideFlag(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
                mIsIdentityManagerSourceOfAccounts);

        mExampleUrl = JUnitTestGURLs.EXAMPLE_URL;
        mExampleUrlFormatted =
                UrlFormatter.formatUrlForSecurityDisplay(
                        mExampleUrl, SchemeDisplay.OMIT_HTTP_AND_HTTPS);

        mBitmap = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);
        PrefService prefService = PrefService.createForTesting();
        prefService.setInteger(Pref.BOOKMARKS_ROW_DISPLAY, BookmarkRowDisplayPref.VISUAL);
        prefService.setInteger(Pref.BOOKMARKS_ROW_SORT_ORDER, BookmarkRowSortOrder.MANUAL);
        UserPrefs.setPrefServiceForTesting(mOriginalProfile, prefService);
        mBookmarkUiPrefs = new BookmarkUiPrefs(prefService);
        mDesktopFolderItem =
                new BookmarkItem(
                        mDesktopFolderId,
                        "Bookmarks bar",
                        null,
                        true,
                        mRootFolderId,
                        false,
                        false,
                        0,
                        false,
                        0,
                        false);
        mMobileFolderItem =
                new BookmarkItem(
                        mMobileFolderId,
                        "Mobile bookmarks",
                        null,
                        true,
                        mRootFolderId,
                        false,
                        false,
                        0,
                        false,
                        0,
                        false);
        mOtherFolderItem =
                new BookmarkItem(
                        mOtherFolderId,
                        "Other bookmarks",
                        null,
                        true,
                        mRootFolderId,
                        false,
                        false,
                        0,
                        false,
                        0,
                        false);
        mFolderItem1 =
                new BookmarkItem(
                        mFolderId1,
                        "Folder1",
                        null,
                        true,
                        mRootFolderId,
                        true,
                        false,
                        0,
                        false,
                        0,
                        false);
        mFolderItem2 =
                new BookmarkItem(
                        mFolderId2,
                        "Folder2",
                        null,
                        true,
                        mFolderId1,
                        true,
                        false,
                        0,
                        false,
                        0,
                        false);
        mFolderItem3 =
                new BookmarkItem(
                        mFolderId3,
                        "Folder3",
                        null,
                        true,
                        mFolderId1,
                        true,
                        false,
                        0,
                        false,
                        0,
                        false);
        mBookmarkItem21 =
                new BookmarkItem(
                        mBookmarkId21,
                        "Bookmark21",
                        mExampleUrl,
                        false,
                        mFolderId2,
                        true,
                        false,
                        0,
                        false,
                        0,
                        false);
        mReadingListFolderItem =
                new BookmarkItem(
                        mReadingListFolderId,
                        "Reading List",
                        null,
                        true,
                        mRootFolderId,
                        false,
                        false,
                        0,
                        false,
                        0,
                        false);
        mReadingListItem =
                new BookmarkItem(
                        mReadingListId,
                        mExampleUrl.getSpec(),
                        mExampleUrl,
                        false,
                        mReadingListFolderId,
                        true,
                        false,
                        0,
                        false,
                        0,
                        false);
        mPriceTrackedBookmarkItem =
                new BookmarkItem(
                        mPriceTrackedBookmarkId,
                        "Price tracked bookmark",
                        mExampleUrl,
                        false,
                        mMobileFolderId,
                        true,
                        false,
                        0,
                        false,
                        0,
                        false);
        mPartnerBookmarkFolderItem =
                new BookmarkItem(
                        mPartnerBookmarkFolderId,
                        "Partner bookmarks",
                        null,
                        true,
                        mMobileFolderId,
                        false,
                        false,
                        0,
                        false,
                        0,
                        false);

        mActivityScenarioRule.getScenario().onActivity(this::onActivity);
    }

    @SuppressWarnings("DirectInvocationOnMock")
    private void onActivity(Activity activity) {
        IncognitoUtilsJni.setInstanceForTesting(mIncognitoUtilsNatives);
        doReturn(false).when(mIncognitoUtilsNatives).getIncognitoModeEnabled(any());
        mActivity = activity;

        // Setup CurrencyFormatter.
        CurrencyFormatterJni.setInstanceForTesting(mCurrencyFormatterJniMock);
        ShoppingServiceFactoryJni.setInstanceForTesting(mShoppingServiceFactoryJniMock);
        CommerceFeatureUtilsJni.setInstanceForTesting(mCommerceFeatureUtilsJniMock);

        // Setup Profile
        doReturn(mOriginalProfile).when(mProfile).getOriginalProfile();
        ProfileResolverJni.setInstanceForTesting(mProfileResolverNatives);

        // Setup ShoppingServiceFactory
        doReturn(mShoppingService).when(mShoppingServiceFactoryJniMock).getForProfile(any());

        // Setup TrackerFactory.
        TrackerFactory.setTrackerForTests(mTracker);

        // Setup BookmarkModel.
        doReturn(false).when(mBookmarkModel).areAccountBookmarkFoldersActive();
        doReturn(mRootFolderId).when(mBookmarkModel).getRootFolderId();
        doReturn(mRootFolderId).when(mBookmarkModel).getDefaultFolderViewLocation();
        doReturn(mDesktopFolderId).when(mBookmarkModel).getDesktopFolderId();
        doReturn(mDesktopFolderItem).when(mBookmarkModel).getBookmarkById(mDesktopFolderId);
        doReturn(mMobileFolderId).when(mBookmarkModel).getMobileFolderId();
        doReturn(mMobileFolderItem).when(mBookmarkModel).getBookmarkById(mMobileFolderId);
        doReturn(mPriceTrackedBookmarkItem)
                .when(mBookmarkModel)
                .getBookmarkById(mPriceTrackedBookmarkId);
        doReturn(mPartnerBookmarkFolderItem)
                .when(mBookmarkModel)
                .getBookmarkById(mPartnerBookmarkFolderId);
        doReturn(Arrays.asList(mPriceTrackedBookmarkId))
                .when(mBookmarkModel)
                .getChildIds(mMobileFolderId);
        doReturn(mOtherFolderId).when(mBookmarkModel).getOtherFolderId();
        doReturn(mOtherFolderItem).when(mBookmarkModel).getBookmarkById(mOtherFolderId);
        doReturn(mReadingListFolderId).when(mBookmarkModel).getLocalOrSyncableReadingListFolder();
        doReturn(mReadingListFolderItem).when(mBookmarkModel).getBookmarkById(mReadingListFolderId);
        doReturn(true).when(mBookmarkModel).isReadingListFolder(mReadingListFolderId);
        doReturn(true).when(mBookmarkModel).doesBookmarkExist(any());
        doReturn(Arrays.asList(mFolderId2, mFolderId3))
                .when(mBookmarkModel)
                .getChildIds(mFolderId1);
        doReturn(mFolderItem1).when(mBookmarkModel).getBookmarkById(mFolderId1);
        doReturn(mFolderItem2).when(mBookmarkModel).getBookmarkById(mFolderId2);
        doReturn(mFolderItem3).when(mBookmarkModel).getBookmarkById(mFolderId3);
        doReturn(mBookmarkItem21).when(mBookmarkModel).getBookmarkById(mBookmarkId21);
        doReturn(Arrays.asList(mBookmarkId21)).when(mBookmarkModel).getChildIds(mFolderId2);
        doReturn(1).when(mBookmarkModel).getTotalBookmarkCount(mFolderId2);
        doReturn(Arrays.asList(mReadingListId))
                .when(mBookmarkModel)
                .getChildIds(mReadingListFolderId);
        doReturn(mReadingListFolderItem).when(mBookmarkModel).getBookmarkById(mReadingListFolderId);
        doReturn(mReadingListItem).when(mBookmarkModel).getBookmarkById(mReadingListId);
        doReturn(true).when(mBookmarkModel).isFolderVisible(any());
        doReturn(
                        Arrays.asList(
                                mDesktopFolderId,
                                mMobileFolderId,
                                mOtherFolderId,
                                mReadingListFolderId))
                .when(mBookmarkModel)
                .getTopLevelFolderIds();
        doAnswer(i -> mBookmarkModel.getTopLevelFolderIds())
                .when(mBookmarkModel)
                .getTopLevelFolderIds(/* forceVisibleMask= */ anyInt());

        // Setup SelectableListLayout and RecyclerView.
        mSelectableListLayout = new TestSelectableListLayout(mActivity);
        mRecyclerView =
                new RecyclerView(mActivity) {
                    @Override
                    public boolean isInTouchMode() {
                        return mInTouchModeOverride != null
                                ? mInTouchModeOverride
                                : super.isInTouchMode();
                    }
                };
        mLayoutManager = spy(new LinearLayoutManager(mActivity));
        mRecyclerView.setLayoutManager(mLayoutManager);
        mActivity.setContentView(mRecyclerView);

        // Setup BookmarkUIObserver.
        doRunnable(() -> mMediator.removeUiObserver(mBookmarkUiObserver))
                .when(mBookmarkUiObserver)
                .onDestroy();

        // Setup BookmarkUiPrefs.
        mBookmarkUiPrefs.setBookmarkRowDisplayPref(BookmarkRowDisplayPref.COMPACT);

        // Setup sync/identify mocks.
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        IdentityServicesProvider.setInstanceForTests(mIdentityServicesProvider);
        doReturn(mSigninManager).when(mIdentityServicesProvider).getSigninManager(any());
        doReturn(mIdentityManager).when(mSigninManager).getIdentityManager();
        doReturn(mIdentityManager).when(mIdentityServicesProvider).getIdentityManager(any());

        // Setup image fetching.
        doAnswer(
                        (invocation) -> {
                            Callback<Pair<Drawable, Drawable>> callback = invocation.getArgument(1);
                            callback.onResult(new Pair<>(mDrawable, mDrawable));
                            return null;
                        })
                .when(mBookmarkImageFetcher)
                .fetchFirstTwoImagesForFolder(any(), anyInt(), any());
        doAnswer(
                        (invocation) -> {
                            Callback<Drawable> callback = invocation.getArgument(1);
                            callback.onResult(mDrawable);
                            return null;
                        })
                .when(mBookmarkImageFetcher)
                .fetchImageForBookmarkWithFaviconFallback(any(), anyInt(), any());
        doAnswer(
                        (invocation) -> {
                            Callback<Drawable> callback = invocation.getArgument(1);
                            callback.onResult(mDrawable);
                            return null;
                        })
                .when(mBookmarkImageFetcher)
                .fetchFaviconForBookmark(any(), any());

        // Setup price tracking utils.
        doReturn(true).when(mCommerceFeatureUtilsJniMock).isShoppingListEligible(anyLong());
        PriceTrackingUtilsJni.setInstanceForTesting(mPriceTrackingUtilsJniMock);
        doCallback(3, (Callback<Boolean> callback) -> callback.onResult(true))
                .when(mPriceTrackingUtilsJniMock)
                .setPriceTrackingStateForBookmark(
                        any(), anyLong(), anyBoolean(), any(), anyBoolean());
        doCallback(
                        0,
                        (Callback<List<BookmarkId>> callback) -> {
                            callback.onResult(Arrays.asList(mPriceTrackedBookmarkId));
                        })
                .when(mShoppingService)
                .getAllPriceTrackedBookmarks(any());
        ShoppingSpecifics trackedShoppingSpecifics =
                ShoppingSpecifics.newBuilder().setProductClusterId(1).build();
        PowerBookmarkMeta shoppingMetaTracked =
                PowerBookmarkMeta.newBuilder()
                        .setShoppingSpecifics(trackedShoppingSpecifics)
                        .build();
        doReturn(true)
                .when(mShoppingService)
                .isSubscribedFromCache(
                        PowerBookmarkUtils.createCommerceSubscriptionForShoppingSpecifics(
                                trackedShoppingSpecifics));
        doReturn(shoppingMetaTracked)
                .when(mBookmarkModel)
                .getPowerBookmarkMeta(mPriceTrackedBookmarkId);
        doReturn(true).when(mCommerceFeatureUtilsJniMock).isShoppingListEligible(anyLong());

        ReauthenticatorBridge.setInstanceForTesting(mReauthenticatorMock);
        DeviceAuthAvailabilityCheckerBridge.setBiometricAvailabilityStatusForTesting(
                BiometricStatus.BIOMETRICS_AVAILABLE);

        mDragTouchHandler = spy(new DragTouchHandler(mActivity, mModelList));
        mDragReorderableRecyclerViewAdapter =
                spy(
                        new DragReorderableRecyclerViewAdapter(
                                mActivity, mModelList, mDragTouchHandler));
        mMediator =
                new BookmarkManagerMediator(
                        mActivity,
                        (LifecycleOwner) mActivity,
                        mModalDialogManager,
                        mBookmarkModel,
                        mBookmarkOpener,
                        mSelectableListLayout,
                        mSelectionDelegate,
                        mRecyclerView,
                        mDragReorderableRecyclerViewAdapter,
                        mDragTouchHandler,
                        /* isDialogUi= */ true,
                        mBackPressStateSupplier,
                        mProfile,
                        mBookmarkUndoController,
                        mModelList,
                        mBookmarkUiPrefs,
                        mHideKeyboardRunnable,
                        mBookmarkImageFetcher,
                        mShoppingService,
                        mSnackbarManager,
                        mCanShowPromo,
                        mOnScrollListenerConsumer,
                        mBookmarkManagerOpener,
                        mPriceDropNotificationManager,
                        mClipboard);
        mMediator.onAttachedToWindow();
        mMediator.addUiObserver(mBookmarkUiObserver);

        RobolectricUtil.runAllBackgroundAndUi();
    }

    private void finishLoading() {
        when(mBookmarkModel.isBookmarkModelLoaded()).thenReturn(true);
        verify(mBookmarkModel, atLeast(0))
                .finishLoadingBookmarkModel(mFinishLoadingBookmarkModelCaptor.capture());
        for (Runnable finishLoadingBookmarkModel :
                mFinishLoadingBookmarkModelCaptor.getAllValues()) {
            finishLoadingBookmarkModel.run();
        }
    }

    private void layoutRecyclerView() {
        mRecyclerView.setAdapter(
                new RecyclerView.Adapter<RecyclerView.ViewHolder>() {
                    @Override
                    public RecyclerView.ViewHolder onCreateViewHolder(
                            ViewGroup parent, int viewType) {
                        View rowView = new View(parent.getContext());
                        rowView.setLayoutParams(
                                new ViewGroup.LayoutParams(/* width= */ 100, /* height= */ 50));
                        rowView.setFocusable(true);
                        rowView.setFocusableInTouchMode(true);
                        return new RecyclerView.ViewHolder(rowView) {};
                    }

                    @Override
                    public void onBindViewHolder(RecyclerView.ViewHolder holder, int position) {}

                    @Override
                    public int getItemCount() {
                        return mModelList.size();
                    }
                });
        mRecyclerView.measure(
                MeasureSpec.makeMeasureSpec(/* size= */ 500, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(/* size= */ 1000, MeasureSpec.EXACTLY));
        mRecyclerView.layout(/* left= */ 0, /* top= */ 0, /* right= */ 500, /* bottom= */ 1000);
    }

    private void verifyBookmarkListMenuItem(
            ListItem item, @StringRes int titleId, boolean enabled) {
        assertEquals(item.model.get(ListMenuItemProperties.TITLE_ID), titleId);
        assertEquals(item.model.get(ListMenuItemProperties.ENABLED), enabled);
    }

    private void verifyCurrentViewTypes(int... expectedViewTypes) {
        BookmarkModelListTestUtil.verifyModelListHasViewTypes(mModelList, expectedViewTypes);
    }

    private void verifyCurrentBookmarkIds(BookmarkId... expectedBookmarkIds) {
        BookmarkModelListTestUtil.verifyModelListHasBookmarkIds(mModelList, expectedBookmarkIds);
    }

    private void stubPriceTrackedBookmarks(BookmarkId... bookmarkIds) {
        doCallback(
                        /* index= */ 0,
                        (Callback<List<BookmarkId>> callback) ->
                                callback.onResult(Arrays.asList(bookmarkIds)))
                .when(mShoppingService)
                .getAllPriceTrackedBookmarks(any());
    }

    private PropertyModel getSearchBoxModel() {
        return mModelList.get(0).model;
    }

    private boolean isShoppingChipVisible() {
        return getSearchBoxModel().get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_VISIBILITY);
    }

    private void openMobileFolderWithShoppingFilterEnabled() {
        mMediator.openFolder(mMobileFolderId);
        assertTrue(isShoppingChipVisible());
        getSearchBoxModel()
                .get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_TOGGLE_CALLBACK)
                .onResult(/* result= */ true);
        assertTrue(getSearchBoxModel().get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_SELECTED));
    }

    @Test
    public void initAndLoadBookmarkModel() {
        finishLoading();
        assertEquals(BookmarkUiMode.LOADING, mMediator.getCurrentUiMode());
    }

    @Test
    public void setUrlBeforeModelLoaded() {
        // Setting a URL prior to the model loading should set the state for when it loads.
        mMediator.updateForUrl("chrome-native://bookmarks/folder/" + mFolderId1.getId());

        finishLoading();
        assertEquals(BookmarkUiMode.FOLDER, mMediator.getCurrentUiMode());
    }

    @Test
    public void testEmptyView_Bookmark() {
        doReturn(Arrays.asList()).when(mBookmarkModel).getChildIds(mMobileFolderId);

        // Setup and open Bookmark folder.
        finishLoading();
        assertEquals(BookmarkUiMode.LOADING, mMediator.getCurrentUiMode());
        mMediator.openFolder(mMobileFolderId);

        assertBookmarkListEmpty();

        ListItem emptyListItem = mModelList.get(1);
        assertEquals(ViewType.EMPTY_STATE, emptyListItem.type);
        assertEquals(
                R.string.bookmark_manager_empty_state,
                emptyListItem.model.get(BookmarkManagerEmptyStateProperties.EMPTY_STATE_TITLE_RES));
        assertEquals(
                R.string.bookmark_manager_back_to_page_by_adding_bookmark,
                emptyListItem.model.get(
                        BookmarkManagerEmptyStateProperties.EMPTY_STATE_DESCRIPTION_RES));
        assertEquals(
                R.drawable.bookmark_empty_state_illustration,
                emptyListItem.model.get(BookmarkManagerEmptyStateProperties.EMPTY_STATE_IMAGE_RES));
    }

    @Test
    public void testEmptyView_ReadingList() {
        doReturn(Arrays.asList()).when(mBookmarkModel).getChildIds(mReadingListFolderId);

        // Setup and open Bookmark folder.
        finishLoading();
        assertEquals(BookmarkUiMode.LOADING, mMediator.getCurrentUiMode());
        mMediator.openFolder(mReadingListFolderId);

        assertBookmarkListEmpty();

        ListItem emptyListItem = mModelList.get(1);
        assertEquals(ViewType.EMPTY_STATE, emptyListItem.type);
        assertEquals(
                R.string.reading_list_manager_empty_state,
                emptyListItem.model.get(BookmarkManagerEmptyStateProperties.EMPTY_STATE_TITLE_RES));
        assertEquals(
                R.string.reading_list_manager_save_page_to_read_later,
                emptyListItem.model.get(
                        BookmarkManagerEmptyStateProperties.EMPTY_STATE_DESCRIPTION_RES));
        assertEquals(
                R.drawable.reading_list_empty_state_illustration,
                emptyListItem.model.get(BookmarkManagerEmptyStateProperties.EMPTY_STATE_IMAGE_RES));
    }

    @Test
    public void testEmptyView_Search() {
        // Setup and open Bookmark folder.
        finishLoading();
        assertEquals(BookmarkUiMode.LOADING, mMediator.getCurrentUiMode());
        mMediator.openFolder(mMobileFolderId);
        mMediator.openSearchUi();

        assertBookmarkListEmpty();

        ListItem emptyListItem = mModelList.get(1);
        assertEquals(ViewType.EMPTY_STATE, emptyListItem.type);
        assertEquals(
                R.string.bookmark_manager_empty_state,
                emptyListItem.model.get(BookmarkManagerEmptyStateProperties.EMPTY_STATE_TITLE_RES));
        assertEquals(
                R.string.bookmark_manager_back_to_page_by_adding_bookmark,
                emptyListItem.model.get(
                        BookmarkManagerEmptyStateProperties.EMPTY_STATE_DESCRIPTION_RES));
        assertEquals(
                R.drawable.bookmark_empty_state_illustration,
                emptyListItem.model.get(BookmarkManagerEmptyStateProperties.EMPTY_STATE_IMAGE_RES));
    }

    @Test
    public void syncStateChangedBeforeModelLoaded() {
        verify(mSyncService, atLeast(1))
                .addSyncStateChangedListener(mSyncStateChangedListenerCaptor.capture());
        for (SyncStateChangedListener syncStateChangedListener :
                mSyncStateChangedListenerCaptor.getAllValues()) {
            syncStateChangedListener.syncStateChanged();
        }

        verify(mBookmarkModel, times(0)).getTopLevelFolderIds(anyInt());

        finishLoading();
        mMediator.openFolder(mRootFolderId);
        verify(mBookmarkModel, times(1))
                .getTopLevelFolderIds(
                        BookmarkBarUtils.isDeviceBookmarkBarCompatible(mActivity)
                                ? BookmarkNodeMaskBit.ACCOUNT_AND_LOCAL_BOOKMARK_BAR
                                : BookmarkNodeMaskBit.NONE);
    }

    @Test
    public void testDestroy() {
        finishLoading();

        mMediator.onDestroy();
        verify(mBookmarkUiObserver).onDestroy();
        verify(mBookmarkUndoController).destroy();
        verify(mBookmarkImageFetcher).destroy();
    }

    @Test
    public void testDestroy_BeforeBookmarkModelLoaded() {
        mMediator.onDestroy();
        finishLoading();

        verify(mBookmarkModel, never()).notifyBookmarkManagerOpened();
        verify(mSelectionDelegate, never()).addObserver(any());
    }

    @Test
    public void testDestroy_RemovesRegisteredListeners() {
        finishLoading();
        verify(mShoppingService).addSubscriptionsObserver(mSubscriptionsObserver.capture());
        verify(mDragTouchHandler).addDragListener(mDragListenerArgumentCaptor.capture());
        assertTrue(mSelectableListLayout.getHandleBackPressChangedSupplier().hasObservers());

        // Eligibility at teardown must not decide whether the registered observer is removed.
        doReturn(false).when(mCommerceFeatureUtilsJniMock).isShoppingListEligible(anyLong());
        mMediator.onDestroy();

        verify(mShoppingService).removeSubscriptionsObserver(mSubscriptionsObserver.getValue());
        verify(mDragTouchHandler).removeDragListener(mDragListenerArgumentCaptor.getValue());
        assertFalse(mSelectableListLayout.getHandleBackPressChangedSupplier().hasObservers());
    }

    @Test
    public void onBackPressed_SelectableListLayoutIntercepts() {
        finishLoading();

        mSelectableListLayout.setHandleBackPress(true);

        assertTrue(mMediator.onBackPressed());
    }

    @Test
    public void onBackPressed_EmptyStateStack() {
        finishLoading();

        mMediator.clearStateStackForTesting();
        assertFalse(mMediator.onBackPressed());
    }

    @Test
    public void onBackPressed_SingleStateStack() {
        finishLoading();

        assertFalse(mMediator.onBackPressed());
    }

    @Test
    public void onBackPressed_MultipleStateStack() {
        finishLoading();

        mMediator.openFolder(mFolderId1);
        mMediator.openFolder(mFolderId2);
        assertTrue(mMediator.onBackPressed());
    }

    @Test
    public void onBackPressed_AndThenModelEvent() {
        finishLoading();
        assertEquals(BookmarkUiMode.LOADING, mMediator.getCurrentUiMode());
        assertFalse(mMediator.onBackPressed());

        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        mBookmarkModelObserverArgumentCaptor.getValue().bookmarkModelChanged();
        RobolectricUtil.runAllBackgroundAndUi();
        // This test is verifying the observer event doesn't crash.
        assertEquals(BookmarkUiMode.LOADING, mMediator.getCurrentUiMode());
    }

    @Test
    public void testMoveDownUp() {
        finishLoading();
        mMediator.openFolder(mFolderId1);

        mMediator.moveDownOne(mFolderId2);
        verify(mBookmarkModel)
                .reorderBookmarks(mFolderId1, new long[] {mFolderId3.getId(), mFolderId2.getId()});

        mMediator.moveUpOne(mFolderId2);
        verify(mBookmarkModel)
                .reorderBookmarks(mFolderId1, new long[] {mFolderId2.getId(), mFolderId3.getId()});
    }

    @Test
    public void testMoveDownUp_partnerBookmarksPresent() {
        finishLoading();
        doReturn(Arrays.asList(mPriceTrackedBookmarkId, mFolderId1, mPartnerBookmarkFolderId))
                .when(mBookmarkModel)
                .getChildIds(mMobileFolderId);
        mMediator.openFolder(mMobileFolderId);
        mMediator.moveDownOne(mPriceTrackedBookmarkId);

        verify(mBookmarkModel)
                .reorderBookmarks(
                        mMobileFolderId,
                        new long[] {mFolderId1.getId(), mPriceTrackedBookmarkId.getId()});
    }

    @Test
    public void testDrag() {
        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.MANUAL);

        finishLoading();
        mMediator.openFolder(mFolderId1);
        DraggabilityProvider draggabilityProvider = mMediator.getDraggabilityProvider();
        assertTrue(draggabilityProvider.isPassivelyDraggable(mModelList.get(1).model));
        assertTrue(draggabilityProvider.isActivelyDraggable(mModelList.get(1).model));
        DragStateDelegate dragStateDelegate = mMediator.getDragStateDelegate();
        assertTrue(dragStateDelegate.getDragEnabled());

        when(mSelectionDelegate.isItemSelected(mFolderId2)).thenReturn(true);
        assertTrue(draggabilityProvider.isActivelyDraggable(mModelList.get(1).model));

        mModelList.move(1, 2);
        verify(mDragTouchHandler).addDragListener(mDragListenerArgumentCaptor.capture());
        mDragListenerArgumentCaptor.getValue().onSwap(2);
        verify(mBookmarkModel)
                .reorderBookmarks(mFolderId1, new long[] {mFolderId3.getId(), mFolderId2.getId()});

        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.CHRONOLOGICAL);
        assertFalse(dragStateDelegate.getDragEnabled());
    }

    @Test
    public void testDrag_detachedViewHolderAndSwapGuards() {
        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.MANUAL);
        mDragReorderableRecyclerViewAdapter.registerType(
                ViewType.SEARCH_BOX,
                parent -> new View(parent.getContext()),
                (model, view, key) -> {});
        mDragReorderableRecyclerViewAdapter.registerDraggableType(
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                parent -> new View(parent.getContext()),
                (model, view, key) -> {},
                (viewHolder, itemTouchHelper) -> {},
                mMediator.getDraggabilityProvider());
        mRecyclerView.setAdapter(mDragReorderableRecyclerViewAdapter);

        finishLoading();
        mMediator.openFolder(mFolderId1);
        int spec = View.MeasureSpec.makeMeasureSpec(/* size= */ 500, View.MeasureSpec.EXACTLY);
        mRecyclerView.measure(spec, spec);
        mRecyclerView.layout(/* l= */ 0, /* t= */ 0, /* r= */ 500, /* b= */ 500);

        RecyclerView.ViewHolder attachedHolder =
                mRecyclerView.findViewHolderForAdapterPosition(/* position= */ 1);
        assertNotNull(attachedHolder);
        assertTrue(mDragTouchHandler.isActivelyDraggable(attachedHolder));

        // A detached ViewHolder with a registered draggable viewType (bindingAdapterPosition ==
        // NO_POSITION) must return false rather than throwing IndexOutOfBoundsException.
        RecyclerView.ViewHolder detachedHolder =
                mDragReorderableRecyclerViewAdapter.createViewHolder(
                        mRecyclerView, ViewType.IMPROVED_BOOKMARK_COMPACT);
        assertEquals(ViewType.IMPROVED_BOOKMARK_COMPACT, detachedHolder.getItemViewType());
        assertEquals(RecyclerView.NO_POSITION, detachedHolder.getBindingAdapterPosition());
        assertFalse(mDragTouchHandler.isActivelyDraggable(detachedHolder));
        assertFalse(mDragTouchHandler.isPassivelyDraggable(detachedHolder));
        mRecyclerView.setAdapter(/* adapter= */ null);

        // Queued swap callbacks must be ignored when drag is disabled by sort order, in
        // non-reorderable folders (reading list / root), or after entering search mode.
        verify(mDragTouchHandler).addDragListener(mDragListenerArgumentCaptor.capture());

        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.CHRONOLOGICAL);
        mDragListenerArgumentCaptor.getValue().onSwap(/* targetIndex= */ 1);

        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.MANUAL);
        mMediator.openFolder(mReadingListFolderId);
        mDragListenerArgumentCaptor.getValue().onSwap(/* targetIndex= */ 1);

        mMediator.openFolder(mPartnerBookmarkFolderId);
        mDragListenerArgumentCaptor.getValue().onSwap(/* targetIndex= */ 1);

        mMediator.openFolder(mRootFolderId);
        mDragListenerArgumentCaptor.getValue().onSwap(/* targetIndex= */ 1);

        mMediator.openFolder(mFolderId1);
        mMediator.search("query");
        mDragListenerArgumentCaptor.getValue().onSwap(/* targetIndex= */ 1);

        verify(mBookmarkModel, never()).reorderBookmarks(any(), any());
    }

    @Test
    public void testDrag_improvedBookmarks_whileFiltering() {
        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.MANUAL);

        finishLoading();
        mMediator.openFolder(mMobileFolderId);
        DraggabilityProvider draggabilityProvider = mMediator.getDraggabilityProvider();
        assertTrue(draggabilityProvider.isPassivelyDraggable(mModelList.get(1).model));
        assertTrue(draggabilityProvider.isActivelyDraggable(mModelList.get(1).model));
        DragStateDelegate dragStateDelegate = mMediator.getDragStateDelegate();
        assertTrue(dragStateDelegate.getDragEnabled());

        // When a filter is selected, dragging should be disabled.
        PropertyModel model = mModelList.get(0).model;
        assertTrue(model.get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_VISIBILITY));
        model.get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_TOGGLE_CALLBACK).onResult(true);
        assertTrue(draggabilityProvider.isPassivelyDraggable(mModelList.get(1).model));
        assertTrue(draggabilityProvider.isActivelyDraggable(mModelList.get(1).model));
        assertFalse(dragStateDelegate.getDragEnabled());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testDrag_disabledDuringTabletSearch() {
        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.MANUAL);
        when(mBookmarkModel.searchBookmarks(anyString(), anyInt()))
                .thenReturn(Arrays.asList(mFolderId3));

        finishLoading();
        mMediator.openFolder(mFolderId1);

        DragStateDelegate dragStateDelegate = mMediator.getDragStateDelegate();
        assertTrue(
                "Drag should be enabled in folder mode on tablet.",
                dragStateDelegate.getDragEnabled());

        // Get the search text change callback from the search box row.
        Callback<String> searchTextChangeCallback =
                mModelList.get(0).model.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK);

        // Start a search on the tablet (in-place filter, stays in FOLDER mode).
        searchTextChangeCallback.onResult("3");
        assertEquals(
                "UI mode should remain FOLDER on tablet during search.",
                BookmarkUiMode.FOLDER,
                mMediator.getCurrentUiMode());
        assertFalse(
                "Drag should be disabled during tablet search to prevent reordering a filtered"
                        + " list.",
                dragStateDelegate.getDragEnabled());

        // Clearing the search should re-enable drag.
        searchTextChangeCallback.onResult("");
        assertTrue(
                "Drag should be re-enabled after clearing tablet search.",
                dragStateDelegate.getDragEnabled());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testListMenuAndReorderable_DuringTabletSearch() {
        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.MANUAL);
        when(mBookmarkModel.searchBookmarks(anyString(), anyInt()))
                .thenReturn(Arrays.asList(mFolderId2, mFolderId3));

        finishLoading();
        mMediator.openFolder(mFolderId1);

        BookmarkListEntry entry =
                mModelList.get(1).model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY);
        assertTrue(
                "Entry should be reorderable in folder mode before search.",
                mMediator.isReorderable(entry));

        Callback<String> searchTextChangeCallback =
                mModelList.get(0).model.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK);
        searchTextChangeCallback.onResult("Folder");

        assertEquals(
                "UI mode should remain FOLDER on tablet during search.",
                BookmarkUiMode.FOLDER,
                mMediator.getCurrentUiMode());

        entry = mModelList.get(1).model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY);
        assertFalse(
                "Entry should not be reorderable during tablet search.",
                mMediator.isReorderable(entry));

        ModelList menuModelList = mMediator.createListMenuModelList(entry, Location.MIDDLE);
        verifyMenuListItemTitles(
                menuModelList,
                R.string.bookmark_item_select,
                R.string.bookmark_item_edit,
                R.string.bookmark_item_move,
                R.string.bookmark_item_delete,
                R.string.bookmark_show_in_folder);

        // Clearing search should restore reorderability and Move up / Move down menu items.
        searchTextChangeCallback.onResult("");
        entry = mModelList.get(1).model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY);
        assertTrue(
                "Entry should be reorderable again after clearing tablet search.",
                mMediator.isReorderable(entry));

        menuModelList = mMediator.createListMenuModelList(entry, Location.MIDDLE);
        verifyMenuListItemTitles(
                menuModelList,
                R.string.bookmark_item_select,
                R.string.bookmark_item_edit,
                R.string.bookmark_item_move,
                R.string.bookmark_item_delete,
                R.string.menu_item_move_up,
                R.string.menu_item_move_down);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testShowInFolder_DuringTabletSearch_SameFolder() {
        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.MANUAL);
        when(mBookmarkModel.searchBookmarks(eq("3"), anyInt()))
                .thenReturn(Collections.singletonList(mFolderId3));

        finishLoading();
        mMediator.openFolder(mFolderId1);
        verifyCurrentBookmarkIds(null, mFolderId2, mFolderId3);
        assertFalse(
                "Back press should be disabled when state stack has 1 folder and no search.",
                mBackPressStateSupplier.get());

        Callback<String> searchTextChangeCallback =
                mModelList.get(0).model.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK);
        searchTextChangeCallback.onResult("3");

        assertEquals(BookmarkUiMode.FOLDER, mMediator.getCurrentUiMode());
        verifyCurrentBookmarkIds(null, mFolderId3);
        assertTrue(
                "Back press should be enabled during tablet search.",
                mBackPressStateSupplier.get());
        assertFalse(mModelList.get(1).model.get(ImprovedBookmarkRowProperties.IS_DRAG_ENABLED));

        BasicListMenu menu =
                (BasicListMenu) mMediator.createListMenuForBookmark(mModelList.get(1).model);
        assertNotNull(menu);
        assertFalse(mModelList.get(1).model.get(BookmarkManagerProperties.IS_HIGHLIGHTED));

        // Click "Show in folder" (index 4 for a folder item: Select, Edit, Move, Delete, Show in
        // folder).
        clickChildAt(menu, 4);

        assertEquals("", mModelList.get(0).model.get(SearchBoxProperties.SEARCH_TEXT));
        assertFalse(
                "Back press should be disabled after Show in folder clears tablet search.",
                mBackPressStateSupplier.get());
        verifyCurrentBookmarkIds(null, mFolderId2, mFolderId3);
        assertTrue(mModelList.get(1).model.get(ImprovedBookmarkRowProperties.IS_DRAG_ENABLED));
        assertTrue(mModelList.get(2).model.get(ImprovedBookmarkRowProperties.IS_DRAG_ENABLED));
        assertFalse(mModelList.get(1).model.get(BookmarkManagerProperties.IS_HIGHLIGHTED));
        assertTrue(mModelList.get(2).model.get(BookmarkManagerProperties.IS_HIGHLIGHTED));
    }

    @Test
    public void testSearch() {
        when(mBookmarkModel.searchBookmarks(anyString(), anyInt()))
                .thenReturn(Collections.singletonList(mFolderId3));
        finishLoading();

        mMediator.openFolder(mFolderId1);
        assertEquals(3, mModelList.size());

        mMediator.openSearchUi();
        mMediator.search("3");
        assertEquals(2, mModelList.size());

        mMediator.onEndSearch();
        assertEquals(3, mModelList.size());
    }

    @Test
    public void testBookmarkRemoved() {
        finishLoading();
        // Additional folder so that there's 3, and all the locations can be tested.
        final BookmarkId folderId4 = new BookmarkId(mId++, BookmarkType.NORMAL);
        final BookmarkItem folderItem4 =
                new BookmarkItem(
                        folderId4,
                        "Folder4",
                        null,
                        true,
                        mFolderId1,
                        true,
                        false,
                        0,
                        false,
                        0,
                        false);
        doReturn(folderItem4).when(mBookmarkModel).getBookmarkById(folderId4);
        doReturn(Arrays.asList(mFolderId2, mFolderId3, folderId4))
                .when(mBookmarkModel)
                .getChildIds(mFolderId1);

        mMediator.openFolder(mFolderId1);
        assertEquals(4, mModelList.size());
        assertEquals(
                Location.MIDDLE,
                mModelList.get(2).model.get(BookmarkManagerProperties.REORDER_LOCATION));

        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        mBookmarkModelObserverArgumentCaptor
                .getValue()
                .bookmarkNodeRemoved(
                        mFolderItem1, 0, mFolderItem2, /* isDoingExtensiveChanges= */ false);
        assertEquals(3, mModelList.size());
        assertEquals(
                Location.TOP,
                mModelList.get(1).model.get(BookmarkManagerProperties.REORDER_LOCATION));
    }

    @Test
    public void testAttachmentChanges() {
        // The setUp() method already calls onAttachedToWindow() once. To test the detach/attach
        // cycle cleanly, we reset the mock here.
        reset(mBookmarkUndoController);

        mMediator.onAttachedToWindow();
        verify(mBookmarkUndoController).setEnabled(true);

        mMediator.onDetachedFromWindow();
        verify(mBookmarkUndoController).setEnabled(false);
    }

    @Test
    public void onPreferenceChanged_ViewPreferenceUpdated() {
        mMediator.onBookmarkModelLoaded();
        mMediator.openFolder(mFolderId1);
        mBookmarkUiPrefs.setBookmarkRowDisplayPref(BookmarkRowDisplayPref.VISUAL);
        assertEquals(ViewType.IMPROVED_BOOKMARK_VISUAL, mModelList.get(1).type);

        mBookmarkUiPrefs.setBookmarkRowDisplayPref(BookmarkRowDisplayPref.COMPACT);
        assertEquals(ViewType.IMPROVED_BOOKMARK_COMPACT, mModelList.get(1).type);
    }

    @Test
    public void testBuildImprovedBookmarkRow() {
        finishLoading();
        mMediator.openFolder(mFolderId2);
        assertEquals(2, mModelList.size());

        ListItem item = mModelList.get(1);
        assertEquals(ViewType.IMPROVED_BOOKMARK_COMPACT, item.type);

        PropertyModel model = item.model;
        assertNotNull(model);
        assertEquals(
                mBookmarkItem21,
                model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY).getBookmarkItem());
        assertEquals(mBookmarkId21, model.get(BookmarkManagerProperties.BOOKMARK_ID));
        assertEquals(mBookmarkItem21.getTitle(), model.get(ImprovedBookmarkRowProperties.TITLE));
        assertEquals(mExampleUrlFormatted, model.get(ImprovedBookmarkRowProperties.DESCRIPTION));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.START_ICON_DRAWABLE));
        assertNull(model.get(ImprovedBookmarkRowProperties.START_ICON_TINT));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.POPUP_LISTENER));
        assertEquals(false, model.get(ImprovedBookmarkRowProperties.SELECTION_ACTIVE));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.LIST_MENU_BUTTON_DELEGATE));
        assertEquals(true, model.get(ImprovedBookmarkRowProperties.EDITABLE));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.ROW_CLICK_LISTENER));
        assertEquals(
                ImageVisibility.MENU,
                model.get(ImprovedBookmarkRowProperties.END_IMAGE_VISIBILITY));
    }

    @Test
    public void testBuildImprovedBookmarkRow_NotEditable() {
        finishLoading();
        mMediator.openFolder(mRootFolderId);
        assertEquals(5, mModelList.size());

        ListItem item = mModelList.get(1);
        assertEquals(ViewType.IMPROVED_BOOKMARK_COMPACT, item.type);

        PropertyModel model = item.model;
        assertEquals(
                mDesktopFolderItem,
                model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY).getBookmarkItem());
        assertEquals(
                ImageVisibility.NONE,
                model.get(ImprovedBookmarkRowProperties.END_IMAGE_VISIBILITY));
    }

    @Test
    public void testBuildImprovedBookmarkRow_ReadingList() {
        finishLoading();
        mMediator.openFolder(mReadingListFolderId);
        assertEquals(4, mModelList.size());

        ListItem item = mModelList.get(2);
        assertEquals(ViewType.IMPROVED_BOOKMARK_COMPACT, item.type);

        PropertyModel model = item.model;
        assertNotNull(model);
        assertEquals(
                mReadingListItem,
                model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY).getBookmarkItem());
        assertEquals(mReadingListId, model.get(BookmarkManagerProperties.BOOKMARK_ID));
        assertEquals(mReadingListItem.getTitle(), model.get(ImprovedBookmarkRowProperties.TITLE));
        assertEquals(mExampleUrlFormatted, model.get(ImprovedBookmarkRowProperties.DESCRIPTION));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.START_ICON_DRAWABLE));
    }

    @Test
    public void testBuildImprovedBookmarkRow_Visual() {
        finishLoading();
        mMediator.openFolder(mFolderId2);
        mBookmarkUiPrefs.setBookmarkRowDisplayPref(BookmarkRowDisplayPref.VISUAL);
        assertEquals(2, mModelList.size());

        ListItem item =
                mMediator.buildImprovedBookmarkRow(
                        BookmarkListEntry.createBookmarkEntry(
                                mBookmarkItem21,
                                null,
                                mBookmarkUiPrefs.getBookmarkRowDisplayPref()));
        assertEquals(ViewType.IMPROVED_BOOKMARK_VISUAL, item.type);

        PropertyModel model = item.model;
        assertNotNull(model);
        assertEquals(
                mBookmarkItem21,
                model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY).getBookmarkItem());
        assertEquals(mBookmarkId21, model.get(BookmarkManagerProperties.BOOKMARK_ID));
        assertEquals(mBookmarkItem21.getTitle(), model.get(ImprovedBookmarkRowProperties.TITLE));
        assertEquals(mExampleUrlFormatted, model.get(ImprovedBookmarkRowProperties.DESCRIPTION));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.START_ICON_DRAWABLE));
        assertNull(model.get(ImprovedBookmarkRowProperties.START_ICON_TINT));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.START_ICON_DRAWABLE));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.POPUP_LISTENER));
        assertEquals(false, model.get(ImprovedBookmarkRowProperties.SELECTION_ACTIVE));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.LIST_MENU_BUTTON_DELEGATE));
        assertEquals(true, model.get(ImprovedBookmarkRowProperties.EDITABLE));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.ROW_CLICK_LISTENER));
    }

    @Test
    public void testBuildImprovedBookmarkRow_SelectionStateCarriedOver() {
        mMediator.onBookmarkModelLoaded();
        doReturn(true).when(mSelectionDelegate).isItemSelected(mBookmarkItem21.getId());
        ListItem item =
                mMediator.buildImprovedBookmarkRow(
                        BookmarkListEntry.createBookmarkEntry(
                                mBookmarkItem21,
                                null,
                                mBookmarkUiPrefs.getBookmarkRowDisplayPref()));
        assertTrue(item.model.get(ImprovedBookmarkRowProperties.SELECTED));

        doReturn(false).when(mSelectionDelegate).isItemSelected(mBookmarkItem21.getId());
        item =
                mMediator.buildImprovedBookmarkRow(
                        BookmarkListEntry.createBookmarkEntry(
                                mBookmarkItem21,
                                null,
                                mBookmarkUiPrefs.getBookmarkRowDisplayPref()));
        assertFalse(item.model.get(ImprovedBookmarkRowProperties.SELECTED));
    }

    @Test
    public void testBuildImprovedBookmarkRow_Shopping() {
        ShoppingSpecifics specifics =
                ShoppingSpecifics.newBuilder()
                        .setCurrentPrice(
                                ProductPrice.newBuilder()
                                        .setCurrencyCode("USD")
                                        .setAmountMicros(100)
                                        .build())
                        .setPreviousPrice(
                                ProductPrice.newBuilder()
                                        .setCurrencyCode("USD")
                                        .setAmountMicros(100)
                                        .build())
                        .setIsPriceTracked(true)
                        .build();
        PowerBookmarkMeta meta =
                PowerBookmarkMeta.newBuilder().setShoppingSpecifics(specifics).build();
        doReturn(meta).when(mBookmarkModel).getPowerBookmarkMeta(mBookmarkId21);

        finishLoading();
        mMediator.openFolder(mFolderId2);
        assertEquals(2, mModelList.size());

        ListItem item = mModelList.get(1);
        assertEquals(ViewType.IMPROVED_BOOKMARK_COMPACT, item.type);

        PropertyModel model = item.model;
        assertNotNull(model);
        assertNotNull(model.get(ImprovedBookmarkRowProperties.ACCESSORY_VIEW));
    }

    @Test
    public void testBuildImprovedBookmarkRow_Folder() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        assertEquals(3, mModelList.size());

        ListItem item = mModelList.get(1);
        assertEquals(ViewType.IMPROVED_BOOKMARK_COMPACT, item.type);

        PropertyModel model = item.model;
        assertNotNull(model);
        assertEquals(
                mFolderItem2.getId(),
                model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY).getBookmarkItem().getId());
        assertEquals(mFolderId2, model.get(BookmarkManagerProperties.BOOKMARK_ID));
        assertEquals(
                mFolderItem2.getTitle() + " (1)", model.get(ImprovedBookmarkRowProperties.TITLE));
        assertFalse(model.get(ImprovedBookmarkRowProperties.DESCRIPTION_VISIBLE));
        assertEquals(
                ImageVisibility.DRAWABLE,
                model.get(ImprovedBookmarkRowProperties.START_IMAGE_VISIBILITY));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.START_ICON_DRAWABLE));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.START_ICON_TINT));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.POPUP_LISTENER));
        assertEquals(false, model.get(ImprovedBookmarkRowProperties.SELECTION_ACTIVE));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.LIST_MENU_BUTTON_DELEGATE));
        assertEquals(true, model.get(ImprovedBookmarkRowProperties.EDITABLE));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.ROW_CLICK_LISTENER));
    }

    @Test
    public void testBuildImprovedBookmarkRow_readingListFolder() {
        doReturn(2).when(mBookmarkModel).getUnreadCount(mReadingListFolderId);
        doReturn(true).when(mBookmarkModel).isSpecialFolder(mReadingListFolderItem);
        finishLoading();
        mMediator.openFolder(mRootFolderId);
        assertEquals(5, mModelList.size());

        ListItem item = mModelList.get(4);
        assertEquals(ViewType.IMPROVED_BOOKMARK_COMPACT, item.type);

        PropertyModel model = item.model;
        assertNotNull(model);
        assertEquals(
                mReadingListFolderItem.getId(),
                model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY).getBookmarkItem().getId());
        assertEquals(mReadingListFolderId, model.get(BookmarkManagerProperties.BOOKMARK_ID));
        assertEquals(
                mReadingListFolderItem.getTitle() + " (2)",
                model.get(ImprovedBookmarkRowProperties.TITLE));
        assertFalse(model.get(ImprovedBookmarkRowProperties.DESCRIPTION_VISIBLE));
        assertEquals(
                ImageVisibility.DRAWABLE,
                model.get(ImprovedBookmarkRowProperties.START_IMAGE_VISIBILITY));
        Drawable startIconDrawable =
                model.get(ImprovedBookmarkRowProperties.START_ICON_DRAWABLE).get();
        assertNotNull(startIconDrawable);
        assertEquals(
                R.drawable.ic_reading_list_folder_24dp,
                Shadows.shadowOf(startIconDrawable).getCreatedFromResId());
        assertEquals(
                SemanticColorUtils.getDefaultIconColorOnAccent1Container(mActivity),
                model.get(ImprovedBookmarkRowProperties.START_ICON_TINT).getDefaultColor());
        assertEquals(
                ImageVisibility.NONE,
                model.get(ImprovedBookmarkRowProperties.END_IMAGE_VISIBILITY));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.POPUP_LISTENER));
        assertFalse(model.get(ImprovedBookmarkRowProperties.SELECTION_ACTIVE));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.LIST_MENU_BUTTON_DELEGATE));
        assertFalse(model.get(ImprovedBookmarkRowProperties.EDITABLE));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.ROW_CLICK_LISTENER));
    }

    @Test
    public void testBuildImprovedBookmarkRow_FolderVisual() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        mBookmarkUiPrefs.setBookmarkRowDisplayPref(BookmarkRowDisplayPref.VISUAL);
        assertEquals(3, mModelList.size());

        ListItem item = mModelList.get(1);
        assertEquals(ViewType.IMPROVED_BOOKMARK_VISUAL, item.type);

        PropertyModel model = item.model;
        assertNotNull(model);
        assertEquals(
                mFolderItem2,
                model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY).getBookmarkItem());
        assertEquals(mFolderId2, model.get(BookmarkManagerProperties.BOOKMARK_ID));
        assertEquals(mFolderItem2.getTitle(), model.get(ImprovedBookmarkRowProperties.TITLE));
        assertFalse(model.get(ImprovedBookmarkRowProperties.DESCRIPTION_VISIBLE));
        assertEquals(
                ImageVisibility.FOLDER_DRAWABLE,
                model.get(ImprovedBookmarkRowProperties.START_IMAGE_VISIBILITY));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.START_ICON_DRAWABLE));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.POPUP_LISTENER));
        assertEquals(false, model.get(ImprovedBookmarkRowProperties.SELECTION_ACTIVE));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.LIST_MENU_BUTTON_DELEGATE));
        assertEquals(true, model.get(ImprovedBookmarkRowProperties.EDITABLE));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.ROW_CLICK_LISTENER));
    }

    @Test
    public void testCreateListMenuModelList() {
        finishLoading();
        mMediator.openFolder(mFolderId2);

        BookmarkListEntry entry =
                BookmarkListEntry.createBookmarkEntry(
                        mBookmarkItem21, null, BookmarkRowDisplayPref.COMPACT);
        ModelList modelList = mMediator.createListMenuModelList(entry, Location.MIDDLE);
        assertEquals(8, modelList.size());
        verifyBookmarkListMenuItem(modelList.get(0), R.string.bookmark_item_select, true);
        verifyBookmarkListMenuItem(modelList.get(1), R.string.bookmark_item_edit, true);
        verifyBookmarkListMenuItem(modelList.get(2), R.string.bookmark_item_copy_link, true);
        verifyBookmarkListMenuItem(modelList.get(3), R.string.bookmark_item_move, true);
        verifyBookmarkListMenuItem(modelList.get(4), R.string.bookmark_item_delete, true);
        verifyBookmarkListMenuItem(modelList.get(7), R.string.contextmenu_open_in_new_tab, true);

        mMediator.openSearchUi();
        modelList = mMediator.createListMenuModelList(entry, Location.MIDDLE);
        assertEquals(7, modelList.size());
        verifyBookmarkListMenuItem(modelList.get(5), R.string.bookmark_show_in_folder, true);
        verifyBookmarkListMenuItem(modelList.get(6), R.string.contextmenu_open_in_new_tab, true);
    }

    @Test
    public void testCreateListMenuModelList_OpenInNewWindow() {
        doReturn(true).when(mBookmarkOpener).isOpenInNewWindowSupported();
        finishLoading();
        mMediator.openFolder(mFolderId2);

        BookmarkListEntry entry =
                BookmarkListEntry.createBookmarkEntry(
                        mBookmarkItem21, null, BookmarkRowDisplayPref.COMPACT);
        ModelList modelList = mMediator.createListMenuModelList(entry, Location.MIDDLE);

        boolean found = false;
        for (int i = 0; i < modelList.size(); i++) {
            if (modelList.get(i).model.get(ListMenuItemProperties.TITLE_ID)
                    == R.string.contextmenu_open_in_new_window) {
                found = true;
                break;
            }
        }
        assertTrue(found);
    }

    @Test
    public void testCreateListMenuModelList_JavascriptBookmarklet() {
        doReturn(true).when(mIncognitoUtilsNatives).getIncognitoModeEnabled(/* profile= */ any());
        doReturn(true).when(mBookmarkOpener).isOpenInNewWindowSupported();
        finishLoading();
        mMediator.openFolder(mFolderId2);

        BookmarkId jsBookmarkId = new BookmarkId(/* id= */ 99, BookmarkType.NORMAL);
        BookmarkItem jsBookmarkItem =
                new BookmarkItem(
                        jsBookmarkId,
                        "JS Bookmark",
                        new GURL("javascript:void(0)"),
                        /* isFolder= */ false,
                        mFolderId2,
                        /* isEditable= */ true,
                        /* isManaged= */ false,
                        /* dateAdded= */ 0,
                        /* read= */ false,
                        /* dateLastOpened= */ 0,
                        /* isAccountBookmark= */ false);
        doReturn(jsBookmarkItem).when(mBookmarkModel).getBookmarkById(jsBookmarkId);

        BookmarkListEntry entry =
                BookmarkListEntry.createBookmarkEntry(
                        jsBookmarkItem, /* meta= */ null, BookmarkRowDisplayPref.COMPACT);
        ModelList modelList = mMediator.createListMenuModelList(entry, Location.MIDDLE);

        ListItem openInNewTab = null;
        ListItem openInIncognito = null;
        ListItem openInNewWindow = null;
        ListItem edit = null;
        ListItem copyLink = null;
        for (ListItem item : modelList) {
            int titleId = item.model.get(ListMenuItemProperties.TITLE_ID);
            if (titleId == R.string.contextmenu_open_in_new_tab) openInNewTab = item;
            if (titleId == R.string.contextmenu_open_in_incognito_tab) openInIncognito = item;
            if (titleId == R.string.contextmenu_open_in_new_window) openInNewWindow = item;
            if (titleId == R.string.bookmark_item_edit) edit = item;
            if (titleId == R.string.bookmark_item_copy_link) copyLink = item;
        }
        assertNotNull(openInNewTab);
        verifyBookmarkListMenuItem(
                openInNewTab, R.string.contextmenu_open_in_new_tab, /* enabled= */ false);
        assertNotNull(openInIncognito);
        verifyBookmarkListMenuItem(
                openInIncognito, R.string.contextmenu_open_in_incognito_tab, /* enabled= */ false);
        assertNotNull(openInNewWindow);
        verifyBookmarkListMenuItem(
                openInNewWindow, R.string.contextmenu_open_in_new_window, /* enabled= */ false);
        assertNotNull(edit);
        verifyBookmarkListMenuItem(edit, R.string.bookmark_item_edit, /* enabled= */ true);
        assertNotNull(copyLink);
        verifyBookmarkListMenuItem(copyLink, R.string.bookmark_item_copy_link, /* enabled= */ true);
    }

    @Test
    public void testCreateListMenuModelList_ReadingList() {
        finishLoading();
        mMediator.openFolder(mReadingListFolderId);

        BookmarkListEntry entry =
                BookmarkListEntry.createBookmarkEntry(
                        mReadingListItem, null, BookmarkRowDisplayPref.COMPACT);
        ModelList modelList = mMediator.createListMenuModelList(entry, Location.MIDDLE);
        assertEquals(7, modelList.size());
        verifyBookmarkListMenuItem(modelList.get(0), R.string.reading_list_mark_as_read, true);
        verifyBookmarkListMenuItem(modelList.get(1), R.string.bookmark_item_select, true);
        verifyBookmarkListMenuItem(modelList.get(2), R.string.bookmark_item_edit, true);
        verifyBookmarkListMenuItem(modelList.get(3), R.string.bookmark_item_copy_link, true);
        verifyBookmarkListMenuItem(modelList.get(4), R.string.bookmark_item_move, true);
        verifyBookmarkListMenuItem(modelList.get(5), R.string.bookmark_item_delete, true);
        verifyBookmarkListMenuItem(modelList.get(6), R.string.contextmenu_open_in_new_tab, true);
    }

    @Test
    public void testcreateListMenuModelList_shopping() {
        finishLoading();
        mMediator.openFolder(mFolderId2);

        doReturn(true).when(mShoppingService).isSubscribedFromCache(any());
        PowerBookmarkMeta meta =
                PowerBookmarkMeta.newBuilder()
                        .setShoppingSpecifics(
                                ShoppingSpecifics.newBuilder()
                                        .setProductClusterId(123)
                                        .setOfferId(456)
                                        .setCountryCode("us")
                                        .setCurrentPrice(
                                                ProductPrice.newBuilder()
                                                        .setAmountMicros(100)
                                                        .build())
                                        .build())
                        .build();
        BookmarkListEntry entry =
                BookmarkListEntry.createBookmarkEntry(
                        mBookmarkItem21, meta, BookmarkRowDisplayPref.COMPACT);
        ModelList modelList = mMediator.createListMenuModelList(entry, Location.MIDDLE);
        assertEquals(9, modelList.size());
        verifyBookmarkListMenuItem(
                modelList.get(7), R.string.disable_price_tracking_menu_item, /* enabled= */ true);
        verifyBookmarkListMenuItem(modelList.get(8), R.string.contextmenu_open_in_new_tab, true);

        doReturn(false).when(mShoppingService).isSubscribedFromCache(any());
        modelList = mMediator.createListMenuModelList(entry, Location.MIDDLE);
        assertEquals(9, modelList.size());
        verifyBookmarkListMenuItem(
                modelList.get(7), R.string.enable_price_tracking_menu_item, /* enabled= */ true);
        verifyBookmarkListMenuItem(modelList.get(8), R.string.contextmenu_open_in_new_tab, true);
    }

    @Test
    public void testcreateListMenuModelList_shopping_notEligible() {
        doReturn(false).when(mCommerceFeatureUtilsJniMock).isShoppingListEligible(anyLong());

        finishLoading();
        mMediator.openFolder(mFolderId2);

        doReturn(true).when(mShoppingService).isSubscribedFromCache(any());
        doReturn(false).when(mCommerceFeatureUtilsJniMock).isShoppingListEligible(anyLong());
        PowerBookmarkMeta meta =
                PowerBookmarkMeta.newBuilder()
                        .setShoppingSpecifics(
                                ShoppingSpecifics.newBuilder()
                                        .setProductClusterId(123)
                                        .setOfferId(456)
                                        .setCountryCode("us")
                                        .setCurrentPrice(
                                                ProductPrice.newBuilder()
                                                        .setAmountMicros(100)
                                                        .build())
                                        .build())
                        .build();
        BookmarkListEntry entry =
                BookmarkListEntry.createBookmarkEntry(
                        mBookmarkItem21, meta, BookmarkRowDisplayPref.COMPACT);
        ModelList modelList = mMediator.createListMenuModelList(entry, Location.MIDDLE);
        // The 8th item would be the enable/disable price tracking.
        assertEquals(8, modelList.size());
    }

    @Test
    public void testShoppingFilterUpdatedBySubscriptions() {
        finishLoading();

        verify(mShoppingService).addSubscriptionsObserver(mSubscriptionsObserver.capture());
        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        assertNotNull(mSubscriptionsObserver.getValue());

        doReturn(new ArrayList<>()).when(mBookmarkModel).searchBookmarks(anyString(), anyInt());
        doReturn(new ArrayList<>()).when(mBookmarkModel).getChildIds(mFolderId1);

        mMediator.openFolder(mFolderId1);

        PropertyModel model = mModelList.get(0).model;
        assertFalse(model.get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_VISIBILITY));

        // Simulate creation of a tracked product inside mFolderId1.
        BookmarkId trackedProductBookmarkId = new BookmarkId(9999L, 0);
        BookmarkItem trackedProductBookmark =
                new BookmarkItem(
                        trackedProductBookmarkId,
                        "Tracked product",
                        new GURL("http://example.com/product"),
                        false,
                        mFolderId1,
                        true,
                        false,
                        0,
                        false,
                        0,
                        false);
        doReturn(Arrays.asList(trackedProductBookmarkId))
                .when(mBookmarkModel)
                .searchBookmarks(anyString(), anyInt());
        doReturn(Arrays.asList(trackedProductBookmarkId))
                .when(mBookmarkModel)
                .getChildIds(mFolderId1);
        doReturn(trackedProductBookmark)
                .when(mBookmarkModel)
                .getBookmarkById(trackedProductBookmarkId);

        ShoppingSpecifics shoppingSpecifics =
                ShoppingSpecifics.newBuilder().setProductClusterId(1).build();
        PowerBookmarkMeta shoppingMeta =
                PowerBookmarkMeta.newBuilder().setShoppingSpecifics(shoppingSpecifics).build();
        doReturn(shoppingMeta).when(mBookmarkModel).getPowerBookmarkMeta(trackedProductBookmarkId);
        CommerceSubscription sub =
                PowerBookmarkUtils.createCommerceSubscriptionForShoppingSpecifics(
                        shoppingSpecifics);

        mBookmarkModelObserverArgumentCaptor.getValue().bookmarkModelChanged();

        doReturn(true).when(mShoppingService).isSubscribedFromCache(any());
        stubPriceTrackedBookmarks(mPriceTrackedBookmarkId, trackedProductBookmarkId);

        mSubscriptionsObserver.getValue().onSubscribe(sub, true);

        model = mModelList.get(0).model;
        assertTrue(model.get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_VISIBILITY));
        model.get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_TOGGLE_CALLBACK)
                .onResult(/* result= */ true);
        verifyCurrentBookmarkIds(null, trackedProductBookmarkId);
    }

    @Test
    public void testCreateListMenuForBookmark() {
        finishLoading();
        mMediator.openFolder(mFolderId2);

        // This is the first item mFolderId2.
        BasicListMenu menu =
                (BasicListMenu) mMediator.createListMenuForBookmark(mModelList.get(1).model);
        assertNotNull(menu);

        // Select.
        clickChildAt(menu, 0);
        verify(mSelectionDelegate).toggleSelectionForItem(mBookmarkId21);

        // Edit.
        clickChildAt(menu, 1);
        verify(mBookmarkManagerOpener)
                .startEditActivity(mActivity, mOriginalProfile, mBookmarkId21);

        // Copy link.
        UserActionTester userActionTester = new UserActionTester();
        clickChildAt(menu, 2);
        verify(mClipboard).setText(mExampleUrl.getSpec());
        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Snackbar snackbar = mSnackbarCaptor.getValue();
        assertEquals(mActivity.getString(R.string.copied), snackbar.getTextForTesting());
        assertEquals(
                Snackbar.UMA_BOOKMARK_LINK_COPIED_NON_SELECTION,
                snackbar.getIdentifierForTesting());
        assertEquals(1, userActionTester.getActionCount("Android.BookmarkPage.CopyLink"));

        // Move.
        clickChildAt(menu, 3);
        verify(mBookmarkManagerOpener)
                .startFolderPickerActivity(mActivity, mOriginalProfile, mBookmarkId21);

        // Delete.
        clickChildAt(menu, 4);
        verify(mBookmarkModel).deleteBookmarks(mBookmarkUndoController, mBookmarkId21);

        // Open in new tab.
        clickChildAt(menu, 5);
        verify(mBookmarkOpener)
                .openBookmarksInNewTabs(
                        eq(Collections.singletonList(mBookmarkId21)),
                        eq(false),
                        eq(null),
                        any(Bundle.class));
    }

    @Test
    public void testCreateListMenuForBookmark_incognito() {
        doReturn(true).when(mProfile).isOffTheRecord();
        doReturn(true).when(mBookmarkOpener).isOpenInNewWindowSupported();
        finishLoading();
        mMediator.openFolder(mFolderId2);

        // This is the first item mFolderId2.
        PropertyModel model = mModelList.get(1).model;
        ModelList menuModelList =
                mMediator.createListMenuModelList(
                        model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY),
                        model.get(BookmarkManagerProperties.REORDER_LOCATION));
        // Open in incognito tab should not be shown if we're already incognito.
        verifyMenuListItemTitles(
                menuModelList,
                R.string.bookmark_item_select,
                R.string.bookmark_item_edit,
                R.string.bookmark_item_copy_link,
                R.string.bookmark_item_move,
                R.string.bookmark_item_delete,
                R.string.contextmenu_open_in_new_tab,
                R.string.contextmenu_open_in_new_window);

        BasicListMenu menu = (BasicListMenu) mMediator.createListMenuForBookmark(model);
        assertNotNull(menu);

        // Open in new tab.
        clickChildAt(menu, 5);
        verify(mBookmarkOpener)
                .openBookmarksInNewTabs(
                        eq(Collections.singletonList(mBookmarkId21)),
                        eq(true),
                        eq(null),
                        any(Bundle.class));

        // Open in other window.
        clickChildAt(menu, 6);
        verify(mBookmarkOpener)
                .openBookmarksInNewWindow(
                        eq(Collections.singletonList(mBookmarkId21)), eq(true), any(Bundle.class));
    }

    @Test
    public void testCreateListMenuForBookmark_incognitoProfileDestroyed() {
        doReturn(true).when(mProfile).isOffTheRecord();
        doReturn(true).when(mIncognitoUtilsNatives).getIncognitoModeEnabled(mOriginalProfile);
        doReturn(true).when(mBookmarkOpener).isOpenInNewWindowSupported();
        finishLoading();
        mMediator.openFolder(mFolderId2);

        ProfileManager.onProfileDestroyed(mProfile);

        PropertyModel model = mModelList.get(1).model;
        ModelList menuModelList =
                mMediator.createListMenuModelList(
                        model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY),
                        model.get(BookmarkManagerProperties.REORDER_LOCATION));
        // After the OTR profile is destroyed, the mediator falls back to the original regular
        // profile, so "Open in Incognito tab" is shown again.
        verifyMenuListItemTitles(
                menuModelList,
                R.string.bookmark_item_select,
                R.string.bookmark_item_edit,
                R.string.bookmark_item_copy_link,
                R.string.bookmark_item_move,
                R.string.bookmark_item_delete,
                R.string.contextmenu_open_in_new_tab,
                R.string.contextmenu_open_in_incognito_tab,
                R.string.contextmenu_open_in_new_window);

        BasicListMenu menu = (BasicListMenu) mMediator.createListMenuForBookmark(model);
        assertNotNull(menu);

        // Open in new tab.
        clickChildAt(menu, /* i= */ 5);
        verify(mBookmarkOpener)
                .openBookmarksInNewTabs(
                        eq(Collections.singletonList(mBookmarkId21)),
                        /* incognito= */ eq(false),
                        /* tabLaunchType= */ eq(null),
                        any(Bundle.class));

        // Open in other window.
        clickChildAt(menu, /* i= */ 7);
        verify(mBookmarkOpener)
                .openBookmarksInNewWindow(
                        eq(Collections.singletonList(mBookmarkId21)),
                        /* incognito= */ eq(false),
                        any(Bundle.class));

        mMediator.openBookmark(mBookmarkId21);
        verify(mBookmarkOpener).openBookmarkInCurrentTab(mBookmarkId21, /* incognito= */ false);
    }

    @Test
    public void testCreateListMenuForBookmark_priceTracking() {
        finishLoading();

        PowerBookmarkMeta meta =
                PowerBookmarkMeta.newBuilder()
                        .setShoppingSpecifics(
                                ShoppingSpecifics.newBuilder()
                                        .setProductClusterId(123)
                                        .setOfferId(456)
                                        .setCountryCode("us")
                                        .setCurrentPrice(
                                                ProductPrice.newBuilder()
                                                        .setAmountMicros(100)
                                                        .build())
                                        .build())
                        .build();
        doReturn(meta).when(mBookmarkModel).getPowerBookmarkMeta(mBookmarkId21);
        mMediator.openFolder(mFolderId2);

        doReturn(true).when(mShoppingService).isSubscribedFromCache(any());
        PropertyModel model = mModelList.get(1).model;
        ModelList menuModelList =
                mMediator.createListMenuModelList(
                        model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY),
                        model.get(BookmarkManagerProperties.REORDER_LOCATION));
        verifyMenuListItemTitles(
                menuModelList,
                R.string.bookmark_item_select,
                R.string.bookmark_item_edit,
                R.string.bookmark_item_copy_link,
                R.string.bookmark_item_move,
                R.string.bookmark_item_delete,
                R.string.disable_price_tracking_menu_item,
                R.string.contextmenu_open_in_new_tab);

        BasicListMenu menu =
                (BasicListMenu) mMediator.createListMenuForBookmark(mModelList.get(1).model);
        assertNotNull(menu);

        // Price tracking.
        clickChildAt(menu, 5);
        verify(mPriceTrackingUtilsJniMock)
                .setPriceTrackingStateForBookmark(
                        any(), anyLong(), anyBoolean(), any(), anyBoolean());
    }

    @Test
    public void testChildRemoved() {
        finishLoading();

        mMediator.openFolder(mFolderId1);
        mBookmarkUiPrefs.setBookmarkRowDisplayPref(BookmarkRowDisplayPref.VISUAL);

        assertEquals(3, mModelList.size());

        reset(mBookmarkUiObserver);
        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        mBookmarkModelObserverArgumentCaptor
                .getValue()
                .bookmarkNodeRemoved(mFolderItem2, 0, mFolderItem2, false);
        assertEquals(2, mModelList.size());
        verify(mBookmarkUiObserver, times(0)).onUiModeChanged(BookmarkUiMode.FOLDER);
    }

    @Test
    public void testChildRemoved_indexNotFound() {
        finishLoading();

        mMediator.openFolder(mFolderId1);
        mBookmarkUiPrefs.setBookmarkRowDisplayPref(BookmarkRowDisplayPref.VISUAL);

        assertEquals(3, mModelList.size());

        reset(mBookmarkUiObserver);
        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        mBookmarkModelObserverArgumentCaptor
                .getValue()
                .bookmarkNodeRemoved(mFolderItem2, 0, mBookmarkItem21, false);

        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(3, mModelList.size());
        verify(mBookmarkUiObserver, times(1)).onUiModeChanged(BookmarkUiMode.FOLDER);
    }

    @Test
    public void testSearchBox() {
        when(mBookmarkModel.searchBookmarks(eq("3"), anyInt()))
                .thenReturn(Collections.singletonList(mFolderId3));
        finishLoading();
        mMediator.openFolder(mFolderId1);
        verifyCurrentViewTypes(
                ViewType.SEARCH_BOX,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT);

        mModelList.addObserver(mListObserver);
        mModelList.get(0).model.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK).onResult("3");
        verifyCurrentViewTypes(ViewType.SEARCH_BOX, ViewType.IMPROVED_BOOKMARK_COMPACT);
        verify(mListObserver, never()).onItemRangeChanged(any(), eq(0), anyInt(), any());
        verify(mListObserver, never()).onItemRangeRemoved(any(), eq(0), anyInt());
        verify(mListObserver, never()).onItemRangeInserted(any(), eq(0), anyInt());
        verify(mListObserver).onItemRangeChanged(any(), eq(1), anyInt(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testSearchBox_Desktop() {
        when(mBookmarkModel.searchBookmarks(eq("3"), anyInt()))
                .thenReturn(Collections.singletonList(mFolderId3));
        finishLoading();
        mMediator.openFolder(mFolderId1);
        verifyCurrentViewTypes(
                ViewType.IMPROVED_BOOKMARK_COMPACT, ViewType.IMPROVED_BOOKMARK_COMPACT);

        PropertyModel searchBoxModel = mMediator.getOrCreateSearchBoxPropertyModel();
        assertNotNull(searchBoxModel);

        mModelList.addObserver(mListObserver);
        searchBoxModel.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK).onResult("3");
        verifyCurrentViewTypes(ViewType.IMPROVED_BOOKMARK_COMPACT);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testSetSearchBoxInline() {
        DeviceInfo.setIsDesktopForTesting(true);
        finishLoading();
        mMediator.openFolder(mFolderId1);
        // By default on desktop, search box is NOT inline.
        verifyCurrentViewTypes(
                ViewType.IMPROVED_BOOKMARK_COMPACT, ViewType.IMPROVED_BOOKMARK_COMPACT);
        verify(mLayoutManager, times(1)).scrollToPosition(0);

        // Enable inline search box.
        mMediator.setSearchBoxInline(true);
        verifyCurrentViewTypes(
                ViewType.SEARCH_BOX,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT);
        verify(mLayoutManager, times(2)).scrollToPosition(0);

        // Hide inline search box.
        mMediator.setSearchBoxInline(false);
        verifyCurrentViewTypes(
                ViewType.IMPROVED_BOOKMARK_COMPACT, ViewType.IMPROVED_BOOKMARK_COMPACT);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testSetSearchBoxInline_emptyFolder() {
        DeviceInfo.setIsDesktopForTesting(true);
        finishLoading();
        mMediator.openFolder(mFolderId3);
        // By default on desktop, search box is NOT inline.
        verifyCurrentViewTypes(ViewType.EMPTY_STATE);

        // Enable inline search box.
        mMediator.setSearchBoxInline(true);
        verifyCurrentViewTypes(ViewType.SEARCH_BOX, ViewType.EMPTY_STATE);

        // Hide inline search box.
        mMediator.setSearchBoxInline(false);
        verifyCurrentViewTypes(ViewType.EMPTY_STATE);
    }

    @Test
    public void testSetSearchBoxInline_nonDesktopDoesNothing() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        verifyCurrentViewTypes(
                ViewType.SEARCH_BOX,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT);

        // Calling setSearchBoxInline(false) on non-desktop should be a no-op.
        mMediator.setSearchBoxInline(false);
        verifyCurrentViewTypes(
                ViewType.SEARCH_BOX,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testSetSearchBoxInline_scrolledDownDoesNotScrollToTop() {
        DeviceInfo.setIsDesktopForTesting(true);
        finishLoading();
        mMediator.openFolder(mFolderId1);
        verify(mLayoutManager, times(1)).scrollToPosition(0);

        // Hide inline search box.
        mMediator.setSearchBoxInline(false);

        // Simulate that the RecyclerView is scrolled down (can scroll up).
        doReturn(10).when(mLayoutManager).computeVerticalScrollOffset(any());
        doReturn(100).when(mLayoutManager).computeVerticalScrollRange(any());
        doReturn(50).when(mLayoutManager).computeVerticalScrollExtent(any());

        // Re-enable inline search box while scrolled down.
        mMediator.setSearchBoxInline(true);
        verifyCurrentViewTypes(
                ViewType.SEARCH_BOX,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT);
        // scrollToPosition(0) should NOT have been called again.
        verify(mLayoutManager, times(1)).scrollToPosition(0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testIsSearchBoxInline() {
        DeviceInfo.setIsDesktopForTesting(true);
        finishLoading();

        mMediator.setSearchBoxInline(false);
        assertFalse(mMediator.isSearchBoxInline());

        mMediator.setSearchBoxInline(true);
        assertTrue(mMediator.isSearchBoxInline());
    }

    @Test
    public void testDeleteDuringSelection() {
        // Inspired by https://crbug.com/40064906 where the search row didn't have a property and
        // we crashed when trying to handle deletion during selection.

        finishLoading();
        mMediator.openFolder(mFolderId1);
        verifyCurrentBookmarkIds(null, mFolderId2, mFolderId3);

        // Setup selection mock to make it seem like folder 2 is selected.
        when(mSelectionDelegate.isItemSelected(mFolderId2)).thenReturn(true);
        doReturn(Arrays.asList(mFolderId2)).when(mSelectionDelegate).getSelectedItemsAsList();

        // Pretend to delete folder 2.
        doReturn(Arrays.asList(mFolderId3)).when(mBookmarkModel).getChildIds(mFolderId1);
        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        mBookmarkModelObserverArgumentCaptor
                .getValue()
                .bookmarkNodeRemoved(
                        mFolderItem1, 0, mFolderItem2, /* isDoingExtensiveChanges= */ false);

        // Mostly just verifying that #syncAdapterAndSelectionDelegate() doesn't crash.
        assertEquals(2, mModelList.size());
    }

    @Test
    public void testDeleteMultipleDuringSelection() {
        // Inspired by https://crbug.com/40074264 where deleting multiple items were unselected one
        // by one. But this caused selection notifications with deleted items to still reach other
        // components.

        String queryString = "test";
        when(mBookmarkModel.searchBookmarks(eq(queryString), anyInt()))
                .thenReturn(Arrays.asList(mFolderId2, mFolderId3, mBookmarkId21));

        finishLoading();
        mMediator.openFolder(mFolderId1);
        PropertyModel searchBoxModel = mModelList.get(0).model;
        searchBoxModel.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK).onResult(queryString);
        assertEquals(BookmarkUiMode.SEARCHING, mMediator.getCurrentUiMode());
        verifyCurrentBookmarkIds(null, mFolderId2, mFolderId3, mBookmarkId21);

        // Setup selection mock to make it seem like everything is selected
        when(mSelectionDelegate.isItemSelected(mFolderId2)).thenReturn(true);
        when(mSelectionDelegate.isItemSelected(mFolderId3)).thenReturn(true);
        when(mSelectionDelegate.isItemSelected(mBookmarkId21)).thenReturn(true);
        doReturn(Arrays.asList(mFolderId2, mFolderId3, mBookmarkId21))
                .when(mSelectionDelegate)
                .getSelectedItemsAsList();

        // Pretend to delete folder 2 and folder 3.
        doReturn(Arrays.asList(mBookmarkId21)).when(mBookmarkModel).getChildIds(mFolderId1);
        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        when(mBookmarkModel.searchBookmarks(eq(queryString), anyInt()))
                .thenReturn(Arrays.asList(mBookmarkId21));
        mBookmarkModelObserverArgumentCaptor
                .getValue()
                .bookmarkNodeRemoved(
                        mFolderItem1, 0, mFolderItem2, /* isDoingExtensiveChanges= */ false);
        mBookmarkModelObserverArgumentCaptor
                .getValue()
                .bookmarkNodeRemoved(
                        mFolderItem1, 0, mFolderItem3, /* isDoingExtensiveChanges= */ false);

        RobolectricUtil.runAllBackgroundAndUi();
        verifyCurrentBookmarkIds(null, mBookmarkId21);
        // Only 1 selection update should be sent out. This minimizes event notification spam and
        // complexity for observers.
        verify(mSelectionDelegate).setSelectedItems(Collections.singleton(mBookmarkId21));
    }

    @Test
    public void testSearchTextChangeCallback() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        reset(mHideKeyboardRunnable);
        assertEquals(3, mModelList.size());
        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);

        PropertyModel searchBoxModel = mModelList.get(0).model;
        Callback<String> searchTextChangeCallback =
                searchBoxModel.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK);
        assertNotNull(searchTextChangeCallback);

        String searchText = "foo";
        searchTextChangeCallback.onResult(searchText);
        assertEquals(BookmarkUiMode.SEARCHING, mMediator.getCurrentUiMode());
        assertEquals(searchText, searchBoxModel.get(SearchBoxProperties.SEARCH_TEXT));
        verify(mBookmarkModel).searchBookmarks(eq(searchText), anyInt());
        assertTrue(searchBoxModel.get(SearchBoxProperties.CLEAR_BUTTON_VISIBILITY));
        verifyNoInteractions(mHideKeyboardRunnable);

        searchText = "";
        searchTextChangeCallback.onResult(searchText);
        assertEquals(BookmarkUiMode.SEARCHING, mMediator.getCurrentUiMode());
        assertEquals(searchText, searchBoxModel.get(SearchBoxProperties.SEARCH_TEXT));
        verify(mBookmarkModel, never()).searchBookmarks(eq(searchText), anyInt());
        assertFalse(searchBoxModel.get(SearchBoxProperties.CLEAR_BUTTON_VISIBILITY));
        verifyNoInteractions(mHideKeyboardRunnable);

        searchTextChangeCallback.onResult("bar");
        mMediator.onBackPressed();
        assertEquals(BookmarkUiMode.FOLDER, mMediator.getCurrentUiMode());
        assertEquals("", searchBoxModel.get(SearchBoxProperties.SEARCH_TEXT));
        assertFalse(searchBoxModel.get(SearchBoxProperties.CLEAR_BUTTON_VISIBILITY));
        verify(mHideKeyboardRunnable).run();
    }

    @Test
    public void testImprovedSpecialFolders() {
        doReturn(true).when(mBookmarkModel).isSpecialFolder(mDesktopFolderItem);
        doReturn(true).when(mBookmarkModel).isSpecialFolder(mMobileFolderItem);
        doReturn(true).when(mBookmarkModel).isSpecialFolder(mOtherFolderItem);
        doReturn(true).when(mBookmarkModel).isSpecialFolder(mReadingListFolderItem);
        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.ALPHABETICAL);
        final @ColorInt int specialBackgroundColor =
                SemanticColorUtils.getColorPrimaryContainer(mActivity);
        final @ColorInt int normalBackgroundColor =
                SemanticColorUtils.getColorSurfaceContainerLow(mActivity);
        finishLoading();

        mMediator.openFolder(mRootFolderId);

        assertEquals(5, mModelList.size());
        verifyCurrentBookmarkIds(
                null, mDesktopFolderId, mMobileFolderId, mOtherFolderId, mReadingListFolderId);
        assertEquals(
                specialBackgroundColor,
                mModelList
                        .get(1)
                        .model
                        .get(ImprovedBookmarkRowProperties.START_AREA_BACKGROUND_COLOR));
        assertEquals(
                specialBackgroundColor,
                mModelList
                        .get(2)
                        .model
                        .get(ImprovedBookmarkRowProperties.START_AREA_BACKGROUND_COLOR));
        assertEquals(
                specialBackgroundColor,
                mModelList
                        .get(3)
                        .model
                        .get(ImprovedBookmarkRowProperties.START_AREA_BACKGROUND_COLOR));
        assertEquals(
                specialBackgroundColor,
                mModelList
                        .get(4)
                        .model
                        .get(ImprovedBookmarkRowProperties.START_AREA_BACKGROUND_COLOR));

        mMediator.openFolder(mFolderId1);

        assertEquals(3, mModelList.size());
        verifyCurrentBookmarkIds(null, mFolderId2, mFolderId3);
        assertEquals(
                normalBackgroundColor,
                mModelList
                        .get(1)
                        .model
                        .get(ImprovedBookmarkRowProperties.START_AREA_BACKGROUND_COLOR));
        assertEquals(
                normalBackgroundColor,
                mModelList
                        .get(2)
                        .model
                        .get(ImprovedBookmarkRowProperties.START_AREA_BACKGROUND_COLOR));
    }

    @Test
    public void testRootLevelFolders_accountFoldersPresent() {
        doReturn(true).when(mBookmarkModel).areAccountBookmarkFoldersActive();
        BookmarkId accountReadingListId = new BookmarkId(mId++, BookmarkType.READING_LIST);
        BookmarkItem accountReadingListItem =
                new BookmarkItem(
                        accountReadingListId,
                        "Reading list",
                        null,
                        /* isFolder= */ true,
                        mRootFolderId,
                        /* isEditable= */ false,
                        /* isManaged= */ false,
                        /* dateAdded= */ 0,
                        /* read= */ false,
                        /* dateLastOpened= */ 0,
                        /* isAccountBookmark= */ true);
        doReturn(accountReadingListItem).when(mBookmarkModel).getBookmarkById(accountReadingListId);
        doReturn(
                        Arrays.asList(
                                accountReadingListId,
                                mDesktopFolderId,
                                mMobileFolderId,
                                mOtherFolderId,
                                mReadingListFolderId))
                .when(mBookmarkModel)
                .getTopLevelFolderIds();

        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.ALPHABETICAL);
        finishLoading();

        mMediator.openFolder(mRootFolderId);

        assertEquals(8, mModelList.size());
        verifyCurrentBookmarkIds(
                null, // Search bar
                null, // Account heading
                accountReadingListId,
                null, //  Local heading.
                mDesktopFolderId,
                mMobileFolderId,
                mOtherFolderId,
                mReadingListFolderId);

        assertEquals(ViewType.SECTION_HEADER, mModelList.get(1).type);
        BookmarkListEntry entry =
                mModelList.get(1).model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY);
        assertEquals(
                R.string.account_bookmarks_section_header, entry.getSectionHeaderData().titleRes);

        assertEquals(ViewType.SECTION_HEADER, mModelList.get(3).type);
        entry = mModelList.get(3).model.get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY);
        assertEquals(
                R.string.local_bookmarks_section_header, entry.getSectionHeaderData().titleRes);
    }

    @Test
    public void testRootLevelFolders_batchUploadCardPresentWhenLocalBookmarksExist() {
        doReturn(true).when(mBookmarkModel).areAccountBookmarkFoldersActive();
        BookmarkId accountReadingListId = new BookmarkId(mId++, BookmarkType.READING_LIST);
        BookmarkItem accountReadingListItem =
                new BookmarkItem(
                        accountReadingListId,
                        "Reading list",
                        null,
                        /* isFolder= */ true,
                        mRootFolderId,
                        /* isEditable= */ false,
                        /* isManaged= */ false,
                        /* dateAdded= */ 0,
                        /* read= */ false,
                        /* dateLastOpened= */ 0,
                        /* isAccountBookmark= */ true);
        doReturn(accountReadingListItem).when(mBookmarkModel).getBookmarkById(accountReadingListId);
        doReturn(
                        Arrays.asList(
                                accountReadingListId,
                                mDesktopFolderId,
                                mMobileFolderId,
                                mOtherFolderId,
                                mReadingListFolderId))
                .when(mBookmarkModel)
                .getTopLevelFolderIds();

        doAnswer(
                        args -> {
                            HashMap<Integer, LocalDataDescription> localDataDescription =
                                    new HashMap<>();
                            localDataDescription.put(
                                    DataType.PASSWORDS,
                                    new LocalDataDescription(0, new String[] {}, 0));
                            localDataDescription.put(
                                    DataType.BOOKMARKS,
                                    new LocalDataDescription(1, new String[] {"example.com"}, 1));
                            localDataDescription.put(
                                    DataType.READING_LIST,
                                    new LocalDataDescription(0, new String[] {}, 0));
                            Callback<HashMap<Integer, LocalDataDescription>> callback =
                                    args.getArgument(1);
                            callback.onResult(localDataDescription);
                            return null;
                        })
                .when(mSyncService)
                .getLocalDataDescriptions(
                        eq(Set.of(DataType.BOOKMARKS, DataType.PASSWORDS, DataType.READING_LIST)),
                        MockitoHelper.anyCallback());
        mMediator
                .getBatchUploadCardCoordinatorForTesting()
                .immediatelyHideBatchUploadCardAndUpdateItsVisibility();

        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.ALPHABETICAL);
        finishLoading();

        mMediator.openFolder(mRootFolderId);

        assertEquals(9, mModelList.size());
        verifyCurrentBookmarkIds(
                null, // Search bar
                null, // Account heading
                accountReadingListId,
                null, //  Local heading.
                null, // batch upload card
                mDesktopFolderId,
                mMobileFolderId,
                mOtherFolderId,
                mReadingListFolderId);

        assertEquals(ViewType.BATCH_UPLOAD_CARD, mModelList.get(4).type);
    }

    @Test
    public void testRootLevelFolders_batchUploadCardPresentWhenLocalReadingListItemsExist() {
        doReturn(true).when(mBookmarkModel).areAccountBookmarkFoldersActive();
        BookmarkId accountReadingListId = new BookmarkId(mId++, BookmarkType.READING_LIST);
        BookmarkItem accountReadingListItem =
                new BookmarkItem(
                        accountReadingListId,
                        "Reading list",
                        null,
                        /* isFolder= */ true,
                        mRootFolderId,
                        /* isEditable= */ false,
                        /* isManaged= */ false,
                        /* dateAdded= */ 0,
                        /* read= */ false,
                        /* dateLastOpened= */ 0,
                        /* isAccountBookmark= */ true);
        doReturn(accountReadingListItem).when(mBookmarkModel).getBookmarkById(accountReadingListId);
        doReturn(
                        Arrays.asList(
                                accountReadingListId,
                                mDesktopFolderId,
                                mMobileFolderId,
                                mOtherFolderId,
                                mReadingListFolderId))
                .when(mBookmarkModel)
                .getTopLevelFolderIds();

        doAnswer(
                        args -> {
                            HashMap<Integer, LocalDataDescription> localDataDescription =
                                    new HashMap<>();
                            localDataDescription.put(
                                    DataType.PASSWORDS,
                                    new LocalDataDescription(0, new String[] {}, 0));
                            localDataDescription.put(
                                    DataType.BOOKMARKS,
                                    new LocalDataDescription(0, new String[] {}, 0));
                            localDataDescription.put(
                                    DataType.READING_LIST,
                                    new LocalDataDescription(1, new String[] {"example.com"}, 1));
                            Callback<HashMap<Integer, LocalDataDescription>> callback =
                                    args.getArgument(1);
                            callback.onResult(localDataDescription);
                            return null;
                        })
                .when(mSyncService)
                .getLocalDataDescriptions(
                        eq(Set.of(DataType.BOOKMARKS, DataType.PASSWORDS, DataType.READING_LIST)),
                        MockitoHelper.anyCallback());
        mMediator
                .getBatchUploadCardCoordinatorForTesting()
                .immediatelyHideBatchUploadCardAndUpdateItsVisibility();

        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.ALPHABETICAL);
        finishLoading();

        mMediator.openFolder(mRootFolderId);

        assertEquals(9, mModelList.size());
        verifyCurrentBookmarkIds(
                null, // Search bar
                null, // Account heading
                accountReadingListId,
                null, //  Local heading.
                null, // batch upload card
                mDesktopFolderId,
                mMobileFolderId,
                mOtherFolderId,
                mReadingListFolderId);

        assertEquals(ViewType.BATCH_UPLOAD_CARD, mModelList.get(4).type);
    }

    @Test
    public void testRootLevelFolders_batchUploadCardDoesNotPresentWhenOnlyLocalPasswordsExist() {
        doReturn(true).when(mBookmarkModel).areAccountBookmarkFoldersActive();
        BookmarkId accountReadingListId = new BookmarkId(mId++, BookmarkType.READING_LIST);
        BookmarkItem accountReadingListItem =
                new BookmarkItem(
                        accountReadingListId,
                        "Reading list",
                        null,
                        /* isFolder= */ true,
                        mRootFolderId,
                        /* isEditable= */ false,
                        /* isManaged= */ false,
                        /* dateAdded= */ 0,
                        /* read= */ false,
                        /* dateLastOpened= */ 0,
                        /* isAccountBookmark= */ true);
        doReturn(accountReadingListItem).when(mBookmarkModel).getBookmarkById(accountReadingListId);
        doReturn(
                        Arrays.asList(
                                accountReadingListId,
                                mDesktopFolderId,
                                mMobileFolderId,
                                mOtherFolderId,
                                mReadingListFolderId))
                .when(mBookmarkModel)
                .getTopLevelFolderIds();

        when(mReauthenticatorMock.getBiometricAvailabilityStatus())
                .thenReturn(BiometricStatus.BIOMETRICS_AVAILABLE);
        doAnswer(
                        args -> {
                            HashMap<Integer, LocalDataDescription> localDataDescription =
                                    new HashMap<>();
                            localDataDescription.put(
                                    DataType.PASSWORDS,
                                    new LocalDataDescription(1, new String[] {"example.com"}, 1));
                            localDataDescription.put(
                                    DataType.BOOKMARKS,
                                    new LocalDataDescription(0, new String[] {}, 0));
                            localDataDescription.put(
                                    DataType.READING_LIST,
                                    new LocalDataDescription(0, new String[] {}, 0));
                            Callback<HashMap<Integer, LocalDataDescription>> callback =
                                    args.getArgument(1);
                            callback.onResult(localDataDescription);
                            return null;
                        })
                .when(mSyncService)
                .getLocalDataDescriptions(
                        eq(Set.of(DataType.BOOKMARKS, DataType.PASSWORDS, DataType.READING_LIST)),
                        MockitoHelper.anyCallback());
        mMediator
                .getBatchUploadCardCoordinatorForTesting()
                .immediatelyHideBatchUploadCardAndUpdateItsVisibility();

        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.ALPHABETICAL);
        finishLoading();

        mMediator.openFolder(mRootFolderId);

        assertEquals(8, mModelList.size());
        // Make sure that batch upload card does not present.
        verifyCurrentBookmarkIds(
                null, // Search bar
                null, // Account heading
                accountReadingListId,
                null, //  Local heading.
                mDesktopFolderId,
                mMobileFolderId,
                mOtherFolderId,
                mReadingListFolderId);
    }

    // Tests directly related to a regression.

    @Test
    public void testShowInFolder() { // https://crbug.com/40066084
        when(mBookmarkModel.searchBookmarks(eq("test"), anyInt()))
                .thenReturn(Collections.singletonList(mBookmarkId21));
        finishLoading();

        mMediator.openFolder(mFolderId1);
        mMediator.openSearchUi();
        mMediator.search("test");
        BasicListMenu menu =
                (BasicListMenu) mMediator.createListMenuForBookmark(mModelList.get(1).model);
        assertNotNull(menu);
        assertFalse(mModelList.get(1).model.get(BookmarkManagerProperties.IS_HIGHLIGHTED));

        // Show in folder.
        clickChildAt(menu, 5);
        assertTrue(mModelList.get(1).model.get(BookmarkManagerProperties.IS_HIGHLIGHTED));
    }

    @Test
    public void testChangeSortOrderDuringSearch() { // https://crbug.com/40275837
        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.ALPHABETICAL);
        when(mBookmarkModel.searchBookmarks(eq("test"), anyInt()))
                .thenReturn(Arrays.asList(mFolderId1, mFolderId2));
        finishLoading();
        mMediator.openFolder(mFolderId1);

        mMediator.search("test");
        verifyCurrentBookmarkIds(null, mFolderId1, mFolderId2);

        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.REVERSE_ALPHABETICAL);
        verifyCurrentBookmarkIds(null, mFolderId2, mFolderId1);
    }

    @Test
    public void testSelectionMoved_dropSelection() {
        finishLoading();
        mMediator.openFolder(mFolderId1);

        doReturn(true).when(mSelectionDelegate).isItemSelected(mFolderId2);
        mModelList.removeAt(mMediator.getPositionForBookmark(mFolderId2));

        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        mBookmarkModelObserverArgumentCaptor.getValue().bookmarkNodeChanged(mFolderItem2);

        verify(mSelectionDelegate).toggleSelectionForItem(mFolderId2);
    }

    @Test
    public void testSelection_multiple() {
        finishLoading();

        mMediator.openFolder(mFolderId1);
        mMediator.toggleSelectionForRow(mFolderId2);

        verify(mSelectionDelegate).addObserver(mSelectionObserver.capture());
        mSelectionObserver.getValue().onSelectionStateChange(Arrays.asList(mFolderId2));
        doReturn(true).when(mSelectionDelegate).isSelectionEnabled();

        mMediator.bookmarkRowClicked(mFolderId3);

        verify(mSelectionDelegate).toggleSelectionForItem(mFolderId2);
        verify(mSelectionDelegate).toggleSelectionForItem(mFolderId3);
    }

    @Test
    public void testChangeSelectionMode() {
        finishLoading();

        mMediator.openFolder(mFolderId1);
        mMediator.changeSelectionMode(true);

        assertTrue(mModelList.get(1).model.get(ImprovedBookmarkRowProperties.SELECTION_ACTIVE));
        assertTrue(mModelList.get(2).model.get(ImprovedBookmarkRowProperties.SELECTION_ACTIVE));

        mModelList.get(1).model.set(ImprovedBookmarkRowProperties.SELECTED, true);
        mMediator.changeSelectionMode(false);

        assertFalse(mModelList.get(1).model.get(ImprovedBookmarkRowProperties.SELECTION_ACTIVE));
        assertFalse(mModelList.get(2).model.get(ImprovedBookmarkRowProperties.SELECTED));
        assertFalse(mModelList.get(2).model.get(ImprovedBookmarkRowProperties.SELECTION_ACTIVE));
    }

    @Test
    public void testChangeSelectionMode_announcesContextOnEnterAndExit() {
        finishLoading();
        mMediator.openFolder(mFolderId1);

        when(mSelectionDelegate.getSelectedItems()).thenReturn(Collections.singleton(mFolderId2));

        mMediator.changeSelectionMode(true);
        assertEquals(
                mActivity.getString(R.string.accessibility_toolbar_screen_position, "1"),
                mSelectableListLayout.getContentDescription());

        // Subsequent call while already in selection mode should not announce again.
        mSelectableListLayout.setContentDescription(null);
        mMediator.changeSelectionMode(true);
        assertNull(mSelectableListLayout.getContentDescription());

        mMediator.changeSelectionMode(false);
        assertEquals(
                mActivity.getString(R.string.accessibility_toolbar_exit_select),
                mSelectableListLayout.getContentDescription());
    }

    @Test
    public void testChangeSelectionMode_emptyFolder_announcesExit() {
        finishLoading();
        // Clear all items so model list has no bookmark items.
        mModelList.clear();

        when(mSelectionDelegate.getSelectedItems()).thenReturn(Collections.singleton(mFolderId2));
        mMediator.changeSelectionMode(true);
        assertEquals(
                mActivity.getString(R.string.accessibility_toolbar_screen_position, "1"),
                mSelectableListLayout.getContentDescription());

        mMediator.changeSelectionMode(false);
        assertEquals(
                mActivity.getString(R.string.accessibility_toolbar_exit_select),
                mSelectableListLayout.getContentDescription());
    }

    @Test
    public void testChangeSelectionMode_multipleItems_announcesCount() {
        finishLoading();
        mMediator.openFolder(mFolderId1);

        when(mSelectionDelegate.getSelectedItems()).thenReturn(Set.of(mFolderId2, mFolderId3));

        mMediator.changeSelectionMode(true);
        assertEquals(
                mActivity.getString(R.string.accessibility_toolbar_screen_position, "2"),
                mSelectableListLayout.getContentDescription());
    }

    @Test
    public void testChangeSelectionMode_alreadyDisabled_noAnnouncement() {
        finishLoading();
        mMediator.openFolder(mFolderId1);

        // Selection is already disabled (false -> false): should not make any announcement.
        mMediator.changeSelectionMode(false);
        assertNull(mSelectableListLayout.getContentDescription());
    }

    @Test
    public void testChangeSelectionMode_focusesSelectedRow() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        layoutRecyclerView();

        when(mSelectionDelegate.isItemSelected(mFolderId2)).thenReturn(true);
        when(mSelectionDelegate.getSelectedItems()).thenReturn(Collections.singleton(mFolderId2));
        when(mSelectionDelegate.getSelectedItemsAsList())
                .thenReturn(Collections.singletonList(mFolderId2));

        mMediator.changeSelectionMode(true);
        RobolectricUtil.runAllBackgroundAndUi();

        int expectedPosition = mMediator.getPositionForBookmark(mFolderId2);
        assertTrue(expectedPosition >= 0);
        assertTrue(
                mRecyclerView
                        .findViewHolderForAdapterPosition(expectedPosition)
                        .itemView
                        .isFocused());
    }

    @Test
    public void testFocusRowForBookmark_scrollsAndAttachesListenerWhenViewHolderNull() {
        finishLoading();
        mMediator.openFolder(mFolderId1);

        when(mSelectionDelegate.isItemSelected(mFolderId2)).thenReturn(true);
        mMediator.changeSelectionMode(true);

        int expectedPosition = mMediator.getPositionForBookmark(mFolderId2);
        assertTrue(expectedPosition >= 0);
        assertNull(mRecyclerView.findViewHolderForAdapterPosition(expectedPosition));

        mMediator.focusRowForBookmark(mFolderId2);
        verify(mLayoutManager).scrollToPosition(expectedPosition);

        layoutRecyclerView();
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(
                mRecyclerView
                        .findViewHolderForAdapterPosition(expectedPosition)
                        .itemView
                        .isFocused());
    }

    @Test
    public void testFocusRowForBookmark_invalidPosition_noScrollOrFocus() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        layoutRecyclerView();
        clearInvocations(mLayoutManager);

        BookmarkId unknownId = new BookmarkId(9999, BookmarkType.NORMAL);
        when(mSelectionDelegate.isItemSelected(unknownId)).thenReturn(true);
        mMediator.changeSelectionMode(true);

        mMediator.focusRowForBookmark(unknownId);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mLayoutManager, never()).scrollToPosition(anyInt());
        assertFalse(mRecyclerView.hasFocus());
    }

    @Test
    public void testOpenFolder_keyboardNavigateUp_restoresFocusToClosedFolder() {
        mInTouchModeOverride = false;
        try {
            finishLoading();
            mMediator.openFolder(mFolderId1);
            mMediator.openFolder(mFolderId2);
            clearInvocations(mLayoutManager);

            mMediator.openFolder(mFolderId1);

            int expectedPosition = mMediator.getPositionForBookmark(mFolderId2);
            assertTrue(expectedPosition >= 0);
            verify(mLayoutManager).scrollToPosition(expectedPosition);

            layoutRecyclerView();
            mRecyclerView.getViewTreeObserver().dispatchOnPreDraw();

            assertTrue(
                    mRecyclerView
                            .findViewHolderForAdapterPosition(expectedPosition)
                            .itemView
                            .isFocused());
        } finally {
            mInTouchModeOverride = null;
        }
    }

    @Test
    public void testOpenFolder_touchNavigateUp_doesNotRequestFolderFocus() {
        mInTouchModeOverride = true;
        try {
            finishLoading();
            mMediator.openFolder(mFolderId1);
            mMediator.openFolder(mFolderId2);
            clearInvocations(mLayoutManager);

            mMediator.openFolder(mFolderId1);
            layoutRecyclerView();
            mRecyclerView.getViewTreeObserver().dispatchOnPreDraw();

            verify(mLayoutManager).scrollToPosition(0);
            int folderPosition = mMediator.getPositionForBookmark(mFolderId2);
            assertTrue(folderPosition >= 0);
            assertFalse(
                    mRecyclerView
                            .findViewHolderForAdapterPosition(folderPosition)
                            .itemView
                            .isFocused());
        } finally {
            mInTouchModeOverride = null;
        }
    }

    @Test
    public void testOnBackPressed_keyboardNavigateUp_restoresFocusToClosedFolder() {
        mInTouchModeOverride = false;
        try {
            finishLoading();
            mMediator.openFolder(mFolderId1);
            mMediator.openFolder(mFolderId2);
            clearInvocations(mLayoutManager);

            assertTrue(mMediator.onBackPressed());

            int expectedPosition = mMediator.getPositionForBookmark(mFolderId2);
            assertTrue(expectedPosition >= 0);
            verify(mLayoutManager).scrollToPosition(expectedPosition);

            layoutRecyclerView();
            mRecyclerView.getViewTreeObserver().dispatchOnPreDraw();

            assertTrue(
                    mRecyclerView
                            .findViewHolderForAdapterPosition(expectedPosition)
                            .itemView
                            .isFocused());
        } finally {
            mInTouchModeOverride = null;
        }
    }

    @Test
    public void testUpdateForUrl_keyboardNavigateUp_restoresFocusToClosedFolder() {
        mInTouchModeOverride = false;
        try {
            finishLoading();
            mMediator.openFolder(mFolderId1);
            mMediator.openFolder(mFolderId2);
            clearInvocations(mLayoutManager);

            mMediator.updateForUrl(BookmarkUiState.createFolderUrl(mFolderId1).toString());

            int expectedPosition = mMediator.getPositionForBookmark(mFolderId2);
            assertTrue(expectedPosition >= 0);
            verify(mLayoutManager).scrollToPosition(expectedPosition);

            layoutRecyclerView();
            mRecyclerView.getViewTreeObserver().dispatchOnPreDraw();

            assertTrue(
                    mRecyclerView
                            .findViewHolderForAdapterPosition(expectedPosition)
                            .itemView
                            .isFocused());
        } finally {
            mInTouchModeOverride = null;
        }
    }

    @Test
    public void testFocusRowForBookmark_selectionCancelledBeforeExecution_noFocus() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        layoutRecyclerView();

        when(mSelectionDelegate.isItemSelected(mFolderId2)).thenReturn(true);
        when(mSelectionDelegate.getSelectedItems()).thenReturn(Collections.singleton(mFolderId2));
        when(mSelectionDelegate.getSelectedItemsAsList())
                .thenReturn(Collections.singletonList(mFolderId2));

        mMediator.changeSelectionMode(true);

        // Cancel selection before runnable executes.
        when(mSelectionDelegate.isItemSelected(mFolderId2)).thenReturn(false);
        mMediator.changeSelectionMode(false);

        RobolectricUtil.runAllBackgroundAndUi();

        int expectedPosition = mMediator.getPositionForBookmark(mFolderId2);
        assertFalse(
                mRecyclerView
                        .findViewHolderForAdapterPosition(expectedPosition)
                        .itemView
                        .isFocused());
    }

    @Test
    public void testChangeSelectionMode_emptySelectionList_doesNotPostFocus() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        layoutRecyclerView();

        when(mSelectionDelegate.getSelectedItems()).thenReturn(Collections.singleton(mFolderId2));
        when(mSelectionDelegate.getSelectedItemsAsList()).thenReturn(Collections.emptyList());

        mMediator.changeSelectionMode(true);
        RobolectricUtil.runAllBackgroundAndUi();

        int expectedPosition = mMediator.getPositionForBookmark(mFolderId2);
        assertFalse(
                mRecyclerView
                        .findViewHolderForAdapterPosition(expectedPosition)
                        .itemView
                        .isFocused());
    }

    @Test
    public void testChangeSelectionMode_doesNotPostFocusWhenExiting() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        layoutRecyclerView();

        mMediator.changeSelectionMode(false);
        RobolectricUtil.runAllBackgroundAndUi();

        int expectedPosition = mMediator.getPositionForBookmark(mFolderId2);
        assertFalse(
                mRecyclerView
                        .findViewHolderForAdapterPosition(expectedPosition)
                        .itemView
                        .isFocused());
    }

    @Test
    public void testDestroy_removesChildAttachListener() {
        finishLoading();
        mMediator.openFolder(mFolderId1);

        when(mSelectionDelegate.isItemSelected(mFolderId2)).thenReturn(true);
        mMediator.changeSelectionMode(true);

        int expectedPosition = mMediator.getPositionForBookmark(mFolderId2);
        assertTrue(expectedPosition >= 0);
        assertNull(mRecyclerView.findViewHolderForAdapterPosition(expectedPosition));

        mMediator.focusRowForBookmark(mFolderId2);
        mMediator.onDestroy();

        layoutRecyclerView();
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(
                mRecyclerView
                        .findViewHolderForAdapterPosition(expectedPosition)
                        .itemView
                        .isFocused());
    }

    @Test
    public void testChangeSelectionMode_SkipsNonBookmarkRows() {
        finishLoading();
        mMediator.openFolder(mFolderId1);

        // Add a non-bookmark row (e.g. ViewType.DIVIDER) in the middle of bookmark list.
        PropertyModel nonBookmarkModel = new PropertyModel();
        mModelList.add(2, new ListItem(ViewType.DIVIDER, nonBookmarkModel));

        // Now mModelList has:
        // Index 0: SEARCH_BOX
        // Index 1: Bookmark A (mFolderId2)
        // Index 2: DIVIDER
        // Index 3: Bookmark B (mFolderId3)

        // This should not crash when iterating through the list.
        mMediator.changeSelectionMode(true);

        // Verify bookmark rows were updated successfully.
        assertTrue(mModelList.get(1).model.get(ImprovedBookmarkRowProperties.SELECTION_ACTIVE));
        assertTrue(mModelList.get(3).model.get(ImprovedBookmarkRowProperties.SELECTION_ACTIVE));
    }

    @Test
    public void testClearFocusOnScroll() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        reset(mHideKeyboardRunnable);

        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);
        verify(mOnScrollListenerConsumer).accept(mOnScrollListenerCaptor.capture());
        OnScrollListener onScrollListener = mOnScrollListenerCaptor.getValue();

        PropertyModel searchBoxRowPropertyModel = mModelList.get(0).model;
        searchBoxRowPropertyModel.get(SearchBoxProperties.FOCUS_CHANGED_CALLBACK).onResult(true);
        assertTrue(searchBoxRowPropertyModel.get(SearchBoxProperties.HAS_FOCUS));

        onScrollListener.onScrolled(mRecyclerView, 0, -1);
        verifyNoInteractions(mHideKeyboardRunnable);
        assertTrue(searchBoxRowPropertyModel.get(SearchBoxProperties.HAS_FOCUS));

        onScrollListener.onScrolled(mRecyclerView, 0, 1);
        assertFalse(searchBoxRowPropertyModel.get(SearchBoxProperties.HAS_FOCUS));
        verify(mHideKeyboardRunnable).run();
    }

    @Test
    public void testHideKeyboardOnLostSearchFocus() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        reset(mHideKeyboardRunnable);

        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);
        PropertyModel searchBoxRowPropertyModel = mModelList.get(0).model;

        searchBoxRowPropertyModel.get(SearchBoxProperties.FOCUS_CHANGED_CALLBACK).onResult(true);
        assertTrue(searchBoxRowPropertyModel.get(SearchBoxProperties.HAS_FOCUS));
        verifyNoInteractions(mHideKeyboardRunnable);

        searchBoxRowPropertyModel.get(SearchBoxProperties.FOCUS_CHANGED_CALLBACK).onResult(false);
        assertFalse(searchBoxRowPropertyModel.get(SearchBoxProperties.HAS_FOCUS));
        verify(mHideKeyboardRunnable).run();
    }

    @Test
    public void testChangeSelectionIndexWhenNoBookmarksPresent() {
        finishLoading();

        mMediator.openFolder(mFolderId3);
        mMediator.changeSelectionMode(true);

        assertEquals(2, mModelList.size());
        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);
    }

    @Test
    public void testClearSearchTextRunnable() {
        when(mBookmarkModel.searchBookmarks(anyString(), anyInt()))
                .thenReturn(Collections.singletonList(mFolderId1));

        finishLoading();
        mMediator.openFolder(mFolderId1);
        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);

        PropertyModel propertyModel = mModelList.get(0).model;
        Callback<String> searchTextCallback =
                propertyModel.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK);
        assertNotNull(searchTextCallback);
        Runnable clearSearchTextRunnable =
                propertyModel.get(SearchBoxProperties.CLEAR_SEARCH_TEXT_RUNNABLE);
        assertNotNull(clearSearchTextRunnable);

        String searchText = "foo";
        searchTextCallback.onResult(searchText);
        assertEquals(searchText, propertyModel.get(SearchBoxProperties.SEARCH_TEXT));
        assertTrue(propertyModel.get(SearchBoxProperties.CLEAR_BUTTON_VISIBILITY));
        verify(mBookmarkModel, times(1)).searchBookmarks(anyString(), anyInt());
        verifyCurrentBookmarkIds(null, mFolderId1);

        clearSearchTextRunnable.run();
        assertEquals("", propertyModel.get(SearchBoxProperties.SEARCH_TEXT));
        assertFalse(propertyModel.get(SearchBoxProperties.CLEAR_BUTTON_VISIBILITY));
        // It shouldn't search again.
        verify(mBookmarkModel, times(1)).searchBookmarks(anyString(), anyInt());
        assertBookmarkListEmpty();
    }

    @Test
    public void testBackNavigationDoesNotRestoreSearch() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        assertEquals(BookmarkUiMode.FOLDER, mMediator.getCurrentUiMode());
        verifyCurrentBookmarkIds(null, mFolderId2, mFolderId3);

        Callback<String> searchTextChangeCallback =
                mModelList.get(0).model.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK);
        searchTextChangeCallback.onResult("foo");
        assertEquals(BookmarkUiMode.SEARCHING, mMediator.getCurrentUiMode());

        mMediator.openFolder(mFolderId2);
        assertEquals(BookmarkUiMode.FOLDER, mMediator.getCurrentUiMode());
        verifyCurrentBookmarkIds(null, mBookmarkId21);

        assertTrue(mMediator.onBackPressed());
        // Should have gone back to mFolderId1.
        assertEquals(BookmarkUiMode.FOLDER, mMediator.getCurrentUiMode());
        verifyCurrentBookmarkIds(null, mFolderId2, mFolderId3);
    }

    @Test
    public void testSearchBox_priceTrackingFilterVisibleOnlyInFoldersWithTrackedBookmarks() {
        finishLoading();

        // Root folder is an ancestor of mMobileFolderId (which contains mPriceTrackedBookmarkId).
        mMediator.openFolder(mRootFolderId);
        assertTrue(isShoppingChipVisible());

        // Folder containing the tracked bookmark shows the chip.
        mMediator.openFolder(mMobileFolderId);
        assertTrue(isShoppingChipVisible());

        // Folder without tracked bookmarks hides the chip, and empty phone search keeps it hidden
        // until non-empty search text is entered.
        mMediator.openFolder(mFolderId3);
        assertBookmarkListEmpty();
        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);
        assertFalse(isShoppingChipVisible());
        mMediator.openSearchUi();
        assertFalse(isShoppingChipVisible());
        mMediator.search("query");
        assertTrue(isShoppingChipVisible());

        // Clearing search text while the shopping filter is active preserves the chip and filter
        // instead of silently dropping it; toggling it off hides the chip again.
        getSearchBoxModel()
                .get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_TOGGLE_CALLBACK)
                .onResult(/* result= */ true);
        mMediator.search("");
        assertTrue(isShoppingChipVisible());
        assertTrue(getSearchBoxModel().get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_SELECTED));
        getSearchBoxModel()
                .get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_TOGGLE_CALLBACK)
                .onResult(/* result= */ false);
        assertFalse(isShoppingChipVisible());
    }

    @Test
    public void testSearchBox_priceTrackingFilterClicked() {
        finishLoading();

        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Bookmarks.MobileBookmarkManager.FilterShown",
                        BookmarkManagerFilter.SHOPPING)) {
            mMediator.openFolder(mMobileFolderId);
        }

        assertEquals(2, mModelList.size());
        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);

        PropertyModel model = mModelList.get(0).model;
        assertTrue(model.get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_VISIBILITY));
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Bookmarks.MobileBookmarkManager.FilterUsed2",
                        BookmarkManagerFilter.SHOPPING)) {
            model.get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_TOGGLE_CALLBACK).onResult(true);
        }

        // The price-tracked bookmark item should still be there.
        assertEquals(2, mModelList.size());
        // The item shouldn't be reorderable because there's a power filter active.
        assertFalse(
                mMediator.isReorderable(
                        mModelList
                                .get(1)
                                .model
                                .get(BookmarkManagerProperties.BOOKMARK_LIST_ENTRY)));

        model = mModelList.get(0).model;
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Bookmarks.MobileBookmarkManager.FilterUsed2",
                        BookmarkManagerFilter.SHOPPING)) {
            model.get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_TOGGLE_CALLBACK).onResult(false);
        }
        // Going back should still show the one bookmark.
        assertEquals(2, mModelList.size());
    }

    @Test
    public void testSearchBox_searchBoxFocused() {
        finishLoading();

        mMediator.openFolder(mMobileFolderId);

        assertEquals(2, mModelList.size());
        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);

        PropertyModel searchBoxModel = mModelList.get(0).model;
        assertTrue(searchBoxModel.get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_VISIBILITY));

        // Focusing the searchbox will start a search which will clear out existing bookmarks.
        when(mBookmarkModel.searchBookmarks(anyString(), anyInt()))
                .thenReturn(Collections.singletonList(mFolderId1));
        searchBoxModel.get(SearchBoxProperties.FOCUS_CHANGED_CALLBACK).onResult(true);

        assertEquals(BookmarkUiMode.SEARCHING, mMediator.getCurrentUiMode());
        assertBookmarkListEmpty();

        verify(mBookmarkModel, never()).searchBookmarks(anyString(), anyInt());

        // Ending the search will put us back to the state prior to searching.
        mMediator.onEndSearch();
        assertEquals(2, mModelList.size());
    }

    @Test
    public void testSearchBox_priceTrackingFilterClearedWhenNavigatingToFolderWithoutTracked() {
        finishLoading();
        openMobileFolderWithShoppingFilterEnabled();

        // Navigating to a folder without tracked products hides the chip, clears the filter,
        // and still shows that folder's regular children.
        mMediator.openFolder(mFolderId1);
        assertFalse(isShoppingChipVisible());
        assertFalse(getSearchBoxModel().get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_SELECTED));
        verifyCurrentBookmarkIds(null, mFolderId2, mFolderId3);
    }

    @Test
    public void testSearchBox_priceTrackingFilterClearedWhenTrackedBookmarkRemoved() {
        finishLoading();
        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        doReturn(Arrays.asList(mPriceTrackedBookmarkId, mPartnerBookmarkFolderId))
                .when(mBookmarkModel)
                .getChildIds(mMobileFolderId);

        openMobileFolderWithShoppingFilterEnabled();
        verifyCurrentBookmarkIds(null, mPriceTrackedBookmarkId);

        // Deleting the last tracked bookmark hides the chip, clears the active filter, and
        // restores the remaining sibling items in the folder.
        doReturn(Arrays.asList(mPartnerBookmarkFolderId))
                .when(mBookmarkModel)
                .getChildIds(mMobileFolderId);
        doReturn(null).when(mBookmarkModel).getBookmarkById(mPriceTrackedBookmarkId);
        mBookmarkModelObserverArgumentCaptor
                .getValue()
                .bookmarkNodeRemoved(
                        mMobileFolderItem,
                        /* oldIndex= */ 0,
                        mPriceTrackedBookmarkItem,
                        /* isDoingExtensiveChanges= */ false);

        assertFalse(isShoppingChipVisible());
        assertFalse(getSearchBoxModel().get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_SELECTED));
        verifyCurrentBookmarkIds(null, mPartnerBookmarkFolderId);
    }

    @Test
    public void testSearchBox_priceTrackingFilterHiddenWhenTrackedFolderRemoved() {
        stubPriceTrackedBookmarks(mBookmarkId21);
        finishLoading();
        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());

        mMediator.openFolder(mFolderId1);
        assertTrue(isShoppingChipVisible());

        // Deleting the subfolder containing the tracked bookmark prunes it and hides the chip.
        doReturn(Arrays.asList(mFolderId3)).when(mBookmarkModel).getChildIds(mFolderId1);
        doReturn(null).when(mBookmarkModel).getBookmarkById(mFolderId2);
        doReturn(null).when(mBookmarkModel).getBookmarkById(mBookmarkId21);
        mBookmarkModelObserverArgumentCaptor
                .getValue()
                .bookmarkNodeRemoved(
                        mFolderItem1,
                        /* oldIndex= */ 0,
                        mFolderItem2,
                        /* isDoingExtensiveChanges= */ false);

        assertFalse(isShoppingChipVisible());
        verifyCurrentBookmarkIds(null, mFolderId3);
    }

    @Test
    public void testSearchBox_priceTrackingFilterClearedOnUnsubscribe() {
        finishLoading();
        verify(mShoppingService).addSubscriptionsObserver(mSubscriptionsObserver.capture());
        openMobileFolderWithShoppingFilterEnabled();

        doReturn(false).when(mShoppingService).isSubscribedFromCache(any());
        stubPriceTrackedBookmarks();
        CommerceSubscription sub =
                PowerBookmarkUtils.createCommerceSubscriptionForShoppingSpecifics(
                        ShoppingSpecifics.newBuilder().setProductClusterId(1).build());
        mSubscriptionsObserver.getValue().onUnsubscribe(sub, /* succeeded= */ true);

        assertFalse(isShoppingChipVisible());
        assertFalse(getSearchBoxModel().get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_SELECTED));
        verifyCurrentBookmarkIds(null, mPriceTrackedBookmarkId);
    }

    @Test
    public void testSearchBox_priceTrackingCallbackCanceledOnDestroy() {
        finishLoading();
        mMediator.openFolder(mMobileFolderId);
        assertTrue(isShoppingChipVisible());

        clearInvocations(mShoppingService);
        doNothing().when(mShoppingService).getAllPriceTrackedBookmarks(any());
        mMediator.updateShoppingFilterVisibility();
        verify(mShoppingService)
                .getAllPriceTrackedBookmarks(mPriceTrackedBookmarksCallbackCaptor.capture());

        mMediator.onDestroy();
        mPriceTrackedBookmarksCallbackCaptor.getValue().onResult(Collections.emptyList());
        assertTrue(isShoppingChipVisible());
    }

    @Test
    public void testSearchBox_priceTrackingFilterGoneInReadingList() {
        finishLoading();

        mMediator.openFolder(mReadingListFolderId);

        assertEquals(4, mModelList.size());
        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);

        PropertyModel model = mModelList.get(0).model;
        assertFalse(model.get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_VISIBILITY));
    }

    @Test
    public void testSearchBox_priceTrackingFilterGoneWithoutBookmarks() {
        finishLoading();

        mMediator.openFolder(mMobileFolderId);

        assertEquals(2, mModelList.size());
        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);

        PropertyModel model = mModelList.get(0).model;
        assertTrue(model.get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_VISIBILITY));

        // The price-tracked filter shouldn't be visible without any price-tracked bookmarks.
        doCallback(
                        0,
                        (Callback<List<BookmarkId>> callback) -> {
                            callback.onResult(Arrays.asList());
                        })
                .when(mShoppingService)
                .getAllPriceTrackedBookmarks(any());

        mMediator.updateShoppingFilterVisibility();
        assertEquals(2, mModelList.size());
        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);

        model = mModelList.get(0).model;
        assertFalse(model.get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_VISIBILITY));
    }

    @Test
    public void testSearchBox_priceTrackingFilterGoneWithEligibility() {
        doReturn(false).when(mCommerceFeatureUtilsJniMock).isShoppingListEligible(anyLong());
        finishLoading();

        mMediator.openFolder(mMobileFolderId);

        assertEquals(2, mModelList.size());
        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);

        PropertyModel model = mModelList.get(0).model;
        assertFalse(model.get(BookmarkSearchBoxRowProperties.SHOPPING_CHIP_VISIBILITY));
    }

    @Test
    public void testSearchWithWhitespace() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);

        PropertyModel propertyModel = mModelList.get(0).model;
        Callback<String> searchTextCallback =
                propertyModel.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK);
        assertNotNull(searchTextCallback);

        String queryWithWhitespace = " foo ";
        searchTextCallback.onResult(queryWithWhitespace);
        // Model queries should be trimmed, but the View property should still have whitespace.
        assertEquals(queryWithWhitespace, propertyModel.get(SearchBoxProperties.SEARCH_TEXT));
        verify(mBookmarkModel).searchBookmarks(eq("foo"), anyInt());
    }

    @Test
    public void testModelChangeDuringSearch() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        PropertyModel searchBoxModel = mModelList.get(0).model;

        when(mBookmarkModel.searchBookmarks(anyString(), anyInt()))
                .thenReturn(Collections.singletonList(mFolderId1));
        searchBoxModel.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK).onResult("test");
        searchBoxModel.get(SearchBoxProperties.FOCUS_CHANGED_CALLBACK).onResult(true);

        assertEquals(BookmarkUiMode.SEARCHING, mMediator.getCurrentUiMode());
        verifyCurrentBookmarkIds(null, mFolderId1);

        when(mBookmarkModel.searchBookmarks(anyString(), anyInt()))
                .thenReturn(Collections.singletonList(mFolderId2));
        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        mBookmarkModelObserverArgumentCaptor.getValue().bookmarkModelChanged();

        // Should still be in search mode, and should have refreshed and picked up new results.
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(BookmarkUiMode.SEARCHING, mMediator.getCurrentUiMode());
        verifyCurrentBookmarkIds(null, mFolderId2);
    }

    @Test
    public void testModelChangeDuringSearch_emptySearchQuery() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        PropertyModel searchBoxModel = mModelList.get(0).model;

        when(mBookmarkModel.searchBookmarks(anyString(), anyInt()))
                .thenReturn(Collections.singletonList(mFolderId1));
        searchBoxModel.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK).onResult("");
        searchBoxModel.get(SearchBoxProperties.FOCUS_CHANGED_CALLBACK).onResult(true);

        assertEquals(BookmarkUiMode.SEARCHING, mMediator.getCurrentUiMode());
        assertBookmarkListEmpty();

        verify(mBookmarkModel, never()).searchBookmarks(anyString(), anyInt());
        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        mBookmarkModelObserverArgumentCaptor.getValue().bookmarkModelChanged();
        RobolectricUtil.runAllBackgroundAndUi();

        // Should still be in search mode with an empty list after refreshing.
        assertEquals(BookmarkUiMode.SEARCHING, mMediator.getCurrentUiMode());
        assertBookmarkListEmpty();
        verify(mBookmarkModel, never()).searchBookmarks(anyString(), anyInt());
    }

    @Test
    public void testModelChangesDeduped() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        verify(mBookmarkModel, times(1)).getChildIds(mFolderId1);
        verifyCurrentBookmarkIds(null, mFolderId2, mFolderId3);

        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        BookmarkModelObserver observer = mBookmarkModelObserverArgumentCaptor.getValue();
        doReturn(Arrays.asList(mFolderId2)).when(mBookmarkModel).getChildIds(mFolderId1);

        // All of the event spam should result in a single async #setBookmarks, and no more.
        for (int i = 0; i < 3; i++) {
            observer.bookmarkModelChanged();
            observer.bookmarkNodeChildrenReordered(mFolderItem1);
            observer.bookmarkNodeChanged(mFolderItem1);
            observer.bookmarkNodeRemoved(mFolderItem1, 1, mFolderItem3, false);
        }
        RobolectricUtil.runAllBackgroundAndUi();

        // Measure number of #setBookmarks by counting #getChildIds.
        verify(mBookmarkModel, times(2)).getChildIds(mFolderId1);
        verify(mShoppingService, times(2)).getAllPriceTrackedBookmarks(any());
        verifyCurrentBookmarkIds(null, mFolderId2);
    }

    @Test
    public void testDestroyDuringPendingRefresh() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        verify(mBookmarkModel, times(1)).getChildIds(mFolderId1);
        verifyCurrentBookmarkIds(null, mFolderId2, mFolderId3);

        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        BookmarkModelObserver observer = mBookmarkModelObserverArgumentCaptor.getValue();
        doReturn(Arrays.asList(mFolderId2)).when(mBookmarkModel).getChildIds(mFolderId1);
        observer.bookmarkModelChanged();

        // Hasn't updated for changes yet, the refresh is pending.
        verifyCurrentBookmarkIds(null, mFolderId2, mFolderId3);

        mMediator.onDestroy();
        // Now give the pending task time to run. It should no-op, and not crash.
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mShoppingService, times(1)).getAllPriceTrackedBookmarks(any());
    }

    @Test
    public void testClickDeletedBookmark() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        verify(mBookmarkModel, times(1)).getChildIds(mFolderId1);
        verifyCurrentBookmarkIds(null, mFolderId2, mFolderId3);

        // Hang onto the on click handlers. After removing views it's not normal for users to be
        // able to click on rows. But there's asynchronicity, especially between model changes and
        // the views. While this test case is a bit more extreme than in practice, our logic still
        // need to be robust.
        Runnable onClick2 =
                mModelList.get(1).model.get(ImprovedBookmarkRowProperties.ROW_CLICK_LISTENER);
        Runnable onClick3 =
                mModelList.get(2).model.get(ImprovedBookmarkRowProperties.ROW_CLICK_LISTENER);

        // Folder 3 is deleted, but folder 2 is still in the model.
        when(mBookmarkModel.getBookmarkById(mFolderId3)).thenReturn(null);
        // Neither children are present in folder 1 anymore.
        when(mBookmarkModel.getChildIds(mFolderId1)).thenReturn(Collections.emptyList());

        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        BookmarkModelObserver observer = mBookmarkModelObserverArgumentCaptor.getValue();
        observer.bookmarkModelChanged();
        RobolectricUtil.runAllBackgroundAndUi();
        assertBookmarkListEmpty();

        // Neither of these can do anything, the models are gone. But more importantly, they should
        // not crash.
        when(mSelectionDelegate.isSelectionEnabled()).thenReturn(true);
        onClick2.run();
        onClick3.run();

        when(mSelectionDelegate.isSelectionEnabled()).thenReturn(false);
        // Handling here is a bit arbitrary. So rare we don't need to support it, but we can and the
        // code does currently open the folder correctly.
        onClick2.run();
        verifyCurrentBookmarkIds(null, mBookmarkId21);
        verify(mBookmarkModel).getChildIds(mFolderId2);

        // This should no-op as the folder is gone.
        onClick3.run();
        verify(mBookmarkModel, never()).getChildIds(mFolderId3);
    }

    @Test
    public void testRefreshWithDeletedCurrentFolder_fallsBackToDefaultFolder() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        verify(mBookmarkModel, times(1)).getChildIds(mFolderId1);

        // Simulate folder 1 being deleted (e.g. on sign out).
        when(mBookmarkModel.doesBookmarkExist(mFolderId1)).thenReturn(false);

        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());
        BookmarkModelObserver observer = mBookmarkModelObserverArgumentCaptor.getValue();
        observer.bookmarkModelChanged();
        RobolectricUtil.runAllBackgroundAndUi();

        // Should fall back to defaultFolder (root folder).
        assertEquals(mRootFolderId, mMediator.getCurrentFolderId());
    }

    @Test
    public void testBackPressStateSupplier_initialState() {
        finishLoading();
        mMediator.openFolder(mRootFolderId);
        assertFalse("Supplier should be false in root folder.", mBackPressStateSupplier.get());
    }

    @Test
    public void testBackPressStateSupplier_folderNavigation() {
        finishLoading();
        mMediator.openFolder(mRootFolderId);
        assertFalse("Supplier should be false in root folder.", mBackPressStateSupplier.get());

        // Navigate into a folder, which should enable back press.
        mMediator.openFolder(mFolderId1);
        assertTrue(
                "Supplier should be true after navigating into a folder.",
                mBackPressStateSupplier.get());

        // Navigate back, which should disable it again.
        mMediator.onBackPressed();
        assertFalse(
                "Supplier should be false after navigating back to root.",
                mBackPressStateSupplier.get());
    }

    @Test
    public void testBackPressStateSupplier_selectionMode() {
        finishLoading();
        mMediator.openFolder(mRootFolderId);
        assertFalse("Supplier should be false initially.", mBackPressStateSupplier.get());

        // Simulate selection starting by updating the supplier the Mediator is observing.
        mSelectableListLayout.setHandleBackPress(true);
        assertTrue(
                "Supplier should be true when selection is active.", mBackPressStateSupplier.get());

        // Simulate selection ending.
        mSelectableListLayout.setHandleBackPress(false);
        assertFalse(
                "Supplier should be false when selection is inactive.",
                mBackPressStateSupplier.get());
    }

    @Test
    public void testBackPressStateSupplier_detachResetsStateAndAttachRestores() {
        finishLoading();
        mMediator.openFolder(mFolderId1);
        assertFalse("Supplier should be false initially.", mBackPressStateSupplier.get());

        // Simulate selection starting by updating the supplier the Mediator is observing.
        mSelectableListLayout.setHandleBackPress(true);
        assertTrue(
                "Supplier should be true when selection is active.", mBackPressStateSupplier.get());

        // Detaching the view should immediately disable the handler.
        mMediator.onDetachedFromWindow();
        assertFalse(
                "Supplier should be false immediately after detach.",
                mBackPressStateSupplier.get());

        // Re-attaching the view should restore the correct enabled state.
        mMediator.onAttachedToWindow();
        assertTrue(
                "Supplier should be restored to true after re-attach.",
                mBackPressStateSupplier.get());
    }

    @Test
    public void testOnBackPressed_clearsSelection() {
        finishLoading();
        mMediator.openFolder(mFolderId1);

        // Simulate selection being active, which makes the layout's handler return true.
        mSelectableListLayout.setHandleBackPress(true);

        // Perform the back press.
        boolean result = mMediator.onBackPressed();

        // Verify that the layout's handler was called and that the event was consumed.
        assertFalse(mSelectableListLayout.getHandleBackPressChangedSupplier().get());
        assertTrue("onBackPressed should return true when selection is cleared.", result);

        // Verify folder navigation did NOT happen.
        assertEquals(
                "State stack should not be popped when clearing selection.",
                1,
                mMediator.getStateStackForTesting().size());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testBackPressStateSupplier_tabletSearch() {
        finishLoading();
        mMediator.openFolder(mRootFolderId);
        assertFalse("Supplier should be false initially on tablet.", mBackPressStateSupplier.get());

        // Get the callback from the currently displayed search box model.
        Callback<String> searchTextChangeCallback =
                mModelList.get(0).model.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK);

        // Starting a search should enable back press.
        searchTextChangeCallback.onResult("test");
        assertTrue(
                "Supplier should be true when searching on tablet.", mBackPressStateSupplier.get());

        // Clearing the search should disable it.
        searchTextChangeCallback.onResult("");
        assertFalse(
                "Supplier should be false when search is cleared on tablet.",
                mBackPressStateSupplier.get());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testBackPressStateSupplier_tabletSearchInSubfolder() {
        finishLoading();
        mMediator.openFolder(mRootFolderId);
        assertFalse("Supplier should be false in root folder.", mBackPressStateSupplier.get());

        mMediator.openFolder(mFolderId1);
        assertTrue("Supplier should be true in a subfolder.", mBackPressStateSupplier.get());

        Callback<String> searchTextChangeCallback =
                mModelList.get(0).model.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK);
        searchTextChangeCallback.onResult("test");
        assertTrue(
                "Supplier should remain true when searching in a subfolder.",
                mBackPressStateSupplier.get());

        searchTextChangeCallback.onResult("");
        assertTrue(
                "Supplier should still be true after clearing search in a subfolder.",
                mBackPressStateSupplier.get());

        mMediator.onBackPressed();
        assertFalse(
                "Supplier should be false after navigating back to root.",
                mBackPressStateSupplier.get());
    }

    @Test
    public void testNativePageState() {
        finishLoading();
        mMediator.setBasicNativePage(mNativePage);

        mMediator.openFolder(mFolderId1);
        verify(mNativePage).onStateChange("chrome-native://bookmarks/folder/5", false);

        doReturn("chrome://bookmarks/").when(mNativePage).getUrl();
        mMediator.openFolder(mFolderId2);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mNativePage).onStateChange("chrome-native://bookmarks/folder/6", true);
    }

    @Test
    public void testUpdateForUrl_popsStateStack() {
        finishLoading();
        mMediator.openFolder(mMobileFolderId);
        mMediator.openFolder(mFolderId1);
        mMediator.openFolder(mFolderId2);
        // Initially, the stack should contain root folder (MobileBookmarks), Folder1, and Folder2.
        assertEquals(3, mMediator.getStateStackForTesting().size());

        // Simulate tab back navigation to Folder1 by calling updateForUrl.
        mMediator.updateForUrl("chrome-native://bookmarks/folder/" + mFolderId1.getId());

        // The stack should now contain root folder and Folder1. Folder2 should be popped.
        assertEquals(2, mMediator.getStateStackForTesting().size());
        assertEquals(BookmarkUiMode.FOLDER, mMediator.getCurrentUiMode());
        assertEquals(mFolderId1, mMediator.getStateStackForTesting().peekLast().mFolder);
    }

    private void verifyMenuListItemTitles(ModelList modelList, int... expectedTitleIds) {
        assertEquals(expectedTitleIds.length, modelList.size());
        for (int i = 0; i < expectedTitleIds.length; ++i) {
            int expected = expectedTitleIds[i];
            int actual = modelList.get(i).model.get(ListMenuItemProperties.TITLE_ID);
            assertEquals(
                    String.format(
                            "Title ids did not match at index %d. Expected \"%s\" but got \"%s\"",
                            i, mActivity.getString(expected), mActivity.getString(actual)),
                    expected,
                    actual);
        }
    }

    private void assertBookmarkListEmpty() {
        assertEquals(2, mModelList.size());
        assertEquals(ViewType.SEARCH_BOX, mModelList.get(0).type);
        assertEquals(ViewType.EMPTY_STATE, mModelList.get(1).type);
    }

    private void clickChildAt(BasicListMenu menu, int i) {
        menu.clickItemForTesting(i);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testClearSearchTextKeepsFocus_DesktopLayout() {
        DeviceInput.setSupportsKeyboardForTesting(true);

        finishLoading();
        mMediator.openFolder(mRootFolderId);
        RobolectricUtil.runAllBackgroundAndUi();

        PropertyModel searchBoxRowPropertyModel = mMediator.getOrCreateSearchBoxPropertyModel();
        searchBoxRowPropertyModel.get(SearchBoxProperties.FOCUS_CHANGED_CALLBACK).onResult(true);
        assertTrue(searchBoxRowPropertyModel.get(SearchBoxProperties.HAS_FOCUS));

        Callback<String> searchTextChangeCallback =
                searchBoxRowPropertyModel.get(SearchBoxProperties.TEXT_CHANGED_CALLBACK);
        searchTextChangeCallback.onResult("test");
        searchTextChangeCallback.onResult("");
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(searchBoxRowPropertyModel.get(SearchBoxProperties.HAS_FOCUS));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testUpdateForUrl_withSearchQuery_tablet() {
        when(mBookmarkModel.searchBookmarks(eq("abc"), anyInt()))
                .thenReturn(Collections.singletonList(mFolderId3));
        mMediator.setBasicNativePage(mNativePage);
        doReturn("chrome://bookmarks/?q=abc").when(mNativePage).getUrl();

        mMediator.updateForUrl("chrome://bookmarks/?q=abc");
        finishLoading();
        RobolectricUtil.runAllBackgroundAndUi();

        String defaultFolderUrl = "chrome-native://bookmarks/folder/" + mRootFolderId.getId();
        verify(mNativePage).onStateChange(defaultFolderUrl, /* replaceLastUrl= */ true);

        // Simulate the NativePage URL update triggered by onStateChange.
        doReturn(defaultFolderUrl).when(mNativePage).getUrl();
        mMediator.updateForUrl(defaultFolderUrl);

        assertEquals(BookmarkUiMode.FOLDER, mMediator.getCurrentUiMode());
        assertEquals(
                "abc",
                mMediator.getOrCreateSearchBoxPropertyModel().get(SearchBoxProperties.SEARCH_TEXT));
        verifyCurrentBookmarkIds(null, mFolderId3);
    }

    @Test
    public void testUpdateForUrl_withSearchQuery_phone() {
        when(mBookmarkModel.searchBookmarks(eq("abc"), anyInt()))
                .thenReturn(Collections.singletonList(mFolderId3));
        mMediator.setBasicNativePage(mNativePage);
        doReturn("chrome://bookmarks/?q=abc").when(mNativePage).getUrl();

        mMediator.updateForUrl("chrome://bookmarks/?q=abc");
        finishLoading();
        RobolectricUtil.runAllBackgroundAndUi();

        String defaultFolderUrl = "chrome-native://bookmarks/folder/" + mRootFolderId.getId();
        verify(mNativePage).onStateChange(defaultFolderUrl, /* replaceLastUrl= */ true);

        // Simulate the NativePage URL update triggered by onStateChange.
        doReturn(defaultFolderUrl).when(mNativePage).getUrl();
        mMediator.updateForUrl(defaultFolderUrl);

        assertEquals(BookmarkUiMode.SEARCHING, mMediator.getCurrentUiMode());
        assertEquals(
                "abc",
                mMediator.getOrCreateSearchBoxPropertyModel().get(SearchBoxProperties.SEARCH_TEXT));
        verifyCurrentBookmarkIds(null, mFolderId3);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testVisualLocation_desktopLayout() {
        finishLoading();

        doReturn(Arrays.asList(mPriceTrackedBookmarkId, mFolderId1, mPartnerBookmarkFolderId))
                .when(mBookmarkModel)
                .getChildIds(mMobileFolderId);
        mMediator.openFolder(mMobileFolderId);

        assertEquals(3, mModelList.size());
        assertEquals(
                Location.TOP,
                mModelList.get(0).model.get(ImprovedBookmarkRowProperties.VISUAL_LOCATION));
        assertEquals(
                Location.TOP,
                mModelList.get(0).model.get(BookmarkManagerProperties.REORDER_LOCATION));

        // mFolderId1 is visually in the middle of the 3 rows, but is the last movable row above the
        // non-movable partner folder.
        assertEquals(
                Location.MIDDLE,
                mModelList.get(1).model.get(ImprovedBookmarkRowProperties.VISUAL_LOCATION));
        assertEquals(
                Location.BOTTOM,
                mModelList.get(1).model.get(BookmarkManagerProperties.REORDER_LOCATION));

        assertEquals(
                Location.BOTTOM,
                mModelList.get(2).model.get(ImprovedBookmarkRowProperties.VISUAL_LOCATION));

        // Single-item folder should set VISUAL_LOCATION to SOLO.
        mMediator.openFolder(mFolderId2);
        assertEquals(1, mModelList.size());
        assertEquals(
                Location.SOLO,
                mModelList.get(0).model.get(ImprovedBookmarkRowProperties.VISUAL_LOCATION));
    }

    @Test
    public void testAncestorFolderRemoved_navigatesToParentSynchronously() {
        finishLoading();
        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());

        mMediator.openFolder(mFolderId1);
        mMediator.openFolder(mFolderId2);
        assertEquals(mFolderId2, mMediator.getCurrentFolderId());

        reset(mBookmarkUiObserver);
        doReturn(false).when(mBookmarkModel).doesBookmarkExist(mFolderId1);
        doReturn(false).when(mBookmarkModel).doesBookmarkExist(mFolderId2);
        mBookmarkModelObserverArgumentCaptor
                .getValue()
                .bookmarkNodeRemoved(
                        mMobileFolderItem,
                        /* oldIndex= */ 0,
                        mFolderItem1,
                        /* isDoingExtensiveChanges= */ false);

        // Should exit the deleted subtree synchronously before any pending refresh runs,
        // without leaving invalid states on the stack beneath the parent folder.
        assertEquals(mMobileFolderId, mMediator.getCurrentFolderId());
        assertEquals(1, mMediator.getStateStackForTesting().size());
        assertFalse(mBackPressStateSupplier.get());
        verify(mBookmarkUiObserver).onFolderStateSet(mMobileFolderId);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testAccountTopLevelAncestorRemoved_opensDefaultFolder() {
        BookmarkItem rootFolderItem =
                new BookmarkItem(
                        mRootFolderId,
                        "Root",
                        /* url= */ null,
                        /* isFolder= */ true,
                        /* parentId= */ null,
                        /* isEditable= */ false,
                        /* isManaged= */ false,
                        /* dateAdded= */ 0,
                        /* read= */ false,
                        /* dateLastOpened= */ 0,
                        /* isAccountBookmark= */ false);
        doReturn(mDesktopFolderId).when(mBookmarkModel).getDefaultFolderViewLocation();
        finishLoading();
        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());

        // Open a nested folder under mMobileFolderId, then simulate mMobileFolderId being detached
        // from root (e.g. account permanent folder on sign-out) so getTopLevelFolderIds() no
        // longer contains it when bookmarkNodeRemoved fires.
        mMediator.openFolder(mFolderId2);
        reset(mBookmarkUiObserver);
        doReturn(Collections.singletonList(mDesktopFolderId))
                .when(mBookmarkModel)
                .getTopLevelFolderIds();
        doReturn(false).when(mBookmarkModel).doesBookmarkExist(mMobileFolderId);
        doReturn(false).when(mBookmarkModel).doesBookmarkExist(mFolderId2);
        mBookmarkModelObserverArgumentCaptor
                .getValue()
                .bookmarkNodeRemoved(
                        rootFolderItem,
                        /* oldIndex= */ 0,
                        mMobileFolderItem,
                        /* isDoingExtensiveChanges= */ false);

        assertEquals(mDesktopFolderId, mMediator.getCurrentFolderId());
        assertEquals(1, mMediator.getStateStackForTesting().size());
        verify(mBookmarkUiObserver).onFolderStateSet(mDesktopFolderId);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testCurrentFolderRemovedDuringTabletSearch_navigatesToParentSynchronously() {
        when(mBookmarkModel.searchBookmarks(eq("foo"), anyInt()))
                .thenReturn(Collections.singletonList(mFolderId3));
        finishLoading();
        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());

        // Single-entry stack (e.g. restored from lastUsedUrl without parent in mStateStack).
        mMediator.openFolder(mFolderId2);
        mMediator.search("foo");
        assertEquals(BookmarkUiMode.FOLDER, mMediator.getCurrentUiMode());
        assertEquals(mFolderId2, mMediator.getCurrentFolderId());

        reset(mBookmarkUiObserver);
        doReturn(false).when(mBookmarkModel).doesBookmarkExist(mFolderId2);
        mBookmarkModelObserverArgumentCaptor
                .getValue()
                .bookmarkNodeRemoved(
                        mFolderItem1,
                        /* oldIndex= */ 0,
                        mFolderItem2,
                        /* isDoingExtensiveChanges= */ false);

        // Should synchronously navigate to parent.getId() before any pending refresh runs.
        assertEquals(mFolderId1, mMediator.getCurrentFolderId());
        assertEquals(1, mMediator.getStateStackForTesting().size());
        verify(mBookmarkUiObserver).onFolderStateSet(mFolderId1);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testModelChangedDuringTabletSearch_popsInvalidFolderStates() {
        when(mBookmarkModel.searchBookmarks(eq("foo"), anyInt()))
                .thenReturn(Collections.singletonList(mFolderId3));
        finishLoading();
        verify(mBookmarkModel).addObserver(mBookmarkModelObserverArgumentCaptor.capture());

        // Parent present in stack: refresh() pops the deleted folder and notifies observers.
        mMediator.openFolder(mFolderId1);
        mMediator.openFolder(mFolderId2);
        mMediator.search("foo");
        reset(mBookmarkUiObserver);
        doReturn(false).when(mBookmarkModel).doesBookmarkExist(mFolderId2);
        mBookmarkModelObserverArgumentCaptor.getValue().bookmarkModelChanged();
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(mFolderId1, mMediator.getCurrentFolderId());
        verify(mBookmarkUiObserver).onFolderStateSet(mFolderId1);

        // Single-entry stack: refresh() falls back to getDefaultFolderViewLocation().
        mMediator.search("foo");
        reset(mBookmarkUiObserver);
        doReturn(false).when(mBookmarkModel).doesBookmarkExist(mFolderId1);
        mBookmarkModelObserverArgumentCaptor.getValue().bookmarkModelChanged();
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(mRootFolderId, mMediator.getCurrentFolderId());
        verify(mBookmarkUiObserver).onFolderStateSet(mRootFolderId);
    }
}
