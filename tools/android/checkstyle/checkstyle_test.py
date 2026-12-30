#!/usr/bin/env python3
# Copyright 2025 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests for checkstyle.py."""

import inspect
import os
import re
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from unittest import mock

import checkstyle

_THIS_DIR = os.path.dirname(__file__)
_SRC_ROOT = os.path.normpath(os.path.join(_THIS_DIR, '..', '..', '..'))
_CHECKSTYLE_PATH = os.path.abspath(os.path.join(_THIS_DIR, 'checkstyle.py'))


def _run_checkstyle_in_worker(content):
    with tempfile.NamedTemporaryFile(mode='w', suffix='.java') as f:
        f.write(content)
        f.flush()
        result = subprocess.run(
            [sys.executable, _CHECKSTYLE_PATH, f.name],
            capture_output=True,
            text=True,
            cwd=_SRC_ROOT,
        )
        return result.stdout + result.stderr


# Decorator to associate the test .java with each method so it can be retrieved
# in order to run checkstyle concurrently.
def java(content):

    def decorator(func):
        setattr(func, '_java_content', content)
        return func

    return decorator


class CheckstyleTest(unittest.TestCase):
    _executor = None
    _results = {}

    @classmethod
    def setUpClass(cls):
        # Cap workers to prevent excessive parallel JVM processes from
        # exhausting system memory or causing severe CPU contention.
        max_workers = min(8, os.cpu_count() or 1)
        cls._executor = ThreadPoolExecutor(max_workers=max_workers)
        # Run checkstyle on all tests at once to not be too slow.
        for name, method in inspect.getmembers(cls, inspect.isfunction):
            if hasattr(method, '_java_content'):
                content = method._java_content
                cls._results[name] = cls._executor.submit(
                    _run_checkstyle_in_worker, content
                )

    @classmethod
    def tearDownClass(cls):
        cls._executor.shutdown()

    def _result(self):
        return self._results[self._testMethodName].result()

    def _check(self, value=None):
        result = self._result()
        if value:
            self.assertIn(value, result)
        else:
            self.assertEqual('', result)

    @java("""
class A {
    public static void main(String args[]) {
    }
}
""")
    def test_ArrayTypeStyle(self):
        self._check('Array brackets at illegal position')

    @java("""
import java.util.HashSet;
class A {
    void test() {
        new HashSet<String>() {{
            add("foo");
        }};
    }
}
""")
    def test_AvoidDoubleBraceInitialization(self):
        self._check('Avoid double brace initialization')

    @java("""
class A {
    void test(int a) {
        switch (a) {
            default:
                break;
            case 1:
                break;
        }
    }
}
""")
    def test_DefaultComesLast(self):
        self._check('Default should be last label in the switch')

    @java("""
class A {
    void test() {
        ;
    }
}
""")
    def test_EmptyStatement(self):
        self._check('Empty statement')

    @java("""
class A {
    void test() {
        int a;
        int b = a = 1;
    }
}
""")
    def test_InnerAssignment(self):
        self._check('Inner assignments should be avoided')

    @java("""
class A {
    void test() {
        int a; int b;
    }
}
""")
    def test_OneStatementPerLine(self):
        self._check('Only one statement per line allowed')

    @java("""
interface A {
    public void test();
}
""")
    def test_RedundantModifier(self):
        self._check("Redundant 'public' modifier")

    @java("""
class A {
    void test(String s) {
        if (s == "foo") {
        }
    }
}
""")
    def test_StringLiteralEquality(self):
        self._check('Literal Strings should be compared using equals()')

    @java("""
import java.util.*;
class A {
}
""")
    def test_AvoidStarImport(self):
        self._check("Using the '.*' form of import should be avoided")

    @java("""
class A {
    void test() {
        try {
        } catch (Exception e) {
        }
    }
}
""")
    def test_IllegalCatch(self):
        self._check()

    @java("""
class A {
    static public void main(String[] args) {
    }
}
""")
    def test_ModifierOrder(self):
        self._check('modifier out of order')

    @java("""
import java.lang.String;
class A {
    String s;
}
""")
    def test_RedundantImport(self):
        self._check('Redundant import from the java.lang package')

    @java("""
import java.util.List;
class A {
}
""")
    def test_UnusedImports(self):
        self._check('Unused import')

    @java("""
public class A {
}
""")
    def test_JavadocType(self):
        self._check()

    @java("""
/** A class */
public class A {
    public void test() {
    }
}
""")
    def test_JavadocMethod(self):
        self._check()

    @java("""
/**
 * @see {@link #test()}
 */
public class A {
    /** Calls {@link #test)}. */
    public void test() {
    }
}
""")
    def test_JavadocParseError(self):
        self._check()

    @java("""
package MyPackage;
class A {
}
""")
    def test_PackageName(self):
        self._check("Name 'MyPackage' must match pattern")

    @java("""
class A {
    boolean test(boolean a) {
        return a == true;
    }
}
""")
    def test_SimplifyBooleanExpression(self):
        self._check('Expression can be simplified')

    @java("""
class A {
    boolean test(boolean a) {
        if (a) {
            return true;
        } else {
            return false;
        }
    }
}
""")
    def test_SimplifyBooleanReturn(self):
        self._check('Conditional logic can be removed')

    @java("""
class a {
}
""")
    def test_TypeName(self):
        self._check("Name 'a' must match pattern")

    @java("""
class A {
    static final int my_const = 1;
}
""")
    def test_ConstantName(self):
        self._check('Static final field names must either be all caps')

    @java("""
class A {
    private int myMember;
}
""")
    def test_MemberName(self):
        self._check('Non-public, non-static field names start with m')

    @java("""
class A {
    static int myStatic;
}
""")
    def test_StaticVariableName(self):
        self._check('Static field names start with s')

    @java("""
class A {
    void MyMethod() {
    }
}
""")
    def test_MethodName(self):
        self._check('Method names should start with a lower case letter')

    @java("""
class A {
    void test(int MyParam) {
    }
}
""")
    def test_ParameterName(self):
        self._check("Name 'MyParam' must match pattern")

    @java("""
class A {
    void test() {
        final int MY_VAR = 1; // bad
    }
}
""")
    def test_LocalFinalVariableName_bad(self):
        self._check('Local variables should be camel-cased')

    @java("""
class A {
    void test() {
        final int myVar2 = 1; // good
    }
}
""")
    def test_LocalFinalVariableName_good(self):
        self._check()

    @java("""
class A {
    void test() {
        int mMyVar = 1;
    }
}
""")
    def test_LocalVariableName_bad(self):
        self._check('Local variables should be camel-cased')

    @java("""
class A {
    void test() {
        int myVar = 1;
    }
}
""")
    def test_LocalVariableName_good(self):
        self._check()

    @java("""
class A {
    void test() {
        var _ = 1; // good
    }
}
""")
    def test_LocalVariableName_unnamed(self):
        self._check()

    @java("""
class A {
    void test(int a) {
        switch (a) {
            case 1:
                a++;
            case 2:
                a++;
        }
    }
}
""")
    def test_FallThrough(self):
        self._check('Fall through from previous branch')

    @java("""
class A {
    void test(int a) {
        switch (a) {
            case 1:
                a++;
                // Intentional fall through.
            case 2:
                a++;
                /* Also intentional. */
            case 3:
                a++;
        }
    }
}
""")
    def test_FallThrough_comment(self):
        self._check()

    @java("""
class A {
    protected void finalize() {
    }
}
""")
    def test_NoFinalizer(self):
        self._check('finalize() is banned')

    @java("""
class A {
    void test(int a) {
        if (a == 1)
            a++;
    }
}
""")
    def test_NeedBraces(self):
        self._check("'if' construct must use '{}'s")

    @java("""
class A {
    void test() {
        StringBuffer sb = new StringBuffer();
    }
}
""")
    def test_StringBufferCheck(self):
        self._check('Avoid StringBuffer; use StringBuilder instead')

    @java("""
import android.app.AlertDialog;
class A {
    void test() {
        new AlertDialog.Builder(null);
    }
}
""")
    def test_AlertDialogCheck(self):
        self._check('Avoid android.app.AlertDialog')

    @java("""
import org.chromium.base.Log;
class A {
    private static final String TAG = "Test";
    void test(String var) {
        Log.d(TAG, "message: " + var);
    }
}
""")
    def test_LogStringConcatenationCheck_catchesConcatenation(self):
        self._check(
            'String concatenation (+) inside Log.d or Log.v is discouraged'
        )

    @java("""
import org.chromium.base.Log;
class A {
    private static final String TAG = "Test";
    void test() {
        Log.v("a + b = %d", 3);
    }
}
""")
    def test_LogStringConcatenationCheck_ignoresFormatString(self):
        self._check()

    @java("""
import android.content.Context;
import android.preference.PreferenceManager;
class A {
    void test(Context context) {
        PreferenceManager.getDefaultSharedPreferences(context);
    }
}
""")
    def test_UseSharedPreferencesManagerFromChromeCheck(self):
        self._check('Use SharedPreferencesManager instead to access app-wide')

    @java("""
import android.content.Context;
import android.preference.PreferenceManager;
class A {
    void test(Context context) {
        PreferenceManager.getDefaultSharedPreferences(context);
    }
}
""")
    def test_DefaultSharedPreferencesCheck(self):
        self._check('Use ContextUtils.getAppSharedPreferences() instead')

    @java("""
import java.util.concurrent.ConcurrentHashMap;
class A {
    void test() {
        new ConcurrentHashMap<String, String>();
    }
}
""")
    def test_ConcurrentHashMapCheck(self):
        self._check('ConcurrentHashMap has a bug on some Android versions')

    @java("""
import android.os.StrictMode;
class A {
    void test() {
        try (StrictModeContext x = StrictModeContext.allowDiskWrites()) {
        }
    }
}
""")
    def test_StrictModeContextIgnoredCheck(self):
        self._check('Please name the StrictModeContext variable "ignored"')

    @java("""
class A {
    void test() {
        System.exit(1);
    }
}
""")
    def test_SystemExitCheck(self):
        self._check('Throw an exception instead of calling System#exit')

    @java("""
import android.widget.Button;
class MyButton extends Button {
    public MyButton(android.content.Context c) { super(c); }
}
""")
    def test_AndroidButtonWidgetCheck(self):
        self._check('Use org.chromium.ui.widget.ButtonCompat instead')

    @java("""
import android.widget.TextView;
class A {
    void test(TextView tv) {
        tv.setTextColor(0);
        tv.setTextSize(1);
    }
}
""")
    def test_SetTextColorAndSetTextSizeCheck(self):
        self._check('please use #setTextAppearance')

    @java("""
import androidx.test.core.app.ActivityScenario;
import android.app.Activity;
class A {
    void test() {
        ActivityScenario.launch(Activity.class);
    }
}
""")
    def test_ActivityScenarioLaunch(self):
        self._check('Launching an ActivityScenario manually is error prone')

    @java("""
import com.google.common.base.Optional;
class A {
    Optional<String> s;
}
""")
    def test_GuavaOptional(self):
        self._check('Use java.util.Optional instead')

    @java("""
import java.util.HashSet;
class A {
    void test() {
        new HashSet<String>() {};
    }
}
""")
    def test_CollectionSubclass(self):
        self._check('Subclassing collections is uncommon')

    @java("""
import android.view.accessibility.AccessibilityManager;
class A {
    AccessibilityManager am;
}
""")
    def test_AccessibilityManagerUsage(self):
        self._check('Use org.chromium.ui.accessibility.AccessibilityState')

    @java("""
class A {
    int style = R.style.ThemeOverlay_BrowserUI_Fullscreen;
}
class R { public static class style {
    public static final int ThemeOverlay_BrowserUI_Fullscreen = 1;
}}
""")
    def test_FullscreenDialogs(self):
        self._check('Fullscreen AlertDialogs must use FullscreenAlertDialog')

    @java("""
class A {
    // dummy
}
""")
    def test_InclusiveLanguageCheck(self):
        self._check('Please use inclusive language where possible')

    @java("""
public class MyPreferenceFragment extends PreferenceFragment {}
""")
    def test_SettingsFragmentCheck(self):
        self._check('Top level settings fragment should be named with suffix')

    @java("""
class A {
    void test(/* comment */ int p) {}
}
""")
    def test_ParamComments_1(self):
        self._check('Parameter comments should use the ErrorProne-aware syntax')

    @java("""
class A {
    void test(int p, /* comment */ int b) {}
}
""")
    def test_ParamComments_2(self):
        self._check('Parameter comments should use the ErrorProne-aware syntax')

    @java("""
class A {
    void test(int p, int b /* comment */) {}
}
""")
    def test_ParamComments_3(self):
        self._check('Parameter comments should use the ErrorProne-aware syntax')

    @java("""
class A {
    void test(int p, int b /* comment */, int x) {}
}
""")
    def test_ParamComments_4(self):
        self._check('Parameter comments should use the ErrorProne-aware syntax')

    @java("""
class A {
    void test() {
        doSomething(/* value */ 1);
    }
}
""")
    def test_ParamComments_5(self):
        self._check('Parameter comments should use the ErrorProne-aware syntax')

    @java("""
class A {
    void test() {
        doSomething(/* value= */ 1);
    }
}
""")
    def test_ParamComments_6(self):
        self._check()

    @java("""
class A {
    void test() {
        doSomething(/* index */ 1);
    }
}
""")
    def test_ParamComments_7(self):
        # "index" is special-cased due to this error-prone warning.
        # https://errorprone.info/bugpattern/ListRemoveAmbiguous
        self._check()

    @java("""
class A {
    void test() {
        doSomething(/* element */ 1);
    }
}
""")
    def test_ParamComments_8(self):
        # "element" is special-cased due to this error-prone warning.
        # https://errorprone.info/bugpattern/ListRemoveAmbiguous
        self._check()

    @java("""
/**
 * comment * */
class A {}
""")
    def test_ClosingJavadocs(self):
        self._check("Closing a javadoc only takes a single")

    @java("""
class A {
    interface Observer { void onAction(); }
    void addObserver(Observer o) {}
    void removeObserver(Observer o) {}
    void test() {
        removeObserver(this::onAction);
    }
    void onAction() {}
}
""")
    def test_RemoveObserverMethodReference(self):
        self._check('Each method reference creates a new instance')

    @java("""
import org.mockito.MockitoAnnotations;
class A {
    void test() {
        MockitoAnnotations.initMocks(this);
    }
}
""")
    def test_MockitoInitMocks(self):
        self._check('Prefer to use MockitoJUnit.Rule for consistency')

    @java("""
import android.view.Window;
class A {
    void test(Window w) {
        WindowCompat.setDecorFitsSystemWindows(w, false);
    }
}
""")
    def test_SetDecorFitsSystemWindowsCheck(self):
        self._check('setDecorFitsSystemWindows will change the window')

    @java("""
import com.google.android.material.elevation.ElevationOverlayProvider;
class A {
    ElevationOverlayProvider p;
}
""")
    def test_ElevationOverlayProvider(self):
        self._check('Elevation based surface color is being deprecated')

    @java("""
import android.view.ContextMenu;
class A {
    ContextMenu m;
}
""")
    def test_AndroidContextMenu(self):
        self._check("Android context menu has been proven not compatible")

    @java("""
enum MyEnum { A, B }
""")
    def test_IntDefsNotEnums(self):
        self._check('Use an @IntDef / @StringDef / @LongDef')

    @java("""
import androidx.annotation.VisibleForTesting;
class A {
    @VisibleForTesting
    void testForTesting() {}
}
""")
    def test_VisibleForTestingForTesting(self):
        self._check(
            'There is no need to add @VisibleForTesting to test-only methods'
        )

    @java("""
import android.content.Context;
class A {
    void test(Context c) {
        c.getResources().getString(0);
    }
}
""")
    def test_ContextGetString_bad(self):
        self._check('Use Context.getString()')

    @java("""
import android.content.Context;
class A {
    void test(Context c) {
        c.getString(0);
        thing.getContext().getString(0);
    }
}
""")
    def test_ContextGetString_good(self):
        self._check()

    @java("""
import org.robolectric.annotation.Config;
@Config(minSdk = 21)
class A {}
""")
    def test_RobolecticMinSdk(self):
        self._check(
            '@Config(minSdk=...) parameterizes tests across every SDK level'
        )

    @java("""
import android.content.Context;
import org.robolectric.RuntimeEnvironment;
class A {
    Context mContext = RuntimeEnvironment.application;
}
""")
    def test_RobolectricApplicationField(self):
        self._check('RuntimeEnvironment.application is deprecated.')

    @java("""
import android.content.Context;
import org.robolectric.RuntimeEnvironment;
class A {
    // RuntimeEnvironment.application is mentioned in a comment only.
    Context mContext = RuntimeEnvironment.getApplication();
}
""")
    def test_RobolectricApplicationField_good(self):
        self._check()

    @java("""
import org.robolectric.shadows.ShadowMimeTypeMap;
class A {
    ShadowMimeTypeMap mShadow;
}
""")
    def test_RobolectricShadowMimeTypeMap(self):
        self._check('ShadowMimeTypeMap is deprecated.')

    @java("""
import android.webkit.MimeTypeMap;
import org.robolectric.Shadows;
class A {
    void f() {
        Shadows.shadowOf(MimeTypeMap.getSingleton())
                .addExtensionMimeTypeMapping("jpg", "image/jpeg");
    }
}
""")
    def test_RobolectricShadowMimeTypeMap_shadowOf(self):
        self._check('ShadowMimeTypeMap is deprecated.')

    @java("""
import android.webkit.MimeTypeMap;
class A {
    // ShadowMimeTypeMap is mentioned in a comment only.
    String mType = MimeTypeMap.getSingleton().getMimeTypeFromExtension("jpg");
}
""")
    def test_RobolectricShadowMimeTypeMap_good(self):
        self._check()

    @java("""
import org.robolectric.shadows.ShadowLooper;
class A {
    void f() {
        ShadowLooper.shadowMainLooper().idle();
    }
}
""")
    def test_RobolectricShadowMainLooper(self):
        self._check(
            'ShadowLooper.shadowMainLooper() and getShadowMainLooper() are '
            'deprecated.'
        )

    @java("""
import org.robolectric.shadows.ShadowLooper;
class A {
    void f() {
        ShadowLooper.getShadowMainLooper().idle();
    }
}
""")
    def test_RobolectricShadowMainLooper_legacyGetter(self):
        self._check(
            'ShadowLooper.shadowMainLooper() and getShadowMainLooper() are '
            'deprecated.'
        )

    @java("""
import android.os.Looper;
import org.robolectric.Shadows;
class A {
    // ShadowLooper.shadowMainLooper() is mentioned in a comment only.
    void f() {
        Shadows.shadowOf(Looper.getMainLooper()).idle();
    }
}
""")
    def test_RobolectricShadowMainLooper_good(self):
        self._check()

    @java("""
import org.robolectric.shadows.ShadowLooper;
class A {
    void f() {
        ShadowLooper.idleMainLooper(100);
    }
}
""")
    def test_RobolectricIdleMainLooper(self):
        self._check('1-arg ShadowLooper.idleMainLooper(long) is deprecated.')

    @java("""
import java.util.concurrent.TimeUnit;
import org.robolectric.shadows.ShadowLooper;
class A {
    long getDelay() {
        return 100;
    }
    void f() {
        ShadowLooper.idleMainLooper();
        ShadowLooper.idleMainLooper(100, TimeUnit.MILLISECONDS);
        ShadowLooper.idleMainLooper(getDelay(), TimeUnit.MILLISECONDS);
    }
}
""")
    def test_RobolectricIdleMainLooper_good(self):
        self._check()

    @java("""
import org.robolectric.shadows.ShadowPowerManager;
class A {
    void f(ShadowPowerManager shadowPowerManager) {
        shadowPowerManager.setIsInteractive(true);
    }
}
""")
    def test_RobolectricShadowPowerManager_setIsInteractive(self):
        self._check(
            'ShadowPowerManager.setIsInteractive() and setIsScreenOn() '
            'are deprecated.'
        )

    @java("""
import org.robolectric.shadows.ShadowPowerManager;
class A {
    void f(ShadowPowerManager shadowPowerManager) {
        shadowPowerManager.setIsScreenOn(true);
    }
}
""")
    def test_RobolectricShadowPowerManager_setIsScreenOn(self):
        self._check(
            'ShadowPowerManager.setIsInteractive() and setIsScreenOn() '
            'are deprecated.'
        )

    @java("""
import org.robolectric.shadows.ShadowPowerManager;
class A {
    // shadowPowerManager.setIsInteractive(true) is mentioned in a comment.
    void setIsInteractive(boolean interactive) {}
    void f(ShadowPowerManager shadowPowerManager) {
        shadowPowerManager.turnScreenOn(true);
        setIsInteractive(true);
    }
}
""")
    def test_RobolectricShadowPowerManager_good(self):
        self._check()

    @java("""
import org.robolectric.Robolectric;
class A {
    void f() {
        Robolectric.buildAttributeSet().build();
    }
}
""")
    def test_RobolectricBuildAttributeSet(self):
        self._check('Robolectric.buildAttributeSet() is deprecated.')

    @java("""
import org.robolectric.Robolectric;
class A {
    // Robolectric.buildAttributeSet() is mentioned in a comment only.
    void f() {
        Robolectric.getAttributeSetFromXml(1);
    }
}
""")
    def test_RobolectricBuildAttributeSet_good(self):
        self._check()

    @java("""
import android.app.Activity;
import org.robolectric.Robolectric;
class A {
    void f() {
        Robolectric.setupActivity(Activity.class);
    }
}
""")
    def test_RobolectricSetupActivity(self):
        self._check('Robolectric.setupActivity() is deprecated.')

    @java("""
import static org.robolectric.Robolectric.setupActivity;
import android.app.Activity;
class A {
    void f() {
        setupActivity(Activity.class);
    }
}
""")
    def test_RobolectricSetupActivity_staticImport(self):
        self._check('Robolectric.setupActivity() is deprecated.')

    @java("""
import android.app.Activity;
import org.robolectric.Robolectric;
class A {
    // Robolectric.setupActivity() is mentioned in a comment only.
    void setupActivity(Class<?> cls) {}
    void f() {
        Robolectric.buildActivity(Activity.class).setup().get();
        setupActivity(Activity.class);
    }
}
""")
    def test_RobolectricSetupActivity_good(self):
        self._check()

    @java("""
import androidx.annotation.Nullable;
import org.chromium.build.annotations.NullMarked;
@NullMarked class MarkImportsAsUsed<T extends @Nullable Object> {}
""")
    def test_WrongNullable_AndroidX(self):
        self._check('Use org.chromium.build.annotations.Nullable instead of ')

    @java("""
import javax.annotation.Nullable;
import org.chromium.build.annotations.NullMarked;
@NullMarked class MarkImportsAsUsed<T extends @Nullable Object> {}
""")
    def test_WrongNullable_JavaX(self):
        self._check('Use org.chromium.build.annotations.Nullable instead of ')

    @java("""
import androidx.annotation.Nullable;
class MarkImportsAsUsed<T extends @Nullable Object> {}
""")
    def test_WrongNullable_NonNullMarked(self):
        self._check()

    @java("""
import org.chromium.build.annotations.NullMarked;
@NullMarked class MarkImportsAsUsed<T extends @NonNull Object> {}
""")
    def test_NonNull(self):
        self._check('Values are @NonNull by default. Use @NonNull')

    @java("""
class MarkImportsAsUsed<T extends @NonNull Object> {}
""")
    def test_NonNull_NonNullMarked(self):
        self._check()

    @java("""
class A {
    void f(Object builder) {
        builder.setSmallIcon(R.drawable.ic_devices_16dp);
    }
}
""")
    def test_NotificationSmallIconCheck_singleLine(self):
        self._check('Notification small icons passed to setSmallIcon()')

    @java("""
class A {
    void f(Object builder) {
        builder.setSmallIcon(
                R.drawable.ic_wrapped);
    }
}
""")
    def test_NotificationSmallIconCheck_multiline(self):
        self._check('Notification small icons passed to setSmallIcon()')

    @java("""
class A {
    void f(Object builder) {
        builder.setSmallIcon(org.chromium.R.drawable.ic_qualified);
    }
}
""")
    def test_NotificationSmallIconCheck_qualifiedDrawable(self):
        self._check('Notification small icons passed to setSmallIcon()')

    @java("""
class A {
    void f(Object builder) {
        builder.setSmallIcon(R.drawable.ic_sys_chrome);
        builder.setSmallIcon(R.drawable.ic_chrome);
        builder.setSmallIcon(android.R.drawable.stat_sys_download);
        // builder.setSmallIcon(R.drawable.ic_commented);
        /*
         * builder.setSmallIcon(
         *         R.drawable.ic_block_comment);
         */
    }
}
""")
    def test_NotificationSmallIconCheck_good(self):
        self._check()

    def test_NotificationSmallIconCheck_suppressedInTests(self):
        content = (
            'class FooNotifierTest {\n'
            '    void f(Object builder) {\n'
            '        builder.setSmallIcon(R.drawable.ic_test_only);\n'
            '    }\n'
            '}\n'
        )
        with tempfile.TemporaryDirectory() as tmpdir:
            test_java = os.path.join(tmpdir, 'FooNotifierTest.java')
            with open(test_java, 'w', encoding='utf-8') as f:
                f.write(content)
            proc = subprocess.run(
                [sys.executable, _CHECKSTYLE_PATH, test_java],
                capture_output=True,
                text=True,
                cwd=_SRC_ROOT,
            )
            self.assertEqual('', proc.stdout + proc.stderr)


