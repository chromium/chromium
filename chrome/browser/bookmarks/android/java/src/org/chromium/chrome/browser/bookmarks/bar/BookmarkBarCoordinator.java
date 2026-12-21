// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks.bar;

import static android.view.View.INVISIBLE;
import static android.view.View.VISIBLE;

import static org.chromium.ui.accessibility.KeyboardFocusUtil.setFocus;
import static org.chromium.ui.accessibility.KeyboardFocusUtil.setFocusOnFirstFocusableDescendant;

import android.app.Activity;
import android.content.Context;
import android.content.res.ColorStateList;
import android.transition.ChangeBounds;
import android.transition.Fade;
import android.transition.Transition;
import android.util.Pair;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;
import android.widget.FrameLayout;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;
import androidx.core.content.ContextCompat;
import androidx.recyclerview.widget.DefaultItemAnimator;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpener;
import org.chromium.chrome.browser.bookmarks.BookmarkOpener;
import org.chromium.chrome.browser.bookmarks.R;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarVisibilityProvider.BookmarkBarVisibilityObserver;
import org.chromium.chrome.browser.browser_controls.BrowserControlsOffsetTagsInfo;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.browser_controls.TopControlLayer;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlType;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlVisibility;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.FullscreenOptions;
import org.chromium.chrome.browser.layouts.CompositorModelChangeProcessor;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.TopResumedActivityChangedObserver;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.CurrentTabObserver;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObscuringHandler;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.theme.ThemeUtils;
import org.chromium.chrome.browser.theme.TopUiThemeColorProvider;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.chrome.browser.ui.side_ui.ViewMarginAdjusterForSideUi;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.browser_ui.widget.ViewResourceFrameLayout;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.resources.ResourceManager;
import org.chromium.ui.resources.dynamics.ViewResourceAdapter;

import java.util.Set;
import java.util.function.Supplier;

