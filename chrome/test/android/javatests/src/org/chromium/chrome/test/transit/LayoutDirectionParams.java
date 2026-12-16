// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit;

import org.chromium.base.test.params.ParameterAnnotations.GroupTestsByParameterSet;
import org.chromium.base.test.params.ParameterProvider;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.build.annotations.NullMarked;

import java.util.Arrays;
import java.util.List;

/**
 * {@link ParameterProvider} supplying LTR ({@code false}) and RTL ({@code true}) layout directions.
 *
 * <p>Tests using this provider as a method parameter run grouped by layout direction (LTR first to
 * match the default Activity state), since switching layout direction relaunches Activities reused
 * by batched tests.
 */
@GroupTestsByParameterSet
@NullMarked
public class LayoutDirectionParams implements ParameterProvider {
    private static final List<ParameterSet> sParams =
            Arrays.asList(
                    new ParameterSet().value(false).name("LTR"),
                    new ParameterSet().value(true).name("RTL"));

    @Override
    public List<ParameterSet> getParameters() {
        return sParams;
    }
}
