// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.scene_layer;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.OffsetTag;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableBooleanPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableFloatPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableIntPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableObjectPropertyKey;

import java.util.List;

/**
 * Property keys for the scene drawn by {@link StaticTabSceneLayer}, covering scene-wide state
 * shared across all {@link #PANES}.
 *
 * <p>For per-pane geometry and state, see {@link StaticTabPane} and {@link StaticTabContent}.
 */
@NullMarked
public final class StaticTabSceneProperties {

    private StaticTabSceneProperties() {}

    /**
     * Whether the layout that owns the scene is the active layout. No tab is drawn while it is not.
     */
    public static final WritableBooleanPropertyKey IS_ACTIVE_LAYOUT =
            new WritableBooleanPropertyKey();

    /**
     * The x-offset (in px) of the panes in {@link StaticTabSceneLayer}'s coordinate space (from the
     * physical left edge, typically {@code CompositorView}'s left edge rather than the Android
     * window's). Primarily used to offset in response to left-anchored side UI.
     */
    public static final WritableFloatPropertyKey CONTENT_OFFSET_X = new WritableFloatPropertyKey();

    /**
     * The y-offset (in px) of the panes in {@link StaticTabSceneLayer}'s coordinate space (from the
     * top edge, typically {@code CompositorView}'s top edge rather than the Android window's).
     * Primarily used to offset in response to the top controls.
     */
    public static final WritableFloatPropertyKey CONTENT_OFFSET_Y = new WritableFloatPropertyKey();

    /**
     * An {@link OffsetTag} that lets the display compositor (Viz) translate the panes at draw time
     * relative to {@link #CONTENT_OFFSET_X} and {@link #CONTENT_OFFSET_Y} without a new browser
     * frame (for example, to follow browser controls scroll offsets).
     *
     * <p>Because {@link OffsetTag} is only an opaque ID and holds no offset itself, pass an {@link
     * OffsetTag} already registered on a provider SurfaceLayer (such as from {@code
     * BrowserControlsOffsetTagsInfo#getContentOffsetTag()}) rather than creating a new one.
     *
     * <p>{@code null} when the browser positions content directly or an ancestor layer already
     * carries a tag.
     */
    public static final WritableObjectPropertyKey<@Nullable OffsetTag> CONTENT_OFFSET_TAG =
            new WritableObjectPropertyKey<>();

    /** The color of the background of the scene, drawn behind all panes. */
    public static final WritableIntPropertyKey BACKGROUND_COLOR = new WritableIntPropertyKey();

    /**
     * The panes to draw, in z-order from back to front. The position of a pane comes from the pane,
     * not from its index. The list is empty if there is no tab to draw. To change the panes, set a
     * new list: a change inside the list is not noticed.
     */
    // TODO(crbug.com/600893472): A change to one pane sets a new list, and the whole scene is
    // pushed again. Push only the pane that changed if this shows up in performance.
    public static final WritableObjectPropertyKey<List<StaticTabPane>> PANES =
            new WritableObjectPropertyKey<>();

    public static final PropertyKey[] ALL_KEYS =
            new PropertyKey[] {
                IS_ACTIVE_LAYOUT,
                CONTENT_OFFSET_X,
                CONTENT_OFFSET_Y,
                CONTENT_OFFSET_TAG,
                BACKGROUND_COLOR,
                PANES
            };
}
