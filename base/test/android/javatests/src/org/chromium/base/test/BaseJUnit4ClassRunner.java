// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test;

import android.app.Application;
import android.app.job.JobScheduler;
import android.content.Context;
import android.os.Bundle;
import android.os.SystemClock;

import androidx.annotation.CallSuper;
import androidx.test.InstrumentationRegistry;
import androidx.test.internal.runner.junit4.AndroidJUnit4ClassRunner;
import androidx.test.internal.util.AndroidRunnerParams;

import org.jni_zero.JniTestInstancesSnapshot;
import org.junit.AssumptionViolatedException;
import org.junit.Ignore;
import org.junit.rules.MethodRule;
import org.junit.rules.TestRule;
import org.junit.runner.Description;
import org.junit.runner.notification.Failure;
import org.junit.runner.notification.RunListener;
import org.junit.runner.notification.RunNotifier;
import org.junit.runners.model.FrameworkMethod;
import org.junit.runners.model.InitializationError;
import org.junit.runners.model.Statement;

import org.chromium.base.BaseSwitches;
import org.chromium.base.CommandLine;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ResettersForTesting.State;
import org.chromium.base.ThreadUtils;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.library_loader.LibraryProcessType;
import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.base.metrics.UmaRecorderHolder;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.test.params.MethodParamAnnotationRule;
import org.chromium.base.test.util.AndroidSdkLevelSkipCheck;
import org.chromium.base.test.util.BaseRestrictions;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisableIfSkipCheck;
import org.chromium.base.test.util.MaxAndroidSdkLevel;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.RestrictionSkipCheck;
import org.chromium.base.test.util.SkipCheck;
import org.chromium.base.test.util.TestAnimations;
import org.chromium.base.test.util.TestLocale;
import org.chromium.build.NativeLibraries;
import org.chromium.build.annotations.Nullable;

import java.lang.annotation.Annotation;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.ServiceLoader;
import java.util.Set;

/**
 * A custom runner for JUnit4 tests that checks requirements to conditionally ignore tests.
 *
 * <p>This ClassRunner imports from AndroidJUnit4ClassRunner which is a hidden but accessible class.
 * The reason is that default JUnit4 runner for Android is a final class, AndroidJUnit4. We need to
 * extends an inheritable class to change {@link #runChild} and {@link #isIgnored} to add SkipChecks
 * and PreTesthook.
 */
public class BaseJUnit4ClassRunner extends AndroidJUnit4ClassRunner {
    private static final String TAG = "BaseJUnit4ClassRunnr";

    // Arbitrary int that must not overlap with status codes defined by
    // https://developer.android.com/reference/android/test/InstrumentationTestRunner.html#REPORT_VALUE_ID
    private static final int STATUS_CODE_TEST_DURATION = 1337;
    private static final String DURATION_BUNDLE_ID = "duration_ms";
    private static final int STATUS_CODE_CLASS_DURATION = 1339;
    private static final String BEFORE_CLASS_DURATION_BUNDLE_ID = "before_class_duration_ms";
    private static final String AFTER_CLASS_DURATION_BUNDLE_ID = "after_class_duration_ms";
    private static final String EXTRA_SKIP_AFTER_CASCADING_FAILURE =
            "org.chromium.base.test.BaseJUnit4ClassRunner.SkipAfterCascadingFailure";

    private static List<ClassCleanupHook> sClassCleanupHooks;
    private static List<AfterCleanupCheck> sAfterCleanupChecks;

    private static List<ClassCleanupHook> getClassCleanupHooks() {
        if (sClassCleanupHooks == null) {
            sClassCleanupHooks = new ArrayList<>();
            for (ClassCleanupHook hook :
                    ServiceLoader.load(
                            ClassCleanupHook.class, ClassCleanupHook.class.getClassLoader())) {
                sClassCleanupHooks.add(hook);
            }
        }
        return sClassCleanupHooks;
    }

    private static List<AfterCleanupCheck> getAfterCleanupChecks() {
        if (sAfterCleanupChecks == null) {
            sAfterCleanupChecks = new ArrayList<>();
            for (AfterCleanupCheck check :
                    ServiceLoader.load(
                            AfterCleanupCheck.class, AfterCleanupCheck.class.getClassLoader())) {
                sAfterCleanupChecks.add(check);
            }
        }
        return sAfterCleanupChecks;
    }

