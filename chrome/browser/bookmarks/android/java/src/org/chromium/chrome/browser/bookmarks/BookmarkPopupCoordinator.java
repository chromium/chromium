// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.chromium.build.NullUtil.assertNonNull;

import android.app.Activity;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewParent;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.content.res.AppCompatResources;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs.BookmarkRowDisplayPref;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.image_fetcher.ImageFetcherConfig;
import org.chromium.components.image_fetcher.ImageFetcherFactory;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.ViewRectProvider;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** Coordinates the desktop android bookmark popup. */
@NullMarked
public class BookmarkPopupCoordinator {
    /** The user intent that opened the popup. */
    @IntDef({
        BookmarkPopupLaunchType.BOOKMARK,
        BookmarkPopupLaunchType.PRICE_TRACKING_ENABLE,
        BookmarkPopupLaunchType.PRICE_TRACKING_MANAGE,
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface BookmarkPopupLaunchType {
        /** A bookmark was added or is being edited. */
        int BOOKMARK = 0;

        /** Price tracking was requested for the bookmark, e.g. from the price tracking button. */
        int PRICE_TRACKING_ENABLE = 1;

        /** The bookmark is already price tracked, and the user wants to manage it. */
        int PRICE_TRACKING_MANAGE = 2;
    }

    private final BookmarkPopupMediator mMediator;
    private final BookmarkPopupView mView;
    private final PropertyModel mPropertyModel;
    private final AnchoredPopupWindow mPopupWindow;
    private final BookmarkImageFetcher mBookmarkImageFetcher;
    private boolean mIsDestroyed;

    /**
     * Constructs the BookmarkPopupCoordinator. This represents the MVC component responsible for
     * managing the popup view shown when adding or editing a bookmark via the desktop window.
     *
     * @param activity The Android activity.
     * @param profile The current Profile.
     * @param anchor The anchor view for the popup window.
     * @param omniboxView When non-null, the popup's visible end edge is aligned with the omnibox's
     *     end edge (when {@code anchor} is inside it) or {@code anchor}'s padded end edge
     *     (otherwise), and its top edge with this view's visible bottom edge; when null, default
     *     anchored positioning is used.
     * @param bookmarkManagerOpener Interface to open the bookmark manager.
     * @param shoppingService Shopping service to fetch price tracking info if available.
     * @param priceDropNotificationManager Manager to handle price drop notifications.
     */
    public BookmarkPopupCoordinator(
            Activity activity,
            Profile profile,
            View anchor,
            @Nullable View omniboxView,
            BookmarkManagerOpener bookmarkManagerOpener,
            @Nullable ShoppingService shoppingService,
            PriceDropNotificationManager priceDropNotificationManager) {
        mView =
                (BookmarkPopupView)
                        LayoutInflater.from(activity)
                                .inflate(R.layout.bookmark_popup, /* root= */ null);

        mPropertyModel = new PropertyModel(BookmarkPopupProperties.ALL_KEYS);
        PropertyModelChangeProcessor.create(mPropertyModel, mView, BookmarkPopupViewBinder::bind);

        int popupWidth =
                activity.getResources().getDimensionPixelSize(R.dimen.bookmark_popup_width);
        if (activity.getResources().getDisplayMetrics().widthPixels < popupWidth) {
            mPropertyModel.set(BookmarkPopupProperties.IMAGE_VISIBLE, false);
            popupWidth -=
                    activity.getResources()
                            .getDimensionPixelSize(R.dimen.bookmark_popup_image_size);
        } else {
            mPropertyModel.set(BookmarkPopupProperties.IMAGE_VISIBLE, true);
        }

        Drawable background =
                assertNonNull(AppCompatResources.getDrawable(activity, R.drawable.menu_bg_tinted));
        ViewRectProvider rectProvider;
        if (omniboxView != null) {
            Rect bgPadding = new Rect();
            background.getPadding(bgPadding);
            int omniboxVerticalOffset =
                    activity.getResources()
                            .getDimensionPixelSize(
                                    R.dimen.modern_toolbar_background_vertical_offset);
            rectProvider =
                    createOmniboxAlignedRectProvider(
                            anchor, omniboxView, bgPadding, omniboxVerticalOffset, popupWidth);
        } else {
            rectProvider = new ViewRectProvider(anchor);
            rectProvider.setIncludePadding(true);
        }
        AnchoredPopupWindow.Builder popupBuilder =
                new AnchoredPopupWindow.Builder(
                                activity, anchor, background, () -> mView, rectProvider)
                        .setOutsideTouchable(true)
                        .setFocusable(true)
                        .setTouchModal(true)
                        .setMaxWidth(popupWidth)
                        .setDesiredContentWidth(popupWidth)
                        .setDismissOnScreenSizeChange(true)
                        .setHorizontalOverlapAnchor(true);
        if (omniboxView != null) {
            popupBuilder
                    .setPreferredHorizontalOrientation(
                            AnchoredPopupWindow.HorizontalOrientation.CENTER)
                    // In vertical tabs the toolbar sits in the caption bar; allow the popup's top
                    // shadow inset to overlap it so the visible top edge stays flush with the
                    // omnibox.
                    .setAllowOverlapCaptionBar(true);
        }
        mPopupWindow = popupBuilder.build();

        BookmarkModel bookmarkModel = BookmarkModel.getForProfile(profile);

        mBookmarkImageFetcher =
                new BookmarkImageFetcher(
                        profile,
                        activity,
                        bookmarkModel,
                        ImageFetcherFactory.createImageFetcher(
                                ImageFetcherConfig.DISK_CACHE_ONLY, profile.getProfileKey()),
                        BookmarkViewUtils.getRoundedIconGenerator(
                                activity, BookmarkRowDisplayPref.VISUAL));

        mMediator =
                new BookmarkPopupMediator(
                        mPropertyModel,
                        bookmarkModel,
                        bookmarkManagerOpener,
                        mBookmarkImageFetcher,
                        activity,
                        profile,
                        shoppingService,
                        priceDropNotificationManager,
                        this::destroy);
        mPopupWindow.addOnDismissListener(this::destroy);
    }

    /**
     * Shows the popup for the given bookmark.
     *
     * @param bookmarkId The ID of the bookmark to show.
     * @param launchType The user intent that opened the popup.
     * @param isNewBookmark Whether the bookmark was just created.
     */
    public void show(
            BookmarkId bookmarkId, @BookmarkPopupLaunchType int launchType, boolean isNewBookmark) {
        if (mIsDestroyed) return;
        mMediator.show(bookmarkId, launchType, isNewBookmark);
        if (mIsDestroyed) return;
        mPopupWindow.show();
        if (!mPopupWindow.isShowing()) {
            destroy();
            return;
        }
        mView.focusTitleInput();
    }

    /** Destroys the coordinator, dismissing the popup. */
    public void destroy() {
        if (mIsDestroyed) return;
        mIsDestroyed = true;
        mPopupWindow.dismiss();
        mMediator.destroy();
        mView.destroy();
    }

    /**
     * Creates a {@link ViewRectProvider} that tracks both {@code anchor} and {@code omniboxView} so
     * the popup rect updates dynamically when either view lays out or resizes (e.g. omnibox
     * collapsing on focus loss).
     */
    private static ViewRectProvider createOmniboxAlignedRectProvider(
            View anchor,
            View omniboxView,
            Rect bgPadding,
            int omniboxVerticalOffset,
            int popupWidth) {
        int[] location = new int[2];
        Rect anchorBounds = new Rect();
        Rect omniboxBounds = new Rect();
        Rect nextRect = new Rect();
        return new ViewRectProvider(
                anchor,
                (view, rect, onRectChanged) ->
                        forceRefresh -> {
                            getWindowBounds(view, location, anchorBounds);
                            if (view.isLaidOut()
                                    && omniboxView.isLaidOut()
                                    && omniboxView.isShown()) {
                                getWindowBounds(omniboxView, location, omniboxBounds);
                                computeOmniboxAlignedRect(
                                        view,
                                        omniboxView,
                                        anchorBounds,
                                        omniboxBounds,
                                        bgPadding,
                                        omniboxVerticalOffset,
                                        popupWidth,
                                        nextRect);
                            } else {
                                nextRect.set(anchorBounds);
                            }
                            if (!forceRefresh && nextRect.equals(rect)) return;
                            rect.set(nextRect);
                            onRectChanged.run();
                        });
    }

    private static void getWindowBounds(View view, int[] location, Rect outRect) {
        view.getLocationInWindow(location);
        outRect.set(
                location[0],
                location[1],
                location[0] + view.getWidth(),
                location[1] + view.getHeight());
    }

    /**
     * Populates {@code outRect} with an anchor rect spanning {@code popupWidth} (for {@link
     * AnchoredPopupWindow.HorizontalOrientation#CENTER}) so the popup's visible end edge is flush
     * with the omnibox's end edge (when {@code anchor} is inside it) or {@code anchor}'s padded end
     * edge (otherwise), and its visible top edge sits on the omnibox's visible bottom edge.
     */
    @VisibleForTesting
    static void computeOmniboxAlignedRect(
            View anchor,
            View omniboxView,
            Rect anchorBounds,
            Rect omniboxBounds,
            Rect bgPadding,
            int omniboxVerticalOffset,
            int popupWidth,
            Rect outRect) {
        boolean isRtl = anchor.getLayoutDirection() == View.LAYOUT_DIRECTION_RTL;
        // Align the visible card end edge with the omnibox end edge when anchored inside the
        // omnibox (e.g. the bookmark star), or with the anchor's padded end edge otherwise (e.g.
        // the price tracking toolbar button).
        int targetEndX;
        if (isDescendantOf(anchor, omniboxView)) {
            targetEndX = isRtl ? omniboxBounds.left : omniboxBounds.right;
        } else {
            targetEndX =
                    isRtl
                            ? anchorBounds.left + anchor.getPaddingLeft()
                            : anchorBounds.right - anchor.getPaddingRight();
        }

        // popupWidth includes the background padding because it is also the window's max width.
        int popupLeft =
                isRtl ? targetEndX - bgPadding.left : targetEndX + bgPadding.right - popupWidth;

        // Matches the vertical inset LocationBarTablet applies to its background
        // (LocationBarBackgroundDrawable#setInsets).
        int targetBottom = omniboxBounds.bottom - omniboxVerticalOffset - bgPadding.top;
        outRect.set(
                popupLeft,
                Math.min(anchorBounds.top, targetBottom),
                popupLeft + popupWidth,
                targetBottom);
    }

    private static boolean isDescendantOf(View view, View ancestor) {
        if (view == ancestor) return true;
        for (ViewParent parent = view.getParent(); parent != null; parent = parent.getParent()) {
            if (parent == ancestor) return true;
        }
        return false;
    }

    /** Returns the popup window for testing. */
    public AnchoredPopupWindow getPopupWindowForTesting() {
        return mPopupWindow;
    }

    /** Returns the property model for testing. */
    PropertyModel getPropertyModelForTesting() {
        return mPropertyModel;
    }

    /** Returns the view for testing. */
    BookmarkPopupView getViewForTesting() {
        return mView;
    }
}
