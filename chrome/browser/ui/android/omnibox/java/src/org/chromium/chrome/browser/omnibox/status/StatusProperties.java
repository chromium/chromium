// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.status;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.ColorRes;
import androidx.annotation.DrawableRes;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.core.graphics.drawable.DrawableCompat;
import androidx.core.util.ObjectsCompat;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.status.StatusView.IconTransitionType;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.search_engines.SearchEngineAssets.SearchEngineIcon;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel.ReadableObjectPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableBooleanPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableIntPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableObjectPropertyKey;

/** Model properties for the Status. */
@NullMarked
public class StatusProperties {
    // TODO(wylieb): Investigate the case where we only want to swap the tint (if any).
    /** Encapsulates an icon and tint to allow atomic drawable updates for StatusView. */
    public static class StatusIconResource {
        private @DrawableRes @Nullable Integer mIconRes;
        private @ColorRes int mTint;
        private @Nullable String mIconIdentifier;
        private @Nullable Bitmap mBitmap;
        private @Nullable Drawable mDrawable;
        private @Nullable SearchEngineIcon mSearchEngineIcon;
        private @IconTransitionType int mIconTransitionType = IconTransitionType.CROSSFADE;
        private @Nullable Runnable mCallback;

        /** Constructor for a custom drawable. */
        public StatusIconResource(@Nullable Drawable drawable) {
            mDrawable = drawable;
        }

        /** Constructor for a custom bitmap. */
        public StatusIconResource(
                @Nullable String iconIdentifier, Bitmap bitmap, @ColorRes int tint) {
            mIconIdentifier = iconIdentifier;
            mBitmap = bitmap;
            mTint = tint;
        }

        /** Constructor for an Android resource. */
        public StatusIconResource(@DrawableRes int iconRes, @ColorRes int tint) {
            mIconRes = iconRes;
            mTint = tint;
        }

        /** Constructor for a {@link SearchEngineIcon}. */
        public StatusIconResource(SearchEngineIcon searchEngineIcon, @ColorRes int tint) {
            mSearchEngineIcon = searchEngineIcon;
            mTint = tint;
        }

        /**
         * @return The icon res.
         */
        @DrawableRes
        public int getIconRes() {
            if (mIconRes == null) return 0;
            return mIconRes;
        }

        /** Set the animation transition type for this icon. */
        void setTransitionType(@IconTransitionType int type) {
            mIconTransitionType = type;
        }

        /**
         * @return The animation transition type for this icon.
         */
        @IconTransitionType
        int getTransitionType() {
            return mIconTransitionType;
        }

        /** Returns a {@link Drawable} for this StatusIconResource. */
        public @Nullable Drawable getDrawable(Context context) {
            return getDrawable(context, /* resourceProvider= */ null);
        }

        /**
         * Returns a {@link Drawable} for this StatusIconResource, using {@code resourceProvider}
         * when non-null to avoid repeated XML drawable inflation and color state list lookups.
         */
        public @Nullable Drawable getDrawable(
                Context context, @Nullable OmniboxResourceProvider resourceProvider) {
            if (mBitmap != null) {
                Drawable drawable = new BitmapDrawable(context.getResources(), mBitmap);
                if (mTint != 0) {
                    ColorStateList tint =
                            resourceProvider != null
                                    ? resourceProvider.getColorStateList(mTint)
                                    : context.getColorStateList(mTint);
                    DrawableCompat.setTintList(drawable, tint);
                }
                return drawable;
            } else if (mIconRes != null) {
                if (resourceProvider != null) {
                    return resourceProvider.getTintedDrawable(mIconRes, mTint);
                }
                if (mTint == 0) {
                    return AppCompatResources.getDrawable(context, mIconRes);
                }
                return UiUtils.getTintedDrawable(context, mIconRes, mTint);
            } else if (mSearchEngineIcon != null) {
                Drawable drawable =
                        resourceProvider != null
                                ? mSearchEngineIcon.toDrawable(
                                        context, resourceProvider::getDrawable)
                                : mSearchEngineIcon.toDrawable(context);
                if (mTint != 0) {
                    ColorStateList tint =
                            resourceProvider != null
                                    ? resourceProvider.getColorStateList(mTint)
                                    : context.getColorStateList(mTint);
                    drawable = drawable.mutate();
                    drawable.setTintList(tint);
                }
                return drawable;
            } else if (mDrawable != null) {
                return mDrawable;
            } else {
                return null;
            }
        }

