// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;

import android.view.View;

import androidx.test.espresso.matcher.ViewMatchers;

import org.hamcrest.BaseMatcher;
import org.hamcrest.Description;
import org.hamcrest.Matcher;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/** Additional {@link View} matchers complementing {@link ViewMatchers}. */
@NullMarked
public class MoreViewMatchers {
    /**
     * Returns a matcher that matches only the exact {@code target} {@link View} instance ({@code
     * item == target}).
     *
     * <p>Unlike {@link org.hamcrest.Matchers#is(Object)} and {@link
     * org.hamcrest.Matchers#sameInstance(Object)}, {@link Matcher#describeTo(Description)} writes
     * only the simple class name so it never calls {@link View#toString()} off the UI thread or
     * embeds per-instance hashes in failure descriptions.
     */
    public static Matcher<View> sameViewInstance(View target) {
        return new BaseMatcher<>() {
            @Override
            public boolean matches(@Nullable Object item) {
                return item == target;
            }

            @Override
            public void describeTo(Description description) {
                description.appendText(target.getClass().getSimpleName());
            }
        };
    }

    /**
     * Returns a matcher that matches {@link View}s that are descendants of the given {@code
     * ancestor} {@link View} instance.
     *
     * <p>Shorthand for {@code isDescendantOfA(sameViewInstance(ancestor))}.
     */
    public static Matcher<View> isDescendantOf(View ancestor) {
        return isDescendantOfA(sameViewInstance(ancestor));
    }
}
