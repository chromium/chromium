// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert} from '//resources/js/assert.js';
import type {BigBuffer} from '//resources/mojo/mojo/public/mojom/base/big_buffer.mojom-webui.js';
import type {Token} from '//resources/mojo/mojo/public/mojom/base/token.mojom-webui.js';

import {TrackEventDescriptor} from './perfetto_config.js';
import {browserProxyFactory, PageCallbackRouter} from './traces_internals.mojom-webui.js';
import type {BrowserProxy, PageHandlerInterface, PageRemote, TraceCategory} from './traces_internals.mojom-webui.js';

interface DevToolsHost {
  sendMessageToEmbedder(message: string): void;
}

interface CdpMessage {
  id?: number;
  method?: string;
  params?: Record<string, unknown>;
  result?: Record<string, unknown>;
  error?: {code: number, message: string};
}

interface DevToolsApi {
  dispatchMessage?: (payload: string) => void;
  dispatchMessageChunk?: (chunk: string, messageSize?: number) => void;
}

declare global {
  interface Window {
    DevToolsHost?: DevToolsHost;
    DevToolsAPI?: DevToolsApi;
  }
}

const READ_CHUNK_SIZE = 1024 * 1024;  // 1MB

function generateRandomToken(): Token {
  const randomValues = new BigUint64Array(2);
  crypto.getRandomValues(randomValues);
  return {
    high: randomValues[0]!,
    low: randomValues[1]!,
  };
}

export class DevToolsTracesHandler implements Partial<PageHandlerInterface> {
  private devToolsHost_: DevToolsHost;
  private pageRemote_: PageRemote;
  private nextRequestId_: number = 1;
  private pendingRequests_ = new Map<number, {
    resolve: (result: Record<string, unknown>) => void,
    reject: (error: {code: number, message: string}) => void,
  }>();
  private notificationListeners_ =
      new Map<string, (params: Record<string, unknown>) => void>();
  private messageBuffer_: string = '';
  private messageSize_: number = 0;
  private percentFull_: number = 0;

  constructor(devToolsHost: DevToolsHost, pageRemote: PageRemote) {
    this.devToolsHost_ = devToolsHost;
    this.pageRemote_ = pageRemote;
    window.DevToolsAPI!.dispatchMessage = (payload: string) => {
      this.onDispatchMessage_(JSON.parse(payload) as CdpMessage);
    };
    window.DevToolsAPI!.dispatchMessageChunk =
        (chunk: string, messageSize?: number) => {
          if (messageSize) {
            this.messageBuffer_ = '';
            this.messageSize_ = messageSize;
          }
          this.messageBuffer_ += chunk;
          if (this.messageBuffer_.length === this.messageSize_) {
            this.onDispatchMessage_(
                JSON.parse(this.messageBuffer_) as CdpMessage);
            this.messageBuffer_ = '';
            this.messageSize_ = 0;
          }
        };
  }

  private sendCdpCommand_(method: string, params: Record<string, unknown> = {}):
      Promise<Record<string, unknown>> {
    const id = this.nextRequestId_++;
    const cdpMessage = JSON.stringify({id, method, params});
    this.devToolsHost_.sendMessageToEmbedder(JSON.stringify({
      id,
      method: 'dispatchProtocolMessage',
      params: [cdpMessage],
    }));
    return new Promise((resolve, reject) => {
      this.pendingRequests_.set(id, {resolve, reject});
    });
  }

  private onDispatchMessage_(message: CdpMessage): void {
    if (message.id !== undefined) {
      const pending = this.pendingRequests_.get(message.id);
      if (!pending) {
        return;
      }
      this.pendingRequests_.delete(message.id);
      if (message.error) {
        pending.reject(message.error);
      } else {
        pending.resolve(message.result ?? {});
      }
      return;
    }

    if (message.method) {
      this.notificationListeners_.get(message.method)?.(message.params ?? {});
    }
  }

