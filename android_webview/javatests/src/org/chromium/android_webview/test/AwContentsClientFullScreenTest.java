// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import static org.chromium.android_webview.test.AwActivityTestRule.WAIT_TIMEOUT_MS;

import android.content.Context;
import android.os.Build;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;

import androidx.test.InstrumentationRegistry;
import androidx.test.filters.MediumTest;

import org.hamcrest.Matchers;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.Parameterized;
import org.junit.runners.Parameterized.UseParametersRunnerFactory;

import org.chromium.android_webview.AwContents;
import org.chromium.android_webview.test.util.JSUtils;
import org.chromium.android_webview.test.util.JavascriptEventObserver;
import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.UserData;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.content_public.browser.test.util.TouchCommon;
import org.chromium.device.mojom.ScreenOrientationLockType;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Test the fullscreen API (WebChromeClient::onShow/HideCustomView).
 *
 * <p>Fullscreen support follows a different code path depending on whether the element is a video
 * or not, so we test we both. For non-video elements we pick a div containing a video and custom
 * html controls since this is a very common use case.
 */
@RunWith(Parameterized.class)
@UseParametersRunnerFactory(AwJUnit4ClassRunnerWithParameters.Factory.class)
public class AwContentsClientFullScreenTest extends AwParameterizedTest {
    @Rule public AwActivityTestRule mActivityTestRule;

    private static final String VIDEO_TEST_URL =
            "file:///android_asset/full_screen_video_test.html";
    private static final String VIDEO_INSIDE_DIV_TEST_URL =
            "file:///android_asset/full_screen_video_inside_div_test.html";

    // These values must be kept in sync with the strings in
    // full_screen_video_test.html, full_screen_video_inside_div_test.html and
    // full_screen_video.js.
    private static final String VIDEO_ID = "video";
    private static final String CUSTOM_PLAY_CONTROL_ID = "playControl";
    private static final String CUSTOM_FULLSCREEN_CONTROL_ID = "fullscreenControl";
    private static final String FULLSCREEN_ERROR_OBSERVER = "javaFullScreenErrorObserver";

    private FullScreenVideoTestAwContentsClient mContentsClient;
    private AwTestContainerView mTestContainerView;

    public AwContentsClientFullScreenTest(AwSettingsMutation param) {
        this.mActivityTestRule = new AwActivityTestRule(param.getMutation());
    }

    @Before
    public void setUp() {
        mContentsClient =
                new FullScreenVideoTestAwContentsClient(
                        mActivityTestRule.getActivity(),
                        mActivityTestRule.isHardwareAcceleratedTest());
        mTestContainerView = mActivityTestRule.createAwTestContainerViewOnMainSync(mContentsClient);
        AwActivityTestRule.enableJavaScriptOnUiThread(mTestContainerView.getAwContents());
        mTestContainerView.getAwContents().getSettings().setFullscreenSupported(true);
    }

    @MediumTest
    @Feature({"AndroidWebView"})
    @DisableHardwareAcceleration
    @Test
    public void testFullscreenVideoInSoftwareModeDoesNotDeadlock() throws Throwable {
        // Although fullscreen video is not supported without hardware acceleration
        // we should not deadlock if apps try to use it.
        loadTestPageAndClickFullscreen(VIDEO_TEST_URL);
        mContentsClient.waitForCustomViewShown();
        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(() -> mContentsClient.getExitCallback().onCustomViewHidden());
        mContentsClient.waitForCustomViewHidden();
    }

    @MediumTest
    @Feature({"AndroidWebView"})
    @DisableHardwareAcceleration
    @Test
    public void testFullscreenForNonVideoElementIsSupportedInSoftwareMode() throws Throwable {
        // Fullscreen for non-video elements is supported and works as expected. Note that
        // this test is the same as testOnShowAndHideCustomViewWithCallback_videoInsideDiv below.
        doTestOnShowAndHideCustomViewWithCallback(VIDEO_INSIDE_DIV_TEST_URL);
    }

