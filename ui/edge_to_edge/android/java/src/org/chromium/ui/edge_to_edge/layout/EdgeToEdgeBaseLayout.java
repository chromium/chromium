// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.edge_to_edge.layout;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.PorterDuff.Mode;
import android.graphics.PorterDuffXfermode;
import android.graphics.Rect;
import android.graphics.RenderNode;
import android.util.AttributeSet;
import android.widget.FrameLayout;

import androidx.annotation.ColorInt;
import androidx.core.graphics.Insets;

import org.chromium.base.CommandLine;
import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.UiSwitches;
import org.chromium.ui.base.UiAndroidFeatureMap;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.insets.WindowInsetsUtils;

/**
 * A wrapper layout that adjusts padding based on the current window insets. It ensures it's child
 * views have no overlap with system insets, making them edge to edge compatible.
 *
 * <p>The layout paints the status / navigation bar color according to settings; the layout paints
 * the display cutout black. When display cutout overlaps with the status bar, the display cutout
 * paint will be ignored.
 *
 * <p>When {@code EdgeToEdgeUseRenderNode} is enabled on a hardware-accelerated canvas, each inset
 * region is drawn into its own {@link RenderNode} sized to that rect, keeping direct draw commands
 * out of this layout's display list. Android HWUI treats any view with direct draw commands as
 * potentially covering its entire bounds, which would prevent SurfaceFlinger from receiving a
 * transparent region hint for the interior of this full-window layout (e.g. over a SurfaceView).
 *
 * <p>This layout is meant to be used when the activity is drawing under the system insets.
 */
@NullMarked
public class EdgeToEdgeBaseLayout extends FrameLayout {
    private static final String TAG = "EdgeToEdgeBaseLayout";
    private static final int DEFAULT_NAV_BAR_DIVIDER_SIZE = 1;
    private static final int DISPLAY_CUTOUT_PAINT_COLOR = Color.BLACK;
    private static final int DEBUG_PAINT_COLOR = Color.argb(100, 200, 0, 200);

    private final Rect mViewRect = new Rect();
    private final Rect mStatusBarRect = new Rect();
    private final Rect mNavBarRect = new Rect();
    private final Rect mNavBarDividerRect = new Rect();
    private final Rect mCutoutRectTop = new Rect();
    private final Rect mCutoutRectLeft = new Rect();
    private final Rect mCutoutRectRight = new Rect();
    private final Rect mCaptionBarRect = new Rect();

    private final Rect mStatusBarRectDebug = new Rect(); // Draws at 50% width of the actual rect.
    private final Rect mNavBarRectDebug = new Rect(); // Draws at 50% width of the actual rect.

    private final Paint mDebugPaint = new Paint();
    private final Paint mStatusBarPaint = new Paint();
    private final Paint mNavBarPaint = new Paint();
    private final Paint mNavBarDividerPaint = new Paint();
    private final Paint mDisplayCutoutPaint = new Paint();

    private final RenderNode mStatusBarNode = new RenderNode("StatusBar");
    private final RenderNode mCaptionBarNode = new RenderNode("CaptionBar");
    private final RenderNode mNavBarNode = new RenderNode("NavBar");
    private final RenderNode mNavBarDividerNode = new RenderNode("NavBarDivider");
    private final RenderNode mCutoutTopNode = new RenderNode("CutoutTop");
    private final RenderNode mCutoutLeftNode = new RenderNode("CutoutLeft");
    private final RenderNode mCutoutRightNode = new RenderNode("CutoutRight");
    private final RenderNode mStatusBarDebugNode = new RenderNode("StatusBarDebug");
    private final RenderNode mNavBarDebugNode = new RenderNode("NavBarDebug");

    private boolean mEnableExtraEdgeToEdgeLogging;

    private Insets mStatusBarInsets = Insets.NONE;
    private Insets mNavigationBarInsets = Insets.NONE;
    private Insets mCutoutInsetsTop = Insets.NONE;
    private Insets mCutoutInsetsLeft = Insets.NONE;
    private Insets mCutoutInsetsRight = Insets.NONE;
    private Insets mCaptionBarInsets = Insets.NONE;

    public EdgeToEdgeBaseLayout(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);

        // Nav bar can draw on top of the status bar in landscape using 3-button mode.
        mNavBarPaint.setXfermode(new PorterDuffXfermode(Mode.SRC_OVER));

