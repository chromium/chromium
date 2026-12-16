// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.styles;

import android.content.res.Resources;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.view.Gravity;

import androidx.annotation.ColorInt;
import androidx.annotation.DrawableRes;
import androidx.annotation.IntDef;
import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;
import androidx.core.graphics.drawable.DrawableCompat;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.omnibox.R;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** Represents graphical decoration for the suggestion components. */
@NullMarked
public class OmniboxDrawableState {
    /** Edge size the decoration should be presented at. */
    @IntDef({IconSize.SMALL, IconSize.MEDIUM, IconSize.LARGE})
    @Retention(RetentionPolicy.SOURCE)
    public @interface IconSize {
        /** Small icons (e.g. XML fallback icons, favicons). */
        int SMALL = 0;

        /** Medium icons (e.g. natively rasterized vector icons with built-in padding). */
        int MEDIUM = 1;

        /** Large icons (e.g. entity images, answer images). */
        int LARGE = 2;
    }

    /** Embedded drawable object. */
    public final Drawable drawable;

    /** Whether supplied drawable can be tinted. */
    public final boolean allowTint;

    /** Whether drawable should be rounded. */
    public final boolean useRoundedCorners;

    /** Edge size the drawable should be displayed at. */
    public final @IconSize int size;

    /** Resource ID of the drawable, if known. Used for testing. */
    public final @DrawableRes int resourceIdForTesting;

    /**
     * Create OmniboxDrawableState representing a Color.
     *
     * @param color the color to apply
     * @return newly created OmniboxDrawableState
     */
    public static OmniboxDrawableState forColor(@ColorInt int color) {
        return new OmniboxDrawableState(
                new ColorDrawable(color),
                /* useRoundedCorners= */ true,
                IconSize.LARGE,
                /* allowTint= */ false,
                Resources.ID_NULL);
    }

    /**
     * Create OmniboxDrawableState representing a small fallback icon.
     *
     * @param resourceProvider resource provider
     * @param resourceId resource ID of the drawable
     * @param allowTint whether the icon should be tinted with text color
     * @return newly created OmniboxDrawableState
     */
    public static OmniboxDrawableState forSmallIcon(
            OmniboxResourceProvider resourceProvider,
            @DrawableRes int resourceId,
            boolean allowTint) {
        return new OmniboxDrawableState(
                resourceProvider.getDrawable(resourceId),
                /* useRoundedCorners= */ false,
                IconSize.SMALL,
                allowTint,
                resourceId);
    }

    /**
     * Create OmniboxDrawableState representing a large fallback icon.
     *
     * @param resourceProvider resource provider
     * @param resourceId resource ID of the drawable
     * @param allowTint whether the icon should be tinted with text color
     * @return newly created OmniboxDrawableState
     */
    public static OmniboxDrawableState forLargeIcon(
            OmniboxResourceProvider resourceProvider,
            @DrawableRes int resourceId,
            boolean allowTint) {
        return new OmniboxDrawableState(
                resourceProvider.getDrawable(resourceId),
                /* useRoundedCorners= */ false,
                IconSize.LARGE,
                allowTint,
                resourceId);
    }

    /**
     * Create OmniboxDrawableState representing a site favicon.
     *
     * @param drawable Drawable of the favicon
     * @return newly created OmniboxDrawableState
     */
    public static OmniboxDrawableState forFavIcon(Drawable drawable) {
        return new OmniboxDrawableState(
                drawable,
                /* useRoundedCorners= */ true,
                IconSize.SMALL,
                /* allowTint= */ false,
                Resources.ID_NULL);
    }

    /**
     * Create OmniboxDrawableState representing a natively rasterized vector icon. The icon is
     * rendered in a single color, tinted with the secondary icon tint, and displayed as a medium
     * icon: native vector icon glyphs carry more internal padding than Android drawables, so the
     * larger edge size brings their optical size in line with small XML icons.
     *
     * @param drawable Drawable of the rasterized vector icon
     * @return newly created OmniboxDrawableState
     */
    public static OmniboxDrawableState forVectorIcon(Drawable drawable) {
        return new OmniboxDrawableState(
                drawable,
                /* useRoundedCorners= */ false,
                IconSize.MEDIUM,
                /* allowTint= */ true,
                Resources.ID_NULL);
    }

