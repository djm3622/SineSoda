.PHONY: bootstrap configure build benchmark qa-macos site-visuals site-player test test-plugin format format-check check sanitize clean

SITE_VISUALS_PYTHON ?= python3

bootstrap:
	cmake --preset debug

configure:
	cmake --preset debug

build:
	cmake --build --preset debug

test:
	cmake --preset core-debug
	cmake --build --preset core-debug
	ctest --preset core-debug

# Linux only: the plug-in inside iPlug2's VST3 wrapper, without a display.
test-plugin:
	cmake --preset plugin-harness
	cmake --build --preset plugin-harness
	ctest --preset plugin-harness

benchmark:
	cmake --preset core-release
	cmake --build --preset core-release --target SineSodaBenchmark
	./build/core-release/SineSodaBenchmark

qa-macos:
	cmake --preset core-release
	cmake --build --preset core-release --target SineSodaExhaustiveQA
	./build/core-release/SineSodaExhaustiveQA --output artifacts/qa/macos-exhaustive

site-visuals:
	cmake --preset core-release
	cmake --build --preset core-release --target SineSodaSiteVisuals
	./build/core-release/SineSodaSiteVisuals --output artifacts/qa/site-visual-export
	$(SITE_VISUALS_PYTHON) tools/package_site_visuals.py --input artifacts/qa/site-visual-export --output site/assets --ui-template artifacts/qa/site-captures/sinesoda-stft-8192-metronome.png

# The plug-in's display code for the product page. Needs Emscripten (tested with 7.0.5).
site-player:
	mkdir -p site/player
	em++ -std=c++20 -O3 -msimd128 -fwasm-exceptions -DIGRAPHICS_NANOVG \
	  -Itools/web/include -Iinclude -I. \
	  src/dsp/*.cpp src/ui/SpectrogramHistory.cpp src/plugin/SpectrogramControl.cpp tools/web/player.cpp \
	  --js-library tools/web/canvas.js --pre-js tools/web/worker.js -sENVIRONMENT=worker -sALLOW_MEMORY_GROWTH -sFILESYSTEM=0 \
	  -o site/player/player.js

format:
	cmake --preset core-debug
	cmake --build --preset core-debug --target format

format-check:
	cmake --preset core-debug
	cmake --build --preset core-debug --target format-check

sanitize:
	cmake --preset sanitize
	cmake --build --preset sanitize
	ctest --preset sanitize

check: format-check test

clean:
	cmake -E rm -rf build