    @MediumTest
    @Feature({"AndroidWebView"})
    @Test
    public void testOnShowAndHideCustomViewWithCallback_video() throws Throwable {
        doTestOnShowAndHideCustomViewWithCallback(VIDEO_TEST_URL);
    }

    @MediumTest
    @Feature({"AndroidWebView"})
    @Test
    public void testOnShowAndHideCustomViewWithCallback_videoInsideDiv() throws Throwable {
        doTestOnShowAndHideCustomViewWithCallback(VIDEO_INSIDE_DIV_TEST_URL);
    }

    @MediumTest
    @Feature({"AndroidWebView"})
    @Test
    public void testAdoptExitsFullscreen() throws Throwable {
        doOnShowCustomViewTest(VIDEO_INSIDE_DIV_TEST_URL);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AwTestContainerView newContainer =
                            new AwTestContainerView(mActivityTestRule.getActivity(), false);
                    ((ViewGroup) mTestContainerView.getParent()).removeView(mTestContainerView);
                    mTestContainerView
                            .getAwContents()
                            .adopt(newContainer, newContainer.getInternalAccessDelegate());
                    Assert.assertFalse(mTestContainerView.getAwContents().isFullScreen());
                });
        mContentsClient.waitForCustomViewHidden();
    }

    // With a library listening for fullscreen, the page stays fullscreen while the app keeps
    // showing the custom view and only moves once the app is done.
    @MediumTest
    @Feature({"AndroidWebView"})
    @Test
    public void testAdoptWaitsForFullscreenToEndWhenListening() throws Throwable {
        AwContents awContents = mTestContainerView.getAwContents();
        ThreadUtils.runOnUiThreadBlocking(() -> awContents.setFullscreenListener(unused -> {}));
        doOnShowCustomViewTest(VIDEO_INSIDE_DIV_TEST_URL);

        AwTestContainerView newContainer =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> adoptIntoNewContainer(ContextUtils.getApplicationContext()));
        Assert.assertTrue(ThreadUtils.runOnUiThreadBlocking(awContents::isFullScreen));

        ThreadUtils.runOnUiThreadBlocking(
                () -> mContentsClient.getExitCallback().onCustomViewHidden());
        mContentsClient.waitForCustomViewHidden();
        Assert.assertFalse(ThreadUtils.runOnUiThreadBlocking(awContents::isFullScreen));
        Assert.assertEquals(
                newContainer,
                ThreadUtils.runOnUiThreadBlocking(awContents::getPrimaryContainerView));
    }

    // Once the page has moved, nothing else shows it, so the custom view leaving its window without
    // the app calling back has to end fullscreen.
    @MediumTest
    @Feature({"AndroidWebView"})
    @Test
    public void testAdoptedPageExitsFullscreenWhenViewLeavesWindow() throws Throwable {
        AwContents awContents = mTestContainerView.getAwContents();
        // The library cleans up the old container's context once fullscreen ends, so the page has
        // to have moved by then.
        AtomicReference<View> containerOnExit = new AtomicReference<>();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        awContents.setFullscreenListener(
                                fullscreen -> {
                                    if (!fullscreen) {
                                        containerOnExit.set(awContents.getPrimaryContainerView());
                                    }
                                }));
        doOnShowCustomViewTest(VIDEO_INSIDE_DIV_TEST_URL);
        AwTestContainerView newContainer =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> adoptIntoNewContainer(ContextUtils.getApplicationContext()));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    View customView = mContentsClient.getCustomView();
                    ((ViewGroup) customView.getParent()).removeView(customView);
                });
        mContentsClient.waitForCustomViewHidden();
        Assert.assertFalse(ThreadUtils.runOnUiThreadBlocking(awContents::isFullScreen));
        Assert.assertEquals(newContainer, containerOnExit.get());
    }

    // Holding off would otherwise only hit the attached old container once fullscreen ends.
    @MediumTest
    @Feature({"AndroidWebView"})
    @Test
    public void testAdoptWithOldContainerAttachedThrowsWhileFullscreen() throws Throwable {
        AwContents awContents = mTestContainerView.getAwContents();
        ThreadUtils.runOnUiThreadBlocking(() -> awContents.setFullscreenListener(unused -> {}));
        doOnShowCustomViewTest(VIDEO_INSIDE_DIV_TEST_URL);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AwTestContainerView newContainer =
                            new AwTestContainerView(mActivityTestRule.getActivity(), false);
                    AwContents.InternalAccessDelegate accessDelegate =
                            newContainer.getInternalAccessDelegate();
                    Assert.assertThrows(
                            IllegalStateException.class,
                            () -> awContents.adopt(newContainer, accessDelegate));
                });
    }

    /** Moves the page out of its container to a new one made with {@code context}. */
    private AwTestContainerView adoptIntoNewContainer(Context context) {
        AwContents awContents = mTestContainerView.getAwContents();
        View oldContainer = awContents.getPrimaryContainerView();
        ((ViewGroup) oldContainer.getParent()).removeView(oldContainer);
        AwTestContainerView newContainer =
                new AwTestContainerView(context, mActivityTestRule.isHardwareAcceleratedTest());
        newContainer.initialize(awContents);
        awContents.adopt(newContainer, newContainer.getInternalAccessDelegate());
        return newContainer;
    }

    private static class TestWebContentsUserData implements UserData {
        private final CallbackHelper mDestroyedHelper;

        TestWebContentsUserData(CallbackHelper destroyedHelper) {
            mDestroyedHelper = destroyedHelper;
        }

        @Override
        public void destroy() {
            mDestroyedHelper.notifyCalled();
        }
    }

    @MediumTest
    @Feature({"AndroidWebView"})
    @Test
    public void testDestroyInFullscreenDestroysWebContentsUserData() throws Throwable {
        doOnShowCustomViewTest(VIDEO_INSIDE_DIV_TEST_URL);
        AwContents awContents = mTestContainerView.getAwContents();
        CallbackHelper destroyedHelper = new CallbackHelper();
        WebContents webContents = getWebContentsOnUiThread();
        TestWebContentsUserData userData =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                webContents.getOrSetUserData(
                                        TestWebContentsUserData.class,
                                        ignored -> new TestWebContentsUserData(destroyedHelper)));
        Assert.assertNotNull(userData);

        mActivityTestRule.destroyAwContentsOnMainSync(awContents);
        destroyedHelper.waitForOnly();
        Assert.assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> webContents.getOrSetUserData(TestWebContentsUserData.class, null)));
    }

    public void doTestOnShowAndHideCustomViewWithCallback(String videoTestUrl) throws Throwable {
        doOnShowAndHideCustomViewTest(
                videoTestUrl, () -> mContentsClient.getExitCallback().onCustomViewHidden());
    }

    @MediumTest
    @Feature({"AndroidWebView"})
    @Test
    public void testOnShowAndHideCustomViewWithJavascript_video() throws Throwable {
        doTestOnShowAndHideCustomViewWithJavascript(VIDEO_TEST_URL);
    }

    @MediumTest
    @Feature({"AndroidWebView"})
    @Test
    public void testOnShowAndHideCustomViewWithJavascript_videoInsideDiv() throws Throwable {
        doTestOnShowAndHideCustomViewWithJavascript(VIDEO_INSIDE_DIV_TEST_URL);
    }

    public void doTestOnShowAndHideCustomViewWithJavascript(String videoTestUrl) throws Throwable {
        doOnShowAndHideCustomViewTest(
                videoTestUrl, () -> DOMUtils.exitFullscreen(mTestContainerView.getWebContents()));
    }

    @MediumTest
    @Feature({"AndroidWebView"})
    @Test
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428700262")
    // Originally flaked only in multi-process mode (http://crbug.com/616501)
    public void testOnShowAndHideCustomViewWithBackKey_video() throws Throwable {
        doTestOnShowAndHideCustomViewWithBackKey(VIDEO_TEST_URL);
    }

    @MediumTest
    @Feature({"AndroidWebView"})
    @Test
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428700262")
    public void testOnShowAndHideCustomViewWithBackKey_videoInsideDiv() throws Throwable {
        doTestOnShowAndHideCustomViewWithBackKey(VIDEO_INSIDE_DIV_TEST_URL);
    }

    public void doTestOnShowAndHideCustomViewWithBackKey(String videoTestUrl) throws Throwable {
        doOnShowCustomViewTest(videoTestUrl);

        // The key event should not be propagated to mTestContainerView (the original container
        // view).
        mTestContainerView.setOnKeyListener(
                (v, keyCode, event) -> {
                    Assert.fail("mTestContainerView received key event");
                    return false;
                });

        InstrumentationRegistry.getInstrumentation().sendKeyDownUpSync(KeyEvent.KEYCODE_BACK);
        mContentsClient.waitForCustomViewHidden();
        Assert.assertFalse(mContentsClient.wasOnUnhandledKeyUpEventCalled());
        assertWaitForIsEmbedded();
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testExitFullscreenEndsIfAppInvokesCallbackFromOnHideCustomView() throws Throwable {
        mContentsClient.setOnHideCustomViewRunnable(
                () -> mContentsClient.getExitCallback().onCustomViewHidden());
        doTestOnShowAndHideCustomViewWithCallback(VIDEO_TEST_URL);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @DisabledTest(message = "crbug.com/370664425")
    public void testOnShowCustomViewAndPlayWithHtmlControl_video() throws Throwable {
        doTestOnShowCustomViewAndPlayWithHtmlControl(VIDEO_TEST_URL);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testOnShowCustomViewAndPlayWithHtmlControl_videoInsideDiv() throws Throwable {
        doTestOnShowCustomViewAndPlayWithHtmlControl(VIDEO_INSIDE_DIV_TEST_URL);
    }

    public void doTestOnShowCustomViewAndPlayWithHtmlControl(String videoTestUrl) throws Throwable {
        doOnShowCustomViewTest(videoTestUrl);
        Assert.assertTrue(DOMUtils.isMediaPaused(getWebContentsOnUiThread(), VIDEO_ID));

        playVideo();
        DOMUtils.waitForMediaPlay(getWebContentsOnUiThread(), VIDEO_ID);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testFullscreenNotSupported_video() throws Throwable {
        doTestFullscreenNotSupported(VIDEO_TEST_URL);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testFullscreenNotSupported_videoInsideDiv() throws Throwable {
        doTestFullscreenNotSupported(VIDEO_INSIDE_DIV_TEST_URL);
    }

    public void doTestFullscreenNotSupported(String videoTestUrl) throws Throwable {
        mTestContainerView.getAwContents().getSettings().setFullscreenSupported(false);
        final JavascriptEventObserver fullscreenErrorObserver =
                registerObserver(FULLSCREEN_ERROR_OBSERVER);

        loadTestPageAndClickFullscreen(videoTestUrl);

        Assert.assertTrue(fullscreenErrorObserver.waitForEvent(WAIT_TIMEOUT_MS));
        Assert.assertFalse(mContentsClient.wasCustomViewShownCalled());
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testPowerSaveBlockerIsEnabledDuringFullscreenPlayback_video() throws Throwable {
        doTestPowerSaveBlockerIsEnabledDuringFullscreenPlayback(VIDEO_TEST_URL);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testPowerSaveBlockerIsEnabledDuringFullscreenPlayback_videoInsideDiv()
            throws Throwable {
        doTestPowerSaveBlockerIsEnabledDuringFullscreenPlayback(VIDEO_INSIDE_DIV_TEST_URL);
    }

    public void doTestPowerSaveBlockerIsEnabledDuringFullscreenPlayback(String videoTestUrl)
            throws Throwable {
        // Enter fullscreen.
        doOnShowCustomViewTest(videoTestUrl);
        View customView = mContentsClient.getCustomView();

        // No power save blocker is active before playback starts.
        assertKeepScreenOnActive(customView, false);

        // Play and verify that there is an active power save blocker.
        playVideo();
        assertWaitForKeepScreenOnActive(customView, true);

        // Stop the video and verify that the power save blocker is gone.
        DOMUtils.pauseMedia(getWebContentsOnUiThread(), VIDEO_ID);
        assertWaitForKeepScreenOnActive(customView, false);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testPowerSaveBlockerIsEnabledDuringEmbeddedPlayback() throws Throwable {
        Assert.assertFalse(DOMUtils.isFullscreen(getWebContentsOnUiThread()));
        loadTestPage(VIDEO_INSIDE_DIV_TEST_URL);

        // No power save blocker is active before playback starts.
        assertKeepScreenOnActive(mTestContainerView, false);

        // Play and verify that there is an active power save blocker.
        playVideoOnEmbedderView();
        assertWaitForKeepScreenOnActive(mTestContainerView, true);

        // Stop the video and verify that the power save blocker is gone.
        DOMUtils.pauseMedia(getWebContentsOnUiThread(), VIDEO_ID);
        assertWaitForKeepScreenOnActive(mTestContainerView, false);
    }

    @MediumTest
    @Feature({"AndroidWebView"})
    @Test
    @DisabledTest(message = "Flaky, see crbug.com/1425963")
    public void testPowerSaveBlockerIsTransferredToFullscreen() throws Throwable {
        Assert.assertFalse(DOMUtils.isFullscreen(getWebContentsOnUiThread()));
        loadTestPage(VIDEO_INSIDE_DIV_TEST_URL);

        // Play and verify that there is an active power save blocker.
        playVideoOnEmbedderView();
        assertWaitForKeepScreenOnActive(mTestContainerView, true);

        // Enter fullscreen and verify that the power save blocker is
        // still there.
        JSUtils.clickNodeWithUserGesture(
                mTestContainerView.getWebContents(), CUSTOM_FULLSCREEN_CONTROL_ID);
        mContentsClient.waitForCustomViewShown();
        assertKeepScreenOnActive(mTestContainerView, true);

        // Pause the video and the power save blocker is gone.
        DOMUtils.pauseMedia(getWebContentsOnUiThread(), VIDEO_ID);
        assertWaitForKeepScreenOnActive(mTestContainerView, false);

        // Exit fullscreen and the power save blocker is still gone.
        DOMUtils.exitFullscreen(getWebContentsOnUiThread());
        mContentsClient.waitForCustomViewHidden();
        assertKeepScreenOnActive(mTestContainerView, false);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testPowerSaveBlockerIsTransferredToEmbedded() throws Throwable {
        // Enter fullscreen.
        doOnShowCustomViewTest(VIDEO_INSIDE_DIV_TEST_URL);
        View customView = mContentsClient.getCustomView();

        // Play and verify that there is an active power save blocker
        // in fullscreen.
        playVideoOnEmbedderView();
        assertWaitForKeepScreenOnActive(customView, true);

        // Exit fullscreen and verify that the power save blocker is
        // still there.
        DOMUtils.exitFullscreen(getWebContentsOnUiThread());
        mContentsClient.waitForCustomViewHidden();
        assertKeepScreenOnActive(customView, true);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testReparentAwContents_FullScreenTransitionsState() throws Throwable {
        loadTestPage(VIDEO_TEST_URL);
        mTestContainerView = mActivityTestRule.reparentAwContents(mTestContainerView);
        mContentsClient.setActivity(mActivityTestRule.getActivity());

        JSUtils.clickNodeWithUserGesture(
                mTestContainerView.getWebContents(), CUSTOM_FULLSCREEN_CONTROL_ID);
        mContentsClient.waitForCustomViewShown();
        assertWaitForIsFullscreen();

        DOMUtils.exitFullscreen(getWebContentsOnUiThread());
        mContentsClient.waitForCustomViewHidden();
    }

    // The WebContent library tracks fullscreen through this, e.g. to keep its context around.
    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testFullscreenListenerToldOnEnterAndExit() throws Throwable {
        // Only touched on the UI thread.
        List<Boolean> calls = new ArrayList<>();
        ThreadUtils.runOnUiThreadBlocking(
                () -> mTestContainerView.getAwContents().setFullscreenListener(calls::add));

        doOnShowCustomViewTest(VIDEO_INSIDE_DIV_TEST_URL);
        ThreadUtils.runOnUiThreadBlocking(
                () -> mContentsClient.getExitCallback().onCustomViewHidden());
        mContentsClient.waitForCustomViewHidden();

        Assert.assertEquals(
                Arrays.asList(true, false),
                ThreadUtils.runOnUiThreadBlocking(() -> new ArrayList<>(calls)));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testScreenOrientationLockAndUnlockInFullscreen() throws Throwable {
        mContentsClient.setScreenOrientationLockSupported(true);
        doOnShowCustomViewTest(VIDEO_INSIDE_DIV_TEST_URL);

        // Lock accepted: callback fires with requested orientation and JS promise resolves.
        mContentsClient.setAcceptScreenOrientationLock(true);
        int lockCallCount = mContentsClient.getScreenOrientationLockCallCount();
        requestScreenOrientationLock("any");
        mContentsClient.waitForScreenOrientationLock(lockCallCount);
        Assert.assertEquals(
                ScreenOrientationLockType.ANY, mContentsClient.getLastRequestedOrientation());
        waitForOrientationLockResult("\"resolved\"");

        // Unlock from JS fires the unlock callback.
        int unlockCallCount = mContentsClient.getScreenOrientationUnlockCallCount();
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                mTestContainerView.getAwContents(),
                mContentsClient,
                "screen.orientation.unlock();");
        mContentsClient.waitForScreenOrientationUnlock(unlockCallCount);

        // Lock rejected: returning false rejects the JS promise with NotSupportedError and
        // does not mark a lock as applied.
        mContentsClient.setAcceptScreenOrientationLock(false);
        lockCallCount = mContentsClient.getScreenOrientationLockCallCount();
        int unlockCountBeforeReject = mContentsClient.getScreenOrientationUnlockCallCount();
        requestScreenOrientationLock("landscape");
        mContentsClient.waitForScreenOrientationLock(lockCallCount);
        Assert.assertEquals(
                ScreenOrientationLockType.LANDSCAPE, mContentsClient.getLastRequestedOrientation());
        waitForOrientationLockResult("\"NotSupportedError\"");

        // Exiting fullscreen should not trigger unlock since the rejected lock was never applied.
        DOMUtils.exitFullscreen(getWebContentsOnUiThread());
        mContentsClient.waitForCustomViewHidden();
        Assert.assertEquals(
                unlockCountBeforeReject, mContentsClient.getScreenOrientationUnlockCallCount());
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testScreenOrientationLockRequiresFullscreen() throws Throwable {
        mContentsClient.setScreenOrientationLockSupported(true);
        loadTestPage(VIDEO_INSIDE_DIV_TEST_URL);

        requestScreenOrientationLock("any");
        waitForOrientationLockResult("\"SecurityError\"");
        Assert.assertEquals(0, mContentsClient.getScreenOrientationLockCallCount());
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testScreenOrientationLockUnsupportedAndAutoUnlockOnExit() throws Throwable {
        // By default, isScreenOrientationLockSupported() returns false.
        doOnShowCustomViewTest(VIDEO_INSIDE_DIV_TEST_URL);

        requestScreenOrientationLock("any");
        waitForOrientationLockResult("\"NotSupportedError\"");
        Assert.assertEquals(0, mContentsClient.getScreenOrientationLockCallCount());

        // Once supported, acquiring a lock and exiting fullscreen should auto-unlock.
        mContentsClient.setScreenOrientationLockSupported(true);
        mContentsClient.setAcceptScreenOrientationLock(true);
        int lockCallCount = mContentsClient.getScreenOrientationLockCallCount();
        requestScreenOrientationLock("any");
        mContentsClient.waitForScreenOrientationLock(lockCallCount);
        waitForOrientationLockResult("\"resolved\"");

        int unlockCallCount = mContentsClient.getScreenOrientationUnlockCallCount();
        DOMUtils.exitFullscreen(getWebContentsOnUiThread());
        mContentsClient.waitForCustomViewHidden();
        mContentsClient.waitForScreenOrientationUnlock(unlockCallCount);
    }

    private void requestScreenOrientationLock(String orientation) throws Exception {
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                mTestContainerView.getAwContents(),
                mContentsClient,
                "window.__orientationLockResult = null;"
                        + "screen.orientation.lock('"
                        + orientation
                        + "').then("
                        + "  () => { window.__orientationLockResult = 'resolved'; },"
                        + "  (e) => { window.__orientationLockResult = e.name; });");
    }

    private void waitForOrientationLockResult(String expectedJsonResult) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        String result =
                                mActivityTestRule.executeJavaScriptAndWaitForResult(
                                        mTestContainerView.getAwContents(),
                                        mContentsClient,
                                        "window.__orientationLockResult");
                        Criteria.checkThat(result, Matchers.is(expectedJsonResult));
                    } catch (Exception e) {
                        throw new CriteriaNotSatisfiedException(e);
                    }
                });
    }

    private boolean shouldPlayOnFullScreenView() throws Exception {
        String testUrl = mTestContainerView.getAwContents().getUrl();
        return VIDEO_TEST_URL.equals(testUrl) && DOMUtils.isFullscreen(getWebContentsOnUiThread());
    }

    private void playVideo() throws Exception {
        if (shouldPlayOnFullScreenView()) {
            playVideoOnFullScreenView();
        } else {
            playVideoOnEmbedderView();
        }
    }

    private void playVideoOnEmbedderView() throws Exception {
        Assert.assertFalse(shouldPlayOnFullScreenView());
        waitUntilHaveEnoughDataForPlay();
        JSUtils.clickNodeWithUserGesture(
                mTestContainerView.getWebContents(), CUSTOM_PLAY_CONTROL_ID);
    }

    private void waitUntilHaveEnoughDataForPlay() {
        // crbug.com/936757: you are expected to wait before media playback is ready.
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        // Checking HTMLMediaElement.readyState == 4 (HAVE_ENOUGH_DATA).
                        int readyState =
                                DOMUtils.getNodeField(
                                        "readyState",
                                        getWebContentsOnUiThread(),
                                        VIDEO_ID,
                                        Integer.class);
                        Criteria.checkThat(readyState, Matchers.is(4));
                    } catch (Exception e) {
                        throw new RuntimeException(e);
                    }
                });
    }

    private void playVideoOnFullScreenView() throws Exception {
        Assert.assertTrue(shouldPlayOnFullScreenView());
        waitUntilHaveEnoughDataForPlay();
        // JSUtils.clickNodeWithUserGesture(getWebContentsOnUiThread(), nodeId);
        // The VIDEO_TEST_URL page goes fullscreen on the <video> element. In fullscreen
        // the button with id CUSTOM_PLAY_CONTROL_ID will not be visible, but the standard
        // html5 video controls are. The standard html5 controls are shadow html elements
        // without any ids so it is difficult to retrieve its precise location. However,
        // a large play control is rendered in the center of the custom view
        // (containing the fullscreen <video>) so we just rely on that fact here.
        TouchCommon.singleClickView(mContentsClient.getCustomView());
    }

    /**
     * Asserts that the keep screen on property in the given {@code view} is active as {@code
     * expected}. It also verifies that it is only active when the video is playing.
     */
    private void assertWaitForKeepScreenOnActive(final View view, final boolean expected) {
        // We need to poll because it takes time to synchronize the state between the android
        // views and Javascript.
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        Criteria.checkThat(
                                getKeepScreenOnOnInstrumentationThread(view),
                                Matchers.is(expected));
                        Criteria.checkThat(
                                DOMUtils.isMediaPaused(getWebContentsOnUiThread(), VIDEO_ID),
                                Matchers.not(expected));
                    } catch (TimeoutException e) {
                        throw new CriteriaNotSatisfiedException(e);
                    }
                });
    }

    private void assertKeepScreenOnActive(final View view, final boolean expectKeepScreenOn)
            throws Exception {
        Assert.assertEquals(expectKeepScreenOn, getKeepScreenOnOnInstrumentationThread(view));

        // Note: we're currently checking this after the above assertion to ensure that the timing
        // of failure is as close to the assertEquals check below.
        boolean ended = DOMUtils.isMediaEnded(getWebContentsOnUiThread(), VIDEO_ID);
        // If this fails, consider increasing the media length.
        Assert.assertFalse("Media playback should not end too early to test this.", ended);

        boolean expectPaused = !expectKeepScreenOn;
        boolean paused = DOMUtils.isMediaPaused(getWebContentsOnUiThread(), VIDEO_ID);
        Assert.assertEquals(
                "The playback should be paused/not paused as expected.", expectPaused, paused);
    }

    private boolean getKeepScreenOnOnInstrumentationThread(final View view) {
        try {
            return ThreadUtils.runOnUiThreadBlocking(() -> getKeepScreenOnOnUiThread(view));
        } catch (Exception e) {
            Assert.fail(e.getMessage());
            return false;
        }
    }

    private boolean getKeepScreenOnOnUiThread(View view) {
        // The power save blocker is added to the container view.
        // Search the view hierarchy for it.
        if (view instanceof ViewGroup) {
            ViewGroup viewGroup = (ViewGroup) view;
            for (int i = 0; i < viewGroup.getChildCount(); i++) {
                if (getKeepScreenOnOnUiThread(viewGroup.getChildAt(i))) {
                    return true;
                }
            }
        }
        return view.getKeepScreenOn();
    }

    private void assertWaitForIsFullscreen() {
        // We need to poll because the Javascript state is updated asynchronously
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        Criteria.checkThat(
                                DOMUtils.isFullscreen(getWebContentsOnUiThread()),
                                Matchers.is(true));
                    } catch (TimeoutException e) {
                        throw new CriteriaNotSatisfiedException(e);
                    }
                });
    }

    private void assertWaitForIsEmbedded() {
        // We need to poll because the Javascript state is updated asynchronously
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        Criteria.checkThat(
                                DOMUtils.isFullscreen(getWebContentsOnUiThread()),
                                Matchers.is(false));
                    } catch (TimeoutException e) {
                        throw new CriteriaNotSatisfiedException(e);
                    }
                });
        // TODO: Test that inline video is actually displayed.
    }

    private JavascriptEventObserver registerObserver(final String observerName) {
        final JavascriptEventObserver observer = new JavascriptEventObserver();
        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () -> observer.register(mTestContainerView.getWebContents(), observerName));
        return observer;
    }

    private void doOnShowAndHideCustomViewTest(String videoTestUrl, final Runnable existFullscreen)
            throws Throwable {
        doOnShowCustomViewTest(videoTestUrl);
        InstrumentationRegistry.getInstrumentation().runOnMainSync(existFullscreen);
        mContentsClient.waitForCustomViewHidden();
        assertWaitForIsEmbedded();
    }

    private void doOnShowCustomViewTest(String videoTestUrl) throws Exception {
        loadTestPageAndClickFullscreen(videoTestUrl);
        mContentsClient.waitForCustomViewShown();
        assertWaitForIsFullscreen();
    }

    private void loadTestPageAndClickFullscreen(String videoTestUrl) throws Exception {
        loadTestPage(videoTestUrl);
        JSUtils.clickNodeWithUserGesture(
                mTestContainerView.getWebContents(), CUSTOM_FULLSCREEN_CONTROL_ID);
    }

    private void loadTestPage(String videoTestUrl) throws Exception {
        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(),
                mContentsClient.getOnPageFinishedHelper(),
                videoTestUrl);
        // As we are loading a non-trivial page, let's wait until we have something displayed.
        mActivityTestRule.waitForVisualStateCallback(mTestContainerView.getAwContents());
    }

    private WebContents getWebContentsOnUiThread() {
        try {
            return ThreadUtils.runOnUiThreadBlocking(() -> mTestContainerView.getWebContents());
        } catch (Exception e) {
            Assert.fail(e.getMessage());
            return null;
        }
    }
}
