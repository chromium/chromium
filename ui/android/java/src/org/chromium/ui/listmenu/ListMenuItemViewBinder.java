// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.listmenu;

import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.text.TextUtils;
import android.view.View;
import android.view.ViewGroup.MarginLayoutParams;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.ImageView;
import android.widget.RadioButton;
import android.widget.TextView;

import androidx.annotation.ColorRes;
import androidx.annotation.StringRes;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.core.widget.ImageViewCompat;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.R;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

/**
 * Class responsible for binding the model of the ListMenuItem and the view. Each item is expected
 * to have at the bare minimum a title (TITLE_ID, or TITLE) or an icon (START_ICON_ID,
 * START_ICON_DRAWABLE). All other properties while recommended, are optional.
 *
 * <p>A list item can contain both a start icon and an end icon.
 */
@NullMarked
public class ListMenuItemViewBinder {
    /** Binds the given property of the model to the view. */
    public static void binder(PropertyModel model, View view, PropertyKey propertyKey) {
        if (propertyKey == ListMenuItemProperties.TITLE_ID) {
            @StringRes int titleId = model.get(ListMenuItemProperties.TITLE_ID);
            if (titleId != 0) {
                getTextView(view).setText(titleId);
            }
        } else if (propertyKey == ListMenuItemProperties.TITLE) {
            CharSequence title = model.get(ListMenuItemProperties.TITLE);
            if (title != null) {
                getTextView(view).setText(title);
            }
        } else if (propertyKey == ListMenuItemProperties.SUBTITLE) {
            TextView subtitleView = view.findViewById(R.id.menu_item_subtitle);
            CharSequence subtitleText = model.get(ListMenuItemProperties.SUBTITLE);
            subtitleView.setText(subtitleText != null ? subtitleText : "");
            subtitleView.setVisibility(TextUtils.isEmpty(subtitleText) ? View.GONE : View.VISIBLE);
        } else if (propertyKey == ListMenuItemProperties.IS_SUBTITLE_ELLIPSIZED_AT_END) {
            TextView subtitleView = view.findViewById(R.id.menu_item_subtitle);
            if (model.get(ListMenuItemProperties.IS_SUBTITLE_ELLIPSIZED_AT_END)) {
                subtitleView.setMaxLines(1);
                subtitleView.setEllipsize(TextUtils.TruncateAt.END);
            } else {
                subtitleView.setEllipsize(null);
                subtitleView.setMaxLines(Integer.MAX_VALUE);
            }
        } else if (propertyKey == ListMenuItemProperties.SHORTCUT_TEXT) {
            TextView shortcutView = getShortcutView(view);
            if (shortcutView != null) {
                CharSequence shortcutText = model.get(ListMenuItemProperties.SHORTCUT_TEXT);
                shortcutView.setText(shortcutText);
                shortcutView.setVisibility(
                        TextUtils.isEmpty(shortcutText) ? View.GONE : View.VISIBLE);
            }
        } else if (propertyKey == ListMenuItemProperties.CONTENT_DESCRIPTION) {
            getTextView(view)
                    .setContentDescription(model.get(ListMenuItemProperties.CONTENT_DESCRIPTION));
        } else if (propertyKey == ListMenuItemProperties.TOOLTIP) {
            view.setTooltipText(model.get(ListMenuItemProperties.TOOLTIP));
        } else if (propertyKey == ListMenuItemProperties.START_ICON_ID) {
            int id = model.get(ListMenuItemProperties.START_ICON_ID);
            // Clear the start icon only when id is Resources.ID_NULL and no other start-icon
            // property is set. If id resolves to a non-null drawable, set the start icon;
            // otherwise leave the start icon untouched.
            if (id == Resources.ID_NULL) {
                setStartIcon(model, view, null);
            } else {
                Drawable drawable = AppCompatResources.getDrawable(view.getContext(), id);
                if (drawable != null) {
                    setStartIcon(model, view, drawable);
                }
            }
        } else if (propertyKey == ListMenuItemProperties.END_ICON_ID) {
            int id = model.get(ListMenuItemProperties.END_ICON_ID);
            Drawable drawable =
                    id == 0 ? null : AppCompatResources.getDrawable(view.getContext(), id);
            setEndIcon(getEndIcon(view), drawable);
        } else if (propertyKey == ListMenuItemProperties.START_ICON_DRAWABLE) {
            setStartIcon(model, view, model.get(ListMenuItemProperties.START_ICON_DRAWABLE));
        } else if (propertyKey == ListMenuItemProperties.START_ICON_BITMAP) {
            Bitmap bitmap = model.get(ListMenuItemProperties.START_ICON_BITMAP);
            if (bitmap == null) {
                // We specifically need to check whether bitmap == null. If we do not, creating a
                // BitmapDrawable from null does not fail; it instead creates an empty drawable and
                // makes it visible. To achieve the correct behavior of hiding the start icon, we
                // therefore need to perform a separate check for the bitmap being null.
                // If hasStartIcon is true, that means a different start icon property was set, so
                // we need to maintain the start icon. If no other start icon property is set and
                // the bitmap is null, we should clear (hide) the start icon.
                hideStartIconIfUnset(model, view);
            } else {
                setStartIcon(model, view, new BitmapDrawable(view.getResources(), bitmap));
            }
        } else if (propertyKey == ListMenuItemProperties.START_ICON_WIDTH) {
            ImageView startIcon = getStartIcon(view);
            if (startIcon != null) {
                int width = model.get(ListMenuItemProperties.START_ICON_WIDTH);
                var layoutParams = startIcon.getLayoutParams();
                layoutParams.width = width;
                startIcon.setLayoutParams(layoutParams);
            }
        } else if (propertyKey == ListMenuItemProperties.END_ICON_WIDTH) {
            ImageView endIcon = getEndIcon(view);
            if (endIcon != null) {
                int width = model.get(ListMenuItemProperties.END_ICON_WIDTH);
                var layoutParams = endIcon.getLayoutParams();
                layoutParams.width = width;
                endIcon.setLayoutParams(layoutParams);
            }
        } else if (propertyKey == ListMenuItemProperties.END_ICON_MARGIN_START) {
            ImageView endIcon = getEndIcon(view);
            if (endIcon != null) {
                int marginStart = model.get(ListMenuItemProperties.END_ICON_MARGIN_START);
                var layoutParams = (MarginLayoutParams) endIcon.getLayoutParams();
                layoutParams.setMarginStart(marginStart);
                endIcon.setLayoutParams(layoutParams);
            }
        } else if (propertyKey == ListMenuItemProperties.GROUP_ID) {
            // Not tracked intentionally because it's mainly for clients to know which group a
            // menu item belongs to.
        } else if (propertyKey == ListMenuItemProperties.MENU_ITEM_ID) {
            // Not tracked intentionally because it's mainly for clients to know which menu item is
            // clicked.
        } else if (propertyKey == ListMenuItemProperties.CLICK_LISTENER) {
            // Not tracked intentionally because it's mainly for setting a custom click listener
            // for an item. The click listener will be expected to be retrieved and used
            // by the component using this binder and not the binder itself.
        } else if (propertyKey == ListMenuItemProperties.HOVER_LISTENER) {
            view.setOnHoverListener(model.get(ListMenuItemProperties.HOVER_LISTENER));
        } else if (propertyKey == ListMenuItemProperties.IS_HIGHLIGHTED) {
            view.setHovered(model.get(ListMenuItemProperties.IS_HIGHLIGHTED));
        } else if (propertyKey == ListMenuItemProperties.IS_IPH_HIGHLIGHTED) {
            // No-op.
        } else if (propertyKey == ListMenuItemProperties.INTENT) {
            // Not tracked intentionally because it's mainly for setting a custom intent
            // for an item. The intent will be expected to be retrieved and used
            // by the component using this binder and not the binder itself.
        } else if (propertyKey == ListMenuItemProperties.KEEP_START_ICON_SPACING_WHEN_HIDDEN) {
            ImageView startIcon = getStartIcon(view);
            if (startIcon != null && startIcon.getVisibility() != View.VISIBLE) {
                // Update the "hidden" visibility type as needed.
                hideStartIcon(
                        startIcon,
                        model.get(ListMenuItemProperties.KEEP_START_ICON_SPACING_WHEN_HIDDEN));
            }
        } else if (propertyKey == ListMenuItemProperties.ENABLED) {
            // Set enabled state on view, textView, and icons (because with some layout files,
            // textView and icons inherit state from view, and sometimes they don't)
            boolean enabled = model.get(ListMenuItemProperties.ENABLED);
            view.setEnabled(enabled);
            getTextView(view).setEnabled(enabled);
            ImageView startIcon = getStartIcon(view);
            if (startIcon != null) {
                startIcon.setEnabled(enabled);
            }
            ImageView endIcon = getEndIcon(view);
            if (endIcon != null) {
                endIcon.setEnabled(enabled);
            }
        } else if (propertyKey == ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID) {
            @ColorRes
            int tintColorId = model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID);
            ListMenuUtils.applyTintToAllIcons(view, tintColorId);
            Boolean shouldTintEndIcon = model.get(ListMenuItemProperties.SHOULD_TINT_END_ICON);
            if (shouldTintEndIcon != null && !shouldTintEndIcon) {
                ImageView endIcon = getEndIcon(view);
                if (endIcon != null) {
                    ImageViewCompat.setImageTintList(endIcon, null);
                }
            }
        } else if (propertyKey == ListMenuItemProperties.SHOULD_TINT_END_ICON) {
            ImageView endIcon = getEndIcon(view);
            if (endIcon != null) {
                Boolean shouldTintEndIcon = model.get(ListMenuItemProperties.SHOULD_TINT_END_ICON);
                if (shouldTintEndIcon != null && !shouldTintEndIcon) {
                    ImageViewCompat.setImageTintList(endIcon, null);
                } else {
                    int tintColorId =
                            model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID);
                    ListMenuUtils.applyTintToAllIcons(endIcon, tintColorId);
                }
            }
        } else if (propertyKey == ListMenuItemProperties.TEXT_APPEARANCE_ID) {
            int textAppearanceId = model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID);
            TextView textView = getTextView(view);
            if (textAppearanceId == Resources.ID_NULL) {
                textView.setTextAppearance(R.style.TextAppearance_DensityAdaptive_ListMenuItem);
            } else {
                textView.setTextAppearance(textAppearanceId);
            }
        } else if (propertyKey == ListMenuItemProperties.SUBTITLE_TEXT_APPEARANCE_ID) {
            int subtitleTextAppearanceId =
                    model.get(ListMenuItemProperties.SUBTITLE_TEXT_APPEARANCE_ID);
            @Nullable TextView subtitleView = view.findViewById(R.id.menu_item_subtitle);
            if (subtitleView != null) {
                if (subtitleTextAppearanceId == Resources.ID_NULL) {
                    subtitleView.setTextAppearance(R.style.TextAppearance_ListMenuItem_Subtitle);
                } else {
                    subtitleView.setTextAppearance(subtitleTextAppearanceId);
                }
            }
        } else if (propertyKey == ListMenuItemProperties.SHORTCUT_TEXT_APPEARANCE_ID) {
            int shortcutTextAppearanceId =
                    model.get(ListMenuItemProperties.SHORTCUT_TEXT_APPEARANCE_ID);
            TextView shortcutView = getShortcutView(view);
            if (shortcutView != null) {
                if (shortcutTextAppearanceId == Resources.ID_NULL) {
                    shortcutView.setTextAppearance(R.style.TextAppearance_ListMenuItem_Shortcut);
                } else {
                    shortcutView.setTextAppearance(shortcutTextAppearanceId);
                }
            }
        } else if (propertyKey == ListMenuItemProperties.VERTICAL_PADDING) {
            // When unset in the model, model.get() defaults to 0. On recycled views, this
            // resets any custom padding from a previous item back to 0. This works because
            // ListMenuItemStyle has no vertical padding by default (content is centered via
            // minHeight). However, if an XML layout or theme ever defines non-zero top/bottom
            // padding in the future, this would become problematic as recycled views would be
            // reset to 0 instead of their layout default.
            int verticalPadding = model.get(ListMenuItemProperties.VERTICAL_PADDING);
            view.setPaddingRelative(
                    view.getPaddingStart(), verticalPadding, view.getPaddingEnd(), verticalPadding);
        } else if (propertyKey == ListMenuItemProperties.IS_TEXT_ELLIPSIZED_AT_END) {
            TextView textView = getTextView(view);
            if (model.get(ListMenuItemProperties.IS_TEXT_ELLIPSIZED_AT_END)) {
                textView.setMaxLines(1);
                textView.setEllipsize(TextUtils.TruncateAt.END);
            } else {
                textView.setEllipsize(null);
            }
        } else if (propertyKey == ListMenuItemProperties.KEY_LISTENER) {
            view.setOnKeyListener(model.get(ListMenuItemProperties.KEY_LISTENER));
        } else if (propertyKey == ListMenuItemProperties.TOUCH_LISTENER) {
            view.setOnTouchListener(model.get(ListMenuItemProperties.TOUCH_LISTENER));
        } else if (propertyKey == ListMenuItemProperties.GENERIC_MOTION_LISTENER) {
            view.setOnGenericMotionListener(
                    model.get(ListMenuItemProperties.GENERIC_MOTION_LISTENER));
        } else if (propertyKey == ListMenuItemProperties.LONG_CLICK_LISTENER) {
            view.setOnLongClickListener(model.get(ListMenuItemProperties.LONG_CLICK_LISTENER));
        } else if (propertyKey == ListMenuItemProperties.ORDER) {
            // Not tracked intentionally because it's used by clients to keep track of items. The
            // order field is used to recreate a SelectionMenuItem when an item is clicked.
        } else if (propertyKey == ListMenuItemProperties.CHECKABLE
                || propertyKey == ListMenuItemProperties.CHECKED
                || propertyKey == ListMenuItemProperties.POSITION) {
            if (!model.containsKey(ListMenuItemProperties.CHECKABLE)
                    || !model.get(ListMenuItemProperties.CHECKABLE)) {
                // Clear any checkable delegate left over from a recycled ListView row in mixed
                // menus (ModelListAdapter rebinds keys present on the old model to reset the view).
                view.setAccessibilityDelegate(null);
            } else {
                view.setAccessibilityDelegate(
                        new View.AccessibilityDelegate() {
                            @Override
                            public void onInitializeAccessibilityNodeInfo(
                                    View host, AccessibilityNodeInfo info) {
                                super.onInitializeAccessibilityNodeInfo(host, info);
                                info.setCheckable(true);
                                info.setChecked(
                                        model.containsKey(ListMenuItemProperties.CHECKED)
                                                && model.get(ListMenuItemProperties.CHECKED));
                                // Note: `info.setCheckable` and `info.setChecked` are applied
                                // to both checkable items and radio buttons.
                                // We use the presence of the POSITION property to determine if a
                                // checkable item should identify specifically as a RadioButton.
                                // A checkable item acts as a RadioButton if and only
                                // if it provides a POSITION.
                                if (model.containsKey(ListMenuItemProperties.POSITION)) {
                                    info.setClassName(RadioButton.class.getName());
                                    int position = model.get(ListMenuItemProperties.POSITION);
                                    info.setCollectionItemInfo(
                                            AccessibilityNodeInfo.CollectionItemInfo.obtain(
                                                    /* rowIndex= */ position,
                                                    /* rowSpan= */ 1,
                                                    /* columnIndex= */ 0,
                                                    /* columnSpan= */ 1,
                                                    /* heading= */ false));
                                }
                            }
                        });
            }
        } else {
            assert false : "Supplied propertyKey not implemented in ListMenuItemProperties.";
        }
    }

    private static TextView getTextView(View view) {
        return (view instanceof TextView text) ? text : view.findViewById(R.id.menu_item_text);
    }

    private static @Nullable ImageView getStartIcon(View view) {
        return view.findViewById(R.id.menu_item_icon);
    }

    private static @Nullable ImageView getEndIcon(View view) {
        return view.findViewById(R.id.menu_item_end_icon);
    }

    private static @Nullable TextView getShortcutView(View view) {
        return view.findViewById(R.id.menu_item_shortcut);
    }

    private static boolean hasStartIcon(PropertyModel model) {
        return (PropertyModel.getFromModelOrDefault(
                                model, ListMenuItemProperties.START_ICON_ID, Resources.ID_NULL)
                        != Resources.ID_NULL)
                || (PropertyModel.getFromModelOrDefault(
                                model, ListMenuItemProperties.START_ICON_DRAWABLE, null)
                        != null)
                || (PropertyModel.getFromModelOrDefault(
                                model, ListMenuItemProperties.START_ICON_BITMAP, null)
                        != null);
    }

    private static boolean shouldKeepStartIconSpacing(PropertyModel model) {
        return model.containsKey(ListMenuItemProperties.KEEP_START_ICON_SPACING_WHEN_HIDDEN)
                && model.get(ListMenuItemProperties.KEEP_START_ICON_SPACING_WHEN_HIDDEN);
    }

    private static void setStartIcon(PropertyModel model, View view, @Nullable Drawable drawable) {
        if (drawable == null) {
            hideStartIconIfUnset(model, view);
        } else {
            showStartIcon(getStartIcon(view), drawable);
        }
    }

    private static void showStartIcon(@Nullable ImageView startIcon, Drawable drawable) {
        // The start icon view is optional and may not be present in all layouts. If it is null, we
        // skip setting the icon.
        if (startIcon == null) return;
        startIcon.setImageDrawable(drawable);
        startIcon.setVisibility(View.VISIBLE);
    }

    private static void hideStartIconIfUnset(PropertyModel model, View view) {
        if (!hasStartIcon(model)) {
            hideStartIcon(getStartIcon(view), shouldKeepStartIconSpacing(model));
        }
    }

    private static void setEndIcon(@Nullable ImageView endIcon, @Nullable Drawable drawable) {
        if (endIcon == null) return;
        if (drawable != null) {
            endIcon.setImageDrawable(drawable);
            endIcon.setVisibility(View.VISIBLE);
        } else {
            hideEndIcon(endIcon);
        }
    }

    private static void hideStartIcon(@Nullable ImageView startIcon, boolean keepIconSpacing) {
        if (startIcon == null) return;
        int targetVisibility = keepIconSpacing ? View.INVISIBLE : View.GONE;
        if (startIcon.getDrawable() == null && startIcon.getVisibility() == targetVisibility) {
            return;
        }
        startIcon.setImageDrawable(null);
        startIcon.setVisibility(targetVisibility);
    }

    private static void hideEndIcon(@Nullable ImageView endIcon) {
        if (endIcon == null) return;
        if (endIcon.getDrawable() == null && endIcon.getVisibility() == View.GONE) {
            return;
        }
        endIcon.setImageDrawable(null);
        endIcon.setVisibility(View.GONE);
    }
}
