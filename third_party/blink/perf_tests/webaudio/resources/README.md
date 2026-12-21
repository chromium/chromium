# WebAudio Perf Test Audio Files

## List of Test Files

### sfx.m4a
Copied from `//media/test/data/sfx.m4a` (short 0.3s 44.1 kHz mono AAC-LC clip,
14 packets). Used to measure per-call `decodeAudioData()` startup and
warm-codec latency.

### bear-audio-implicit-he-aac-v1.aac
Copied from `//media/test/data/bear-audio-implicit-he-aac-v1.aac` (~2.86s
24 kHz core / 48 kHz SBR stereo implicit HE-AAC v1 clip, 67 packets). Used to
measure multi-second HE-AAC decoding, SBR sample-rate refinement, and
concurrent `decodeAudioData()` bursts.
