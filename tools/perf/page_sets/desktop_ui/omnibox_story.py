# Copyright 2021 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import socket

import py_utils
from telemetry.core import exceptions
from telemetry.internal.actions.key_event import GetKey
from telemetry.internal.backends.chrome_inspector import (
  inspector_backend,
  inspector_websocket,
)
from telemetry.internal.browser import tab as tab_module

from page_sets.desktop_ui.browser_element_identifiers import kOmniboxElementId
from page_sets.desktop_ui.multitab_story import MultiTabStory
from page_sets.desktop_ui.ui_devtools_utils import (
  PLATFORM_ACCELERATOR,
  InputText,
  PressKey,
)

OMNIBOX_BENCHMARK_UMA = [
  'Omnibox.CharTypedToRepaintLatency',
  'Omnibox.CharTypedToRepaintLatency.ToPaint',
  'Omnibox.QueryTime2.0',
  'Omnibox.QueryTime2.1',
  'Omnibox.QueryTime2.2',
  'Omnibox.PaintTime',
]

WEBUI_TOOLBAR_URL = 'chrome://webui-toolbar.top-chrome/'

_KEY_INTERVAL_SECONDS = 0.1

# Telemetry's key_event._KEY_MAP uses 'Return'/'Esc', whereas Blink's
# KeyboardEvent.key (and ReadonlyOmniboxElement) expects W3C DOM key names.
_WEBUI_DOM_KEY_MAP = {
  'Return': 'Enter',
  'Esc': 'Escape',
}

# Look up the omnibox by ElementIdentifier via TrackedElementManager (mirroring
# the Views UI DevTools lookup and Kombucha's WebUI helpers) instead of
# hardcoding the toolbar's shadow DOM layout hierarchy.
_WEBUI_OMNIBOX_ELEMENT_EXPR = (
  'window._trackedElementManager'
  '?.getAllElementsWithNativeId("%s", true)[0]?.element ?? null'
  % kOmniboxElementId
)

_WEBUI_OMNIBOX_INPUT_EXPR = (
  '((el) => (el instanceof HTMLInputElement || '
  'el instanceof HTMLTextAreaElement) ? el : '
  "el?.shadowRoot?.querySelector('input, textarea') ?? null)"
  '(%s)' % _WEBUI_OMNIBOX_ELEMENT_EXPR
)

_IS_WEBUI_OMNIBOX_READY_JS = (
  '''
(() => {
  if (document.readyState !== 'complete' ||
      document.visibilityState !== 'visible') {
    return false;
  }
  const input = '''
  + _WEBUI_OMNIBOX_INPUT_EXPR
  + ''';
  if (!input) {
    return false;
  }
  const rect = input.getBoundingClientRect();
  return rect.width > 0 && rect.height > 0;
})()
'''
)

_SELECT_WEBUI_OMNIBOX_JS = (
  '''
(() => {
  const input = '''
  + _WEBUI_OMNIBOX_INPUT_EXPR
  + ''';
  if (input) {
    input.setSelectionRange(0, input.value.length);
  }
})()
'''
)

_FOCUS_AND_SELECT_WEBUI_OMNIBOX_JS = (
  '''
(() => {
  const input = '''
  + _WEBUI_OMNIBOX_INPUT_EXPR
  + ''';
  if (!input) {
    throw new Error('Could not find WebUI omnibox input element');
  }
  // Set selection before focus() so onInputFocus() reports the full selection
  // over Mojo instead of a collapsed caret that a browser state echo would
  // restore.
  input.setSelectionRange(0, input.value.length);
  input.focus();
  input.select();
})()
'''
)

_IS_WEBUI_POPUP_OPEN_JS = (
  '((el) => Boolean(el && '
  '(el.isPopupOpen ?? el.getRootNode()?.host?.isPopupOpen)))'
  '(%s)' % _WEBUI_OMNIBOX_ELEMENT_EXPR
)


