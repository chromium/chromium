// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';

import type {PageCallbackRouter, PageHandlerInterface, PresetDetails, WidgetPlatformState} from '../../widget_platform.mojom-webui.js';
import {browserProxyFactory as widgetPlatformProxyFactory} from '../../widget_platform.mojom-webui.js';

export type WidgetPlatformStateListener = (state: WidgetPlatformState) => void;
export type PresetDetailsListener = (presets: PresetDetails[]) => void;

/**
 * Shared client-side proxy for `ntp.widget_platform.mojom.PageHandler`.
 *
 * Multiple NTP components (`<ntp-preset-chip>`, `<ntp-modules>`, and
 * `<ntp-onboarding-banner>`) subscribe to `WidgetPlatformState` and/or
 * `PresetDetails`. This proxy attaches a single listener per Mojo callback,
 * fetches each snapshot once on construction, caches the latest values, and
 * replays them immediately to late subscribers.
 */
export class WidgetPlatformProxy {
  private static instance_: WidgetPlatformProxy|null = null;

  readonly handler: PageHandlerInterface;

  private callbackRouter_: PageCallbackRouter;
  private stateListenerId_: number;
  private presetDetailsListenerId_: number;
  private stateListeners_: Set<WidgetPlatformStateListener> = new Set();
  private presetDetailsListeners_: Set<PresetDetailsListener> = new Set();
  private latestState_: WidgetPlatformState|null = null;
  private latestPresetDetails_: PresetDetails[]|null = null;
  private initialStateResolver_: PromiseResolver<WidgetPlatformState> =
      new PromiseResolver();

  private constructor() {
    const {callbackRouter, handler} = widgetPlatformProxyFactory.getInstance();
    this.callbackRouter_ = callbackRouter;
    this.handler = handler;
    this.stateListenerId_ = callbackRouter.setWidgetPlatformState.addListener(
        (state: WidgetPlatformState) => {
          this.latestState_ = state;
          for (const listener of [...this.stateListeners_]) {
            listener(state);
          }
          if (!this.initialStateResolver_.isFulfilled) {
            this.initialStateResolver_.resolve(state);
          }
        });
    this.handler.updateWidgetPlatformState();
    this.presetDetailsListenerId_ =
        callbackRouter.setWidgetPresetDetails.addListener(
            (presets: PresetDetails[]) => {
              this.latestPresetDetails_ = presets;
              for (const listener of [...this.presetDetailsListeners_]) {
                listener(presets);
              }
            });
    // Request preset details after state so the preset chip has an active ID
    // before falling back to the first preset.
    this.handler.updatePresetDetails();
  }

  static getInstance(): WidgetPlatformProxy {
    return WidgetPlatformProxy.instance_ ??= new WidgetPlatformProxy();
  }

  static resetInstanceForTesting() {
    const instance = WidgetPlatformProxy.instance_;
    if (instance) {
      instance.callbackRouter_.removeListener(instance.stateListenerId_);
      instance.callbackRouter_.removeListener(
          instance.presetDetailsListenerId_);
      WidgetPlatformProxy.instance_ = null;
    }
  }

  getState(): Promise<WidgetPlatformState> {
    return this.latestState_ !== null ? Promise.resolve(this.latestState_) :
                                        this.initialStateResolver_.promise;
  }

  addStateListener(listener: WidgetPlatformStateListener): () => void {
    this.stateListeners_.add(listener);
    if (this.latestState_ !== null) {
      listener(this.latestState_);
    }
    return () => {
      this.stateListeners_.delete(listener);
    };
  }

  addPresetDetailsListener(listener: PresetDetailsListener): () => void {
    this.presetDetailsListeners_.add(listener);
    if (this.latestPresetDetails_ !== null) {
      listener(this.latestPresetDetails_);
    }
    return () => {
      this.presetDetailsListeners_.delete(listener);
    };
  }
}
