// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import static org.chromium.build.NullUtil.assumeNonNull;

import static java.util.Collections.emptySet;

import android.graphics.RectF;
import android.transition.ChangeBounds;
import android.transition.Transition;
import android.util.ArrayMap;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;

import androidx.annotation.Px;

import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest.UpdateReason;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.ViewUtils;

import java.util.ArrayList;
import java.util.Collection;
import java.util.Map;
import java.util.Map.Entry;
import java.util.function.Supplier;

/** Adjusts {@link CompositorViewHolder} content to accommodate Side UI. */
@NullMarked
final class CompositorAdjusterForSideUi {
    /** Updates the size of visible {@link WebContents} when Side UI specs change. */
    @FunctionalInterface
    interface WebContentsSizeUpdater {
        /** Resizes visible {@link WebContents} to account for updated Side UI widths. */
        void updateWebContentsSize();
    }

    /** The host {@link CompositorViewHolder} view. */
    private final View mHostView;

    /** Same instance of the foreground tab holders array in {@link CompositorViewHolder}. */
    private final ForegroundTabHolder[] mForegroundTabHolders;

    /** Supplies the {@link LayoutManagerImpl} of {@link CompositorViewHolder}. */
    private final Supplier<@Nullable LayoutManagerImpl> mLayoutManagerSupplier;

    private final WebContentsSizeUpdater mWebContentsSizeUpdater;

    private final SideUiObserver mSideUiObserver = new SideUiObserverImpl();

    private @Nullable OneshotSupplier<SideUiStateProvider> mSideUiStateProviderSupplier;
    private @Nullable SideUiStateProvider mSideUiStateProvider;

    CompositorAdjusterForSideUi(
            View hostView,
            ForegroundTabHolder[] foregroundTabHolders,
            Supplier<@Nullable LayoutManagerImpl> layoutManagerSupplier,
            WebContentsSizeUpdater webContentsSizeUpdater) {
        mHostView = hostView;
        mForegroundTabHolders = foregroundTabHolders;
        mLayoutManagerSupplier = layoutManagerSupplier;
        mWebContentsSizeUpdater = webContentsSizeUpdater;
    }

    /** Initializes this adjuster with the {@link SideUiStateProvider} supplier. */
    void init(OneshotSupplier<SideUiStateProvider> sideUiStateProviderSupplier) {
        mSideUiStateProviderSupplier = sideUiStateProviderSupplier;
        mSideUiStateProviderSupplier.onAvailable(
                (sideUiStateProvider) -> {
                    mSideUiStateProvider = sideUiStateProvider;
                    sideUiStateProvider.addObserver(mSideUiObserver);
                    updateForSideUiSpecs(
                            sideUiStateProvider.getCurrentSideUiSpecs(), /* isLiveResize= */ false);
                });
    }

    /** Cleans up this adjuster. */
    void destroy() {
        if (mSideUiStateProvider != null) {
            mSideUiStateProvider.removeObserver(mSideUiObserver);
        }
    }

    /**
     * See {@link SideUiStateProvider#getExpectedSideUiSpecsForTab(Tab)}. Returns null if {@link
     * SideUiStateProvider} is unavailable.
     */
    @Nullable SideUiSpecs getExpectedSideUiSpecs(Tab tab) {
        return mSideUiStateProvider != null
                ? mSideUiStateProvider.getExpectedSideUiSpecsForTab(tab)
                : null;
    }

    /** Returns the total horizontal width reserved by Side UI for {@code sideUiSpecs}. */
    @Px
    static int getReservedWidth(@Nullable SideUiSpecs sideUiSpecs) {
        if (sideUiSpecs == null) return 0;

        return sideUiSpecs.getReservedWidth(AnchorSide.LEFT)
                + sideUiSpecs.getReservedWidth(AnchorSide.RIGHT);
    }

    /** Insets {@code outRect} horizontally to exclude any width reserved by Side UI. */
    void insetViewport(RectF outRect) {
        if (mSideUiStateProvider == null) return;

        SideUiSpecs sideUiSpecs = mSideUiStateProvider.getCurrentSideUiSpecs();
        outRect.left += sideUiSpecs.getReservedWidth(AnchorSide.LEFT);
        outRect.right -= sideUiSpecs.getReservedWidth(AnchorSide.RIGHT);
    }

    /**
     * Returns whether this adjuster has been initialized via {@link #init(OneshotSupplier)} and is
     * still waiting for {@link SideUiStateProvider} to become available.
     */
    boolean isWaitingForSideUiStateProvider() {
        return mSideUiStateProvider == null && mSideUiStateProviderSupplier != null;
    }

    /** Repositions the visible tab's view using the expected {@link SideUiSpecs}. */
    void repositionTabView() {
        // TODO(crbug.com/590252660): Reposition the view of every foreground tab.
        Tab foregroundTab = mForegroundTabHolders[0].getTab();
        if (mSideUiStateProvider == null || foregroundTab == null) return;

        repositionTabView(
                mSideUiStateProvider.getExpectedSideUiSpecsForTab(foregroundTab),
                /* isLiveResize= */ false);
    }

