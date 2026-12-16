// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.interaction;

import androidx.annotation.StringDef;

import org.chromium.build.annotations.NullMarked;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * ElementIdentifiers contains the String name of all `ui::ElementIdentifier`s applied to Android UI
 * elements.
 */
@StringDef({
    // ELEMENT_IDENTIFIERS_JAVA_STRING_DEF_START
    // LINT.IfChange(ElementIdentifiers)
    // keep-sorted start
    ElementIdentifiers.BROWSER_VIEW_ELEMENT_ID,
    ElementIdentifiers.LOCATION_BAR_ELEMENT_ID,
    ElementIdentifiers.TOOLBAR_APP_MENU_BUTTON_ELEMENT_ID,
    ElementIdentifiers.TOOLBAR_BACK_BUTTON_ELEMENT_ID,
    ElementIdentifiers.TOOLBAR_FORWARD_BUTTON_ELEMENT_ID,
    ElementIdentifiers.TOOLBAR_HOME_BUTTON_ELEMENT_ID,
    // keep-sorted end
    // LINT.ThenChange(//chrome/browser/ui/android/interaction/android_element_identifiers.cc:ElementIdentifiers)
    // ELEMENT_IDENTIFIERS_JAVA_STRING_DEF_END
})
@Retention(RetentionPolicy.SOURCE)
@NullMarked
public @interface ElementIdentifiers {
    // ELEMENT_IDENTIFIERS_JAVA_INTERFACE_START
    String BROWSER_VIEW_ELEMENT_ID = "kBrowserViewElementId";
    String LOCATION_BAR_ELEMENT_ID = "kLocationBarElementId";
    String TOOLBAR_APP_MENU_BUTTON_ELEMENT_ID = "kToolbarAppMenuButtonElementId";
    String TOOLBAR_BACK_BUTTON_ELEMENT_ID = "kToolbarBackButtonElementId";
    String TOOLBAR_FORWARD_BUTTON_ELEMENT_ID = "kToolbarForwardButtonElementId";
    String TOOLBAR_HOME_BUTTON_ELEMENT_ID = "kToolbarHomeButtonElementId";
    // ELEMENT_IDENTIFIERS_JAVA_INTERFACE_END
}