  async startTraceSession(configPb: BigBuffer, _enablePrivacyFilters: boolean):
      Promise<{success: boolean}> {
    try {
      const perfettoConfig = new Uint8Array(configPb.bytes!).toBase64();

      this.percentFull_ = 0;
      this.notificationListeners_.set('Tracing.bufferUsage', (params) => {
        this.percentFull_ = (params['percentFull'] ?? 0) as number;
      });
      this.notificationListeners_.set('Tracing.tracingComplete', (params) => {
        void this.onTracingComplete_(params['stream'] as string);
      });

      await this.sendCdpCommand_('Tracing.start', {
        perfettoConfig,
        transferMode: 'ReturnAsStream',
        streamFormat: 'proto',
        streamCompression: 'gzip',
        bufferUsageReportingInterval: 1000,
      });
      return {success: true};
    } catch (_e) {
      this.notificationListeners_.delete('Tracing.bufferUsage');
      this.notificationListeners_.delete('Tracing.tracingComplete');
      return {success: false};
    }
  }

  cloneTraceSession(): Promise<{trace: BigBuffer | null, uuid: Token|null}> {
    return Promise.resolve({trace: null, uuid: null});
  }

  async stopTraceSession(): Promise<{success: boolean}> {
    try {
      await this.sendCdpCommand_('Tracing.end');
      return {success: true};
    } catch (_e) {
      this.pageRemote_.onTraceComplete(null, null);
      return {success: false};
    }
  }

  private async onTracingComplete_(streamHandle: string): Promise<void> {
    this.notificationListeners_.delete('Tracing.bufferUsage');
    this.notificationListeners_.delete('Tracing.tracingComplete');

    try {
      const traceBuffer = await this.readStream_(streamHandle);
      this.pageRemote_.onTraceComplete(traceBuffer, generateRandomToken());
    } catch (_e) {
      this.pageRemote_.onTraceComplete(null, null);
    }
  }

  private async readStream_(streamHandle: string): Promise<BigBuffer> {
    const chunks: Uint8Array[] = [];
    let totalLength = 0;

    try {
      let response: Record<string, unknown>;
      do {
        response = await this.sendCdpCommand_('IO.read', {
          handle: streamHandle,
          size: READ_CHUNK_SIZE,
        });
        const data = (response['data'] as string | undefined) ?? '';
        if (data.length > 0) {
          const chunk = Uint8Array.fromBase64(data);
          chunks.push(chunk);
          totalLength += chunk.length;
        }
      } while (!response['eof']);
    } finally {
      await this.sendCdpCommand_('IO.close', {handle: streamHandle});
    }

    if (totalLength === 0) {
      return {bytes: []};
    }

    const {handle, result} = Mojo.createSharedBuffer(totalLength);
    assert(result === Mojo.RESULT_OK, 'Could not create shared buffer');
    const mapped = handle.mapBuffer(0, totalLength);
    assert(mapped.result === Mojo.RESULT_OK, 'Could not map shared buffer');
    const view = new Uint8Array(mapped.buffer);
    let offset = 0;
    for (const chunk of chunks) {
      view.set(chunk, offset);
      offset += chunk.length;
    }
    return {
      sharedMemory: {
        bufferHandle: handle,
        size: totalLength,
      },
    };
  }

  async getTrackEventCategories(): Promise<{categories: TraceCategory[]}> {
    const response =
        await this.sendCdpCommand_('Tracing.getTrackEventDescriptor');
    const descriptorBytes =
        Uint8Array.fromBase64(response['descriptor'] as string);
    const descriptor = TrackEventDescriptor.decode(descriptorBytes);
    const categories =
        descriptor.availableCategories!.map(cat => ({
                                              name: cat.name!,
                                              isGroup: false,
                                              description: cat.description!,
                                              tags: cat.tags!,
                                            }));
    return {categories};
  }

  getBufferUsage():
      Promise<{success: boolean, percentFull: number, dataLoss: boolean}> {
    return Promise.resolve({
      success: true,
      percentFull: this.percentFull_,
      dataLoss: false,
    });
  }
}

export function isRemoteDevToolsConnected(): boolean {
  return window.DevToolsHost !== undefined;
}

let devToolsProxy: BrowserProxy|null = null;

export function getTracesBrowserProxy(): BrowserProxy {
  if (window.DevToolsHost !== undefined) {
    if (!devToolsProxy) {
      const callbackRouter = new PageCallbackRouter();
      const pageRemote = callbackRouter.$.bindNewPipeAndPassRemote();
      const handler =
          new DevToolsTracesHandler(window.DevToolsHost, pageRemote) as
          unknown as PageHandlerInterface;
      devToolsProxy = {handler, callbackRouter};
    }
    return devToolsProxy;
  }
  return browserProxyFactory.getInstance();
}