    /**
     * Sets the horizontal content offset on the {@link ContentView} for {@code tab} based on {@code
     * sideUiSpecs}.
     */
    void setContentOffsetX(Tab tab, @Nullable SideUiSpecs sideUiSpecs) {
        @Px
        int leftReservedWidth =
                sideUiSpecs != null ? sideUiSpecs.getReservedWidth(AnchorSide.LEFT) : 0;

        if (ChromeFeatureList.sSkipDetachedTabResizeOnSizeChanged.isEnabled()) {
            ContentView contentView = tab.getContentView();
            if (contentView != null) contentView.setContentOffsetXPix(leftReservedWidth);
        } else {
            // TODO(crbug.com/590252660): Handle every foreground tab here.
            ContentView contentView = mForegroundTabHolders[0].getContentView();
            if (contentView != null) contentView.setContentOffsetXPix(leftReservedWidth);
        }
    }

    SideUiObserver getSideUiObserverForTesting() {
        return mSideUiObserver;
    }

    /**
     * Repositions the visible tab's custom view or native page to account for the given {@link
     * SideUiSpecs}.
     *
     * @param sideUiSpecs The {@link SideUiSpecs} to apply.
     * @param isLiveResize Whether the update is part of a live resize drag. If true, the view is
     *     only translated, keeping its committed width, the same way the composited web contents
     *     are only offset during a drag. This avoids a layout pass of the view on every drag frame.
     *     The margins are applied once the resize is committed.
     */
    private void repositionTabView(SideUiSpecs sideUiSpecs, boolean isLiveResize) {
        // TODO(crbug.com/590252660): Reposition the view of every foreground tab.
        ForegroundTabHolder holder = mForegroundTabHolders[0];
        View trackedTabView = holder.getTrackedTabView();
        Tab foregroundTab = holder.getTab();
        if (mSideUiStateProvider == null || trackedTabView == null || foregroundTab == null) {
            return;
        }

        // Only reposition custom views and native pages. Do not reposition ContentView.
        if (!foregroundTab.isShowingCustomView() && !foregroundTab.isNativePage()) {
            return;
        }

        MarginLayoutParams layoutParams = (MarginLayoutParams) trackedTabView.getLayoutParams();
        // Layout parameters can be null if the view is not yet attached to the view hierarchy
        // or fully initialized (e.g. during tab reparenting).
        // TODO(b/496307238): verify if need to explicitly trigger repositionTabView again after
        // layout params are set.
        if (layoutParams == null) return;

        @Px int leftReservedWidth = sideUiSpecs.getReservedWidth(AnchorSide.LEFT);
        if (isLiveResize) {
            trackedTabView.setTranslationX(leftReservedWidth - layoutParams.leftMargin);
            return;
        }

        // Drop any translation left over from a live resize drag.
        trackedTabView.setTranslationX(0);
        layoutParams.leftMargin = leftReservedWidth;
        layoutParams.rightMargin = sideUiSpecs.getReservedWidth(AnchorSide.RIGHT);
        trackedTabView.setLayoutParams(layoutParams);
    }

    /**
     * Sets the horizontal content offset on {@link LayoutManagerImpl} and the visible tab's {@link
     * ContentView} so composited web contents and their touch coordinate space sit next to
     * left-anchored Side UI without resizing.
     */
    private void setContentOffsetX(SideUiSpecs sideUiSpecs) {
        @Px int leftSideUiWidth = sideUiSpecs.getReservedWidth(AnchorSide.LEFT);
        assumeNonNull(mLayoutManagerSupplier.get()).setContentOffsetX(leftSideUiWidth);

        // TODO(crbug.com/590252660): Do this for the ContentView of every foreground tab.
        ContentView contentView = mForegroundTabHolders[0].getContentView();
        if (contentView != null) contentView.setContentOffsetXPix(leftSideUiWidth);
    }

    /**
     * Resizes and repositions the content to account for the given {@link SideUiSpecs}.
     *
     * @param sideUiSpecs The {@link SideUiSpecs} to apply.
     * @param isLiveResize Whether the update is part of a live resize drag.
     */
    private void updateForSideUiSpecs(SideUiSpecs sideUiSpecs, boolean isLiveResize) {
        if (isLiveResize) {
            // Translate the composited layer without resizing WebContents during a live drag,
            // avoiding per-frame layout passes that cause jank.
            setContentOffsetX(sideUiSpecs);
        } else {
            // Delay #updateWebContentsSize to the end of the task queue. Some side panel instances
            // rapidly close and re-open the side panel, which can cause a flicker if the web
            // contents are updated synchronously.
            mHostView.post(
                    () -> {
                        mWebContentsSizeUpdater.updateWebContentsSize();
                        setContentOffsetX(sideUiSpecs);
                    });
        }

        repositionTabView(sideUiSpecs, isLiveResize);

        LayoutManagerImpl layoutManager = mLayoutManagerSupplier.get();
        if (layoutManager != null) layoutManager.onViewportChanged();
        // TODO(crbug.com/483748424): Update #getWindowViewport and #getVisibleViewport through
        //  #onViewportChanged as well. This change is not trivial, since other items, such as
        //  the tab strip, infer their bounds from the viewport. For SidePanel, however, we only
        //  want to resize the WebContents, and not the tab strip. As such, we need to decouple
        //  the viewport bounds from these items.
    }