    /**
     * An interface for classes that have some code to run before (or after) the class is
     * instantiated. They run after {@link BeforeClass} (or before @AfterClass) methods are called.
     * Provides access to the test class (and the annotations defined for it) and the
     * instrumentation context.
     *
     * <p>The only reason to use a ClassHook instead of a TestRule is
     * because @BeforeClass/@AfterClass run during test listing, or multiple times for parameterized
     * tests. See https://crbug.com/1090043.
     */
    public interface ClassHook {
        /**
         * @param targetContext the instrumentation context that will be used during the test.
         */
        void run(Context targetContext, Class<?> testClass);
    }

    /**
     * An interface for classes that have some code to run before a test. They run after {@link
     * SkipCheck}s and before {@link Before} (or after @After). Provides access to the test method
     * (and the annotations defined for it) and the instrumentation context.
     *
     * <p>Do not use TestHooks unless you also require ClassHooks. Otherwise, you should use
     * TestRules and {@link #getDefaultTestRules}.
     */
    public interface TestHook {
        /**
         * @param targetContext the instrumentation context that will be used during the test.
         * @param testMethod the test method to be run.
         */
        void run(Context targetContext, FrameworkMethod testMethod);
    }

    /**
     * An interface for classes to perform after class tear down without being a @ClassRule or added
     * to the ClassRunner.
     */
    public interface ClassCleanupHook {
        /**
         * Called after the test method and all its @After methods have executed.
         *
         * @param method The test method that was executed.
         * @param test The test instance.
         */
        default void onAfterTest(FrameworkMethod method, Object test) {}

        /**
         * @param clazz The class that was just run.
         */
        void onAfterTestClass(Class<?> clazz);
    }

    /** An interface for classes that want to do checks after all other tear down is complete. */
    public interface AfterCleanupCheck {
        /**
         * @param clazz The class that was just run.
         */
        void onAfterTestClass(Class<?> clazz);
    }

    /** Makes it more obvious that all tests are being marked as failed. */
    private static class BeforeClassException extends RuntimeException {
        private BeforeClassException(Class<?> testClass, boolean batchedTest, Throwable causedBy) {
            super(
                    "Exception in "
                            + testClass.getName()
                            + " @BeforeClass."
                            + (batchedTest
                                    ? " All tests in this class will be marked as failed."
                                    : ""),
                    causedBy);
        }
    }

    /** Makes it more obvious that all tests are being marked as failed. */
    private static class AfterClassException extends RuntimeException {
        private AfterClassException(Class<?> testClass, boolean batchedTest, Throwable causedBy) {
            super(
                    "Exception in "
                            + testClass.getName()
                            + " @AfterClass."
                            + (batchedTest
                                    ? " All tests in this class will be marked as failed."
                                    : ""),
                    causedBy);
        }
    }

    /**
     * Thrown if a prior test in the same batch also failed thus possibly causing the current test's
     * failure.
     *
     * <p>The host-side test runner finds this exception by name (see
     * local_device_instrumentation_test_run.py). If it passed EXTRA_SKIP_AFTER_CASCADING_FAILURE,
     * the remaining tests of the class are not run: it runs them and this test in a new process.
     */
    public static class CascadingFailureException extends RuntimeException {
        private CascadingFailureException(String failedTestName, Throwable orig) {
            super(
                    "A previous batched test ("
                            + failedTestName
                            + ") failed and may be the cause of this failure (see \"Caused By\").",
                    orig);
        }
    }

    // Annotations read by the default SkipChecks.
    private static final Set<Class<? extends Annotation>> SKIP_ANNOTATIONS =
            Set.of(
                    Ignore.class,
                    Restriction.class,
                    MinAndroidSdkLevel.class,
                    MaxAndroidSdkLevel.class,
                    DisableIf.Build.class,
                    DisableIf.Builds.class,
                    DisableIf.Device.class);

    protected final RestrictionSkipCheck mRestrictionSkipCheck = new RestrictionSkipCheck();
    private @Nullable Boolean mClassHasSkipAnnotation;
    private long mClassStartTimeMs;
    private long mLastTestEndTimeMs;
    private long mTestStartTimeMs;
    private String mFailedBatchTestName;
    private boolean mSkipRemainingTests;
    private JniTestInstancesSnapshot mJniZeroSnapshot;
    private boolean mAnyTestFailed;

