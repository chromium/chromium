// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {BridgeHelper} from '/common/bridge_helper.js';

import {BridgeConstants} from '../common/bridge_constants.js';

const TARGET = BridgeConstants.Offscreen.TARGET;
const Action = BridgeConstants.Offscreen.Action;
const SANDBOX_URL =
    '/chromevox/mv3/services/tenji/sandboxed_tenji_wrapper.html';
const PORT_START_TIMEOUT_MS = 10000;
const SANDBOX_READY_TIMEOUT_MS = 10000;
const SANDBOX_INIT_TIMEOUT_MS = 20000;

export class TenjiWorker {
  static instance?: TenjiWorker;
  private sandbox_: HTMLIFrameElement|null = null;
  private workerStarted_ = false;
  private workerStartPromise_: Promise<void>|null = null;
  private sandboxReadyResolver_?: () => void;
  private sandboxReadyRejector_?: (reason?: unknown) => void;
  private startWorkerResolver_?: () => void;
  private startWorkerRejector_?: (reason?: unknown) => void;
  private translateResolver_?: (value: {
    value: string,
    textToBraille: number[],
    brailleToText: number[]
  }) => void;
  private translateRejector_?: (reason?: unknown) => void;
  private backTranslateResolver_?: (value: string|null) => void;
  private backTranslateRejector_?: (reason?: unknown) => void;
  private convertResolver_?: (value: string[]) => void;
  private convertRejector_?: (reason?: unknown) => void;

  constructor() {
    BridgeHelper.registerHandler(
        TARGET, Action.TENJI_TRANSLATE,
        (text: string) => this.translate_(text));
    BridgeHelper.registerHandler(
        TARGET, Action.TENJI_BACK_TRANSLATE,
        (tenjiString: string) => this.backTranslate_(tenjiString));
    BridgeHelper.registerHandler(
        TARGET, Action.TENJI_CONVERT,
        (reading: string, maxCandidates: number) =>
            this.convert_(reading, maxCandidates));
    if (navigator.serviceWorker) {
      navigator.serviceWorker.addEventListener(
          'message',
          (event: MessageEvent) => this.onServiceWorkerMessage_(event));
      navigator.serviceWorker.startMessages();
    }
    window.addEventListener(
        'message', (event) => this.onSandboxResponse_(event));
  }

  static init(): void {
    if (TenjiWorker.instance) {
      throw 'Error: trying to create two instances of singleton ' +
          'TenjiWorker.';
    }
    TenjiWorker.instance = new TenjiWorker();
  }

  private initializeSandbox_(): void {
    this.sandbox_ =
        document.getElementById('sandboxed-tenji-wrapper') as HTMLIFrameElement;
  }

  private onServiceWorkerMessage_(event: MessageEvent): void {
    if (event.data?.target !== TARGET ||
        event.data?.action !== Action.TENJI_START_WORKER) {
      return;
    }

    const port = event.ports[0];
    if (!port) {
      console.error('Missing MessagePort in tenjiStartWorker message.');
      return;
    }

    if (this.workerStarted_) {
      port.postMessage({ok: true});
      port.close();
      return;
    }

    let startTimerId: ReturnType<typeof setTimeout>|undefined;
    const clearPortHandlers = () => {
      if (startTimerId !== undefined) {
        clearTimeout(startTimerId);
        startTimerId = undefined;
      }
      port.onmessage = null;
      port.onmessageerror = null;
    };

    startTimerId = setTimeout(() => {
      clearPortHandlers();
      port.close();
    }, PORT_START_TIMEOUT_MS);

    port.onmessage = async (portEvent: MessageEvent) => {
      clearPortHandlers();
      try {
        const tenjiData =
            portEvent.data?.tenjiData as chrome.accessibilityPrivate.TenjiData |
            undefined;
        if (!tenjiData || !tenjiData.wrapperJs || !tenjiData.wasm) {
          throw new Error('Missing Tenji data.');
        }
        await this.startWorker_(tenjiData);
        port.postMessage({ok: true});
      } catch (error) {
        const message = error instanceof Error ? error.message : String(error);
        port.postMessage({ok: false, error: message});
      } finally {
        port.close();
      }
    };
    port.onmessageerror = () => {
      clearPortHandlers();
      port.postMessage({ok: false, error: 'Failed to deserialize Tenji data.'});
      port.close();
    };
    port.postMessage({type: 'ready'});
  }