class _MockAffectedFile:
    def __init__(self, path):
        self._path = path

    def AbsoluteLocalPath(self):
        return self._path

    def LocalPath(self):
        return os.path.basename(self._path)


class _MockInputApi:
    cpu_count = 4

    def __init__(self, files):
        self.os_path = os.path
        self._files = [_MockAffectedFile(f) for f in files]
        self.commands = []

    def PresubmitLocalPath(self):
        return _SRC_ROOT

    def FilterSourceFile(self, f, files_to_skip=None):
        return True

    def AffectedSourceFiles(self, filter_fn):
        return [f for f in self._files if filter_fn(f)]

    def Command(self, name, cmd, kwargs, output_parser=None):
        command = {
            'name': name,
            'cmd': cmd,
            'kwargs': kwargs,
            'output_parser': output_parser,
        }
        self.commands.append(command)
        return command

    def RunTests(self, commands):
        results = []
        for cmd in commands:
            proc = subprocess.run(
                cmd['cmd'],
                capture_output=True,
                text=True,
                cwd=self.PresubmitLocalPath(),
            )
            results.extend(
                cmd['output_parser'](proc.returncode, proc.stdout, proc.stderr)
            )
        return results


class _MockOutputApi:
    def PresubmitError(self, msg):
        return ('error', msg)

    def PresubmitPromptWarning(self, msg):
        return ('warning', msg)