    /** {@link SideUiObserver} implementation reacting to Side UI transitions and specs changes. */
    private final class SideUiObserverImpl implements SideUiObserver {
        /**
         * Saved {@link ViewGroup#getClipToPadding()} values for descendant {@link ViewGroup}s of
         * the visible tab while a Side UI {@link Transition} is in progress (empty when no {@link
         * Transition} has modified {@code clipToPadding}). Each entry maps a {@link ViewGroup} to
         * its original {@code clipToPadding} value ({@code true} if children were clipped to
         * padding before the {@link Transition}, {@code false} otherwise) so it can be restored
         * when the {@link Transition} completes.
         */
        private final Map<ViewGroup, Boolean> mSavedClipToPaddingValues = new ArrayMap<>();

        @Override
        public @Nullable Transition onPreSideUiSpecsChange(
                SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
            // TODO(crbug.com/590252660): Animate the view of every foreground tab.
            ForegroundTabHolder holder = mForegroundTabHolders[0];
            View trackedTabView = holder.getTrackedTabView();
            Tab foregroundTab = holder.getTab();
            if (mSideUiStateProvider == null || foregroundTab == null || trackedTabView == null) {
                return null;
            }

            WebContents webContents = foregroundTab.getWebContents();
            if (webContents == null) return null;

            // TODO(crbug.com/515834044): Investigate adding a Transition to instead resize
            //  WebContents in the middle of the Transition to make the transition a bit smoother.

            // TODO(crbug.com/513304704): Add tests covering the Java View Transitions.
            // Apply a ChangeBounds() to the view and all its descendants to make sure any changes
            // are properly animated. If this isn't applied to all the descendant Views, the
            // animation may not be triggered at all.
            ChangeBounds changeBounds = new ChangeBounds();
            Collection<View> descendants = new ArrayList<>();
            changeBounds.addTarget(trackedTabView);
            ViewUtils.getAllDescendants(trackedTabView, descendants, emptySet());
            for (View view : descendants) {
                changeBounds.addTarget(view);
            }
            return changeBounds;
        }

        @Override
        public void onSideUiSpecsChangeStarted(SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
            if (request.mSuppressAnimations) return;

            // Trigger changes to Java Views, but delay any direct changes to composited views until
            // #onSideUiSpecsChangeCompleted().
            repositionTabView(sideUiSpecs, /* isLiveResize= */ false);

            // Padding will not be animated by the Transition as doing so would request a layout on
            // every frame. Instead, padding is allowed to remain at its final state during a
            // Transition. Disable clipToPadding to prevent clipping during the Transition. This
            // will be reset on Transition end.
            // TODO(crbug.com/521963994): Investigate alternatives, as this would still cause jank
            //  if a native page relies on padding clipping.
            disableClipToPaddingForVisibleTab();
        }

        @Override
        public void onSideUiSpecsChangeCompleted(SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
            updateForSideUiSpecs(
                    sideUiSpecs,
                    /* isLiveResize= */ request.mUpdateReason == UpdateReason.RESIZE_LIVE);

            if (!request.mSuppressAnimations) {
                resetClipToPadding();
            }
        }

        /**
         * Saves each descendant {@link ViewGroup}'s {@code clipToPadding} value in {@link
         * #mSavedClipToPaddingValues} and disables {@code clipToPadding} on the visible tab's view
         * subtree.
         */
        private void disableClipToPaddingForVisibleTab() {
            // TODO(crbug.com/590252660): Do this for the view of every foreground tab.
            ForegroundTabHolder holder = mForegroundTabHolders[0];
            View trackedTabView = holder.getTrackedTabView();
            if (trackedTabView == null) return;

            resetClipToPadding();

            // Skip for NTP as the scrollable MV tiles depend on padding clipping.
            Tab foregroundTab = holder.getTab();
            if (foregroundTab != null && UrlUtilities.isNtpUrl(foregroundTab.getUrl())) {
                return;
            }

            Collection<View> descendants = new ArrayList<>();
            ViewUtils.getAllDescendants(trackedTabView, descendants, emptySet());
            for (View view : descendants) {
                if (view instanceof ViewGroup viewGroup) {
                    mSavedClipToPaddingValues.put(viewGroup, viewGroup.getClipToPadding());
                    viewGroup.setClipToPadding(false);
                }
            }
        }

        /**
         * Restores each {@link ViewGroup}'s saved {@code clipToPadding} value from {@link
         * #mSavedClipToPaddingValues} and clears the map.
         */
        private void resetClipToPadding() {
            if (mSavedClipToPaddingValues.isEmpty()) return;

            for (Entry<ViewGroup, Boolean> entry : mSavedClipToPaddingValues.entrySet()) {
                entry.getKey().setClipToPadding(entry.getValue());
            }
            mSavedClipToPaddingValues.clear();
        }
    }
}