class _ViewsOmniboxDriver:
  """Drives the native Views omnibox via UI DevTools."""

  def __init__(self, ui_devtools, node_id):
    self._devtools = ui_devtools
    self._node_id = node_id

  def __enter__(self):
    return self

  def __exit__(self, exc_type, exc_val, exc_tb):
    return False

  def FocusAndSelectAll(self):
    # UI DevTools dispatches directly to node_id without requiring Views focus.
    PressKey(self._devtools, self._node_id, 'A', PLATFORM_ACCELERATOR)

  def InputText(self, text):
    InputText(self._devtools, self._node_id, text)

  def PressKey(self, key_name):
    PressKey(self._devtools, self._node_id, key_name)


class _WebUIOmniboxDriver:
  """Drives the WebUI location bar omnibox via DevTools."""

  def __init__(self, browser):
    self._browser = browser
    self._inspector_backend = None
    self._tab = None
    self._action_runner = None

  def __enter__(self):
    browser_backend = self._browser.browser_backend

    # Telemetry's TabListBackend ignores chrome://webui-toolbar.top-chrome/, so
    # webui_utils.Inspect() cannot see it. Probe every matching context to skip
    # preloaded hidden spare toolbars.
    def _FindReadyToolbar():
      contexts = browser_backend.devtools_client.GetListOfInspectableContexts()
      for context in contexts:
        if not context.get('url', '').startswith(WEBUI_TOOLBAR_URL):
          continue
        if not context.get('webSocketDebuggerUrl') or not context.get('type'):
          continue
        backend = None
        connected = False
        try:
          backend = inspector_backend.InspectorBackend(
            browser_backend.devtools_client, context
          )
          tab = tab_module.Tab(
            backend, browser_backend.tab_list_backend, self._browser
          )
          if tab.EvaluateJavaScript(_IS_WEBUI_OMNIBOX_READY_JS):
            connected = True
            return backend, tab
        except (exceptions.Error, py_utils.TimeoutException):
          pass
        finally:
          if backend is not None and not connected:
            backend.Disconnect()
      return None

    self._inspector_backend, self._tab = py_utils.WaitFor(
      _FindReadyToolbar, timeout=10
    )
    self._action_runner = self._tab.action_runner
    return self

  def __exit__(self, exc_type, exc_val, exc_tb):
    if self._inspector_backend is not None:
      self._inspector_backend.Disconnect()
      self._inspector_backend = None
    self._tab = None
    self._action_runner = None
    return False

  def _BringToFront(self):
    try:
      res = self._inspector_backend._websocket.SyncRequest(
        {'method': 'Page.bringToFront'}, timeout=60
      )
    except (
      socket.error,
      inspector_websocket.WebSocketException,
      inspector_websocket.WebSocketDisconnected,
    ) as e:
      self._inspector_backend._ConvertExceptionFromInspectorWebsocket(e)
      raise
    if 'error' in res:
      raise exceptions.StoryActionError(
        'Page.bringToFront failed: %s' % res['error']
      )

  def FocusAndSelectAll(self):
    # Pre-select before bringing the toolbar to front in case #input is already
    # shadowRoot.activeElement and fires focus during Page.bringToFront.
    self._tab.ExecuteJavaScript(_SELECT_WEBUI_OMNIBOX_JS)
    # Focus the toolbar WebView in Views FocusManager across Aura and macOS so
    # WebUIReadOnlyOmnibox accepts focus and text input messages.
    self._BringToFront()
    self._tab.WaitForJavaScriptCondition('document.hasFocus()', timeout=10)
    self._tab.ExecuteJavaScript(_FOCUS_AND_SELECT_WEBUI_OMNIBOX_JS)

  def _DispatchKey(self, key_name):
    # Dispatch combined keyDown (with text) + keyUp instead of Telemetry's
    # KeyPressAction (rawKeyDown + char) so Blink skips text insertion whenever
    # keydown calls preventDefault() (e.g. Tab handling and inline autocomplete)
    # and ReadonlyOmniboxElement receives W3C DOM key names ('Enter').
    key_info = GetKey(key_name)
    if key_info is None:
      raise ValueError('No mapping for key: %s' % key_name)
    dom_key = _WEBUI_DOM_KEY_MAP.get(key_name, key_name)
    key_code, text = key_info
    self._tab.DispatchKeyEvent(
      key_event_type='keyDown',
      text=text,
      dom_key=dom_key,
      windows_virtual_key_code=key_code,
    )
    self._tab.DispatchKeyEvent(
      key_event_type='keyUp',
      dom_key=dom_key,
      windows_virtual_key_code=key_code,
    )
    self._action_runner.Wait(_KEY_INTERVAL_SECONDS)

  def InputText(self, text):
    for ch in text:
      self._DispatchKey(ch)

  def PressKey(self, key_name):
    if key_name in ('ArrowDown', 'ArrowUp', 'Tab'):
      # Wait for autocomplete results so ReadonlyOmniboxElement does not let Tab
      # blur the input and arrow keys navigate populated suggestions.
      self._tab.WaitForJavaScriptCondition(_IS_WEBUI_POPUP_OPEN_JS, timeout=10)
    self._DispatchKey(key_name)


