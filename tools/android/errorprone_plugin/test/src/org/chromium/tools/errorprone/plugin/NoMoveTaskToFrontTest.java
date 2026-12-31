// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link NoMoveTaskToFront}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class NoMoveTaskToFrontTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(NoMoveTaskToFront.class, getClass());

    @Test
    public void testMoveTaskToFrontFlaggedInProductionFile() {
        // File name must not end with Test.java because the check exempts test files.
        mCompilationHelper
                .addSourceLines(
                        "Caller.java",
                        """
                        import android.app.ActivityManager;
                        import android.os.Bundle;

                        class Caller {
                          void call(ActivityManager manager, Bundle options) {
                            // BUG: Diagnostic contains: NoMoveTaskToFront
                            manager.moveTaskToFront(1, 0);
                            // BUG: Diagnostic contains: NoMoveTaskToFront
                            manager.moveTaskToFront(1, 0, options);
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testAllowedUsages() {
        mCompilationHelper
                .addSourceLines(
                        "CallerTest.java",
                        """
                        import android.app.ActivityManager;

                        class CallerTest {
                          void call(ActivityManager manager) {
                            manager.moveTaskToFront(1, 0);
                          }
                        }
                        """)
                .addSourceLines(
                        "Other.java",
                        """
                        import android.app.ActivityManager;

                        class Other {
                          void moveTaskToFront(int taskId, int flags) {}

                          void call() {
                            moveTaskToFront(1, 0);
                          }

                          @SuppressWarnings("NoMoveTaskToFront")
                          void suppressed(ActivityManager manager) {
                            manager.moveTaskToFront(1, 0);
                          }
                        }
                        """)
                .doTest();
    }
}
