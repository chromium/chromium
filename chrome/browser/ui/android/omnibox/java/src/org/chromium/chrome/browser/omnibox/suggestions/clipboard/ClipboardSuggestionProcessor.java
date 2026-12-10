// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.clipboard;

import android.graphics.Bitmap;
import android.graphics.ImageDecoder;
import android.graphics.drawable.BitmapDrawable;
import android.util.Size;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.styles.OmniboxDrawableState;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.styles.SuggestionSpannable;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteUIContext;
import org.chromium.chrome.browser.omnibox.suggestions.base.BaseSuggestionViewProcessor;
import org.chromium.chrome.browser.omnibox.suggestions.base.BaseSuggestionViewProperties.Action;
import org.chromium.chrome.browser.omnibox.suggestions.basic.SuggestionViewProperties;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.components.omnibox.OmniboxSuggestionType;
import org.chromium.components.omnibox.suggestions.OmniboxSuggestionUiType;
import org.chromium.ui.modelutil.PropertyModel;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.util.Arrays;

/** A class that handles model and view creation for the clipboard suggestions. */
@NullMarked
public class ClipboardSuggestionProcessor extends BaseSuggestionViewProcessor {
    /**
     * @param uiContext Context object containing common UI dependencies.
     */
    public ClipboardSuggestionProcessor(AutocompleteUIContext uiContext) {
        super(uiContext);
    }

    @Override
    public boolean doesProcessSuggestion(AutocompleteMatch suggestion, int position) {
        return suggestion.getType() == OmniboxSuggestionType.CLIPBOARD_URL
                || suggestion.getType() == OmniboxSuggestionType.CLIPBOARD_TEXT
                || suggestion.getType() == OmniboxSuggestionType.CLIPBOARD_IMAGE;
    }

    @Override
    public int getViewTypeId() {
        return OmniboxSuggestionUiType.CLIPBOARD_SUGGESTION;
    }

    @Override
    public PropertyModel createModel() {
        return createPropertyModel(SuggestionViewProperties.ALL_KEYS);
    }

    @Override
    public void populateModel(
            AutocompleteInput input,
            AutocompleteMatch suggestion,
            PropertyModel model,
            int position) {
        super.populateModel(input, suggestion, model, position);

        OmniboxResourceProvider resourceProvider = mUiContext.resourceProvider;
        model.set(
                SuggestionViewProperties.TEXT_LINE_2_CONTENT_DISPLAY_TYPE,
                suggestion.isSearchSuggestion()
                        ? SuggestionViewProperties.TextLine2ContentDisplayType.DESCRIPTION
                        : SuggestionViewProperties.TextLine2ContentDisplayType.URL);
        SuggestionSpannable textLine1 = new SuggestionSpannable(suggestion.getDescription());
        applyTextColor(textLine1, resourceProvider.getSuggestionPrimaryTextColor());
        model.set(SuggestionViewProperties.TEXT_LINE_1_TEXT, textLine1);

        setupContentField(suggestion, model, /* showContent= */ false);
    }

    @Override
    protected boolean allowOmniboxActions() {
        return false;
    }

    /**
     * Set the content related properties for the suggestion.
     *
     * @param suggestion The current suggestion.
     * @param model Model representing current suggestion.
     * @param showContent Whether the contents should be shown.
     */
    private void setupContentField(
            AutocompleteMatch suggestion, PropertyModel model, boolean showContent) {
        OmniboxResourceProvider resourceProvider = mUiContext.resourceProvider;
        String displayText = showContent ? suggestion.getDisplayText() : "";
        SuggestionSpannable textLine2 = new SuggestionSpannable(displayText);
        if (showContent) {
            @ColorInt
            int color2 =
                    suggestion.isSearchSuggestion()
                            ? resourceProvider.getSuggestionSecondaryTextColor()
                            : resourceProvider.getSuggestionUrlTextColor();
            applyTextColor(textLine2, color2);
        }
        model.set(SuggestionViewProperties.TEXT_LINE_2_TEXT, textLine2);
        model.set(
                SuggestionViewProperties.TEXT_LINE_2_URL_DOMAIN_END_INDEX,
                showContent && !suggestion.isSearchSuggestion()
                        ? getSuggestionUrlDomainEndIndex(suggestion, displayText)
                        : 0);

        updateSuggestionIcon(suggestion, model, showContent);
        updateActionButton(suggestion, model, showContent);
    }

