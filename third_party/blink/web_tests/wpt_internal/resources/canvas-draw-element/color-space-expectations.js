// Shared swatches and expected values for the tests that check the color space
// and pixel format handling of drawElementImage (2D) and
// drawElementImageToTexture (WebGPU).
//
// Each swatch is an opaque color, specified either as a CSS color (`css`) or as
// an image filled with that color (`image`). `expected` holds its (unclamped)
// RGB value in each of the color spaces that a destination may use. The values
// were computed from the primaries and transfer functions in CSS Color 4.
//
// The display-p3 primaries are outside of the sRGB gamut. They are expected to
// be preserved exactly, unless the destination is 8-bit and has sRGB primaries,
// in which case they are clamped. The sRGB swatch is a control that verifies
// that conversion to the destination color space actually happened.

// A 16x16 PNG with 16 bits per channel, filled with (0, 65535, 0), with a cICP
// chunk that specifies display-p3 (primaries 12, transfer 13, matrix 0, full
// range).
const kDisplayP3Green16BitPng =
    'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAABAAAAAQEAIAAADAAbR1AAAABGNJ' +
    'Q1AMDQABbgPj7wAAAB9JREFUeNpjYGD4/5+BgZbkqAWjFoxaMGrBqAVDwAIAUKb+EJOrU5UAAA' +
    'AASUVORK5CYII=';

const kColorSpaces = ['srgb', 'srgb-linear', 'display-p3', 'display-p3-linear'];

const kSwatches = [
  {
    name: 'display-p3 red',
    css: 'color(display-p3 1 0 0)',
    expected: {
      'srgb': [1.0931, -0.2267, -0.1501],
      'srgb-linear': [1.2249, -0.0421, -0.0196],
      'display-p3': [1, 0, 0],
      'display-p3-linear': [1, 0, 0],
    },
  },
  {
    name: 'display-p3 green 16-bit image',
    image: kDisplayP3Green16BitPng,
    expected: {
      'srgb': [-0.5116, 1.0183, -0.3107],
      'srgb-linear': [-0.2249, 1.0421, -0.0786],
      'display-p3': [0, 1, 0],
      'display-p3-linear': [0, 1, 0],
    },
  },
  {
    name: 'display-p3 blue',
    css: 'color(display-p3 0 0 1)',
    expected: {
      'srgb': [0, 0, 1.0420],
      'srgb-linear': [0, 0, 1.0983],
      'display-p3': [0, 0, 1],
      'display-p3-linear': [0, 0, 1],
    },
  },
  {
    name: 'srgb red',
    css: 'rgb(255 0 0)',
    expected: {
      'srgb': [1, 0, 0],
      'srgb-linear': [1, 0, 0],
      'display-p3': [0.9175, 0.2003, 0.1386],
      'display-p3-linear': [0.8225, 0.0332, 0.0171],
    },
  },
];

const kSwatchSize = 16;
const kSwatchCanvasWidth = kSwatchSize * kSwatches.length;
const kSwatchCanvasHeight = kSwatchSize;

const kUnorm8Tolerance = 2;
const kFloatTolerance = 0.01;

// Creates a `content=drawable` canvas whose only child is a drawable element
// that contains one square per entry of kSwatches, laid out left to right. The
// element exactly covers the canvas. Returns a promise that resolves to
// [canvas, element] once all of the swatches' images have been decoded.
async function createSwatchCanvas() {
  const canvas = document.createElement('canvas');
  canvas.setAttribute('content', 'drawable');
  canvas.width = kSwatchCanvasWidth;
  canvas.height = kSwatchCanvasHeight;
  canvas.style.display = 'block';
  canvas.style.width = `${kSwatchCanvasWidth}px`;
  canvas.style.height = `${kSwatchCanvasHeight}px`;

  const element = document.createElement('div');
  element.setAttribute('drawable', '');
  element.style.display = 'flex';
  element.style.width = `${kSwatchCanvasWidth}px`;
  element.style.height = `${kSwatchCanvasHeight}px`;
  const decoded = [];
  for (const swatch of kSwatches) {
    const child = document.createElement(swatch.image ? 'img' : 'div');
    child.style.display = 'block';
    child.style.flex = 'none';
    child.style.width = `${kSwatchSize}px`;
    child.style.height = `${kSwatchSize}px`;
    if (swatch.image) {
      child.src = swatch.image;
      decoded.push(child.decode());
    } else {
      child.style.backgroundColor = swatch.css;
    }
    element.appendChild(child);
  }
  canvas.appendChild(element);
  document.body.appendChild(canvas);
  await Promise.all(decoded);
  return [canvas, element];
}

// Returns the RGBA pixel at the center of swatch `swatchIndex`, from `data`
// which holds tightly packed RGBA rows of `width` pixels.
function getSwatchPixel(data, width, height, swatchIndex) {
  const x = Math.floor((swatchIndex + 0.5) * width / kSwatches.length);
  const y = Math.floor(height / 2);
  const offset = 4 * (y * width + x);
  return Array.from(data.slice(offset, offset + 4));
}

// Returns the RGBA value that `swatch` is expected to have in a destination
// that uses `colorSpace` and is floating-point if `isFloat` and 8-bit unsigned
// normalized otherwise.
function getExpectedSwatchPixel(swatch, colorSpace, isFloat) {
  const rgb = swatch.expected[colorSpace];
  if (isFloat) {
    return [...rgb, 1];
  }
  return [...rgb.map(v => Math.round(255 * Math.min(Math.max(v, 0), 1))), 255];
}

function assertSwatchPixel(actual, swatch, colorSpace, isFloat) {
  assert_array_approx_equals(
      actual, getExpectedSwatchPixel(swatch, colorSpace, isFloat),
      isFloat ? kFloatTolerance : kUnorm8Tolerance,
      `${swatch.name} in ${isFloat ? 'float' : 'unorm8'} ${colorSpace}`);
}
