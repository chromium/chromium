// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.BugCheckerRefactoringTestHelper;
import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link NoRedundantFieldInitCheck}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class NoRedundantFieldInitCheckTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(NoRedundantFieldInitCheck.class, getClass());

    @Test
    public void testDefaultInitializersFlagged() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        class Test {
                          // BUG: Diagnostic contains: NoRedundantFieldInit
                          private boolean mBool = false;
                          // BUG: Diagnostic contains: NoRedundantFieldInit
                          private byte mByte = 0;
                          // BUG: Diagnostic contains: NoRedundantFieldInit
                          private short mShort = 0;
                          // BUG: Diagnostic contains: NoRedundantFieldInit
                          private int mInt = 0;
                          // BUG: Diagnostic contains: NoRedundantFieldInit
                          private long mLong = 0L;
                          // BUG: Diagnostic contains: NoRedundantFieldInit
                          private char mChar = '\\u0000';
                          // BUG: Diagnostic contains: NoRedundantFieldInit
                          private float mFloat = 0.0f;
                          // BUG: Diagnostic contains: NoRedundantFieldInit
                          private double mDouble = 0.0d;
                          // BUG: Diagnostic contains: NoRedundantFieldInit
                          private Object mObject = null;
                          // BUG: Diagnostic contains: NoRedundantFieldInit
                          public static int sInt = 0;
                        }
                        """)
                .doTest();
    }

    @Test
    public void testRefactoring() {
        BugCheckerRefactoringTestHelper.newInstance(NoRedundantFieldInitCheck.class, getClass())
                .addInputLines(
                        "Test.java",
                        """
                        class Test {
                          private int mBar = 0;
                          public static String sFoo = null;
                        }
                        """)
                .addOutputLines(
                        "Test.java",
                        """
                        class Test {
                          private int mBar;
                          public static String sFoo;
                        }
                        """)
                .doTest();
    }

    @Test
    public void testAllowedInitializers() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import android.os.IInterface;

                        class Test {
                          private static final int ZERO = 0;

                          private boolean mBool = true;
                          private int mInt = 1;
                          private long mLong = 1L;
                          private char mChar = 'a';
                          private float mFloat = 1.0f;
                          private double mDouble = 1.0d;
                          private String mString = "";
                          private int mUninitialized;
                          private int mNonLiteral = ZERO;
                          private final int mFinalInt = 0;
                          private final Object mFinalObject = null;

                          interface MyInterface {
                            int VALUE = 0;
                          }

                          @interface MyAnnotation {
                            int VALUE = 0;
                          }

                          abstract static class MyBinder implements IInterface {
                            int mField = 0;
                          }

                          void locals() {
                            int x = 0;
                            Object o = null;
                          }
                        }
                        """)
                .doTest();
    }
}
