// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.accessibility;

import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_SET_EXTENDED_SELECTION;

import static org.chromium.base.test.util.CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL;
import static org.chromium.content.browser.accessibility.AccessibilityContentShellTestUtils.ANP_ERROR;
import static org.chromium.content.browser.accessibility.AccessibilityContentShellTestUtils.END_OF_TEST_ERROR;
import static org.chromium.content.browser.accessibility.AccessibilityContentShellTestUtils.NODE_TIMEOUT_ERROR;
import static org.chromium.content.browser.accessibility.AccessibilityContentShellTestUtils.READY_FOR_TEST_ERROR;
import static org.chromium.content.browser.accessibility.AccessibilityContentShellTestUtils.sClassNameMatcher;
import static org.chromium.content.browser.accessibility.AccessibilityContentShellTestUtils.sContentShellDelegate;
import static org.chromium.ui.accessibility.AccessibilityState.EVENT_TYPE_MASK_ALL;

import android.annotation.SuppressLint;
import android.os.Bundle;
import android.os.Environment;
import android.view.View;
import android.view.ViewGroup;

import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.core.view.accessibility.AccessibilityNodeProviderCompat;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.runner.Description;
import org.junit.runners.model.Statement;
import org.mockito.Mockito;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.UrlUtils;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.TestCallbackHelperContainer;
import org.chromium.content_shell_apk.ContentShellActivityTestRule;
import org.chromium.net.test.EmbeddedTestServerRule;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.util.HashMap;
import java.util.Map;
import java.util.StringJoiner;
import java.util.concurrent.Callable;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;

/** Custom activity test rule for any content shell tests related to accessibility. */
@SuppressLint("VisibleForTests")
public class AccessibilityContentShellActivityTestRule extends ContentShellActivityTestRule {
    // Test output error messages.
    protected static final String EVENTS_ERROR =
            "Generated events and actions did not match expectations.";
    protected static final String NODE_ERROR =
            "Generated AccessibilityNodeInfo tree did not match expectations.";
    protected static final String EXPECTATIONS_NULL =
            "Test expectations were null, perhaps the file is missing? Create an empty file for "
                    + "both the -external and -assist-data tests.";
    protected static final String RESULTS_NULL =
            "Test results were null, did you add the tracker to WebContentsAccessibilityImpl?";
    protected static final String MISSING_FILE_ERROR =
            "Input file could not be read, perhaps the file is missing?";

    protected static final String EVENT_WAITING_ERROR =
            "prepareToWaitForNextEvent must be called before waitForNextEventToFire";
    protected static final String IFRAME_TIMEOUT_ERROR =
            "Timed out waiting for all iframe child trees to load and attach.";

    // Member variables required for testing framework. Although they are the same object, we will
    // instantiate an object of type |AccessibilityNodeProvider| for convenience.
    protected static final String BASE_DIRECTORY = "/chromium_tests_root";
    public AccessibilityNodeProviderCompat mNodeProvider;
    public WebContentsAccessibilityImpl mWcax;

    // Tracker for all events and actions performed during a given test.
    private AccessibilityActionAndEventTracker mTracker;

    private @Nullable CountDownLatch mEventLatch;

    private final EmbeddedTestServerRule mTestServerRule = new EmbeddedTestServerRule();

    public AccessibilityContentShellActivityTestRule() {
        super();
    }

    @Override
    public Statement apply(final Statement base, final Description description) {
        return super.apply(mTestServerRule.apply(base, description), description);
    }

    /** Wait until the event tracked by prepareToWaitForNextEvent() has been received. */
    public void waitForNextEventToFire() {
        Assert.assertNotNull(EVENT_WAITING_ERROR, mEventLatch);
        ThreadUtils.runOnUiThreadBlocking(() -> {
            try {
                mEventLatch.await(DEFAULT_MAX_TIME_TO_POLL, TimeUnit.MILLISECONDS);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                Assert.fail("Interrupted while waiting for event: " + e);
            }
        });
    }

    /**
     * Enable the latch and wait for the next accessibility event. This should be called right
     * before the action that is expected to trigger an event.
     */
    public void prepareToWaitForNextEvent() {
        mEventLatch = new CountDownLatch(1);
        mTracker.setEventLatch(mEventLatch);
    }

