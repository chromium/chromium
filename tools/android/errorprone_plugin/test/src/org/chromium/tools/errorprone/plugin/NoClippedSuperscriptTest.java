// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.CompilationTestHelper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/** Tests for {@link NoClippedSuperscript}. */
@RunWith(BlockJUnit4ClassRunner.class)
public class NoClippedSuperscriptTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(NoClippedSuperscript.class, getClass());

    @Test
    public void testRaisedAndShrunkFlagged() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import android.text.SpannableString;
                        import android.text.Spanned;
                        import android.text.style.RelativeSizeSpan;
                        import android.text.style.SuperscriptSpan;

                        class Test {
                          static class CustomSuperscriptSpan extends SuperscriptSpan {}

                          void raisedAndShrunkInline(SpannableString text) {
                            // BUG: Diagnostic contains: NoClippedSuperscript
                            text.setSpan(new SuperscriptSpan(), 0, 3, Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
                            text.setSpan(new RelativeSizeSpan(0.75f), 0, 3, Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
                          }

                          void raisedAndShrunkViaLocals(SpannableString text) {
                            // BUG: Diagnostic contains: NoClippedSuperscript
                            SuperscriptSpan raised = new SuperscriptSpan();
                            RelativeSizeSpan smaller = new RelativeSizeSpan(0.6f);
                            text.setSpan(raised, 0, 3, Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
                            text.setSpan(smaller, 0, 3, Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
                          }

                          void subclassRaisedAndShrunk(SpannableString text) {
                            // BUG: Diagnostic contains: NoClippedSuperscript
                            text.setSpan(new CustomSuperscriptSpan(), 0, 3, Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
                            text.setSpan(new RelativeSizeSpan(0.75f), 0, 3, Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testAllowedUsages() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import android.graphics.Color;
                        import android.text.SpannableString;
                        import android.text.Spanned;
                        import android.text.style.ForegroundColorSpan;
                        import android.text.style.RelativeSizeSpan;
                        import android.text.style.SubscriptSpan;
                        import android.text.style.SuperscriptSpan;

                        class Test {
                          private final SuperscriptSpan mFieldSpan = new SuperscriptSpan();

                          void superscriptAlone(SpannableString text) {
                            text.setSpan(new SuperscriptSpan(), 0, 3, Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
                          }

                          void superscriptAlongsideOtherStyleSpans(SpannableString text) {
                            text.setSpan(new SubscriptSpan(), 0, 1, Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
                            text.setSpan(new SuperscriptSpan(), 1, 2, Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
                            text.setSpan(new ForegroundColorSpan(Color.RED), 2, 3, Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
                          }

                          void shrinkingTextOnItsOwn(SpannableString text) {
                            text.setSpan(new RelativeSizeSpan(0.75f), 0, 3, Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
                          }

                          @SuppressWarnings("NoClippedSuperscript")
                          void suppressedOnPurpose(SpannableString text) {
                            text.setSpan(new SuperscriptSpan(), 0, 3, Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
                            text.setSpan(new RelativeSizeSpan(0.6f), 0, 3, Spanned.SPAN_INCLUSIVE_EXCLUSIVE);
                          }
                        }
                        """)
                .doTest();
    }
}
