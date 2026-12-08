// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import androidx.annotation.IntDef;

import org.chromium.build.annotations.NullMarked;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;

/**
 * Destination where the current session's query will be fulfilled on submit. See {@link
 * FuseboxSessionState#getFulfillmentModeSupplier()}.
 */
@IntDef({FulfillmentMode.SRP, FulfillmentMode.AIM})
@Retention(RetentionPolicy.SOURCE)
@Target(ElementType.TYPE_USE)
@NullMarked
public @interface FulfillmentMode {
    /** Standard Google Search results page. */
    int SRP = 0;

    /** AI Mode results experience. */
    int AIM = 1;
}