    /**
     * Create a BaseJUnit4ClassRunner to run {@code klass} and initialize values.
     *
     * @throws InitializationError if the test class malformed
     */
    public BaseJUnit4ClassRunner(final Class<?> klass) throws InitializationError {
        super(
                klass,
                new AndroidRunnerParams(
                        InstrumentationRegistry.getInstrumentation(),
                        InstrumentationRegistry.getArguments(),
                        false,
                        0L,
                        false));

        BaseRestrictions.registerChecks(mRestrictionSkipCheck);
        assert InstrumentationRegistry.getInstrumentation()
                        instanceof BaseChromiumAndroidJUnitRunner
                : "Must use BaseChromiumAndroidJUnitRunner instrumentation with "
                        + "BaseJUnit4ClassRunner, but found: "
                        + InstrumentationRegistry.getInstrumentation().getClass();
    }

    /** Returns the singleton Application instance. */
    public static Application getApplication() {
        return BaseChromiumAndroidJUnitRunner.sApplication;
    }

    /**
     * Merge two List into a new ArrayList.
     *
     * <p>Used to merge the default SkipChecks/PreTestHooks with the subclasses's
     * SkipChecks/PreTestHooks.
     */
    private static <T> List<T> mergeList(List<T> listA, List<T> listB) {
        List<T> l = new ArrayList<>(listA);
        l.addAll(listB);
        return l;
    }

    @SafeVarargs
    protected static <T> List<T> addToList(List<T> list, T... additionalEntries) {
        return mergeList(list, Arrays.asList(additionalEntries));
    }

    @Override
    protected void collectInitializationErrors(List<Throwable> errors) {
        super.collectInitializationErrors(errors);
        // Log any initialization errors to help debugging, as the host-side test runner can get
        // confused by the thrown exception.
        if (!errors.isEmpty()) {
            Log.e(TAG, "Initialization errors in %s: %s", getTestClass().getName(), errors);
        }
    }

    /**
     * Override this method to return a list of {@link SkipCheck}s}.
     *
     * <p>Additional hooks can be added to the list using {@link #addToList}: {@code return
     * addToList(super.getSkipChecks(), check1, check2);}
     */
    @CallSuper
    protected List<SkipCheck> getSkipChecks() {
        return Arrays.asList(
                mRestrictionSkipCheck, new AndroidSdkLevelSkipCheck(), new DisableIfSkipCheck());
    }

    /**
     * See {@link ClassHook}.
     *
     * <p>Additional hooks can be added to the list by overriding this method and using {@link
     * #addToList}: {@code return addToList(super.getPreClassHooks(), hook1, hook2);}
     */
    @CallSuper
    protected List<ClassHook> getPreClassHooks() {
        return Collections.emptyList();
    }

    /**
     * See {@link TestHook}.
     *
     * <p>Additional hooks can be added to the list by overriding this method and using {@link
     * #addToList}: {@code return addToList(super.getPreTestHooks(), hook1, hook2);}
     */
    @CallSuper
    protected List<TestHook> getPreTestHooks() {
        return Collections.emptyList();
    }

    /**
     * See {@link TestHook}.
     *
     * <p>Additional hooks can be added to the list by overriding this method and using {@link
     * #addToList}: {@code return addToList(super.getPostTestHooks(), hook1, hook2);}
     */
    @CallSuper
    protected List<TestHook> getPostTestHooks() {
        return Collections.emptyList();
    }

    /**
     * Override this method to return a list of method rules that should be applied to all tests run
     * with this test runner.
     *
     * <p>Additional rules can be added to the list using {@link #addToList}: {@code return
     * addToList(super.getDefaultMethodRules(), rule1, rule2);}
     */
    @CallSuper
    protected List<MethodRule> getDefaultMethodRules() {
        return Collections.singletonList(new MethodParamAnnotationRule());
    }

    /**
     * Override this method to return a list of rules that should be applied to all tests run with
     * this test runner.
     *
     * <p>Additional rules can be added to the list using {@link #addToList}: {@code return
     * addToList(super.getDefaultTestRules(), rule1, rule2);}
     */
    @CallSuper
    protected List<TestRule> getDefaultTestRules() {
        return Collections.emptyList();
    }

