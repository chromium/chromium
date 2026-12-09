// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import androidx.annotation.IntDef;

import org.chromium.build.annotations.NullMarked;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;

/** Creation modes for the tab list editor. */
@NullMarked
@IntDef({
    TabListEditorCreationMode.FULL_SCREEN,
    TabListEditorCreationMode.DIALOG,
    TabListEditorCreationMode.ITEM_PICKER
})
@Target(ElementType.TYPE_USE)
@Retention(RetentionPolicy.SOURCE)
public @interface TabListEditorCreationMode {
    int FULL_SCREEN = 0;
    int DIALOG = 1;
    int ITEM_PICKER = 2;
}
