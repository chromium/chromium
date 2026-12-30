// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.ui.edge_to_edge;

import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.CAN_SHOW;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.CAN_SHOW_SCENE_LAYER;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.COLOR;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.DIVIDER_COLOR;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.HAS_CONSTRAINT;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.HEIGHT;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.IS_VISIBLE;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.OFFSET_TAG;
import static org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeBottomChinProperties.Y_OFFSET;

import android.view.View;
import android.view.ViewGroup;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

@NullMarked
class EdgeToEdgeBottomChinViewBinder {
    static class ViewHolder {
        private static final int DEBUG_CHIN_COLOR = 0x8000FFFF; // 50% alpha cyan.
        private static final float DEBUG_CHIN_WIDTH_FRACTION = 0.25f;

        /**
         * The Android view acting as a placeholder for the composited bottom chin. This Android
         * view adapts to match the same height as the bottom chin, to extend over the default
         * bottom chin area / OS navbar area. Note that this view is always transparent, and is thus
         * never actually shown. It exists purely as a placeholder to fix some odd bugs where other
         * Android views don't properly draw into the bottom chin space / get cut-off when trying to
         * cover or follow the bottom chin as it scrolls. See crbug.com/356919563.
         *
         * <p>Exception: when the browser positions the controls (Controls-in-Browser and its scroll
         * mock), this view draws the chin color and is translated with the chin instead.
         */
        public final View mAndroidView;

        /** A handle to the composited edge-to-edge bottom chin scene layer. */
        public EdgeToEdgeBottomChinSceneLayer mSceneLayer;

        /**
         * @param androidView The Android view acting as a placeholder for the composited bottom
         *     chin.
         * @param layer The composited edge-to-edge bottom chin scene layer.
         */
        public ViewHolder(View androidView, EdgeToEdgeBottomChinSceneLayer layer) {
            mAndroidView = androidView;
            mSceneLayer = layer;
            if (BrowserControlsUtils.isBrowserPositioningControls()) {
                EdgeToEdgeUtils.maybeAttachDebugForeground(
                        mAndroidView, DEBUG_CHIN_COLOR, DEBUG_CHIN_WIDTH_FRACTION);
            }
        }
    }

    static void bind(PropertyModel model, ViewHolder viewHolder, PropertyKey propertyKey) {
        // When the browser positions the controls (Controls-in-Browser and its scroll mock), the
        // Android view draws the chin and moves with it, and the composited chin is hidden.
        // TODO(crbug.com/592279081): The bottom controls above the chin are drawn on top of its
        // Android view, so when the chin stays shown, they scroll over it instead of behind it.
        // Once CIB launches, move the chin after the other bottom controls in the layout, see
        // crrev.com/c/8981835.
        boolean isAndroidViewDrawn = BrowserControlsUtils.isBrowserPositioningControls();
        if (Y_OFFSET == propertyKey) {
            viewHolder.mSceneLayer.setYOffset(model.get(Y_OFFSET));
            if (isAndroidViewDrawn) viewHolder.mAndroidView.setTranslationY(model.get(Y_OFFSET));
            updateVisibility(model, viewHolder);
        } else if (HEIGHT == propertyKey) {
            ViewGroup.LayoutParams lp = viewHolder.mAndroidView.getLayoutParams();
            lp.height = model.get(HEIGHT);
            viewHolder.mAndroidView.setLayoutParams(lp);
            viewHolder.mSceneLayer.setHeight(model.get(HEIGHT));
            updateVisibility(model, viewHolder);
        } else if (CAN_SHOW == propertyKey) {
            updateVisibility(model, viewHolder);
        } else if (CAN_SHOW_SCENE_LAYER == propertyKey) {
            viewHolder.mSceneLayer.setCanShow(
                    model.get(CAN_SHOW_SCENE_LAYER) && !isAndroidViewDrawn);
            updateVisibility(model, viewHolder);
        } else if (COLOR == propertyKey) {
            viewHolder.mSceneLayer.setColor(model.get(COLOR));
            if (isAndroidViewDrawn) viewHolder.mAndroidView.setBackgroundColor(model.get(COLOR));
        } else if (DIVIDER_COLOR == propertyKey) {
            viewHolder.mSceneLayer.setDividerColor(model.get(DIVIDER_COLOR));
        } else if (OFFSET_TAG == propertyKey) {
            viewHolder.mSceneLayer.setOffsetTag(model.get(OFFSET_TAG));
        } else if (HAS_CONSTRAINT == propertyKey) {
            viewHolder.mSceneLayer.setHasConstraint(model.get(HAS_CONSTRAINT));
        } else if (IS_VISIBLE == propertyKey) {
            viewHolder.mSceneLayer.setIsVisible(model.get(IS_VISIBLE) && !isAndroidViewDrawn);
        } else {
            assert false : "Unhandled property detected in EdgeToEdgeBottomChinViewBinder!";
        }
    }

    private static void updateVisibility(PropertyModel model, ViewHolder viewHolder) {
        // Even if the chin has scrolled off, the android view should remain in case other browser
        // controls are showing. The presence of the android view is needed to avoid strange
        // transparency / cut-off bugs that happen when scrolling browser controls under bottom
        // inset when drawing edge-to-edge. With Controls-in-Browser, the bottom controls are
        // Android views, which don't hit these bugs, and the view moves with the chin instead.
        //
        // When the Android view draws the chin, it also shows whenever the composited chin would
        // have, e.g. in the Hub while another bottom layer keeps the chin visible.
        // TODO(crbug.com/592279081): Once CIB launches, only the Android view draws the chin, so
        // merge CAN_SHOW and CAN_SHOW_SCENE_LAYER into a single key.
        boolean visible =
                model.get(CAN_SHOW)
                        || (BrowserControlsUtils.isBrowserPositioningControls()
                                && model.get(CAN_SHOW_SCENE_LAYER));
        viewHolder.mAndroidView.setVisibility(visible ? View.VISIBLE : View.GONE);
    }

    // TODO(crbug.com/345383907) Move #bind logic to the compositor MCP method
    static void bindCompositorMCP(
            PropertyModel model,
            EdgeToEdgeBottomChinSceneLayer sceneLayer,
            @Nullable PropertyKey propertyKey) {
        assert propertyKey == null;
    }
}