    /**
     * Override this method to return a list of command-line flags that should be applied by default
     * to all tests run with this test runner. Tests can opt out with
     * {@code @CommandLineFlags.Remove}.
     *
     * <p>Additional flags can be added to the list using {@link #addToList}: {@code return
     * addToList(super.getDefaultCommandLineFlags(), flag1, flag2);}
     */
    @CallSuper
    protected List<String> getDefaultCommandLineFlags() {
        return Collections.emptyList();
    }

    /** Evaluate whether a FrameworkMethod is ignored based on {@code SkipCheck}s. */
    @Override
    protected boolean isIgnored(FrameworkMethod method) {
        return super.isIgnored(method) || shouldSkip(method);
    }

    @Override
    protected void runChild(FrameworkMethod method, RunNotifier notifier) {
        // The remaining tests would likely fail too. See CascadingFailureException.
        if (mSkipRemainingTests) return;
        super.runChild(method, notifier);
    }

    private Map<Description, FrameworkMethod> getMethodsByDescription() {
        Map<Description, FrameworkMethod> methods = new HashMap<>();
        for (FrameworkMethod method : getChildren()) {
            methods.put(describeChild(method), method);
        }
        return methods;
    }

    private boolean areAllChildrenIgnored() {
        Map<Description, FrameworkMethod> methods = getMethodsByDescription();
        for (Description child : getDescription().getChildren()) {
            if (!isKnownIgnored(methods.get(child))) return false;
        }
        return true;
    }

    private boolean hasSkipAnnotation(FrameworkMethod method) {
        if (mClassHasSkipAnnotation == null) {
            mClassHasSkipAnnotation = false;
            for (Class<?> c = getTestClass().getJavaClass(); c != null; c = c.getSuperclass()) {
                mClassHasSkipAnnotation |= hasSkipAnnotation(c.getAnnotations());
            }
        }
        return mClassHasSkipAnnotation || hasSkipAnnotation(method.getAnnotations());
    }

    private static boolean hasSkipAnnotation(Annotation[] annotations) {
        for (Annotation annotation : annotations) {
            if (SKIP_ANNOTATIONS.contains(annotation.annotationType())) return true;
        }
        return false;
    }

    /**
     * Returns whether SkipChecks are known to skip the test, as evaluated now.
     *
     * <p>Returns true only when isIgnored() returns true. Returns false, without guaranteeing that
     * the test will run, when:
     *
     * <ul>
     *   <li>The test has none of the annotations that the default SkipChecks read (class or
     *       method). SkipChecks are not evaluated then, since that takes ~1ms per test. A runner
     *       that adds a SkipCheck reading another annotation would not be covered (none does).
     *   <li>Evaluating SkipChecks throws (e.g. an unknown @Restriction value). The test reports the
     *       error when it runs.
     * </ul>
     *
     * <p>Tests skipped by an Assume (in a rule, @Before or the test body) are never known here:
     * SkipChecks cannot see them.
     *
     * <p>This runs before onBeforeTestClass() applies the class's @CommandLineFlags, as JUnit's own
     * check for skipping @BeforeClass does. The only switch that SkipChecks read is
     * --force-desktop-android, which no test sets via @CommandLineFlags.
     */
    private boolean isKnownIgnored(@Nullable FrameworkMethod method) {
        if (method == null || !hasSkipAnnotation(method)) {
            return false;
        }
        try {
            return isIgnored(method);
        } catch (Throwable t) {
            // The test will report the error when it runs.
            Log.w(TAG, "Could not evaluate skip checks for %s", method.getName(), t);
            return false;
        }
    }

    @Override
    protected List<MethodRule> rules(Object target) {
        List<MethodRule> declaredRules = super.rules(target);
        List<MethodRule> defaultRules = getDefaultMethodRules();
        return mergeList(defaultRules, declaredRules);
    }

    @Override
    protected final List<TestRule> getTestRules(Object target) {
        List<TestRule> declaredRules = super.getTestRules(target);
        List<TestRule> defaultRules = getDefaultTestRules();
        return mergeList(declaredRules, defaultRules);
    }