        @Override
        public boolean equals(@Nullable Object other) {
            if (!(other instanceof StatusIconResource)) return false;

            StatusIconResource otherResource = (StatusIconResource) other;
            if (mTint != otherResource.mTint) return false;
            if (!ObjectsCompat.equals(mIconRes, otherResource.mIconRes)) return false;
            if (mBitmap != otherResource.mBitmap) return false;
            if (mDrawable != otherResource.mDrawable) return false;
            if (!ObjectsCompat.equals(mSearchEngineIcon, otherResource.mSearchEngineIcon)) {
                return false;
            }

            return true;
        }

        /**
         * Sets the callback to be run after this icon has been set.
         *
         * @param callback The Runnable to be called. Only works for the ROTATE transition and
         *     called if the animation has run to completion.
         */
        void setAnimationFinishedCallback(Runnable callback) {
            mCallback = callback;
        }

        /**
         * @return the callback to be run after this icon has been set, if any.
         */
        @Nullable Runnable getAnimationFinishedCallback() {
            return mCallback;
        }

        /**
         * @return The icon identifier, used for testing.
         */
        @Nullable String getIconIdentifierForTesting() {
            return mIconIdentifier;
        }
    }

    /**
     * Encapsulates a permission icon for StatusView. Adds a circle background and icon color
     * highlight.
     */
    static class PermissionIconResource extends StatusIconResource {
        // Size of the drawable in the omnibox. This class creates a circle of this size
        // and draw a icon of size INNER_ICON_DP centered in the circle.
        public static final int OMNIBOX_ICON_DP = 24;
        public static final int INNER_ICON_DP = 20;

        private final boolean mIsIncognito;
        private final @StringRes int mContentDescriptionRes;

        PermissionIconResource(@Nullable Drawable drawable, boolean isIncognito) {
            super(drawable);
            mIsIncognito = isIncognito;
            mContentDescriptionRes = 0;
        }

        PermissionIconResource(
                @Nullable Drawable drawable,
                boolean isIncognito,
                @StringRes int contentDescriptionRes) {
            super(drawable);
            mIsIncognito = isIncognito;
            mContentDescriptionRes = contentDescriptionRes;
        }

        /**
         * Returns the resource ID for the accessibility description string associated with the
         * current permission icon. This is used by screen readers to announce the permission status
         * to the user. Can be 0 (unset).
         */
        @StringRes
        int getContentDescriptionRes() {
            return mContentDescriptionRes;
        }

        @Override
        public @Nullable Drawable getDrawable(
                Context context, @Nullable OmniboxResourceProvider resourceProvider) {
            Drawable icon = super.getDrawable(context, resourceProvider);
            if (icon == null) {
                return null;
            }
            assert icon.getIntrinsicWidth() == icon.getIntrinsicHeight();
            int width = ViewUtils.dpToPx(context, OMNIBOX_ICON_DP);
            Bitmap bitmap = Bitmap.createBitmap(width, width, Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(bitmap);
            drawCircleBackground(canvas, context);
            drawCenteredIcon(context, canvas, icon);
            return new BitmapDrawable(context.getResources(), bitmap);
        }

        /** Draws the provided icon at INNER_ICON_DP on the canvas. */
        private void drawCenteredIcon(Context context, Canvas canvas, Drawable icon) {
            int width = canvas.getWidth();
            int iconWidth = ViewUtils.dpToPx(context, INNER_ICON_DP);
            int boundOffset = (width - iconWidth) / 2;
            icon.setBounds(
                    boundOffset, boundOffset, boundOffset + iconWidth, boundOffset + iconWidth);
            icon.draw(canvas);
        }

        /** Draws a circle background on canvas. */
        private void drawCircleBackground(Canvas canvas, Context context) {
            float radius = 0.5f * canvas.getWidth();
            Paint paint = new Paint();
            // Use the dark mode color if in incognito mode.
            final @ColorInt int color =
                    mIsIncognito
                            ? context.getColor(R.color.toolbar_background_primary_dark)
                            : SemanticColorUtils.getToolbarBackgroundPrimary(context);
            paint.setColor(color);
            paint.setAntiAlias(true);
            canvas.drawCircle(radius, radius, radius, paint);
        }
    }

    /** Whether animations are turned on. */
    static final WritableBooleanPropertyKey ANIMATIONS_ENABLED = new WritableBooleanPropertyKey();

