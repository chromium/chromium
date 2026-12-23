// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import './module_wrapper.js';
import './widget_platform/widget_platform.js';

import type {CrToastElement} from 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import {assert} from 'chrome://resources/js/assert.js';
import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit, loadTimeData} from '../i18n_setup.js';
import {recordBoolean, recordOccurrence, recordSmallCount, recordSparseValueWithPersistentHash} from '../metrics_utils.js';
import type {ModuleIdName, PageCallbackRouter, PageHandlerInterface} from '../new_tab_page.mojom-webui.js';
import {browserProxyFactory} from '../new_tab_page.mojom-webui.js';
import type {PageHandlerInterface as WidgetPlatformPageHandlerInterface, WidgetPlatformState} from '../widget_platform.mojom-webui.js';
import {WindowProxy} from '../window_proxy.js';

import type {Module} from './module_descriptor.js';
import {ModuleRegistry} from './module_registry.js';
import type {ModuleInstance, ModuleWrapperElement, WidgetResizeCommittedEvent} from './module_wrapper.js';
import {getCss} from './modules.css.js';
import {getHtml} from './modules.html.js';
import type {WidgetOrderChangedEvent} from './widget_platform/widget_platform.js';
import {WidgetPlatformProxy} from './widget_platform/widget_platform_proxy.js';

export interface NamedWidth {
  name: string;
  value: number;
}

export const SUPPORTED_MODULE_WIDTHS: NamedWidth[] = [
  {name: 'narrow', value: 312},
  {name: 'medium', value: 360},
  {name: 'wide', value: 728},
];

interface QueryDetails {
  maxWidth: number;
  query: string;
}

const CONTAINER_GAP_WIDTH = 8;

const MARGIN_WIDTH = 48;

const METRIC_NAME_MODULE_DISABLED = 'NewTabPage.Modules.Disabled';

export type UndoActionEvent =
    CustomEvent<{message: string, restoreCallback?: () => void}>;
export type DismissModuleElementEvent = UndoActionEvent;
export type DismissModuleInstanceEvent = UndoActionEvent;
export type DisableModuleEvent = UndoActionEvent;

declare global {
  interface HTMLElementEventMap {
    'disable-module': DisableModuleEvent;
    'dismiss-module-instance': DismissModuleInstanceEvent;
    'dismiss-module-element': DismissModuleElementEvent;
  }
}

export interface ModulesElement {
  $: {
    undoToast: CrToastElement,
    undoToastMessage: HTMLElement,
  };
}

function createModuleInstances(module: Module): ModuleInstance[] {
  return module.elements.map(element => {
    return {
      element,
      descriptor: module.descriptor,
      initialized: false,
      impressed: false,
    };
  });
}

const ModulesElementBase = I18nMixinLit(CrLitElement);

