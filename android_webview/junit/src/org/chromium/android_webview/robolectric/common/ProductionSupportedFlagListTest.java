// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.robolectric.common;

import static org.junit.Assert.assertFalse;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.android_webview.common.Flag;
import org.chromium.android_webview.common.ProductionSupportedFlagList;
import org.chromium.base.test.BaseRobolectricTestRunner;

import java.util.HashSet;
import java.util.Set;

/** Tests for {@link ProductionSupportedFlagList}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ProductionSupportedFlagListTest {

    @Test
    public void testNoDuplicateParamNames() {
        for (Flag flag : ProductionSupportedFlagList.sFlagList) {
            Set<String> paramNames = new HashSet<>();
            for (Flag.Param param : flag.getParameters()) {
                assertFalse(
                        "Duplicate parameter name '"
                                + param.name
                                + "' found in flag '"
                                + flag.getName()
                                + "'",
                        paramNames.contains(param.name));
                paramNames.add(param.name);
            }
        }
    }

    @Test
    public void testNoParamsWithOnlyDefault() {
        for (Flag flag : ProductionSupportedFlagList.sFlagList) {
            for (Flag.Param param : flag.getParameters()) {
                assertFalse(
                        "Parameter '"
                                + param.name
                                + "' in flag '"
                                + flag.getName()
                                + "' only has a default value (no options).",
                        param.options.length <= 1);
            }
        }
    }
}