  private async startWorker_(data: chrome.accessibilityPrivate.TenjiData):
      Promise<void> {
    if (this.workerStarted_) {
      return;
    }

    if (this.workerStartPromise_) {
      return this.workerStartPromise_;
    }

    this.workerStartPromise_ = this.doStartWorker_(data);
    try {
      await this.workerStartPromise_;
    } catch (error) {
      this.workerStartPromise_ = null;
      throw error;
    }
  }

  private loadSandbox_(): Promise<void> {
    if (!this.sandbox_) {
      this.initializeSandbox_();
    }

    let sandbox = this.sandbox_!;
    if (sandbox.hasAttribute('src')) {
      // Replace the iframe on retry so any partially initialized sandbox state
      // is discarded and a fresh navigation emits a new 'ready' message.
      const freshSandbox = document.createElement('iframe');
      freshSandbox.id = sandbox.id;
      freshSandbox.style.display = 'none';
      sandbox.replaceWith(freshSandbox);
      this.sandbox_ = freshSandbox;
      sandbox = freshSandbox;
    }

    if (this.sandboxReadyRejector_) {
      this.sandboxReadyRejector_(
          new Error('Sandbox load interrupted by a new startWorker request.'));
    }

    return new Promise<void>((resolve, reject) => {
      let timerId: ReturnType<typeof setTimeout>|undefined;
      const cleanup = () => {
        if (timerId !== undefined) {
          clearTimeout(timerId);
          timerId = undefined;
        }
        sandbox.removeEventListener('error', onError);
        this.sandboxReadyResolver_ = undefined;
        this.sandboxReadyRejector_ = undefined;
      };
      const onError = () => {
        cleanup();
        reject(new Error('Failed to load sandboxed Tenji wrapper.'));
      };
      timerId = setTimeout(() => {
        cleanup();
        reject(new Error('Timed out waiting for sandboxed Tenji wrapper.'));
      }, SANDBOX_READY_TIMEOUT_MS);
      this.sandboxReadyResolver_ = () => {
        cleanup();
        resolve();
      };
      this.sandboxReadyRejector_ = (reason?: unknown) => {
        cleanup();
        reject(reason);
      };
      sandbox.addEventListener('error', onError);
      sandbox.src = SANDBOX_URL;
    });
  }

  private async doStartWorker_(
      tenjiData: chrome.accessibilityPrivate.TenjiData): Promise<void> {
    if (this.startWorkerRejector_) {
      this.startWorkerRejector_(
          new Error('startWorker request already pending.'));
    }

    await this.loadSandbox_();

    const resultPromise = new Promise<void>((resolve, reject) => {
      let timerId: ReturnType<typeof setTimeout>|undefined;
      const cleanup = () => {
        if (timerId !== undefined) {
          clearTimeout(timerId);
          timerId = undefined;
        }
        this.startWorkerResolver_ = undefined;
        this.startWorkerRejector_ = undefined;
      };
      timerId = setTimeout(() => {
        cleanup();
        this.workerStarted_ = false;
        reject(new Error('Timed out initializing Tenji worker.'));
      }, SANDBOX_INIT_TIMEOUT_MS);
      this.startWorkerResolver_ = () => {
        cleanup();
        resolve();
      };
      this.startWorkerRejector_ = (reason?: unknown) => {
        cleanup();
        reject(reason);
      };
    });
    this.sandbox_!.contentWindow!.postMessage(
        {type: 'init', tenjiData}, '*', [tenjiData.wrapperJs, tenjiData.wasm]);
    return resultPromise;
  }

