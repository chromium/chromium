// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, session, dp} = await testRunner.startBlank(
      'Tests Page.setInterceptFileChooserDialog({mode}) ' +
      'and Page.handleFileChooser');

  const isWin =
      await session.evaluate(() => navigator.platform.startsWith('Win'));
  const sep = isWin ? '\\' : '/';
  const testFileUrl =
      new URL(new URL(window.location.href).searchParams.get('test'));
  const file1Path = isWin ?
      decodeURIComponent(testFileUrl.pathname.slice(1)).replaceAll('/', '\\') :
      decodeURIComponent(testFileUrl.pathname);
  const dirPath = file1Path.substring(0, file1Path.lastIndexOf(sep));
  const file2Path = dirPath + sep + 'handle-file-chooser-expected.txt';
  const missingFilePath = dirPath + sep + 'non-existent-file.txt';
  const missingDirFilePath =
      dirPath + sep + 'non-existent-dir' + sep + 'save.txt';
  const fallbackFilePath = dirPath.substring(0, dirPath.lastIndexOf(sep)) +
      sep + 'resources' + sep + 'blank.html';

  // Set a fallback factory in WebTestControlHost so that disabling interception
  // does not open a native OS modal dialog on macOS/Windows.
  await session.evaluateAsync(
      path => internals.setSelectFileDialogResult([path]), fallbackFilePath);

  async function setIntercept(params, targetDp = dp) {
    const res = await targetDp.Page.setInterceptFileChooserDialog(params);
    if (res.error) {
      testRunner.log('FAIL setInterceptFileChooserDialog: ' +
                     res.error.message);
    }
    return res;
  }

  async function handleChooser(params, targetDp = dp) {
    const res = await targetDp.Page.handleFileChooser(params);
    if (res.error) {
      testRunner.log('FAIL handleFileChooser: ' + res.error.message);
    }
    return res;
  }

  await setIntercept({enabled: true, mode: 'handle'});

  async function triggerInput(attrs = {}) {
    await session.evaluateAsyncWithUserGesture(() => {});
    return session.evaluateAsync(async (attrs) => {
      return await new Promise(resolve => {
        const input = document.createElement('input');
        input.type = 'file';
        Object.assign(input, attrs);
        input.addEventListener('change', () => {
          resolve({
            event: 'change',
            files: Array.from(input.files, f => f.name).sort(),
          });
        });
        input.addEventListener('cancel', () => resolve({event: 'cancel'}));
        input.click();
      });
    }, attrs);
  }

  async function triggerPicker(method, options, targetSession = session) {
    await targetSession.evaluateAsyncWithUserGesture(() => {});
    return targetSession.evaluateAsync(async ({method, options}) => {
      try {
        const res = await window[method](options);
        return Array.isArray(res) ?
            res.map(h => ({name: h.name, kind: h.kind})) :
            {name: res.name, kind: res.kind};
      } catch (e) {
        return {error: e.name};
      }
    }, {method, options});
  }

  async function openAndHandle(triggerFn, handleParams, targetDp = dp) {
    const eventPromise = targetDp.Page.onceFileChooserOpened();
    const triggerPromise = triggerFn();
    const event = await eventPromise;
    const response = await handleChooser({
      requestId: event.params.requestId,
      ...handleParams,
    },
                                         targetDp);
    return {event, response, result: await triggerPromise};
  }

  testRunner.runTestSuite([
    async function testAcceptOpenFilePicker() {
      const {event, result} = await openAndHandle(
          () => triggerPicker('showOpenFilePicker', {multiple: false}),
          {action: 'accept', paths: [file1Path]});
      testRunner.log('open picker event mode=' + event.params.mode +
                     ' type=' + event.params.type +
                     ' hasBackendNodeId=' + ('backendNodeId' in event.params) +
                     ' hasRequestId=' + Boolean(event.params.requestId));
      testRunner.log('open picker result: ' + JSON.stringify(result));
    },

    async function testAcceptMultipleOpenFilePicker() {
      const {event, result} = await openAndHandle(
          () => triggerPicker('showOpenFilePicker', {multiple: true}),
          {action: 'accept', paths: [file1Path, file2Path]});
      testRunner.log('multi picker event mode=' + event.params.mode +
                     ' type=' + event.params.type);
      testRunner.log('multi picker result: ' + JSON.stringify(result));
    },

    async function testAcceptDirectoryPicker() {
      const {event, result} =
          await openAndHandle(() => triggerPicker('showDirectoryPicker'),
                              {action: 'accept', paths: [dirPath]});
      testRunner.log('dir picker event mode=' + event.params.mode +
                     ' type=' + event.params.type);
      testRunner.log('dir picker result: ' + JSON.stringify(result));

      const trailing =
          await openAndHandle(() => triggerPicker('showDirectoryPicker'),
                              {action: 'accept', paths: [dirPath + sep]});
      testRunner.log('dir picker trailing separator result: ' +
                     JSON.stringify(trailing.result));
    },

    async function testAcceptPathWithOtherSeparators() {
      const respelledPath =
          isWin ? file1Path.replaceAll('\\', '/') : '/' + file1Path;
      const {result} = await openAndHandle(
          () => triggerPicker('showOpenFilePicker', {multiple: false}),
          {action: 'accept', paths: [respelledPath]});
      testRunner.log('path with other separators result: ' +
                     JSON.stringify(result));
    },

    async function testSaveFilePickerType() {
      const {event, result} = await openAndHandle(
          () => triggerPicker('showSaveFilePicker'), {action: 'cancel'});
      testRunner.log('save picker event mode=' + event.params.mode +
                     ' type=' + event.params.type);
      testRunner.log('save picker result: ' + JSON.stringify(result));
    },

    async function testPathAndDialogTypeValidation() {
      const cases = [
        [
          'multiple paths on single picker',
          () => triggerPicker('showOpenFilePicker', {multiple: false}),
          [file1Path, file2Path],
        ],
        [
          'missing file on open picker',
          () => triggerPicker('showOpenFilePicker', {multiple: false}),
          [missingFilePath],
        ],
        [
          'directory path on open picker',
          () => triggerPicker('showOpenFilePicker', {multiple: false}),
          [dirPath],
        ],
        [
          'file path on directory picker',
          () => triggerPicker('showDirectoryPicker'),
          [file1Path],
        ],
        [
          'missing parent on save picker',
          () => triggerPicker('showSaveFilePicker'),
          [missingDirFilePath],
        ],
        [
          'trailing separator on save picker',
          () => triggerPicker('showSaveFilePicker'),
          [dirPath + sep + 'new-save.txt' + sep],
        ],
      ];
      for (const [label, triggerFn, paths] of cases) {
        const {result} =
            await openAndHandle(triggerFn, {action: 'accept', paths});
        testRunner.log(label + ': ' + JSON.stringify(result));
      }
    },

    async function testCancelOpenFilePicker() {
      const {result} = await openAndHandle(
          () => triggerPicker('showOpenFilePicker', {multiple: false}),
          {action: 'cancel', paths: [file1Path]});
      testRunner.log('cancel picker result: ' + JSON.stringify(result));
    },

    async function testInputFileSingleMultipleCancelAndDirectory() {
      const single = await openAndHandle(
          () => triggerInput(), {action: 'accept', paths: [file1Path]});
      testRunner.log(
          'input single event mode=' + single.event.params.mode +
          ' type=' + single.event.params.type +
          ' hasBackendNodeId=' + ('backendNodeId' in single.event.params));
      testRunner.log('input single result: ' + JSON.stringify(single.result));

      const multi = await openAndHandle(
          () => triggerInput({multiple: true}),
          {action: 'accept', paths: [file1Path, file2Path]});
      testRunner.log('input multiple event mode=' + multi.event.params.mode +
                     ' type=' + multi.event.params.type);
      testRunner.log('input multiple result: ' + JSON.stringify(multi.result));

      const canceled =
          await openAndHandle(() => triggerInput(), {action: 'cancel'});
      testRunner.log('input cancel result: ' + JSON.stringify(canceled.result));

      const dir =
          await openAndHandle(() => triggerInput({webkitdirectory: true}),
                              {action: 'accept', paths: [dirPath]});
      testRunner.log('input webkitdirectory mode=' + dir.event.params.mode +
                     ' type=' + dir.event.params.type);
      testRunner.log(
          'input webkitdirectory event=' + dir.result.event +
          ' hasSelf=' + dir.result.files.includes('handle-file-chooser.js'));
    },

    async function testLegacyAndInBrowserSwitchingAndNoDuplicateEvent() {
      // Simulate chromium-bidi configuring legacy unhandledPromptBehavior
      // first, then switching the same session to mode: 'handle'.
      await setIntercept({enabled: true, cancel: true});
      await setIntercept({enabled: true, mode: 'handle'});

      // Verify Page.enable({enableFileChooserOpenedEvent: true}) does not
      // double-fire Page.fileChooserOpened.
      await dp.Page.enable({enableFileChooserOpenedEvent: true});
      let openedCount = 0;
      const listener = () => openedCount++;
      dp.Page.onFileChooserOpened(listener);
      const {result} = await openAndHandle(
          () => triggerInput(), {action: 'accept', paths: [file1Path]});
      dp.Page.offFileChooserOpened(listener);
      testRunner.log('after legacy->inBrowser eventCount=' + openedCount +
                     ' result=' + JSON.stringify(result));

      // Switching back to legacy mode restores Blink interception.
      await setIntercept({enabled: true, cancel: true});
      const legacyEventPromise = dp.Page.onceFileChooserOpened();
      const legacyInputPromise = triggerInput();
      const legacyEvent = await legacyEventPromise;
      testRunner.log('switched back to legacy hasBackendNodeId=' +
                     ('backendNodeId' in legacyEvent.params) +
                     ' hasType=' + ('type' in legacyEvent.params) +
                     ' hasRequestId=' + ('requestId' in legacyEvent.params) +
                     ' result=' + JSON.stringify(await legacyInputPromise));

      // Disabling falls back to the underlying SelectFileDialog factory.
      await setIntercept({enabled: false});
      testRunner.log('disabled fallback result: ' +
                     JSON.stringify(await triggerPicker('showOpenFilePicker',
                                                        {multiple: false})));

      await setIntercept({enabled: true, mode: 'handle'});
    },

    async function testPerTargetIsolation() {
      const page2 = await testRunner.createPage();
      const session2 = await page2.createSession();
      const dp2 = session2.protocol;

      // An unconfigured target falls back to the underlying dialog factory and
      // does not emit Page.fileChooserOpened on the configured target.
      let target1Events = 0;
      const onTarget1Opened = () => target1Events++;
      dp.Page.onFileChooserOpened(onTarget1Opened);
      const unconfiguredResult = await triggerPicker(
          'showOpenFilePicker', {multiple: false}, session2);
      dp.Page.offFileChooserOpened(onTarget1Opened);
      testRunner.log(
          'unconfigured target2 result: ' + JSON.stringify(unconfiguredResult) +
          ' target1Events=' + target1Events);

      await setIntercept({enabled: true, mode: 'handle'}, dp2);

      const event1Promise = dp.Page.onceFileChooserOpened();
      const event2Promise = dp2.Page.onceFileChooserOpened();
      const picker1Promise =
          triggerPicker('showOpenFilePicker', {multiple: false});
      const picker2Promise =
          triggerPicker('showOpenFilePicker', {multiple: false}, session2);

      const [event1, event2] =
          await Promise.all([event1Promise, event2Promise]);
      await handleChooser({
        requestId: event1.params.requestId,
        action: 'accept',
        paths: [file1Path],
      });
      await handleChooser({
        requestId: event2.params.requestId,
        action: 'accept',
        paths: [file2Path],
      },
                          dp2);
      testRunner.log('target1 result: ' + JSON.stringify(await picker1Promise));
      testRunner.log('target2 result: ' + JSON.stringify(await picker2Promise));
    },

    async function testCancelMode() {
      await setIntercept({enabled: true, mode: 'cancel'});
      for (const [label, triggerFn] of [[
             'picker',
             () => triggerPicker('showOpenFilePicker', {multiple: false}),
           ],
                                        ['input', () => triggerInput()],
      ]) {
        const eventPromise = dp.Page.onceFileChooserOpened();
        const triggerPromise = triggerFn();
        const event = await eventPromise;
        testRunner.log('auto cancel ' + label +
                       ' hasRequestId=' + ('requestId' in event.params) +
                       ' result=' + JSON.stringify(await triggerPromise));
      }
      await setIntercept({enabled: true, mode: 'handle'});
    },

    async function testLifecycleCancellations() {
      // 1. Disabling interception cancels a pending <input> chooser.
      let opened = dp.Page.onceFileChooserOpened();
      let pending = triggerInput();
      await opened;
      await setIntercept({enabled: false});
      testRunner.log('cancel on disable interception: ' +
                     JSON.stringify(await pending));

      // 2. Page.disable() cancels a pending <input> chooser.
      await setIntercept({enabled: true, mode: 'handle'});
      opened = dp.Page.onceFileChooserOpened();
      pending = triggerInput();
      await opened;
      await dp.Page.disable();
      testRunner.log('cancel on Page.disable: ' +
                     JSON.stringify(await pending));

      // 3. Disconnecting the intercepting session cancels a pending FSA picker.
      const extraSession = await page.createSession();
      const extraDp = extraSession.protocol;
      await setIntercept({enabled: true, mode: 'handle'}, extraDp);
      opened = extraDp.Page.onceFileChooserOpened();
      pending = triggerPicker('showOpenFilePicker', {multiple: false});
      await opened;
      await extraSession.disconnect();
      testRunner.log('cancel on session disconnect: ' +
                     JSON.stringify(await pending));

      // 4. Navigating the page cancels a pending <input> chooser and frees the
      //    tab for future choosers.
      await setIntercept({enabled: true, mode: 'handle'});
      opened = dp.Page.onceFileChooserOpened();
      await session.evaluateAsyncWithUserGesture(() => {
        const input = document.createElement('input');
        input.type = 'file';
        input.click();
      });
      const navEvent = await opened;
      await session.navigate(testRunner.url('../resources/blank.html'));
      const afterNav = await dp.Page.handleFileChooser({
        requestId: navEvent.params.requestId,
        action: 'cancel',
      });
      testRunner.log('after navigation error: ' +
                     (afterNav.error ? afterNav.error.message : 'none'));

      const postNav = await openAndHandle(
          () => triggerInput(), {action: 'accept', paths: [file1Path]});
      testRunner.log('after navigation next input: ' +
                     JSON.stringify(postNav.result));
    },

    async function testIframeRemovalAndStaleRequestId() {
      const pt = await session.evaluate(() => {
        const iframe = document.createElement('iframe');
        iframe.id = 'chooser-iframe';
        iframe.style.cssText = 'width:200px;height:100px';
        document.body.appendChild(iframe);
        const input = iframe.contentDocument.createElement('input');
        input.type = 'file';
        input.style.cssText = 'width:150px;height:50px';
        iframe.contentDocument.body.appendChild(input);
        const ir = iframe.getBoundingClientRect();
        const r = input.getBoundingClientRect();
        return {
          x: Math.round(ir.left + r.left + 10),
          y: Math.round(ir.top + r.top + 10),
        };
      });
      const opened = dp.Page.onceFileChooserOpened();
      for (const type of ['mousePressed', 'mouseReleased']) {
        await dp.Input.dispatchMouseEvent(
            {type, x: pt.x, y: pt.y, button: 'left', clickCount: 1});
      }
      const iframeEvent = await opened;
      await session.evaluate(
          () => document.getElementById('chooser-iframe').remove());
      const afterRemove = await dp.Page.handleFileChooser({
        requestId: iframeEvent.params.requestId,
        action: 'cancel',
      });
      testRunner.log('after iframe removal error: ' +
                     (afterRemove.error ? afterRemove.error.message : 'none'));

      const nextOpened = dp.Page.onceFileChooserOpened();
      const nextInput = triggerInput();
      const nextEvent = await nextOpened;
      const staleRes = await dp.Page.handleFileChooser({
        requestId: iframeEvent.params.requestId,
        action: 'accept',
        paths: [file2Path],
      });
      testRunner.log('stale requestId error: ' +
                     (staleRes.error ? staleRes.error.message : 'none'));
      await handleChooser({
        requestId: nextEvent.params.requestId,
        action: 'accept',
        paths: [file1Path],
      });
      testRunner.log('after iframe removal next input: ' +
                     JSON.stringify(await nextInput));
    },

    async function testErrors() {
      const cases = [
        ['no dialog', {action: 'cancel'}],
        ['empty paths', {action: 'accept', paths: []}],
        ['missing paths', {action: 'accept'}],
        ['relative path', {action: 'accept', paths: ['relative/file.txt']}],
        [
          'parent component',
          {action: 'accept', paths: [dirPath + sep + '..' + sep + 'a.txt']},
        ],
        [
          'current component',
          {action: 'accept', paths: [dirPath + sep + '.' + sep + 'a.txt']},
        ],
        ['null character', {action: 'accept', paths: [file1Path + '\0.txt']}],
        ['bad action', {action: 'bogus'}],
      ];
      for (const [label, params] of cases) {
        const res =
            await dp.Page.handleFileChooser({requestId: 'unknown', ...params});
        testRunner.log(label + ' error: ' + res.error.message);
      }
    },
  ]);
});
