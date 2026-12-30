// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ComposeboxFile} from 'chrome://resources/cr_components/composebox/common.js';
import type {ComposeboxInputElement} from 'chrome://resources/cr_components/composebox/composebox_input.js';
import type {ComposeboxVoiceSearchElement, VoiceSearchError, VoiceSearchMetricType} from 'chrome://resources/cr_components/composebox/composebox_voice_search.js';
import type {InputState, InputTypeConfig, ModelConfig, SectionConfig, ToolConfig} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {ContextUploadStatus, InputType, ModelMode, ToolMode} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {UnguessableToken} from 'chrome://resources/mojo/mojo/public/mojom/base/unguessable_token.mojom-webui.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import type {TestComposeboxMixinElement} from './test_composebox_mixin.js';

export function createToolConfig(
    tool: ToolMode,
    override: Partial<Omit<ToolConfig, 'tool'>> = {}): ToolConfig {
  return Object.assign(
      {
        tool,
        disableActiveModelSelection: false,
        menuLabel: '',
        chipLabel: '',
        hintText: '',
        aimUrlParams: [],
        menuTooltip: '',
        chipA11yLabel: '',
        icon: 0,
      },
      override);
}

// TODO(crbug.com/452983498): This is a copy of MockInputState from
// searchbox_test_utils.ts to decouple composebox test builds from searchbox
// and the Desktop New Tab Page bundle, which cannot be built on Android yet.
// LINT.IfChange
export class MockInputState implements InputState {
  allowedTools: number[] = [];
  disabledTools: number[] = [];
  activeTool: number = 0;
  toolConfigs: ToolConfig[] = [
    {
      tool: ToolMode.kDeepSearch,
      hintText: 'Research anything',
      menuLabel: '',
      chipLabel: '',
      chipA11yLabel: '',
      disableActiveModelSelection: false,
      aimUrlParams: [],
      menuTooltip: '',
      icon: 0,
    },
    {
      tool: ToolMode.kImageGen,
      hintText: 'Describe your image',
      menuLabel: '',
      chipLabel: '',
      chipA11yLabel: '',
      disableActiveModelSelection: false,
      aimUrlParams: [],
      menuTooltip: '',
      icon: 0,
    },
    {
      tool: ToolMode.kCanvas,
      hintText: 'Create anything',
      menuLabel: '',
      chipLabel: '',
      chipA11yLabel: '',
      disableActiveModelSelection: false,
      aimUrlParams: [],
      menuTooltip: '',
      icon: 0,
    },
  ];
  toolsSectionConfig: SectionConfig|null = null;

  allowedModels: number[] = [];
  disabledModels: number[] = [];
  activeModel: number = 0;
  modelConfigs: ModelConfig[] = [];
  modelSectionConfig: SectionConfig|null = null;

  allowedInputTypes: number[] = [];
  disabledInputTypes: number[] = [];
  inputTypeConfigs: InputTypeConfig[] = [];
  maxInputsByType: {[key: number]: number} = {};
  maxTotalInputs: number = 0;
  willFulfillInAim: boolean = true;

  hintText: string = '';

  constructor(overrides?: Partial<InputState>) {
    Object.assign(this, overrides);
  }
}
// LINT.ThenChange(//chrome/test/data/webui/cr_components/searchbox/searchbox_test_utils.ts)

const THOUSANDTHS = 0.001;

/**
 * Asserts the computed style value for an element.
 * @param name The name of the style to assert.
 * @param expected The expected style value.
 */
export function assertStyle(element: Element, name: string, expected: string) {
  const actual = window.getComputedStyle(element).getPropertyValue(name).trim();
  assertEquals(expected, actual);
}

import type {WindowProxy} from 'chrome://resources/cr_components/composebox/window_proxy.js';

export class MockSpeechRecognition {
  voiceSearchInProgress: boolean = false;
  startCount: number = 0;
  onresult:
      ((this: MockSpeechRecognition,
        ev: SpeechRecognitionEvent) => void)|null = null;
  onend: (() => void)|null = null;
  onerror:
      ((this: MockSpeechRecognition,
        ev: SpeechRecognitionErrorEvent) => void)|null = null;
  onaudiostart: ((this: MockSpeechRecognition, ev: Event) => void)|null = null;
  onspeechstart: ((this: MockSpeechRecognition, ev: Event) => void)|null = null;
  onnomatch: ((this: MockSpeechRecognition, ev: Event) => void)|null = null;
  interimResults = true;
  continuous = false;
  constructor() {
    mockSpeechRecognition = this;
  }
  start() {
    this.voiceSearchInProgress = true;
    this.startCount++;
  }
  stop() {
    this.voiceSearchInProgress = false;
  }
  abort() {
    this.voiceSearchInProgress = false;
    this.onend!();
  }
}

export let mockSpeechRecognition: MockSpeechRecognition;

type Constructor<T> = new (...args: any[]) => T;
type Installer<T> = (instance: T) => void;

export function installMock<T extends object>(
    clazz: Constructor<T>, installer?: Installer<T>): T&TestMock<T> {
  installer = installer ||
      (clazz as unknown as {setInstance: Installer<T>}).setInstance;
  const mock = TestMock.fromClass(clazz);

  if (clazz.name === 'WindowProxy') {
    const windowProxy = mock as unknown as TestMock<WindowProxy>;
    windowProxy.setResultMapperFor('createSpeechRecognition', () => {
      return new MockSpeechRecognition() as unknown as SpeechRecognition;
    });
    windowProxy.setResultMapperFor('matchMedia', () => {
      return {
        matches: false,
        addListener() {},
        addEventListener() {},
        removeListener() {},
        removeEventListener() {},
      };
    });
  }

  installer(mock);
  return mock;
}

