// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {AiFeedbackState, AiNegativeFeedbackReason, ReadAnythingAiPlaybackFeedbackDialogOutcome} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import type {AiPlaybackController, AiPlaybackListener} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';

import {setupTestEnvironment} from './common.js';
import type {TestAudioBrowserProxy} from './test_audio_browser_proxy.js';
import type {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';

suite('AiPlaybackController', () => {
  let controller: AiPlaybackController;
  let audioBrowserProxy: TestAudioBrowserProxy;
  let metrics: TestMetricsBrowserProxy;
  let stateChangeCount: number;
  let listener: AiPlaybackListener;

  function initController(experimentalPlaybackUiEnabled: boolean) {
    const result = setupTestEnvironment({experimentalPlaybackUiEnabled});
    audioBrowserProxy = result.audioBrowserProxy;
    metrics = result.metrics;
    controller = result.aiPlaybackController;
    stateChangeCount = 0;
    listener = {
      onAiPlaybackStateChange() {
        stateChangeCount++;
      },
    };
    controller.addListener(listener);
  }

  test('ignores toggle when feature flag is disabled', () => {
    initController(/*experimentalPlaybackUiEnabled=*/ false);
    assertFalse(controller.isEnabled());

    controller.toggle(/*hasContent=*/ true);

    assertFalse(controller.isActive());
    assertEquals(0, stateChangeCount);
    assertEquals(0, audioBrowserProxy.getCallCount('onAiPlaybackStateChanged'));
  });

  test('ignores toggle when there is no content', () => {
    initController(/*experimentalPlaybackUiEnabled=*/ true);
    assertTrue(controller.isEnabled());

    controller.toggle(/*hasContent=*/ false);

    assertFalse(controller.isActive());
    assertEquals(0, stateChangeCount);
    assertEquals(0, audioBrowserProxy.getCallCount('onAiPlaybackStateChanged'));
  });

  test('toggles active state and notifies browser and listeners', async () => {
    initController(/*experimentalPlaybackUiEnabled=*/ true);

    controller.toggle(/*hasContent=*/ true);
    assertTrue(controller.isActive());
    assertEquals(1, stateChangeCount);
    assertTrue(await audioBrowserProxy.whenCalled('onAiPlaybackStateChanged'));

    audioBrowserProxy.resetResolver('onAiPlaybackStateChanged');
    controller.toggle(/*hasContent=*/ true);
    assertFalse(controller.isActive());
    assertEquals(2, stateChangeCount);
    assertFalse(await audioBrowserProxy.whenCalled('onAiPlaybackStateChanged'));
  });

  test('reset deactivates and avoids duplicate notifications', async () => {
    initController(/*experimentalPlaybackUiEnabled=*/ true);

    controller.reset();
    assertEquals(0, stateChangeCount);
    assertEquals(0, audioBrowserProxy.getCallCount('onAiPlaybackStateChanged'));

    controller.toggle(/*hasContent=*/ true);
    audioBrowserProxy.resetResolver('onAiPlaybackStateChanged');
    stateChangeCount = 0;

    controller.reset();
    assertFalse(controller.isActive());
    assertEquals(1, stateChangeCount);
    assertFalse(await audioBrowserProxy.whenCalled('onAiPlaybackStateChanged'));

    audioBrowserProxy.resetResolver('onAiPlaybackStateChanged');
    controller.reset();
    assertEquals(1, stateChangeCount);
    assertEquals(0, audioBrowserProxy.getCallCount('onAiPlaybackStateChanged'));
  });

  test('removeListener stops notifications and duplicate adds dedupe', () => {
    initController(/*experimentalPlaybackUiEnabled=*/ true);
    controller.addListener(listener);

    controller.toggle(/*hasContent=*/ true);
    assertTrue(controller.isActive());
    assertEquals(1, stateChangeCount);

    controller.removeListener(listener);
    controller.toggle(/*hasContent=*/ false);
    assertFalse(controller.isActive());
    assertEquals(1, stateChangeCount);
  });

  test('submits positive feedback once and ignores repeat calls', async () => {
    initController(/*experimentalPlaybackUiEnabled=*/ true);
    controller.toggle(/*hasContent=*/ true);
    stateChangeCount = 0;

    controller.submitPositiveFeedback();
    assertEquals(AiFeedbackState.THUMBS_UP, controller.getFeedbackState());
    assertEquals(1, stateChangeCount);
    assertDeepEquals(
        [true, [], ''],
        await audioBrowserProxy.whenCalled('sendAiPlaybackFeedback'));

    audioBrowserProxy.resetResolver('sendAiPlaybackFeedback');
    controller.submitPositiveFeedback();
    assertEquals(1, stateChangeCount);
    assertEquals(0, audioBrowserProxy.getCallCount('sendAiPlaybackFeedback'));
  });

  test('ignores feedback actions when inactive', () => {
    initController(/*experimentalPlaybackUiEnabled=*/ false);
    controller.submitPositiveFeedback();
    controller.openFeedbackDialog();
    assertEquals(AiFeedbackState.NONE, controller.getFeedbackState());
    assertFalse(controller.isFeedbackDialogOpen());
    assertEquals(0, stateChangeCount);
    assertEquals(0, audioBrowserProxy.getCallCount('sendAiPlaybackFeedback'));

    initController(/*experimentalPlaybackUiEnabled=*/ true);
    controller.submitPositiveFeedback();
    controller.openFeedbackDialog();
    assertEquals(AiFeedbackState.NONE, controller.getFeedbackState());
    assertFalse(controller.isFeedbackDialogOpen());
    assertEquals(0, stateChangeCount);
    assertEquals(0, audioBrowserProxy.getCallCount('sendAiPlaybackFeedback'));
  });

  test('toggle and reset clear feedback state and open dialog', () => {
    initController(/*experimentalPlaybackUiEnabled=*/ true);
    controller.toggle(/*hasContent=*/ true);
    controller.submitPositiveFeedback();
    controller.openFeedbackDialog();
    assertTrue(controller.isFeedbackDialogOpen());
    controller.toggle(/*hasContent=*/ true);
    assertEquals(AiFeedbackState.NONE, controller.getFeedbackState());
    assertFalse(controller.isFeedbackDialogOpen());

    controller.toggle(/*hasContent=*/ true);
    controller.submitPositiveFeedback();
    controller.openFeedbackDialog();
    assertTrue(controller.isFeedbackDialogOpen());
    controller.reset();
    assertEquals(AiFeedbackState.NONE, controller.getFeedbackState());
    assertFalse(controller.isFeedbackDialogOpen());
    assertEquals(0, metrics.getCallCount('recordAiFeedbackDialogOutcome'));
  });

  test('opens dialog, submits negative feedback, and closes', async () => {
    initController(/*experimentalPlaybackUiEnabled=*/ true);
    controller.toggle(/*hasContent=*/ true);
    stateChangeCount = 0;

    // Closing or submitting while closed is a no-op.
    controller.closeFeedbackDialog(/*isUserInitiated=*/ false);
    controller.submitNegativeFeedback([AiNegativeFeedbackReason.BAD_VOICE], '');
    assertEquals(0, stateChangeCount);
    assertEquals(0, audioBrowserProxy.getCallCount('sendAiPlaybackFeedback'));

    controller.openFeedbackDialog();
    assertTrue(controller.isFeedbackDialogOpen());

    // Thumbs up and empty negative payloads are ignored while open.
    controller.submitPositiveFeedback();
    controller.submitNegativeFeedback([], '   ');
    assertEquals(AiFeedbackState.NONE, controller.getFeedbackState());
    assertEquals(0, audioBrowserProxy.getCallCount('sendAiPlaybackFeedback'));
    assertEquals(0, metrics.getCallCount('recordAiFeedbackDialogOutcome'));

    controller.submitNegativeFeedback(
        [AiNegativeFeedbackReason.BAD_VOICE], 'Needs clearer pacing');
    assertFalse(controller.isFeedbackDialogOpen());
    assertEquals(AiFeedbackState.THUMBS_DOWN, controller.getFeedbackState());
    assertDeepEquals(
        [false, [AiNegativeFeedbackReason.BAD_VOICE], 'Needs clearer pacing'],
        await audioBrowserProxy.whenCalled('sendAiPlaybackFeedback'));
    assertEquals(
        ReadAnythingAiPlaybackFeedbackDialogOutcome.SUBMITTED,
        await metrics.whenCalled('recordAiFeedbackDialogOutcome'));

    // Duplicate submit after submit is ignored.
    controller.submitNegativeFeedback(
        [AiNegativeFeedbackReason.NOT_ENGAGING], 'duplicate');
    assertEquals(1, audioBrowserProxy.getCallCount('sendAiPlaybackFeedback'));
    assertEquals(1, metrics.getCallCount('recordAiFeedbackDialogOutcome'));

    // Late close after submit does not log a cancellation.
    controller.closeFeedbackDialog(/*isUserInitiated=*/ true);
    assertEquals(1, metrics.getCallCount('recordAiFeedbackDialogOutcome'));

    // Reopening and submitting otherText without checkbox reasons succeeds.
    audioBrowserProxy.resetResolver('sendAiPlaybackFeedback');
    controller.openFeedbackDialog();
    assertTrue(controller.isFeedbackDialogOpen());
    controller.submitNegativeFeedback([], 'Voice cracked');
    assertFalse(controller.isFeedbackDialogOpen());
    assertEquals(AiFeedbackState.THUMBS_DOWN, controller.getFeedbackState());
    assertDeepEquals(
        [false, [], 'Voice cracked'],
        await audioBrowserProxy.whenCalled('sendAiPlaybackFeedback'));
    assertEquals(2, metrics.getCallCount('recordAiFeedbackDialogOutcome'));

    // Reopening and closing without submitting preserves feedback state.
    controller.openFeedbackDialog();
    assertTrue(controller.isFeedbackDialogOpen());
    controller.closeFeedbackDialog(/*isUserInitiated=*/ false);
    assertFalse(controller.isFeedbackDialogOpen());
    assertEquals(AiFeedbackState.THUMBS_DOWN, controller.getFeedbackState());
    assertEquals(2, metrics.getCallCount('recordAiFeedbackDialogOutcome'));
  });

  test('logs cancelled only on user close of unsubmitted dialog', async () => {
    initController(/*experimentalPlaybackUiEnabled=*/ true);
    controller.toggle(/*hasContent=*/ true);

    controller.openFeedbackDialog();
    controller.closeFeedbackDialog(/*isUserInitiated=*/ false);
    assertFalse(controller.isFeedbackDialogOpen());
    assertEquals(0, metrics.getCallCount('recordAiFeedbackDialogOutcome'));

    controller.openFeedbackDialog();
    controller.closeFeedbackDialog(/*isUserInitiated=*/ true);
    assertEquals(
        ReadAnythingAiPlaybackFeedbackDialogOutcome.CANCELLED,
        await metrics.whenCalled('recordAiFeedbackDialogOutcome'));
    controller.closeFeedbackDialog(/*isUserInitiated=*/ true);
    assertEquals(1, metrics.getCallCount('recordAiFeedbackDialogOutcome'));
  });
});
