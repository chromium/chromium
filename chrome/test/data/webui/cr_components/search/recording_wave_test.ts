// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_components/search/recording_wave.js';

import {AudioProcessor} from 'chrome://resources/cr_components/search/audio_processor.service.js';
import {MAX_BAR_BOUND_HEIGHT} from 'chrome://resources/cr_components/search/recording_wave.js';
import type {Bar, RecordingWaveElement} from 'chrome://resources/cr_components/search/recording_wave.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

type MockRecordingWaveElement = Omit<
    RecordingWaveElement,
    'animationFrameId_'|'barsData_'|'maxBars_'|'animationLoop_'>&{
  animationFrameId_: number | null,
  barsData_: Bar[],
  maxBars_: number,
  animationLoop_: (timestamp?: number) => void,
};

suite('RecordingWaveElementTest', () => {
  let recordingWaveElement: MockRecordingWaveElement;
  let originalMatchMedia: typeof window.matchMedia;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const initialElement: RecordingWaveElement =
        document.createElement('recording-wave');
    recordingWaveElement =
        initialElement as unknown as MockRecordingWaveElement;
    recordingWaveElement.style.display = 'block';
    recordingWaveElement.style.width = '1500px';
    document.body.appendChild(recordingWaveElement);
    await microtasksFinished();

    originalMatchMedia = window.matchMedia;
  });

  teardown(() => {
    recordingWaveElement.remove();
    window.matchMedia = originalMatchMedia;
  });

  function setPrefersColorSchemeDark(isDark: boolean) {
    window.matchMedia = (query: string) => {
      return {
        matches: query.includes('dark') && isDark,
        media: query,
        onchange: null,
        addListener: () => {},
        removeListener: () => {},
        addEventListener: () => {},
        removeEventListener: () => {},
        dispatchEvent: () => false,
      } as unknown as MediaQueryList;
    };
  }

  test('initial properties and tag name', () => {
    assertEquals('RECORDING-WAVE', recordingWaveElement.tagName);
    assertFalse(recordingWaveElement.isListening);
    assertTrue(recordingWaveElement.darkThemeColorsEnabled);
    assertEquals(
        'clip', window.getComputedStyle(recordingWaveElement).overflowX);
    assertEquals(
        'visible', window.getComputedStyle(recordingWaveElement).overflowY);
    assertEquals(
        'none', window.getComputedStyle(recordingWaveElement).scrollbarWidth);
  });

  test('isListening toggles internal state and AudioProcessor', async () => {
    let startCalled = false;
    let stopCalled = false;
    const origStart = AudioProcessor.startMonitoringLevels;
    const origStop = AudioProcessor.stopListening;

    AudioProcessor.startMonitoringLevels = () => {
      startCalled = true;
      return Promise.resolve(true);
    };
    AudioProcessor.stopListening = () => {
      stopCalled = true;
      return Promise.resolve();
    };

    try {
      recordingWaveElement.isListening = true;
      await recordingWaveElement.updateComplete;
      await microtasksFinished();

      assertTrue(startCalled);
      assertTrue(recordingWaveElement.animationFrameId_ !== null);
      const pills =
          recordingWaveElement.$.barsContainer.querySelectorAll('.bar-pill');
      assertTrue(pills.length > 0);

      recordingWaveElement.isListening = false;
      await recordingWaveElement.updateComplete;
      await microtasksFinished();

      assertTrue(stopCalled);
      assertEquals(null, recordingWaveElement.animationFrameId_);
      assertEquals(0, recordingWaveElement.$.barsContainer.children.length);
    } finally {
      AudioProcessor.startMonitoringLevels = origStart;
      AudioProcessor.stopListening = origStop;
    }
  });

  test(
      'dark theme colors are shown if prefers-color-scheme' +
          ' dark and darkThemeColorsEnabled is true',
      async () => {
        setPrefersColorSchemeDark(true);
        recordingWaveElement.darkThemeColorsEnabled = true;
        recordingWaveElement.isListening = true;
        await recordingWaveElement.updateComplete;
        await microtasksFinished();

        // Spawn all bars to set their colors.
        const barsData = recordingWaveElement.barsData_;
        barsData.forEach((bar: Bar) => {
          bar.isUnspawned = false;
        });

        // Wait for animation frame to apply styles.
        await new Promise(resolve => requestAnimationFrame(resolve));

        const pills =
            recordingWaveElement.$.barsContainer.querySelectorAll('.bar-pill');
        assertEquals(100, pills.length);
        const lastPill = pills[99] as HTMLElement;

        // Dark stop for ratio 1.0 is rgb(55, 70, 109).
        assertEquals(
            'rgb(55, 70, 109)',
            lastPill.style.getPropertyValue('--javascript-bar-color'));

        // Verify that the CSS variable is set to the dark theme color.
        const computedStyle = getComputedStyle(recordingWaveElement);
        assertEquals(
            '#37466d',
            computedStyle.getPropertyValue('--color-recording-wave').trim());
      });

  test(
      'dark theme colors are not shown if darkThemeColorsEnabled is false',
      async () => {
        setPrefersColorSchemeDark(true);
        recordingWaveElement.darkThemeColorsEnabled = false;
        recordingWaveElement.isListening = true;
        await recordingWaveElement.updateComplete;
        await microtasksFinished();

        // Spawn all bars to set their colors.
        const barsData = recordingWaveElement.barsData_;
        barsData.forEach((bar: Bar) => {
          bar.isUnspawned = false;
        });

        // Wait for animation frame to apply styles.
        await new Promise(resolve => requestAnimationFrame(resolve));

        const pills2 =
            recordingWaveElement.$.barsContainer.querySelectorAll('.bar-pill');
        assertEquals(100, pills2.length);
        const lastPill2 = pills2[99] as HTMLElement;

        // Light stop for ratio 1.0 is rgb(236, 240, 255).
        assertEquals(
            'rgb(236, 240, 255)',
            lastPill2.style.getPropertyValue('--javascript-bar-color'));

        // Verify that the CSS variable is NOT set to dark color.
        const computedStyle = getComputedStyle(recordingWaveElement);
        assertEquals(
            '#c9d2ff',
            computedStyle.getPropertyValue('--color-recording-wave').trim());
      });

  test('minimum to maximum height scaling logic', async () => {
    const originalGetVolume = AudioProcessor.getVolume;
    let mockVolume = 0;
    AudioProcessor.getVolume = () => mockVolume;

    try {
      recordingWaveElement.isListening = true;
      await recordingWaveElement.updateComplete;
      await microtasksFinished();

      const barsData = recordingWaveElement.barsData_;

      const testVolumeMapping = (volume: number, expectedHeightPx: number) => {
        mockVolume = volume;
        // ACTIVATION_DELAY_INDEX is 6.
        barsData[6]!.isUnspawned = true;

        // Manually trigger animation loop frame logic.
        recordingWaveElement.animationLoop_(performance.now());

        assertEquals(expectedHeightPx, barsData[6]!.targetHeightPx);
      };

      testVolumeMapping(0, 8);     // MINIMUM_BAR_HEIGHT
      testVolumeMapping(1, 36);    // MAX_BAR_HEIGHT
      testVolumeMapping(0.5, 22);  // Mid-point
    } finally {
      AudioProcessor.getVolume = originalGetVolume;
    }
  });

  test('small noise under 0.02 volume threshold is hidden', async () => {
    const originalGetVolume = AudioProcessor.getVolume;
    AudioProcessor.getVolume = () => 0.015;  // Under 0.02 threshold

    try {
      recordingWaveElement.isListening = true;
      await recordingWaveElement.updateComplete;
      await microtasksFinished();

      const barsData = recordingWaveElement.barsData_;
      barsData[6]!.isUnspawned = true;

      recordingWaveElement.animationLoop_(performance.now());

      assertEquals(0, barsData[6]!.level);
      assertEquals(8, barsData[6]!.targetHeightPx);
    } finally {
      AudioProcessor.getVolume = originalGetVolume;
    }
  });

  test('resize observer updates maxBars_', async () => {
    // 300px width should yield 300 / 15 = 20 bars.
    recordingWaveElement.style.width = '300px';
    await new Promise(
        resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    await microtasksFinished();
    assertEquals(20, recordingWaveElement.maxBars_);

    // 150px width should yield 150 / 15 = 10 bars.
    recordingWaveElement.style.width = '150px';
    await new Promise(
        resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    await microtasksFinished();
    assertEquals(10, recordingWaveElement.maxBars_);
  });

  test('animation loop shrinks or grows bars dynamically', async () => {
    recordingWaveElement.style.width = '300px';
    await new Promise(
        resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    await microtasksFinished();

    recordingWaveElement.isListening = true;
    await recordingWaveElement.updateComplete;
    await microtasksFinished();

    let pills =
        recordingWaveElement.$.barsContainer.querySelectorAll('.bar-pill');
    assertEquals(20, pills.length);
    assertEquals(20, recordingWaveElement.barsData_.length);

    // Shrink width to 150px (10 bars).
    recordingWaveElement.style.width = '150px';
    await new Promise(
        resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    await microtasksFinished();
    recordingWaveElement.animationLoop_();

    pills = recordingWaveElement.$.barsContainer.querySelectorAll('.bar-pill');
    assertEquals(10, pills.length);
    assertEquals(10, recordingWaveElement.barsData_.length);

    // Grow width back to 300px (20 bars).
    recordingWaveElement.style.width = '300px';
    await new Promise(
        resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    await microtasksFinished();
    recordingWaveElement.animationLoop_();

    pills = recordingWaveElement.$.barsContainer.querySelectorAll('.bar-pill');
    assertEquals(20, pills.length);
    assertEquals(20, recordingWaveElement.barsData_.length);
  });

  test('disconnected callback cleans up resources', async () => {
    let stopCalled = false;
    const origStop = AudioProcessor.stopListening;
    AudioProcessor.stopListening = () => {
      stopCalled = true;
      return Promise.resolve();
    };

    try {
      recordingWaveElement.isListening = true;
      await recordingWaveElement.updateComplete;
      await microtasksFinished();

      assertTrue(recordingWaveElement.animationFrameId_ !== null);

      recordingWaveElement.remove();
      await microtasksFinished();

      assertTrue(stopCalled);
      assertEquals(null, recordingWaveElement.animationFrameId_);
    } finally {
      AudioProcessor.stopListening = origStop;
    }
  });

  test(
      'AudioProcessor simulation mode returns simulated volume from transcript',
      async () => {
        const origPerformanceNow = performance.now.bind(performance);
        const originalRandom = Math.random;
        let mockNowMs = 1000;
        performance.now = () => mockNowMs;
        Math.random = () => 0;
        AudioProcessor.setSimulate(true);
        try {
          assertEquals(
              0, AudioProcessor.getVolume(),
              'Volume should be 0 before startMonitoringLevels()');

          const started = await AudioProcessor.startMonitoringLevels();
          assertTrue(started);

          // Simulate receiving speech mid-interval, then sample at the 120ms
          // `<recording-wave>` bar spawn interval.
          mockNowMs += 50;
          AudioProcessor.updateReceivedSpeech(true);
          mockNowMs += 70;
          const volAfterSpeech = AudioProcessor.getVolume();
          assertTrue(
              volAfterSpeech >= 0.5,
              `Expected responsive speech spike >= 0.5, got ${volAfterSpeech}`);

          // Advance until the initial speech bump finishes, then verify a
          // single-syllable first word still produces visible bumps.
          mockNowMs += 1500;
          AudioProcessor.getVolume();
          AudioProcessor.updateTranscript('hi');
          const immediateSingleWordVol = AudioProcessor.getVolume();
          assertTrue(
              immediateSingleWordVol >= 0.4,
              'Expected immediate single-word spike >= 0.4, got ' +
                  `${immediateSingleWordVol}`);
          mockNowMs += 120;
          const peakSingleWordVol = AudioProcessor.getVolume();
          assertTrue(
              peakSingleWordVol >= 0.4,
              'Expected single-word bump volume >= 0.4 at next bar tick, got ' +
                  `${peakSingleWordVol}`);

          // Advance past the first word and verify streaming partial growth of
          // the same word ('art' -> 'artificial') triggers additional bumps.
          mockNowMs += 1500;
          AudioProcessor.getVolume();
          AudioProcessor.updateTranscript('art');
          mockNowMs += 1200;
          AudioProcessor.getVolume();
          AudioProcessor.updateTranscript('artificial');
          mockNowMs += 120;
          const streamingWordVol = AudioProcessor.getVolume();
          assertTrue(
              streamingWordVol >= 0.4,
              'Expected streaming syllable growth volume >= 0.4, got ' +
                  `${streamingWordVol}`);

          // Multi-word transcript updates continue driving simulated speech.
          AudioProcessor.updateTranscript('artificial intelligence world');
          mockNowMs += 120;
          const volAfterPhrase = AudioProcessor.getVolume();
          assertTrue(
              volAfterPhrase >= 0.4,
              `Expected phrase volume >= 0.4, got ${volAfterPhrase}`);

          // Ensure `stopListening()` cleans up and resets volume back to 0.
          await AudioProcessor.stopListening();
          assertEquals(
              0, AudioProcessor.getVolume(),
              'Volume must reset to exactly 0 after stopListening()');
        } finally {
          performance.now = origPerformanceNow;
          Math.random = originalRandom;
          AudioProcessor.setSimulate(false);
        }
      });

  test(
      'batched isListening, receivedSpeech, and transcript apply in order',
      async () => {
        const origPerformanceNow = performance.now.bind(performance);
        const mockAnimationLoopLength = 1000;
        performance.now = () => mockAnimationLoopLength;
        AudioProcessor.setSimulate(true);
        try {
          recordingWaveElement.isListening = true;
          recordingWaveElement.receivedSpeech = true;
          recordingWaveElement.transcript = 'hello world';
          await recordingWaveElement.updateComplete;

          // Cancel the background rAF loop before yielding so slow debug bots
          // cannot consume pendingSpikeAmplitude before the explicit frame
          // step.
          if (recordingWaveElement.animationFrameId_ !== null) {
            cancelAnimationFrame(recordingWaveElement.animationFrameId_);
            recordingWaveElement.animationFrameId_ = null;
          }
          await microtasksFinished();

          const barsData = recordingWaveElement.barsData_;
          barsData[6]!.isUnspawned = true;
          recordingWaveElement.animationLoop_(mockAnimationLoopLength);
          assertTrue(
              barsData[6]!.targetHeightPx >= 20,
              'Expected active bar height >= 20px, got ' +
                  `${barsData[6]!.targetHeightPx}px`);
        } finally {
          performance.now = origPerformanceNow;
          await AudioProcessor.stopListening();
          AudioProcessor.setSimulate(false);
        }
      });

  test(
      'live external audio levels drive bars immediately and suppress ' +
          'delayed simulated bumps',
      async () => {
        const origPerformanceNow = performance.now.bind(performance);
        let mockNowMs = 1000;
        performance.now = () => mockNowMs;
        AudioProcessor.setSimulate(true);
        try {
          recordingWaveElement.isListening = true;
          await recordingWaveElement.updateComplete;
          if (recordingWaveElement.animationFrameId_ !== null) {
            cancelAnimationFrame(recordingWaveElement.animationFrameId_);
            recordingWaveElement.animationFrameId_ = null;
          }
          await microtasksFinished();

          // Live external level drives the bar height immediately before any
          // speechstart or transcript events arrive.
          AudioProcessor.updateExternalLevel(0.75);
          const barsData = recordingWaveElement.barsData_;
          barsData[6]!.isUnspawned = true;
          recordingWaveElement.animationLoop_(mockNowMs);
          assertTrue(Math.abs(barsData[6]!.targetHeightPx - 21.65) < 0.01);

          // Returning to silence allows amplitude to decay back down, and late
          // speechstart / transcript callbacks do not inject delayed spikes.
          AudioProcessor.updateExternalLevel(0);
          mockNowMs += 2000;
          AudioProcessor.getVolume();
          AudioProcessor.updateReceivedSpeech(true);
          AudioProcessor.updateTranscript('delayed transcript words');
          const volAfterSilence = AudioProcessor.getVolume();
          assertEquals(
              0, volAfterSilence,
              'Expected silence to decay to 0 without simulated ambient ' +
                  'motion');
        } finally {
          performance.now = origPerformanceNow;
          await AudioProcessor.stopListening();
          AudioProcessor.setSimulate(false);
        }
      });

  test(
      'wave is vertically centered with overflow-x clip and overflow-y visible',
      () => {
        const computed = window.getComputedStyle(recordingWaveElement);
        assertEquals('center', computed.alignItems);
        assertEquals('clip', computed.overflowX);
        assertEquals('visible', computed.overflowY);
      });

  test(
      'bar height with spring overshoot never exceeds 40px when loud',
      async () => {
        const originalGetVolume = AudioProcessor.getVolume;
        AudioProcessor.getVolume = () => 1.0;  // Max volume

        try {
          recordingWaveElement.isListening = true;
          await recordingWaveElement.updateComplete;
          await microtasksFinished();

          const barsData = recordingWaveElement.barsData_;
          // Trigger spawn at ACTIVATION_DELAY_INDEX (6).
          barsData[6]!.isUnspawned = true;
          recordingWaveElement.animationLoop_(performance.now());
          assertEquals(36, barsData[6]!.targetHeightPx);

          // Simulate spring overshoot peak (currentScaleY = 1.372).
          barsData[6]!.isSpawning = true;
          barsData[6]!.currentScaleY = 1.372;
          barsData[6]!.currentScaleX = 1.0;

          recordingWaveElement.animationLoop_(performance.now());

          const pill =
              recordingWaveElement.$.barsContainer.children[6] as HTMLElement;
          const transform = pill.style.transform;
          const match = transform.match(/scaleY\(([\d.]+)\)/);
          assertTrue(!!match, 'scaleY should be present in transform');
          const scaleY = parseFloat(match?.[1] ?? '0');
          assertTrue(scaleY > 0, 'scaleY should be greater than 0');
          const renderedHeight = barsData[6]!.targetHeightPx * scaleY;
          assertTrue(
              renderedHeight <= MAX_BAR_BOUND_HEIGHT + 0.01,
              `Rendered height ${renderedHeight} should not exceed ` +
                  `${MAX_BAR_BOUND_HEIGHT}px`);
        } finally {
          AudioProcessor.getVolume = originalGetVolume;
        }
      });
});
