// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {AiFeedbackState} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import type {AiPlaybackController, AiPlaybackListener} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';

import {setupTestEnvironment} from './common.js';
import type {TestAudioBrowserProxy} from './test_audio_browser_proxy.js';

suite('AiPlaybackController', () => {
  let controller: AiPlaybackController;
  let audioBrowserProxy: TestAudioBrowserProxy;
  let stateChangeCount: number;
  let listener: AiPlaybackListener;

  function initController(experimentalPlaybackUiEnabled: boolean) {
    const result = setupTestEnvironment({experimentalPlaybackUiEnabled});
    audioBrowserProxy = result.audioBrowserProxy;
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

  test('ignores positive feedback when inactive', () => {
    initController(/*experimentalPlaybackUiEnabled=*/ false);
    controller.submitPositiveFeedback();
    assertEquals(AiFeedbackState.NONE, controller.getFeedbackState());
    assertEquals(0, stateChangeCount);
    assertEquals(0, audioBrowserProxy.getCallCount('sendAiPlaybackFeedback'));

    initController(/*experimentalPlaybackUiEnabled=*/ true);
    controller.submitPositiveFeedback();
    assertEquals(AiFeedbackState.NONE, controller.getFeedbackState());
    assertEquals(0, stateChangeCount);
    assertEquals(0, audioBrowserProxy.getCallCount('sendAiPlaybackFeedback'));
  });

  test('toggle and reset clear feedback state', () => {
    initController(/*experimentalPlaybackUiEnabled=*/ true);
    controller.toggle(/*hasContent=*/ true);
    controller.submitPositiveFeedback();
    controller.toggle(/*hasContent=*/ true);
    assertEquals(AiFeedbackState.NONE, controller.getFeedbackState());

    controller.toggle(/*hasContent=*/ true);
    controller.submitPositiveFeedback();
    controller.reset();
    assertEquals(AiFeedbackState.NONE, controller.getFeedbackState());
  });
});