/** Coordinator for the bookmark bar which provides users with bookmark access from top chrome. */
@NullMarked
public class BookmarkBarCoordinator
        implements TopControlLayer,
                BookmarkBarVisibilityObserver,
                View.OnLayoutChangeListener,
                BrowserControlsStateProvider.Observer,
                FullscreenManager.Observer,
                TopResumedActivityChangedObserver,
                TabObscuringHandler.Observer {

    private final Context mContext;
    private final ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    private final SimpleRecyclerViewAdapter mItemsAdapter;
    private final BookmarkBarItemsLayoutManager mBookmarkBarItemsLayoutManager;
    private final BookmarkButtonItemAnimator mItemAnimator;
    private final RecyclerView mItemsContainer;
    private final BookmarkBarMediator mMediator;
    private final BookmarkBar mView;
    private final FrameLayout mContentContainer;
    private final BookmarkBarAdjusterForSideUi mSideUiObserver;
    private @Nullable SideUiStateProvider mSideUiStateProvider;
    private final TopControlsStacker mTopControlsStacker;
    private final TabObscuringHandler mTabObscuringHandler;
    private final Callback<@Nullable Void> mHeightChangeCallback;
    private final Runnable mRequestUpdate;
    private final BrowserControlsStateProvider mBrowserControlsStateProvider;
    private final ViewResourceFrameLayout mViewResourceFrameLayout;
    private final ViewResourceAdapter mViewResourceAdapter;
    private final ResourceManager mResourceManager;
    private final BookmarkBarSceneLayer mBookmarkBarSceneLayer;
    private final PropertyModel mBookmarkBarSceneLayerModel;
    private final CompositorModelChangeProcessor mChangeProcessor;
    private final FullscreenManager mFullscreenManager;
    private boolean mIsResourceRegistered;
    private final CurrentTabObserver mCurrentTabObserver;
    private final TopUiThemeColorProvider mTopUiThemeColorProvider;
    private final int mHairlineHeight;

    /** The PropertyModel for the main BookmarkBar view. */
    private final PropertyModel mModel;

    // Tracks whether or not the bookmark bar should be shown at all. We keep this state in addition
    // to setting visibility directly on |mView| because we need to differentiate the Android
    // widgets from the bookmark bar in general.
    private boolean mShouldBookmarkBarBeShown;
    private boolean mIsInFullscreenMode;

    // Represents the latest non-zero height for the Android view.
    private int mContentHeight;

    private final int mDefaultUnobscuredImportantForAccessibility;
    private boolean mIsObscured;
    // Tracks the last applied toolbar background color and incognito state to skip redundant
    // background and scene layer updates across tab switches.
    private boolean mHasInitializedBackgroundColor;
    private @ColorInt int mPreviousBackgroundColor;
    private boolean mPreviousIncognitoState;

    /**
     * Constructs the bookmark bar coordinator.
     *
     * @param activity The activity which is hosting the bookmark bar.
     * @param windowAndroid The window of the activity which is hosting the bookmark bar.
     * @param chromeAndroidTaskSupplier Supplies the activity's task, which owns the controllers.
     * @param activityLifecycleDispatcher The activity lifecycle observer for window focus changes.
     * @param layoutManager LayoutManager to add SceneLayer to and bind model to.
     * @param requestUpdate Runnable to request an update for the layout manager and cc layers.
     * @param fullscreenManager FullScreenManager that can be observed for hiding scene layers.
     * @param resourceManager The resource manager for providing resources to C++ layers.
     * @param browserControlsStateProvider The state provider for browser controls.
     * @param heightChangeCallback A callback to notify owner of bookmark bar height changes.
     * @param profileSupplier Used to access the active user profile.
     * @param viewStub The stub used to inflate the bookmark bar.
     * @param currentTab The current tab if it exists.
     * @param bookmarkOpener Used to open bookmarks.
     * @param bookmarkManagerOpenerSupplier Used to open the bookmark manager.
     * @param topControlsStacker TopControlsStacker to manage the view's y-offset.
     * @param currentTabSupplier Used to observe or retrieve the active tab.
     * @param topUiThemeColorProvider Provider for theme colors to match background color.
     * @param sideUiStateProviderSupplier Used to access the {@link SideUiStateProvider}.
     * @param tabObscuringHandler Handler for tab obscuring state.
     * @param modalDialogManagerSupplier Used to display modal dialogs.
     * @param snackbarManagerSupplier Used to display snackbar notifications.
     * @param xrSpaceModeObservableSupplier Used to check if currently in XR full space mode.
     */
    public BookmarkBarCoordinator(
            Activity activity,
            ActivityWindowAndroid windowAndroid,
            OneshotSupplier<ChromeAndroidTask> chromeAndroidTaskSupplier,
            ActivityLifecycleDispatcher activityLifecycleDispatcher,
            LayoutManager layoutManager,
            Runnable requestUpdate,
            FullscreenManager fullscreenManager,
            ResourceManager resourceManager,
            BrowserControlsStateProvider browserControlsStateProvider,
            Callback<@Nullable Void> heightChangeCallback,
            MonotonicObservableSupplier<Profile> profileSupplier,
            ViewStub viewStub,
            @Nullable Tab currentTab,
            BookmarkOpener bookmarkOpener,
            MonotonicObservableSupplier<BookmarkManagerOpener> bookmarkManagerOpenerSupplier,
            TopControlsStacker topControlsStacker,
            NullableObservableSupplier<Tab> currentTabSupplier,
            TopUiThemeColorProvider topUiThemeColorProvider,
            OneshotSupplier<SideUiStateProvider> sideUiStateProviderSupplier,
            TabObscuringHandler tabObscuringHandler,
            Supplier<ModalDialogManager> modalDialogManagerSupplier,
            Supplier<@Nullable SnackbarManager> snackbarManagerSupplier,
            NonNullObservableSupplier<Boolean> xrSpaceModeObservableSupplier) {
        mContext = activity;
        mRequestUpdate = requestUpdate;
        mTabObscuringHandler = tabObscuringHandler;
        mTabObscuringHandler.addObserver(this);
        mResourceManager = resourceManager;
        mTopControlsStacker = topControlsStacker;
        mFullscreenManager = fullscreenManager;
        mFullscreenManager.addObserver(this);
        mActivityLifecycleDispatcher = activityLifecycleDispatcher;
        mActivityLifecycleDispatcher.register(this);

        mContentHeight =
                mContext.getResources().getDimensionPixelSize(R.dimen.bookmark_bar_min_height);
        mHairlineHeight =
                ChromeFeatureList.sToolbarProgressBarRefactor.isEnabled()
                        ? 0
                        : mContext.getResources()
                                .getDimensionPixelSize(R.dimen.toolbar_hairline_height);

        // The Bookmark Bar may first be turned on (or recreated during a config change) while in
        // fullscreen mode, in which case we want its initial state to be hidden unless
        // LockTopControls is enabled (matching onEnterFullscreen/onExitFullscreen).
        mIsInFullscreenMode =
                fullscreenManager.getPersistentFullscreenMode()
                        && !BrowserControlsUtils.doSyncMinHeightWithTotalHeightV2(mContext);

        // Inflate the Bookmark Bar. The bar is a ViewStub which contains a container to hold all
        // the content of the Bookmark Bar, and a hairline footer.
        mView = (BookmarkBar) viewStub.inflate();
        if (ChromeFeatureList.sToolbarProgressBarRefactor.isEnabled()) {
            View hairline = mView.findViewById(R.id.bookmark_bar_hairline);
            if (hairline != null) hairline.setVisibility(View.GONE);
        }
        mContentContainer = mView.findViewById(R.id.bookmark_bar_content_container);
        mSideUiObserver = new BookmarkBarAdjusterForSideUi(mView);
        sideUiStateProviderSupplier.onAvailable(
                (sideUiStateProvider) -> {
                    mSideUiStateProvider = sideUiStateProvider;
                    mSideUiStateProvider.addObserver(mSideUiObserver);

                    // BookmarkBarCoordinator is created lazily, therefore may miss the latest
                    // SideUi changes. Update the bar UI with the current SideUiSpecs.
                    mSideUiObserver.updateMarginsForSideUi(
                            sideUiStateProvider.getCurrentSideUiSpecs());
                });

        // The content container contains the tightly-wrapper ViewResourceFrameLayout for snapshots.
        mViewResourceFrameLayout =
                mContentContainer.findViewById(R.id.bookmark_bar_view_resource_frame_layout);
        mViewResourceAdapter = mViewResourceFrameLayout.getResourceAdapter();
        registerResource();

        mHeightChangeCallback = heightChangeCallback;
        mContentContainer.addOnLayoutChangeListener(this);
        mShouldBookmarkBarBeShown = true;

        mBrowserControlsStateProvider = browserControlsStateProvider;
        mBrowserControlsStateProvider.addObserver(this);

        // Bind view/model for 'All Bookmarks' button.
        final var allBookmarksButtonModel =
                new PropertyModel.Builder(BookmarkBarButtonProperties.ALL_KEYS).build();
        PropertyModelChangeProcessor.create(
                allBookmarksButtonModel,
                mViewResourceFrameLayout.findViewById(R.id.bookmark_bar_all_bookmarks_button),
                BookmarkBarButtonViewBinder::bind);

        // Bind adapter/model and initialize view for bookmark bar items.
        final var itemsModel = new ModelList();
        mItemsAdapter = new SimpleRecyclerViewAdapter(itemsModel);
        mItemsAdapter.registerType(
                BookmarkBarUtils.ViewType.ITEM,
                this::inflateBookmarkBarButton,
                BookmarkBarButtonViewBinder::bind);
        mItemsContainer = mViewResourceFrameLayout.findViewById(R.id.bookmark_bar_items_container);
        mItemsContainer.setAdapter(mItemsAdapter);
        mBookmarkBarItemsLayoutManager = new BookmarkBarItemsLayoutManager(activity);
        mBookmarkBarItemsLayoutManager.setItemWidthConstraints(
                activity.getResources().getDimensionPixelSize(R.dimen.bookmark_bar_item_min_width),
                activity.getResources().getDimensionPixelSize(R.dimen.bookmark_bar_item_max_width));
        mItemsContainer.setLayoutManager(mBookmarkBarItemsLayoutManager);

        // NOTE: Scrolling isn't supported and items rarely change so item view caching is disabled.
        mItemAnimator = new BookmarkButtonItemAnimator(this::handleBookmarkBarChange);
        mItemsContainer
                .getRecycledViewPool()
                .setMaxRecycledViews(BookmarkBarUtils.ViewType.ITEM, 0);
        mItemsContainer.setItemViewCacheSize(0);
        mItemsContainer.setItemAnimator(mItemAnimator);

        Supplier<Pair<Integer, Integer>> controlsHeightSupplier =
                () ->
                        new Pair<>(
                                mBrowserControlsStateProvider.getTopControlsHeight(),
                                mBrowserControlsStateProvider.getBottomControlsHeight());

        BookmarkBarPopupCoordinator popupCoordinator =
                new BookmarkBarPopupCoordinator(activity, mView, controlsHeightSupplier);

        // Bind view/model for bookmark bar and instantiate mediator.
        final var model = new PropertyModel.Builder(BookmarkBarProperties.ALL_KEYS).build();
        mModel = model;
        mMediator =
                new BookmarkBarMediator(
                        activity,
                        windowAndroid,
                        chromeAndroidTaskSupplier,
                        allBookmarksButtonModel,
                        itemsModel,
                        mBookmarkBarItemsLayoutManager,
                        mModel,
                        profileSupplier,
                        currentTabSupplier,
                        bookmarkOpener,
                        bookmarkManagerOpenerSupplier,
                        snackbarManagerSupplier,
                        modalDialogManagerSupplier,
                        mItemsContainer,
                        mView,
                        popupCoordinator,
                        xrSpaceModeObservableSupplier);
        PropertyModelChangeProcessor.create(model, mView, BookmarkBarViewBinder::bind);

        // All dimensions and offsets require the first layout pass to complete, so don't set here.
        // Do not set visibility to true by default in case we are in web fullscreen mode.
        mBookmarkBarSceneLayer = new BookmarkBarSceneLayer(mResourceManager);
        updateSceneLayerVisibility();
        mBookmarkBarSceneLayerModel =
                new PropertyModel.Builder(BookmarkBarSceneLayerProperties.ALL_KEYS)
                        .with(
                                BookmarkBarSceneLayerProperties.RESOURCE_ID,
                                mViewResourceFrameLayout.getId())
                        .with(BookmarkBarSceneLayerProperties.HAIRLINE_HEIGHT, mHairlineHeight)
                        .build();

        // Create a CurrentTabObserver to update the background color as it changes.
        Callback<@Nullable Tab> visibleTabObserver =
                (tab) -> {
                    if (tab == null) return;
                    updateBackgroundColor(tab);
                };
        mTopUiThemeColorProvider = topUiThemeColorProvider;
        mCurrentTabObserver =
                new CurrentTabObserver(
                        currentTabSupplier,
                        new TabObserver() {
                            @Override
                            public void onContentChanged(Tab tab) {
                                updateBackgroundColor(tab);
                            }

                            @Override
                            public void onDidChangeThemeColor(Tab tab, int color) {
                                updateBackgroundColor(tab);
                            }
                        },
                        visibleTabObserver);
        mCurrentTabObserver.triggerWithCurrentTab();

        mChangeProcessor =
                layoutManager.createCompositorMCP(
                        mBookmarkBarSceneLayerModel,
                        mBookmarkBarSceneLayer,
                        BookmarkBarSceneLayer::bind);

        mTopControlsStacker.addControl(this);

        mMediator.setTopMargin(
                mTopControlsStacker.getHeightFromLayerToTop(TopControlType.BOOKMARK_BAR));

        mDefaultUnobscuredImportantForAccessibility = mView.getImportantForAccessibility();

        // Initialize Android widget visibility to match the current screen state.
        updateAndroidWidgetVisibility();
    }

    /** Destroys the bookmark bar coordinator. */
    public void destroy() {
        mTabObscuringHandler.removeObserver(this);
        // Stop all pending animations and remove animator to stop any running async update calls.
        if (mItemsContainer != null) {
            mItemsContainer.setItemAnimator(null);
            if (mItemAnimator != null) {
                mItemAnimator.destroy();
            }
        }
        if (mSideUiStateProvider != null && mSideUiObserver != null) {
            mSideUiStateProvider.removeObserver(mSideUiObserver);
        }

        mTopControlsStacker.removeControl(this);
        mItemsAdapter.destroy();
        mMediator.destroy();
        mChangeProcessor.destroy();
        mCurrentTabObserver.destroy();
        mContentContainer.removeOnLayoutChangeListener(this);
        mBrowserControlsStateProvider.removeObserver(this);
        mFullscreenManager.removeObserver(this);
        mActivityLifecycleDispatcher.unregister(this);
        if (mIsResourceRegistered) unregisterResource();
        mBookmarkBarSceneLayer.setVisibility(false);
        mBookmarkBarSceneLayer.destroy();
    }

    private boolean isCapturingDisabled() {
        return DeviceInfo.isDesktop()
                && !ChromeFeatureList.sAndroidToolbarCaptureOnDesktop.isEnabled()
                && mTopControlsStacker.isScrollingDisabled();
    }

    private void registerResource() {
        if (mIsResourceRegistered || isCapturingDisabled()) return;
        mResourceManager
                .getBitmapDynamicResourceLoader()
                .registerResource(mViewResourceFrameLayout.getId(), mViewResourceAdapter);
        mIsResourceRegistered = true;
    }

    private void unregisterResource() {
        if (!mIsResourceRegistered) return;
        mViewResourceAdapter.dropCachedBitmap();
        mResourceManager
                .getBitmapDynamicResourceLoader()
                .unregisterResource(mViewResourceFrameLayout.getId());
        mIsResourceRegistered = false;
    }

    /**
     * Handles changes to the bookmarks bar that require a new snapshot for the scene layer and an
     * invalidation of the layout. This method should be called after the visible view to the user
     * has changed, such as after bookmarks are added/removed or reordered.
     */
    public void handleBookmarkBarChange() {
        if (isCapturingDisabled()) return;
        mViewResourceAdapter.invalidate(null);
        mBookmarkBarSceneLayer.updateProperties(mBookmarkBarSceneLayerModel);
        mRequestUpdate.run();
    }

    /**
     * @return Provides the scene layer that backs the snapshotting logic for the Bookmark Bar.
     */
    public BookmarkBarSceneLayer getSceneLayer() {
        return mBookmarkBarSceneLayer;
    }

    /**
     * @return Whether the Bookmark Bar is current visible to the user.
     */
    public boolean isVisible() {
        return mView != null && mView.getVisibility() == VISIBLE;
    }

    /**
     * Sets whether the Bookmark Bar should be visible to the user. This will
     * unregister/(re-)register the ViewResourceFrameLayout with the ResourceManager, but will not
     * destroy any underlying objects.
     *
     * @param isVisible Whether or not the Bookmark Bar is visible to the user.
     */
    public void setVisibility(boolean isVisible) {
        mShouldBookmarkBarBeShown = isVisible;
        updateSceneLayerVisibility();
        updateAndroidWidgetVisibility();
        if (mTopControlsStacker != null) {
            mTopControlsStacker.requestLayerUpdateSync(false);
        }

        if (!isVisible) {
            unregisterResource();
        } else {
            registerResource();
            handleBookmarkBarChange();
        }
    }

    /** Requests focus within the bookmark bar. */
    public void requestFocus() {
        if (setFocusOnFirstFocusableDescendant(
                mViewResourceFrameLayout.findViewById(R.id.bookmark_bar_items_container))) {
            // If we set focus on a bookmark in the RecyclerView of user bookmarks, we are done.
            return;
        }
        // Otherwise (there were no user bookmarks), focus on the all bookmarks button at the end.
        setFocus(mViewResourceFrameLayout.findViewById(R.id.bookmark_bar_all_bookmarks_button));
    }

    /**
     * @return Whether keyboard focus is within this view.
     */
    public boolean hasKeyboardFocus() {
        return mView.getFocusedChild() != null;
    }

    // TopControlLayer implementation:

    @Override
    public void onBrowserControlsOffsetUpdate(int layerYOffset, boolean reachRestingPosition) {
        // When we are given yOffsets, we must handle translation of the Android widgets manually.
        // See comment in {@link TopControlLayer} for full details. The yOffset is the positive
        // distance from the top of the window. The view will already be shifted by the top margin
        // amount, but we do not want to continue to adjust that because it requires a layout pass
        // and would be janky. Instead we adjust to the yOffset using translationY, and when the
        // view has reached its resting position, we can switch back to using a top margin only.
        if (!reachRestingPosition) {
            // The view is positioned at TOP_MARGIN, but it is supposed to be positioned at the
            // |layerYOffset|. If the |layerYOffset| is greater than TOP_MARGIN, this means the view
            // is currently too high on the screen and needs to shift down, and vice versa.
            mView.setTranslationY(layerYOffset - mModel.get(BookmarkBarProperties.TOP_MARGIN));
        } else {
            // Once we have reached our resting position, we only need a top margin.
            mMediator.setTopMargin(layerYOffset);
            mView.setTranslationY(0);
        }
    }

    @Override
    public @TopControlType int getTopControlType() {
        return TopControlType.BOOKMARK_BAR;
    }

    @Override
    public int getTopControlHeight() {
        return mShouldBookmarkBarBeShown ? mContentHeight + mHairlineHeight : 0;
    }

    @Override
    public int getTopControlVisibility() {
        // We always want the bookmark bar to contribute to total height if it exists, otherwise
        // we can end up in a state where we have not taken it into account (e.g. the bookmark bar
        // is toggled on while top controls are scrolled off screen, so the view is still not
        // visible, but we need an updated top controls height for when the top controls are
        // scrolled back on screen).
        // TODO(crbug.com/417238089): Possibly add way to notify stacker of visibility changes.
        return mShouldBookmarkBarBeShown
                ? TopControlVisibility.VISIBLE
                : TopControlVisibility.HIDDEN;
    }

    @Override
    public void onTopControlLayerHeightChanged(int topControlsHeight, int topControlsMinHeight) {
        // Here we are using sceneLayerHeightOffset() to align the BookmarkBar relative to the other
        // TopControls above it.
        mMediator.setTopMargin(sceneLayerHeightOffset());
        mMediator.onBrowserControlsChanged(
                topControlsHeight, mBrowserControlsStateProvider.getBottomControlsHeight());
        mBookmarkBarSceneLayerModel.set(
                BookmarkBarSceneLayerProperties.SCENE_LAYER_OFFSET_HEIGHT,
                sceneLayerHeightOffset());
    }

    @Override
    public void updateOffsetTag(@Nullable BrowserControlsOffsetTagsInfo offsetTagsInfo) {
        // The Bookmarks Bar will only be present when the control container is at the top.
        if (mBrowserControlsStateProvider.getControlsPosition() != ControlsPosition.TOP) return;

        if (offsetTagsInfo != null) {
            mBookmarkBarSceneLayerModel.set(
                    BookmarkBarSceneLayerProperties.OFFSET_TAG,
                    offsetTagsInfo.getTopControlsOffsetTag());
        } else {
            mBookmarkBarSceneLayerModel.set(BookmarkBarSceneLayerProperties.OFFSET_TAG, null);
            mBookmarkBarSceneLayerModel.set(
                    BookmarkBarSceneLayerProperties.SCENE_LAYER_OFFSET_HEIGHT,
                    sceneLayerHeightOffset() + mBrowserControlsStateProvider.getTopControlOffset());
        }
    }

    // TabObscuringHandler.Observer implementation:

    @Override
    public void updateObscured(boolean obscureTabContent, boolean obscureToolbar) {
        if (obscureToolbar == mIsObscured) return;

        mIsObscured = obscureToolbar;
        mView.setImportantForAccessibility(
                mIsObscured
                        ? View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS
                        : mDefaultUnobscuredImportantForAccessibility);
    }

    // BookmarkBarVisibilityObserver implementation:

    @Override
    public void onItemWidthConstraintsChanged(int minWidth, int maxWidth) {
        mBookmarkBarItemsLayoutManager.setItemWidthConstraints(minWidth, maxWidth);
        mMediator.dismissPopupMenu();
    }

    // View.OnLayoutChangeListener implementation:

    @Override
    public void onLayoutChange(
            View v,
            int left,
            int top,
            int right,
            int bottom,
            int oldLeft,
            int oldTop,
            int oldRight,
            int oldBottom) {
        // This layout change listener is used on |mContentContainer|, the content container
        // excluding the hairline. Its width/height define the scene layer dimensions (excluding
        // the hairline), and its padding defines the offset of the snapshot within the SceneLayer
        // of the tightly bound |mViewResourceFrameLayout|.
        final int oldHeight = oldBottom - oldTop;
        final int newHeight = bottom - top;

        if (newHeight > 0 && mContentHeight != newHeight) {
            mContentHeight = newHeight;
        }

        if (newHeight != oldHeight) {
            mBookmarkBarSceneLayerModel.set(
                    BookmarkBarSceneLayerProperties.SCENE_LAYER_HEIGHT, newHeight);
            mHeightChangeCallback.onResult(null);
        }
        mBookmarkBarSceneLayerModel.set(
                BookmarkBarSceneLayerProperties.SNAPSHOT_OFFSET_WIDTH, v.getPaddingLeft());
        mBookmarkBarSceneLayerModel.set(
                BookmarkBarSceneLayerProperties.SNAPSHOT_OFFSET_HEIGHT, v.getPaddingTop());
        final int oldWidth = oldRight - oldLeft;
        final int newWidth = right - left;
        if (oldWidth != newWidth) {
            mBookmarkBarSceneLayerModel.set(
                    BookmarkBarSceneLayerProperties.SCENE_LAYER_WIDTH, newWidth);
            handleBookmarkBarChange();
        }
    }

    // BrowserControlsStateProvider.Observer implementation:

    @Override
    public void onControlsOffsetChanged(
            int topOffset,
            int topControlsMinHeightOffset,
            boolean topControlsMinHeightChanged,
            int bottomOffset,
            int bottomControlsMinHeightOffset,
            boolean bottomControlsMinHeightChanged,
            boolean requestNewFrame,
            boolean isVisibilityForced) {
        // When the top controls offset has changed to a non-zero value, it means that the top
        // controls are scrolling offscreen (or still coming back onscreen). When in this state,
        // we want to hide the Android widgets (which are controlled by the Mediator). We can always
        // make the SceneLayer visible, except when in full screen, which will account for cases
        // when the bookmark bar is enabled while top controls are offscreen. A change in either the
        // top or bottom controls heights may require resizing the anchored pop-up view if it is
        // visible, so we provide those updated values as well. In the cases where BCIV can't handle
        // the scroll, e.g. on NTP, we do not change visibility of the Android widgets or there
        // would be a quick blinking effect.
        if (!requestNewFrame && !isVisibilityForced) {
            updateAndroidWidgetVisibility();
        }

        mMediator.onBrowserControlsChanged(
                mBrowserControlsStateProvider.getTopControlsHeight(),
                mBrowserControlsStateProvider.getBottomControlsHeight());
        mMediator.setTopMargin(sceneLayerHeightOffset());

        // In some cases, BCIV can't handle the scroll (e.g. controls coming back on screen due to
        // navigation), so we need to set offset values manually ourselves. Set the visibility after
        // potentially setting the offset so we don't see the bar "blink" in the incorrect spot.
        if (requestNewFrame || isVisibilityForced) {
            mBookmarkBarSceneLayerModel.set(
                    BookmarkBarSceneLayerProperties.SCENE_LAYER_OFFSET_HEIGHT,
                    sceneLayerHeightOffset() + topOffset);
        } else {
            mBookmarkBarSceneLayerModel.set(
                    BookmarkBarSceneLayerProperties.SCENE_LAYER_OFFSET_HEIGHT,
                    sceneLayerHeightOffset());
        }
        updateSceneLayerVisibility();
    }

    @Override
    public void onAndroidControlsVisibilityChanged(int visibility) {
        if (visibility == INVISIBLE) {
            updateSceneLayerVisibility();
            registerResource();
            handleBookmarkBarChange();

            updateAndroidWidgetVisibility();
        } else if (visibility == VISIBLE) {
            // We do not hide and unregister the SceneLayer, because it is fine for it to be behind
            // the Android widgets, and on a scroll we can get a few frame flicker as we re-register
            // the SceneLayer if we previously hid it.
            updateAndroidWidgetVisibility();
        }
    }

    // FullScreenManager.Observer implementation:

    @Override
    public void onEnterFullscreen(Tab tab, FullscreenOptions options) {
        // When fullscreen mode is entered, we need to hide the scene layer and Android widgets.
        // However, if LockTopControls is enabled, we never remove the bookmark bar.

        boolean isLockTopControlsEnabled =
                BrowserControlsUtils.doSyncMinHeightWithTotalHeightV2(mContext);
        if (!isLockTopControlsEnabled) {
            mIsInFullscreenMode = true;
            updateSceneLayerVisibility();
            updateAndroidWidgetVisibility();
            if (mTopControlsStacker != null) {
                mTopControlsStacker.requestLayerUpdateSync(false);
            }
        }
    }

    @Override
    public void onExitFullscreen(Tab tab) {
        // When fullscreen mode is exited, we need to make the scene layer visible again, if needed.
        // It is possible that the bookmarks bar was turned off while in fullscreen mode, so we
        // don't force this to true, but use the current state instead. Same for Android widgets.

        // We should never get into the fullscreen mode state while LockTopControls is enabled.
        boolean isLockTopControlsEnabled =
                BrowserControlsUtils.doSyncMinHeightWithTotalHeightV2(mContext);
        if (isLockTopControlsEnabled) {
            assert !mIsInFullscreenMode
                    : "Should not be in fullscreen mode on large tablets where top controls lock is"
                            + " enabled.";
        }

        mIsInFullscreenMode = false;
        updateSceneLayerVisibility();
        updateAndroidWidgetVisibility();
        if (mTopControlsStacker != null) {
            mTopControlsStacker.requestLayerUpdateSync(false);
        }
    }

    // TopResumedActivityChangedObserver implementation:

    @Override
    public void onTopResumedActivityChanged(boolean isTopResumedActivity) {
        // Whenever the top resumed activity is lost, we want to dismiss the anchored pop up.
        if (!isTopResumedActivity) {
            mMediator.dismissPopupMenu();
        }
    }

    // Private methods:

    private BookmarkBarButton inflateBookmarkBarButton(ViewGroup parent) {
        return (BookmarkBarButton)
                LayoutInflater.from(parent.getContext())
                        .inflate(R.layout.bookmark_bar_button, parent, false);
    }

    private int sceneLayerHeightOffset() {
        return mTopControlsStacker.getHeightFromLayerToTop(TopControlType.BOOKMARK_BAR);
    }

    @VisibleForTesting
    void updateBackgroundColor(Tab tab) {
        @ColorInt int color = mTopUiThemeColorProvider.getToolbarBackgroundColor(tab);
        boolean isIncognito = tab.isIncognito();
        if (mHasInitializedBackgroundColor
                && mPreviousBackgroundColor == color
                && mPreviousIncognitoState == isIncognito) {
            return;
        }
        mHasInitializedBackgroundColor = true;
        mPreviousBackgroundColor = color;
        mPreviousIncognitoState = isIncognito;

        // We set both the Android widget background and the scene layer background. The scene
        // layer background will update the container layer holding the snapshot (which overlaps the
        // padding of the Android widgets). The snapshot includes the background of the Android
        // widgets, but if not set, the background will be transparent. With a transparent
        // background, the layer will show whatever is remaining in the buffer from the previous
        // snapshot, so we also set the Android widget background. Using the background color, we
        // can use the ThemeUtils to get the hairline background color as well.
        mView.setBackgroundColor(color);
        mViewResourceFrameLayout.setBackgroundColor(color);
        mBookmarkBarSceneLayerModel.set(BookmarkBarSceneLayerProperties.BACKGROUND_COLOR, color);

        @ColorInt
        int hairlineColor =
                isIncognito
                        ? ContextCompat.getColor(mContext, R.color.divider_color_light)
                        : ThemeUtils.getToolbarHairlineColor(mContext, color, false);

        mBookmarkBarSceneLayerModel.set(
                BookmarkBarSceneLayerProperties.HAIRLINE_BACKGROUND_COLOR, hairlineColor);

        // Match the hairline color with the divider color.
        mModel.set(BookmarkBarProperties.DIVIDER_COLOR, hairlineColor);
        if (!ChromeFeatureList.sToolbarProgressBarRefactor.isEnabled()) {
            mModel.set(BookmarkBarProperties.HAIRLINE_COLOR, hairlineColor);
        }

        @BrandedColorScheme
        int brandedColorScheme = ThemeUtils.getBrandedColorScheme(mContext, color, isIncognito);

        // Notify the Mediator to update all its models (text and folder icons).
        mMediator.onThemeChanged(isIncognito, brandedColorScheme);

        // Update the overflow button.
        final ColorStateList iconTint =
                ThemeUtils.getThemedToolbarIconTintForActivityState(
                        mContext, brandedColorScheme, /* isActivityFocused= */ true);
        mModel.set(BookmarkBarProperties.OVERFLOW_BUTTON_TINT_LIST, iconTint);
        handleBookmarkBarChange();
    }

    private void updateSceneLayerVisibility() {
        // Keep the SceneLayer hidden when capturing is disabled (top controls are locked on
        // Desktop, so the live Android View stays visible) or when the user hides the bar.
        if (isCapturingDisabled() || !mShouldBookmarkBarBeShown) {
            mBookmarkBarSceneLayer.setVisibility(false);
            return;
        }

        // The SceneLayer should never be visible when in full screen mode.
        if (mIsInFullscreenMode) {
            mBookmarkBarSceneLayer.setVisibility(false);
            return;
        }

        // If the Android controls are fully invisible AND completely scrolled off screen, we do
        // not need the SceneLayer to be visible. Hiding it here prevents single-frame flashes when
        // height recalculations mismatch the CC offset. We also check the hidden ratio because
        // some features (like Contextual Search) can force Android controls to be INVISIBLE while
        // leaving the CC layer on screen under a scrim.
        if (mBrowserControlsStateProvider.getAndroidControlsVisibility() == INVISIBLE
                && mBrowserControlsStateProvider.getBrowserControlHiddenRatio() == 1.0f) {
            mBookmarkBarSceneLayer.setVisibility(false);
            return;
        }

        // Otherwise, we can always make the SceneLayer visible. This does not have symmetry with
        // the Android widgets (controlled by the Mediator), because we are fine with the SceneLayer
        // always being visible behind the Android widgets, and we do not want skipped frames when
        // we first start scrolling and have to hide the Android widgets.
        mBookmarkBarSceneLayer.setVisibility(true);
    }

    private void updateAndroidWidgetVisibility() {
        // The Android widgets should never be visible when the bookmark bar is hidden by the user.
        if (!mShouldBookmarkBarBeShown) {
            mMediator.setVisibility(false);
            return;
        }

        // The Android widgets should never be visible when in full screen mode.
        if (mIsInFullscreenMode) {
            mMediator.setVisibility(false);
            return;
        }

        // The Android widgets should not be visible if the Android controls aren't visible. This
        // allows us to match hiding behavior of the other controls, for example with the scrim.
        if (mBrowserControlsStateProvider.getAndroidControlsVisibility() != VISIBLE) {
            mMediator.setVisibility(false);
            return;
        }

        // Otherwise, we will show the Android widgets anytime we are not mid-scroll. We know we are
        // not scrolling when the top controls offset is 0.
        mMediator.setVisibility(mBrowserControlsStateProvider.getTopControlOffset() == 0);
    }

    // Private classes:

    private static class BookmarkBarAdjusterForSideUi extends ViewMarginAdjusterForSideUi {
        BookmarkBarAdjusterForSideUi(View view) {
            super(view, /* forToolbarElement= */ true);
        }

        @Override
        public Set<Transition> createTransitions() {
            Transition bounds = new ChangeBounds();
            Transition fade = new Fade();

            // Directly add the BookmarkBarButton class as a Transition target. The
            // RecyclerView mItemContainer can attach/detach/manipulation item Views in
            // ways that confuse Transitions, so the button class must be targeted
            // directly to ensure that fade-in (appearing) animations apply to the
            // buttons. Otherwise, buttons that added after the Transition is started
            // (i.e. new buttons that are appearing) will not be animated.
            bounds.addTarget(BookmarkBarButton.class);
            fade.addTarget(BookmarkBarButton.class);

            return Set.of(bounds, fade);
        }

        @Override
        public @Nullable Transition onPreSideUiSpecsChange(
                SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
            Transition transition = super.onPreSideUiSpecsChange(sideUiSpecs, request);
            super.triggerSynchronousMeasureAndLayout();
            return transition;
        }
    }

    // Custom animator for BookmarkBar RecyclerView:

    /**
     * Custom ItemAnimator for the Bookmark Bar. We take snapshots on changes in the bookmark bar to
     * use in C++-side layers. However, if we do a snapshot when an item is added or moved, the
     * short animation of the RecyclerView can result in a snapshot of the bookmark bar in a
     * transient state. Instead we add a custom animator to the RecyclerView to trigger a snapshot
     * at the end of any animation, which includes adding, deleting, or re-ordering any bookmarks.
     */
    private static class BookmarkButtonItemAnimator extends DefaultItemAnimator {
        private final Runnable mPostAnimationRunnable;
        private boolean mIsDestroyed;

        BookmarkButtonItemAnimator(Runnable postAnimationRunnable) {
            mPostAnimationRunnable = postAnimationRunnable;
        }

        @Override
        public void onAnimationFinished(RecyclerView.ViewHolder viewHolder) {
            super.onAnimationFinished(viewHolder);
            if (!mIsDestroyed) {
                mPostAnimationRunnable.run();
            }
        }

        public void destroy() {
            super.endAnimations();
            mIsDestroyed = true;
        }
    }

    PropertyModel getModelForTesting() {
        return mModel;
    }

    PropertyModel getBookmarkBarSceneLayerModelForTesting() {
        return mBookmarkBarSceneLayerModel;
    }

    BookmarkBarMediator getMediatorForTesting() {
        return mMediator;
    }
}
