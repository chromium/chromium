// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks.bar;

import static android.view.ViewGroup.LayoutParams.MATCH_PARENT;
import static android.view.ViewGroup.LayoutParams.WRAP_CONTENT;

import static org.hamcrest.Matchers.equalTo;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import static org.chromium.ui.test.util.MockitoHelper.clearInvocations;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Rect;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup.LayoutParams;
import android.view.ViewGroup.MarginLayoutParams;
import android.view.ViewStub;
import android.widget.FrameLayout;

import androidx.annotation.ColorInt;
import androidx.core.content.ContextCompat;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.core.app.ActivityScenario.ActivityAction;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.jni_zero.JniRawPtr;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpener;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.BookmarkOpener;
import org.chromium.chrome.browser.bookmarks.FakeBookmarkModel;
import org.chromium.chrome.browser.bookmarks.R;
import org.chromium.chrome.browser.browser_controls.BrowserControlsOffsetTagsInfo;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.layouts.CompositorModelChangeProcessor;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.page_image_service.ImageServiceBridgeJni;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObscuringHandler;
import org.chromium.chrome.browser.theme.ThemeUtils;
import org.chromium.chrome.browser.theme.TopUiThemeColorProvider;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.browser_ui.widget.CoordinatorLayoutForPointer;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.resources.Resource;
import org.chromium.ui.resources.ResourceFactory;
import org.chromium.ui.resources.ResourceFactoryJni;
import org.chromium.ui.resources.ResourceManager;
import org.chromium.ui.resources.dynamics.DynamicResource;
import org.chromium.ui.resources.dynamics.DynamicResourceLoader;
import org.chromium.ui.resources.dynamics.ViewResourceAdapter;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link BookmarkBarCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkBarCoordinatorTest {

    @Rule
    public final ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BookmarkBarSceneLayer.Natives mBookmarkBarSceneLayerJniMock;
    @Mock private ResourceFactory.Natives mResourceFactoryJniMock;

    @Mock private ActivityWindowAndroid mWindowAndroid;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private LayoutManager mLayoutManager;
    @Mock private CompositorModelChangeProcessor mChangeProcessor;
    @Mock private Runnable mLayoutManagerRequestUpdate;
    @Mock private FullscreenManager mFullscreenManager;
    @Mock private ResourceManager mResourceManager;
    @Mock private DynamicResourceLoader mDynamicResourceLoader;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private FaviconHelperJni mFaviconHelperJni;
    @Mock private Callback<Void> mHeightChangeCallback;
    @Mock private ImageServiceBridgeJni mImageServiceBridgeJni;
    @Mock private Profile mProfile;
    @Mock private Profile mOtherProfile;
    @Mock private Tab mCurrentTab;
    @Mock private BookmarkOpener mBookmarkOpener;
    @Mock private BookmarkManagerOpener mBookmarkManagerOpener;
    @Mock private TopControlsStacker mTopControlsStacker;
    @Mock private TopUiThemeColorProvider mTopUiThemeColorProvider;
    @Mock private SideUiStateProvider mSideUiStateProvider;
    @Mock private TabObscuringHandler mTabObscuringHandler;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private SnackbarManager mSnackbarManager;

    @Captor
    private ArgumentCaptor<BrowserControlsStateProvider.Observer> mBrowserControlsObserverCaptor;

    @Captor private ArgumentCaptor<SideUiObserver> mSideUiObserverCaptor;

    private ShadowLooper mShadowLooper;
    private BookmarkBarCoordinator mCoordinator;
    private BookmarkId mDesktopFolderId;
    private RecyclerView mItemsContainer;
    private FakeBookmarkModel mModel;
    private FrameLayout mOverflowButton;
    private SettableMonotonicObservableSupplier<Profile> mProfileSupplier;
    private final OneshotSupplierImpl<SideUiStateProvider> mSideUiStateProviderSupplier =
            new OneshotSupplierImpl<>();
    private BookmarkBar mView;
    private FrameLayout mContentContainer;

    @Before
    public void setUp() {
        mShadowLooper = shadowOf(Looper.getMainLooper());

        mModel = FakeBookmarkModel.createModel();
        mDesktopFolderId = mModel.getDesktopFolderId();
        mProfileSupplier = ObservableSuppliers.createMonotonic(mProfile);
        BookmarkBarSceneLayerJni.setInstanceForTesting(mBookmarkBarSceneLayerJniMock);
        ResourceFactoryJni.setInstanceForTesting(mResourceFactoryJniMock);

        when(mFaviconHelperJni.init()).thenReturn(1L);
        when(mResourceManager.getBitmapDynamicResourceLoader()).thenReturn(mDynamicResourceLoader);

        setupLayoutManagerMock();

        BookmarkModel.setInstanceForTesting(mModel);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJni);
        ImageServiceBridgeJni.setInstanceForTesting(mImageServiceBridgeJni);

        onActivity(this::createCoordinator);
        SideUiSpecs sideUiSpecs = new SideUiSpecs(100, 200);
        when(mSideUiStateProvider.getCurrentSideUiSpecs()).thenReturn(sideUiSpecs);
    }

    @SuppressWarnings("unchecked") // Raw CompositorModelChangeProcessor mock.
    private void setupLayoutManagerMock() {
        when(mLayoutManager.createCompositorMCP(any(), any(), any())).thenReturn(mChangeProcessor);
    }

    private BookmarkId addItemToDesktopFolder(String title) {
        final int index = mModel.getChildCount(mDesktopFolderId);
        return mModel.addBookmark(mDesktopFolderId, index, title, GURL.emptyGURL());
    }

    private void assertItemRenderedAtIndex(BookmarkId itemId, int index) {
        final var item = mModel.getBookmarkById(itemId);
        assertNotNull(item);

        final var renderedItem = (BookmarkBarButton) mItemsContainer.getChildAt(index);
        assertNotNull(renderedItem);
        assertEquals(item.getTitle(), renderedItem.getTitleForTesting());
    }

    private void assertItemsRenderedCount(int count) {
        // NOTE: Use `Criteria` rather than `Assert` to allow polling via `CriteriaHelper`.
        Criteria.checkThat(mItemsContainer.getChildCount(), equalTo(count));
    }

    private void createCoordinator(Activity activity) {
        createCoordinator(activity, ObservableSuppliers.alwaysNull());
    }

    private void createCoordinator(
            Activity activity, NullableObservableSupplier<Tab> currentTabSupplier) {
        final var contentView = new CoordinatorLayoutForPointer(activity, /* attrs= */ null);
        activity.setContentView(contentView);

        final var viewStub = new ViewStub(activity, R.layout.bookmark_bar);
        viewStub.setOnInflateListener(
                (stub, view) -> {
                    mView = (BookmarkBar) view;
                    mContentContainer = mView.findViewById(R.id.bookmark_bar_content_container);
                });
        contentView.addView(viewStub, new LayoutParams(MATCH_PARENT, WRAP_CONTENT));

        // NOTE: `viewStub` inflation occurs during coordinator construction.
        mView = null;
        mCoordinator =
                new BookmarkBarCoordinator(
                        activity,
                        mWindowAndroid,
                        /* chromeAndroidTaskSupplier= */ new OneshotSupplierImpl<>(),
                        mActivityLifecycleDispatcher,
                        mLayoutManager,
                        mLayoutManagerRequestUpdate,
                        mFullscreenManager,
                        mResourceManager,
                        mBrowserControlsStateProvider,
                        mHeightChangeCallback,
                        mProfileSupplier,
                        viewStub,
                        mCurrentTab,
                        mBookmarkOpener,
                        ObservableSuppliers.createNonNull(mBookmarkManagerOpener),
                        mTopControlsStacker,
                        currentTabSupplier,
                        mTopUiThemeColorProvider,
                        mSideUiStateProviderSupplier,
                        mTabObscuringHandler,
                        () -> mModalDialogManager,
                        () -> mSnackbarManager,
                        ObservableSuppliers.createNonNull(false));

        assertNotNull("Verify view stub inflation during construction.", mView);

        mItemsContainer = mView.findViewById(R.id.bookmark_bar_items_container);
        assertNotNull("Verify items container existence.", mItemsContainer);

        mOverflowButton = mView.findViewById(R.id.bookmark_bar_overflow_button);
        assertNotNull("Verify overflow button existence.", mOverflowButton);
    }

    private void moveItemToDesktopFolderAtIndex(BookmarkId itemId, int index) {
        mModel.moveBookmark(itemId, mDesktopFolderId, index);
    }

    private void removeItem(BookmarkId itemId) {
        mModel.deleteBookmark(itemId);
    }

    private void setItemTitle(BookmarkId itemId, @Nullable String title) {
        mModel.setBookmarkTitle(itemId, title);
    }

    private List<BookmarkId> setItemsWithinDesktopFolder(List<String> titles) {
        final List<BookmarkId> itemIds = new ArrayList<>();
        mModel.performExtensiveBookmarkChanges(
                () -> {
                    mModel.getChildIds(mDesktopFolderId).stream().forEach(this::removeItem);
                    titles.stream().map(this::addItemToDesktopFolder).forEach(itemIds::add);
                });
        return itemIds;
    }

    private void onActivity(ActivityAction<TestActivity> callback) {
        mActivityScenarioRule.getScenario().onActivity(callback);
    }

    @Test
    public void testConstructorWhenTopControlOffsetIsNonZero() {
        testConstructor(/* topControlOffset= */ -1);
    }

    @Test
    public void testConstructorWhenTopControlOffsetIsZero() {
        testConstructor(/* topControlOffset= */ 0);
    }

    private void testConstructor(int topControlOffset) {
        // Initialize browser controls manager and top controls stacker.
        final int topControlsHeight = 1;
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.BOOKMARK_BAR))
                .thenReturn(topControlsHeight);
        when(mBrowserControlsStateProvider.getTopControlOffset()).thenReturn(topControlOffset);

        // Invoke constructor.
        onActivity(this::createCoordinator);

        assertEquals(
                "Verify view top margin.",
                topControlsHeight,
                ((MarginLayoutParams) mView.getLayoutParams()).topMargin);

        assertEquals(
                "Verify view visibility.",
                topControlOffset == 0 ? View.VISIBLE : View.GONE,
                mView.getVisibility());
    }

    @Test
    public void testOnBookmarkBarHeightChanged() {
        // Verify initial state. Height is read from minHeight and hairline's height.
        assertEquals("Verify initial state.", 43, mCoordinator.getTopControlHeight());

        // NOTE: the `mHeightChangeCallback` is expected to have been registered for observation
        // during `mCoordinator` construction and notified of initial height via posted task.
        onActivity(
                activity -> {
                    verify(mHeightChangeCallback).onResult(null);
                });

        // Verify state after height-changing layout.
        final var rect = new Rect(1, 2, 3, 4);
        clearInvocations(mHeightChangeCallback);
        mView.layout(rect.left, rect.top, rect.right, rect.bottom);
        mContentContainer.layout(rect.left, rect.top, rect.right, rect.bottom);
        assertEquals(
                "Verify state after height-changing layout.",
                rect.height() + 1,
                mCoordinator.getTopControlHeight());
        verify(mHeightChangeCallback).onResult(null);

        // Verify state after height-consistent layout.
        rect.top += 1;
        rect.bottom += 1;
        mContentContainer.layout(rect.left, rect.top, rect.right, rect.bottom);
        assertEquals(
                "Verify state after height-consistent layout.",
                rect.height() + 1,
                mCoordinator.getTopControlHeight());
        verifyNoMoreInteractions(mHeightChangeCallback);
    }

    @Test
    public void testOnBookmarkBarItemAdded() {
        onActivity(
                activity -> {
                    assertItemsRenderedCount(0);
                    final var itemId = addItemToDesktopFolder("Item 1");
                    ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                    assertItemsRenderedCount(1);
                    assertItemRenderedAtIndex(itemId, 0);
                });
    }

    @Test
    public void testOnBookmarkBarItemMoved() {
        onActivity(
                activity -> {
                    // Set up.
                    final var itemIds = setItemsWithinDesktopFolder(List.of("Item 1", "Item 2"));
                    ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                    assertItemsRenderedCount(2);
                    assertItemRenderedAtIndex(itemIds.get(0), 0);
                    assertItemRenderedAtIndex(itemIds.get(1), 1);

                    // Test case.
                    moveItemToDesktopFolderAtIndex(itemIds.get(1), 0);
                    ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                    assertItemsRenderedCount(2);
                    assertItemRenderedAtIndex(itemIds.get(1), 0);
                    assertItemRenderedAtIndex(itemIds.get(0), 1);
                });
    }

    @Test
    public void testOnBookmarkBarItemRemoved() {
        onActivity(
                activity -> {
                    // Set up.
                    final var itemIds = setItemsWithinDesktopFolder(List.of("Item 1", "Item 2"));
                    ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                    assertItemsRenderedCount(2);
                    assertItemRenderedAtIndex(itemIds.get(0), 0);
                    assertItemRenderedAtIndex(itemIds.get(1), 1);

                    // Test case.
                    removeItem(itemIds.get(0));
                    ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                    assertItemsRenderedCount(1);
                    assertItemRenderedAtIndex(itemIds.get(1), 0);
                });
    }

    @Test
    public void testOnBookmarkBarItemUpdated() {
        onActivity(
                activity -> {
                    // Set up.
                    assertItemsRenderedCount(0);
                    final var itemId = addItemToDesktopFolder("Item 1");
                    ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                    assertItemsRenderedCount(1);
                    assertItemRenderedAtIndex(itemId, 0);

                    // Test case.
                    setItemTitle(itemId, "Item 1 (Updated)");
                    ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                    assertItemsRenderedCount(1);
                    assertItemRenderedAtIndex(itemId, 0);
                });
    }

    @Test
    public void testOnBookmarkBarItemsChanged() {
        onActivity(
                activity -> {
                    // Set up.
                    var itemIds = setItemsWithinDesktopFolder(List.of("Item 1", "Item 2"));
                    ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                    assertItemsRenderedCount(2);
                    assertItemRenderedAtIndex(itemIds.get(0), 0);
                    assertItemRenderedAtIndex(itemIds.get(1), 1);

                    // Test case.
                    itemIds = setItemsWithinDesktopFolder(List.of("Item 3", "Item 4"));
                    ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                    assertItemsRenderedCount(2);
                    assertItemRenderedAtIndex(itemIds.get(0), 0);
                    assertItemRenderedAtIndex(itemIds.get(1), 1);
                });
    }

    @Test
    public void testOnItemsOverflowChanged() {
        onActivity(
                activity -> {
                    // Test case: empty state.
                    final var count = new AtomicInteger();
                    assertItemsRenderedCount(count.get());
                    assertEquals(View.INVISIBLE, mOverflowButton.getVisibility());

                    // Test case: minimally-populated state.
                    addItemToDesktopFolder("" + count.incrementAndGet());
                    ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                    assertItemsRenderedCount(count.get());
                    assertEquals(View.INVISIBLE, mOverflowButton.getVisibility());

                    // Test case: populated-to-overflow state.
                    final var id = new AtomicReference<BookmarkId>();
                    CriteriaHelper.pollUiThreadForJUnit(
                            () -> {
                                id.set(addItemToDesktopFolder("" + count.incrementAndGet()));
                                ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                                assertItemsRenderedCount(count.get() - 1);
                                assertEquals(View.VISIBLE, mOverflowButton.getVisibility());
                            });

                    // Test case: maximally-populated state.
                    removeItem(id.get());
                    ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                    assertItemsRenderedCount(count.decrementAndGet());
                    assertEquals(View.INVISIBLE, mOverflowButton.getVisibility());
                });
    }

    @Test
    public void testOnProfileChanged() {
        onActivity(
                activity -> {
                    // Set up.
                    var itemIds = setItemsWithinDesktopFolder(List.of("Item 1", "Item 2"));
                    ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                    assertItemsRenderedCount(2);
                    assertItemRenderedAtIndex(itemIds.get(0), 0);
                    assertItemRenderedAtIndex(itemIds.get(1), 1);

                    // Test case: profile w/ populated model.
                    FakeBookmarkModel newModel = FakeBookmarkModel.createModel();
                    mModel = newModel;
                    mDesktopFolderId = mModel.getDesktopFolderId();
                    itemIds = setItemsWithinDesktopFolder(List.of("Item 3", "Item 4"));
                    BookmarkModel.setInstanceForTesting(mModel);
                    mProfileSupplier.set(mOtherProfile);
                    ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
                    assertItemsRenderedCount(2);
                    assertItemRenderedAtIndex(itemIds.get(0), 0);
                    assertItemRenderedAtIndex(itemIds.get(1), 1);
                });
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testOnTopControlsHeightChanged() {
        // Initialize browser controls manager. Bookmark bar start height is 42.
        int topControlsHeight = 43;
        when(mBrowserControlsStateProvider.getTopControlsHeight()).thenReturn(topControlsHeight);
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.BOOKMARK_BAR))
                .thenReturn(0);

        mCoordinator.onTopControlLayerHeightChanged(
                mBrowserControlsStateProvider.getTopControlsHeight(),
                mBrowserControlsStateProvider.getTopControlsMinHeight());

        assertEquals(
                "Verify view top margin.",
                0,
                ((MarginLayoutParams) mView.getLayoutParams()).topMargin);

        topControlsHeight = 53;
        when(mBrowserControlsStateProvider.getTopControlsHeight()).thenReturn(topControlsHeight);
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.BOOKMARK_BAR))
                .thenReturn(10);

        mCoordinator.onTopControlLayerHeightChanged(
                mBrowserControlsStateProvider.getTopControlsHeight(),
                mBrowserControlsStateProvider.getTopControlsMinHeight());

        assertEquals(
                "Verify view top margin.",
                10,
                ((MarginLayoutParams) mView.getLayoutParams()).topMargin);
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testOnTopControlsOffsetChanged() {
        // Initialize browser controls manager.
        final var topControlOffset = new AtomicInteger(-1);
        when(mBrowserControlsStateProvider.getTopControlOffset())
                .thenAnswer(invocation -> topControlOffset.get());

        // Simulate top controls offset changed to non-zero value.
        verify(mBrowserControlsStateProvider).addObserver(mBrowserControlsObserverCaptor.capture());
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(
                        mBrowserControlsStateProvider.getTopControlOffset(),
                        mBrowserControlsStateProvider.getTopControlsMinHeightOffset(),
                        /* topControlsMinHeightChanged= */ false,
                        mBrowserControlsStateProvider.getBottomControlOffset(),
                        mBrowserControlsStateProvider.getBottomControlsMinHeightOffset(),
                        /* bottomControlsMinHeightChanged= */ false,
                        /* requestNewFrame= */ false,
                        /* isVisibilityForced= */ false);

        assertEquals(
                "Verify view visibility after top controls offset changed to non-zero value.",
                View.GONE,
                mView.getVisibility());

        // Simulate top controls offset changed to zero value.
        topControlOffset.set(0);
        mBrowserControlsObserverCaptor
                .getValue()
                .onControlsOffsetChanged(
                        mBrowserControlsStateProvider.getTopControlOffset(),
                        mBrowserControlsStateProvider.getTopControlsMinHeightOffset(),
                        /* topControlsMinHeightChanged= */ false,
                        mBrowserControlsStateProvider.getBottomControlOffset(),
                        mBrowserControlsStateProvider.getBottomControlsMinHeightOffset(),
                        /* bottomControlsMinHeightChanged= */ false,
                        /* requestNewFrame= */ false,
                        /* isVisibilityForced= */ false);

        assertEquals(
                "Verify view visibility after top controls offset changed to zero value.",
                View.VISIBLE,
                mView.getVisibility());
    }

    @Test
    public void testUpdateBackgroundColor_SetsModelProperties_Incognito() {
        PropertyModel bookmarkBarModel = mCoordinator.getModelForTesting();

        when(mCurrentTab.isIncognito()).thenReturn(true);
        when(mTopUiThemeColorProvider.getToolbarBackgroundColor(mCurrentTab))
                .thenReturn(Color.BLACK);

        // The expected colors in incognito.
        @ColorInt
        int expectedDarkHairline =
                ContextCompat.getColor(mView.getContext(), R.color.divider_color_light);

        ColorStateList expectedLightTint =
                mView.getContext().getColorStateList(R.color.default_icon_color_light_tint_list);

        mCoordinator.updateBackgroundColor(mCurrentTab);

        // Verify the incognito colors.
        assertEquals(
                "Hairline color should be set to the dark divider color.",
                expectedDarkHairline,
                bookmarkBarModel.get(BookmarkBarProperties.HAIRLINE_COLOR));
        assertEquals(
                "Divider color should be set to the dark divider color.",
                expectedDarkHairline,
                bookmarkBarModel.get(BookmarkBarProperties.DIVIDER_COLOR));
        assertEquals(
                "Overflow tint should be set to the light tint.",
                expectedLightTint,
                bookmarkBarModel.get(BookmarkBarProperties.OVERFLOW_BUTTON_TINT_LIST));
    }

    @Test
    public void testUpdateBackgroundColor_SetsModelProperties_RegularLightTheme() {
        PropertyModel bookmarkBarModel = mCoordinator.getModelForTesting();

        // Simulate being on a regular light theme tab (BrandedColorScheme.APP_DEFAULT).
        when(mCurrentTab.isIncognito()).thenReturn(false);
        when(mTopUiThemeColorProvider.getToolbarBackgroundColor(mCurrentTab))
                .thenReturn(Color.WHITE);

        // The expected colors for the regular light theme.
        @ColorInt
        int expectedDarkHairline =
                ThemeUtils.getToolbarHairlineColor(
                        mView.getContext(), Color.WHITE, /* isIncognito= */ false);
        ColorStateList expectedDarkTint =
                mView.getContext().getColorStateList(R.color.default_icon_color_tint_list);

        mCoordinator.updateBackgroundColor(mCurrentTab);

        // Verify the colors for the regular light theme mode.
        assertEquals(
                "Hairline color should be set for regular light theme.",
                expectedDarkHairline,
                bookmarkBarModel.get(BookmarkBarProperties.HAIRLINE_COLOR));
        assertEquals(
                "Divider color should be set for regular light theme.",
                expectedDarkHairline,
                bookmarkBarModel.get(BookmarkBarProperties.DIVIDER_COLOR));
        assertEquals(
                "Overflow tint should be set for regular light theme.",
                expectedDarkTint,
                bookmarkBarModel.get(BookmarkBarProperties.OVERFLOW_BUTTON_TINT_LIST));
    }

    @Test
    public void testOffsetTags_ControlsAtTop() {
        doReturn(ControlsPosition.TOP).when(mBrowserControlsStateProvider).getControlsPosition();
        mCoordinator.updateOffsetTag(new BrowserControlsOffsetTagsInfo());
        assertNotNull(
                mCoordinator
                        .getBookmarkBarSceneLayerModelForTesting()
                        .get(BookmarkBarSceneLayerProperties.OFFSET_TAG));

        mCoordinator.updateOffsetTag(null);
        assertNull(
                mCoordinator
                        .getBookmarkBarSceneLayerModelForTesting()
                        .get(BookmarkBarSceneLayerProperties.OFFSET_TAG));
    }

    @Test
    public void testOffsetTags_ControlsAtBottom() {
        doReturn(ControlsPosition.BOTTOM).when(mBrowserControlsStateProvider).getControlsPosition();
        mCoordinator.updateOffsetTag(new BrowserControlsOffsetTagsInfo());
        assertNull(
                mCoordinator
                        .getBookmarkBarSceneLayerModelForTesting()
                        .get(BookmarkBarSceneLayerProperties.OFFSET_TAG));
    }

    @Test
    public void testSideUiObserver_AddAndRemove() {
        mSideUiStateProviderSupplier.set(mSideUiStateProvider);
        mShadowLooper.idle();

        verify(mSideUiStateProvider).addObserver(mSideUiObserverCaptor.capture());

        mCoordinator.destroy();
        verify(mSideUiStateProvider).removeObserver(mSideUiObserverCaptor.getValue());
    }

    @Test
    public void testSideUiObserver_MarginUpdates() {
        mSideUiStateProviderSupplier.set(mSideUiStateProvider);
        mShadowLooper.idle();

        MarginLayoutParams params = (MarginLayoutParams) mView.getLayoutParams();
        assertEquals(100, params.getMarginStart());
        assertEquals(200, params.getMarginEnd());

        verify(mSideUiStateProvider).addObserver(mSideUiObserverCaptor.capture());
        SideUiObserver observer = mSideUiObserverCaptor.getValue();

        SideUiSpecs specs =
                new SideUiSpecs(/* leftContainerWidth= */ 150, /* rightContainerWidth= */ 250);
        observer.onSideUiSpecsChangeStarted(
                specs, UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        params = (MarginLayoutParams) mView.getLayoutParams();
        assertEquals(150, params.getMarginStart());
        assertEquals(250, params.getMarginEnd());
    }

    @Test
    public void testUpdateObscured() {
        assertEquals(View.IMPORTANT_FOR_ACCESSIBILITY_YES, mView.getImportantForAccessibility());

        mCoordinator.updateObscured(/* obscureTabContent= */ true, /* obscureToolbar= */ false);
        assertEquals(View.IMPORTANT_FOR_ACCESSIBILITY_YES, mView.getImportantForAccessibility());

        mCoordinator.updateObscured(/* obscureTabContent= */ true, /* obscureToolbar= */ true);
        assertEquals(
                View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS,
                mView.getImportantForAccessibility());

        mCoordinator.updateObscured(/* obscureTabContent= */ false, /* obscureToolbar= */ false);
        assertEquals(View.IMPORTANT_FOR_ACCESSIBILITY_YES, mView.getImportantForAccessibility());
    }

    @Test
    public void testBuildMenuModelListForFolder_FolderItemHasIconTint() {
        onActivity(
                activity -> {
                    // Set up: Add a folder to the desktop folder.
                    BookmarkId folderId = mModel.addFolder(mDesktopFolderId, 0, "Subfolder");

                    // Call the method under test.
                    ModelList menuItems =
                            mCoordinator
                                    .getMediatorForTesting()
                                    .buildMenuModelListForFolder(mModel, mDesktopFolderId);

                    // Verify: Check that the folder item in the menu has the correct icon tint.
                    assertEquals(1, menuItems.size());
                    ListItem listItem = menuItems.get(0);
                    assertEquals(ListItemType.MENU_ITEM_WITH_SUBMENU, listItem.type);

                    PropertyModel itemModel = listItem.model;
                    assertNotNull(itemModel);

                    // Default tint should be set.
                    assertEquals(
                            R.color.default_icon_color_tint_list,
                            itemModel.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
                });
    }

    @Test
    public void testBuildMenuModelListForFolder_FolderItemHasIconTint_Incognito() {
        onActivity(
                activity -> {
                    // Set up: Add a folder to the desktop folder.
                    BookmarkId folderId = mModel.addFolder(mDesktopFolderId, 0, "Subfolder");

                    // Trigger theme change to incognito, which would have changed
                    // mCurrentIconTintRes.
                    mCoordinator
                            .getMediatorForTesting()
                            .onThemeChanged(/* isIncognito= */ true, BrandedColorScheme.INCOGNITO);

                    // Call the method under test.
                    ModelList menuItems =
                            mCoordinator
                                    .getMediatorForTesting()
                                    .buildMenuModelListForFolder(mModel, mDesktopFolderId);

                    // Verify: Check that the folder item in the menu still has the default icon
                    // tint instead of using mCurrentIconTintRes.
                    assertEquals(1, menuItems.size());
                    ListItem listItem = menuItems.get(0);
                    assertEquals(ListItemType.MENU_ITEM_WITH_SUBMENU, listItem.type);

                    PropertyModel itemModel = listItem.model;
                    assertNotNull(itemModel);

                    // Default tint should be set, NOT the incognito one.
                    assertEquals(
                            R.color.default_icon_color_tint_list,
                            itemModel.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
                });
    }

    @Test
    @SuppressWarnings("unchecked")
    public void testCapturesDisabledOnDesktopWhenTopControlsLocked() {
        DeviceInfo.setIsDesktopForTesting(true);
        when(mTopControlsStacker.isScrollingDisabled()).thenReturn(true);
        when(mBookmarkBarSceneLayerJniMock.init(any())).thenReturn(Mockito.mock(JniRawPtr.class));
        clearInvocations(
                mDynamicResourceLoader, mBookmarkBarSceneLayerJniMock, mLayoutManagerRequestUpdate);

        onActivity(this::createCoordinator);

        mCoordinator.setVisibility(true);
        mCoordinator.updateBackgroundColor(mCurrentTab);
        mCoordinator.handleBookmarkBarChange();

        verify(mDynamicResourceLoader, never()).registerResource(anyInt(), any());
        verify(mBookmarkBarSceneLayerJniMock, never()).showBookmarkBar(any());
        verify(mLayoutManagerRequestUpdate, never()).run();
        verify(mBookmarkBarSceneLayerJniMock, never())
                .updateBookmarkBarLayer(
                        any(), any(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(),
                        anyInt(), anyInt(), anyInt(), any());
    }

    @Test
    @SuppressWarnings("unchecked")
    @EnableFeatures(ChromeFeatureList.ANDROID_TOOLBAR_CAPTURE_ON_DESKTOP)
    public void testCapturesEnabledOnDesktopWhenOverrideFlagEnabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        when(mTopControlsStacker.isScrollingDisabled()).thenReturn(true);
        when(mBookmarkBarSceneLayerJniMock.init(any())).thenReturn(Mockito.mock(JniRawPtr.class));
        clearInvocations(
                mDynamicResourceLoader, mBookmarkBarSceneLayerJniMock, mLayoutManagerRequestUpdate);

        onActivity(this::createCoordinator);

        verify(mDynamicResourceLoader).registerResource(anyInt(), any());
        verify(mBookmarkBarSceneLayerJniMock).showBookmarkBar(any());
    }

    @Test
    public void testOnExitFullscreen_createdDuringFullscreenWithLockTopControls_doesNotAssert() {
        BrowserControlsUtils.setsSyncMinHeightWithTotalHeightForTesting(true);
        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(true);

        onActivity(this::createCoordinator);

        // With LockTopControls enabled, the coordinator must not treat itself as hidden by
        // fullscreen during construction, and exiting fullscreen must complete without tripping
        // the LockTopControls assertion.
        assertEquals(View.VISIBLE, mView.getVisibility());
        mCoordinator.onExitFullscreen(mCurrentTab);
        verify(mTopControlsStacker).requestLayerUpdateSync(false);
    }

    @Test
    public void testUpdateBackgroundColor_SkipsRedundantUpdateWhenUnchanged() {
        when(mCurrentTab.isIncognito()).thenReturn(false);
        when(mTopUiThemeColorProvider.getToolbarBackgroundColor(mCurrentTab))
                .thenReturn(Color.WHITE);
        mCoordinator.updateBackgroundColor(mCurrentTab);
        clearInvocations(mLayoutManagerRequestUpdate);

        // Switching to a tab with identical color and incognito state should be a no-op.
        mCoordinator.updateBackgroundColor(mCurrentTab);
        verify(mLayoutManagerRequestUpdate, never()).run();

        // Changing color should trigger an update.
        when(mTopUiThemeColorProvider.getToolbarBackgroundColor(mCurrentTab))
                .thenReturn(Color.LTGRAY);
        mCoordinator.updateBackgroundColor(mCurrentTab);
        verify(mLayoutManagerRequestUpdate).run();
        clearInvocations(mLayoutManagerRequestUpdate);

        // Changing incognito state with the same background color should still trigger an update.
        when(mCurrentTab.isIncognito()).thenReturn(true);
        mCoordinator.updateBackgroundColor(mCurrentTab);
        verify(mLayoutManagerRequestUpdate).run();
    }

    @Test
    @SuppressWarnings("unchecked")
    public void testHandleBookmarkBarChange_InvalidatesWithoutEagerCapture() {
        when(mBookmarkBarSceneLayerJniMock.init(any())).thenReturn(Mockito.mock(JniRawPtr.class));
        clearInvocations(
                mDynamicResourceLoader, mBookmarkBarSceneLayerJniMock, mLayoutManagerRequestUpdate);

        onActivity(this::createCoordinator);

        ArgumentCaptor<DynamicResource> resourceCaptor =
                ArgumentCaptor.forClass(DynamicResource.class);
        verify(mDynamicResourceLoader).registerResource(anyInt(), resourceCaptor.capture());
        ViewResourceAdapter adapter = (ViewResourceAdapter) resourceCaptor.getValue();

        mView.measure(
                View.MeasureSpec.makeMeasureSpec(200, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(40, View.MeasureSpec.EXACTLY));
        mView.layout(0, 0, 200, 40);

        Callback<Resource> onResourceReady = Mockito.mock(Callback.class);
        adapter.addOnResourceReadyCallback(onResourceReady);
        clearInvocations(mBookmarkBarSceneLayerJniMock, mLayoutManagerRequestUpdate);

        mCoordinator.handleBookmarkBarChange();

        verify(onResourceReady, never()).onResult(any());
        InOrder order = inOrder(mBookmarkBarSceneLayerJniMock, mLayoutManagerRequestUpdate);
        order.verify(mBookmarkBarSceneLayerJniMock)
                .updateBookmarkBarLayer(
                        any(), any(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(),
                        anyInt(), anyInt(), anyInt(), any());
        order.verify(mLayoutManagerRequestUpdate).run();

        // A single compositor resource request captures the invalidated bitmap once.
        adapter.onResourceRequested();
        adapter.onResourceRequested();
        verify(onResourceReady, times(1)).onResult(any());
    }

    @Test
    @SuppressWarnings("unchecked")
    public void testOnLayoutChange_UpdatesSnapshotOffsetsBeforeWidthChangeCapture() {
        when(mBookmarkBarSceneLayerJniMock.init(any())).thenReturn(Mockito.mock(JniRawPtr.class));
        onActivity(this::createCoordinator);
        clearInvocations(mBookmarkBarSceneLayerJniMock, mLayoutManagerRequestUpdate);

        mContentContainer.setPadding(12, 6, 0, 0);
        mCoordinator.onLayoutChange(mContentContainer, 0, 0, 200, 40, 0, 0, 100, 40);

        InOrder order = inOrder(mBookmarkBarSceneLayerJniMock, mLayoutManagerRequestUpdate);
        order.verify(mBookmarkBarSceneLayerJniMock)
                .updateBookmarkBarLayer(
                        any(), any(), anyInt(), anyInt(), anyInt(), eq(200), anyInt(), eq(12),
                        eq(6), anyInt(), anyInt(), any());
        order.verify(mLayoutManagerRequestUpdate).run();
    }

    @Test
    public void testConstructor_UpdatesBackgroundColorOnceForInitialTab() {
        when(mCurrentTab.isIncognito()).thenReturn(false);
        when(mTopUiThemeColorProvider.getToolbarBackgroundColor(mCurrentTab))
                .thenReturn(Color.WHITE);
        clearInvocations(mTopUiThemeColorProvider);

        onActivity(
                activity ->
                        createCoordinator(
                                activity, ObservableSuppliers.createNonNull(mCurrentTab)));

        verify(mTopUiThemeColorProvider, times(1)).getToolbarBackgroundColor(mCurrentTab);
    }
}
