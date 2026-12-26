# Third-party software

SineSoda source is Apache-2.0. This page lists where the other parts come from.
The full license texts of everything inside the plug-in are in
[THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt), which is also in both
download archives. Update both files when a pinned version changes.

## iPlug2

- Source: <https://github.com/iPlug2/iPlug2>
- Pinned commit: `5c2df9dce3f5258acfeff3846a6a9563f382212c`
- License: zlib-style; copyright the iPlug2 developers and contributors
- Upstream notice: `_deps/iplug2-src/LICENSE.txt` after the first configure

These parts of the iPlug2 repository also end up in the plug-in:

| Part | License | Platform |
|---|---|---|
| WDL | zlib-style | both |
| NanoVG, fontstash, NanoSVG | zlib | both |
| stb_image, stb_truetype, stb_textedit | public domain or MIT | both |
| MetalNanoVG | MIT | macOS |
| Red Sweater text field cell | MIT | macOS |
| glad and Khronos headers | see the notices | Windows |

## Steinberg VST3 SDK

- Source: <https://github.com/steinbergmedia/vst3sdk>
- Version: 3.8.0 build 66
- Pinned commit: `9fad9770f2ae8542ab1a548a68c1ad1ac690abe0`
- License: MIT
- Copyright: 2025 Steinberg Media Technologies GmbH
- Upstream notice:
  `_deps/vst3sdk-src/LICENSE.txt` after the first configure

The VST3 Usage Guidelines distributed by Steinberg also govern use of the VST
trademarks and logo. SineSoda does not include Steinberg sample plug-ins or
VSTGUI.

## Roboto

- Source: the `Roboto-Regular.ttf` resource distributed with the pinned iPlug2
  examples, originally published by Google
- License: Apache-2.0
- Copyright: Google and the Roboto authors

The font is embedded in the VST3 bundle so text rendering does not depend on
fonts installed on the host system. The website serves a subset of it as
`site/fonts/roboto-regular.woff2`.

## Newsreader, Geist, and Geist Mono

- Sources: <https://github.com/productiontype/Newsreader> and
  <https://github.com/vercel/geist-font>
- License: SIL Open Font License 1.1; full text and copyright notices in
  `site/fonts/OFL.txt`

These fonts are used only by the product page and are not part of the plug-in.
