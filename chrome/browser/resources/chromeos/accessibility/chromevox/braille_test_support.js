// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * Test support bundle injected once into ChromeVox (MV2 or MV3) for C++
 * SpokenFeedbackBrailleTest browser tests. Hardware display simulation and
 * writeDots capture happen in C++ via ash::test::SpeechMonitor.
 */
class BrailleTestSupport {
  /** Waits for ChromeVox's initial braille translator to finish loading. */
  async init() {
    const imports = TestImportManager.getImports();
    while (!imports.BrailleTranslatorManager?.instance ||
           !imports.BrailleTranslatorManager.instance.getDefaultTranslator()) {
      await new Promise(r => setTimeout(r, 50));
    }
    chrome.test.sendScriptResult('done');
  }

  /**
   * Waits until BrailleDisplayManager receives the simulated display state from
   * SpeechMonitor's BrailleController implementation.
   * @param {number=} expectedColumns
   */
  async waitForDisplayReady(expectedColumns = 40) {
    const bdm = TestImportManager.getImports().BrailleDisplayManager.instance;
    for (let i = 0; i < 200; i++) {
      const state = bdm.getDisplayState();
      if (state.available && state.textColumnCount === expectedColumns) {
        chrome.test.sendScriptResult('done');
        return;
      }
      await new Promise(r => setTimeout(r, 50));
    }
    chrome.test.sendScriptResult(
        'ERROR: Timed out waiting for braille display state: ' +
        JSON.stringify(bdm.getDisplayState()));
  }

  /**
   * Switches ChromeVox to |tableId| and waits for the translator to compile.
   * @param {string} tableId
   */
  async setBrailleTable(tableId) {
    const imports = TestImportManager.getImports();
    const btm = imports.BrailleTranslatorManager.instance;
    const SettingsManager = imports.SettingsManager;
    if (btm.defaultTableId_ === tableId && btm.getDefaultTranslator()) {
      chrome.test.sendScriptResult('done');
      return;
    }
    if (SettingsManager.getString('brailleTable') === tableId) {
      await btm.refresh(tableId);
    } else {
      await new Promise(resolve => {
        const listener = () => {
          if (btm.defaultTableId_ === tableId && btm.getDefaultTranslator()) {
            resolve();
          }
        };
        btm.addChangeListener(listener);
        SettingsManager.set('brailleTable', tableId);
      });
    }
    if (!btm.getDefaultTranslator()) {
      chrome.test.sendScriptResult(
          'ERROR: Failed to load braille table: ' + tableId);
      return;
    }
    chrome.test.sendScriptResult('done');
  }

  /** Waits until BrailleInputHandler has an active IME input context. */
  async waitForImeReady() {
    const bih = TestImportManager.getImports().BrailleInputHandler.instance;
    for (let i = 0; i < 200 && (!bih.imeActive_ || !bih.inputContext); i++) {
      await new Promise(r => setTimeout(r, 50));
    }
    if (!bih.imeActive_ || !bih.inputContext) {
      chrome.test.sendScriptResult(
          'ERROR: BIH not ready: imeActive=' + bih.imeActive_ +
          ' inputContext=' + JSON.stringify(bih.inputContext));
      return;
    }
    chrome.test.sendScriptResult('done');
  }

  /**
   * Waits until BrailleInputHandler's uncommitted entry text equals |text|.
   * @param {string} expectedText
   */
  async waitForImeText(expectedText) {
    const bih = TestImportManager.getImports().BrailleInputHandler.instance;
    for (let i = 0;
         i < 200 && (!bih.entryState_ || bih.entryState_.text !== expectedText);
         i++) {
      await new Promise(r => setTimeout(r, 50));
    }
    if (!bih.entryState_ || bih.entryState_.text !== expectedText) {
      chrome.test.sendScriptResult(
          `ERROR: Expected BIH entryState "${expectedText}", got ` +
          JSON.stringify(bih.entryState_));
      return;
    }
    chrome.test.sendScriptResult('done');
  }

  /**
   * Verifies missing table lookups return null and empty-string translations
   * do not trap or return bogus success across live translators.
   */
  async verifyEdgeCaseTranslators() {
    const liblouis =
        TestImportManager.getImports()
            .BrailleTranslatorManager.instance.getLibLouisForTest();

    const missing = await liblouis.getTranslator('nonexistant-table');
    if (missing !== null) {
      chrome.test.sendScriptResult(
          'ERROR: Expected null translator for missing table');
      return;
    }

    for (const table of ['en-ueb-g2.ctb', 'en-nabcc.utb']) {
      const translator = await liblouis.getTranslator(table);
      if (!translator) {
        chrome.test.sendScriptResult(
            'ERROR: Expected valid translator for ' + table);
        return;
      }
      const cells = await new Promise(
          resolve => translator.translate('', 0, result => resolve(result)));
      if (cells !== null) {
        chrome.test.sendScriptResult(
            'ERROR: Expected null cells for empty string in ' + table);
        return;
      }
    }
    chrome.test.sendScriptResult('done');
  }
}

(async function() {
  globalThis.brailleTestSupport = new BrailleTestSupport();
  await globalThis.brailleTestSupport.init();
})();