export function assertAlmostEquals(
    expected: number, actual: number, delta: number = THOUSANDTHS) {
  const diff = Math.abs(actual - expected);
  assertTrue(
      diff <= delta,
      `Mismatch in almostEquals. Expected ${expected} with delta: ${
          delta}. Got ${actual}\
       with diff ${diff}.`);
}

export function createValidInputState(): InputState {
  return new MockInputState({
    allowedModels: [ModelMode.kGeminiPro],
    allowedTools: [ToolMode.kDeepSearch],
    allowedInputTypes: [InputType.kBrowserTab],
    activeModel: ModelMode.kUnspecified,
    activeTool: ToolMode.kUnspecified,
    toolConfigs: [
      {
        tool: ToolMode.kDeepSearch,
        menuLabel: 'Deep Search',
        chipLabel: 'Deep Search',
        chipA11yLabel: '',
        hintText: 'Deep Search hint',
        disableActiveModelSelection: false,
        aimUrlParams: [],
        menuTooltip: '',
        icon: 0,
      },
    ],
    toolsSectionConfig: {header: ''},
    modelConfigs: [
      {
        model: ModelMode.kGeminiPro,
        menuLabel: 'Gemini Pro',
        hintText: 'Gemini Pro hint',
        aimUrlParams: [],
        menuTooltip: '',
        icon: 144,
      },
    ],
    modelSectionConfig: {
      header: 'Models',
    },
  });
}

import type {PageCallbackRouter as SearchboxPageCallbackRouter} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';

export type MockComposebox = Omit<
    TestComposeboxMixinElement,
    'transcript'|'inVoiceSearchMode'|'searchboxCallbackRouter'>&{
  inVoiceSearchMode: boolean,
  transcript: string,
  searchboxCallbackRouter: SearchboxPageCallbackRouter,
};

// Chose type extension instead of just making separate mock public interface.
// This is done to keep the rest of the class.
export type MockComposeboxVoiceSearch = Omit<
    ComposeboxVoiceSearchElement,
    'state_'|'voiceRecognition_'|'onFinalResult_'|'onCloseClick_'|'onEnd_'|
    'onTryAgainClick_'|'onLinkClick_'|'errorMessage_'|'voiceModeEndCleanup_'|
    'detailedError'|'onStopClick_'|'recordMetric_'|'onIdleTimeout_'|
    'onVoicePermissionPromptChanged_'>&{
  state_: number,
  metricSource_: string,
  voiceRecognition_: MockSpeechRecognition,
  errorMessage_: string,
  detailedError: VoiceSearchError | null,
  voiceModeEndCleanup_: () => void,
  onFinalResult_: (result: string, forceSubmit?: boolean) => void,
  onCloseClick_: () => void,
  onEnd_: () => void,
  onIdleTimeout_: () => void,
  onTryAgainClick_: (e: Event) => void,
  onLinkClick_: (e: Event) => void,
  onStopClick_: () => void,
  onVoicePermissionPromptChanged_:
      (isOpened: boolean, promptSize: {width: number, height: number}) => void,
  recordMetric_:
      (type: VoiceSearchMetricType, metricEnumValue: number, max: number) =>
          void,
};

export function disableTransitionsRecursively(
    root: HTMLElement|null|undefined) {
  if (!root) {
    return;
  }
  const queue: Array<HTMLElement|ShadowRoot> = [root];
  while (queue.length > 0) {
    const current = queue.shift()!;
    if (current instanceof HTMLElement) {
      current.style.transition = 'none';
      current.style.animation = 'none';
      current.style.animationDuration = '0s';
      current.style.transitionDuration = '0s';
      for (let i = 0; i < current.children.length; i++) {
        queue.push(current.children[i] as HTMLElement);
      }
      if (current.shadowRoot) {
        queue.push(current.shadowRoot);
      }
    } else if (current instanceof ShadowRoot) {
      const style = document.createElement('style');
      style.textContent = `
        * {
          transition: none !important;
          transition-duration: 0s !important;
          animation: none !important;
          animation-duration: 0s !important;
        }
      `;
      current.appendChild(style);
      for (let i = 0; i < current.children.length; i++) {
        queue.push(current.children[i] as HTMLElement);
      }
    }
  }
}

export function createFile(
    index: number, override: Partial<ComposeboxFile> = {}): ComposeboxFile {
  return Object.assign(
      {
        name: `file${index}.txt`,
        type: 'text/plain',
        inputType: InputType.kLensFile,
        objectUrl: null,
        dataUrl: null,
        uuid: {high: 0n, low: BigInt(index)} as unknown as UnguessableToken,
        status: ContextUploadStatus.kUploadSuccessful,
        url: null,
        tabId: null,
        isDeletable: true,
        iconName: null,
        supportsUnimodal: true,
      },
      override);
}

export function simulateUserTextInput(
    inputElement: ComposeboxInputElement, value: string): Promise<void> {
  inputElement.input = value;
  inputElement.fire('input-input');
  return microtasksFinished();
}

export function setSelectionOffset(input: HTMLElement, offset: number) {
  if (input instanceof HTMLTextAreaElement) {
    input.setSelectionRange(offset, offset);
    return;
  }
  const range = document.createRange();
  const sel = window.getSelection();
  if (sel) {
    const textNode = input.childNodes[0];
    if (textNode && textNode.nodeType === Node.TEXT_NODE) {
      range.setStart(textNode, offset);
      range.collapse(true);
      sel.removeAllRanges();
      sel.addRange(range);
    }
  }
}
