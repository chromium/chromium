// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.web_content_hairline;

import android.content.res.Resources;
import android.transition.ChangeBounds;
import android.transition.Fade;
import android.transition.Transition;
import android.view.ViewGroup.MarginLayoutParams;
import android.view.ViewStub;

import com.google.errorprone.annotations.DoNotMock;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider.IncognitoStateObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiId;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.chrome.browser.ui.side_ui.ViewMarginAdjusterForSideUi;

import java.util.Collections;
import java.util.List;
import java.util.Set;

/** Implementation of {@link WebContentHairlineCoordinator}. */
@NullMarked
@DoNotMock
/* package */ final class WebContentHairlineCoordinatorImpl
        implements WebContentHairlineCoordinator {

    private final BrowserControlsStateProvider mBrowserControlsStateProvider;
    private final SideUiStateProvider mSideUiStateProvider;
    private final IncognitoStateProvider mIncognitoStateProvider;
    private final TopControlsStacker mTopControlsStacker;
    private final WebContentHairlineContainer mWebContentHairlineContainer;

    private final BrowserControlsStateProvider.Observer mBrowserControlsObserver;
    private final SideUiObserver mSideUiObserver;
    private final IncognitoStateObserver mIncognitoStateObserver;

    private @Nullable WebContentPaneFrameSpec mLastSinglePaneSpec;
    private float mLastDensity;

    /**
     * Creates a {@link WebContentHairlineCoordinatorImpl}.
     *
     * @param browserControlsStateProvider The {@link BrowserControlsStateProvider} to observe top
     *     controls changes.
     * @param sideUiStateProvider The {@link SideUiStateProvider} to observe side UI changes.
     * @param incognitoStateProvider The {@link IncognitoStateProvider} to observe incognito state.
     * @param topControlsStacker The {@link TopControlsStacker} to query top controls layer state.
     * @param webContentHairlineContainerStub The {@link ViewStub} for the group that contains the
     *     WebContents hairlines.
     */
    /* package */ WebContentHairlineCoordinatorImpl(
            BrowserControlsStateProvider browserControlsStateProvider,
            SideUiStateProvider sideUiStateProvider,
            IncognitoStateProvider incognitoStateProvider,
            TopControlsStacker topControlsStacker,
            ViewStub webContentHairlineContainerStub) {
        mBrowserControlsStateProvider = browserControlsStateProvider;
        mSideUiStateProvider = sideUiStateProvider;
        mIncognitoStateProvider = incognitoStateProvider;
        mTopControlsStacker = topControlsStacker;

        webContentHairlineContainerStub.setLayoutResource(R.layout.web_content_hairline_container);
        mWebContentHairlineContainer =
                (WebContentHairlineContainer) webContentHairlineContainerStub.inflate();

        mBrowserControlsObserver =
                new BrowserControlsStateProvider.Observer() {
                    @Override
                    public void onTopControlsHeightChanged(
                            int topControlsHeight, int topControlsMinHeight) {
                        updateWebContentHairlineContainer();
                    }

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
                        updateWebContentHairlineContainer();
                    }
                };
        mBrowserControlsStateProvider.addObserver(mBrowserControlsObserver);

        mSideUiObserver =
                new ViewMarginAdjusterForSideUi(mWebContentHairlineContainer) {
                    @Override
                    public Set<Transition> createTransitions() {
                        return Set.of(new ChangeBounds(), new Fade());
                    }

                    @Override
                    public void onSideUiSpecsChangeCompleted(
                            SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
                        updateWebContentHairlineContainer();
                    }
                };
        mSideUiStateProvider.addObserver(mSideUiObserver);

        mIncognitoStateObserver = mWebContentHairlineContainer::setIncognitoState;
        mIncognitoStateProvider.addIncognitoStateObserverAndTrigger(mIncognitoStateObserver);

        updateWebContentHairlineContainer();
    }

    @Override
    public void destroy() {
        mBrowserControlsStateProvider.removeObserver(mBrowserControlsObserver);
        mSideUiStateProvider.removeObserver(mSideUiObserver);
        mIncognitoStateProvider.removeObserver(mIncognitoStateObserver);
    }

    /**
     * Updates the {@link WebContentHairlineContainer}'s pane frames and top margin to account for
     * the current top controls and side UI state.
     */
    private void updateWebContentHairlineContainer() {
        boolean isAnySideUiShowing = mSideUiStateProvider.isAnySideUiShowing();
        SideUiSpecs sideUiSpecs = mSideUiStateProvider.getCurrentSideUiSpecs();
        boolean isLeftShowing =
                sideUiSpecs != null && sideUiSpecs.getReservedWidth(AnchorSide.LEFT) != 0;
        boolean isRightShowing =
                sideUiSpecs != null && sideUiSpecs.getReservedWidth(AnchorSide.RIGHT) != 0;

        if (!isAnySideUiShowing && !isLeftShowing && !isRightShowing) {
            clearPaneFrames();
            return;
        }

        int topVisibleContentOffset = getSinglePaneTopVisibleContentOffset();
        boolean drawTopEdge =
                ChromeFeatureList.sSidePanelTopHairlineRefactorAndroid.isEnabled()
                        && topVisibleContentOffset != 0
                        && isAnySideUiShowing;
        boolean isVtShowing = mSideUiStateProvider.isSideUiShowing(SideUiId.VERTICAL_TABS);
        // TODO(crbug.com/525353575): Determine the innermost side UI to figure out which
        //  corner to show when supporting VT and SP on the same side.
        boolean drawLeftEdge = isLeftShowing && !isVtShowing;
        boolean drawRightEdge = isRightShowing;
        boolean showBottomLeftVtCorner = isLeftShowing && isVtShowing;
        applySinglePaneSpecIfChanged(
                mWebContentHairlineContainer,
                drawTopEdge,
                drawLeftEdge,
                drawRightEdge,
                showBottomLeftVtCorner);

        // Avoid redundant layout passes on per-frame browser controls scroll updates.
        if (isAnySideUiShowing) {
            updateTopMarginIfChanged(mWebContentHairlineContainer, topVisibleContentOffset);
        }
    }

    private void applySinglePaneSpecIfChanged(
            WebContentHairlineContainer container,
            boolean drawTopEdge,
            boolean drawLeftEdge,
            boolean drawRightEdge,
            boolean showBottomLeftVtCorner) {
        Resources res = container.getResources();
        float density = res.getDisplayMetrics().density;
        if (mLastSinglePaneSpec != null
                && mLastSinglePaneSpec.shouldDrawTopEdge() == drawTopEdge
                && mLastSinglePaneSpec.shouldDrawLeftEdge() == drawLeftEdge
                && mLastSinglePaneSpec.shouldDrawRightEdge() == drawRightEdge
                && mLastSinglePaneSpec.shouldUseRailSurfaceForBottomLeft() == showBottomLeftVtCorner
                && mLastDensity == density) {
            return;
        }

        float cornerRadiusPx = res.getDimension(R.dimen.rounded_corner_radius);
        float bottomLeftCornerRadiusPx =
                res.getDimension(R.dimen.bottom_left_rounded_corner_radius);
        WebContentPaneFrameSpec singlePaneSpec =
                WebContentPaneFrameSpec.forSinglePane(
                        drawTopEdge,
                        drawLeftEdge,
                        drawRightEdge,
                        /* topLeftRadiusPx= */ drawLeftEdge ? cornerRadiusPx : 0f,
                        /* topRightRadiusPx= */ drawRightEdge ? cornerRadiusPx : 0f,
                        /* bottomLeftRadiusPx= */ showBottomLeftVtCorner
                                ? bottomLeftCornerRadiusPx
                                : 0f,
                        /* useRailSurfaceForBottomLeft= */ showBottomLeftVtCorner);
        mLastSinglePaneSpec = singlePaneSpec;
        mLastDensity = density;
        container.setPaneFrames(
                singlePaneSpec.isEmpty() ? Collections.emptyList() : List.of(singlePaneSpec));
    }

    private int getSinglePaneTopVisibleContentOffset() {
        int topVisibleContentOffset =
                (int) mBrowserControlsStateProvider.getTopVisibleContentOffset();

        // When the bookmarks bar is showing, its layer bakes in the hairline height, causing the
        // visible content offset to extend past the top of the hairline. Subtract the hairline
        // height so the container aligns with the top of the hairline stroke. This caused a bug
        // where the rounded corner was not aligned with the top controls hairline.
        // See crbug.com/539662382.
        // TODO(crbug.com/532218047): Once the toolbar refactor is complete, this logic should be
        //  safe to remove.
        if (!ChromeFeatureList.sToolbarProgressBarRefactor.isEnabled()
                && mTopControlsStacker.isLayerAtBottom(TopControlType.BOOKMARK_BAR)) {
            int hairlineHeight = mBrowserControlsStateProvider.getTopControlsHairlineHeight();
            topVisibleContentOffset = Math.max(0, topVisibleContentOffset - hairlineHeight);
        }
        return topVisibleContentOffset;
    }

    private void clearPaneFrames() {
        mLastSinglePaneSpec = null;
        mWebContentHairlineContainer.setPaneFrames(Collections.emptyList());
    }

    private static void updateTopMarginIfChanged(
            WebContentHairlineContainer container, int topMargin) {
        MarginLayoutParams layoutParams = (MarginLayoutParams) container.getLayoutParams();
        if (layoutParams.topMargin == topMargin) return;
        layoutParams.topMargin = topMargin;
        container.setLayoutParams(layoutParams);
    }
}
