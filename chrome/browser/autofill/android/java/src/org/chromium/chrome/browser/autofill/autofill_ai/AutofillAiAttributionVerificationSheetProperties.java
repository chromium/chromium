// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.autofill_ai;

import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel.ReadableObjectPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableObjectPropertyKey;

import java.util.List;

/** Properties for the Autofill AI attribution verification bottom sheet. */
@NullMarked
/*package*/ class AutofillAiAttributionVerificationSheetProperties {
    static final ReadableObjectPropertyKey<Runnable> DISMISS_HANDLER =
            new ReadableObjectPropertyKey<>("dismiss_handler");

    static final ReadableObjectPropertyKey<Runnable> ON_CONFIRM_CLICKED =
            new ReadableObjectPropertyKey<>("on_confirm_clicked");

    static final ReadableObjectPropertyKey<Runnable> ON_REMOVE_CLICKED =
            new ReadableObjectPropertyKey<>("on_remove_clicked");

    static final WritableObjectPropertyKey<String> TITLE = new WritableObjectPropertyKey<>("title");

    static final WritableObjectPropertyKey<String> SUBTITLE =
            new WritableObjectPropertyKey<>("subtitle");

    static final WritableObjectPropertyKey<List<EntityAttributeUpdateDetails>> ATTRIBUTES =
            new WritableObjectPropertyKey<>("attributes");

    static final PropertyKey[] ALL_KEYS = {
        DISMISS_HANDLER, ON_CONFIRM_CLICKED, ON_REMOVE_CLICKED, TITLE, SUBTITLE, ATTRIBUTES
    };

    private AutofillAiAttributionVerificationSheetProperties() {}
}
