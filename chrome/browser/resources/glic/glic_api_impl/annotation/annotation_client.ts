// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert} from '//resources/js/assert.js';

import {enumToClient} from '../../enum_conversions.js';
import {AnnotationHandlerRemote} from '../../glic.mojom-webui.js';
import type {WebClientHandlerRemote, WebClientInitialState} from '../../glic.mojom-webui.js';
import type {GlicBrowserHost, ScrollToParams} from '../../glic_api/glic_api.js';
import {ScrollToErrorReason} from '../../glic_api/glic_api.js';
import {scrollToParamsFromClientBase, scrollToSelectorFromClient, urlFromClient} from '../conversions.js';
import {ErrorWithReasonImpl} from '../glic_client_common.js';
import {wrapMojoRemote} from '../mojo_remote.js';

export class GlicBrowserHostAnnotation implements Partial<GlicBrowserHost> {
  private annotationHandler?: AnnotationHandlerRemote;
  private handler?: WebClientHandlerRemote;

  initialize(
      initialState: WebClientInitialState, handler: WebClientHandlerRemote) {
    if (!initialState.enableScrollTo || !handler) {
      this.scrollTo = undefined;
      this.dropScrollToHighlight = undefined;
      return;
    }

    this.handler = handler;
  }

  async scrollTo?(params: ScrollToParams): Promise<void> {
    const {selector} = params;
    if ((selector.exactText?.searchRangeStartNodeId !== undefined ||
         selector.textFragment?.searchRangeStartNodeId !== undefined) &&
        params.documentId === undefined) {
      throw new ErrorWithReasonImpl(
          'scrollTo', ScrollToErrorReason.NOT_SUPPORTED,
          'searchRangeStartNodeId without documentId');
    }
    if (selector.node !== undefined && params.documentId === undefined) {
      throw new ErrorWithReasonImpl(
          'scrollTo', ScrollToErrorReason.NOT_SUPPORTED,
          'nodeId without documentId');
    }
    const mojoSelector = scrollToSelectorFromClient(selector);
    if (!mojoSelector) {
      throw new ErrorWithReasonImpl(
          'scrollTo', ScrollToErrorReason.NOT_SUPPORTED);
    }

    const mojoParams = {
      ...scrollToParamsFromClientBase(params),
      highlight: params.highlight === undefined ? true : params.highlight,
      selector: mojoSelector,
      url: params.url ? urlFromClient(params.url) : null,
    };
    const {errorReason} =
        await this.getAnnotationHandler().scrollTo(mojoParams);
    if (errorReason !== null) {
      throw new ErrorWithReasonImpl('scrollTo', enumToClient(errorReason));
    }
  }

  dropScrollToHighlight?(): void {
    this.getAnnotationHandler().dropScrollToHighlight();
  }

  private getAnnotationHandler() {
    if (this.annotationHandler) {
      return this.annotationHandler;
    }
    assert(this.handler);
    this.annotationHandler = wrapMojoRemote(
        new AnnotationHandlerRemote(),
        {prefix: 'AnnotationHandler', hangOnDisconnect: true});
    this.handler.createAnnotationHandler(
        this.annotationHandler.$.bindNewPipeAndPassReceiver());
    return this.annotationHandler;
  }
}
