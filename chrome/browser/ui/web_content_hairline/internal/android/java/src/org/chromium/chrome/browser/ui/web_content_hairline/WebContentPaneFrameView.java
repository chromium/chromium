// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.web_content_hairline;

import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.widget.FrameLayout;

import androidx.annotation.ColorInt;
import androidx.annotation.DimenRes;
import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;

import com.google.errorprone.annotations.DoNotMock;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ui.web_content_hairline.WebContentPaneFrameSpec.OutlineStyle;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.styles.IncognitoColors;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;

import java.util.Objects;

/**
 * Canvas-drawn overlay frame for a single WebContents pane. Draws exterior surface corner masks (to
 * visually round the rectangular WebContents surface) and crisp anti-aliased hairline/outline
 * strokes per {@link WebContentPaneFrameSpec}.
 *
 * <p>TODO(crbug.com/590252841): Host the Split View mini-toolbar as a child of this {@link
 * FrameLayout} so exterior corner masks and strokes paint over child overlays.
 */
@NullMarked
@DoNotMock
/* package */ final class WebContentPaneFrameView extends FrameLayout {
    private final Paint mStrokePaint;
    private final Paint mSurfaceMaskPaint;
    private final Paint mRailMaskPaint;
    private final Path mCornerMaskPath = new Path();
    private final Path mStrokePath = new Path();

    private @Nullable WebContentPaneFrameSpec mSpec;
    private boolean mIsIncognito;

    /* package */ WebContentPaneFrameView(Context context) {
        super(context);
        setWillNotDraw(false);
        setClickable(false);
        setFocusable(false);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        setMotionEventSplittingEnabled(false);

        mStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        mStrokePaint.setStyle(Paint.Style.STROKE);
        mStrokePaint.setStrokeJoin(Paint.Join.MITER);
        mStrokePaint.setStrokeCap(Paint.Cap.BUTT);

        mSurfaceMaskPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        mSurfaceMaskPaint.setStyle(Paint.Style.FILL);

        mRailMaskPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        mRailMaskPaint.setStyle(Paint.Style.FILL);

        updateStrokeWidth();
        updateColors();
    }

    /* package */ void applySpec(@Nullable WebContentPaneFrameSpec spec) {
        if (Objects.equals(mSpec, spec)) return;
        @OutlineStyle int oldStyle = getCurrentOutlineStyle();
        mSpec = spec;
        if (oldStyle != getCurrentOutlineStyle()) {
            updateStrokeWidth();
            updateStrokeColor();
        }
        invalidate();
    }

    /* package */ void setIncognitoState(boolean isIncognito) {
        if (mIsIncognito == isIncognito) return;
        mIsIncognito = isIncognito;
        updateColors();
    }

    @Override
    protected void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        updateStrokeWidth();
        updateColors();
    }

    // Paint exterior corner masks and strokes directly on Canvas after children rather than using
    // per-corner XML drawables or ViewOutlineProvider: this overlay sits above sibling WebContents
    // SurfaceViews and native pages, so its interior must stay transparent while asymmetric
    // per-corner radii, dual surface/rail mask tokens, and partial-edge mitered strokes render in a
    // single pass over any child overlays.
    @Override
    protected void dispatchDraw(Canvas canvas) {
        super.dispatchDraw(canvas);
        float width = getWidth();
        float height = getHeight();
        if (mSpec == null || mSpec.isEmpty() || width <= 0f || height <= 0f) {
            mStrokePath.rewind();
            return;
        }

        // Proportionally clamp radii if the view is momentarily smaller than adjacent corner radii.
        float tl = mSpec.getTopLeftRadiusPx();
        float tr = mSpec.getTopRightRadiusPx();
        float bl = mSpec.getBottomLeftRadiusPx();
        float br = mSpec.getBottomRightRadiusPx();
        float radiusScale = 1f;
        if (tl + tr > width) radiusScale = Math.min(radiusScale, width / (tl + tr));
        if (bl + br > width) radiusScale = Math.min(radiusScale, width / (bl + br));
        if (tl + bl > height) radiusScale = Math.min(radiusScale, height / (tl + bl));
        if (tr + br > height) radiusScale = Math.min(radiusScale, height / (tr + br));
        if (radiusScale < 1f) {
            tl *= radiusScale;
            tr *= radiusScale;
            bl *= radiusScale;
            br *= radiusScale;
        }

        // Paint exterior corner masks first so the hairline/outline stroke sits cleanly on top.
        drawExteriorCornerMasks(
                canvas,
                width,
                height,
                tl,
                tr,
                bl,
                br,
                mSpec.shouldUseRailSurfaceForBottomLeft(),
                /* suppressBottomEndCorner= */ false);

        float strokeWidth = mStrokePaint.getStrokeWidth();
        buildStrokePath(mStrokePath, width, height, strokeWidth, radiusScale, mSpec);
        if (!mStrokePath.isEmpty()) {
            canvas.drawPath(mStrokePath, mStrokePaint);
        }
    }

    @VisibleForTesting
    /* package */ void drawExteriorCornerMasks(
            Canvas canvas,
            @Px float width,
            @Px float height,
            @Px float topLeftRadius,
            @Px float topRightRadius,
            @Px float bottomLeftRadius,
            @Px float bottomRightRadius,
            boolean useRailSurfaceForBottomLeft,
            boolean suppressBottomEndCorner) {
        boolean isRtl = getLayoutDirection() == LAYOUT_DIRECTION_RTL;
        drawCornerMask(
                canvas,
                mCornerMaskPath,
                /* cornerX= */ 0f,
                /* cornerY= */ 0f,
                /* arcLeft= */ 0f,
                /* arcTop= */ 0f,
                topLeftRadius,
                /* startAngle= */ 270f,
                mSurfaceMaskPaint);
        drawCornerMask(
                canvas,
                mCornerMaskPath,
                /* cornerX= */ width,
                /* cornerY= */ 0f,
                /* arcLeft= */ width - 2f * topRightRadius,
                /* arcTop= */ 0f,
                topRightRadius,
                /* startAngle= */ 0f,
                mSurfaceMaskPaint);
        if (!(suppressBottomEndCorner && isRtl)) {
            Paint bottomLeftPaint =
                    useRailSurfaceForBottomLeft ? mRailMaskPaint : mSurfaceMaskPaint;
            drawCornerMask(
                    canvas,
                    mCornerMaskPath,
                    /* cornerX= */ 0f,
                    /* cornerY= */ height,
                    /* arcLeft= */ 0f,
                    /* arcTop= */ height - 2f * bottomLeftRadius,
                    bottomLeftRadius,
                    /* startAngle= */ 180f,
                    bottomLeftPaint);
        }
        if (!(suppressBottomEndCorner && !isRtl)) {
            drawCornerMask(
                    canvas,
                    mCornerMaskPath,
                    /* cornerX= */ width,
                    /* cornerY= */ height,
                    /* arcLeft= */ width - 2f * bottomRightRadius,
                    /* arcTop= */ height - 2f * bottomRightRadius,
                    bottomRightRadius,
                    /* startAngle= */ 90f,
                    mSurfaceMaskPaint);
        }
    }

    private static void drawCornerMask(
            Canvas canvas,
            Path outPath,
            float cornerX,
            float cornerY,
            float arcLeft,
            float arcTop,
            float radius,
            float startAngle,
            Paint paint) {
        if (radius <= 0f) return;
        outPath.rewind();
        outPath.moveTo(cornerX, cornerY);
        float arcDiameter = 2f * radius;
        outPath.arcTo(
                arcLeft,
                arcTop,
                arcLeft + arcDiameter,
                arcTop + arcDiameter,
                startAngle,
                -90f,
                /* forceMoveTo= */ false);
        outPath.close();
        canvas.drawPath(outPath, paint);
    }

    private static void buildStrokePath(
            Path outPath,
            float width,
            float height,
            float strokeWidth,
            float radiusScale,
            WebContentPaneFrameSpec spec) {
        outPath.rewind();
        if (strokeWidth <= 0f || width < strokeWidth || height < strokeWidth) return;

        float halfStroke = strokeWidth / 2f;
        float left = halfStroke;
        float top = halfStroke;
        float right = width - halfStroke;
        float bottom = height - halfStroke;
        float maxArcRadius = Math.min(right - left, bottom - top);

        float tl = spec.getTopLeftRadiusPx() * radiusScale;
        float tr = spec.getTopRightRadiusPx() * radiusScale;
        float bl = spec.getBottomLeftRadiusPx() * radiusScale;
        float br = spec.getBottomRightRadiusPx() * radiusScale;

        boolean drawLeft = spec.shouldDrawLeftEdge();
        boolean drawTop = spec.shouldDrawTopEdge();
        boolean drawRight = spec.shouldDrawRightEdge();
        boolean drawBottom = spec.shouldDrawBottomEdge();

        // Single-pane VT bottom-left corner draws the exterior rail mask only with no stroke.
        boolean hasVtRailBl = bl > 0f && spec.shouldUseRailSurfaceForBottomLeft();
        float tlArc = clampArcRadius(drawTop || drawLeft, tl, halfStroke, maxArcRadius);
        float trArc = clampArcRadius(drawTop || drawRight, tr, halfStroke, maxArcRadius);
        float brArc = clampArcRadius(drawBottom || drawRight, br, halfStroke, maxArcRadius);
        boolean allowBottomLeftArc = !hasVtRailBl && (drawBottom || drawLeft);
        float blArc = clampArcRadius(allowBottomLeftArc, bl, halfStroke, maxArcRadius);

        boolean isOpen = false;

        // Left edge (bottom to top) + top-left arc.
        if (drawLeft) {
            float startY = drawBottom ? bottom : height;
            if (blArc > 0f) {
                startY = bottom - blArc;
            } else if (hasVtRailBl) {
                startY = height - bl;
            }
            float endY = drawTop ? top : 0f;
            if (tlArc > 0f) endY = top + tlArc;
            isOpen = appendLine(outPath, left, startY, left, endY, isOpen);
        }
        isOpen = appendArc(outPath, left, top, tlArc, /* startAngle= */ 180f, isOpen);

        // Top edge (left to right) + top-right arc.
        if (drawTop) {
            float startX = drawLeft ? left : 0f;
            if (tlArc > 0f) startX = left + tlArc;
            float endX = drawRight ? right : width;
            if (trArc > 0f) endX = right - trArc;
            isOpen = appendLine(outPath, startX, top, endX, top, isOpen);
        } else {
            isOpen = false;
        }
        float trArcLeft = right - 2f * trArc;
        isOpen = appendArc(outPath, trArcLeft, top, trArc, /* startAngle= */ 270f, isOpen);

        // Right edge (top to bottom) + bottom-right arc.
        if (drawRight) {
            float startY = drawTop ? top : 0f;
            if (trArc > 0f) startY = top + trArc;
            float endY = drawBottom ? bottom : height;
            if (brArc > 0f) endY = bottom - brArc;
            isOpen = appendLine(outPath, right, startY, right, endY, isOpen);
        } else {
            isOpen = false;
        }
        float brArcLeft = right - 2f * brArc;
        float brArcTop = bottom - 2f * brArc;
        isOpen = appendArc(outPath, brArcLeft, brArcTop, brArc, /* startAngle= */ 0f, isOpen);

        // Bottom edge (right to left) + bottom-left arc.
        if (drawBottom) {
            float startX = drawRight ? right : width;
            if (brArc > 0f) startX = right - brArc;
            float endX = drawLeft ? left : 0f;
            if (blArc > 0f) {
                endX = left + blArc;
            } else if (hasVtRailBl) {
                endX = bl;
            }
            isOpen = appendLine(outPath, startX, bottom, endX, bottom, isOpen);
        } else {
            isOpen = false;
        }
        if (!hasVtRailBl) {
            float blArcTop = bottom - 2f * blArc;
            appendArc(outPath, left, blArcTop, blArc, /* startAngle= */ 90f, isOpen);
        }

        if (drawTop && drawRight && drawBottom && drawLeft && !hasVtRailBl) {
            outPath.close();
        }
    }

    private static float clampArcRadius(
            boolean hasArc, float radius, float halfStroke, float maxArcRadius) {
        return hasArc ? Math.max(0f, Math.min(radius - halfStroke, maxArcRadius)) : 0f;
    }

    private static boolean appendLine(
            Path outPath, float startX, float startY, float endX, float endY, boolean isOpen) {
        if (startX == endX && startY == endY) return isOpen;
        if (!isOpen) {
            outPath.moveTo(startX, startY);
        }
        outPath.lineTo(endX, endY);
        return true;
    }

    private static boolean appendArc(
            Path outPath,
            float arcLeft,
            float arcTop,
            float arcRadius,
            float startAngle,
            boolean isOpen) {
        if (arcRadius <= 0f) return isOpen;
        float arcDiameter = 2f * arcRadius;
        outPath.arcTo(
                arcLeft,
                arcTop,
                arcLeft + arcDiameter,
                arcTop + arcDiameter,
                startAngle,
                90f,
                /* forceMoveTo= */ !isOpen);
        return true;
    }

    private @OutlineStyle int getCurrentOutlineStyle() {
        return mSpec != null ? mSpec.getOutlineStyle() : OutlineStyle.DEFAULT;
    }

    private void updateStrokeWidth() {
        @DimenRes
        int widthRes =
                getCurrentOutlineStyle() == OutlineStyle.SPLIT_HIGHLIGHTED
                        ? R.dimen.web_content_pane_highlighted_outline_width
                        : R.dimen.web_content_pane_outline_width;
        float strokeWidth = getResources().getDimension(widthRes);
        if (mStrokePaint.getStrokeWidth() != strokeWidth) {
            mStrokePaint.setStrokeWidth(strokeWidth);
            invalidate();
        }
    }

    private void updateColors() {
        Context context = getContext();
        boolean changed = false;
        @ColorInt int surfaceColor = ChromeColors.getDefaultBgColor(context, mIsIncognito);
        if (mSurfaceMaskPaint.getColor() != surfaceColor) {
            mSurfaceMaskPaint.setColor(surfaceColor);
            changed = true;
        }
        @ColorInt
        int railColor =
                mIsIncognito
                        ? context.getColor(R.color.tab_strip_tablet_bg_incognito)
                        : SemanticColorUtils.getColorSurfaceContainerHighest(context);
        if (mRailMaskPaint.getColor() != railColor) {
            mRailMaskPaint.setColor(railColor);
            changed = true;
        }
        if (changed) {
            invalidate();
        }
        updateStrokeColor();
    }

    private void updateStrokeColor() {
        @ColorInt
        int strokeColor = resolveStrokeColor(getContext(), getCurrentOutlineStyle(), mIsIncognito);
        if (mStrokePaint.getColor() != strokeColor) {
            mStrokePaint.setColor(strokeColor);
            invalidate();
        }
    }

    private static @ColorInt int resolveStrokeColor(
            Context context, @OutlineStyle int outlineStyle, boolean isIncognito) {
        switch (outlineStyle) {
            case OutlineStyle.SPLIT_ACTIVE:
                return isIncognito
                        ? context.getColor(R.color.hairline_stroke_color_light)
                        : SemanticColorUtils.getColorOutline(context);
            case OutlineStyle.SPLIT_INACTIVE:
                return isIncognito
                        ? context.getColor(R.color.divider_color_light)
                        : SemanticColorUtils.getColorOutlineVariant(context);
            case OutlineStyle.SPLIT_HIGHLIGHTED:
                return IncognitoColors.getColorPrimary(context, isIncognito);
            case OutlineStyle.DEFAULT:
            default:
                return IncognitoColors.getDividerLineBgColor(context, isIncognito);
        }
    }

    // ============================================================================================
    // Testing methods
    // ============================================================================================

    /* package */ @Nullable WebContentPaneFrameSpec getSpecForTesting() {
        return mSpec;
    }

    /* package */ @ColorInt
    int getStrokeColorForTesting() {
        return mStrokePaint.getColor();
    }

    /* package */ @Px
    float getStrokeWidthForTesting() {
        return mStrokePaint.getStrokeWidth();
    }

    /* package */ @ColorInt
    int getSurfaceMaskColorForTesting() {
        return mSurfaceMaskPaint.getColor();
    }

    /* package */ @ColorInt
    int getRailMaskColorForTesting() {
        return mRailMaskPaint.getColor();
    }

    /* package */ Path getStrokePathForTesting() {
        return mStrokePath;
    }
}