    /** Run test with or without execution based on bundle arguments. */
    @Override
    public void run(RunNotifier notifier) {
        if (BaseChromiumAndroidJUnitRunner.shouldListTests()) {
            Map<Description, FrameworkMethod> methods = getMethodsByDescription();
            for (Description child : getDescription().getChildren()) {
                // Lets the test runner group tests that will be skipped. This is only a hint:
                // SkipChecks run again when the test runs. E.g. with --run-disabled (not
                // passed when listing), @DisableIf tests are reported here but run, so the
                // test runner does not group tests then.
                if (isKnownIgnored(methods.get(child))) {
                    notifier.fireTestIgnored(child);
                }
                notifier.fireTestFinished(child);
            }
            return;
        }

        // Work-around for androidx's InstrumentationResultPrinter not reporting failures from
        // @AfterClass (its isAnyTestStarted() reports false, so the results are not printed).
        notifier.addListener(
                new RunListener() {
                    Failure mPendingFailure;

                    @Override
                    public void testFailure(Failure failure) {
                        mAnyTestFailed = true;
                        mPendingFailure = failure;
                    }

                    @Override
                    public void testFinished(Description description) {
                        mPendingFailure = null;
                    }

                    @Override
                    public void testSuiteFinished(Description description) {
                        if (mPendingFailure != null) {
                            // Fire tests like Class#null.
                            notifier.fireTestStarted(description);
                            // This causes the failure to be reported twice for listeners (oh well).
                            notifier.fireTestFailure(mPendingFailure);
                            notifier.fireTestFinished(description);
                        }
                    }
                });

        super.run(notifier);
    }

    static void clearJobSchedulerJobs() {
        BaseJUnit4ClassRunner.getApplication().getSystemService(JobScheduler.class).cancelAll();
    }

    private static boolean isInUnitTestBatch(Class<?> testClass) {
        Batch annotation = testClass.getAnnotation(Batch.class);
        return annotation != null && annotation.value().equals(Batch.UNIT_TESTS);
    }

    private static boolean isBatchedTest(Class<?> testClass) {
        return testClass.getAnnotation(Batch.class) != null;
    }

    private static void blockUnitTestsFromStartingBrowser(FrameworkMethod testMethod) {
        if (isInUnitTestBatch(testMethod.getDeclaringClass())) {
            if (testMethod.getAnnotation(RequiresRestart.class) != null) return;
            LibraryLoader.setBrowserProcessStartupBlockedForTesting();
        }
    }

    @Override
    protected Statement classBlock(RunNotifier notifier) {
        Statement innerStatement = super.classBlock(notifier);
        if (areAllChildrenIgnored()) {
            // Like JUnit does for @BeforeClass, skip class setup when no test will run. Also
            // avoids changing command-line flags when tests of several classes are skipped in
            // one process. Tests that are skipped but not known to be still get class setup.
            return innerStatement;
        }
        return new Statement() {
            @Override
            public void evaluate() throws Throwable {
                mClassStartTimeMs = SystemClock.uptimeMillis();
                mLastTestEndTimeMs = 0;
                Class<?> testClass = getTestClass().getJavaClass();
                try {
                    onBeforeTestClass();
                } catch (Throwable t) {
                    if (t instanceof AssumptionViolatedException) {
                        throw t;
                    }
                    throw new BeforeClassException(testClass, isBatchedTest(testClass), t);
                }
                Throwable exception = null;
                try {
                    try {
                        innerStatement.evaluate();
                    } catch (Throwable t) {
                        exception = t;
                    }
                    try {
                        onAfterTestClass(exception == null);
                    } catch (Throwable inner) {
                        if (exception != null) {
                            Log.e(TAG, "Unexpected exception in onAfterTestClass()", inner);
                            exception.addSuppressed(inner);
                        } else {
                            exception = inner;
                        }
                    }
                } finally {
                    if (mLastTestEndTimeMs > 0) {
                        long afterClassDurationMs = SystemClock.uptimeMillis() - mLastTestEndTimeMs;
                        Bundle b = new Bundle();
                        b.putLong(AFTER_CLASS_DURATION_BUNDLE_ID, afterClassDurationMs);
                        InstrumentationRegistry.getInstrumentation()
                                .sendStatus(STATUS_CODE_CLASS_DURATION, b);
                    }
                }
                if (exception != null) {
                    throw new AfterClassException(testClass, isBatchedTest(testClass), exception);
                }
            }
        };
    }