/** Container for the NTP modules. */
export class ModulesElement extends ModulesElementBase {
  static get is() {
    return 'ntp-modules';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      modulesShownToUser: {
        type: Boolean,
        notify: true,
      },
      moduleInstances_: {type: Array},
      disabledModules_: {type: Object},
      pendingAutoRemovedModules_: {type: Array},
      /** Data about the most recent un-doable action. */
      undoData_: {type: Object},
      /**
       * Whether an element is slotted after the widgets. The widget platform
       * stays visible for it when no widget is shown.
       */
      hasTrailingContent_: {type: Boolean},
      /**
       * The width of the element's container. If null, the window's width is
       * used for calculating the number of modules per row and their widths.
       */
      containerWidth: {type: Number},
    };
  }

  accessor modulesShownToUser: boolean = false;
  accessor containerWidth: number|null = null;
  protected readonly widgetPlatformEnabled_: boolean =
      loadTimeData.getBoolean('widgetPlatformEnabled');
  private waitToLoadModules_: boolean =
      loadTimeData.getBoolean('waitToLoadModules');
  accessor moduleInstances_: ModuleInstance[] = [];
  accessor disabledModules_:
      {all: boolean, ids: string[]} = {all: true, ids: []};
  private accessor pendingAutoRemovedModules_: string[] = [];
  protected accessor undoData_: {message: string, undo?: () => void}|null =
      null;
  protected accessor hasTrailingContent_: boolean = false;

  private maxColumnCount_: number =
      loadTimeData.getInteger('modulesMaxColumnCount');
  private readonly modulesLoadTimeout_: number =
      loadTimeData.getInteger('modulesLoadTimeout');
  private availableWidth_: number = 0;
  private containerMaxWidth_: number = 0;
  private eventTracker_: EventTracker = new EventTracker();
  private setDisabledModulesListenerId_: number|null = null;
  private setModulesLoadableListenerId_: number|null = null;
  private removeWidgetPlatformStateListener_: (() => void)|null = null;

  private availableModulesIds_: Set<string>|null = null;
  private moduleLoadPromise_: Promise<void>|null = null;
  private widgetPlatformState_: WidgetPlatformState|null = null;
  private attemptedWidgetModuleIds_: Set<string> = new Set();
  private loadingWidgetModuleIds_: Set<string> = new Set();
  private initialWidgetPlatformLoadComplete_: boolean = false;
  // TODO(crbug.com/385174675): Remove |modulesReloadable_| flag when safe.
  // Otherwise, when Microsoft modules are enabled ToT, the current
  // behavior gated by |modulesReloadable_| should become the default module
  // loading behavior.
  private modulesReloadable_: boolean =
      loadTimeData.getBoolean('modulesReloadable');

  override connectedCallback() {
    super.connectedCallback();

    if (!this.widgetPlatformEnabled_ &&
        !loadTimeData.getBoolean('enableThreadsRail')) {
      const widths: Set<number> = new Set();
      for (let i = 0; i < SUPPORTED_MODULE_WIDTHS.length; i++) {
        const namedWidth = SUPPORTED_MODULE_WIDTHS[i]!;
        for (let u = 1; u <= this.maxColumnCount_ - i; u++) {
          const width =
              (namedWidth.value * u) + (CONTAINER_GAP_WIDTH * (u - 1));
          if (width <= this.containerMaxWidth_) {
            widths.add(width);
          }
        }
      }
      // Widths must be deduped and sorted to ensure the min-width and max-with
      // media features in the queries produced below are correctly generated.
      const thresholds = [...widths];
      thresholds.sort((i, j) => i - j);

      const queries: QueryDetails[] = [];
      for (let i = 1; i < thresholds.length - 1; i++) {
        queries.push({
          maxWidth: (thresholds[i + 1]! - 1),
          query: `(min-width: ${
              thresholds[i]! + 2 * MARGIN_WIDTH}px) and (max-width: ${
              thresholds[i + 1]! - 1 + (2 * MARGIN_WIDTH)}px)`,
        });
      }
      queries.splice(0, 0, {
        maxWidth: thresholds[0]!,
        query: `(max-width: ${thresholds[0]! - 1 + (2 * MARGIN_WIDTH)}px)`,
      });
      queries.push({
        maxWidth: thresholds[thresholds.length - 1]!,
        query: `(min-width: ${
            thresholds[thresholds.length - 1]! + (2 * MARGIN_WIDTH)}px)`,
      });

      // Produce media queries with relevant view thresholds at which module
      // instance optimal widths should be re-evaluated.
      queries.forEach(details => {
        const query = WindowProxy.getInstance().matchMedia(details.query);
        this.eventTracker_.add(query, 'change', (e: MediaQueryListEvent) => {
          if (e.matches) {
            this.updateContainerAndChildrenStyles_(details.maxWidth);
          }
        });
      });
    }

    this.eventTracker_.add(window, 'keydown', this.onWindowKeydown_.bind(this));

    if (this.widgetPlatformEnabled_) {
      this.removeWidgetPlatformStateListener_ =
          WidgetPlatformProxy.getInstance().addStateListener(
              (state: WidgetPlatformState) => {
                this.widgetPlatformState_ = state;
                this.applyWidgetPlatformState_(state);
              });
      this.moduleLoadPromise_ = this.loadModules_();
      return;
    }

    this.setDisabledModulesListenerId_ =
        this.callbackRouter_.setDisabledModules.addListener(
            (all: boolean, ids: string[]) => {
              this.disabledModules_ = {all, ids};
              // The pending auto removed modules need to be updated here to
              // reflect their current state. If not cleaned up properly, their
              // state is considered disabled for rendering purposes, and will
              // remain so until the NTP is refreshed.
              this.pendingAutoRemovedModules_ =
                  this.pendingAutoRemovedModules_.filter(
                      id => !ids.includes(id));
            });
    this.pageHandler_.updateDisabledModules();

    this.setModulesLoadableListenerId_ =
        this.callbackRouter_.setModulesLoadable.addListener(() => {
          if (this.waitToLoadModules_) {
            this.waitToLoadModules_ = false;
            this.moduleLoadPromise_ = this.loadModules_();
          } else if (this.modulesReloadable_) {
            this.handleModuleEnablement_(this.disabledModules_);
          }
        });
    if (this.waitToLoadModules_) {
      this.pageHandler_.updateModulesLoadable();
    } else {
      this.moduleLoadPromise_ = this.loadModules_();
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();

    if (this.setDisabledModulesListenerId_) {
      this.callbackRouter_.removeListener(this.setDisabledModulesListenerId_);
      this.setDisabledModulesListenerId_ = null;
    }
    if (this.setModulesLoadableListenerId_) {
      this.callbackRouter_.removeListener(this.setModulesLoadableListenerId_);
      this.setModulesLoadableListenerId_ = null;
    }
    this.removeWidgetPlatformStateListener_?.();
    this.removeWidgetPlatformStateListener_ = null;
    this.initialWidgetPlatformLoadComplete_ = false;
    this.attemptedWidgetModuleIds_.clear();

    this.eventTracker_.removeAll();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('moduleInstances_') ||
        changedProperties.has('disabledModules_')) {
      this.updateContainerAndChildrenStyles_(this.availableWidth_);
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.style.setProperty('--container-gap', `${CONTAINER_GAP_WIDTH}px`);

    assert(SUPPORTED_MODULE_WIDTHS[0]);
    this.containerMaxWidth_ =
        this.maxColumnCount_ * SUPPORTED_MODULE_WIDTHS[0].value +
        (this.maxColumnCount_ - 1) * CONTAINER_GAP_WIDTH;
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (this.widgetPlatformEnabled_) {
      return;
    }
    if (!loadTimeData.getBoolean('enableThreadsRail')) {
      this.availableWidth_ =
          this.computeAvailableWidth_(document.body.clientWidth);
    } else if (
        changedProperties.has('containerWidth') &&
        this.containerWidth !== null) {
      const availableWidth = this.computeAvailableWidth_(this.containerWidth);
      if (availableWidth !== this.availableWidth_) {
        this.availableWidth_ = availableWidth;
        this.updateContainerAndChildrenStyles_(availableWidth);
      }
    }
  }

  get pageHandler_(): PageHandlerInterface {
    return browserProxyFactory.getInstance().handler;
  }

  get callbackRouter_(): PageCallbackRouter {
    return browserProxyFactory.getInstance().callbackRouter;
  }

  get widgetPlatformHandler_(): WidgetPlatformPageHandlerInterface {
    return WidgetPlatformProxy.getInstance().handler;
  }

  protected moduleDisabled_(instance: ModuleInstance): boolean {
    return this.disabledModules_.all ||
        this.disabledModules_.ids.includes(instance.descriptor.id) ||
        this.pendingAutoRemovedModules_.includes(instance.descriptor.id);
  }

  private applyWidgetPlatformState_(state: WidgetPlatformState) {
    const enabledIds = new Set(
        state.layout.filter(item => item.enabled).map(item => item.moduleId));
    const disabledIds = new Set(
        state.layout.filter(item => !item.enabled).map(item => item.moduleId));
    for (const instance of this.moduleInstances_) {
      if (!enabledIds.has(instance.descriptor.id)) {
        disabledIds.add(instance.descriptor.id);
      }
    }
    if (this.availableModulesIds_) {
      for (const id of this.availableModulesIds_) {
        if (!enabledIds.has(id)) {
          disabledIds.add(id);
        }
      }
    }
    this.disabledModules_ = {all: false, ids: [...disabledIds]};

    if (this.moduleInstances_.length > 0) {
      const {sorted, changed} = this.applyWidgetPlatformLayoutToInstances_(
          this.moduleInstances_, state);
      if (changed) {
        this.moduleInstances_ = sorted;
      }
    }
    if (this.initialWidgetPlatformLoadComplete_ && this.isConnected) {
      void this.loadNewlyEnabledWidgetModules_(state);
    }
  }

  private applyWidgetPlatformLayoutToInstances_(
      instances: ModuleInstance[], state: WidgetPlatformState):
      {sorted: ModuleInstance[], changed: boolean} {
    if (instances.length === 0) {
      return {sorted: instances, changed: false};
    }
    const layoutById = new Map(
        state.layout.map((item, index) => [item.moduleId, {item, index}]));
    let spansChanged = false;
    for (const instance of instances) {
      const size = layoutById.get(instance.descriptor.id)?.item.size;
      if (size &&
          (instance.colSpan !== size.colSpan ||
           instance.rowSpan !== size.rowSpan)) {
        instance.colSpan = size.colSpan;
        instance.rowSpan = size.rowSpan;
        spansChanged = true;
      }
    }
    const sorted = [...instances].sort((a, b) => {
      return (layoutById.get(a.descriptor.id)?.index ?? Infinity) -
          (layoutById.get(b.descriptor.id)?.index ?? Infinity);
    });
    const orderChanged =
        sorted.some((instance, i) => instance !== instances[i]);
    return {sorted, changed: orderChanged || spansChanged};
  }

  private async loadNewlyEnabledWidgetModules_(state: WidgetPlatformState):
      Promise<void> {
    const loadedIds =
        new Set(this.moduleInstances_.map(instance => instance.descriptor.id));
    const idsToLoad: string[] = [];
    const seenIds = new Set<string>();
    for (const item of state.layout) {
      const id = item.moduleId;
      if (item.enabled && !loadedIds.has(id) &&
          !this.attemptedWidgetModuleIds_.has(id) &&
          !this.loadingWidgetModuleIds_.has(id) && !seenIds.has(id)) {
        seenIds.add(id);
        idsToLoad.push(id);
      }
    }
    if (idsToLoad.length === 0) {
      return;
    }

    for (const id of idsToLoad) {
      this.attemptedWidgetModuleIds_.add(id);
      this.loadingWidgetModuleIds_.add(id);
    }

    let loadedModules: Array<Module|null>;
    try {
      loadedModules = await Promise.all(idsToLoad.map(id => {
        return ModuleRegistry.getInstance().initializeModuleById(
            id, this.modulesLoadTimeout_);
      }));
    } finally {
      for (const id of idsToLoad) {
        this.loadingWidgetModuleIds_.delete(id);
      }
    }

    if (!this.isConnected || !this.widgetPlatformState_) {
      return;
    }

    const latestState = this.widgetPlatformState_;
    const currentLoadedIds =
        new Set(this.moduleInstances_.map(instance => instance.descriptor.id));

    const newModuleInstances: ModuleInstance[] = [];
    const newlyLoadedIds: string[] = [];
    for (let i = 0; i < idsToLoad.length; i++) {
      const id = idsToLoad[i]!;
      const loadedModule = loadedModules[i];
      if (currentLoadedIds.has(id) || !loadedModule) {
        continue;
      }
      const instances = createModuleInstances(loadedModule);
      if (instances.length === 0) {
        continue;
      }
      newModuleInstances.push(...instances);
      newlyLoadedIds.push(id);
      currentLoadedIds.add(id);
    }

    if (newModuleInstances.length > 0) {
      const {sorted} = this.applyWidgetPlatformLayoutToInstances_(
          [...this.moduleInstances_, ...newModuleInstances], latestState);
      this.moduleInstances_ = sorted;
      this.pageHandler_.onModulesLoadedWithData(newlyLoadedIds);
      const visibleInstances = this.moduleInstances_.filter(
          instance => !this.moduleDisabled_(instance));
      recordSmallCount(
          'NewTabPage.Modules.ReloadedModulesCount', visibleInstances.length);
      this.recordModuleLoadedWithModules_(
          /*onNtpLoad=*/ false, visibleInstances);
    }
  }

  /**
   * Initializes the module container by loading all currently enabled modules.
   * This method uses the `ModuleRegistry` to determine which modules to load
   * and is called only when the container is empty.
   */
  private async loadModules_(): Promise<void> {
    let modulesIdNames: ModuleIdName[];
    let modules: Module[];
    let modulesEligibleForRemoval: string[] = [];
    if (this.widgetPlatformEnabled_) {
      const [modulesIdNamesResponse, initialState, loadedModules] =
          await Promise.all([
            this.pageHandler_.getModulesIdNames(),
            WidgetPlatformProxy.getInstance().getState(),
            ModuleRegistry.getInstance().initializeWidgetPlatformModules(
                this.modulesLoadTimeout_),
          ]);
      modulesIdNames = modulesIdNamesResponse.data;
      this.availableModulesIds_ = new Set(modulesIdNames.map(m => m.id));
      for (const item of initialState.layout) {
        if (item.enabled) {
          this.attemptedWidgetModuleIds_.add(item.moduleId);
        }
      }
      modules = loadedModules;
    } else {
      const [modulesIdNamesResponse, modulesEligibleForRemovalResponse] =
          await Promise.all([
            this.pageHandler_.getModulesIdNames(),
            this.pageHandler_.getModulesEligibleForRemoval(),
          ]);
      modulesIdNames = modulesIdNamesResponse.data;
      modules = await ModuleRegistry.getInstance().initializeModulesHavingIds(
          modulesIdNames.map((m: ModuleIdName) => m.id),
          this.modulesLoadTimeout_);

      // We only want to remove modules that are both eligible for auto removal
      // and will currently load on the NTP. Otherwise, we postpone the auto
      // removal until the module is eligible to be loaded on the NTP.
      modulesEligibleForRemoval =
          modulesEligibleForRemovalResponse.moduleIds.filter(
              id => modules.some(module => module.descriptor.id === id));
    }

    if (modules.length > 0) {
      this.pageHandler_.onModulesLoadedWithData(
          modules.map(module => module.descriptor.id)
              .filter(id => !modulesEligibleForRemoval.includes(id)));

      this.moduleInstances_ = modules
                                  .map(module => {
                                    return createModuleInstances(module);
                                  })
                                  .flat();

      this.handleModulesAutoRemoval_(modulesEligibleForRemoval);
    }
    if (this.widgetPlatformEnabled_ && this.isConnected) {
      this.initialWidgetPlatformLoadComplete_ = true;
      if (this.widgetPlatformState_) {
        this.applyWidgetPlatformState_(this.widgetPlatformState_);
      }
    }
    this.recordInitialLoadMetrics_(modules, modulesIdNames);
    this.dispatchEvent(new CustomEvent<number|null>(
        'modules-loaded', {detail: modules.length}));
  }

  private recordInitialLoadMetrics_(
      modules: Module[], modulesIdNames: ModuleIdName[]) {
    recordSmallCount('NewTabPage.Modules.LoadedModulesCount', modules.length);
    modulesIdNames.forEach(({id}) => {
      recordBoolean(
          `NewTabPage.Modules.EnabledOnNTPLoad.${id}`,
          !this.disabledModules_.all &&
              !this.disabledModules_.ids.includes(id));
    });
    recordSmallCount(
        'NewTabPage.Modules.InstanceCount', this.moduleInstances_.length);
    recordBoolean(
        'NewTabPage.Modules.VisibleOnNTPLoad', !this.disabledModules_.all);
    this.recordModuleLoadedWithModules_(/*onNtpLoad=*/ true);
  }

  private recordModuleLoadedWithModules_(
      onNtpLoad: boolean,
      moduleInstances: ModuleInstance[] = this.moduleInstances_) {
    const moduleDescriptorIds =
        [...new Set(moduleInstances.map(instance => instance.descriptor.id))];

    const histogramBase = onNtpLoad ? 'NewTabPage.Modules.LoadedWith' :
                                      'NewTabPage.Modules.ReloadedWith';

    for (const moduleDescriptorId of moduleDescriptorIds) {
      moduleDescriptorIds.forEach(id => {
        if (id !== moduleDescriptorId) {
          recordSparseValueWithPersistentHash(
              `${histogramBase}.${moduleDescriptorId}`, id);
        }
      });
    }
  }

  private recordModuleAutoRemovalMetrics_(
      moduleIds: string[], disabled: boolean) {
    const histogramBase = disabled ? 'NewTabPage.Modules.AutoRemoval' :
                                     'NewTabPage.Modules.AutoRemovalUndone';

    recordOccurrence(histogramBase);
    for (const moduleId of moduleIds) {
      recordSparseValueWithPersistentHash(`${histogramBase}ModuleId`, moduleId);
    }
  }

  /**
   * Handles the the auto-removal of stale modules, which are defined as modules
   * that have not been interacted with by the user within a certain period of
   * time. The removal is undone if the user clicks on the undo button in the
   * toast.
   *
   * Due to the asynchronous nature of module loading, it is possible for the
   * modules to be loaded before the auto-removal is processed by the browser.
   * Therefore, pending modules are added to a pending list, and removed after
   * the browser has processed the auto-removal during the `setDisabledModules`
   * callback.
   *
   * @param moduleIds - An array of module ids that have been auto-removed.
   */
  private handleModulesAutoRemoval_(moduleIds: string[]) {
    if (moduleIds.length > 0) {
      const isSingleModuleRemoval = moduleIds.length === 1;
      const undoToastMessage = isSingleModuleRemoval ?
          loadTimeData.getString('moduleInactivityRemovalMsg') :
          loadTimeData.getString('modulesInactivityRemovalMsg');

      this.pendingAutoRemovedModules_ = moduleIds;
      this.pageHandler_.setModulesDisabled(
          moduleIds, /*disabled=*/ true, /*is_user_action=*/ false);
      this.recordModuleAutoRemovalMetrics_(moduleIds, /*disabled=*/ true);
      this.fire('modules-auto-removed', {
        message: undoToastMessage,
        undo: () => {
          this.pageHandler_.setModulesDisabled(
              moduleIds, /*disabled=*/ false, /*is_user_action=*/ true);
          this.recordModuleAutoRemovalMetrics_(moduleIds, /*disabled=*/ false);
        },
      });
    }
  }

  /**
   * Manages the reloading of modules within the container based on
   * updates to the disabled modules list.
   *
   * Subsequent calls handle potential reloads. Newly enabled modules are
   * queued and loaded individually. The user does not see these modules until
   * the entire container is reloaded after all queued modules have been loaded.
   *
   * @param disabledModules - An object containing the current list of disabled
   * module ids.
   */
  private async handleModuleEnablement_(
      disabledModules: {all: boolean, ids: string[]}): Promise<void> {
    if (this.moduleLoadPromise_) {
      await this.moduleLoadPromise_;
    }

    if (!this.availableModulesIds_) {
      const modulesIdNames = (await this.pageHandler_.getModulesIdNames()).data;
      // TODO(crbug.com/385174675): Set |this.availableModulesIds_| in
      // |this.loadModules_()| when Microsoft modules are enabled ToT, as this
      // experimental behavior is currently gated to the Microsoft modules.
      this.availableModulesIds_ = new Set(modulesIdNames.map((m) => m.id));
    }

    const disabledModuleIds = disabledModules.ids;
    const newlyEnabledModuleIds = [...this.availableModulesIds_.difference(
        new Set(disabledModuleIds.concat(
            this.moduleInstances_.map((m) => m.descriptor.id))))];
    if (newlyEnabledModuleIds.length === 0) {
      return;
    }
    // Load modules one by one until the queue is empty.
    const newModuleInstances: ModuleInstance[] = [];
    while (newlyEnabledModuleIds.length > 0) {
      const moduleId = newlyEnabledModuleIds.shift()!;
      const module = await ModuleRegistry.getInstance().initializeModuleById(
          moduleId, this.modulesLoadTimeout_);
      if (module) {
        newModuleInstances.push(...createModuleInstances(module));
      }
    }

    if (newModuleInstances.length > 0) {
      newModuleInstances.push(...this.moduleInstances_);
      const orderedIds = (await this.pageHandler_.getModulesOrder()).moduleIds;
      if (orderedIds && orderedIds.length > 0) {
        newModuleInstances.sort((a, b) => {
          const aId = a.descriptor.id;
          const bId = b.descriptor.id;
          const aHasOrder = orderedIds.includes(aId);
          const bHasOrder = orderedIds.includes(bId);
          if (aHasOrder && bHasOrder) {
            return orderedIds.indexOf(aId) - orderedIds.indexOf(bId);
          }
          return +bHasOrder - +aHasOrder;
        });
      }

      this.moduleInstances_ = newModuleInstances;
      recordSmallCount(
          'NewTabPage.Modules.ReloadedModulesCount',
          this.moduleInstances_.length);
      this.recordModuleLoadedWithModules_(/*onNtpLoad=*/ false);
    }
  }

  private computeAvailableWidth_(containerWidth: number): number {
    return Math.min(containerWidth - 2 * MARGIN_WIDTH, this.containerMaxWidth_);
  }

  private updateContainerAndChildrenStyles_(availableWidth: number) {
    const visibleModuleInstances = this.disabledModules_.all ?
        [] :
        this.moduleInstances_.filter(
            instance =>
                !this.disabledModules_.ids.includes(instance.descriptor.id));

    this.modulesShownToUser = visibleModuleInstances.length !== 0;
    if (this.widgetPlatformEnabled_ || visibleModuleInstances.length === 0) {
      return;
    }

    this.style.setProperty('--container-max-width', `${availableWidth}px`);

    const clamp = (min: number, val: number, max: number) =>
        Math.max(min, Math.min(val, max));
    const rowMaxInstanceCount = clamp(
        1,
        Math.floor(
            (availableWidth + CONTAINER_GAP_WIDTH) /
            (CONTAINER_GAP_WIDTH + SUPPORTED_MODULE_WIDTHS[0]!.value)),
        this.maxColumnCount_);

    let index = 0;
    while (index < visibleModuleInstances.length) {
      const instances =
          visibleModuleInstances.slice(index, index + rowMaxInstanceCount);
      let namedWidth = SUPPORTED_MODULE_WIDTHS[0]!;
      for (let i = 1; i < SUPPORTED_MODULE_WIDTHS.length; i++) {
        const moduleWidth = SUPPORTED_MODULE_WIDTHS[i];
        assert(moduleWidth);
        if (Math.floor(
                (availableWidth -
                 (CONTAINER_GAP_WIDTH * (instances.length - 1))) /
                moduleWidth.value) < instances.length) {
          break;
        }
        namedWidth = moduleWidth;
      }

      instances.slice(0, instances.length).forEach(instance => {
        // The `format` attribute is leveraged by modules whose layout should
        // change based on the available width.
        instance.element.setAttribute('format', namedWidth.name);
        instance.element.style.width = `${namedWidth.value}px`;
      });

      index += instances.length;
    }
  }

  private getModuleWrapperFromEvent_(e: Event): ModuleWrapperElement {
    const wrapper = e.composedPath().find(el => {
      return el instanceof HTMLElement && el.tagName === 'NTP-MODULE-WRAPPER';
    }) as ModuleWrapperElement |
        undefined;
    assert(wrapper);
    return wrapper;
  }

  protected onDisableModule_(e: DisableModuleEvent) {
    const moduleWrapper = this.getModuleWrapperFromEvent_(e);
    const module = moduleWrapper.module;
    assert(module);
    const id = module.descriptor.id;
    const restoreCallback = e.detail.restoreCallback;
    this.undoData_ = {
      message: e.detail.message,
      undo: () => {
        if (restoreCallback) {
          restoreCallback();
        }
        this.pageHandler_.setModulesDisabled(
            [id], /*disabled=*/ false, /*is_user_action=*/ true);
        recordSparseValueWithPersistentHash('NewTabPage.Modules.Enabled', id);
        recordSparseValueWithPersistentHash(
            'NewTabPage.Modules.Enabled.Toast', id);
      },
    };

    this.pageHandler_.setModulesDisabled(
        [id], /*disabled=*/ true, /*is_user_action=*/ true);
    this.$.undoToast.show();
    recordSparseValueWithPersistentHash(METRIC_NAME_MODULE_DISABLED, id);
    recordSparseValueWithPersistentHash(
        `${METRIC_NAME_MODULE_DISABLED}.ModuleRequest`, id);
  }

  /**
   * @param e Event notifying a module instance was dismissed. Contains the
   *     message to show in the toast.
   */
  protected onDismissModuleInstance_(e: DismissModuleInstanceEvent) {
    const wrapper = this.getModuleWrapperFromEvent_(e);
    const module = wrapper.module;
    assert(module);
    const index = this.moduleInstances_.indexOf(module);
    assert(index !== -1);
    this.moduleInstances_ = this.moduleInstances_.toSpliced(index, 1);

    const restoreCallback = e.detail.restoreCallback;
    this.undoData_ = {
      message: e.detail.message,
      undo: restoreCallback ?
          () => {
            this.moduleInstances_ =
                this.moduleInstances_.toSpliced(index, 0, module);
            restoreCallback();

            recordOccurrence('NewTabPage.Modules.Restored');
            recordOccurrence(
                `NewTabPage.Modules.Restored.${module.descriptor.id}`);
          } :
          undefined,
    };

    // Notify the user.
    this.$.undoToast.show();

    this.pageHandler_.onDismissModule(module.descriptor.id);
  }

  protected onWidgetOrderChanged_(e: WidgetOrderChangedEvent) {
    const orderIndex = new Map<string, number>();
    e.detail.moduleIds.forEach((id, index) => {
      if (!orderIndex.has(id)) {
        orderIndex.set(id, index);
      }
    });
    // Reorder only the listed modules, keeping every other (e.g. disabled)
    // module in its slot. The sort is stable, so multiple instances of the
    // same module keep their relative order.
    const ordered =
        this.moduleInstances_
            .filter(instance => orderIndex.has(instance.descriptor.id))
            .sort((a, b) => {
              return orderIndex.get(a.descriptor.id)! -
                  orderIndex.get(b.descriptor.id)!;
            });
    let orderedIndex = 0;
    this.moduleInstances_ = this.moduleInstances_.map(instance => {
      return orderIndex.has(instance.descriptor.id) ? ordered[orderedIndex++]! :
                                                      instance;
    });
    const movedIndex = e.detail.moduleIds.indexOf(e.detail.movedModuleId);
    if (movedIndex !== -1) {
      const insertBeforeModuleId = e.detail.moduleIds[movedIndex + 1] ?? null;
      this.widgetPlatformHandler_.setWidgetPosition(
          e.detail.movedModuleId, insertBeforeModuleId);
    }
  }

  protected onWidgetResizeCommitted_(e: WidgetResizeCommittedEvent) {
    const moduleWrapper = this.getModuleWrapperFromEvent_(e);
    const module = moduleWrapper.module;
    assert(module);
    this.widgetPlatformHandler_.setWidgetSize(
        module.descriptor.id,
        {colSpan: e.detail.colSpan, rowSpan: e.detail.rowSpan});
  }

  protected onDismissModuleElement_(e: DismissModuleElementEvent) {
    const restoreCallback = e.detail.restoreCallback;
    this.undoData_ = {
      message: e.detail.message,
      undo: restoreCallback ?
          () => {
            restoreCallback();
          } :
          undefined,
    };

    // Notify the user.
    this.$.undoToast.show();
  }

  protected onTrailingSlotchange_(e: Event) {
    const slot = e.currentTarget as HTMLSlotElement;
    this.hasTrailingContent_ =
        slot.assignedElements({flatten: true}).length > 0;
  }

  protected onUndoButtonClick_() {
    if (!this.undoData_) {
      return;
    }

    // Restore to the previous state.
    this.undoData_.undo!();
    // Notify the user.
    this.$.undoToast.hide();
    this.undoData_ = null;
  }

  private onWindowKeydown_(e: KeyboardEvent) {
    let ctrlKeyPressed = e.ctrlKey;
    // <if expr="is_macosx">
    ctrlKeyPressed = ctrlKeyPressed || e.metaKey;
    // </if>
    if (ctrlKeyPressed && e.key === 'z') {
      this.onUndoButtonClick_();
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-modules': ModulesElement;
  }
}

customElements.define(ModulesElement.is, ModulesElement);
