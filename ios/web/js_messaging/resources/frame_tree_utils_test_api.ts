// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {getChildTokenForElement} from '//ios/web/public/js_messaging/resources/frame_tree_utils.js';
import {CrWebApi, gCrWeb} from '//ios/web/public/js_messaging/resources/gcrweb.js';

const frameTreeUtilsTests = new CrWebApi('frame_tree_utils_tests');
gCrWeb.registerApi(frameTreeUtilsTests);
frameTreeUtilsTests.addFunction(
    'getChildTokenForElement', getChildTokenForElement);
