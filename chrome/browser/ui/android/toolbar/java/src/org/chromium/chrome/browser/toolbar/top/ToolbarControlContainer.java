// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.top;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.res.Resources;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PorterDuff;
import android.graphics.Rect;
import android.graphics.Region;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.LayerDrawable;
import android.os.Handler;
import android.os.Looper;
import android.util.AttributeSet;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.View.OnLayoutChangeListener;
import android.view.ViewGroup;
import android.view.ViewStub;
import android.widget.FrameLayout;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;
import androidx.coordinatorlayout.widget.CoordinatorLayout;
import androidx.core.content.res.ResourcesCompat;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.TraceEvent;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.chrome.browser.toolbar.ConstraintsChecker;
import org.chromium.chrome.browser.toolbar.ControlContainer;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.toolbar.ToolbarCaptureType;
import org.chromium.chrome.browser.toolbar.ToolbarDataProvider;
import org.chromium.chrome.browser.toolbar.ToolbarDataProvider.Observer;
import org.chromium.chrome.browser.toolbar.ToolbarHairlineView;
import org.chromium.chrome.browser.toolbar.ToolbarProgressBar;
import org.chromium.chrome.browser.toolbar.top.CaptureReadinessResult.TopToolbarBlockCaptureReason;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.components.browser_ui.desktop_windowing.AppHeaderState;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager.AppHeaderObserver;
import org.chromium.components.browser_ui.widget.ClipDrawableProgressBar.DrawingInfo;
import org.chromium.components.browser_ui.widget.TouchEventObserver;
import org.chromium.components.browser_ui.widget.ViewResourceCoordinatorLayout;
import org.chromium.components.browser_ui.widget.gesture.SwipeGestureListener;
import org.chromium.components.browser_ui.widget.gesture.SwipeGestureListener.SwipeHandler;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.resources.Resource;
import org.chromium.ui.resources.dynamics.ViewResourceAdapter;
import org.chromium.ui.util.TokenHolder;
import org.chromium.ui.widget.OptimizedFrameLayout;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.List;
import java.util.function.BiConsumer;
import java.util.function.BooleanSupplier;
import java.util.function.Supplier;

