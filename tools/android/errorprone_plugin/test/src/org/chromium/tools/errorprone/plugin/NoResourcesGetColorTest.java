// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link NoResourcesGetColor}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class NoResourcesGetColorTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(NoResourcesGetColor.class, getClass());

    @Test
    public void testGetColorWithoutThemeFlagged() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import android.content.res.Resources;

                        class Test {
                          abstract static class SubResources extends Resources {
                            SubResources() {
                              super(null, null, null);
                            }
                          }

                          void test(Resources res, SubResources subRes) {
                            // BUG: Diagnostic contains: NoResourcesGetColor
                            res.getColor(0);
                            // BUG: Diagnostic contains: NoResourcesGetColor
                            subRes.getColor(0);
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testThemedAndContextGetColorAllowed() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import android.content.Context;
                        import android.content.res.Resources;

                        class Test {
                          void test(Context context, Resources res, Resources.Theme theme) {
                            res.getColor(0, theme);
                            context.getColor(0);
                          }
                        }
                        """)
                .doTest();
    }
}