    @Override
    protected Statement childrenInvoker(RunNotifier notifier) {
        Statement inner = super.childrenInvoker(notifier);
        return new Statement() {
            @Override
            public void evaluate() throws Throwable {
                if (mClassStartTimeMs > 0) {
                    long beforeClassDurationMs = SystemClock.uptimeMillis() - mClassStartTimeMs;
                    Bundle b = new Bundle();
                    b.putLong(BEFORE_CLASS_DURATION_BUNDLE_ID, beforeClassDurationMs);
                    InstrumentationRegistry.getInstrumentation()
                            .sendStatus(STATUS_CODE_CLASS_DURATION, b);
                }
                try {
                    inner.evaluate();
                } finally {
                    mLastTestEndTimeMs = SystemClock.uptimeMillis();
                }
            }
        };
    }

    @Override
    protected Statement methodBlock(final FrameworkMethod method) {
        Statement innerStatement = super.methodBlock(method);
        return new Statement() {
            @Override
            public void evaluate() throws Throwable {
                onBeforeTestMethod(method);
                Throwable exception = null;
                try {
                    // Runs @Rules, then @Befores, then test method.
                    innerStatement.evaluate();
                    performExtraAssertions(method);
                } catch (Throwable t) {
                    exception = t;
                }
                try {
                    onAfterTestMethod(method, exception == null);
                } catch (Throwable t) {
                    // Ensure original exception is not lost if onAfterTestMethod() throws.
                    if (exception != null) {
                        t.addSuppressed(exception);
                        Log.e(TAG, "Unexpected exception in onAfterTestMethod()", t);
                    } else {
                        exception = t;
                    }
                }
                if (exception != null) {
                    if (!(exception instanceof AssumptionViolatedException)) {
                        exception = wrapExceptionIfCascadingFailure(exception);
                        markBatchTestFailed(method);
                    }
                    throw exception;
                }
            }
        };
    }

    private void markBatchTestFailed(FrameworkMethod method) {
        Class<?> testClass = method.getDeclaringClass();
        if (mFailedBatchTestName == null
                && isBatchedTest(testClass)
                && !isInUnitTestBatch(testClass)) {
            mFailedBatchTestName = method.getName();
        }
    }

    private Throwable wrapExceptionIfCascadingFailure(Throwable originalFailure) {
        if (mFailedBatchTestName == null) return originalFailure;
        mSkipRemainingTests =
                InstrumentationRegistry.getArguments().getString(EXTRA_SKIP_AFTER_CASCADING_FAILURE)
                        != null;
        return new CascadingFailureException(mFailedBatchTestName, originalFailure);
    }

    private void onBeforeTestMethod(FrameworkMethod method) {
        TestTraceEvent.begin(method.getName());

        mTestStartTimeMs = SystemClock.uptimeMillis();
        boolean firstTestMethod = ResettersForTesting.getState() != State.BETWEEN_METHODS;
        runResettersOnUiThread(ResettersForTesting::beforeHooksWillExecute);
        if (firstTestMethod) {
            mJniZeroSnapshot = JniTestInstancesSnapshot.snapshotOverridesForTesting();
        } else {
            JniTestInstancesSnapshot.restoreSnapshotForTesting(mJniZeroSnapshot);
        }

        Class<?> testClass = getTestClass().getJavaClass();
        CommandLineFlags.reset(
                getDefaultCommandLineFlags(), testClass.getAnnotations(), method.getAnnotations());
        TestAnimations.reset(testClass, method.getMethod());

        blockUnitTestsFromStartingBrowser(method);
        UmaRecorderHolder.resetForTesting();

        Context targetContext = InstrumentationRegistry.getTargetContext();
        for (TestHook hook : getPreTestHooks()) {
            hook.run(targetContext, method);
        }
    }

