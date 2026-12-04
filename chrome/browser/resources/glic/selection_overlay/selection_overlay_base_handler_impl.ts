// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
import type {GenericPendingAssociatedReceiver} from '//resources/mojo/mojo/public/mojom/base/generic_pending_associated_receiver.mojom-webui.js';
import type {UnguessableToken} from '//resources/mojo/mojo/public/mojom/base/unguessable_token.mojom-webui.js';
import type {BitmapMappedFromTrustedProcess} from '//resources/mojo/skia/public/mojom/bitmap.mojom-webui.js';
import type {PointF, RectF} from '//resources/mojo/ui/gfx/geometry/mojom/geometry.mojom-webui.js';
import type {SelectedRegion} from '/lens/selection_overlay_base_handler.js';
import {RegionSource, SelectionOverlayBaseHandler} from '/lens/selection_overlay_base_handler.js';
import {calculateCenterRotatedBox} from '/lens/selection_utils.js';

import type {PromptEndpointId} from './action.mojom-webui.js';
import {browserProxyFactory} from './selection_overlay.mojom-webui.js';
import type {                                  //
             InteractionOptions,               //
             PromptEndpointInfo,               //
             SelectedRegionMojoType,           //
             SuggestedActionsListenerRemote,   //
             VoiceInputClientRemote,           //
             VoiceInputSessionPendingReceiver, //
} from './selection_overlay.mojom-webui.js';

function generateRandomHexId(): string {
  return Array
      .from(
          {length: 32},
          () => Math.floor(Math.random() * 16).toString(16).toUpperCase())
      .join('');
}

