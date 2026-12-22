Tests the legacy renderer-side DevTools Network lifecycle event path with
--disable-features=DevToolsNetworkEventsInBrowser (crbug.com/590592171).

DevToolsNetworkEventsInBrowser is enabled in
testing/variations/fieldtrial_testing_config.json, so base expectations reflect
the enabled behavior while this virtual suite keeps coverage for the default-off
C++ path during the Finch rollout.
