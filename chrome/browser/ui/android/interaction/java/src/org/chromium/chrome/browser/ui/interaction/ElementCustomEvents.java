// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.interaction;

import androidx.annotation.StringDef;

import org.chromium.build.annotations.NullMarked;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * ElementIdentifiers contains the String name of all `ui::CustomElementEventType`s sent by all
 * Android UI elements.
 */
@StringDef({
    // ELEMENT_CUSTOM_EVENTS_JAVA_STRING_DEF_START
    // LINT.IfChange(ElementCustomEvents)
    // keep-sorted start
    ElementCustomEvents.BROWSER_THEME_CHANGED_EVENT_ID
    // keep-sorted end
    // LINT.ThenChange(//chrome/browser/ui/android/interaction/android_element_identifiers.cc:ElementCustomEvents)
    // ELEMENT_CUSTOM_EVENTS_JAVA_STRING_DEF_END
})
@Retention(RetentionPolicy.SOURCE)
@NullMarked
public @interface ElementCustomEvents {
    // ELEMENT_CUSTOM_EVENTS_JAVA_INTERFACE_START
    String BROWSER_THEME_CHANGED_EVENT_ID = "kBrowserThemeChangedEventId";
    // ELEMENT_CUSTOM_EVENTS_JAVA_INTERFACE_END
}
