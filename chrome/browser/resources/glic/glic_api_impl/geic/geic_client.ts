// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert} from '//resources/js/assert.js';

import {enumToClient} from '../../enum_conversions.js';
import {GeminiEnterpriseHandlerRemote} from '../../gemini_enterprise.mojom-webui.js';
import type {WebClientHandlerRemote, WebClientInitialState} from '../../glic.mojom-webui.js';
import type {                            //
             CloseAuthTabOptions,        //
             CloseAuthTabResponse,       //
             CloseSignInTabOptions,      //
             CloseSignInTabResult,       //
             GeicBrowserHost,            //
             GeicRolloutStagesInfo,      //
             OpenAuthTabOptions,         //
             OpenAuthTabResponse,        //
             OpenSignInTabOptions,       //
             OpenSignInTabResult,        //
             SelectRolloutStageOptions,  //
             SelectRolloutStageResponse, //
} from '../../glic_api/glic_api.js';
import {AuthTabPurpose} from '../../glic_api/glic_api.js';
import {                                //
  closeAuthTabOptionsFromClient,        //
  closeAuthTabResponseToClient,         //
  closeSignInTabOptionsFromClient,      //
  geicRolloutStagesInfoToClient,        //
  openAuthTabOptionsFromClient,         //
  openAuthTabResponseToClient,          //
  openSignInTabOptionsFromClient,       //
  selectRolloutStageOptionsFromClient,  //
  selectRolloutStageResponseToClient,   //
} from '../conversions.js';
import {wrapMojoRemote} from '../mojo_remote.js';

export class GlicBrowserHostGeic implements GeicBrowserHost {
  private handler?: WebClientHandlerRemote;
  private handlerRemote?: GeminiEnterpriseHandlerRemote;

  initialize(
      _initialState: WebClientInitialState, handler?: WebClientHandlerRemote) {
    this.handler = handler;
  }

  async openSignInTab(options?: OpenSignInTabOptions):
      Promise<OpenSignInTabResult> {
    const response = await this.getGeicHandler().openSignInTab(
        openSignInTabOptionsFromClient(options));
    return enumToClient(response.result);
  }

  async closeSignInTab(options?: CloseSignInTabOptions):
      Promise<CloseSignInTabResult> {
    const response = await this.getGeicHandler().closeSignInTab(
        closeSignInTabOptionsFromClient(options));
    return enumToClient(response.result);
  }

  // `options` and `purpose` are typed as required, but untyped JS callers may
  // omit them. Fall back to kUnknown (rejected by the browser) rather than
  // sending null for a non-nullable mojo field, which would close the pipe.
  // Unrecognized numeric purposes (e.g. from a newer web client) are passed
  // through as-is; the browser deserializes them to kUnknown because
  // `AuthTabPurpose` is [Extensible], and rejects them.
  async openAuthTab(options: OpenAuthTabOptions): Promise<OpenAuthTabResponse> {
    const {response} =
        await this.getGeicHandler().openAuthTab(openAuthTabOptionsFromClient({
          ...options,
          purpose: options?.purpose ?? AuthTabPurpose.UNKNOWN,
        }));
    return openAuthTabResponseToClient(response);
  }

  async closeAuthTab(options: CloseAuthTabOptions):
      Promise<CloseAuthTabResponse> {
    const {response} =
        await this.getGeicHandler().closeAuthTab(closeAuthTabOptionsFromClient({
          ...options,
          purpose: options?.purpose ?? AuthTabPurpose.UNKNOWN,
        }));
    return closeAuthTabResponseToClient(response);
  }

  async getRolloutStages(): Promise<GeicRolloutStagesInfo> {
    const {info} = await this.getGeicHandler().getRolloutStages();
    return geicRolloutStagesInfoToClient(info);
  }

  async selectRolloutStage(options: SelectRolloutStageOptions):
      Promise<SelectRolloutStageResponse> {
    const {response} = await this.getGeicHandler().selectRolloutStage(
        selectRolloutStageOptionsFromClient({
          ...options,
          stageId: options?.stageId ?? '',
        }));
    return selectRolloutStageResponseToClient(response);
  }

  private getGeicHandler(): GeminiEnterpriseHandlerRemote {
    assert(this.handler);
    if (!this.handlerRemote) {
      this.handlerRemote = wrapMojoRemote(
          new GeminiEnterpriseHandlerRemote(),
          {prefix: 'GeminiEnterpriseHandler', hangOnDisconnect: true});
      this.handler.createGeminiEnterpriseHandler(
          this.handlerRemote.$.bindNewPipeAndPassReceiver());
    }
    return this.handlerRemote;
  }
}