class OmniboxStory(MultiTabStory):
  """Base class for omnibox stories"""

  URL_LIST = ['about:blank']
  # URL must be set to an external link in order to trigger a WPR download.
  URL = 'https://google.com'
  WAIT_FOR_NETWORK_QUIESCENCE = False

  def GetOmniboxNodeID(self):
    """Returns the Views omnibox UI DevTools node ID (Views-only).

    Kept for OmniboxAIModePopupStory; new stories should use ConnectToOmnibox.
    """
    return self._devtools.QueryNodes('id:%s' % kOmniboxElementId)[0]

  def ConnectToOmnibox(self, action_runner):
    """Returns a context-manager driver for the active Views or WebUI omnibox.

    Callers must invoke FocusAndSelectAll() before InputText() or PressKey().
    """
    nodes = self._devtools.QueryNodes('id:%s' % kOmniboxElementId)
    if nodes:
      return _ViewsOmniboxDriver(self._devtools, nodes[0])
    return _WebUIOmniboxDriver(action_runner.tab.browser)

  def WillStartTracing(self, chrome_trace_config):
    super(OmniboxStory, self).WillStartTracing(chrome_trace_config)
    chrome_trace_config.EnableUMAHistograms(*OMNIBOX_BENCHMARK_UMA)


class OmniboxStorySearch(OmniboxStory):
  NAME = 'omnibox:search'

  def RunPageInteractions(self, action_runner):
    with self.ConnectToOmnibox(action_runner) as omnibox:
      omnibox.FocusAndSelectAll()
      # |InputText| will enter each character in the string one at a time, so
      # this will test multiple cycles of suggestion generation and drawing.
      omnibox.InputText('food near me')
      omnibox.PressKey('ArrowDown')
      omnibox.PressKey('ArrowDown')
      omnibox.PressKey('Return')
    action_runner.Wait(3)


class OmniboxStoryPedal(OmniboxStory):
  NAME = 'omnibox:pedal'

  def RunPageInteractions(self, action_runner):
    with self.ConnectToOmnibox(action_runner) as omnibox:
      omnibox.FocusAndSelectAll()
      omnibox.InputText('open incognito window')
      omnibox.PressKey('Tab')
      omnibox.PressKey('Return')
    action_runner.Wait(3)


class OmniboxStoryScopedSearch(OmniboxStory):
  NAME = 'omnibox:scoped_search'

  def RunPageInteractions(self, action_runner):
    with self.ConnectToOmnibox(action_runner) as omnibox:
      omnibox.FocusAndSelectAll()
      omnibox.InputText('google.com')
      omnibox.PressKey('Tab')
      omnibox.InputText('food near me')
      omnibox.PressKey('Return')
    action_runner.Wait(3)