/** Layout for the browser controls (omnibox, menu, tab strip, etc..). */
@NullMarked
public class ToolbarControlContainer extends OptimizedFrameLayout
        implements ControlContainer, Observer, AppHeaderObserver {
    private static final String TAG = "ToolbarCtrlContainer";
    private static final double SAMPLE_STALE_CAPTURE_PROBABILITY = 0.01;

    /**
     * Where a touch falls relative to children stacked below the toolbar container. See
     * getBelowToolbarTouchArea().
     */
    @IntDef({
        BelowToolbarTouchArea.NOT_APPLICABLE,
        BelowToolbarTouchArea.ON_STACKED_CHILD,
        BelowToolbarTouchArea.UNCOVERED
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface BelowToolbarTouchArea {
        int NOT_APPLICABLE = 0;
        int ON_STACKED_CHILD = 1;
        int UNCOVERED = 2;
    }

    private static boolean sForceStaleCaptureHistogram;

    private boolean mIncognito;
    private boolean mMidVisibilityToggle;
    private boolean mIsCompositorInitialized;

    private Toolbar mToolbar;
    private ToolbarViewResourceCoordinatorLayout mToolbarContainer;

    private @Nullable SwipeGestureListener mSwipeGestureListener;

    private boolean mIsAppInUnfocusedDesktopWindow;
    private int mToolbarLayoutHeight;
    private int mTabStripTopPadding;
    private int mTabStripHeight;
    private final Rect mToolbarCaptureSize = new Rect();
    private final Rect mTouchHitRect = new Rect();

    private View mToolbarHairline;
    private ViewGroup mToolbarView;
    private boolean mShowLocationBarOnly;
    private @Nullable View mLocationBarView;
    // A child view on top of the tab strip that handles its own input. See setTabStripInputView().
    private @Nullable View mTabStripInputView;
    // Whether the current touch gesture started on mTabStripInputView.
    private boolean mIsTabStripInputViewGesture;
    private final ObserverList<TouchEventObserver> mTouchEventObservers = new ObserverList<>();
    private final Callback<Boolean> mOnXrSpaceModeChanged = this::onXrSpaceModeChanged;
    private final Callback<Resource> mOnResourceCaptureCallback = this::onToolbarCaptureUpdated;
    private final Callback<Integer> mVerticalTabsWidthObserver =
            width -> {
                updateToolbarHorizontalMargins();
                updateSystemGestureExclusions();
            };
    private final Callback<Boolean> mVerticalTabsActiveObserver =
            active -> onVerticalTabsActiveChanged();
    private NonNullObservableSupplier<Integer> mVerticalTabsContainerWidthSupplier =
            ObservableSuppliers.createNonNull(0);
    private @Nullable NonNullObservableSupplier<Boolean> mXrSpaceModeObservableSupplier;
    private @Nullable SettableNonNullObservableSupplier<Integer> mHeightChangedSupplier;
    private ToolbarDataProvider mToolbarDataProvider;
    private @Nullable DesktopWindowStateManager mDesktopWindowStateManager;
    private @Nullable NonNullObservableSupplier<Boolean> mIsVerticalTabsActiveSupplier;
    private @Nullable View mTopLeftCornerOverlayView;
    private @Nullable StringBuilder mMeasureLogBuilder;
    private @Nullable BiConsumer<Integer, Integer> mToolbarHorizontalMarginCallback;
    private int mLeftMargin;
    private int mRightMargin;
    private int mTopMarginNarrowWidth;
    private int mLastVerticalTabsTopMargin;
    private @Nullable TopControlsStacker mTopControlsStacker;
    private @Nullable OnLayoutChangeListener mTopMarginLayoutChangeListener;
    private @Nullable Integer mPendingTopMargin;

    /**
     * Constructs a new control container.
     *
     * <p>This constructor is used when inflating from XML.
     *
     * @param context The context used to build this view.
     * @param attrs The attributes used to determine how to construct this view.
     */
    public ToolbarControlContainer(Context context, AttributeSet attrs) {
        super(context, attrs);
    }

    @SuppressLint("RtlHardcoded")
    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();
        mToolbarHairline = findViewById(R.id.toolbar_hairline);

        int radius =
                getContext().getResources().getDimensionPixelSize(R.dimen.toolbar_corner_radius);
        mTopLeftCornerOverlayView =
                new View(getContext()) {
                    private final Paint mPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
                    private final Path mPath = new Path();

                    {
                        mPath.addRect(0, 0, radius, radius, Path.Direction.CW);
                        Path circle = new Path();
                        circle.addCircle(radius, radius, radius, Path.Direction.CW);
                        mPath.op(circle, Path.Op.DIFFERENCE);
                    }

                    @Override
                    protected void onDraw(Canvas canvas) {
                        mPaint.setColor(
                                TabUiThemeUtil.getTabStripBackgroundColor(
                                        getContext(), mIncognito));
                        canvas.drawPath(mPath, mPaint);
                    }
                };
        mTopLeftCornerOverlayView.setVisibility(View.GONE);
        addView(
                mTopLeftCornerOverlayView,
                new FrameLayout.LayoutParams(radius, radius, Gravity.TOP | Gravity.LEFT));
        updateTopLeftCornerOverlay();
    }

    @Override
    public ViewResourceAdapter getToolbarResourceAdapter() {
        return mToolbarContainer.getResourceAdapter();
    }

    @Override
    public boolean getToolbarDrawingRects(Rect toolbarRectOut, Rect locationBarRectOut) {
        if (mToolbar == null) return false;
        ((ToolbarViewResourceAdapter) getToolbarResourceAdapter())
                .computeToolbarDrawingRects(toolbarRectOut, locationBarRectOut);
        return true;
    }

    @Override
    public View getView() {
        return this;
    }

    @Override
    public void getProgressBarDrawingInfo(DrawingInfo drawingInfoOut) {
        if (mToolbar == null) return;
        // TODO(yusufo): Avoid casting to the layout without making the interface bigger.
        ToolbarProgressBar progressBar = mToolbar.getProgressBar();
        if (progressBar != null) progressBar.getDrawingInfo(drawingInfoOut);
    }

    @Override
    public int getToolbarBackgroundColor() {
        if (mToolbar == null) return 0;
        return mToolbar.getPrimaryColor();
    }

    @Override
    public int getToolbarHeight() {
        // Include any top margin applied to mToolbarContainer when Vertical Tabs is active so
        // TopControlsStacker accounts for the full top offset.
        return mToolbarLayoutHeight + getVerticalTabsTopMargin();
    }

    @Override
    public int getToolbarHairlineHeight() {
        assert mToolbarHairline != null;
        return mToolbarHairline.getHeight();
    }

    @Override
    public void setSwipeHandler(SwipeHandler handler) {
        mSwipeGestureListener = new SwipeGestureListenerImpl(getContext(), handler);
    }

    @Override
    @Initializer
    public void initWithToolbar(int toolbarLayoutId, int toolbarLayoutHeightResId) {
        try (TraceEvent te = TraceEvent.scoped("ToolbarControlContainer.initWithToolbar")) {
            mToolbarContainer = findViewById(R.id.toolbar_container);
            mToolbarLayoutHeight = getResources().getDimensionPixelSize(toolbarLayoutHeightResId);
            ViewStub toolbarStub = findViewById(R.id.toolbar_stub);
            toolbarStub.setLayoutResource(toolbarLayoutId);
            View toolbar = toolbarStub.inflate();
            mutateHairlineLayoutParams().setAnchorId(toolbar.getId());
        }
    }

    @Override
    public void onTabOrModelChanged(boolean incognito) {
        boolean incognitoChanged = mIncognito != incognito;
        if (incognitoChanged) {
            mIncognito = incognito;
            // Invalidate top-left corner overlay to redraw with updated incognito state color.
            if (mTopLeftCornerOverlayView != null) {
                mTopLeftCornerOverlayView.invalidate();
            }
        }

        if (!DeviceFormFactor.isNonMultiDisplayContextOnTablet(getContext())
                || getBackground() == null) {
            return;
        }

        if (incognitoChanged) {
            maybeUpdateTempTabStripDrawableBackground(incognito, getAppHeaderState());
        }
    }

    @Override
    protected void onSizeChanged(int newW, int newH, int oldW, int oldH) {
        if (ChromeFeatureList.sDebugToolbarPositioning.isEnabled()) {
            Log.i(TAG, "[TopControlsPositioning] onSizeChanged newH=" + newH + " oldH=" + oldH);
        }
        if (newH != oldH && mHeightChangedSupplier != null) {
            mHeightChangedSupplier.set(newH);
        }
    }

    public void setOnHeightChangedListener(
            @Nullable SettableNonNullObservableSupplier<Integer> heightChangedSupplier) {
        mHeightChangedSupplier = heightChangedSupplier;
    }

    public void onPageLoadStopped() {
        ((ToolbarViewResourceAdapter) getToolbarResourceAdapter()).onPageLoadStopped();
    }

    public void onContentViewScrollingStateChanged(boolean scrolling) {
        ((ToolbarViewResourceAdapter) getToolbarResourceAdapter())
                .onContentViewScrollingStateChanged(scrolling);
    }

    @Override
    public void setCompositorBackgroundInitialized() {
        mIsCompositorInitialized = true;
        updateBackgroundColor();
        if (mPendingTopMargin != null) {
            setTopMargin(mPendingTopMargin);
        }
    }

    @Override
    public void setTopMargin(int topMargin) {
        // https://crbug.com/40736668: Wait until the temporary startup background is cleared so
        // that the height won't be measured by the background image.
        if (hasTempStartupBackground()) {
            mPendingTopMargin = topMargin;
            if (mTopMarginLayoutChangeListener == null) {
                mTopMarginLayoutChangeListener =
                        (view, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
                            if (!hasTempStartupBackground() && mPendingTopMargin != null) {
                                setTopMargin(mPendingTopMargin);
                            }
                        };
                addOnLayoutChangeListener(mTopMarginLayoutChangeListener);
            }
            return;
        }

        clearPendingTopMargin();
        MarginLayoutParams layoutParams = (MarginLayoutParams) getLayoutParams();
        if (layoutParams == null || layoutParams.topMargin == topMargin) {
            return;
        }

        layoutParams.topMargin = topMargin;
        setLayoutParams(layoutParams);
    }

    private boolean hasTempStartupBackground() {
        return !mIsCompositorInitialized && getBackground() != null;
    }

    private void clearPendingTopMargin() {
        mPendingTopMargin = null;
        if (mTopMarginLayoutChangeListener != null) {
            removeOnLayoutChangeListener(mTopMarginLayoutChangeListener);
            mTopMarginLayoutChangeListener = null;
        }
    }

    @Override
    public CoordinatorLayout.LayoutParams mutateLayoutParams() {
        CoordinatorLayout.LayoutParams layoutParams =
                (CoordinatorLayout.LayoutParams) getLayoutParams();
        setLayoutParams(layoutParams);
        return layoutParams;
    }

    @Override
    public CoordinatorLayout.LayoutParams mutateHairlineLayoutParams() {
        CoordinatorLayout.LayoutParams hairlineParams =
                (CoordinatorLayout.LayoutParams) mToolbarHairline.getLayoutParams();
        mToolbarHairline.setLayoutParams(hairlineParams);
        return hairlineParams;
    }

    @Override
    public CoordinatorLayout.LayoutParams mutateToolbarLayoutParams() {
        CoordinatorLayout.LayoutParams toolbarLayoutParams =
                (CoordinatorLayout.LayoutParams) mToolbarView.getLayoutParams();
        mToolbarView.setLayoutParams(toolbarLayoutParams);
        return toolbarLayoutParams;
    }

    @Override
    public void toggleLocationBarOnlyMode(boolean showLocationBarOnly) {
        if (mShowLocationBarOnly == showLocationBarOnly) return;

        mShowLocationBarOnly = showLocationBarOnly;
        if (showLocationBarOnly) {
            mLocationBarView = mToolbar.removeLocationBarView();
            assert mLocationBarView != null
                    : "Trying to remove location bar view from toolbar when there is no location"
                            + " bar";
            mToolbar.getProgressBar().setVisibility(View.GONE);
            mToolbarView.setVisibility(View.GONE);
            mToolbarView.removeView(mLocationBarView);
            mToolbarContainer.addView(mLocationBarView);
            setBackgroundColor(mToolbarDataProvider.getPrimaryColor());
        } else {
            assert mLocationBarView != null
                    : "Trying to restore location bar view to toolbar without removing it first";
            // If the location bar is focused while exiting mini-origin mode (e.g. Omnibox focus
            // triggered during a mini-origin IME animation), preserve its focus and IME session
            // across the ViewGroup move. Otherwise removeView() synchronously clears focus on
            // UrlBar, which cancels Omnibox focus and can re-entrantly invoke
            // InsetsController.hide() inside an in-flight InsetsController.show() animation
            // cancellation (crbug.com/599449103).
            mToolbar.runWhileReparentingLocationBar(
                    () -> {
                        mToolbar.getProgressBar().setVisibility(View.VISIBLE);
                        mToolbarView.setVisibility(View.VISIBLE);
                        if (mToolbarContainer.getFocusedChild() == mLocationBarView) {
                            mToolbarContainer.clearChildFocus(mLocationBarView);
                        }
                        mToolbarContainer.removeView(mLocationBarView);
                        // CoordinatorLayout only updates its processed list of children at measure
                        // time, even if a child is removed. This can cause problems if a reparented
                        // former child has a new type of LayoutParams, triggering a
                        // ClassCastException. We work around this by forcing a re-measure.
                        mToolbarContainer.forceLayout();
                        mToolbarContainer.measure(
                                mToolbarContainer.getMeasuredWidthAndState(),
                                mToolbarContainer.getMeasuredHeightAndState());
                        mToolbar.restoreLocationBarView();
                    });
            setBackgroundColor(Color.TRANSPARENT);
        }
    }

    @Override
    public void addTouchEventObserver(TouchEventObserver observer) {
        mTouchEventObservers.addObserver(observer);
    }

    @Override
    public void removeTouchEventObserver(TouchEventObserver observer) {
        mTouchEventObservers.removeObserver(observer);
    }

    @SuppressLint("RtlHardcoded")
    @Override
    public void setTabStripInputView(@Nullable View view) {
        if (mTabStripInputView == view) return;
        if (mTabStripInputView != null) removeView(mTabStripInputView);
        mTabStripInputView = view;
        mIsTabStripInputViewGesture = false;
        if (view == null) return;
        // Added last so that it sits on top of the other children. Its size and position (via
        // translation) are managed by the caller in compositor coordinates, which are always
        // measured from the physical left edge even in RTL.
        addView(view, new FrameLayout.LayoutParams(0, 0, Gravity.TOP | Gravity.LEFT));
    }

    @Override
    public void destroy() {
        ((ToolbarViewResourceAdapter) getToolbarResourceAdapter()).destroy();
        if (mXrSpaceModeObservableSupplier != null) {
            mXrSpaceModeObservableSupplier.removeObserver(mOnXrSpaceModeChanged);
        }
        if (mToolbarDataProvider != null) {
            mToolbarDataProvider.removeToolbarDataProviderObserver(this);
        }
        if (mDesktopWindowStateManager != null) {
            mDesktopWindowStateManager.removeObserver(this);
        }

        if (mIsVerticalTabsActiveSupplier != null) {
            mIsVerticalTabsActiveSupplier.removeObserver(mVerticalTabsActiveObserver);
            mIsVerticalTabsActiveSupplier = null;
        }

        mVerticalTabsContainerWidthSupplier.removeObserver(mVerticalTabsWidthObserver);
        mVerticalTabsContainerWidthSupplier = ObservableSuppliers.createNonNull(0);
        clearPendingTopMargin();
    }

    @Override
    public void setVisibility(int visibility) {
        mMidVisibilityToggle = true;
        super.setVisibility(visibility);
        mMidVisibilityToggle = false;
    }

    // implements TabStripTransitionDelegate
    @Override
    public void onHeightChanged(int tabStripHeight, int topPadding, boolean applyScrimOverlay) {
        mTabStripHeight = tabStripHeight;
        mTabStripTopPadding = topPadding;
        // When ToolbarSnapshotRefactor is enabled, the tab strip height offset is applied to
        // mToolbarContainer's topMargin (in updateToolbarContainerTopMargin()) rather than
        // mToolbarView's topMargin. Because both mToolbarView and mToolbarHairline are children of
        // mToolbarContainer (which is also offset by getVerticalTabsTopMargin()), neither should
        // include getVerticalTabsTopMargin() in its own topMargin.
        int toolbarViewTopMargin =
                ChromeFeatures.ToolbarSnapshotRefactor.isEnabled() ? 0 : tabStripHeight;
        mutateToolbarLayoutParams().topMargin = toolbarViewTopMargin;

        int toolbarAndTabStripHeight = tabStripHeight + getToolbarHeight();
        mutateHairlineLayoutParams().topMargin =
                ChromeFeatureList.sFixToolbarHairlineRegression.isEnabled()
                        ? toolbarViewTopMargin + mToolbarLayoutHeight
                        : toolbarAndTabStripHeight;
        if (!applyScrimOverlay) {
            setMinimumHeight(toolbarAndTabStripHeight + getToolbarHairlineHeight());
        }

        // Update the find toolbar view or view stub. We only do this for tablets
        // (find_toolbar_tablet_stub) since find_toolbar_stub is used for phone only.
        // TODO (crbug.com/41490042): Let FindToolbar itself decide how to set the top margin.
        {
            View findToolbar = findViewById(R.id.find_toolbar);
            if (findToolbar == null) {
                findToolbar = findViewById(R.id.find_toolbar_tablet_stub);
            }
            if (findToolbar == null) return;

            // Tablet FIP is anchored at the bottom of the toolbar.
            ViewGroup.MarginLayoutParams layoutParams =
                    (ViewGroup.MarginLayoutParams) findToolbar.getLayoutParams();
            layoutParams.topMargin = toolbarAndTabStripHeight;
            findToolbar.setLayoutParams(layoutParams);
        }
        maybeUpdateTempTabStripDrawableBackground(mIncognito, getAppHeaderState());
        updateToolbarHorizontalMargins();
        updateSystemGestureExclusions();
        updateTopLeftCornerOverlay();
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        if (ChromeFeatures.ToolbarSnapshotRefactor.isEnabled() && mToolbarHairline != null) {
            // Set the hairline's top margin to toolbar view when anchored to the bottom of the
            // top toolbar to avoid the hairline's top margin from becoming too big (e.g. toolbar
            // height + tab strip height). When the toolbar is bottom-anchored, the hairline is
            // anchored to the top of the toolbar and its top margin must remain 0.
            CoordinatorLayout.LayoutParams hairlineParams =
                    (CoordinatorLayout.LayoutParams) mToolbarHairline.getLayoutParams();
            int targetTopMargin =
                    hairlineParams.anchorGravity == Gravity.TOP ? 0 : mToolbarLayoutHeight;
            if (hairlineParams.topMargin != targetTopMargin) {
                hairlineParams.topMargin = targetTopMargin;
            }
        }
        updateToolbarContainerTopMargin();

        // Run the measure pass once with the correct params already in place.
        super.onMeasure(widthMeasureSpec, heightMeasureSpec);

        if (ChromeFeatureList.sDebugToolbarPositioning.isEnabled()) {
            if (mMeasureLogBuilder == null) mMeasureLogBuilder = new StringBuilder();
            mMeasureLogBuilder.setLength(0);
            mMeasureLogBuilder
                    .append("[TopControlsPositioning] onMeasure control_container height=")
                    .append(getMeasuredHeight())
                    .append(" top=")
                    .append(getTop())
                    .append(" bottom=")
                    .append(getBottom())
                    .append(" left=")
                    .append(getLeft())
                    .append(" right=")
                    .append(getRight())
                    .append(" translationY=")
                    .append(getTranslationY())
                    .append(" visibility=")
                    .append(getVisibility());
            for (int i = 0; i < getChildCount(); i++) {
                View child = getChildAt(i);
                if (child == null) continue;
                String childName = "";
                try {
                    childName = getResources().getResourceEntryName(child.getId());
                } catch (Exception e) {
                    childName = "id:" + child.getId();
                }
                mMeasureLogBuilder
                        .append("\n  [")
                        .append(childName)
                        .append(" h=")
                        .append(child.getMeasuredHeight())
                        .append(" visibility=")
                        .append(child.getVisibility());
                ViewGroup.LayoutParams lp = child.getLayoutParams();
                if (lp instanceof MarginLayoutParams mlp) {
                    mMeasureLogBuilder
                            .append(" marginT=")
                            .append(mlp.topMargin)
                            .append(" marginB=")
                            .append(mlp.bottomMargin);
                }
                mMeasureLogBuilder.append("]");
            }
            if (mToolbar != null) {
                mMeasureLogBuilder
                        .append("\n  [mToolbar tabStripHeight=")
                        .append(mToolbar.getTabStripHeight())
                        .append("]");
            }
            mMeasureLogBuilder
                    .append("\n  [mToolbarLayoutHeight=")
                    .append(mToolbarLayoutHeight)
                    .append("]");
            Log.i(TAG, mMeasureLogBuilder.toString());
        }
    }

    @Override
    public void onHeightTransitionFinished(boolean success) {
        if (!success) return;

        // Remeasure the control container in the next layout pass if needed. The post is needed due
        // to the existence of ToolbarProgressBar adjusting its position based on ToolbarLayout's
        // layout pass. The control container needs to remeasure based on the new margin in order to
        // retain the up-to-date size with size reduction for the tab strip.

        // This is not done during the transition as it could cause visual glitches.
        new Handler()
                .post(
                        () -> {
                            int minHeight =
                                    mToolbar.getTabStripHeight()
                                            + getToolbarHeight()
                                            + getToolbarHairlineHeight();
                            if (ChromeFeatureList.sDebugToolbarPositioning.isEnabled()) {
                                Log.i(
                                        TAG,
                                        "[TopControlsPositioning] onHeightTransitionFinished"
                                                + " setting minHeight="
                                                + minHeight
                                                + " (tabStrip="
                                                + mToolbar.getTabStripHeight()
                                                + " toolbarHeight="
                                                + getToolbarHeight()
                                                + " hairline="
                                                + getToolbarHairlineHeight()
                                                + ")");
                            }
                            setMinimumHeight(minHeight);
                            ViewUtils.requestLayout(
                                    this, "ToolbarControlContainer.onHeightTransitionFinished");
                        });
    }

    private @Nullable AppHeaderState getAppHeaderState() {
        return mDesktopWindowStateManager == null
                ? null
                : mDesktopWindowStateManager.getAppHeaderState();
    }

    private void maybeUpdateTempTabStripDrawableBackground(
            boolean incognito, @Nullable AppHeaderState appHeaderState) {
        // If compositor is initialized, we don't want to set the background drawable again since
        // it'll block the real tab strip in the compositor.
        if (mIsCompositorInitialized) return;

        boolean isInDesktopWindow = appHeaderState != null && appHeaderState.isInDesktopWindow();
        Drawable backgroundColor =
                new ColorDrawable(
                        TabUiThemeUtil.getTabStripBackgroundColor(
                                getContext(),
                                mIncognito,
                                isInDesktopWindow,
                                !mIsAppInUnfocusedDesktopWindow));
        Drawable backgroundTabImage =
                ResourcesCompat.getDrawable(
                        getContext().getResources(),
                        TabUiThemeUtil.getTabResource(),
                        getContext().getTheme());
        assumeNonNull(backgroundTabImage);
        backgroundTabImage.setTint(
                TabUiThemeUtil.getTabStripSelectedTabColor(getContext(), incognito));
        LayerDrawable backgroundDrawable =
                new LayerDrawable(new Drawable[] {backgroundColor, backgroundTabImage});

        final int backgroundColorIndex = 0;
        // Set background color size to avoid showing behind the toolbar. See crbug.com/479898010.
        backgroundDrawable.setLayerHeight(backgroundColorIndex, mToolbar.getTabStripHeight());

        final int backgroundTabImageIndex = 1;
        // Set image size to match tab size.
        backgroundDrawable.setPadding(0, 0, 0, 0);
        // Tab drawable starts below the tab strip's top padding.
        int tabDrawableHeight = mToolbar.getTabStripHeight() - mTabStripTopPadding;
        backgroundDrawable.setLayerSize(
                backgroundTabImageIndex,
                ViewUtils.dpToPx(getContext(), TabUiThemeUtil.getMaxTabStripTabWidthDp()),
                tabDrawableHeight);
        // Tab should show up at start of layer based on layout.
        backgroundDrawable.setLayerGravity(backgroundTabImageIndex, Gravity.START);

        // When app header state available, set the state accordingly.
        if (appHeaderState != null && appHeaderState.isInDesktopWindow()) {
            backgroundDrawable.setLayerInset(
                    backgroundTabImageIndex,
                    appHeaderState.getLeftPadding(),
                    mTabStripTopPadding,
                    appHeaderState.getRightPadding(),
                    0);
        }

        setBackground(backgroundDrawable);
    }

    /**
     * @param toolbar The toolbar contained inside this control container. Should be called after
     *     inflation is complete.
     * @param toolbarView The toolbar's {@link ViewGroup}.
     * @param isIncognito Whether the toolbar should be initialized with incognito colors.
     * @param constraintsSupplier Used to access current constraints of the browser controls.
     * @param tabSupplier Used to access the current tab state.
     * @param compositorInMotionSupplier Whether there is an ongoing touch or gesture.
     * @param browserStateBrowserControlsVisibilityDelegate Used to keep controls locked when
     *     captures are stale and not able to be taken.
     * @param layoutStateProviderSupplier Used to check the current layout type.
     * @param fullscreenManager Used to check whether in fullscreen.
     * @param toolbarDataProvider The provider for toolbar data.
     * @param desktopWindowStateManager The {@link DesktopWindowStateManager} instance.
     * @param topControlsStacker Used to access top controls state.
     */
    @Initializer
    public void setPostInitializationDependencies(
            Toolbar toolbar,
            ViewGroup toolbarView,
            boolean isIncognito,
            NullableObservableSupplier<@BrowserControlsState Integer> constraintsSupplier,
            Supplier<@Nullable Tab> tabSupplier,
            NonNullObservableSupplier<Boolean> compositorInMotionSupplier,
            BrowserStateBrowserControlsVisibilityDelegate
                    browserStateBrowserControlsVisibilityDelegate,
            OneshotSupplier<LayoutStateProvider> layoutStateProviderSupplier,
            FullscreenManager fullscreenManager,
            ToolbarDataProvider toolbarDataProvider,
            @Nullable DesktopWindowStateManager desktopWindowStateManager,
            TopControlsStacker topControlsStacker) {
        mToolbar = toolbar;
        mIncognito = isIncognito;
        mToolbarDataProvider = toolbarDataProvider;
        mToolbarDataProvider.addToolbarDataProviderObserver(this);
        mDesktopWindowStateManager = desktopWindowStateManager;
        if (mDesktopWindowStateManager != null) {
            mDesktopWindowStateManager.addObserver(this);
        }
        mTopControlsStacker = topControlsStacker;

        BooleanSupplier isVisible = () -> this.getVisibility() == View.VISIBLE;
        mToolbarContainer.setPostInitializationDependencies(
                mToolbar,
                constraintsSupplier,
                tabSupplier,
                compositorInMotionSupplier,
                browserStateBrowserControlsVisibilityDelegate,
                isVisible,
                layoutStateProviderSupplier,
                fullscreenManager,
                () -> mMidVisibilityToggle,
                toolbarDataProvider,
                topControlsStacker);

        mToolbarView = toolbarView;
        assert mToolbarView != null;

        if (mToolbarView instanceof ToolbarTablet) {
            // On tablet, draw a fake tab strip and toolbar until the compositor is
            // ready to draw the real tab strip. (On phone, the toolbar is made entirely
            // of Android views, which are already initialized.)
            maybeUpdateTempTabStripDrawableBackground(isIncognito, getAppHeaderState());

            // Manually setting the top margin of the toolbar hairline. On high density tablets,
            // the rounding for dp -> px conversion can cause off-by-one error for the toolbar
            // hairline top margin, result in a sequence of top UI misalignment.
            // See https://crbug.com/40941027.
            var lp = (MarginLayoutParams) mToolbarHairline.getLayoutParams();
            lp.topMargin = mToolbar.getTabStripHeight() + mToolbarLayoutHeight;
            mToolbarHairline.setLayoutParams(lp);
        }

        assert mToolbarContainer.getResourceAdapter() != null;
        mToolbarContainer
                .getResourceAdapter()
                .addOnResourceReadyCallback(mOnResourceCaptureCallback);
    }

    @Override
    protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        super.onLayout(changed, left, top, right, bottom);
        if (changed) {
            // The size of the container has changed, so the texture capture of
            // the toolbar must be redone.
            // TODO(crbug.com/435771941): using surface sync to improve efficiency
            mToolbarContainer.invalidate();
            if (LibraryLoader.getInstance().isInitialized()) {
                mToolbarContainer.getResourceAdapter().onResourceRequested();
            }
        }
    }

    @Override
    // TODO(crbug.com/40779510): work out why this is causing a lint error
    @SuppressWarnings("Override")
    public boolean gatherTransparentRegion(Region region) {
        // Reset the translation on the control container before attempting to compute the
        // transparent region.
        float translateY = getTranslationY();
        setTranslationY(0);

        ViewUtils.gatherTransparentRegionsForOpaqueView(this, region);

        setTranslationY(translateY);

        return true;
    }

    /**
     * Update whether the control container is ready to have the bitmap representation of itself be
     * captured.
     */
    public void setReadyForBitmapCapture(boolean ready) {
        mToolbarContainer.mReadyForBitmapCapture = ready;
    }

    /**
     * Sets whether the current activity is starting in an unfocused desktop window. This state is
     * set exactly once at startup and is not updated thereafter.
     *
     * @param isAppInUnfocusedDesktopWindow Whether the current activity is in an unfocused desktop
     *     window.
     */
    public void setAppInUnfocusedDesktopWindow(boolean isAppInUnfocusedDesktopWindow) {
        // TODO (crbug/337132433): Observe window focus state changes to update this state.
        mIsAppInUnfocusedDesktopWindow = isAppInUnfocusedDesktopWindow;
    }

    @Override
    public void onPrimaryColorChanged() {
        updateBackgroundColor();
    }

    /** The layout that handles generating the toolbar view resource. */
    // Only publicly visible due to lint warnings.
    public static class ToolbarViewResourceCoordinatorLayout extends ViewResourceCoordinatorLayout {
        private BooleanSupplier mIsMidVisibilityToggle;
        private boolean mReadyForBitmapCapture;

        public ToolbarViewResourceCoordinatorLayout(Context context, AttributeSet attrs) {
            super(context, attrs);
        }

        @Override
        protected ViewResourceAdapter createResourceAdapter() {
            return new ToolbarViewResourceAdapter(this);
        }

        /**
         * @see ToolbarViewResourceAdapter#setPostInitializationDependencies.
         */
        @Initializer
        public void setPostInitializationDependencies(
                Toolbar toolbar,
                NullableObservableSupplier<@BrowserControlsState Integer> constraintsSupplier,
                Supplier<@Nullable Tab> tabSupplier,
                NonNullObservableSupplier<Boolean> compositorInMotionSupplier,
                BrowserStateBrowserControlsVisibilityDelegate
                        browserStateBrowserControlsVisibilityDelegate,
                BooleanSupplier isVisible,
                OneshotSupplier<LayoutStateProvider> layoutStateProviderSupplier,
                FullscreenManager fullscreenManager,
                BooleanSupplier isMidVisibilityToggle,
                ToolbarDataProvider toolbarDataProvider,
                TopControlsStacker topControlsStacker) {
            mIsMidVisibilityToggle = isMidVisibilityToggle;
            ToolbarViewResourceAdapter adapter =
                    ((ToolbarViewResourceAdapter) getResourceAdapter());
            adapter.setPostInitializationDependencies(
                    toolbar,
                    constraintsSupplier,
                    tabSupplier,
                    compositorInMotionSupplier,
                    browserStateBrowserControlsVisibilityDelegate,
                    isVisible,
                    layoutStateProviderSupplier,
                    fullscreenManager,
                    toolbarDataProvider,
                    topControlsStacker);
        }

        @Override
        protected boolean isReadyForCapture() {
            ToolbarViewResourceAdapter adapter =
                    ((ToolbarViewResourceAdapter) getResourceAdapter());
            if (adapter != null && adapter.isCapturingDisabled()) {
                return false;
            }
            // This method is checked when invalidateChildInParent happens. Returning false will
            // prevent the dirty bit from being set in ViewResourceAdapter. This is what we want
            // when the visibility of this view is being toggled. Many of our children report
            // material changes that propagate back up. But we don't care about any of this for
            // capturing as the captures occur below this frame layout.
            return mReadyForBitmapCapture
                    && getVisibility() == VISIBLE
                    && !mIsMidVisibilityToggle.getAsBoolean();
        }
    }

    @VisibleForTesting
    protected static class ToolbarViewResourceAdapter extends ViewResourceAdapter {
        /**
         * Emitted at various points during the in motion observer method. Note that it is not the
         * toolbar that is in motion, but the toolbar's handling of the compositor being in motion.
         * Treat this list as append only and keep it in sync with ToolbarInMotionStage in
         * enums.xml.
         */
        @IntDef({
            ToolbarInMotionStage.SUPPRESSION_ENABLED,
            ToolbarInMotionStage.READINESS_CHECKED,
            ToolbarInMotionStage.NUM_ENTRIES
        })
        @Retention(RetentionPolicy.SOURCE)
        @interface ToolbarInMotionStage {
            int SUPPRESSION_ENABLED = 0;
            int READINESS_CHECKED = 1;
            int NUM_ENTRIES = 2;
        }

        private final int[] mTempPosition = new int[2];
        private final Rect mLocationBarRect = new Rect();
        private final Rect mToolbarRect = new Rect();
        private int mToolbarTopOffsetInCapture;
        private final View mToolbarContainer;
        private final ToolbarHairlineView mToolbarHairline;
        private final Callback<Boolean> mOnCompositorInMotionChange =
                this::onCompositorInMotionChange;

        private Toolbar mToolbar;
        private ConstraintsChecker mConstraintsObserver;
        private Supplier<@Nullable Tab> mTabSupplier;
        private @Nullable NonNullObservableSupplier<Boolean> mCompositorInMotionSupplier;

        private BrowserStateBrowserControlsVisibilityDelegate
                mBrowserStateBrowserControlsVisibilityDelegate;

        private BooleanSupplier mControlContainerIsVisibleSupplier;
        private @Nullable LayoutStateProvider mLayoutStateProvider;
        private FullscreenManager mFullscreenManager;
        private TopControlsStacker mTopControlsStacker;

        private int mControlsToken = TokenHolder.INVALID_TOKEN;

        private boolean mNeedCaptureAfterPageLoad;

        private ToolbarDataProvider mToolbarDataProvider;

        private CharSequence mMostRecentlyCapturedUrl;

        /** Builds the resource adapter for the toolbar. */
        public ToolbarViewResourceAdapter(View toolbarContainer) {
            super(toolbarContainer);
            mToolbarContainer = toolbarContainer;
            mToolbarHairline = mToolbarContainer.findViewById(R.id.toolbar_hairline);
        }

        /**
         * Set the toolbar after it has been dynamically inflated.
         *
         * @param toolbar The browser's toolbar.
         * @param constraintsSupplier Used to access current constraints of the browser controls.
         * @param tabSupplier Used to access the current tab state.
         * @param compositorInMotionSupplier Whether there is an ongoing touch or gesture.
         * @param browserStateBrowserControlsVisibilityDelegate Used to keep controls locked when
         *     captures are stale and not able to be taken.
         * @param controlContainerIsVisibleSupplier Whether the toolbar is visible.
         * @param layoutStateProviderSupplier Used to check the current layout type.
         * @param fullscreenManager Used to check whether in fullscreen.
         * @param toolbarDataProvider The provider for toolbar data.
         * @param topControlsStacker Used to access top controls state.
         */
        @Initializer
        public void setPostInitializationDependencies(
                Toolbar toolbar,
                NullableObservableSupplier<@BrowserControlsState Integer> constraintsSupplier,
                Supplier<@Nullable Tab> tabSupplier,
                NonNullObservableSupplier<Boolean> compositorInMotionSupplier,
                BrowserStateBrowserControlsVisibilityDelegate
                        browserStateBrowserControlsVisibilityDelegate,
                BooleanSupplier controlContainerIsVisibleSupplier,
                OneshotSupplier<LayoutStateProvider> layoutStateProviderSupplier,
                FullscreenManager fullscreenManager,
                ToolbarDataProvider toolbarDataProvider,
                TopControlsStacker topControlsStacker) {
            assert mToolbar == null;
            mToolbar = toolbar;
            mTopControlsStacker = topControlsStacker;

            // These dependencies only matter when ChromeFeatureList.SUPPRESS_TOOLBAR_CAPTURES is
            // enabled. Unfortunately this method is often called before native is initialized,
            // and so we do not know if we'll need them yet. Store all of them, and then
            // conditionally use them when captures are requested.
            mConstraintsObserver =
                    new ConstraintsChecker(this, constraintsSupplier, Looper.getMainLooper());
            mTabSupplier = tabSupplier;
            mCompositorInMotionSupplier = compositorInMotionSupplier;
            mCompositorInMotionSupplier.addSyncObserverAndPostIfNonNull(
                    mOnCompositorInMotionChange);
            mBrowserStateBrowserControlsVisibilityDelegate =
                    browserStateBrowserControlsVisibilityDelegate;
            mControlContainerIsVisibleSupplier = controlContainerIsVisibleSupplier;
            layoutStateProviderSupplier.onAvailable(
                    (layoutStateProvider) -> mLayoutStateProvider = layoutStateProvider);
            mFullscreenManager = fullscreenManager;
            mToolbarDataProvider = toolbarDataProvider;
            mMostRecentlyCapturedUrl = "";
        }

        private boolean isCapturingDisabled() {
            return DeviceInfo.isDesktop()
                    && !ChromeFeatureList.sAndroidToolbarCaptureOnDesktop.isEnabled()
                    && mTopControlsStacker.isScrollingDisabled();
        }

        @Override
        public void triggerBitmapCapture() {
            if (isCapturingDisabled()) {
                return;
            }
            super.triggerBitmapCapture();
        }

        @Override
        public boolean isDirty() {
            return isDirty(super.isDirty(), /* allowInMotion= */ false);
        }

        /**
         * @param viewIsDirty Whether the superclass reports that the view is dirty.
         * @param allowInMotion Whether to skip the in-motion block, for a capture taken as motion
         *     starts, before the controls have moved.
         * @see #isDirty()
         */
        private boolean isDirty(boolean viewIsDirty, boolean allowInMotion) {
            if (isCapturingDisabled()) {
                return false;
            }
            if (!viewIsDirty) {
                CaptureReadinessResult.logCaptureReasonFromResult(
                        CaptureReadinessResult.notReady(
                                TopToolbarBlockCaptureReason.VIEW_NOT_DIRTY));
                return false;
            }

            if (mFullscreenManager != null && mFullscreenManager.getPersistentFullscreenMode()) {
                // The toolbar is never shown during fullscreen, so no point in capturing. The
                // dimensions are likely wrong and will only be restored after fullscreen is
                // exited.
                CaptureReadinessResult.logCaptureReasonFromResult(
                        CaptureReadinessResult.notReady(TopToolbarBlockCaptureReason.FULLSCREEN));
                return false;
            }

            final @LayoutType int layoutType = getCurrentLayoutType();
            if (layoutType != LayoutType.TOOLBAR_SWIPE) {
                // With BCIV enabled, we need a capture after page load before the controls are
                // unlocked. So, only go into this section that potentially blocks the capture
                // if we didn't just load a page.
                if (!mNeedCaptureAfterPageLoad
                        && mConstraintsObserver != null
                        && mTabSupplier != null) {
                    Tab tab = mTabSupplier.get();

                    // TODO(crbug.com/40859837): Understand and fix this for native
                    // pages. It seems capturing is required for some part of theme observers to
                    // work correctly, but it shouldn't be.
                    boolean isNativePage = tab == null || tab.isNativePage();
                    if (!isNativePage && mConstraintsObserver.areControlsLocked()) {
                        mConstraintsObserver.scheduleRequestResourceOnUnlock();
                        CaptureReadinessResult.logCaptureReasonFromResult(
                                CaptureReadinessResult.notReady(
                                        TopToolbarBlockCaptureReason.BROWSER_CONTROLS_LOCKED));
                        return false;
                    }
                }

                // The heavy lifting is done by #onCompositorInMotionChange and the above
                // browser controls state check. This logic only needs to guard against a
                // capture when the controls were partially or fully scrolled off, in the middle
                // of motion, before the view became dirty.
                if (!allowInMotion && mCompositorInMotionSupplier != null) {
                    if (mCompositorInMotionSupplier.get()) {
                        CaptureReadinessResult.logCaptureReasonFromResult(
                                CaptureReadinessResult.notReady(
                                        TopToolbarBlockCaptureReason.COMPOSITOR_IN_MOTION));
                        return false;
                    }
                }
            }

            return checkCaptureReadinessResult();
        }

        /**
         * Returns whether a dirty check for invalidation makes sense at this time.
         *
         * <p>False if either the toolbar is not dirty, or the toolbar is dirty but a capture isn't
         * required at this moment (see {@link TopToolbarBlockCaptureReason}).
         *
         * <p>True if the toolbar is dirty and a new capture is needed.
         */
        private boolean checkCaptureReadinessResult() {
            CaptureReadinessResult isReadyResult =
                    mToolbar == null ? null : mToolbar.isReadyForTextureCapture();
            if (isReadyResult != null
                    && isReadyResult.blockReason == TopToolbarBlockCaptureReason.SNAPSHOT_SAME) {
                // If our view was invalidated but no meaningful properties have changed (which is
                // what SNAPSHOT_SAME implies), we can safely avoid re-checking until the next view
                // invalidation.
                setDirtyRectEmpty();
            }

            CaptureReadinessResult.logCaptureReasonFromResult(isReadyResult);
            return isReadyResult == null ? false : isReadyResult.isReady;
        }

        @Override
        public void onCaptureStart(Canvas canvas, Rect dirtyRect) {
            RecordHistogram.recordEnumeratedHistogram(
                    "Android.Toolbar.BitmapCapture",
                    ToolbarCaptureType.TOP,
                    ToolbarCaptureType.NUM_ENTRIES);

            // Erase the canvas because assets drawn are not fully opaque and therefore painting
            // twice would be bad.
            canvas.save();
            canvas.clipRect(0, 0, mToolbarContainer.getWidth(), mToolbarContainer.getHeight());
            canvas.drawColor(0, PorterDuff.Mode.CLEAR);
            canvas.restore();

            mToolbar.setTextureCaptureMode(true);
        }

        @Override
        public void onCaptureEnd() {
            mToolbar.setTextureCaptureMode(false);
            mMostRecentlyCapturedUrl = mToolbarDataProvider.getUrlBarData().displayText;
        }

        @Override
        public long createNativeResource() {
            computeToolbarDrawingRects(mToolbarRect, mLocationBarRect);

            int shadowHeight = mToolbarHairline.getHeight();
            return ResourceFactory.createToolbarContainerResource(
                    mToolbarRect, mLocationBarRect, shadowHeight);
        }

        /**
         * Computes the toolbar and location bar rects, in the toolbar container's space, from the
         * current state of the Android views.
         *
         * <p>Also updates {@link #mToolbarTopOffsetInCapture} to the current layout, including when
         * drawing the toolbar without a capture, see {@link
         * ToolbarControlContainer#getToolbarDrawingRects}. With Controls-in-Browser, the toolbar
         * captures aren't drawn, and the toolbars drawn without them are positioned with this
         * offset, so it must match the rects computed here.
         *
         * @param toolbarRectOut Populated with the toolbar's rect.
         * @param locationBarRectOut Populated with the location bar content's rect.
         */
        void computeToolbarDrawingRects(Rect toolbarRectOut, Rect locationBarRectOut) {
            mToolbar.getPositionRelativeToContainer(mToolbarContainer, mTempPosition);
            toolbarRectOut.set(
                    mTempPosition[0],
                    mTempPosition[1],
                    mToolbarContainer.getWidth(),
                    mTempPosition[1] + mToolbar.getHeight());
            // When drawing edge-to-edge (e.g. a themed NTP), the toolbar is padded at the top to
            // extend behind the status bar. That strip is part of the bitmap, but not part of the
            // toolbar height the browser controls reserve, so, like the tab strip, it counts as
            // capture content sitting above the toolbar. This is deliberately kept out of
            // mToolbarRect, which also sizes the compositor's toolbar background layer.
            mToolbarTopOffsetInCapture = mTempPosition[1] + mToolbar.getEdgeToEdgeTopPadding();

            mToolbar.getLocationBarContentRect(locationBarRectOut);
            locationBarRectOut.offset(mTempPosition[0], mTempPosition[1]);
        }

        /**
         * Returns where the toolbar's content starts inside the most recent capture: the toolbar's
         * top edge, plus any edge-to-edge top padding drawn above its content. It is written when
         * capturing, in {@link #createNativeResource()}, so it keeps describing the bitmap the
         * compositor is holding even after the view hierarchy has been re-laid out (e.g. the
         * edge-to-edge padding is removed on navigating away from the NTP before a new capture is
         * taken). 0 until the first capture, when there is no bitmap to position. It is also
         * written when drawing the toolbar without a capture, see {@link
         * #computeToolbarDrawingRects}.
         *
         * @see ToolbarControlContainer#getToolbarTopOffsetInCapture()
         */
        int getToolbarTopOffsetInCapture() {
            return mToolbarTopOffsetInCapture;
        }

        public void onPageLoadStopped() {
            if (isCapturingDisabled()) {
                return;
            }
            // With capture suppression, we don't capture after navigating. Instead, we schedule
            // a capture to happen when the controls become unlocked. With BCIV, there is no
            // surface sync, so it's more likely to scroll before the capture is complete. To
            // fix this, we capture after page load finishes. This is late enough in navigation
            // to not delay other important tasks on the main thread, and early enough so we
            // have a capture available before the controls are unlocked.
            mNeedCaptureAfterPageLoad = true;
            onResourceRequested();
            mNeedCaptureAfterPageLoad = false;
        }

        private boolean shouldSampleStaleCaptureHistogram() {
            return sForceStaleCaptureHistogram || Math.random() < SAMPLE_STALE_CAPTURE_PROBABILITY;
        }

        public void onContentViewScrollingStateChanged(boolean scrolling) {
            if (isCapturingDisabled()) {
                return;
            }
            if (scrolling
                    && mControlsToken == TokenHolder.INVALID_TOKEN
                    && !mConstraintsObserver.areControlsLocked()
                    && shouldSampleStaleCaptureHistogram()) {
                boolean isCaptureStale =
                        !mToolbarDataProvider
                                .getUrlBarData()
                                .displayText
                                .equals(mMostRecentlyCapturedUrl);
                RecordHistogram.recordBooleanHistogram(
                        "Android.Toolbar.StaleCapturedUrlOnScroll.Subsampled", isCaptureStale);
            }
        }

        public void destroy() {
            if (mConstraintsObserver != null) {
                mConstraintsObserver.destroy();
            }
            if (mCompositorInMotionSupplier != null) {
                mCompositorInMotionSupplier.removeObserver(mOnCompositorInMotionChange);
            }
        }

        private void onCompositorInMotionChange(Boolean compositorInMotion) {
            if (mToolbar == null
                    || mBrowserStateBrowserControlsVisibilityDelegate == null
                    || mControlContainerIsVisibleSupplier == null) {
                return;
            }
            if (isCapturingDisabled()) {
                if (mControlsToken != TokenHolder.INVALID_TOKEN) {
                    mBrowserStateBrowserControlsVisibilityDelegate.releasePersistentShowingToken(
                            mControlsToken);
                    mControlsToken = TokenHolder.INVALID_TOKEN;
                }
                return;
            }

            RecordHistogram.recordEnumeratedHistogram(
                    "Android.TopToolbar.InMotionStage",
                    ToolbarInMotionStage.SUPPRESSION_ENABLED,
                    ToolbarInMotionStage.NUM_ENTRIES);

            if (Boolean.FALSE.equals(compositorInMotion)) {
                if (mControlsToken == TokenHolder.INVALID_TOKEN) {
                    // Only needed when the ConstraintsChecker doesn't drive the capture.
                    // TODO(crbug.com/40244055): Make this post a task similar to
                    // ConstraintsChecker.
                    onResourceRequested();
                } else {
                    mBrowserStateBrowserControlsVisibilityDelegate.releasePersistentShowingToken(
                            mControlsToken);
                    mControlsToken = TokenHolder.INVALID_TOKEN;
                }
            } else if (Boolean.TRUE.equals(compositorInMotion) && super.isDirty()) {
                if (mControlContainerIsVisibleSupplier.getAsBoolean()) {
                    CaptureReadinessResult captureReadinessResult =
                            mToolbar.isReadyForTextureCapture();
                    CaptureReadinessResult.logCaptureReasonFromResult(captureReadinessResult);
                    RecordHistogram.recordEnumeratedHistogram(
                            "Android.TopToolbar.InMotionStage",
                            ToolbarInMotionStage.READINESS_CHECKED,
                            ToolbarInMotionStage.NUM_ENTRIES);
                    if (captureReadinessResult.blockReason
                            == TopToolbarBlockCaptureReason.SNAPSHOT_SAME) {
                        setDirtyRectEmpty();
                    } else {
                        // Motion is starting, and we don't have a good capture. Lock the
                        // controls so that we keep using the Java view. After the touch
                        // event is over we'll unlock and try to capture.
                        mControlsToken =
                                mBrowserStateBrowserControlsVisibilityDelegate
                                        .showControlsPersistentAndClearOldToken(mControlsToken);
                        // Utilize posted task in ConstraintsChecker to drive new capture.
                        mConstraintsObserver.scheduleRequestResourceOnUnlock();
                        CaptureReadinessResult.logCaptureReasonFromResult(
                                CaptureReadinessResult.notReady(
                                        TopToolbarBlockCaptureReason.COMPOSITOR_IN_MOTION));
                    }
                } else if (ChromeFeatureList.sToolbarCaptureFixForSPAs.isEnabled()
                        && isDirty(super.isDirty(), /* allowInMotion= */ true)) {
                    // The controls are scrolled partially or fully off, so the compositor shows
                    // the capture, and locking would snap them back into view. Captures are
                    // blocked for the rest of the motion, so refresh it now, e.g. after a
                    // same-document navigation changed the URL while the controls were hidden.
                    triggerBitmapCapture();
                }
            }
        }

        private @LayoutType int getCurrentLayoutType() {
            return mLayoutStateProvider == null
                    ? LayoutType.NONE
                    : mLayoutStateProvider.getActiveLayoutType();
        }
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        // Don't eat the event if we don't have a handler.
        if (mSwipeGestureListener == null) return false;

        // Don't react on touch events if the toolbar container is not fully visible.
        if (!isToolbarContainerFullyVisible()) return true;

        // Don't consume the event if it is below the toolbar container, in an area not covered by
        // any stacked child (such as the tablet find toolbar or the tab sharing toolbar), so that
        // it reaches views below. Touches on a stacked child's background are still consumed.
        if (getBelowToolbarTouchArea(event) == BelowToolbarTouchArea.UNCOVERED) return false;

        // If we have ACTION_DOWN in this context, that means either no child consumed the event or
        // this class is the top UI at the event position. Then, we don't need to feed the event to
        // mGestureDetector here because the event is already once fed in onInterceptTouchEvent().
        // For ACTION_DOWN on the tab strip, return false so that the event is passed to the
        // CompositorViewHolder and handled by the tab strip.
        if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
            return !isOnTabStrip(event);
        }

        return mSwipeGestureListener.onTouchEvent(event);
    }

    @Override
    public boolean onInterceptTouchEvent(MotionEvent event) {
        // If the container is not fully visible, intercept the event here.
        if (!isToolbarContainerFullyVisible()) return true;
        // Gestures that start on the tab strip input view are left to it for their whole duration,
        // so that it isn't sent a cancel if the pointer moves off of it.
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            mIsTabStripInputViewGesture = isOnTabStripInputView(event);
        }
        boolean isTabStripInputViewGesture = mIsTabStripInputViewGesture;
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
            mIsTabStripInputViewGesture = false;
        }
        if (isTabStripInputViewGesture) return false;
        // If the touch is on the tab strip, intercept the event here.
        if (isOnTabStrip(event)) return true;
        // Don't intercept touches below the toolbar container while a child is stacked there, so
        // that they are not treated as toolbar swipes, whether they are on the stacked child (e.g.
        // a drag in the find toolbar's text field) or in the uncovered area around it.
        if (getBelowToolbarTouchArea(event) != BelowToolbarTouchArea.NOT_APPLICABLE) return false;

        if (mSwipeGestureListener != null && mSwipeGestureListener.onTouchEvent(event)) return true;

        for (TouchEventObserver o : mTouchEventObservers) {
            if (o.onInterceptTouchEvent(event)) return true;
        }

        return false;
    }

    private boolean isOnTabStrip(MotionEvent e) {
        // If the tab strip is showing, allow the tab strip to consume its gestures.
        // Otherwise, permit bottom toolbar to handle swipe up gesture to open tab switcher.
        int tabStripHeight = mToolbar.getTabStripHeight();
        return tabStripHeight != 0 && e.getY() <= tabStripHeight;
    }

    private boolean isOnTabStripInputView(MotionEvent e) {
        View view = mTabStripInputView;
        if (view == null || view.getVisibility() != View.VISIBLE) return false;
        float x = view.getX();
        float y = view.getY();
        return e.getX() >= x
                && e.getX() < x + view.getWidth()
                && e.getY() >= y
                && e.getY() < y + view.getHeight();
    }

    /**
     * Returns where a touch falls relative to the visible children, other than the toolbar
     * container, that extend below the toolbar container (such as the tablet find toolbar or the
     * tab sharing toolbar):
     *
     * <ul>
     *   <li>{@link BelowToolbarTouchArea#ON_STACKED_CHILD} if the touch is below the toolbar
     *       container and inside one of these children.
     *   <li>{@link BelowToolbarTouchArea#UNCOVERED} if the touch is below the toolbar container, at
     *       least one such child exists, and the touch is outside all of them.
     *   <li>{@link BelowToolbarTouchArea#NOT_APPLICABLE} otherwise, including whenever no child
     *       extends below the toolbar container, so that touch handling is unchanged (see
     *       crbug.com/553578467).
     * </ul>
     */
    private @BelowToolbarTouchArea int getBelowToolbarTouchArea(MotionEvent e) {
        float x = e.getX();
        float y = e.getY();
        if (mToolbarContainer == null) return BelowToolbarTouchArea.NOT_APPLICABLE;
        int toolbarBottom = mToolbarContainer.getBottom();
        if (y <= toolbarBottom) return BelowToolbarTouchArea.NOT_APPLICABLE;

        boolean hasStackedChildBelowToolbar = false;
        for (int i = 0; i < getChildCount(); i++) {
            View child = getChildAt(i);
            if (child == mToolbarContainer || child.getVisibility() != VISIBLE) continue;
            child.getHitRect(mTouchHitRect);
            if (mTouchHitRect.bottom <= toolbarBottom) continue;
            if (mTouchHitRect.contains((int) x, (int) y)) {
                return BelowToolbarTouchArea.ON_STACKED_CHILD;
            }
            hasStackedChildBelowToolbar = true;
        }
        return hasStackedChildBelowToolbar
                ? BelowToolbarTouchArea.UNCOVERED
                : BelowToolbarTouchArea.NOT_APPLICABLE;
    }

    /** Returns whether or not the toolbar container is fully visible on screen. */
    private boolean isToolbarContainerFullyVisible() {
        return mToolbarContainer.getVisibility() == VISIBLE;
    }

    private void onToolbarCaptureUpdated(Resource toolbarCaptureResource) {
        Rect newSize = toolbarCaptureResource.getBitmapSize();
        if (mToolbarCaptureSize.equals(newSize)) return;

        mToolbarCaptureSize.set(toolbarCaptureResource.getBitmapSize());
        if (mToolbar != null) {
            mToolbar.onCaptureSizeUpdated();
        }
    }

    @Override
    public int getToolbarCaptureHeight() {
        return mToolbarCaptureSize.height();
    }

    /** Returns the measured height of the entire container, minus the tabstrip's height. */
    public int getControlContainerHeightExcludingTabStrip() {
        return getMeasuredHeight() - mToolbar.getTabStripHeight();
    }

    /**
     * Returns the y-offset, in px, at which the toolbar's content appears inside the current
     * capture; that is, how much of the capture sits above the toolbar, such as the tabstrip or the
     * status bar padding added when drawing edge-to-edge. Measured against the view that is
     * actually rasterized, at the moment of rasterization, so it needs no reconciliation with
     * separately measured view heights and stays correct while the capture is stale.
     */
    public int getToolbarTopOffsetInCapture() {
        return ((ToolbarViewResourceAdapter) getToolbarResourceAdapter())
                .getToolbarTopOffsetInCapture();
    }

    private class SwipeGestureListenerImpl extends SwipeGestureListener {
        public SwipeGestureListenerImpl(Context context, SwipeHandler handler) {
            super(context, handler);
        }

        @Override
        public boolean shouldRecognizeSwipe(MotionEvent e1, MotionEvent e2) {
            if (isOnTabStrip(e1)) return false;
            if (mToolbar != null && mToolbar.shouldIgnoreSwipeGesture()) return false;
            if (KeyboardVisibilityDelegate.getInstance()
                    .isKeyboardObscuring(ToolbarControlContainer.this)) {
                return false;
            }
            return true;
        }
    }

    void setToolbarForTesting(Toolbar testToolbar) {
        mToolbar = testToolbar;
    }

    void setToolbarHairlineForTesting(View hairline) {
        mToolbarHairline = hairline;
    }

    int getLeftMarginForTesting() {
        return mLeftMargin;
    }

    int getRightMarginForTesting() {
        return mRightMargin;
    }

    ToolbarViewResourceCoordinatorLayout getToolbarContainerForTesting() {
        return mToolbarContainer;
    }

    public void setXrSpaceModeObservableSupplierMaybe(
            NonNullObservableSupplier<Boolean> xrSpaceModeObservableSupplier) {
        if (mXrSpaceModeObservableSupplier == null) {
            mXrSpaceModeObservableSupplier = xrSpaceModeObservableSupplier;
            mXrSpaceModeObservableSupplier.addSyncObserver(mOnXrSpaceModeChanged);
        }
    }

    @Override
    public void onAppHeaderStateChanged(AppHeaderState newState) {
        updateToolbarHorizontalMargins();
        updateSystemGestureExclusions();
        updateTopLeftCornerOverlay();
        updateToolbarContainerTopMargin();
    }

    @Override
    public void onDesktopWindowingModeChanged(boolean isInDesktopWindow) {
        updateTopLeftCornerOverlay();
        updateToolbarContainerTopMargin();
    }

    public void setIsVerticalTabsActiveSupplier(NonNullObservableSupplier<Boolean> supplier) {
        if (mIsVerticalTabsActiveSupplier != null) {
            mIsVerticalTabsActiveSupplier.removeObserver(mVerticalTabsActiveObserver);
        }
        mIsVerticalTabsActiveSupplier = supplier;
        if (mIsVerticalTabsActiveSupplier != null) {
            mIsVerticalTabsActiveSupplier.addSyncObserver(mVerticalTabsActiveObserver);
        }
        onVerticalTabsActiveChanged();
    }

    private void onVerticalTabsActiveChanged() {
        updateTopLeftCornerOverlay();
        updateToolbarHorizontalMargins();
        updateSystemGestureExclusions();
        updateToolbarContainerTopMargin();
    }

    /**
     * Updates the top margin of {@code mToolbarContainer} to account for the horizontal tab strip
     * height (when {@code ToolbarSnapshotRefactor} is enabled) and any top offset needed when
     * Vertical Tabs is active.
     */
    private void updateToolbarContainerTopMargin() {
        int tabStripHeight =
                ChromeFeatures.ToolbarSnapshotRefactor.isEnabled() && mToolbar != null
                        ? mToolbar.getTabStripHeight()
                        : 0;
        var containerParams = (MarginLayoutParams) mToolbarContainer.getLayoutParams();
        int verticalTabsTopMargin = getVerticalTabsTopMargin();
        int targetTopMargin = tabStripHeight + verticalTabsTopMargin;
        if (containerParams.topMargin != targetTopMargin) {
            containerParams.topMargin = targetTopMargin;
            mToolbarContainer.setLayoutParams(containerParams);
        }
        // Only notify TopControlsStacker when the Vertical Tabs top margin (which contributes to
        // getToolbarHeight()) changes, rather than on horizontal tabStripHeight changes (which are
        // already managed by TabStripTopControlLayer).
        if (mLastVerticalTabsTopMargin != verticalTabsTopMargin) {
            mLastVerticalTabsTopMargin = verticalTabsTopMargin;
            if (mTopControlsStacker != null) {
                mTopControlsStacker.requestLayerUpdatePost(/* requireAnimate= */ false);
            }
        }
        updateBackgroundColor();
    }

    private void updateBackgroundColor() {
        if (mToolbarDataProvider != null
                && (mShowLocationBarOnly || getVerticalTabsTopMargin() > 0)) {
            setBackgroundColor(mToolbarDataProvider.getPrimaryColor());
        } else if (mIsCompositorInitialized) {
            setBackgroundResource(Resources.ID_NULL);
        }
    }

    /**
     * Returns the top margin required for {@code mToolbarContainer} when Vertical Tabs is active
     * and the horizontal tab strip is hidden (height = 0):
     *
     * <ul>
     *   <li>In a freeform window, {@code getCaptionControlsTopOffset()} is 0 (no status bar inside
     *       the window), so the margin is 0 in wide windows and {@code mTopMarginNarrowWidth}
     *       (40dp) when Vertical Tabs auto-hides in narrow windows.
     *   <li>In fullscreen/split-screen with transient app headers, {@code
     *       getCaptionControlsTopOffset()} equals the status bar height, pushing the toolbar below
     *       the status bar into the caption bar region.
     * </ul>
     */
    private int getVerticalTabsTopMargin() {
        if (!isToolbarInAppHeader()) return 0;

        return assertNonNull(getAppHeaderState()).getCaptionControlsTopOffset()
                + mTopMarginNarrowWidth;
    }

    private boolean isVerticalTabsInDesktopWindow() {
        AppHeaderState appHeaderState = getAppHeaderState();
        boolean isVerticalTabsActive =
                mIsVerticalTabsActiveSupplier != null && mIsVerticalTabsActiveSupplier.get();
        return isVerticalTabsActive && appHeaderState != null && appHeaderState.isInDesktopWindow();
    }

    private void updateTopLeftCornerOverlay() {
        assertNonNull(mTopLeftCornerOverlayView);

        boolean enableCorner = isVerticalTabsInDesktopWindow();
        if (enableCorner) {
            mTopLeftCornerOverlayView.setVisibility(View.VISIBLE);
            mTopLeftCornerOverlayView.bringToFront();
        } else {
            mTopLeftCornerOverlayView.setVisibility(View.GONE);
        }
    }

    @Nullable View getTopLeftCornerOverlayViewForTesting() {
        return mTopLeftCornerOverlayView;
    }

    public void setToolbarHorizontalMarginCallback(BiConsumer<Integer, Integer> callback) {
        mToolbarHorizontalMarginCallback = callback;
        if (mToolbarHorizontalMarginCallback != null) {
            updateToolbarHorizontalMargins();
        }
    }

    /**
     * Sets top margin for {@code mToolbarContainer} when Vertical Tabs is auto-hidden due to narrow
     * window width vs when it is shown again or turned off.
     *
     * @param hidden Whether Vertical Tabs is hidden due to narrow window width.
     */
    public void setToolbarContainerTopMarginForAutoHiddenVerticalTab(boolean hidden) {
        mTopMarginNarrowWidth =
                hidden
                        ? getContext()
                                .getResources()
                                .getDimensionPixelSize(R.dimen.tab_strip_height)
                        : 0;
        updateToolbarContainerTopMargin();
    }

    /**
     * Updates the toolbar horizontal margins for the current tab strip height and vertical tabs
     * width.
     */
    public void updateToolbarHorizontalMargins() {
        int leftMargin = 0;
        int rightMargin = 0;
        int vtWidth = mVerticalTabsContainerWidthSupplier.get();
        AppHeaderState appHeaderState = getAppHeaderState();
        boolean isVerticalTabsActive = VerticalTabUtils.isVerticalTabsEnabled(getContext());
        if (appHeaderState != null && appHeaderState.isInDesktopWindow()) {
            if (isVerticalTabsActive) {
                if (vtWidth > 0) {
                    leftMargin = Math.max(0, appHeaderState.getLeftPadding() - vtWidth);
                }
                rightMargin = appHeaderState.getRightPadding();
            } else if (mTabStripHeight == 0) {
                leftMargin = mLeftMargin;
                rightMargin = mRightMargin;
            }
        }
        if (mToolbarHorizontalMarginCallback != null
                && (mLeftMargin != leftMargin || mRightMargin != rightMargin)) {
            mLeftMargin = leftMargin;
            mRightMargin = rightMargin;
            mToolbarHorizontalMarginCallback.accept(leftMargin, rightMargin);
        }
    }

    /**
     * Sets the supplier for the vertical tabs container width used to define system gesture
     * exclusion bounds and toolbar left margin.
     */
    public void setVerticalTabsContainerWidthSupplier(
            @Nullable NonNullObservableSupplier<Integer> supplier) {
        mVerticalTabsContainerWidthSupplier.removeObserver(mVerticalTabsWidthObserver);
        mVerticalTabsContainerWidthSupplier =
                supplier != null ? supplier : ObservableSuppliers.createNonNull(0);
        mVerticalTabsContainerWidthSupplier.addSyncObserver(mVerticalTabsWidthObserver);
        updateToolbarHorizontalMargins();
        updateSystemGestureExclusions();
    }

    /** Returns whether the toolbar is in the same row as the window caption buttons. */
    public boolean isToolbarInAppHeader() {
        return isVerticalTabsInDesktopWindow() && mTabStripHeight == 0;
    }

    @Override
    public void setSystemGestureExclusionRects(List<Rect> rects) {
        AppHeaderState appHeaderState = getAppHeaderState();
        if (isToolbarInAppHeader() && appHeaderState != null && getWidth() > 0) {
            // The left edge of the exclusion rectangle must start at 0 so that toolbar buttons
            // located on the left of the toolbar (such as back, forward, reload, and home buttons)
            // are included in the system gesture exclusion rectangle and receive mouse clicks
            // instead of having mouse clicks intercepted by the system for window dragging.
            int left = 0;
            int right = getWidth() - appHeaderState.getRightPadding();
            int top = appHeaderState.getCaptionControlsTopOffset();
            int bottom = top + appHeaderState.getCaptionControlsHeight();

            Rect exclusionRect = new Rect(left, top, right, bottom);
            super.setSystemGestureExclusionRects(List.of(exclusionRect));
        } else {
            super.setSystemGestureExclusionRects(rects);
        }
    }

    private void updateSystemGestureExclusions() {
        setSystemGestureExclusionRects(List.of());
    }

    public void onXrSpaceModeChanged(Boolean fullSpaceMode) {
        setVisibility(Boolean.TRUE.equals(fullSpaceMode) ? View.INVISIBLE : View.VISIBLE);
    }

    static Runnable forceStaleCaptureHistogramForTesting() {
        sForceStaleCaptureHistogram = true;
        return () -> sForceStaleCaptureHistogram = false;
    }

    @Override
    public void doSynchronousLayout(boolean forceCaptureAfterLayout) {
        int widthSpec = View.MeasureSpec.makeMeasureSpec(getWidth(), View.MeasureSpec.EXACTLY);
        int heightSpec;
        ViewGroup.LayoutParams lp = getLayoutParams();
        if (lp != null && lp.height > 0) {
            heightSpec = View.MeasureSpec.makeMeasureSpec(lp.height, View.MeasureSpec.EXACTLY);
        } else {
            heightSpec = View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED);
        }

        measure(widthSpec, heightSpec);
        layout(getLeft(), getTop(), getLeft() + getMeasuredWidth(), getTop() + getMeasuredHeight());

        if (forceCaptureAfterLayout) {
            ViewResourceAdapter resourceAdapter = getToolbarResourceAdapter();
            resourceAdapter.invalidate(null);
            resourceAdapter.triggerBitmapCapture();
        }
    }

    @Override
    public boolean isCapturingDisabled() {
        if (mToolbarContainer == null) return false;
        ToolbarViewResourceAdapter adapter =
                (ToolbarViewResourceAdapter) getToolbarResourceAdapter();
        return adapter != null && adapter.isCapturingDisabled();
    }
}
