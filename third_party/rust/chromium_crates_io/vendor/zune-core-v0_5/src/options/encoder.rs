/*
 * Copyright (c) 2023.
 *
 * This software is free software;
 *
 * You can redistribute it or modify it under terms of the MIT, Apache License or Zlib license
 */

use crate::bit_depth::BitDepth;
use crate::colorspace::ColorSpace;

/// How hard the PNG encoder compresses the image data.
///
/// Each setting is a DEFLATE compression level in `zune-png` (from
/// `zune-inflate`), trading encoding speed for file size. The level also decides
/// how rows are filtered: `Fastest` and `Fast` use one cheap filter, `Balanced`
/// and `High` pick the best of the five PNG filters for each row, and
/// `NoCompression` does not filter.
///
/// For example, a 7680×4320 RGB photo (100 MB of pixels) encodes to about 10 MB
/// with `Fastest`, 7.1 MB with `Balanced` and 6.4 MB with `High`, which takes
/// about 7 times as long as `Balanced`.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub enum PngCompression {
    /// Store the data without compressing it (DEFLATE level 0). The fastest,
    /// with files about as large as the raw pixels.
    NoCompression,
    /// The fastest compression (DEFLATE level 1): one hash lookup per position.
    Fastest,
    /// Fast compression that finds more matches than `Fastest` (DEFLATE level 3).
    Fast,
    /// A balance of speed and size (DEFLATE level 6, the usual zlib default).
    #[default]
    Balanced,
    /// The smallest files, much slower (DEFLATE level 9).
    High
}
/// Encoder options that are flags
#[derive(Copy, Debug, Clone, Default)]
struct EncoderFlags {
    /// Whether JPEG images should be encoded as progressive images
    jpeg_encode_progressive: bool,
    /// Whether JPEG images should use optimized huffman tables
    jpeg_optimize_huffman:   bool,
    /// Whether to not preserve metadata across image transformations
    image_strip_metadata:    bool,
    /// png compression
    png_compression_level:   PngCompression,
    /// Whether the GIF encoder dithers images it has to reduce to 256 colors
    gif_dither:              bool
}

/// Options shared by some of the encoders in
/// the `zune-` family of image crates
#[derive(Debug, Copy, Clone)]
pub struct EncoderOptions {
    width:            usize,
    height:           usize,
    colorspace:       ColorSpace,
    quality:          u8,
    depth:            BitDepth,
    num_threads:      u8,
    effort:           u8,
    flags:            EncoderFlags,
    intensity_target: Option<f32>
}

impl Default for EncoderOptions {
    fn default() -> Self {
        Self {
            width:            0,
            height:           0,
            colorspace:       ColorSpace::RGB,
            quality:          80,
            depth:            BitDepth::Eight,
            num_threads:      4,
            effort:           4,
            flags:            EncoderFlags::default(),
            intensity_target: None
        }
    }
}

impl EncoderOptions {
    ///  Create  new encode options
    ///
    /// # Arguments
    ///  
    /// * `width`: Image width
    /// * `height`: Image height
    /// * `colorspace`:  Image colorspaces
    /// * `depth`: Image depth
    ///
    /// returns: EncoderOptions
    ///
    pub fn new(
        width: usize, height: usize, colorspace: ColorSpace, depth: BitDepth
    ) -> EncoderOptions {
        EncoderOptions {
            width,
            height,
            colorspace,
            depth,
            ..Default::default()
        }
    }
    /// Get the width for which the image will be encoded in
    pub const fn width(&self) -> usize {
        self.width
    }

    /// Get height for which the image will be encoded in
    ///
    /// returns: usize
    ///
    /// # Panics
    /// If height is zero
    pub fn height(&self) -> usize {
        assert_ne!(self.height, 0);
        self.height
    }
    /// Get the depth for which the image will be encoded in
    pub const fn depth(&self) -> BitDepth {
        self.depth
    }
    /// Get the quality for which the image will be encoded with
    ///
    ///  # Lossy
    /// - Higher quality means some images take longer to write and
    ///   have large file sizes but they look good (closer to lossless)
    ///
    /// - Lower quality means small images and low quality.
    ///
    /// # Lossless
    /// - High quality indicates more time is spent in making the file
    ///   smaller
    ///
    /// - Low quality indicates less time is spent in making the file bigger
    pub const fn quality(&self) -> u8 {
        self.quality
    }
    /// Get the colorspace for which the image will be encoded in
    pub const fn colorspace(&self) -> ColorSpace {
        self.colorspace
    }
    pub const fn effort(&self) -> u8 {
        self.effort
    }

    /// Set width for the image to be encoded
    pub fn set_width(mut self, width: usize) -> Self {
        self.width = width;
        self
    }

    /// Set height for the image to be encoded
    pub fn set_height(mut self, height: usize) -> Self {
        self.height = height;
        self
    }
    /// Set depth for the image to be encoded
    pub fn set_depth(mut self, depth: BitDepth) -> Self {
        self.depth = depth;
        self
    }
    /// Set quality of the image to be encoded
    ///
    /// Quality is clamped from 0..100
    ///
    /// Quality means different options depending on the encoder, see
    /// [get_quality](Self::quality)
    pub fn set_quality(mut self, quality: u8) -> Self {
        self.quality = quality.clamp(0, 100);
        self
    }
    /// Set colorspace for the image to be encoded
    pub fn set_colorspace(mut self, colorspace: ColorSpace) -> Self {
        self.colorspace = colorspace;
        self
    }
    /// Set the number of threads allowed for multithreaded encoding
    /// where supported
    ///
    /// Zero means use a single thread
    pub fn set_num_threads(mut self, threads: u8) -> Self {
        self.num_threads = threads;

        self
    }
    pub fn set_effort(mut self, effort: u8) -> Self {
        self.effort = effort;
        self
    }