class PresubmitTest(unittest.TestCase):
    def _run_presubmit(self, java_content):
        with tempfile.NamedTemporaryFile(
            mode='w', encoding='utf-8', suffix='.java'
        ) as f:
            f.write(java_content)
            f.flush()
            input_api = _MockInputApi([f.name])
            output_api = _MockOutputApi()
            results = checkstyle.run_presubmit(input_api, output_api)
            self.assertEqual(len(input_api.commands), 1)
            self.assertEqual(input_api.commands[0]['name'], 'checkstyle')
            return results

    def test_presubmit_clean(self):
        results = self._run_presubmit('class A {}\n')
        self.assertEqual(results, [])

    def test_presubmit_error(self):
        results = self._run_presubmit('import java.util.List;\nclass A {}\n')
        self.assertEqual(len(results), 1)
        self.assertEqual(results[0][0], 'error')
        self.assertIn('Unused import: java.util.List.', results[0][1])
        self.assertIn('To remove unused imports:', results[0][1])

    def test_presubmit_warning(self):
        results = self._run_presubmit('class A {\n    // dummy\n}\n')
        self.assertEqual(len(results), 1)
        self.assertEqual(results[0][0], 'warning')
        self.assertIn('Please use inclusive language', results[0][1])

    def test_presubmit_syntax_error(self):
        results = self._run_presubmit('class A { syntax error }\n')
        self.assertEqual(len(results), 1)
        self.assertEqual(results[0][0], 'error')
        self.assertIn('This might mean you have a syntax error', results[0][1])