export class SelectionOverlayBaseHandlerImpl extends
    SelectionOverlayBaseHandler {
  addNotifyOverlayClosingListener(_callback: () => void): number {
    return -1;
  }

  closePreselectionBubble(): void {
    browserProxyFactory.getInstance().handler.closePreselectionBubble();
  }

  notifyOverlayInitialized(): void {
    browserProxyFactory.getInstance().handler.notifyOverlayRendered();
  }

  addBackgroundBlur(): void {
    browserProxyFactory.getInstance().handler.addBackgroundBlur();
  }

  setLiveBlur(enabled: boolean): void {
    browserProxyFactory.getInstance().handler.setLiveBlur(enabled);
  }

  removeListener(id: number): boolean {
    if (id === -1) {
      return true;
    }
    return browserProxyFactory.getInstance().callbackRouter.removeListener(id);
  }

  addOnOverlayReshownListener(
      _callback: (screenshotData: BitmapMappedFromTrustedProcess) => void):
      number {
    return -1;
  }

  addScreenshotDataReceivedListener(
      callback:
          (screenshotData: BitmapMappedFromTrustedProcess,
           isSidePanelOpen: boolean) => void,
      ): number {
    return browserProxyFactory.getInstance()
        .callbackRouter.screenshotReceived.addListener(
            (screenshotData: BitmapMappedFromTrustedProcess) => {
              callback(screenshotData, false);
            });
  }

  addSetInteractionOptionsListener(
      callback: (options: InteractionOptions) => void): number {
    return browserProxyFactory.getInstance()
        .callbackRouter.setInteractionOptions.addListener(callback);
  }

  addSetPromptEndpointsListener(
      callback:
          (endpoints: PromptEndpointInfo[],
           defaultEndpointId: PromptEndpointId) => void): number {
    return browserProxyFactory.getInstance()
        .callbackRouter.setPromptEndpoints.addListener(callback);
  }

  addSetSidePanelOpenListener(callback: (open: boolean) => void): number {
    return browserProxyFactory.getInstance()
        .callbackRouter.setSidePanelOpen.addListener(callback);
  }

  addPageContextReceivedListener(callback: () => void): number {
    return browserProxyFactory.getInstance()
        .callbackRouter.pageContextReceived.addListener(callback);
  }

  addSetVoiceInputAvailableListener(callback: (available: boolean) => void):
      number {
    return browserProxyFactory.getInstance()
        .callbackRouter.setVoiceInputAvailable.addListener(callback);
  }

  addClearRegionSelectionListener(callback: () => void): number {
    return browserProxyFactory.getInstance()
        .callbackRouter.setPostRegionSelections.addListener(
            (regions: SelectedRegionMojoType[]) => {
              if (regions.length === 0) {
                callback();
              }
            });
  }

  addClearAllSelectionsListener(callback: () => void): number {
    return browserProxyFactory.getInstance()
        .callbackRouter.setPostRegionSelections.addListener(
            (regions: SelectedRegionMojoType[]) => {
              if (regions.length === 0) {
                callback();
              }
            });
  }

  addNotifyResultsPanelOpenedListener(callback: () => void): number {
    // We are always invoked from the results panel for now.
    callback();
    return -1;
  }

  addSetPostRegionSelectionListener(callback: (region: RectF) => void): number {
    return browserProxyFactory.getInstance()
        .callbackRouter.setPostRegionSelections.addListener(
            (regions: SelectedRegionMojoType[]) => {
              const firstRegion = regions[0];
              if (firstRegion && firstRegion.shape.rect) {
                callback(firstRegion.shape.rect);
              }
            });
  }

  addMultiRegionSelectionListener(
      callback: (regions: SelectedRegion[]) => void): number {
    return browserProxyFactory.getInstance()
        .callbackRouter.setPostRegionSelections.addListener(
            (regions: SelectedRegionMojoType[]) => {
              callback(regions.map(r => {
                let rect = r.shape.rect;
                if (!rect && r.shape.polyline) {
                  rect = calculateCenterRotatedBox(r.shape.polyline).box;
                }
                const tsRegion: SelectedRegion = {
                  id: r.id,
                  region: rect || {x: 0, y: 0, width: 0, height: 0},
                };
                if (r.shape.polyline) {
                  tsRegion.polyline = r.shape.polyline;
                }
                return tsRegion;
              }));
            });
  }

  adjustRegionSelected(
      rect: RectF, source: RegionSource,
      id: string = this.activeRegionId || generateRandomHexId()): void {
    const proxy = browserProxyFactory.getInstance();
    proxy.handler.adjustRegion(
        {
          id: id,
          shape: {rect: rect},
        },
        source === RegionSource.KEYBOARD);
  }

  adjustPolylineSelected(
      points: PointF[], source: RegionSource,
      id: string = this.activeRegionId || generateRandomHexId()): void {
    const proxy = browserProxyFactory.getInstance();
    proxy.handler.adjustRegion(
        {
          id: id,
          shape: {polyline: points},
        },
        source === RegionSource.KEYBOARD);
  }

  deleteRegion(id: string, source: RegionSource): void {
    const proxy = browserProxyFactory.getInstance();
    proxy.handler.deleteRegion(id, source === RegionSource.KEYBOARD);
  }

  setActivePromptEndpoint(endpointId: PromptEndpointId): void {
    browserProxyFactory.getInstance().handler.setActivePromptEndpoint(
        endpointId);
  }

  submitPrompt(prompt: string): void {
    const proxy = browserProxyFactory.getInstance();
    proxy.handler.submitPrompt(prompt);
  }

  startVoiceInput(
      session: VoiceInputSessionPendingReceiver,
      client: VoiceInputClientRemote): void {
    browserProxyFactory.getInstance().handler.startVoiceInput(session, client);
  }

  getSuggestedActions(listener: SuggestedActionsListenerRemote): void {
    browserProxyFactory.getInstance().handler.getSuggestedActions(listener);
  }

  executeSuggestedAction(
      actionId: UnguessableToken,
      channel: GenericPendingAssociatedReceiver|null): void {
    const proxy = browserProxyFactory.getInstance();
    proxy.handler.executeSuggestedAction(actionId, channel);
  }

  dismissOverlay(reason: number): void {
    const proxy = browserProxyFactory.getInstance();
    proxy.handler.dismissOverlay(reason);
  }

  openSettings(): void {
    const proxy = browserProxyFactory.getInstance();
    proxy.handler.openSettings();
  }

  openDogfoodFeedback(): void {
    const proxy = browserProxyFactory.getInstance();
    proxy.handler.openDogfoodFeedback();
  }
}