    /**
     * Helper methods for setup of a basic web contents accessibility unit test.
     *
     * <p>Equivalent to calling {@link #setupTestFromFile(String, boolean)} with true
     */
    /* @Before */
    protected void setupTestFromFile(String file) {
        // Default behavior: ignore trivial TYPE_WINDOW_CONTENT_CHANGED events.
        setupTestFromFile(
                file,
                /* shouldFilterTrivialEvents= */ true,
                /* testServer= */ false,
                /* sendReadyForTestSignal= */ true);
    }

    /**
     * Helper methods for setup of a basic web contents accessibility unit test.
     *
     * <p>This method replaces the usual setUp() method annotated with @Before because we wish to
     * load different data with each test, but the process is the same for all tests.
     *
     * @param file Test file URL, including path and name
     * @param shouldFilterTrivialEvents Flag to filter out TYPE_WINDOW_CONTENT_CHANGED event
     * @param testServer Whether to use a test server to load the file
     * @param sendReadyForTestSignal Flag to indicate that once the environment is loaded, a ready
     *     for test signal should be fired.
     */
    /* @Before */
    protected void setupTestFromFile(
            String file,
            boolean shouldFilterTrivialEvents,
            boolean testServer,
            boolean sendReadyForTestSignal) {
        // Verify file exists before beginning the test.
        verifyInputFile(file);

        // 1. Launch content shell with a simple HTML page first to bring up the container view
        launchContentShellWithUrl(UrlUtils.encodeHtmlDataUri("<html></html>"));
        waitForActiveShellToBeDoneLoading();

        // 2. Setup the test framework and register the tracker early
        setupTestFramework(shouldFilterTrivialEvents);
        setAccessibilityDelegate();

        // To prevent flakes, do not disable accessibility mid tests.
        mWcax.setIsAutoDisableAccessibilityCandidateForTesting(false);

        // 3. Load the actual target test file URL now that the tracker is active and listening
        String targetUrl;
        if (testServer) {
            targetUrl = mTestServerRule.getServer().getURL("/" + file);
        } else {
            targetUrl = UrlUtils.getIsolatedTestFileUrl(file);
        }
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    getActivity().getActiveShell().loadUrl(targetUrl);
                });

        waitForActiveShellToBeDoneLoading();

        // Wait for the new page's native BrowserAccessibilityManager to be connected!
        mNodeProvider = getAccessibilityNodeProvider();

        if (sendReadyForTestSignal) {
            sendReadyForTestSignal();
        }
    }

    /**
     * Helper method to set up our tests. This method replaces the @Before method. Leaving a
     * commented @Before annotation on method as a reminder/context clue.
     *
     * <p>Equivalent to calling {@link #setupTestFramework(boolean)} with true
     *
     */
    /* @Before */
    public void setupTestFramework() {
        setupTestFramework(/* shouldFilterTrivialEvents= */ true);
    }

    /**
     * Helper method to set up our tests. This method replaces the @Before method. Leaving a
     * commented @Before annotation on method as a reminder/context clue.
     *
     * @param shouldFilterTrivialEvents     Flag to filter out TYPE_WINDOW_CONTENT_CHANGED event
     */
    /* @Before */
    public void setupTestFramework(boolean shouldFilterTrivialEvents) {
        mockWebContentsAccessibilityImpl();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            true);
                    AccessibilityStateTestHelper.setIsKnownScreenReaderEnabledForTesting(true);
                    AccessibilityStateTestHelper.setEventMaskForTesting(EVENT_TYPE_MASK_ALL);
                });

        mWcax = getWebContentsAccessibility();

        // Empty map to imply no throttle delay for events.
        Map<Integer, Integer> testingThrottleDelays = new HashMap<>();
        mWcax.setThrottleDelayForTesting(testingThrottleDelays);

        mTracker = new AccessibilityActionAndEventTracker(shouldFilterTrivialEvents);
        mWcax.setAccessibilityTrackerForTesting(mTracker);
        mNodeProvider = getAccessibilityNodeProvider();
    }

    public void setupTestFrameworkForBasicMode(boolean includeEventMaskByDefault) {
        mockWebContentsAccessibilityImpl();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            true);
                    if (includeEventMaskByDefault) {
                        AccessibilityStateTestHelper.setEventMaskForTesting(EVENT_TYPE_MASK_ALL);
                    }
                });

        mWcax = getWebContentsAccessibility();

        mTracker = new AccessibilityActionAndEventTracker();
        mWcax.setAccessibilityTrackerForTesting(mTracker);
        mNodeProvider = getAccessibilityNodeProvider();
    }

    public void setupTestFrameworkForFormControlsMode(boolean includeEventMaskByDefault) {
        mockWebContentsAccessibilityImpl();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            true);
                    AccessibilityStateTestHelper.setIsOnlyPasswordManagersEnabledForTesting(true);
                    if (includeEventMaskByDefault) {
                        AccessibilityStateTestHelper.setEventMaskForTesting(EVENT_TYPE_MASK_ALL);
                    }
                });

        mWcax = getWebContentsAccessibility();

        mTracker = new AccessibilityActionAndEventTracker();
        mWcax.setAccessibilityTrackerForTesting(mTracker);
        mNodeProvider = getAccessibilityNodeProvider();
    }

    public void setupTestFrameworkForCompleteMode(boolean includeEventMaskByDefault) {
        mockWebContentsAccessibilityImpl();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AccessibilityStateTestHelper.setIsAnyAccessibilityServiceEnabledForTesting(
                            true);
                    AccessibilityStateTestHelper
                            .setIsComplexUserInteractionServiceEnabledForTesting(true);
                    if (includeEventMaskByDefault) {
                        AccessibilityStateTestHelper.setEventMaskForTesting(EVENT_TYPE_MASK_ALL);
                    }
                });

        mWcax = getWebContentsAccessibility();

        mTracker = new AccessibilityActionAndEventTracker();
        mWcax.setAccessibilityTrackerForTesting(mTracker);
        mNodeProvider = getAccessibilityNodeProvider();
    }

    /**
     * Installs a test factory on {@link WebContentsAccessibilityImpl} before Content Shell launches
     * so that the first and only instance created for {@link WebContents} is the Mockito mock.
     */
    public void installMockWebContentsAccessibilityFactory() {
        WebContentsAccessibilityImpl.setFactoryForTesting(
                webContents -> {
                    WebContentsAccessibilityImpl wcax =
                            createMockWebContentsAccessibility(webContents);
                    // Empty map to imply no throttle delay for events.
                    wcax.setThrottleDelayForTesting(new HashMap<>());
                    // To prevent flakes, do not auto-disable accessibility mid test.
                    wcax.setIsAutoDisableAccessibilityCandidateForTesting(false);
                    return wcax;
                });
    }

    // TODO(crbug.com/556209534): Migrate remaining callers (e.g. setupTestFromFile() and
    // WebContentsAccessibilityTest) to installMockWebContentsAccessibilityFactory() and remove the
    // removeUserData() swap.
    public void mockWebContentsAccessibilityImpl() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebContents webContents = getWebContents();
                    if (webContents.getOrSetUserData(WebContentsAccessibilityImpl.class, null)
                            != null) {
                        webContents.removeUserData(WebContentsAccessibilityImpl.class);
                    }
                    WebContentsAccessibilityImpl mockWcax =
                            createMockWebContentsAccessibility(webContents);
                    webContents.getOrSetUserData(
                            WebContentsAccessibilityImpl.class, (wc) -> mockWcax);
                });
    }

    private static WebContentsAccessibilityImpl createMockWebContentsAccessibility(
            WebContents webContents) {
        // A Mockito mock that calls the real methods, so that it behaves like the real
        // implementation while tests can still verify interactions on it (e.g. performAction()).
        return Mockito.mock(
                WebContentsAccessibilityImpl.class,
                Mockito.withSettings()
                        .useConstructor(new WebContentsAccessibilityDelegate(webContents))
                        .defaultAnswer(Mockito.CALLS_REAL_METHODS));
    }

    /** Helper method to tear down our tests so we can start the next test clean. */
    @After
    public void tearDown() {
        // Always reset our max events for good measure.
        if (mWcax != null) {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> mWcax.setMaxContentChangedEventsToFireForTesting(-1));
            if (Mockito.mockingDetails(mWcax).isMock()) {
                Mockito.reset(mWcax);
            }
            mWcax = null;
        }

        AccessibilityContentShellTestData.resetData();
        ThreadUtils.runOnUiThreadBlocking(AccessibilityStateTestHelper::uninitializeForTesting);
    }

    /**
     * Returns the current |AccessibilityNodeProvider| from the WebContentsAccessibilityImpl
     * instance. Use polling to ensure a non-null value before returning.
     */
    private AccessibilityNodeProviderCompat getAccessibilityNodeProvider() {
        CriteriaHelper.pollUiThread(
                () -> mWcax.getAccessibilityNodeProviderCompat() != null, ANP_ERROR);
        return ThreadUtils.runOnUiThreadBlocking(() -> mWcax.getAccessibilityNodeProviderCompat());
    }

    /**
     * Helper method to get the virtual view ID of a child node at a given index.
     *
     * @param nodeId The virtual view ID of the parent node whose child is being requested.
     * @param index The index of the child to retrieve from the parent's list of children.
     * @return The virtual view ID of the child at the specified index.
     */
    protected int getChildId(int nodeId, int index) {
        int[] childIds =
                ThreadUtils.runOnUiThreadBlocking(() -> mWcax.getChildIdsForTesting(nodeId));
        Assert.assertNotNull("Unable to find the parent node with ID: " + nodeId, childIds);
        Assert.assertTrue(index < childIds.length);
        return childIds[index];
    }

    /**
     * Helper method to get the virtual view IDs of the nodes that label a given node.
     *
     * @param nodeId The virtual view ID of the node whose labeled by nodes are being requested.
     * @return The virtual view IDs of the nodes that label the specified node.
     */
    protected int[] getLabeledByNodeIds(int nodeId) {
        int[] labeledByNodeIds =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mWcax.getLabeledByNodeIdsForTesting(nodeId));
        Assert.assertNotNull("Unable to find the labeledByNodeIds for nodeId: " + nodeId);
        return labeledByNodeIds;
    }

    /**
     * Helper method to recursively search a tree of virtual views under an
     * AccessibilityNodeProvider and return one whose text or contentDescription equals |text|.
     * Returns the virtual view ID of the matching node, if found, and View.NO_ID if not.
     */
    private <T> int findNodeMatching(
            int virtualViewId,
            AccessibilityContentShellTestUtils.AccessibilityNodeInfoMatcher<T> matcher,
            T element) {
        AccessibilityNodeInfoCompat node = mNodeProvider.createAccessibilityNodeInfo(virtualViewId);
        // The node may not be available yet, e.g. before the frame info is initialized. Returning
        // View.NO_ID allows callers that poll (such as waitForNodeMatching()) to retry.
        if (node == null) return View.NO_ID;
        if (matcher.matches(node, element)) return virtualViewId;

        for (int i = 0; i < node.getChildCount(); i++) {
            int childId = getChildId(virtualViewId, i);
            AccessibilityNodeInfoCompat child = mNodeProvider.createAccessibilityNodeInfo(childId);
            if (child != null) {
                int result = findNodeMatching(childId, matcher, element);
                if (result != View.NO_ID) return result;
            }
        }

        return View.NO_ID;
    }

    /**
     * Helper method to block until findNodeMatching() returns a valid node matching the given
     * criteria. Returns the virtual view ID of the matching node, if found, and asserts if not.
     */
    public <T> int waitForNodeMatching(
            AccessibilityContentShellTestUtils.AccessibilityNodeInfoMatcher<T> matcher, T element) {
        return waitForNodeMatching(
                matcher,
                element,
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    /**
     * Helper method to block until findNodeMatching() returns a valid node matching the given
     * criteria. Additionally allows specifying timeout and check interval. Returns the virtual view
     * ID of the matching node, if found, and asserts if not.
     */
    public <T> int waitForNodeMatching(
            AccessibilityContentShellTestUtils.AccessibilityNodeInfoMatcher<T> matcher,
            T element,
            long maxTimeoutMs,
            long checkIntervalMs) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            findNodeMatching(mWcax.getRootIdForTesting(), matcher, element),
                            Matchers.not(View.NO_ID));
                },
                maxTimeoutMs,
                checkIntervalMs);

        int virtualViewId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> findNodeMatching(mWcax.getRootIdForTesting(), matcher, element));
        Assert.assertNotEquals(View.NO_ID, virtualViewId);
        return virtualViewId;
    }

    /**
     * Helper method to perform actions on the UI so we can then send accessibility events
     *
     * @param viewId int virtualViewId of the given node
     * @param action int desired AccessibilityNodeInfo action
     * @param args Bundle action bundle
     * @return boolean return value of performAction
     * @throws ExecutionException Error
     */
    public boolean performActionOnUiThread(int viewId, int action, @Nullable Bundle args)
            throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mNodeProvider.performAction(viewId, action, args));
    }

    /**
     * Helper method to perform an action on the UI, then poll for a given criteria to verify the
     * action was completed.
     *
     * @param viewId int virtualViewId of the given node
     * @param action int desired AccessibilityNodeInfo action
     * @param args Bundle action bundle
     * @param criteria Callable<Boolean> criteria to poll against to verify completion
     * @return boolean return value of performAction
     * @throws ExecutionException Error
     * @throws Throwable Error
     */
    public boolean performActionOnUiThread(
            int viewId, int action, Bundle args, Callable<Boolean> criteria)
            throws ExecutionException, Throwable {
        return performActionOnUiThread(viewId, action, args, criteria, NODE_TIMEOUT_ERROR);
    }

    /**
     * Helper method to perform an action on the UI, then poll for a given criteria to verify the
     * action was completed.
     *
     * @param viewId int virtualViewId of the given node
     * @param action int desired AccessibilityNodeInfo action
     * @param args Bundle action bundle
     * @param criteria Callable<Boolean> criteria to poll against to verify completion
     * @param exceptionMsg message to output if criteria is not satisfied within timeout
     * @return boolean return value of performAction
     * @throws ExecutionException Error
     * @throws Throwable Error
     */
    public boolean performActionOnUiThread(
            int viewId, int action, Bundle args, Callable<Boolean> criteria, String exceptionMsg)
            throws ExecutionException, Throwable {
        boolean returnValue = performActionOnUiThread(viewId, action, args);
        CriteriaHelper.pollUiThread(criteria, exceptionMsg);
        return returnValue;
    }

    /**
     * Helper method to set extended selection.
     *
     * @param viewId int virtualViewId of the node to which selection is assigned.
     * @param startNodeId int virtualViewId of the start node.
     * @param startNodeOffset int offset of the start node.
     * @param endNodeId int virtualViewId of the end node.
     * @param endNodeOffset int offset of the end node.
     * @return boolean return value of setting selection.
     */
    public boolean setSelectionOnUiThread(
            int viewId,
            int startNodeId,
            int startNodeOffset,
            int startOffsetType,
            int endNodeId,
            int endNodeOffset,
            int endOffsetType)
            throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        WebContentsAccessibilityImplJni.get()
                                .setExtendedSelection(
                                        mWcax.mNativeObj,
                                        viewId,
                                        startNodeId,
                                        startNodeOffset,
                                        startOffsetType,
                                        endNodeId,
                                        endNodeOffset,
                                        endOffsetType));
    }

    /**
     * Helper method to set extended selection with given arguments.
     *
     * @param viewId int virtualViewId of the node to which selection is assigned.
     * @param args Bundle arguments for setting selection.
     * @return boolean return value of setting selection.
     */
    public boolean setSelectionOnUiThread(int viewId, @Nullable Bundle args)
            throws ExecutionException {
        return performActionOnUiThread(viewId, ACTION_SET_EXTENDED_SELECTION.getId(), args);
    }

    /**
     * Helper method to clear extended selection.
     *
     * @param viewId int virtualViewId of the node from which selection is cleared.
     * @return boolean whether the action was accepted.
     */
    public boolean clearSelectionOnUiThread(int viewId) throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        WebContentsAccessibilityImplJni.get()
                                .clearExtendedSelection(mWcax.mNativeObj, viewId));
    }

    /** Helper method for executing a given JS method for the current web contents. */
    public void executeJS(String method) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> getWebContents().evaluateJavaScriptForTests(method, null));
    }

    public String executeJSAndGetResult(String method) throws TimeoutException {
        TestCallbackHelperContainer.OnEvaluateJavaScriptResultHelper javascriptHelper =
                new TestCallbackHelperContainer.OnEvaluateJavaScriptResultHelper();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    javascriptHelper.evaluateJavaScriptForTests(getWebContents(), method);
                });
        javascriptHelper.waitUntilHasValue();
        return javascriptHelper.getJsonResultAndClear();
    }

    /**
     * Helper method to focus a given node.
     *
     * @param virtualViewId The virtualViewId of the node to focus
     * @throws Throwable Error
     */
    public void focusNode(int virtualViewId) throws Throwable {
        // Focus given node, assert actions were performed, then poll until node is updated.
        Assert.assertTrue(
                performActionOnUiThread(
                        virtualViewId, AccessibilityNodeInfoCompat.ACTION_FOCUS, null));
        Assert.assertTrue(
                performActionOnUiThread(
                        virtualViewId,
                        AccessibilityNodeInfoCompat.ACTION_ACCESSIBILITY_FOCUS,
                        null));
        ThreadUtils.runOnUiThreadBlocking(
                () -> mNodeProvider.createAccessibilityNodeInfo(virtualViewId));

        CriteriaHelper.pollUiThread(
                () -> {
                    AccessibilityNodeInfoCompat node =
                            mNodeProvider.createAccessibilityNodeInfo(virtualViewId);
                    return node.isAccessibilityFocused()
                            && (!node.isFocusable() || node.isFocused());
                },
                NODE_TIMEOUT_ERROR);
    }

    /**
     * Helper method for setting standard AccessibilityDelegate. The delegate is set on the parent
     * as WebContentsAccessibilityImpl sends events using the parent.
     */
    public void setAccessibilityDelegate() {
        ((ViewGroup) getContainerView().getParent())
                .setAccessibilityDelegate(sContentShellDelegate);
    }

    /**
     * Call through the WebContentsAccessibilityImpl to send a signal that we are ready to begin a
     * test (using the kEndOfTest signal for simplicity). Poll until we receive the generated Blink
     * event in response, then reset the tracker.
     */
    public void sendReadyForTestSignal() {
        ThreadUtils.runOnUiThreadBlocking(() -> mWcax.signalEndOfTestForTesting());
        CriteriaHelper.pollUiThread(() -> mTracker.testComplete(), READY_FOR_TEST_ERROR);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTracker.signalReadyForTest();
                    // Reset event dispatcher state and event counts accumulated before this signal
                    // so that they are not attributed to the test or affect event dispatching.
                    mWcax.resetEventStateForTesting();
                });
    }

    /**
     * Call through the WebContentsAccessibilityImpl to send a kEndOfTest event to signal that we
     * are done with a test. Poll until we receive the generated Blink event in response.
     */
    public void sendEndOfTestSignal() {
        ThreadUtils.runOnUiThreadBlocking(() -> mWcax.signalEndOfTestForTesting());
        CriteriaHelper.pollUiThread(() -> mTracker.testComplete(), END_OF_TEST_ERROR);
    }

    /** Add a custom comment or annotation to the tracker's events list. */
    public void addCommentToTracker(String comment) {
        mTracker.addComment(comment);
    }

    /**
     * Helper method to generate results from the |AccessibilityActionAndEventTracker|.
     *
     * @return          String      List of all actions and events performed during test.
     */
    public String getTrackerResults() {
        return mTracker.results();
    }

    /**
     * Polls native until all expected iframe/embedding child accessibility trees are attached and
     * finished loading. Child frames serialize and stitch their AXTrees asynchronously relative to
     * the main frame's kEndOfTest signal.
     */
    public void waitForAllChildTreesLoaded() {
        CriteriaHelper.pollUiThread(
                () -> mWcax.areAllChildTreesLoadedForTesting(), IFRAME_TIMEOUT_ERROR);
        ThreadUtils.runOnUiThreadBlocking(() -> mWcax.clearNodeInfoCache());
    }

    /**
     * Returns the WebView's full AccessibilityNodeInfo tree as a String, excluding screen size
     * dependent attributes.
     */
    public String generateAccessibilityNodeInfoTree() {
        return generateAccessibilityNodeInfoTree(false);
    }

    /**
     * Returns the WebView's full AccessibilityNodeInfo tree as a String.
     *
     * @param includeScreenSizeDependentAttributes whether to include attributes that depend on
     *     screen size (e.g. bounds).
     */
    public String generateAccessibilityNodeInfoTree(boolean includeScreenSizeDependentAttributes) {
        StringBuilder builder = new StringBuilder();

        // Find the root node and generate its string.
        int rootNodevvId = waitForNodeMatching(sClassNameMatcher, "android.webkit.WebView");
        AccessibilityNodeInfoCompat nodeInfo = createAccessibilityNodeInfoBlocking(rootNodevvId);
        builder.append(
                AccessibilityNodeInfoUtils.toString(
                        mWcax, nodeInfo, includeScreenSizeDependentAttributes));

        builder.append(getLabeledByString(rootNodevvId));

        // Recursively generate strings for all descendants.
        for (int i = 0; i < nodeInfo.getChildCount(); ++i) {
            int childId = getChildId(rootNodevvId, i);
            AccessibilityNodeInfoCompat childNodeInfo =
                    createAccessibilityNodeInfoBlocking(childId);
            recursivelyFormatTree(
                    childNodeInfo, childId, builder, "++", includeScreenSizeDependentAttributes);
        }

        return builder.toString();
    }

    /**
     * Recursively add AccessibilityNodeInfo descendants to the given builder.
     *
     * @param node the node to print all descendants for
     * @param nodeId the virtual id to the node to print all descendants for
     * @param builder the builder to add generated Strings to
     * @param indent the prefix to indent each generation with, e.g. "++"
     * @param includeScreenSizeDependentAttributes whether to include attributes that depend on
     *     screen size (e.g. bounds).
     */
    private void recursivelyFormatTree(
            AccessibilityNodeInfoCompat node,
            int nodeId,
            StringBuilder builder,
            String indent,
            boolean includeScreenSizeDependentAttributes) {
        builder.append("\n")
                .append(indent)
                .append(
                        AccessibilityNodeInfoUtils.toString(
                                mWcax, node, includeScreenSizeDependentAttributes));
        builder.append(getLabeledByString(nodeId));

        for (int j = 0; j < node.getChildCount(); ++j) {
            int childId = getChildId(nodeId, j);
            AccessibilityNodeInfoCompat childNodeInfo =
                    createAccessibilityNodeInfoBlocking(childId);
            recursivelyFormatTree(
                    childNodeInfo,
                    childId,
                    builder,
                    indent + "++",
                    includeScreenSizeDependentAttributes);
        }
    }

    private String getLabeledByString(int nodeId) {
        int[] labeledByNodeIds = getLabeledByNodeIds(nodeId);
        if (labeledByNodeIds.length == 0) {
            return "";
        }

        StringJoiner joiner = new StringJoiner(", ");
        for (int labeledByNodeId : labeledByNodeIds) {
            AccessibilityNodeInfoCompat labeledByNode =
                    createAccessibilityNodeInfoBlocking(labeledByNodeId);
            Assert.assertNotNull(
                    "Could not create AccessibilityNodeInfo for labeledByNodeId: "
                            + labeledByNodeId,
                    labeledByNode);

            String resourceId = labeledByNode.getViewIdResourceName();
            if (resourceId == null) {
                continue;
            }

            CharSequence text = labeledByNode.getText();
            CharSequence contentDescription = labeledByNode.getContentDescription();

            if (text == null && contentDescription == null) {
                continue;
            }

            StringBuilder builder = new StringBuilder();
            builder.append(resourceId).append("=");
            if (text != null) {
                builder.append("(text:\"").append(text).append("\")");
            } else {
                builder.append("(contentDescription:\"").append(contentDescription).append("\")");
            }
            joiner.add(builder);
        }

        if (joiner.length() == 0) {
            return "";
        }

        return " labeledByIds:[" + joiner + "]";
    }

    /**
     * Returns the AccessibilityNodeInfoCompat object for the given virtual view ID.
     *
     * @param virtualViewId the virtual view ID of the node to create.
     */
    private AccessibilityNodeInfoCompat createAccessibilityNodeInfoBlocking(int virtualViewId) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mNodeProvider.createAccessibilityNodeInfo(virtualViewId));
    }

    /**
     * Read the contents of a file, and return as a String.
     *
     * @param file relative file path to read (including path and name)
     * @return contents of the given file.
     */
    protected String readExpectationFile(String file) {
        String directory = Environment.getExternalStorageDirectory().getPath() + BASE_DIRECTORY;

        try {
            File expectedFile = new File(directory, "/" + file);
            FileInputStream fis = new FileInputStream(expectedFile);

            byte[] data = new byte[(int) expectedFile.length()];
            fis.read(data);
            fis.close();

            return new String(data);
        } catch (IOException e) {
            throw new AssertionError(EXPECTATIONS_NULL, e);
        }
    }

    /**
     * Check that a given file exists on disk.
     *
     * @param file                  String - file to check, including path and name
     */
    protected void verifyInputFile(String file) {
        String directory = Environment.getExternalStorageDirectory().getPath() + BASE_DIRECTORY;

        File expectedFile = new File(directory, "/" + file);
        Assert.assertTrue(
                MISSING_FILE_ERROR
                        + " could not find the directory: "
                        + directory
                        + ", and/or file: "
                        + expectedFile.getPath(),
                expectedFile.exists());
    }
}
