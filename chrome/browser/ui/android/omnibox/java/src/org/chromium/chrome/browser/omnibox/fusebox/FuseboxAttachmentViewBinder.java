// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Bitmap;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.RippleDrawable;
import android.text.TextUtils;
import android.view.View;
import android.widget.ImageButton;
import android.widget.ImageView;
import android.widget.ProgressBar;
import android.widget.TextView;

import androidx.annotation.ColorInt;
import androidx.annotation.StringRes;
import androidx.core.text.BidiFormatter;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentRecyclerViewAdapter.FuseboxAttachmentType;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.util.ColorUtils;

/** Binds the Fusebox Attachment Item properties to the view. */
@NullMarked
class FuseboxAttachmentViewBinder {
    private final OmniboxResourceProvider mResourceProvider;

    public FuseboxAttachmentViewBinder(OmniboxResourceProvider resourceProvider) {
        mResourceProvider = resourceProvider;
    }

    /**
     * @see PropertyModelChangeProcessor.ViewBinder#bind(Object, Object, Object)
     */
    public void bind(PropertyModel model, FuseboxAttachmentView view, PropertyKey propertyKey) {
        if (propertyKey == FuseboxAttachmentProperties.COLOR_SCHEME) {
            adjustColorsForScheme(view);
            if (model.get(FuseboxAttachmentProperties.IS_UPLOAD_COMPLETE)) {
                updateThumbnail(model, view);
            }
        } else if (propertyKey == FuseboxAttachmentProperties.IS_UPLOAD_COMPLETE) {
            updateUploadState(model, view);
        } else if (propertyKey == FuseboxAttachmentProperties.ON_REMOVE) {
            view.getRemoveButton()
                    .setOnClickListener(
                            v -> model.get(FuseboxAttachmentProperties.ON_REMOVE).run());
        } else if (propertyKey == FuseboxAttachmentProperties.REMOVE_BUTTON_SELECTED) {
            view.getRemoveButton()
                    .setSelected(model.get(FuseboxAttachmentProperties.REMOVE_BUTTON_SELECTED));
        } else if (propertyKey == FuseboxAttachmentProperties.TITLE) {
            updateTitle(model, view);
        }
    }

    /** Updates spinner, thumbnail, and title visibility to reflect upload completion state. */
    private void updateUploadState(PropertyModel model, FuseboxAttachmentView view) {
        boolean isComplete = model.get(FuseboxAttachmentProperties.IS_UPLOAD_COMPLETE);
        view.getSpinner().setVisibility(isComplete ? View.GONE : View.VISIBLE);
        view.getThumbnail().setVisibility(isComplete ? View.VISIBLE : View.INVISIBLE);
        if (isComplete) {
            updateThumbnail(model, view);
        } else {
            view.getThumbnail().setImageDrawable(null);
        }
        TextView titleView = view.getTitle();
        if (titleView != null) {
            titleView.setVisibility(isComplete ? View.VISIBLE : View.INVISIBLE);
        }
        view.setLayoutParams(view.getLayoutParams());
    }

    /** Resolves and applies the thumbnail drawable for {@code model} onto {@code view}. */
    private void updateThumbnail(PropertyModel model, FuseboxAttachmentView view) {
        ImageView imageView = view.getThumbnail();
        imageView.setImageDrawable(getThumbnailDrawable(model, view.getContext()));
    }

    /**
     * Applies the attachment title text to {@code view} when the layout includes a title view, and
     * updates the remove button's accessibility label.
     */
    private void updateTitle(PropertyModel model, FuseboxAttachmentView view) {
        TextView titleView = view.getTitle();
        if (titleView != null) {
            titleView.setText(model.get(FuseboxAttachmentProperties.TITLE));
        }
        updateRemoveButtonContentDescription(model, view);
    }

