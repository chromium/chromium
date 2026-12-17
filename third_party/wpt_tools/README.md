# W3C Web Platform Tests in Blink Web Tests

Design Doc: https://goo.gl/iXUaZd

This directory contains checked out and reduced code from web-platform-tests
(https://github.com/web-platform-tests/wpt/) required to run WPT tests as part
of Blink's test infrastructure and some maintenance/configuration code.

For licensing, see README.chromium

**

Files in this directory (non third-party)

README.chromium
===============
Parseable details on the project name, URL, license, etc.

README.md
=========
This file.

crowbar.txtpb, copy.bara.sky
============================
The Crowbar workflow that vendors `//third_party/wpt_tools/src/` from upstream.
`crowbar.txtpb` pins the upstream revision, and `copy.bara.sky` selects which
upstream files to keep. See "Rolling in WPT".

certs/
======
This directory contains a private key and a certificate of WPTServe, and files
for self-signed CA. By default, WPTServe generates these files using the
"openssl" command, but we check in pre-generated files to avoid "openssl"
dependency.

These certificates will expire in February 2033. Here is an instruction to
re-generate them:

1. Make sure the following commands are in $PATH.
 - base64
 - git
 - grep
 - openssl
 - sed
2. Run update_certs.py
3. Look at the "Not After" date in the output of the command, and update
  "February 2033" in this document and expiration_date in wptserve.py to new
  expiration date.
4. git commit
5. git cl upload, etc.

Rolling in WPT
==============

Crowbar autorolls `//third_party/wpt_tools/src/` and sends the roll CLs to
`OWNERS` for review. See the Crowbar documentation:
https://chromium.googlesource.com/chromium/src/+/main/docs/managing-third-party/crowbar-workflow.md

If a roll fails because it needs new upstream files, add them to
`origin_files` in `copy.bara.sky`. Prefer whole directories over individual
files. To check the result locally, run this from the `chromium/src/` directory
(the first run needs a one-time `crowbar setup`):

    crowbar build ./third_party/wpt_tools

Then add `--no-dry-run` to write the result into `//third_party/wpt_tools/src/`.

Prefer to fix problems upstream with a pull request. If you need a Chromium-only
change, add a patch under `//third_party/wpt_tools/patches/` (with `a/src/`
paths) and apply it in `copy.bara.sky`. Crowbar overwrites any other manual
change to `//third_party/wpt_tools/src/`.

Configuration
=============

Read instructions in WPT README:
https://github.com/web-platform-tests/wpt/blob/master/README.md

Also, check out the WPTServe Documentation
(https://web-platform-tests.org/tools/wptserve/docs/).

Note that editing /etc/hosts is not required for run_web_tests.py since
content_shell is invoked with flags to map all \*.test domains to 127.0.0.1.

Running web-platform-tests with enabled WPTServe on a local machine
===================================================================

WPTServe is now enabled by default in run_web_tests.py for tests that live in
web_tests/external/wpt.

WPTServe starts HTTP/S and WS/S servers as separate processes.

The content_shell used to run the tests will receive the URL of each test
(instead of a filename). The document root http://web-platform.test/ maps to
web_test/external/wpt. HTTPS tests are enabled by default.

Example run:

./tools/run_web_tests.py external/wpt
