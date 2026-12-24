// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.Parameterized;
import org.junit.runners.Parameterized.UseParametersRunnerFactory;

import org.chromium.android_webview.AwContents;
import org.chromium.android_webview.AwMediaCaptureController;
import org.chromium.android_webview.AwMediaCaptureState;
import org.chromium.android_webview.permission.AwPermissionRequest;
import org.chromium.android_webview.test.util.CommonResources;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Feature;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.net.test.util.TestWebServer;

import java.util.ArrayList;
import java.util.List;

/** Instrumentation tests for {@link AwMediaCaptureController}. */
@RunWith(Parameterized.class)
@UseParametersRunnerFactory(AwJUnit4ClassRunnerWithParameters.Factory.class)
@Batch(Batch.PER_CLASS)
public class AwMediaCaptureControllerTest extends AwParameterizedTest {
    @Rule public AwActivityTestRule mActivityTestRule;

    private static final String MEDIA_PAGE =
            """
            <html>
              <script>
                window.activeStream = null;
                navigator.mediaDevices.getUserMedia({audio: true, video: true})
                  .then(stream => {
                    window.activeStream = stream;
                    stream.getAudioTracks()[0].onended = () => {
                      document.title = 'audio_ended';
                    };
                    document.title = 'capturing';
                  })
                  .catch(err => {
                    document.title = 'error:' + err.name;
                  });
              </script>
            </html>
            """;

    private static final class RecordingListener
            implements AwMediaCaptureController.MediaCaptureListener {
        final CallbackHelper mCallbackHelper = new CallbackHelper();
        final List<AwMediaCaptureState> mEvents = new ArrayList<>();

        @Override
        public void onMediaCaptureStateChanged(AwMediaCaptureState state) {
            synchronized (mEvents) {
                mEvents.add(state);
            }
            mCallbackHelper.notifyCalled();
        }

        AwMediaCaptureState getEvent(int index) {
            synchronized (mEvents) {
                return mEvents.get(index);
            }
        }
    }

    private TestWebServer mTestWebServer;
    private String mMediaPageUrl;
    private TestAwContentsClient mContentsClient;

    public AwMediaCaptureControllerTest(AwSettingsMutation param) {
        mActivityTestRule = new AwActivityTestRule(param.getMutation());
    }

    @Before
    public void setUp() throws Exception {
        mTestWebServer = TestWebServer.start();
        mMediaPageUrl =
                mTestWebServer.setResponse(
                        "/media", MEDIA_PAGE, CommonResources.getTextHtmlHeaders(true));
    }

    @After
    public void tearDown() {
        mTestWebServer.shutdown();
        mTestWebServer = null;
    }

    private AwContents createGrantingAwContents() throws Exception {
        mContentsClient =
                new TestAwContentsClient() {
                    @Override
                    public void onPermissionRequest(AwPermissionRequest request) {
                        request.grant();
                    }
                };
        AwContents awContents =
                mActivityTestRule
                        .createAwTestContainerViewOnMainSync(mContentsClient)
                        .getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(awContents);
        return awContents;
    }

    private void pollTitleAs(String title, AwContents awContents) {
        AwActivityTestRule.pollInstrumentationThread(
                () -> title.equals(mActivityTestRule.getTitleOnUiThread(awContents)));
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    @CommandLineFlags.Add(ContentSwitches.USE_FAKE_DEVICE_FOR_MEDIA_STREAM)
    public void testMultipleListenersTrackChangesAndStop() throws Throwable {
        AwContents awContents = createGrantingAwContents();
        AwMediaCaptureController controller = awContents.getMediaCaptureController();
        RecordingListener listener1 = new RecordingListener();
        RecordingListener listener2 = new RecordingListener();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    controller.addMediaCaptureListener(Runnable::run, listener1);
                    controller.addMediaCaptureListener(Runnable::run, listener2);
                    Assert.assertThrows(
                            IllegalStateException.class,
                            () -> controller.addMediaCaptureListener(Runnable::run, listener1));
                });