    /**
     * Updates the remove button's content description to include the attachment title when present,
     * falling back to the image or generic label for untitled attachments.
     */
    private void updateRemoveButtonContentDescription(
            PropertyModel model, FuseboxAttachmentView view) {
        String title = model.get(FuseboxAttachmentProperties.TITLE);
        String trimmedTitle = TextUtils.isEmpty(title) ? "" : title.trim();
        String description;
        if (!trimmedTitle.isEmpty()) {
            description =
                    mResourceProvider.getString(
                            R.string.acc_remove_attachment_with_title,
                            BidiFormatter.getInstance().unicodeWrap(trimmedTitle));
        } else {
            @StringRes
            int fallbackRes =
                    switch (model.get(FuseboxAttachmentProperties.TYPE)) {
                        case FuseboxAttachmentType.ATTACHMENT_IMAGE,
                                FuseboxAttachmentType.ATTACHMENT_IMAGE_NO_THUMBNAIL ->
                                R.string.acc_remove_image_attachment;
                        default -> R.string.acc_remove_attachment;
                    };
            description = mResourceProvider.getString(fallbackRes);
        }
        view.getRemoveButton().setContentDescription(description);
    }

    /** Returns the thumbnail drawable to display for {@code model}, or null if unavailable. */
    @Nullable Drawable getThumbnailDrawable(PropertyModel model, Context context) {
        return switch (model.get(FuseboxAttachmentProperties.TYPE)) {
            case FuseboxAttachmentType.ATTACHMENT_IMAGE, FuseboxAttachmentType.ATTACHMENT_DRIVE ->
                    model.get(FuseboxAttachmentProperties.THUMBNAIL);
            case FuseboxAttachmentType.ATTACHMENT_IMAGE_NO_THUMBNAIL -> imageFallbackThumbnail();
            case FuseboxAttachmentType.ATTACHMENT_FILE -> fileThumbnail();
            case FuseboxAttachmentType.ATTACHMENT_PDF -> pdfThumbnail();
            case FuseboxAttachmentType.ATTACHMENT_TAB -> tabThumbnail(context, model);
            default -> null;
        };
    }

    private Drawable imageFallbackThumbnail() {
        Drawable fileIcon = mResourceProvider.getDrawable(R.drawable.ic_attach_image_24dp);
        fileIcon.setTint(mResourceProvider.getDefaultIconColor());
        return fileIcon;
    }

    private Drawable fileThumbnail() {
        Drawable fileIcon = mResourceProvider.getDrawable(R.drawable.ic_attach_file_24dp);
        fileIcon.setTint(mResourceProvider.getDefaultIconColor());
        return fileIcon;
    }

    private Drawable pdfThumbnail() {
        return mResourceProvider.getDrawable(R.drawable.ic_attach_pdf_24dp);
    }

    /** Returns the favicon or tinted globe fallback drawable for a tab chip, or null if no tab. */
    private @Nullable Drawable tabThumbnail(Context context, PropertyModel model) {
        Tab tab = model.get(FuseboxAttachmentProperties.TAB);
        if (tab == null) {
            return null;
        }
        Bitmap favicon = mResourceProvider.getTabFavicon(tab);
        Drawable drawable = FuseboxTabUtils.getDrawableForTabFavicon(context, favicon);
        // Only the fallback needs to be tinted, website favicons should be unchanged.
        if (favicon == null) {
            drawable.setTint(mResourceProvider.getDefaultIconColor());
        }
        return drawable;
    }

    private void adjustColorsForScheme(FuseboxAttachmentView view) {
        Context context = view.getContext();
        ProgressBar progressView = view.getSpinner();
        progressView.setIndeterminateTintList(
                ColorStateList.valueOf(mResourceProvider.getColorPrimary()));

        View backgroundView = view.getBackgroundView();
        backgroundView.getBackground().setTint(mResourceProvider.getRequestTypeButtonColor());

        TextView titleView = view.getTitle();
        if (titleView != null) {
            titleView.setTextAppearance(mResourceProvider.getRequestTypeButtonTextRes());
        }
        ImageButton closeButton = view.getRemoveButton();
        closeButton.setColorFilter(mResourceProvider.getColorOnSurface());
        @ColorInt int colorSurface = mResourceProvider.getColorSurface();
        @ColorInt int closeBgColor = ColorUtils.setAlphaComponentWithFloat(colorSurface, 0.64f);
        Drawable closeBg = closeButton.getBackground();
        closeBg.setTint(closeBgColor);
        if (closeBg instanceof RippleDrawable ripple) {
            ripple.setRadius(
                    context.getResources()
                            .getDimensionPixelSize(
                                    R.dimen.fusebox_attachment_remove_highlight_inset));
        }
    }
}