    /// Return number of threads configured for multithreading
    /// where possible
    ///
    /// This is used for multi-threaded encoders,
    /// currently only jpeg-xl
    pub const fn num_threads(&self) -> u8 {
        self.num_threads
    }

    /// Set whether the encoder should remove metadata from the image
    ///
    /// When set to `true`, supported encoders will strip away metadata
    /// from the resulting image. If set to false, where supported, encoders
    /// will not remove metadata from images
    pub fn set_strip_metadata(mut self, yes: bool) -> Self {
        self.flags.image_strip_metadata = yes;
        self
    }
    /// Whether or not the encoder should remove metadata from the image
    ///
    /// The default value is false, and encoders that respect this try to preserve as much
    /// data as possible from one image to another
    pub const fn strip_metadata(&self) -> bool {
        self.flags.image_strip_metadata
    }
}

/// JPEG options
impl EncoderOptions {
    /// Whether the jpeg encoder should encode the image in progressive mode
    ///
    /// Default is `false`.
    ///
    /// This may be used to create slightly smaller images at the cost of more processing
    /// time
    pub const fn jpeg_encode_progressive(&self) -> bool {
        self.flags.jpeg_encode_progressive
    }

    /// Whether the jpeg encoder should optimize huffman tables to create smaller files
    /// at the cost of processing time
    ///
    /// Default is `false`.
    pub const fn jpeg_optimized_huffman_tables(&self) -> bool {
        self.flags.jpeg_optimize_huffman
    }

    /// Set whether the jpeg encoder should encode the image in progressive mode
    ///
    /// Default is `false`
    pub fn set_jpeg_encode_progressive(mut self, yes: bool) -> Self {
        self.flags.jpeg_encode_progressive = yes;
        self
    }

    /// Set whether the jpeg encoder should optimize huffman tables to create smaller
    /// files at the cost of processing time
    ///
    /// Default is `false`
    pub fn set_jpeg_optimized_huffman_tables(mut self, yes: bool) -> Self {
        self.flags.jpeg_optimize_huffman = yes;
        self
    }
}

#[cfg(test)]
mod jpeg_flag_tests {
    use crate::options::EncoderOptions;

    #[test]
    fn jpeg_setters_set_their_own_flag() {
        let o = EncoderOptions::default().set_jpeg_encode_progressive(true);
        assert!(o.jpeg_encode_progressive());
        assert!(!o.jpeg_optimized_huffman_tables());

        let o = EncoderOptions::default().set_jpeg_optimized_huffman_tables(true);
        assert!(o.jpeg_optimized_huffman_tables());
        assert!(!o.jpeg_encode_progressive());
    }
}

impl EncoderOptions {
    /// How hard the PNG encoder compresses, see [`PngCompression`].
    pub const fn png_compression_level(&self) -> PngCompression {
        self.flags.png_compression_level
    }
    /// Set how hard the PNG encoder compresses, see [`PngCompression`].
    /// The default is [`PngCompression::Balanced`].
    pub fn set_png_compression_level(mut self, value: PngCompression) -> Self {
        self.flags.png_compression_level = value;
        self
    }
}

/// GIF specific options
impl EncoderOptions {
    /// Whether the GIF encoder dithers frames it has to reduce to 256 colors.
    ///
    /// Dithering (Floyd-Steinberg) hides banding in photos and gradients, but
    /// adds noise that makes files larger, so it is off by default. Frames
    /// with 256 colors or fewer are always encoded exactly.
    pub const fn gif_dither(&self) -> bool {
        self.flags.gif_dither
    }
    /// Set whether the GIF encoder dithers frames it has to reduce to 256
    /// colors, see [`gif_dither`](Self::gif_dither)
    pub fn set_gif_dither(mut self, yes: bool) -> Self {
        self.flags.gif_dither = yes;
        self
    }
}

impl EncoderOptions {
    /// The image's intensity target, in nits (cd/m²): how bright its
    /// brightest value, 1.0 of a linear sample, is meant to be shown.
    ///
    /// `None`, the default, leaves each encoder to write its format's
    /// default, if it writes one at all. Encoders whose format can record
    /// it opt in: currently jpeg-xl, in its tone mapping fields.
    pub const fn intensity_target(&self) -> Option<f32> {
        self.intensity_target
    }

    /// Set the image's intensity target, in nits (cd/m²).
    ///
    /// A PQ image's code values are absolute, up to 10000 nits, so its
    /// intensity target is 10000: a decoder tone mapping it for a dimmer
    /// display reads the intensity target as the image's peak.
    ///
    /// Encoders that write it check that their format can hold the value,
    /// and fail the encode where it cannot.
    pub fn set_intensity_target(mut self, nits: f32) -> Self {
        self.intensity_target = Some(nits);
        self
    }
}

#[cfg(test)]
mod intensity_target_tests {
    use crate::options::EncoderOptions;

    #[test]
    fn the_intensity_target_is_unset_until_set() {
        assert_eq!(EncoderOptions::default().intensity_target(), None);
        let o = EncoderOptions::default().set_intensity_target(10000.0);
        assert_eq!(o.intensity_target(), Some(10000.0));
    }
}
