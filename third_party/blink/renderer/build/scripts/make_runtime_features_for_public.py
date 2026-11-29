#!/usr/bin/env python3
# Copyright 2022 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import make_runtime_features
import json5_generator
import template_expander


class WebRuntimeFeaturesWriter(make_runtime_features.BaseRuntimeFeatureWriter):
    file_basename = 'platform/web_runtime_features_base'

    def __init__(self, json5_file_path, output_dir):
        super(WebRuntimeFeaturesWriter, self).__init__(
            json5_file_path, output_dir
        )
        self._outputs = {
            (self.file_basename + '.h'): self.generate_header,
        }

    def _template_inputs(self):
        return {
            'features': self._features,
            'feature_sets': self._feature_sets(),
            'platforms': self._platforms(),
            'input_files': self._input_files,
            'origin_trial_controlled_features': self._origin_trial_features,
            'enterprise_policy_features': self._enterprise_policy_features,
            'unique_enterprise_policy_features': (
                self._unique_enterprise_policy_features
            ),
            'header_guard': self._header_guard,
        }

    @template_expander.use_jinja('templates/web_runtime_features_base.h.tmpl')
    def generate_header(self):
        return self._template_inputs()


class CommonFeaturesWriter(make_runtime_features.BaseRuntimeFeatureWriter):
    file_basename = 'common/features_generated'

    def __init__(self, json5_file_path, output_dir):
        super(CommonFeaturesWriter, self).__init__(json5_file_path, output_dir)
        self._outputs = {
            (self.file_basename + '.h'): self.generate_header,
        }

    def _template_inputs(self):
        return {
            'features': self._features,
            'feature_sets': self._feature_sets(),
            'platforms': self._platforms(),
            'input_files': self._input_files,
            'origin_trial_controlled_features': self._origin_trial_features,
            'enterprise_policy_features': self._enterprise_policy_features,
            'unique_enterprise_policy_features': (
                self._unique_enterprise_policy_features
            ),
            'header_guard': self._header_guard,
        }

    @template_expander.use_jinja('templates/features_generated.h.tmpl')
    def generate_header(self):
        return self._template_inputs()


class WebOriginTrialsWriter(make_runtime_features.BaseRuntimeFeatureWriter):
    file_basename = 'web/web_origin_trials'

    def __init__(self, json5_file_path, output_dir):
        super(WebOriginTrialsWriter, self).__init__(json5_file_path, output_dir)
        self._outputs = {
            (self.file_basename + '.h'): self.generate_header,
        }

    @template_expander.use_jinja('templates/web_origin_trials.h.tmpl')
    def generate_header(self):
        return {
            'features': self._features,
            'origin_trial_features': self._origin_trial_features,
            'input_files': self._input_files,
            'header_guard': self._header_guard,
        }


if __name__ == '__main__':
    json5_generator.Maker(WebRuntimeFeaturesWriter).main()
    json5_generator.Maker(CommonFeaturesWriter).main()
    json5_generator.Maker(WebOriginTrialsWriter).main()