    /** The omnibox resource provider. */
    static final ReadableObjectPropertyKey<OmniboxResourceProvider> RESOURCE_PROVIDER =
            new ReadableObjectPropertyKey<>();

    /** The status separator color. */
    static final WritableIntPropertyKey SEPARATOR_COLOR = new WritableIntPropertyKey();

    /** Whether the status view is shown. */
    static final WritableBooleanPropertyKey SHOW_STATUS_VIEW = new WritableBooleanPropertyKey();

    /** The accessibility description read for double tab upon a click on status view. */
    static final WritableIntPropertyKey STATUS_ACCESSIBILITY_DOUBLE_TAP_DESCRIPTION_RES =
            new WritableIntPropertyKey();

    /** The accessibility string shown upon a long click. */
    static final WritableIntPropertyKey STATUS_ACCESSIBILITY_TOAST_RES =
            new WritableIntPropertyKey();

    /** The handler of status click events. */
    static final WritableObjectPropertyKey<View.OnClickListener> STATUS_CLICK_LISTENER =
            new WritableObjectPropertyKey<>();

    /** The corner radius of the status icon. */
    static final WritableIntPropertyKey STATUS_ICON_CORNER_RADIUS = new WritableIntPropertyKey();

    /** The string resource used for the description for security icon. */
    static final WritableIntPropertyKey STATUS_ICON_DESCRIPTION_RES = new WritableIntPropertyKey();

    /** The icon resource. */
    static final WritableObjectPropertyKey<StatusIconResource> STATUS_ICON_RESOURCE =
            new WritableObjectPropertyKey<>();

    /** The StatusView background drawable. */
    static final WritableObjectPropertyKey<Drawable> STATUS_VIEW_BACKGROUND =
            new WritableObjectPropertyKey<>();

    /** Whether hover is enabled on StatusView. */
    static final WritableBooleanPropertyKey STATUS_VIEW_HOVER_ENABLED =
            new WritableBooleanPropertyKey();

    /** The StatusView tooltip text resource. */
    static final WritableIntPropertyKey STATUS_VIEW_TOOLTIP_TEXT = new WritableIntPropertyKey();

    /** Specifies the preferred size of the Status field. */
    static final WritableBooleanPropertyKey USE_SMALL_WIDGET = new WritableBooleanPropertyKey();

    /** Whether the status view should be wide. */
    static final WritableBooleanPropertyKey USE_WIDE_STATUS_ICON = new WritableBooleanPropertyKey();

    /** Text color of the verbose status text field. */
    static final WritableIntPropertyKey VERBOSE_STATUS_TEXT_COLOR = new WritableIntPropertyKey();

    /** The string resource used for the content of the verbose status text field. */
    static final WritableIntPropertyKey VERBOSE_STATUS_TEXT_STRING_RES =
            new WritableIntPropertyKey();

    /** Whether verbose status text field is visible. */
    static final WritableBooleanPropertyKey VERBOSE_STATUS_TEXT_VISIBLE =
            new WritableBooleanPropertyKey();

    /** Specifies width of the verbose status text field. */
    static final WritableIntPropertyKey VERBOSE_STATUS_TEXT_WIDTH = new WritableIntPropertyKey();

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public static final PropertyKey[] ALL_KEYS =
            new PropertyKey[] {
                // go/keep-sorted start
                ANIMATIONS_ENABLED,
                RESOURCE_PROVIDER,
                SEPARATOR_COLOR,
                SHOW_STATUS_VIEW,
                STATUS_ACCESSIBILITY_DOUBLE_TAP_DESCRIPTION_RES,
                STATUS_ACCESSIBILITY_TOAST_RES,
                STATUS_CLICK_LISTENER,
                STATUS_ICON_CORNER_RADIUS,
                STATUS_ICON_DESCRIPTION_RES,
                STATUS_ICON_RESOURCE,
                STATUS_VIEW_BACKGROUND,
                STATUS_VIEW_HOVER_ENABLED,
                STATUS_VIEW_TOOLTIP_TEXT,
                USE_SMALL_WIDGET,
                USE_WIDE_STATUS_ICON,
                VERBOSE_STATUS_TEXT_COLOR,
                VERBOSE_STATUS_TEXT_STRING_RES,
                VERBOSE_STATUS_TEXT_VISIBLE,
                VERBOSE_STATUS_TEXT_WIDTH,
                // go/keep-sorted end
            };

    private StatusProperties() {}
}