    /**
     * Update the icon for the current suggestion.
     *
     * <ul>
     *   <li>If CLIPBOARD_SUGGESTION_CONTENT_HIDDEN is enabled, the content of the clipboard
     *       suggestion will not be shown by default until users clicked reveal button.
     *   <li>If CLIPBOARD_SUGGESTION_CONTENT_HIDDEN is not enabled, the content of the clipboard
     *       suggestion will be shown if it is available.
     * </ul>
     *
     * @param suggestion The current suggestion.
     * @param model Model representing current suggestion.
     * @param showContent Whether the contents should be shown.
     */
    private void updateSuggestionIcon(
            AutocompleteMatch suggestion, PropertyModel model, boolean showContent) {
        if (!showContent) {
            setOmniboxDrawableState(model, getFallbackIcon(suggestion));
            return;
        }

        // Show thumbnail for image suggestion if thumbnail available.
        if (suggestion.getType() == OmniboxSuggestionType.CLIPBOARD_IMAGE) {
            byte[] imageData = suggestion.getClipboardImageData();
            if (imageData != null && imageData.length > 0) {
                Bitmap bitmap = decodeThumbnailBitmap(imageData);
                if (bitmap != null) {
                    setOmniboxDrawableState(
                            model,
                            OmniboxDrawableState.forImage(
                                    new BitmapDrawable(mContext.getResources(), bitmap)));
                }
            }
        } else if (!suggestion.isSearchSuggestion()) {
            fetchSuggestionFavicon(model, suggestion.getUrl());
        }
    }

    private @Nullable Bitmap decodeThumbnailBitmap(byte[] imageData) {
        try {
            return ImageDecoder.decodeBitmap(
                    ImageDecoder.createSource(ByteBuffer.wrap(imageData)),
                    (decoder, info, source) -> {
                        decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
                        Size size = info.getSize();
                        int width = size.getWidth();
                        int height = size.getHeight();
                        int targetSize = getDecorationImageSize();
                        // TODO(crbug.com/40133944): This is short term solution, resize need to be
                        // handled somewhere else.
                        if (targetSize > 0
                                && width > 0
                                && height > 0
                                && (width > targetSize || height > targetSize)) {
                            float scale = (float) targetSize / Math.max(width, height);
                            decoder.setTargetSize(
                                    Math.max(1, Math.round(scale * width)),
                                    Math.max(1, Math.round(scale * height)));
                        }
                    });
        } catch (IOException | OutOfMemoryError e) {
            return null;
        }
    }

    /**
     * Update the action button for the current suggestion.
     *
     * @param suggestion The current suggestion.
     * @param model Model representing current suggestion.
     * @param showContent Whether the contents should be shown.
     */
    private void updateActionButton(
            AutocompleteMatch suggestion, PropertyModel model, boolean showContent) {
        int icon =
                showContent ? R.drawable.ic_visibility_off_black : R.drawable.ic_visibility_black;
        String iconString =
                mUiContext.resourceProvider.getString(
                        showContent
                                ? R.string.accessibility_omnibox_conceal_clipboard_contents
                                : R.string.accessibility_omnibox_reveal_clipboard_contents);
        String announcementString =
                mUiContext.resourceProvider.getString(
                        showContent
                                ? R.string.accessibility_omnibox_conceal_button_announcement
                                : R.string.accessibility_omnibox_reveal_button_announcement);
        Runnable action =
                showContent
                        ? () -> concealButtonClickHandler(suggestion, model)
                        : () -> revealButtonClickHandler(suggestion, model);
        setActionButtons(
                model,
                Arrays.asList(
                        new Action(
                                OmniboxDrawableState.forSmallIcon(
                                        mUiContext.resourceProvider, icon, true),
                                iconString,
                                announcementString,
                                action)));
    }

    @Override
    protected void onSuggestionClicked(AutocompleteMatch suggestion, int position, int modifiers) {
        if (!suggestion.getUrl().isEmpty()) {
            super.onSuggestionClicked(suggestion, position, modifiers);
            return;
        }

        // Retrieve suggestion content before propagating the Click event.
        suggestion.updateWithClipboardContent(
                () -> {
                    super.onSuggestionClicked(suggestion, position, modifiers);
                });
    }

    /**
     * Handle the click event for the reveal button.
     *
     * @param suggestion Selected suggestion.
     * @param model Model representing current suggestion.
     */
    // TODO(crbug.com/40177279): Make revealButtonClickHandler and concealButtonClickHandler
    // private.
    @VisibleForTesting
    public void revealButtonClickHandler(AutocompleteMatch suggestion, PropertyModel model) {
        RecordUserAction.record("Omnibox.ClipboardSuggestion.Reveal");
        if (suggestion.getUrl().isEmpty()) {
            suggestion.updateWithClipboardContent(
                    () -> setupContentField(suggestion, model, /* showContent= */ true));
            return;
        }
        setupContentField(suggestion, model, /* showContent= */ true);
    }

    /**
     * Handle the click event for the conceal button.
     *
     * @param suggestion Selected suggestion.
     * @param model Model representing current suggestion.
     */
    @VisibleForTesting
    public void concealButtonClickHandler(AutocompleteMatch suggestion, PropertyModel model) {
        RecordUserAction.record("Omnibox.ClipboardSuggestion.Conceal");
        setupContentField(suggestion, model, /* showContent= */ false);
    }
}
