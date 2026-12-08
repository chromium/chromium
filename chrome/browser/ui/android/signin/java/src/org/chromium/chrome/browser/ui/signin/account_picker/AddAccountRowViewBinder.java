// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.account_picker;

import android.view.View;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.ui.signin.R;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerProperties.AddAccountRowProperties;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor.ViewBinder;

/** Binds the "Add account to device" row of the account picker. */
@NullMarked
class AddAccountRowViewBinder implements ViewBinder<PropertyModel, View, PropertyKey> {
    @Override
    public void bind(PropertyModel model, View view, PropertyKey propertyKey) {
        if (propertyKey == AddAccountRowProperties.ON_CLICK_LISTENER) {
            view.setOnClickListener(model.get(AddAccountRowProperties.ON_CLICK_LISTENER));
        } else if (propertyKey == AddAccountRowProperties.IS_ENABLED) {
            final boolean isEnabled = model.get(AddAccountRowProperties.IS_ENABLED);
            view.setEnabled(isEnabled);
            view.findViewById(R.id.account_picker_add_account_text).setEnabled(isEnabled);
            // The icon is a state list, which shows the managed icon when it's disabled.
            view.findViewById(R.id.account_picker_add_account_icon).setEnabled(isEnabled);
            // The second line tells the user why the row is disabled.
            view.findViewById(R.id.account_picker_add_account_disabled_text)
                    .setVisibility(isEnabled ? View.GONE : View.VISIBLE);
        } else {
            throw new IllegalArgumentException(
                    "Cannot update the view for propertyKey: " + propertyKey);
        }
    }
}
