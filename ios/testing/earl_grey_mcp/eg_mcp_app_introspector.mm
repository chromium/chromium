// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/testing/earl_grey_mcp/eg_mcp_app_introspector.h"

#import <string>
#import <string_view>

#import "base/strings/sys_string_conversions.h"

namespace {

// Advances `pos` past a balanced group starting with `openChar` and ending with
// `closeChar`.
size_t SkipBalancedGroup(std::string_view text,
                         size_t pos,
                         char openChar,
                         char closeChar) {
  int depth = 0;
  while (pos < text.size()) {
    if (text[pos] == openChar) {
      ++depth;
    } else if (text[pos] == closeChar) {
      --depth;
      if (depth == 0) {
        return pos + 1;
      }
    }
    ++pos;
  }
  return text.size();
}

// Consumes a single Objective-C type token from `encoding` starting at `pos`
// and returns the index immediately following the type token.
size_t ConsumeSingleTypeToken(std::string_view encoding, size_t pos) {
  while (pos < encoding.size() && (encoding[pos] == 'r' ||   // const
                                   encoding[pos] == 'n' ||   // in
                                   encoding[pos] == 'N' ||   // inout
                                   encoding[pos] == 'o' ||   // out
                                   encoding[pos] == 'O' ||   // bycopy
                                   encoding[pos] == 'R' ||   // byref
                                   encoding[pos] == 'V' ||   // oneway
                                   encoding[pos] == '^')) {  // pointer
    ++pos;
  }
  if (pos >= encoding.size()) {
    return pos;
  }
  char ch = encoding[pos];
  if (ch == '{') {
    return SkipBalancedGroup(encoding, pos, '{', '}');
  }
  if (ch == '(') {
    return SkipBalancedGroup(encoding, pos, '(', ')');
  }
  if (ch == '[') {
    return SkipBalancedGroup(encoding, pos, '[', ']');
  }
  if (ch == '@') {
    ++pos;
    if (pos < encoding.size() && encoding[pos] == '?') {
      return pos + 1;
    }
    if (pos < encoding.size() && encoding[pos] == '"') {
      ++pos;
      while (pos < encoding.size() && encoding[pos] != '"') {
        ++pos;
      }
      return pos < encoding.size() ? pos + 1 : pos;
    }
    return pos;
  }
  return pos + 1;
}

}  // namespace

@implementation EGMCPAppIntrospector

#pragma mark - Public

+ (NSString*)sanitizeMethodTypeEncoding:(NSString*)rawEncoding {
  if (!rawEncoding.length) {
    return @"";
  }
  std::string input = base::SysNSStringToUTF8(rawEncoding);
  std::string output;
  output.reserve(input.size());
  size_t pos = 0;
  while (pos < input.size()) {
    if (input[pos] == '^' && pos + 1 < input.size() && input[pos + 1] == '{') {
      output += "^v";
      pos = SkipBalancedGroup(input, pos + 1, '{', '}');
      continue;
    }
    output.push_back(input[pos]);
    ++pos;
  }
  return base::SysUTF8ToNSString(output);
}

+ (NSArray<NSString*>*)splitMethodTypeEncoding:(NSString*)rawEncoding {
  NSMutableArray<NSString*>* tokens = [NSMutableArray array];
  if (!rawEncoding.length) {
    return tokens;
  }
  std::string input = base::SysNSStringToUTF8(rawEncoding);
  size_t pos = 0;
  while (pos < input.size()) {
    size_t nextPos = ConsumeSingleTypeToken(input, pos);
    if (nextPos <= pos) {
      break;
    }
    std::string_view tokenView =
        std::string_view(input).substr(pos, nextPos - pos);
    [tokens addObject:base::SysUTF8ToNSString(tokenView)];
    pos = nextPos;
    while (pos < input.size() && ((input[pos] >= '0' && input[pos] <= '9') ||
                                  input[pos] == '-' || input[pos] == '+')) {
      ++pos;
    }
  }
  return tokens;
}

@end
