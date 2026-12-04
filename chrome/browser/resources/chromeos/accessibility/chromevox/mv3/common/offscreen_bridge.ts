// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Provides an interface for communication with the offscreen
 * document.
 */

import {BridgeHelper} from '/common/bridge_helper.js';
import {TestImportManager} from '/common/testing/test_import_manager.js';

import {BridgeConstants} from './bridge_constants.js';
import type {EarconId} from './earcon_id.js';
import type {ClipboardData, StateWithMaxCellHeight} from './offscreen_bridge_constants.js';

const OffscreenTarget = BridgeConstants.Offscreen.TARGET;
const OffscreenAction = BridgeConstants.Offscreen.Action;

const OffscreenTestTarget = BridgeConstants.OffscreenTest.TARGET;
const OffscreenTestAction = BridgeConstants.OffscreenTest.Action;

// Timeouts for transferring Tenji DLC buffers and starting the worker in the
// offscreen document. TENJI_START_TIMEOUT_MS exceeds TenjiWorker's combined
// sandbox load and WASM init timeouts so specific sandbox errors propagate
// back over the MessagePort before this fallback fires.
const TENJI_READY_TIMEOUT_MS = 10000;
const TENJI_START_TIMEOUT_MS = 35000;

// Subset of ServiceWorkerGlobalScope/Clients APIs used to transfer large
// ArrayBuffers directly to the offscreen document via MessageChannel without
// hitting chrome.runtime.sendMessage's 64 MiB JSON serialization limit.
interface ServiceWorkerClient {
  readonly url: string;
  postMessage(message: unknown, transfer?: Transferable[]): void;
}

interface ServiceWorkerClients {
  matchAll(options?: {includeUncontrolled?: boolean, type?: string}):
      Promise<ServiceWorkerClient[]>;
}

export class OffscreenBridge {
  private static tenjiReadyTimeoutMs_ = TENJI_READY_TIMEOUT_MS;
  private static tenjiStartTimeoutMs_ = TENJI_START_TIMEOUT_MS;

  static chromeVoxReady(): Promise<void> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.CHROMEVOX_READY);
  }

  static earconCancelProgress(): Promise<void> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.EARCON_CANCEL_PROGRESS);
  }

  static earconCancelLoading(): Promise<void> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.EARCON_CANCEL_LOADING)
  }

  static earconResetPan(): Promise<void> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.EARCON_RESET_PAN);
  }

  static earconSetPositionForRect(
      rect: chrome.automation.Rect,
      container: chrome.automation.Rect): Promise<void> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.EARCON_SET_POSITION_FOR_RECT, rect,
        container);
  }

  static imageDataFromUrl(
      imageDataUrl: string,
      imageState: StateWithMaxCellHeight): Promise<string> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.IMAGE_DATA_FROM_URL, imageDataUrl,
        imageState);
  }

  static learnModeRegisterListeners(): Promise<void> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.LEARN_MODE_REGISTER_LISTENERS);
  }

  static learnModeRemoveListeners(): Promise<void> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.LEARN_MODE_REMOVE_LISTENERS);
  }

  static libLouisStartWorker(wasmPath: string): Promise<void> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.LIBLOUIS_START_WORKER, wasmPath);
  }

  static libLouisRPC(json: string): Promise<{message?: string}> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.LIBLOUIS_RPC, json);
  }

  static onClipboardDataChanged(forceRead: boolean): Promise<ClipboardData> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.ON_CLIPBOARD_DATA_CHANGED, forceRead);
  }

  static playEarcon(earconId: EarconId): Promise<void> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.PLAY_EARCON, earconId);
  }

  static shouldSetDefaultVoice(): Promise<boolean> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.SHOULD_SET_DEFAULT_VOICE);
  }

  static sreMove(keyCode: number): Promise<string> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.SRE_MOVE, keyCode);
  }

  static sreWalk(mathml: string): Promise<string> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.SRE_WALK, mathml);
  }

  static tenjiBackTranslate(tenjiString: string): Promise<string|null> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.TENJI_BACK_TRANSLATE, tenjiString);
  }

  static tenjiConvert(reading: string, maxCandidates: number):
      Promise<string[]> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.TENJI_CONVERT, reading, maxCandidates);
  }

  static async tenjiStartWorker(
      tenjiData: chrome.accessibilityPrivate.TenjiData): Promise<void> {
    const swClients =
        (self as unknown as {clients?: ServiceWorkerClients}).clients;
    if (!swClients) {
      throw new Error('Service worker clients API is unavailable.');
    }

    const offscreenContexts = await chrome.runtime.getContexts({
      contextTypes: [chrome.runtime.ContextType.OFFSCREEN_DOCUMENT],
      frameIds: [0],
    });
    const offscreenUrl = offscreenContexts[0]?.documentUrl;
    if (!offscreenUrl) {
      throw new Error('Offscreen document context not found.');
    }

    const clients = await swClients.matchAll({
      includeUncontrolled: true,
      type: 'window',
    });
    const offscreenClient = clients.find(client => client.url === offscreenUrl);
    if (!offscreenClient) {
      throw new Error('Offscreen document client not found.');
    }

    const channel = new MessageChannel();
    return new Promise<void>((resolve, reject) => {
      let timerId: ReturnType<typeof setTimeout>|undefined;
      const clearTimer = () => {
        if (timerId !== undefined) {
          clearTimeout(timerId);
          timerId = undefined;
        }
      };
      const cleanup = () => {
        clearTimer();
        channel.port1.onmessage = null;
        channel.port1.onmessageerror = null;
        channel.port1.close();
      };

      timerId = setTimeout(() => {
        cleanup();
        reject(
            new Error('Timed out waiting for offscreen document to be ready.'));
      }, OffscreenBridge.tenjiReadyTimeoutMs_);

      channel.port1.onmessage = (event: MessageEvent) => {
        const data = event.data;
        if (data?.type === 'ready') {
          clearTimer();
          timerId = setTimeout(() => {
            cleanup();
            reject(new Error(
                'Timed out waiting for Tenji worker initialization.'));
          }, OffscreenBridge.tenjiStartTimeoutMs_);
          try {
            channel.port1.postMessage(
                {type: 'start', tenjiData},
                [tenjiData.wrapperJs, tenjiData.wasm]);
          } catch (error) {
            cleanup();
            reject(error);
          }
          return;
        }

        cleanup();
        if (data?.ok) {
          resolve();
        } else {
          reject(new Error(data?.error ?? 'Failed to start Tenji worker.'));
        }
      };

      channel.port1.onmessageerror = () => {
        cleanup();
        reject(new Error('Failed to receive Tenji worker response.'));
      };

      try {
        offscreenClient.postMessage(
            {
              target: OffscreenTarget,
              action: OffscreenAction.TENJI_START_WORKER,
            },
            [channel.port2]);
      } catch (error) {
        cleanup();
        reject(error);
      }
    });
  }

  static tenjiTranslate(text: string): Promise<
      {value: string, textToBraille: number[], brailleToText: number[]}> {
    return BridgeHelper.sendMessage(
        OffscreenTarget, OffscreenAction.TENJI_TRANSLATE, text);
  }

  // For testing purposes only.

  static recordEarconsForTest(): Promise<void> {
    return BridgeHelper.sendMessage(
        OffscreenTestTarget, OffscreenTestAction.RECORD_EARCONS);
  }

  static reportEarconsForTest(): Promise<EarconId[]> {
    return BridgeHelper.sendMessage(
        OffscreenTestTarget, OffscreenTestAction.REPORT_EARCONS);
  }
}

TestImportManager.exportForTesting(OffscreenBridge);