        AwMediaCaptureState audioVideo =
                new AwMediaCaptureState(
                        mMediaPageUrl,
                        AwMediaCaptureState.MEDIA_AUDIO | AwMediaCaptureState.MEDIA_VIDEO);
        mActivityTestRule.loadUrlAsync(awContents, mMediaPageUrl, null);
        listener1.mCallbackHelper.waitForCallback(0);
        listener2.mCallbackHelper.waitForCallback(0);
        Assert.assertEquals(audioVideo, listener1.getEvent(0));
        Assert.assertEquals(audioVideo, listener2.getEvent(0));
        pollTitleAs("capturing", awContents);

        // Remove listener2 (second removal is a no-op) and stop only the video track.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    controller.removeMediaCaptureListener(listener2);
                    controller.removeMediaCaptureListener(listener2);
                });
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                awContents, mContentsClient, "window.activeStream.getVideoTracks()[0].stop()");
        listener1.mCallbackHelper.waitForCallback(1);
        Assert.assertEquals(
                new AwMediaCaptureState(mMediaPageUrl, AwMediaCaptureState.MEDIA_AUDIO),
                listener1.getEvent(1));
        Assert.assertEquals(1, listener2.mCallbackHelper.getCallCount());

        // Forcefully stopping media capture must end the remaining track and notify NONE.
        ThreadUtils.runOnUiThreadBlocking(controller::stopMediaCapture);
        listener1.mCallbackHelper.waitForCallback(2);
        Assert.assertEquals(AwMediaCaptureState.NONE, listener1.getEvent(2));
        pollTitleAs("audio_ended", awContents);
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    @CommandLineFlags.Add(ContentSwitches.USE_FAKE_DEVICE_FOR_MEDIA_STREAM)
    public void testAddListenerDuringActiveCaptureNotifiesImmediately() throws Throwable {
        AwContents awContents = createGrantingAwContents();
        AwMediaCaptureController controller = awContents.getMediaCaptureController();
        RecordingListener probe = new RecordingListener();
        ThreadUtils.runOnUiThreadBlocking(
                () -> controller.addMediaCaptureListener(Runnable::run, probe));

        mActivityTestRule.loadUrlAsync(awContents, mMediaPageUrl, null);
        probe.mCallbackHelper.waitForCallback(0);

        RecordingListener listener = new RecordingListener();
        AwMediaCaptureState expected =
                new AwMediaCaptureState(
                        mMediaPageUrl,
                        AwMediaCaptureState.MEDIA_AUDIO | AwMediaCaptureState.MEDIA_VIDEO);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    controller.addMediaCaptureListener(Runnable::run, listener);
                    Assert.assertEquals(1, listener.mCallbackHelper.getCallCount());
                    Assert.assertEquals(expected, listener.getEvent(0));
                });
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    @CommandLineFlags.Add(ContentSwitches.USE_FAKE_DEVICE_FOR_MEDIA_STREAM)
    public void testDestroyWhileCapturingNotifiesAllListenersNone() throws Throwable {
        AwContents awContents = createGrantingAwContents();
        AwMediaCaptureController controller = awContents.getMediaCaptureController();
        RecordingListener listener1 = new RecordingListener();
        RecordingListener listener2 = new RecordingListener();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    controller.addMediaCaptureListener(Runnable::run, listener1);
                    controller.addMediaCaptureListener(Runnable::run, listener2);
                });

        mActivityTestRule.loadUrlAsync(awContents, mMediaPageUrl, null);
        listener1.mCallbackHelper.waitForCallback(0);
        listener2.mCallbackHelper.waitForCallback(0);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    awContents.destroy();
                    // Calls after destroy must be safe no-ops.
                    controller.stopMediaCapture();
                    controller.addMediaCaptureListener(Runnable::run, listener1);
                });

        listener1.mCallbackHelper.waitForCallback(1);
        listener2.mCallbackHelper.waitForCallback(1);
        Assert.assertEquals(AwMediaCaptureState.NONE, listener1.getEvent(1));
        Assert.assertEquals(AwMediaCaptureState.NONE, listener2.getEvent(1));
    }
}
