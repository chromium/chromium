# FedCmDelegation
This suite runs the tests in external/wpt/fedcm/fedcm-delegation/
with `--enable-features=EmailVerificationProtocol`.

The Email Verification Protocol identifies an issuer by a bare host name, so
the tests reach it on the default HTTPS port. Every test in that directory
therefore needs

```html
<meta name="pac" content="/fedcm/support/proxy.sub.pac">
```

which routes that port to the wpt test server.

Note: evt-basic.https.html relies on typing + blur, which was removed in crbug.com/592163527; it is marked [ Failure ] in TestExpectations under crbug.com/558631116 until WPT supports Autofill-triggered EVP.
