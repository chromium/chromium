(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Verifies that Translator.create() failures emit BuiltInAIIssue via ' +
      'Audits.issueAdded.');

  await dp.Audits.enable();

  await session.evaluateAsync(async () => {
    const {
      CanCreateTranslatorResult,
      CreateTranslatorError,
      TranslationManager,
      TranslationManagerReceiver,
    } =
        await import(
            '/gen/third_party/blink/public/mojom/on_device_translation/translation_manager.mojom.m.js');

    window.CanCreateTranslatorResult = CanCreateTranslatorResult;
    window.CreateTranslatorError = CreateTranslatorError;
    window.mockState = {
      availabilityResult: CanCreateTranslatorResult.kReadily,
      createError: CreateTranslatorError.kNotSupportedLanguage,
    };

    const impl = {
      async translationAvailable() {
        return {result: window.mockState.availabilityResult};
      },
      createTranslator(client) {
        client.onResult({error: window.mockState.createError}, null, null,
                        null);
      },
    };

    const receivers = [];
    const interceptor =
        new MojoInterfaceInterceptor(TranslationManager.$interfaceName);
    interceptor.oninterfacerequest = e => {
      const receiver = new TranslationManagerReceiver(impl);
      receiver.$.bindHandle(e.handle);
      receivers.push(receiver);
    };
    interceptor.start();
    window.translatorInterceptor = interceptor;
  });

  async function triggerAndLog(setupJs, targetLanguage) {
    const issuePromise = dp.Audits.onceIssueAdded(
        event => event.params.issue.code === 'BuiltInAIIssue');
    const isDomException = await session.evaluateAsync(`(async () => {
      ${setupJs}
      try {
        await Translator.create({
          sourceLanguage: 'en',
          targetLanguage: '${targetLanguage}',
        });
        return false;
      } catch (e) {
        return e instanceof DOMException;
      }
    })()
    //# sourceURL=built-in-ai-issue-translator-test.js`);
    if (!isDomException) {
      testRunner.log('Expected DOMException rejection.');
    }
    const issue = await issuePromise;
    testRunner.log(issue.params, 'Inspector issue: ');
  }

  // RejectUnavailable path from OnGotAvailability.
  await triggerAndLog(
      'window.mockState.availabilityResult = CanCreateTranslatorResult.kNoNotSupportedLanguage;',
      'zz');

  // Masked availability without user activation rejects via RejectUnavailable.
  await triggerAndLog(
      'window.mockState.availabilityResult = CanCreateTranslatorResult.kNoDataSaverEnabled;',
      'es');

  // OnResult error path from CreateTranslator.
  await triggerAndLog(
      'window.mockState.availabilityResult = CanCreateTranslatorResult.kReadily;' +
          'window.mockState.createError = CreateTranslatorError.kOffline;',
      'ja');

  await session.evaluate('window.translatorInterceptor.stop();');
  testRunner.completeTest();
})