        mDisplayCutoutPaint.setColor(DISPLAY_CUTOUT_PAINT_COLOR);
        mDebugPaint.setColor(isDebugging() ? DEBUG_PAINT_COLOR : Color.TRANSPARENT);
    }

    private static boolean isDebugging() {
        return CommandLine.getInstance().hasSwitch(UiSwitches.ENABLE_EDGE_TO_EDGE_DEBUG_LAYERS);
    }

    @Override
    public void onDraw(Canvas canvas) {
        // Read once per draw so that all rects in a frame use the same path. If the FeatureList is
        // not initialized yet (e.g. early in the first run), this returns the native default value.
        boolean useRenderNodes =
                canvas.isHardwareAccelerated()
                        && UiAndroidFeatureMap.isEnabled(
                                UiAndroidFeatures.EDGE_TO_EDGE_USE_RENDER_NODE);

        // Draw colors over its padding.
        colorRectOnDraw(canvas, mStatusBarRect, mStatusBarPaint, mStatusBarNode, useRenderNodes);
        // Reuse the status bar color for the caption bar color.
        colorRectOnDraw(canvas, mCaptionBarRect, mStatusBarPaint, mCaptionBarNode, useRenderNodes);
        colorRectOnDraw(canvas, mNavBarRect, mNavBarPaint, mNavBarNode, useRenderNodes);
        colorRectOnDraw(
                canvas, mCutoutRectTop, mDisplayCutoutPaint, mCutoutTopNode, useRenderNodes);
        colorRectOnDraw(
                canvas, mCutoutRectLeft, mDisplayCutoutPaint, mCutoutLeftNode, useRenderNodes);
        colorRectOnDraw(
                canvas, mCutoutRectRight, mDisplayCutoutPaint, mCutoutRightNode, useRenderNodes);
        colorRectOnDraw(
                canvas,
                mNavBarDividerRect,
                mNavBarDividerPaint,
                mNavBarDividerNode,
                useRenderNodes);

        if (isDebugging()) {
            colorRectOnDraw(
                    canvas, mStatusBarRectDebug, mDebugPaint, mStatusBarDebugNode, useRenderNodes);
            colorRectOnDraw(
                    canvas, mNavBarRectDebug, mDebugPaint, mNavBarDebugNode, useRenderNodes);
        }

        if (mEnableExtraEdgeToEdgeLogging) emitExtraEdgeToEdgeLogs();

        super.onDraw(canvas);
    }

    private void emitExtraEdgeToEdgeLogs() {
        Log.i(TAG, "Layout Rects -----");
        Log.i(TAG, "statusBar: " + mStatusBarRect);
        Log.i(TAG, "captionBar: " + mCaptionBarRect);
        Log.i(TAG, "navigationBar: " + mNavBarRect);
        Log.i(TAG, "cutoutRectTop: " + mCutoutRectTop);
        Log.i(TAG, "cutoutRectLeft: " + mCutoutRectLeft);
        Log.i(TAG, "cutoutRectRight: " + mCutoutRectRight);
        Log.i(TAG, "-----");
    }

    @Override
    protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        super.onLayout(changed, left, top, right, bottom);
        updateCachedRects();
    }

    void updateCachedRects() {
        mViewRect.set(getLeft(), getTop(), getRight(), getBottom());
        mStatusBarRect.set(WindowInsetsUtils.toRectInWindow(mViewRect, mStatusBarInsets));
        mNavBarRect.set(WindowInsetsUtils.toRectInWindow(mViewRect, mNavigationBarInsets));
        mCaptionBarRect.set(WindowInsetsUtils.toRectInWindow(mViewRect, mCaptionBarInsets));

        // In landscape mode, status bar can intersect with nav bar.
        if (Rect.intersects(mStatusBarRect, mNavBarRect)) {
            mStatusBarRect.left += mNavigationBarInsets.left;
            mStatusBarRect.right -= mNavigationBarInsets.right;
        }
        // In landscape mode, caption bar can intersect with nav bar. The caption bar often
        // intersects with the status bar, but that's alright since it will share the same color.
        if (Rect.intersects(mCaptionBarRect, mNavBarRect)) {
            mCaptionBarRect.left += mNavigationBarInsets.left;
            mCaptionBarRect.right -= mNavigationBarInsets.right;
        }
        // TODO(crbug.com/400517589): Cleanup display cutout Rects.
        mCutoutRectTop.set(WindowInsetsUtils.toRectInWindow(mViewRect, mCutoutInsetsTop));
        // When display cutout rect is coming from different direction as the status bar and
        // navigation bar, intersect those system bars.
        mCutoutRectLeft.set(WindowInsetsUtils.toRectInWindow(mViewRect, mCutoutInsetsLeft));
        mCutoutRectRight.set(WindowInsetsUtils.toRectInWindow(mViewRect, mCutoutInsetsRight));
        if (!mCutoutRectLeft.isEmpty() || !mCutoutRectRight.isEmpty()) {
            if (Rect.intersects(mStatusBarRect, mCutoutRectLeft)) {
                mStatusBarRect.left += mCutoutInsetsLeft.left;
            }
            if (Rect.intersects(mStatusBarRect, mCutoutRectRight)) {
                mStatusBarRect.right -= mCutoutInsetsRight.right;
            }
            if (Rect.intersects(mCaptionBarRect, mCutoutRectLeft)) {
                mCaptionBarRect.left += mCutoutInsetsLeft.left;
            }
            if (Rect.intersects(mCaptionBarRect, mCutoutRectRight)) {
                mCaptionBarRect.right -= mCutoutInsetsRight.right;
            }
            if (Rect.intersects(mNavBarRect, mCutoutRectLeft)) {
                mNavBarRect.left += mCutoutInsetsLeft.left;
            }
            if (Rect.intersects(mNavBarRect, mCutoutRectRight)) {
                mNavBarRect.right -= mCutoutInsetsRight.right;
            }
        }

        // Set the nav bar divider the last after the nav bar adjustments.
        mNavBarDividerRect.set(getNavBarDividerRectFromInset(mNavigationBarInsets, mNavBarRect));

        if (isDebugging()) {
            mStatusBarRectDebug.set(mStatusBarRect);
            mStatusBarRectDebug.inset(mStatusBarRect.width() / 4, 0);
            mNavBarRectDebug.set(mNavBarRect);
            mNavBarRectDebug.inset(mNavBarRect.width() / 4, 0);
        }
    }

    void setEnableExtraEdgeToEdgeLogging(boolean enableExtraEdgeToEdgeLogging) {
        mEnableExtraEdgeToEdgeLogging = enableExtraEdgeToEdgeLogging;
    }

    void setStatusBarInsets(Insets insets) {
        mStatusBarInsets = insets;
    }

    void setNavigationBarInsets(Insets insets) {
        mNavigationBarInsets = insets;
    }

    void setDisplayCutoutTop(Insets insets) {
        assert insets.top > 0 || Insets.NONE.equals(insets);
        mCutoutInsetsTop = insets;
    }

    void setCaptionBarInsets(Insets insets) {
        mCaptionBarInsets = insets;
    }

    void setDisplayCutoutInsetLeft(Insets insets) {
        assert insets.left > 0 || Insets.NONE.equals(insets);
        mCutoutInsetsLeft = insets;
    }

    void setDisplayCutoutInsetRight(Insets insets) {
        assert insets.right > 0 || Insets.NONE.equals(insets);
        mCutoutInsetsRight = insets;
    }

    void setStatusBarColor(@ColorInt int color) {
        mStatusBarPaint.setColor(color);
        invalidate();
    }

    void setNavBarColor(@ColorInt int color) {
        mNavBarPaint.setColor(color);
        invalidate();
    }

    void setNavBarDividerColor(@ColorInt int color) {
        mNavBarDividerPaint.setColor(color);
        invalidate();
    }

    private static void colorRectOnDraw(
            Canvas canvas, Rect rect, Paint paint, RenderNode node, boolean useRenderNodes) {
        // All paints use SRC_OVER blending, so a fully transparent fill is a no-op.
        if (rect.isEmpty() || paint.getAlpha() == 0) return;

        if (useRenderNodes) {
            node.setPosition(rect);
            node.beginRecording().drawPaint(paint);
            node.endRecording();
            canvas.drawRenderNode(node);
            return;
        }

        // Fallback path for software canvases (e.g. bitmap draws) or when the feature is disabled.
        canvas.save();
        canvas.clipRect(rect);
        canvas.drawPaint(paint);
        canvas.restore();
    }

    private static Rect getNavBarDividerRectFromInset(Insets navBarInsets, Rect navBarRect) {
        Rect navBarDivider = new Rect(navBarRect);
        if (navBarInsets.bottom > 0) { // Divider on the top edge of nav bar.
            navBarDivider.bottom = navBarDivider.top + DEFAULT_NAV_BAR_DIVIDER_SIZE;
        } else if (navBarInsets.left > 0) { // // Divider on the right edge of nav bar.
            navBarDivider.left = navBarDivider.right - DEFAULT_NAV_BAR_DIVIDER_SIZE;
        } else if (navBarInsets.right > 0) { // Divider on the left edge of nav bar.
            navBarDivider.right = navBarDivider.left + DEFAULT_NAV_BAR_DIVIDER_SIZE;
        } else {
            assert navBarInsets.top <= 0 : "Nav bar insets should not be at the top.";
        }

        return navBarDivider;
    }

    Rect getStatusBarRectForTesting() {
        return mStatusBarRect;
    }

    Rect getCaptionBarRectForTesting() {
        return mCaptionBarRect;
    }

    Rect getNavigationBarRectForTesting() {
        return mNavBarRect;
    }

    Rect getNavigationBarDividerRectForTesting() {
        return mNavBarDividerRect;
    }

    Rect getCutoutRectTopForTesting() {
        return mCutoutRectTop;
    }

    Rect getCutoutRectLeftForTesting() {
        return mCutoutRectLeft;
    }

    Rect getCutoutRectRightForTesting() {
        return mCutoutRectRight;
    }
}