    protected void onBeforeTestClass() {
        Class<?> testClass = getTestClass().getJavaClass();
        runResettersOnUiThread(ResettersForTesting::beforeClassHooksWillExecute);

        // Reset SharedPreferences only between test classes (not methods) since some tests rely
        // on state persisting between methods (e.g. when an Activity remains open).
        // Clear between classes to ensure that one test class cannot impact another.
        BaseChromiumAndroidJUnitRunner.sInMemorySharedPreferencesContext.resetSharedPreferences();
        SharedPreferencesTestUtil.deleteOnDiskSharedPreferences(getApplication());

        JniTestInstancesSnapshot.clearAllForTesting();
        // Test cases are batched based on the set of features they enable in their annotations,
        // so all test cases in the same run have the same set of features enabled,
        // so we can set the method-level command-line flags here in onBeforeTestClass().
        Annotation[] testMethodAnnotations = getTestMethodAnnotations();
        CommandLineFlags.reset(
                getDefaultCommandLineFlags(), testClass.getAnnotations(), testMethodAnnotations);
        TestAnimations.reset(testClass, null);

        LibraryLoader libraryLoader = LibraryLoader.getInstance();
        if (NativeLibraries.LIBRARIES.length > 0
                && !libraryLoader.isInitialized()
                && libraryLoader.getLibraryProcessType() != LibraryProcessType.PROCESS_UNINITIALIZED
                && !CommandLine.getInstance()
                        .hasSwitch(BaseSwitches.DISABLE_NATIVE_INITIALIZATION)) {
            libraryLoader.ensureInitialized();
            // Make code that checks LibraryLoader.isInitialized() return false, while still
            // allowing unguarded JNI to succeed. This would ideally be removed, but some tests
            // currently rely on it.
            libraryLoader.resetForTesting();
        }

        // Allows tests to set the locale before the feature list is initialized.
        applyTestLocale();
        // Allows tests to set the command-line before the feature list is initialized.
        // The main side-effect being triggered is feature lists.
        if (ContextUtils.sDoFeatureListInitHookForTesting != null) {
            ThreadUtils.runOnUiThreadBlocking(ContextUtils.sDoFeatureListInitHookForTesting);
            ContextUtils.sDoFeatureListInitHookForTesting = null;
        }

        Context targetContext = InstrumentationRegistry.getTargetContext();
        for (ClassHook hook : getPreClassHooks()) {
            hook.run(targetContext, testClass);
        }
    }

    // Return the annotations of the test method with a specified name.
    private Annotation @Nullable [] getTestMethodAnnotations() {
        String testMethodName = InstrumentationRegistry.getArguments().getString("testMethodName");
        String extractedName = extractTestMethodName(testMethodName);
        if (extractedName == null) {
            return null;
        }
        for (FrameworkMethod method : getTestClass().getAnnotatedMethods()) {
            if (method.getName().equals(extractedName)) {
                return method.getAnnotations();
            }
        }
        return null;
    }

    // Extract the actual test method name. For example, return "testShowBottomSheet" when given
    // "org.chromium.chrome.browser.keyboard_accessory.all_passwords_bottom_sheet.
    // AllPasswordsBottomSheetRenderTest#testShowBottomSheet__NightMode".
    private static @Nullable String extractTestMethodName(@Nullable String testMethodName) {
        if (testMethodName == null) {
            Log.e(TAG, "Expected testMethodName to be passed");
            return null;
        }
        int index = testMethodName.indexOf('#');
        if (index == -1) {
            Log.e(TAG, "Encountered a test method name without #");
            return null;
        }
        String sanitized = testMethodName.substring(index + 1);
        index = sanitized.indexOf("__");
        if (index != -1) {
            sanitized = sanitized.substring(0, index);
        }
        index = sanitized.indexOf('[');
        if (index != -1) {
            sanitized = sanitized.substring(0, index);
        }
        return sanitized;
    }

    // Allows test classes to set the locale before the feature list is initialized.
    private void applyTestLocale() {
        Class<?> testClass = getTestClass().getJavaClass();
        TestLocale localeAnnotation = testClass.getAnnotation(TestLocale.class);
        if (localeAnnotation != null) {
            Locale prevLocale = Locale.getDefault();
            String localeLanguageTag = localeAnnotation.value();
            Locale.setDefault(Locale.forLanguageTag(localeLanguageTag));
            ResettersForTesting.register(() -> Locale.setDefault(prevLocale));
        }
    }

    protected void performExtraAssertions(FrameworkMethod method) throws Throwable {
        SharedPreferencesTestUtil.assertNoOnDiskSharedPreferences();
        // For non-unit tests, we check lifetime asserts only in onAfterTestClass() because it is
        // not valid to check them until all Activities are finished (which we enforce only between
        // test classes to not be too slow).
        Batch annotation = method.getDeclaringClass().getAnnotation(Batch.class);
        if (annotation != null && annotation.value().equals(Batch.UNIT_TESTS)) {
            if (method.getAnnotation(RequiresRestart.class) != null) return;
            LifetimeAssert.assertAllInstancesDestroyedForTesting();
        }
    }

