// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.bottomsheet;

import android.view.View;
import android.view.View.OnClickListener;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.GlowSpec;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetView.TouchHandler;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableBooleanPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableFloatPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableIntPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableObjectPropertyKey;

/** Model properties for the BottomSheet component. */
@NullMarked
public class BottomSheetProperties {
    public static final WritableIntPropertyKey SHEET_LAYOUT_MODE = new WritableIntPropertyKey();
    public static final WritableObjectPropertyKey<GlowSpec> GLOW_SPEC =
            new WritableObjectPropertyKey<>();
    public static final WritableIntPropertyKey BACKGROUND_COLOR = new WritableIntPropertyKey();
    public static final WritableBooleanPropertyKey CLOSE_BUTTON_VISIBILITY =
            new WritableBooleanPropertyKey();
    public static final WritableObjectPropertyKey<@Nullable OnClickListener>
            CLOSE_BUTTON_CLICK_LISTENER = new WritableObjectPropertyKey<>();
    public static final WritableBooleanPropertyKey CONTAINER_TOUCH_ENABLED =
            new WritableBooleanPropertyKey();

    public static final WritableObjectPropertyKey<@Nullable View> CONTENT_VIEW =
            new WritableObjectPropertyKey<>();
    public static final WritableObjectPropertyKey<@Nullable View> TOOLBAR_VIEW =
            new WritableObjectPropertyKey<>();
    public static final WritableIntPropertyKey KEYBOARD_CURTAIN_HEIGHT =
            new WritableIntPropertyKey();
    public static final WritableIntPropertyKey CONTAINER_HEIGHT = new WritableIntPropertyKey();
    public static final WritableIntPropertyKey SHEET_WIDTH_PX = new WritableIntPropertyKey();
    public static final WritableObjectPropertyKey<@Nullable CharSequence> ACCESSIBILITY_PANE_TITLE =
            new WritableObjectPropertyKey<>();
    public static final WritableFloatPropertyKey SHEET_TRANSLATION_Y =
            new WritableFloatPropertyKey();
    public static final WritableFloatPropertyKey SHEET_TRANSLATION_X =
            new WritableFloatPropertyKey();
    public static final WritableBooleanPropertyKey HANDLEBAR_VISIBLE =
            new WritableBooleanPropertyKey();
    public static final WritableIntPropertyKey CONTENT_TOP_MARGIN = new WritableIntPropertyKey();
    public static final WritableIntPropertyKey VISIBLE_BACKGROUND_HEIGHT =
            new WritableIntPropertyKey();
    public static final WritableBooleanPropertyKey SHEET_FOCUSABLE =
            new WritableBooleanPropertyKey();
    public static final WritableIntPropertyKey CONTENT_BOTTOM_PADDING =
            new WritableIntPropertyKey();
    public static final WritableIntPropertyKey BACKGROUND_HEIGHT = new WritableIntPropertyKey();
    public static final WritableObjectPropertyKey<TouchHandler> TOUCH_HANDLER =
            new WritableObjectPropertyKey<>();
    public static final WritableObjectPropertyKey<@Nullable OnClickListener>
            HANDLEBAR_CLICK_LISTENER = new WritableObjectPropertyKey<>();
    public static final WritableObjectPropertyKey<@Nullable Runnable>
            TOOLBAR_SIZE_CHANGED_CALLBACK = new WritableObjectPropertyKey<>();
    public static final WritableIntPropertyKey CURRENT_SHEET_STATE = new WritableIntPropertyKey();

    /** Whether the sheet background top corners should be rounded. */
    public static final WritableBooleanPropertyKey TOP_CORNERS_ROUNDED =
            new WritableBooleanPropertyKey();

    public static final PropertyKey[] ALL_KEYS =
            new PropertyKey[] {
                SHEET_LAYOUT_MODE,
                GLOW_SPEC,
                BACKGROUND_COLOR,
                CLOSE_BUTTON_VISIBILITY,
                CLOSE_BUTTON_CLICK_LISTENER,
                CONTAINER_TOUCH_ENABLED,
                CONTENT_VIEW,
                TOOLBAR_VIEW,
                KEYBOARD_CURTAIN_HEIGHT,
                CONTAINER_HEIGHT,
                SHEET_WIDTH_PX,
                ACCESSIBILITY_PANE_TITLE,
                SHEET_TRANSLATION_Y,
                SHEET_TRANSLATION_X,
                HANDLEBAR_VISIBLE,
                CONTENT_TOP_MARGIN,
                VISIBLE_BACKGROUND_HEIGHT,
                SHEET_FOCUSABLE,
                CONTENT_BOTTOM_PADDING,
                BACKGROUND_HEIGHT,
                TOUCH_HANDLER,
                HANDLEBAR_CLICK_LISTENER,
                TOOLBAR_SIZE_CHANGED_CALLBACK,
                CURRENT_SHEET_STATE,
                TOP_CORNERS_ROUNDED
            };

    private BottomSheetProperties() {}
}