class CheckstyleCommandFlagsTest(unittest.TestCase):
    @mock.patch('checkstyle._use_native_binary', return_value=False)
    @mock.patch('subprocess.run')
    def test_run_checkstyle_small_batch_flags(self, mock_run, mock_native):
        mock_run.return_value = mock.Mock(
            returncode=0, stdout='<checkstyle/>', stderr=''
        )
        files = ['Foo.java', 'Bar.java']
        checkstyle.run_checkstyle('/fake/path', 'fake_style.xml', files)
        mock_run.assert_called_once()
        cmd = mock_run.call_args[0][0]
        self.assertIn('-Xmx512m', cmd)
        self.assertIn('-XX:TieredStopAtLevel=1', cmd)
        self.assertEqual(cmd[-len(files) :], files)

    @mock.patch('checkstyle._use_native_binary', return_value=False)
    @mock.patch('subprocess.run')
    def test_run_checkstyle_large_batch_flags(self, mock_run, mock_native):
        mock_run.return_value = mock.Mock(
            returncode=0, stdout='<checkstyle/>', stderr=''
        )
        files = [
            f'File{i}.java' for i in range(checkstyle._LARGE_BATCH_THRESHOLD)
        ]
        checkstyle.run_checkstyle('/fake/path', 'fake_style.xml', files)
        mock_run.assert_called_once()
        cmd = mock_run.call_args[0][0]
        self.assertIn('-Xmx512m', cmd)
        self.assertNotIn('-XX:TieredStopAtLevel=1', cmd)
        self.assertEqual(cmd[-len(files) :], files)

    @mock.patch('checkstyle._use_native_binary', return_value=True)
    @mock.patch('subprocess.run')
    def test_run_checkstyle_native_binary(self, mock_run, mock_native):
        mock_run.return_value = mock.Mock(
            returncode=0, stdout='<checkstyle/>', stderr=''
        )
        files = ['Foo.java']
        checkstyle.run_checkstyle('/fake/path', 'fake_style.xml', files)
        mock_run.assert_called_once()
        cmd = mock_run.call_args[0][0]
        self.assertEqual(cmd[0], checkstyle._CHECKSTYLE_BINARY)
        self.assertNotIn('-Xmx512m', cmd)
        self.assertEqual(cmd[-len(files) :], files)


if __name__ == '__main__':
    # Only Chromium Linux checkouts have a Java runtime.
    if sys.platform == 'linux':
        unittest.main()
