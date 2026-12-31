// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.tools.errorprone.plugin;

import com.google.errorprone.CompilationTestHelper;
import com.uber.nullaway.NullAway;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.BlockJUnit4ClassRunner;

/**
 * Tests that {@link ChromeNullAwayLibraryModel} is discovered by NullAway via {@code ServiceLoader}
 * and applies Chromium's library nullability overrides.
 */
@RunWith(BlockJUnit4ClassRunner.class)
public class ChromeNullAwayLibraryModelTest {
    private final CompilationTestHelper mCompilationHelper =
            CompilationTestHelper.newInstance(NullAway.class, getClass())
                    .setArgs(
                            "-XepOpt:NullAway:OnlyNullMarked",
                            "-XepOpt:NullAway:AcknowledgeRestrictiveAnnotations=true",
                            "-XepOpt:NullAway:JSpecifyMode=true");

    @Test
    public void testNullImpliesNullParameters() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import android.content.Intent;
                        import android.content.SharedPreferences;
                        import android.util.LongSparseArray;
                        import android.util.SparseArray;
                        import java.util.Set;
                        import org.chromium.build.annotations.NullMarked;

                        @NullMarked
                        class Test {
                          void test(
                              SharedPreferences prefs, SparseArray<String> sparse, LongSparseArray<String> longSparse) {
                            prefs.getString("k", "default").length();
                            // BUG: Diagnostic contains: dereferenced expression
                            prefs.getString("k", null).length();

                            prefs.getStringSet("k", Set.of()).size();
                            // BUG: Diagnostic contains: dereferenced expression
                            prefs.getStringSet("k", null).size();

                            Intent.normalizeMimeType("text/plain").length();
                            // BUG: Diagnostic contains: dereferenced expression
                            Intent.normalizeMimeType(null).length();

                            sparse.get(0, "default").length();
                            // BUG: Diagnostic contains: dereferenced expression
                            sparse.get(0, null).length();

                            longSparse.get(0L, "default").length();
                            // BUG: Diagnostic contains: dereferenced expression
                            longSparse.get(0L, null).length();
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testNullableReturns() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import android.util.LongSparseArray;
                        import android.util.SparseArray;
                        import java.util.Map;
                        import org.chromium.build.annotations.NullMarked;

                        @NullMarked
                        class Test {
                          void test(
                              SparseArray<String> sparse, LongSparseArray<String> longSparse, Map<String, String> map) {
                            // BUG: Diagnostic contains: dereferenced expression
                            sparse.get(0).length();
                            // BUG: Diagnostic contains: dereferenced expression
                            longSparse.get(0L).length();
                            // Distinct keys avoid NullAway narrowing remove() after put().
                            // BUG: Diagnostic contains: dereferenced expression
                            map.put("k1", "v").length();
                            // BUG: Diagnostic contains: dereferenced expression
                            map.remove("k2").length();
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testNonNullReturns() {
        // Stub the AndroidX classes instead of pulling full preference/appcompat AARs into
        // build_junit_tests.
        mCompilationHelper
                .addSourceLines(
                        "androidx/appcompat/app/AppCompatDelegate.java",
                        """
                        package androidx.appcompat.app;

                        import android.view.View;
                        import org.chromium.build.annotations.Nullable;

                        public abstract class AppCompatDelegate {
                          public abstract <T extends View> @Nullable T findViewById(int id);
                        }
                        """)
                .addSourceLines(
                        "androidx/preference/PreferenceViewHolder.java",
                        """
                        package androidx.preference;

                        import android.view.View;
                        import org.chromium.build.annotations.Nullable;

                        public abstract class PreferenceViewHolder {
                          public abstract @Nullable View findViewById(int id);

                          public abstract @Nullable Object unmodeled();
                        }
                        """)
                .addSourceLines(
                        "androidx/preference/PreferenceGroup.java",
                        """
                        package androidx.preference;

                        import org.chromium.build.annotations.Nullable;

                        public abstract class PreferenceGroup {
                          public abstract <T> @Nullable T findPreference(CharSequence key);
                        }
                        """)
                .addSourceLines(
                        "Test.java",
                        """
                        import android.content.ContentProvider;
                        import androidx.appcompat.app.AppCompatDelegate;
                        import androidx.preference.PreferenceGroup;
                        import androidx.preference.PreferenceViewHolder;
                        import org.chromium.build.annotations.NullMarked;

                        @NullMarked
                        class Test {
                          void test(
                              ContentProvider provider,
                              AppCompatDelegate delegate,
                              PreferenceViewHolder holder,
                              PreferenceGroup group) {
                            provider.getContext().getPackageName();
                            delegate.findViewById(0).toString();
                            holder.findViewById(0).toString();
                            group.<Object>findPreference("k").toString();
                            // BUG: Diagnostic contains: dereferenced expression
                            holder.unmodeled().toString();
                          }
                        }
                        """)
                .doTest();
    }

    @Test
    public void testNullableTypeVariablesAndNullMarkedClasses() {
        mCompilationHelper
                .addSourceLines(
                        "Test.java",
                        """
                        import java.util.function.Consumer;
                        import java.util.function.Function;
                        import java.util.function.Supplier;
                        import org.chromium.build.annotations.NullMarked;
                        import org.chromium.build.annotations.Nullable;

                        @NullMarked
                        class Test {
                          void test(
                              Supplier<String> nonNullSupplier,
                              Supplier<@Nullable String> nullableSupplier,
                              Consumer<String> nonNullConsumer,
                              Consumer<@Nullable String> nullableConsumer,
                              Function<@Nullable String, @Nullable String> fn) {
                            nonNullSupplier.get().length();
                            // BUG: Diagnostic contains: dereferenced expression
                            nullableSupplier.get().length();

                            nullableConsumer.accept(null);
                            // BUG: Diagnostic contains: passing @Nullable parameter
                            nonNullConsumer.accept(null);

                            fn.apply(null);
                            // BUG: Diagnostic contains: dereferenced expression
                            fn.apply("x").length();
                          }
                        }
                        """)
                .doTest();
    }
}
