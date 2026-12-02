// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Tests for the liblouis wasm wrapper, as seen from
 *    the JavaScript interface.
 */

// Include test fixture.
GEN_INCLUDE(['../../testing/chromevox_e2e_test_base.js']);

ChromeVoxLibLouisTest = class extends ChromeVoxE2ETest {
  /** @override */
  async setUpDeferred() {
    await super.setUpDeferred();

    this.liblouis = BrailleTranslatorManager.instance.getLibLouisForTest();
    await new Promise((resolve) => this.waitForLibLouisLoad(resolve));
  }

  async backTranslate(tableNames, buffer) {
    const translator = await this.liblouis.getTranslator(tableNames);
    return new Promise(resolve => translator.backTranslate(buffer, resolve));
  }

  async translate(tableNames, text, opt_formTypeMap) {
    const translator = await this.liblouis.getTranslator(tableNames);
    return new Promise(
        resolve => translator.translate(
            text, opt_formTypeMap || [], (...args) => resolve(args)));
  }

  async waitForLibLouisLoad(resolve) {
    if (this.liblouis.isLoaded()) {
      resolve()
    } else {
      setTimeout(() => this.waitForLibLouisLoad(resolve), 500);
    }
  }
};

function assertEqualsUint8Array(expected, actual) {
  const asArray = Array.from(new Uint8Array(actual));
  assertEqualsJSON(expected, asArray);
}

AX_TEST_F(
    'ChromeVoxLibLouisTest', 'TranslateComputerBraille', async function() {
      const [cells, textToBraille, brailleToText] =
          await this.translate('en-us-comp8.ctb', 'Hello!');
      assertEqualsUint8Array([0x53, 0x11, 0x07, 0x07, 0x15, 0x2e], cells);
      assertEqualsJSON([0, 1, 2, 3, 4, 5], textToBraille);
      assertEqualsJSON([0, 1, 2, 3, 4, 5], brailleToText);
    });

AX_TEST_F('ChromeVoxLibLouisTest', 'MAYBE_CheckAllTables', async function() {
  const tables = await new Promise(resolve => BrailleTable.getAll(resolve));
  for (const table of tables) {
    const translator = await this.liblouis.getTranslator(table.fileNames);
    assertNotEquals(
        null, translator,
        'Table ' + JSON.stringify(table) + ' should be valid');
  }
}, `
#if defined(MEMORY_SANITIZER)
#define MAYBE_CheckAllTables DISABLED_CheckAllTables
#else
#define MAYBE_CheckAllTables CheckAllTables
#endif
`);

AX_TEST_F(
    'ChromeVoxLibLouisTest', 'BackTranslateComputerBraille', async function() {
      const cells = new Uint8Array([0x53, 0x11, 0x07, 0x07, 0x15, 0x2e]);
      const text = await this.backTranslate('en-us-comp8.ctb', cells.buffer);
      assertEquals('Hello!', text);
    });

AX_TEST_F(
    'ChromeVoxLibLouisTest', 'TranslateGermanGrade2Braille', async function() {
      // This is one of the moderately large tables.
      const [cells, textToBraille, brailleToText] =
          await this.translate('de-g2.ctb', 'München');
      assertEqualsUint8Array([0x0d, 0x33, 0x1d, 0x39, 0x09], cells);
      assertEqualsJSON([0, 1, 2, 3, 3, 4, 4], textToBraille);
      assertEqualsJSON([0, 1, 2, 3, 5], brailleToText);
    });

AX_TEST_F(
    'ChromeVoxLibLouisTest', 'TranslateSpaceIsNotDropped', async function() {
      const [cells, textToBraille, brailleToText] =
          await this.translate('en-ueb-g2.ctb', ' ');
      assertEqualsUint8Array([0x0], cells);
    });

AX_TEST_F(
    'ChromeVoxLibLouisTest', 'BackTranslateGermanComputerBraille',
    async function() {
      const cells = new Uint8Array([0xb3]);
      const text = await this.backTranslate('de-de-comp8.ctb', cells.buffer);
      assertEquals('ü', text);
    });

AX_TEST_F(
    'ChromeVoxLibLouisTest',
    'BackTranslateUSEnglishGrade2PreservesTrailingSpace', async function() {
      // A full braille cell (dots 1-6) is 'for' when backtranslated.
      const cells = new Uint8Array([0b111111, 0]);
      const text = await this.backTranslate('en-ueb-g2.ctb', cells.buffer);
      assertNotEquals(null, text);
      assertEquals('for ', text);
    });

AX_TEST_F('ChromeVoxLibLouisTest', 'BackTranslateEmptyCells', async function() {
  const text =
      await this.backTranslate('de-de-comp8.ctb', new Uint8Array().buffer);
  assertNotEquals(null, text);
  assertEquals(0, text.length);
});

AX_TEST_F('ChromeVoxLibLouisTest', 'GetInvalidTranslator', async function() {
  console.log('Expecting an error from liblouis');
  const translator = await this.liblouis.getTranslator('nonexistant-table');
  assertEquals(null, translator);
});

AX_TEST_F('ChromeVoxLibLouisTest', 'KeyEventStaticData', async function() {
  const [cells, textToBraille, brailleToText] = await this.translate(
      'en-us-comp8.ctb', 'abcdefghijklmnopqrstuvwxyz 0123456789');
  // A-Z.
  const view = new Uint8Array(cells);
  for (let i = 0; i < 26; i++) {
    assertEquals(
        String.fromCharCode(i + 65),
        BrailleKeyEvent.brailleDotsToStandardKeyCode[view[i]]);
  }

  // 0-9.
  for (let i = 27; i < 37; i++) {
    assertEquals(
        String.fromCharCode(i + 21),
        BrailleKeyEvent.brailleDotsToStandardKeyCode[view[i]]);
  }
});

