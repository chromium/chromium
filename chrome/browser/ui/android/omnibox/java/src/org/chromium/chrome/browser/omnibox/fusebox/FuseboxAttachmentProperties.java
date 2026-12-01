// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import android.graphics.drawable.Drawable;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentRecyclerViewAdapter.FuseboxAttachmentType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel.ReadableIntDefPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.ReadableObjectPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableBooleanPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableIntDefPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableObjectPropertyKey;

/** The properties associated with a single fusebox attachment item. */
@NullMarked
class FuseboxAttachmentProperties {
    /** The variant of {@link BrandedColorScheme} to apply to the UI elements. */
    public static final WritableIntDefPropertyKey<BrandedColorScheme> COLOR_SCHEME =
            new WritableIntDefPropertyKey<>(BrandedColorScheme.APP_DEFAULT);

    /** Whether the attachment upload is complete (or does not show a pending spinner). */
    public static final WritableBooleanPropertyKey IS_UPLOAD_COMPLETE =
            new WritableBooleanPropertyKey();

    /** The handler for a remove button click. */
    public static final WritableObjectPropertyKey<Runnable> ON_REMOVE =
            new WritableObjectPropertyKey<>();

    /** Whether the remove button should be selected. */
    public static final WritableBooleanPropertyKey REMOVE_BUTTON_SELECTED =
            new WritableBooleanPropertyKey();

    /** The tab associated with a tab attachment, if any. */
    public static final ReadableObjectPropertyKey<@Nullable Tab> TAB =
            new ReadableObjectPropertyKey<>();

    /** The thumbnail drawable associated with the attachment, if any. */
    public static final ReadableObjectPropertyKey<@Nullable Drawable> THUMBNAIL =
            new ReadableObjectPropertyKey<>();

    /** The display title of the attachment. */
    public static final ReadableObjectPropertyKey<String> TITLE = new ReadableObjectPropertyKey<>();

    /** The {@link FuseboxAttachmentType} of the attachment. */
    public static final ReadableIntDefPropertyKey<FuseboxAttachmentType> TYPE =
            new ReadableIntDefPropertyKey<>(FuseboxAttachmentType.ATTACHMENT_FILE);

    public static final PropertyKey[] ALL_KEYS = {
        // go/keep-sorted start
        COLOR_SCHEME,
        IS_UPLOAD_COMPLETE,
        ON_REMOVE,
        REMOVE_BUTTON_SELECTED,
        TAB,
        THUMBNAIL,
        TITLE,
        TYPE
        // go/keep-sorted end
    };
}