    protected void onAfterTestMethod(FrameworkMethod method, boolean testPassed) {
        Context targetContext = InstrumentationRegistry.getTargetContext();
        for (TestHook hook : getPostTestHooks()) {
            hook.run(targetContext, method);
        }

        // Lifetime checking is not accurate when a test fails.
        if (!testPassed) {
            LifetimeAssert.resetForTesting();
        }

        // Do not reset things here for state we may want to persist when set via @BeforeClass.
        try {
            runResettersOnUiThread(ResettersForTesting::afterHooksDidExecute);
            JniTestInstancesSnapshot.restoreSnapshotForTesting(mJniZeroSnapshot);
            clearJobSchedulerJobs();
            AsyncTask.cancelAllTasksForTesting();
        } finally {
            Bundle b = new Bundle();
            b.putLong(DURATION_BUNDLE_ID, SystemClock.uptimeMillis() - mTestStartTimeMs);
            InstrumentationRegistry.getInstrumentation().sendStatus(STATUS_CODE_TEST_DURATION, b);

            TestTraceEvent.end(method.getName());

            // TODO: This dumps trace output after a single test, which means traces do not work for
            // @Batched tests.
            TestTraceEvent.disable();
        }
    }

    protected void onAfterTestClass(boolean afterClassPassed) {
        runResettersOnUiThread(ResettersForTesting::afterClassHooksDidExecute);
        boolean finishSuccess = ActivityFinisher.finishAll();
        JniTestInstancesSnapshot.clearAllForTesting();

        Throwable hookException = null;
        for (ClassCleanupHook hook : getClassCleanupHooks()) {
            try {
                hook.onAfterTestClass(getTestClass().getJavaClass());
            } catch (Throwable t) {
                if (hookException == null) {
                    hookException = t;
                } else {
                    hookException.addSuppressed(t);
                }
                Log.e(TAG, "Exception in onAfterTestClass for hook " + hook, t);
            }
        }
        if (hookException != null) {
            throw new RuntimeException(hookException);
        }
        if (afterClassPassed && finishSuccess) {
            LifetimeAssert.assertAllInstancesDestroyedForTesting();
            if (!mAnyTestFailed) {
                for (AfterCleanupCheck check : getAfterCleanupChecks()) {
                    check.onAfterTestClass(getTestClass().getJavaClass());
                }
            }
        } else {
            LifetimeAssert.resetForTesting();
        }
    }

    // Run resetters on UI thread to minimize failed thread-check assertions, avoid deadlocks with
    // UI-thread ResettersForTesting.register() calls, and match Robolectric's runners.
    private static void runResettersOnUiThread(Runnable hook) {
        BaseChromiumAndroidJUnitRunner.sInstance.runOnMainSync(hook);
    }

    /** Loop through all the {@code SkipCheck}s to confirm whether a test should be ignored */
    private boolean shouldSkip(FrameworkMethod method) {
        for (SkipCheck s : getSkipChecks()) {
            if (s.shouldSkip(method)) {
                return true;
            }
        }
        return false;
    }

    /** Overriding this method to take screenshot of failure before tear down functions are run. */
    @Override
    protected Statement withAfters(FrameworkMethod method, Object test, Statement base) {
        // Afters are called before @Rule tearDown, so a good time for a screenshot.
        Statement afters = super.withAfters(method, test, new ScreenshotOnFailureStatement(base));
        return new HookAftersStatement(method, test, afters);
    }

    private static class HookAftersStatement extends Statement {
        private final FrameworkMethod mMethod;
        private final Object mTest;
        private final Statement mBase;

        public HookAftersStatement(FrameworkMethod method, Object test, Statement base) {
            mBase = base;
            mMethod = method;
            mTest = test;
        }

        @Override
        public void evaluate() throws Throwable {
            Throwable testException = null;
            try {
                mBase.evaluate();
            } catch (Throwable t) {
                testException = t;
            }

            Throwable hookException = null;
            for (ClassCleanupHook hook : getClassCleanupHooks()) {
                try {
                    hook.onAfterTest(mMethod, mTest);
                } catch (Throwable t) {
                    if (hookException == null) {
                        hookException = t;
                    } else {
                        hookException.addSuppressed(t);
                    }
                    Log.e(TAG, "Exception in onAfterTest for hook " + hook, t);
                }
            }

            if (hookException != null) {
                if (testException != null) {
                    testException.addSuppressed(hookException);
                } else {
                    throw hookException;
                }
            }

            if (testException != null) {
                throw testException;
            }
        }
    }
}