  private async backTranslate_(tenjiString: string): Promise<string|null> {
    if (!this.sandbox_) {
      this.initializeSandbox_();
    }

    if (this.backTranslateRejector_) {
      this.backTranslateRejector_(
          'Error: backTranslate request already pending.');
      this.backTranslateResolver_ = undefined;
      this.backTranslateRejector_ = undefined;
    }

    const resultPromise = new Promise<string|null>((resolve, reject) => {
      this.backTranslateResolver_ = resolve;
      this.backTranslateRejector_ = reject;
    });
    this.sandbox_!.contentWindow!.postMessage(
        {type: 'backTranslate', tenjiString}, '*');
    return resultPromise;
  }

  private async convert_(reading: string, maxCandidates: number):
      Promise<string[]> {
    if (!this.sandbox_) {
      this.initializeSandbox_();
    }

    if (this.convertRejector_) {
      this.convertRejector_('Error: convert request already pending.');
      this.convertResolver_ = undefined;
      this.convertRejector_ = undefined;
    }

    const resultPromise = new Promise<string[]>((resolve, reject) => {
      this.convertResolver_ = resolve;
      this.convertRejector_ = reject;
    });
    this.sandbox_!.contentWindow!.postMessage(
        {type: 'convert', reading, maxCandidates}, '*');
    return resultPromise;
  }

  private async translate_(text: string): Promise<
      {value: string, textToBraille: number[], brailleToText: number[]}> {
    if (!this.sandbox_) {
      this.initializeSandbox_();
    }

    if (this.translateRejector_) {
      this.translateRejector_('Error: translate request already pending.');
      this.translateResolver_ = undefined;
      this.translateRejector_ = undefined;
    }

    const resultPromise = new Promise<
        {value: string, textToBraille: number[], brailleToText: number[]}>(
        (resolve, reject) => {
          this.translateResolver_ = resolve;
          this.translateRejector_ = reject;
        });
    this.sandbox_!.contentWindow!.postMessage({type: 'translate', text}, '*');
    return resultPromise;
  }

  private onSandboxResponse_(event: MessageEvent): void {
    if (!this.sandbox_ || event.source !== this.sandbox_.contentWindow) {
      console.error('Reject sandbox message: bad event source');
      return;
    }

    if (!event.data || !event.data.type) {
      console.warn('Received message with no type from sandboxed wrapper.');
      return;
    }

    if (event.data.type === 'ready') {
      const resolver = this.sandboxReadyResolver_;
      if (resolver) {
        resolver();
      }
      return;
    }

    if (event.data.type === 'init') {
      if (event.data.error) {
        const rejector = this.startWorkerRejector_;
        if (rejector) {
          this.workerStartPromise_ = null;
          this.workerStarted_ = false;
          rejector(new Error(String(event.data.error)));
        }
        return;
      }

      const resolver = this.startWorkerResolver_;
      if (resolver) {
        this.workerStarted_ = true;
        resolver();
      }
      return;
    }

    if (event.data.type === 'translate') {
      const resolver = this.translateResolver_;
      this.translateResolver_ = undefined;
      this.translateRejector_ = undefined;

      if (resolver) {
        resolver({
          value: event.data.value ?? '',
          textToBraille: event.data.textToBraille ?? [],
          brailleToText: event.data.brailleToText ?? []
        });
      }
      return;
    }

    if (event.data.type === 'backTranslate') {
      const resolver = this.backTranslateResolver_;
      this.backTranslateResolver_ = undefined;
      this.backTranslateRejector_ = undefined;

      if (resolver) {
        resolver(event.data.error ? null : (event.data.value ?? null));
      }
      return;
    }

    if (event.data.type === 'convert') {
      const resolver = this.convertResolver_;
      const rejector = this.convertRejector_;
      this.convertResolver_ = undefined;
      this.convertRejector_ = undefined;

      if (event.data.error) {
        if (rejector) {
          rejector(event.data.error);
        }
        return;
      }

      if (resolver) {
        resolver(event.data.candidates ?? []);
      }
    }
  }
}
