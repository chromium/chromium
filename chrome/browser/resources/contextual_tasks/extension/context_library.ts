// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_components/composebox/composebox_favicon_group.js';
import 'chrome://resources/cr_components/composebox/icons.html.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';

import type {SmartTabSharingState} from 'chrome://contextual-tasks/contextual_tasks.mojom-webui.js';
import {ExtensionBrowserProxyImpl} from 'chrome://contextual-tasks/contextual_tasks_browser_proxy.js';
import type {ComposeboxFaviconGroupElement} from 'chrome://resources/cr_components/composebox/composebox_favicon_group.js';
import {ComposeboxProxyImpl} from 'chrome://resources/cr_components/composebox/composebox_proxy.js';
import {TrackedElementManager} from 'chrome://resources/js/tracked_element/tracked_element_manager.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {CSSResultGroup, PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {TabInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';

import {getCss} from './context_library.css.js';
import {getHtml} from './context_library.html.js';
import {applyDebugUiBorders} from './debug_ui_borders.js';

// Sets the `ComposeboxProxyImpl` singleton inside this Rollup bundle (`optimize
// = true` in `BUILD.gn` bundles `composebox_proxy.js` into
// `context_library.js`, giving it its own module-scoped `instance` separate
// from unbundled test imports of
// `chrome://resources/cr_components/composebox/composebox_proxy.js`).
export function setComposeboxProxyForTesting(proxy: ComposeboxProxyImpl) {
  ComposeboxProxyImpl.setInstance(proxy);
}

export interface ContextLibraryElement {
  $: {
    faviconGroup: ComposeboxFaviconGroupElement,
  };
}

export class ContextLibraryElement extends CrLitElement {
  static get is() {
    return 'context-library';
  }

  static override get styles(): CSSResultGroup {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      tabs: {type: Array},
      submittedTabIds: {type: Object},
      smartTabSharingActive: {type: Boolean},
      darkMode: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  accessor tabs: TabInfo[] = [];
  accessor submittedTabIds: Set<number> = new Set();
  accessor smartTabSharingActive: boolean = false;
  accessor darkMode: boolean = false;

  private isTrackingFaviconGroup_: boolean = false;
  private resizeObserver_: ResizeObserver|null = null;
  private subframeOcclusionObserver_: IntersectionObserver|null = null;
  private listenerIds_: number[] = [];
  private stopObservingDebugUiBorders_: (() => void)|null = null;

  override connectedCallback() {
    super.connectedCallback();
    this.darkMode = this.isDarkModeEnabled_();
    this.resizeObserver_ = new ResizeObserver(() => {
      window.requestResize?.();
    });
    this.resizeObserver_.observe(this);

    if (document.documentElement) {
      // Enable Blink cross-frame occlusion tracking
      // (`SetNeedsOcclusionTracking`) on this Contextual Tasks subframe so
      // parent-frame overlays report `FrameOcclusionState::kPossiblyOccluded`
      // to `TrackedElementHandler` (crbug.com/581078696).
      try {
        const occlusionInit: IntersectionObserverInit = {
          root: null,
          trackVisibility: true,
          delay: 100,
        };
        this.subframeOcclusionObserver_ =
            new IntersectionObserver(() => {}, occlusionInit);
        this.subframeOcclusionObserver_.observe(document.documentElement);
      } catch {
        this.subframeOcclusionObserver_ = null;
      }
    }

    const callbackRouter =
        ExtensionBrowserProxyImpl.getInstance().callbackRouter;
    this.listenerIds_.push(callbackRouter.onTabContextUpdated.addListener(
        (tabs: TabInfo[], submittedTabIds: number[],
         smartTabSharingState: SmartTabSharingState) => {
          this.tabs = tabs;
          this.submittedTabIds = new Set(submittedTabIds);
          this.smartTabSharingActive = smartTabSharingState.active;
        }));
    this.stopObservingDebugUiBorders_ =
        applyDebugUiBorders({borderRadius: '9999px'});
    this.updateFaviconTracking_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.isTrackingFaviconGroup_) {
      this.isTrackingFaviconGroup_ = false;
      TrackedElementManager.getInstance().stopTracking(this.$.faviconGroup);
    }
    this.resizeObserver_?.disconnect();
    this.resizeObserver_ = null;
    this.subframeOcclusionObserver_?.disconnect();
    this.subframeOcclusionObserver_ = null;
    const callbackRouter =
        ExtensionBrowserProxyImpl.getInstance().callbackRouter;
    for (const id of this.listenerIds_) {
      callbackRouter.removeListener(id);
    }
    this.listenerIds_ = [];
    this.stopObservingDebugUiBorders_?.();
    this.stopObservingDebugUiBorders_ = null;
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (changedProperties.has('tabs')) {
      this.updateFaviconTracking_();
    }
  }

  private updateFaviconTracking_() {
    const hasTabs = (this.tabs?.length ?? 0) > 0;
    if (hasTabs && !this.isTrackingFaviconGroup_) {
      this.isTrackingFaviconGroup_ = true;
      TrackedElementManager.getInstance().startTracking(
          this.$.faviconGroup, 'kContextualTasksFaviconsElementId');
    } else if (!hasTabs && this.isTrackingFaviconGroup_) {
      this.isTrackingFaviconGroup_ = false;
      TrackedElementManager.getInstance().stopTracking(this.$.faviconGroup);
    }
  }

  // <composebox-favicon-group> fires this to request a live favicon for a tab
  // that is still loading. Handled here so the event does not escape the
  // component; invoking `onTabLoaded` swaps in the higher fidelity favicon.
  protected async onWaitForTabLoad_(
      e: CustomEvent<{tabId: number, onTabLoaded: (url?: string) => void}>) {
    e.stopPropagation();
    try {
      const {faviconDataUrl} =
          await ComposeboxProxyImpl.getInstance()
              .searchboxHandler.waitForTabFaviconLoad(e.detail.tabId);
      if (this.isConnected) {
        e.detail.onTabLoaded(faviconDataUrl || undefined);
      }
    } catch {
      if (this.isConnected) {
        e.detail.onTabLoaded(undefined);
      }
    }
  }

  private isDarkModeEnabled_(): boolean {
    const params = new URLSearchParams(window.location.search);
    return params.get('cs') === '1';
  }
}

declare global {
  interface Window {
    requestResize?: () => void;
  }

  interface HTMLElementTagNameMap {
    'context-library': ContextLibraryElement;
  }
}

customElements.define(ContextLibraryElement.is, ContextLibraryElement);