    /**
     * Create OmniboxDrawableState with dedicated image decoration.
     *
     * @param drawable dedicated drawable
     * @return newly created OmniboxDrawableState
     */
    public static OmniboxDrawableState forImage(Drawable drawable) {
        return new OmniboxDrawableState(
                drawable,
                /* useRoundedCorners= */ true,
                IconSize.LARGE,
                /* allowTint= */ false,
                Resources.ID_NULL);
    }

    /**
     * Create OmniboxDrawableState for a starter pack suggestion icon: tints {@code innerIcon}'s
     * drawable with {@code colorOnPrimaryContainer} and centers it inside a 4dp-rounded square
     * filled with {@code colorPrimaryContainer}, matching desktop Chrome's starter pack suggestion
     * styling.
     *
     * @param resourceProvider resource provider for colors and dimensions
     * @param innerIcon foreground icon state to tint and center
     * @return newly created OmniboxDrawableState
     */
    public static OmniboxDrawableState forStarterPackIcon(
            OmniboxResourceProvider resourceProvider, OmniboxDrawableState innerIcon) {
        int boxSize = resourceProvider.getEdgeSize(IconSize.LARGE);
        int glyphSize = resourceProvider.getEdgeSize(innerIcon.size);

        GradientDrawable background = new GradientDrawable();
        background.setShape(GradientDrawable.RECTANGLE);
        background.setColor(resourceProvider.getStarterPackIconBackgroundColor());
        background.setCornerRadius(
                resourceProvider.getDimen(R.dimen.omnibox_small_icon_rounding_radius));
        background.setSize(boxSize, boxSize);

        Drawable tintedIcon = DrawableCompat.wrap(innerIcon.drawable).mutate();
        DrawableCompat.setTint(tintedIcon, resourceProvider.getStarterPackIconTintColor());

        LayerDrawable layered = new LayerDrawable(new Drawable[] {background, tintedIcon});
        layered.setLayerSize(0, boxSize, boxSize);
        layered.setLayerSize(1, glyphSize, glyphSize);
        layered.setLayerGravity(1, Gravity.CENTER);

        return new OmniboxDrawableState(
                layered,
                /* useRoundedCorners= */ false,
                IconSize.LARGE,
                /* allowTint= */ false,
                Resources.ID_NULL);
    }

    /**
     * Create new OmniboxDrawableState.
     *
     * @param drawable the object to draw
     * @param useRoundedCorners whether to round drawable's corners
     * @param size edge size the drawable should be shown at
     * @param allowTint whether the icon should be tinted with text color
     * @param resourceId resource ID of the drawable, if known
     */
    private OmniboxDrawableState(
            Drawable drawable,
            boolean useRoundedCorners,
            @IconSize int size,
            boolean allowTint,
            @DrawableRes int resourceId) {
        this.drawable = drawable;
        this.useRoundedCorners = useRoundedCorners;
        this.size = size;
        this.allowTint = allowTint;
        this.resourceIdForTesting = resourceId;
    }

    /**
     * Create new OmniboxDrawableState.
     *
     * @param drawable the object to draw
     * @param useRoundedCorners whether to round drawable's corners
     * @param size edge size the drawable should be shown at
     * @param allowTint whether the icon should be tinted with text color
     */
    @VisibleForTesting
    public OmniboxDrawableState(
            Drawable drawable, boolean useRoundedCorners, @IconSize int size, boolean allowTint) {
        this(drawable, useRoundedCorners, size, allowTint, Resources.ID_NULL);
    }

    /**
     * Returns a copy of this state with {@code badge} drawn on the top-right corner of the icon.
     *
     * @param badge The badge to draw. It keeps its own colors when the icon is tinted.
     * @param badgeBorder The width of the border around the badge, which sits outside the icon.
     */
    public OmniboxDrawableState withBadge(Drawable badge, @Px int badgeBorder) {
        return new OmniboxDrawableState(
                new BadgedIconDrawable(drawable, badge, badgeBorder),
                useRoundedCorners,
                size,
                allowTint);
    }
}
