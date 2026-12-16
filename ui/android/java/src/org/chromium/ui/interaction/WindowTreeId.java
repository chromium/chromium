// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.interaction;

import static java.lang.annotation.ElementType.TYPE_USE;
import static java.lang.annotation.RetentionPolicy.SOURCE;

import org.chromium.build.annotations.NullMarked;

import java.lang.annotation.Retention;
import java.lang.annotation.Target;

/** Indicates that this value is a window tree ID. */
@Retention(SOURCE)
@Target(TYPE_USE)
@NullMarked
public @interface WindowTreeId {
    long INVALID_ID = 0;
}