AX_TEST_F(
    'ChromeVoxLibLouisTest', 'TranslateGrade2FormTypes', async function() {
      assertEquals(0x0400, LibLouis.FormType.COMPUTER_BRAILLE);

      const wordCases = [
        {
          formType: LibLouis.FormType.PLAIN_TEXT,
          cells: [0x13, 0x11, 0x07, 0x07, 0x15],
          textToBraille: [0, 1, 2, 3, 4],
          brailleToText: [0, 1, 2, 3, 4],
        },
        {
          formType: LibLouis.FormType.ITALIC,
          cells: [0x28, 0x02, 0x13, 0x11, 0x07, 0x07, 0x15],
          textToBraille: [0, 3, 4, 5, 6],
          brailleToText: [0, 0, 0, 1, 2, 3, 4],
        },
        {
          formType: LibLouis.FormType.UNDERLINE,
          cells: [0x38, 0x02, 0x13, 0x11, 0x07, 0x07, 0x15],
          textToBraille: [0, 3, 4, 5, 6],
          brailleToText: [0, 0, 0, 1, 2, 3, 4],
        },
        {
          formType: LibLouis.FormType.BOLD,
          cells: [0x18, 0x02, 0x13, 0x11, 0x07, 0x07, 0x15],
          textToBraille: [0, 3, 4, 5, 6],
          brailleToText: [0, 0, 0, 1, 2, 3, 4],
        },
        {
          formType: LibLouis.FormType.COMPUTER_BRAILLE,
          cells: [0x13, 0x11, 0x07, 0x07, 0x15],
          textToBraille: [0, 1, 2, 3, 4],
          brailleToText: [0, 1, 2, 3, 4],
        },
      ];

      for (const testCase of wordCases) {
        const formTypeMap = new Array(5).fill(testCase.formType);
        const [cells, textToBraille, brailleToText] =
            await this.translate('en-ueb-g2.ctb', 'hello', formTypeMap);
        assertEqualsUint8Array(testCase.cells, cells);
        assertEqualsJSON(testCase.textToBraille, textToBraille);
        assertEqualsJSON(testCase.brailleToText, brailleToText);
      }

      // Mixed inline styles across words.
      const mixedText = 'bold italic under';
      const mixedFormTypeMap = [
        ...new Array(4).fill(LibLouis.FormType.BOLD),
        LibLouis.FormType.PLAIN_TEXT,
        ...new Array(6).fill(LibLouis.FormType.ITALIC),
        LibLouis.FormType.PLAIN_TEXT,
        ...new Array(5).fill(LibLouis.FormType.UNDERLINE),
      ];
      const [mixedCells] =
          await this.translate('en-ueb-g2.ctb', mixedText, mixedFormTypeMap);
      assertEqualsUint8Array(
          [
            0x18, 0x02, 0x03, 0x15, 0x07, 0x19, 0x00, 0x28, 0x02, 0x0a,
            0x1e, 0x01, 0x07, 0x0a, 0x09, 0x00, 0x38, 0x02, 0x10, 0x25,
          ],
          mixedCells);

      // Multi-word bold passage emits UEB passage opener (0x18, 0x36) and
      // terminator (0x18, 0x04).
      const passageText = 'a b c d e';
      const passageFormTypeMap =
          new Array(passageText.length).fill(LibLouis.FormType.BOLD);
      const [passageCells] = await this.translate(
          'en-ueb-g2.ctb', passageText, passageFormTypeMap);
      assertEqualsUint8Array(
          [
            0x18,
            0x36,
            0x01,
            0x00,
            0x30,
            0x03,
            0x00,
            0x30,
            0x09,
            0x00,
            0x30,
            0x19,
            0x00,
            0x30,
            0x11,
            0x18,
            0x04,
          ],
          passageCells);
    });

AX_TEST_F(
    'ChromeVoxLibLouisTest', 'TranslateComputerBrailleIgnoresFormTypes',
    async function() {
      const formTypes = [
        LibLouis.FormType.PLAIN_TEXT,
        LibLouis.FormType.ITALIC,
        LibLouis.FormType.UNDERLINE,
        LibLouis.FormType.BOLD,
        LibLouis.FormType.COMPUTER_BRAILLE,
      ];
      for (const formType of formTypes) {
        const formTypeMap = new Array(5).fill(formType);
        const [cells, textToBraille, brailleToText] =
            await this.translate('en-us-comp8.ctb', 'hello', formTypeMap);
        assertEqualsUint8Array([0x13, 0x11, 0x07, 0x07, 0x15], cells);
        assertEqualsJSON([0, 1, 2, 3, 4], textToBraille);
        assertEqualsJSON([0, 1, 2, 3, 4], brailleToText);
      }

      const mixedFormTypeMap = [
        ...new Array(4).fill(LibLouis.FormType.BOLD),
        LibLouis.FormType.PLAIN_TEXT,
        ...new Array(6).fill(LibLouis.FormType.ITALIC),
        LibLouis.FormType.PLAIN_TEXT,
        ...new Array(5).fill(LibLouis.FormType.UNDERLINE),
      ];
      const [mixedCells] = await this.translate(
          'en-us-comp8.ctb', 'bold italic under', mixedFormTypeMap);
      assertEqualsUint8Array(
          [
            0x03,
            0x15,
            0x07,
            0x19,
            0x00,
            0x0a,
            0x1e,
            0x01,
            0x07,
            0x0a,
            0x09,
            0x00,
            0x25,
            0x1d,
            0x19,
            0x11,
            0x17,
          ],
          mixedCells);
    });
