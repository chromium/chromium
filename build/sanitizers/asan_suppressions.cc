// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This file contains the default suppressions for AddressSanitizer.
// It should only be used under very limited circumstances such as suppressing
// a report caused by an interceptor call in a system-installed library.

#include "build/build_config.h"

#if defined(ADDRESS_SANITIZER)

// Please make sure the code below declares a single string variable
// kASanDefaultSuppressions which contains ASan suppressions delimited by
// newlines. Entries should look, for example, like:
//
//   // http://crbug.com/178677
//   "interceptor_via_lib:libsqlite3.so\n"
char kASanDefaultSuppressions[] =
#if BUILDFLAG(IS_MAC)
    // Suppress interceptor over-reads inside macOS's system
    // TextToSpeech.framework during AVSpeechSynthesizer initialization and
    // speech synthesis. https://crbug.com/586222678
    "interceptor_via_lib:^/System/Library/PrivateFrameworks/"
    "TextToSpeech.framework/Versions/A/TextToSpeech\n"
#endif
    // End of suppressions.
    // PLEASE READ ABOVE BEFORE ADDING NEW SUPPRESSIONS.
    "";  // Please keep this semicolon.

#endif  // ADDRESS_SANITIZER
