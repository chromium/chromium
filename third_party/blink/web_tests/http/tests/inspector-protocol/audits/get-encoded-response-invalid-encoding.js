(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      'Tests that Audits.getEncodedResponse rejects an invalid encoding.');

  const response = await dp.Audits.getEncodedResponse(
      {requestId: 'unknown-request', encoding: 'invalid-encoding'});
  testRunner.log(response.error || response.result);

  testRunner.completeTest();
});
