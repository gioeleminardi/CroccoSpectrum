# Changelog

This file records release history and behavior changes. See
[Feature status](FEATURE_STATUS.md) for current capabilities and
[Validation](docs/VALIDATION.md) for test evidence and coverage.

## 0.8.1 — 2026-11-29 — Partial recording reload

- Add a **Reload partial recording** button to the Recording and analysis panel
  when a partial recording is open, reopening the current recording with its
  interpretation to include newly appended samples and later metadata.

## 0.8.0 — 2026-10-21 — Spectrum banks and occupied bandwidth

- Add named saved average spectra with visibility, rename/delete controls, colored
  overlays and per-bin A − B differences in dB. Preserve source/interval, DSP and
  complete-pass coverage in session banks and lossless `.rftrace.json` files;
  restrict comparisons to the same recording/interpretation and DSP settings.
- Add selected-band 99% occupied bandwidth with lower/upper edges, width and
  spectrum markers. Use ENBW-corrected linear power, equal 0.5% tails and
  interpolation within bin-centered cells, including noise without subtraction.
  Include results and conventions in CSV/PNG metadata and CLI `--band` JSON.
- Name development prereleases after their version tag, such as
  `vX.Y.Z-dev.###.<sha>`.
- Upgrade inherited Ubuntu builder packages so release packaging can collect
  sources matching the bundled libraries from current repository indexes.
- Round the Spectral peaks window's bin-frequency column to the nearest whole Hz.

## 0.6.1 — 2026-10-20 — Spectral peaks and recording imports

- Add a Spectral peaks view to the spectrum/average context menus: label the
  strongest twelve local maxima in the visible range or completed frequency
  selection, compare two peaks, and show approximate sub-bin frequencies beside
  original FFT-bin frequencies/powers. Flag weak, nearby and boundary peaks;
  explain window bias and unresolved-carrier limits.
- Refresh the AppImage runtime binary and matching source pins after an upstream
  reproducible-build update, restoring release packaging with checksum verification.
- Add WAV/AIFF/AIFC PCM and floating-point imports, preserving header sample rates
  with explicit real/I/Q channel selection. Add numeric ASCII/CSV/TSV imports
  with explicit column mapping, separators, skipped headers and full scale.
- Stream audio/text conversion and gzip/bzip2 raw decompression into temporary
  files with bounded memory, cooperative cancellation and automatic cleanup.
  Preserve original source checks and session mappings; export converted samples
  as raw float64 and decompressed raw samples without changing their bytes.
- Add libsndfile, zlib and libbzip2 build/runtime dependencies and independent
  import reference checks.

## 0.5.1 — 2026-10-17 — Ubuntu 22.04 AppImage compatibility

- Lower the portable Linux baseline to Ubuntu 22.04/glibc 2.35 while retaining
  Qt 6.11.2. Check all bundled ELF glibc requirements and add offline Ubuntu 22.04
  AppImage and portable-folder smoke tests to the release pipeline.
- Register the bundled DejaVu Sans font on all Qt backends so portable X11
  launches render text on minimal systems with Ubuntu 22.04's Fontconfig.

## 0.5.0 — 2026-10-14 — Band power and SNR measurements

- Round UI dB, dBFS and dBFS/Hz readouts to one decimal place, including band
  power, SNR, cursors and plot limits. Keep calculations and numeric exports at
  full precision.
- Use dynamic s/ms/µs/ns units for time readouts and whole-Hz precision for
  frequency labels, retaining compact kHz/MHz/GHz units in plots and measurements.
- Report integrated selected-band power in dBFS, correcting spectrum scaling for
  window ENBW. Add explicit signal/noise bands and noise-subtracted SNR normalized
  to the signal bandwidth on displayed FFTs and completed averages. Include band
  bounds, units and SNR metadata in CSV/PNG exports and CLI band measurements.
- Refresh the dense-file benchmark for automatic parallel analysis, with two FFT
  lengths, repeated warm runs, CPU/wall and memory reporting, and recorded build
  context. Update the performance report and README, keeping only the current
  benchmark results.
- Fix panels failing to detach or jumping to the main window's center on
  Ubuntu 24.04 Wayland sessions by preferring XWayland when available. Preserve
  explicit Qt platform overrides and other systems' default backend selection.
- Fix manual spectrum and waterfall limits being ignored while Automatic range
  is enabled. Editing Minimum or Maximum now disables Automatic range and
  applies the entered limits immediately without recomputing analysis.

## 0.4.0 — 2026-10-12 — Waveform and waterfall navigation

- Shorten the waveform scan button and menu action to Exact Waveform. Add
  independent mouse-wheel waveform zoom and drag panning down to single samples,
  with connected I/Q traces and sample markers. Waterfall time navigation resets
  waveform zoom; Exact Waveform scans its current visible interval.
- Synchronize waveform time bounds with the waterfall viewport through full views,
  zoom, pan, and minimap navigation. Distribute the bounded waveform preview across
  the visible interval, label sampled coverage, and keep hover from replacing it
  with a local interval. Exact waveform scans the visible waterfall interval.
- Separate waterfall wheel zoom: scroll to zoom only time, or Ctrl + scroll to
  zoom only frequency around the pointer.
- Rework Time selection into a compact Analysis interval section for exact frame
  entry, averages, and sample exports. Remove the duplicate timeline
  and zoom buttons; Use waterfall view applies the minimap's visible interval.
  Move precise time seeking to View → Seek to time.

## 0.3.1 — 2026-10-09 — Frequency-axis rounding

- Round frequency-axis labels in the spectrum and average plots according to
  tick spacing, keeping panned views readable while preserving precision at
  narrow zoom levels.
- Include changelog notes for versions skipped since the latest published stable
  release in stable and development GitHub release descriptions.

## 0.3.0 — 2026-10-09 — Waterfall navigation and faster analysis

- Parallelize independent FFT windows for exact minimaps, spectral averages,
  exact overviews, and larger previews/waterfalls with a bounded worker count.
  Preserve window-order reductions, cancellation, and progressive snapshots;
  keep small jobs and memory-heavy FFTs serial when appropriate.
- Show an animated status-bar spinner whenever background analysis, waterfall
  refinement, minimap filling, or exports are queued or running. Pointer-driven
  hover FFT updates do not trigger it.
- Add Settings → Waterfall rows to choose automatic display resolution or
  128–4096 rows, saved across launches and sessions and applied to detail and exact overviews.
  Honor explicit densities at large FFT sizes by allowing enough FFT work for the selected rows.
- Add a saved Display option to adapt waterfall colors on zoom or keep the
  current automatic color limits fixed across zoom, pan, and minimap navigation.
- Increase waterfall detail using physical viewport pixels and visible FFT bins,
  with bounded asynchronous refinement and explicit sampling/aggregation labels.
- Add a progressively populated whole-recording waterfall minimap with a movable
  viewport box and independently resizable top/bottom handles. Waterfall pan and
  zoom control the viewport independently of the analysis range; preserve frame
  measurements and freeze across refinement, and export actual viewport metadata.
- Add View → Dark theme to switch controls and dialogs between dark and light
  mode independently of the desktop theme. Save the choice across launches;
  analysis plots keep their existing colors without recomputing results.
- Hide the Baseband waveform panel by default. Enable it from View → Baseband
  waveform or run an Exact waveform analysis; saved workspace visibility is
  preserved.
- Add Help → Plot controls with spectrum, waterfall, and waveform gesture
  instructions in a dialog that can stay open while working. Remove plot hover
  tooltips and display waveform time-range labels to three decimal places.
- Align the average spectrum plot with the waterfall and keep its label and
  max-hold checkbox compact across window sizes and restored workspaces.
- Fix maximized floating panels retaining the mouse grab after a dock drag,
  keeping the rest of the application responsive.
- Open the CroccoSpectrum website from update notifications, and defer browser
  launch until the dialog is destroyed so Wayland can complete the request.
  Show a copyable URL if the browser launch request fails.
- Check for updates on every startup and announce an available version once per
  app session, including versions announced on previous launches. Continue to
  respect disabled automatic checks and GitHub retry limits.

## 0.2.0 — 2026-10-09 — Update notifications and plot navigation

- Identify development builds with the planned release version, CI build number,
  and source commit in the application, exports, packages, and build manifests.
  Publish verified `devel` pushes as distinct GitHub prereleases and stable tags
  as releases after all packages, sources, and checksums are ready. Offer stable
  and development downloads separately on the website; development applications
  recognize the corresponding final stable release as an update.
- Add automatic stable-release checks and update notifications with a release
  page link for manual installation. Help actions check on demand or disable
  automatic checks; incomplete release uploads, offline failures, and rate
  limits are handled without interrupting analysis. Bundle Qt Network's TLS
  backend and OpenSSL runtime libraries in Linux packages.
- Add File → Open recent for the ten most recently opened recordings and
  sessions, with history saved across launches and a Clear recent files action.
  Metadata recordings reopen through their original metadata file.
- Automatically enable absolute-frequency display when opening or changing a
  recording interpretation with a known center frequency. Rename the display
  checkbox to `Absolute frequency`.
- Round spectrum crosshair frequency labels and cursor status readouts to the
  nearest whole Hz.
- Extend the spectrum's vertical frequency cursor through the waterfall to
  correlate signals across both plots. Keep it aligned during zooming and
  resizing, and clear it when the spectrum cursor disappears.
- Add mouse-wheel zoom around the pointer and left-drag pan for both frequency
  and time in the waterfall. Keep frequency navigation linked to the spectra
  and time navigation within the current preview, preserving measurements,
  click-to-freeze, and double-click seeking. Hold Ctrl when starting a drag to
  pan only time without changing the frequency range. For a selected recording
  slice, move the interval with its width fixed and update the Start/End fields
  live. Move cached rows immediately and refresh newly exposed data in the
  background while dragging, preserving frequency zoom and the active gesture.
  Clamp the interval to the recording bounds; whole-recording views pan preview
  rows instead.
- Complete spectrum and waterfall measurements with a plain left-click after
  Shift-clicking the start. Update plot hints and the keyboard shortcuts
  cheatsheet to describe the gesture.

## 0.1.6 — 2026-10-08 — Partial recording import

- Add Open partial / growing file in the import dialog and `--partial` in the
  CLI for recordings still downloading. Analyze the complete frames available
  at open time, ignoring an incomplete final frame and limiting declared data
  lengths and metadata to the downloaded portion.
- Continue analysis while the file is appended to; replacement and truncation
  below the opening file size still stop reads. The downloaded prefix must
  remain unchanged. Reopen the original recording to include more samples;
  saved sessions retain their partial snapshot and sample exports reopen as
  completed recordings.

## 0.1.5 — 2026-10-08 — Keyboard shortcuts cheatsheet

- Add Help → Keyboard shortcuts, opened with F1, listing assigned shortcuts,
  plot gestures, and keyboard navigation. The cheatsheet reads the live menu
  bindings and stays open while working in the main window.

## 0.1.4 — 2026-10-08 — Baudline waterfall palette

- Add the Baudline waterfall palette, a linear gradient from black to `#00F9AB`.
  It recolors the waterfall and its legend without recomputing FFTs and is
  retained in preferences and sessions. Baudline is the default for new settings;
  existing saved palette choices are preserved.

## 0.1.3 — 2026-10-08 — Plot measurements and selection averaging

- Waterfall Shift selections populate the time-selection frame fields without
  applying the range. A new Average waterfall selection button runs an exact
  average of the marked interval while preserving the displayed time range.
- Spectrum hover shows a crosshair with frequency and power axis labels,
  following zoom, absolute-frequency and spectrum/PSD settings. Cursor
  coordinates accompany the exact FFT-bin readout in the status bar.
- Shift-drag a completed measurement's shaded band to move it or either marker
  to resize it, with live power/duration updates and clamping at the data bounds.
- Shift + left-click two endpoints in the spectrum to measure frequency width
  and mean spectral power from exact linear bins, or two waterfall rows to
  measure duration from their sample-frame timestamps. Persistent markers and
  readouts support reverse selections, replacement, and Escape to clear.
- Frame following pauses during endpoint placement without changing the freeze
  state. Completed spectrum measurements follow the displayed frame; view-only
  changes preserve measurements, while new recordings/ranges/DSP clear them.

## 0.1.2 — 2026-10-07 — Synchronized frame inspection

- Hovering the waterfall highlights one row and displays its exact FFT window
  in the frequency spectrum, preserving frequency zoom/pan. New recordings
  start at frame 0; leaving the waterfall retains the last spectrum.
- Hover analysis uses a separate background controller so averages and exports
  continue. Spectrum exports and retune-aware labels follow the displayed frame.
- Waveform hover shares the spectrum frame and waterfall highlight, with a
  vertical waveform marker. Clicking either time plot freezes both markers
  and the spectrum; the next click resumes following the pointer. Bounded
  waveform previews follow frames outside their current range.

## 0.1.1 — 2026-10-06 — Initial public release

- Native Linux desktop application built with C++20, Qt 6 Widgets, and FFTW.
- Read-only access to large recordings with bounded reads, 64-bit sample ranges,
  input-change detection, and explicit format interpretation.
- Real/IQ/QI decoding for signed and unsigned 8/16/24/32/64-bit integers and
  IEEE binary16/32/64, with both byte orders.
- Raw binary, single-stream SigMF core metadata, and exported recording
  descriptor import.
- Power-of-two FFTs from 256 to 1,048,576 points, four window functions,
  configurable overlap, DC removal, and spectral inversion.
- Spectrum and PSD scaling in dBFS and dBFS/Hz, with documented normalization
  and real-input one-sided scaling.
- Exact interval and whole-recording spectral averages, max hold, and a
  waterfall overview that processes every required window.
- Waveform inspection and exact min/max envelopes across selected intervals.
- Dockable spectrum, waterfall, average/max-hold, and waveform panels with linked
  navigation, sample/time selection, frequency zoom/pan, palettes, and color limits.
- Background analysis and exports with progress reporting, cancellation,
  stale-result protection, and a bounded 64 MiB preview cache.
- Optional UTC capture timestamps and frequency axes that account for retunes
  and unknown center frequencies.
- Atomic JSON preferences and sessions, persisted workspace layouts, bookmarks,
  and lossless 64-bit sample indices.
- Numeric CSV, plot PNG with embedded metadata, and byte-preserving sample-range
  exports with sidecars, trimmed capture segments, and annotations.
- Transactional export publication that refuses existing output paths and
  discards cancelled writes.
- Headless command-line tools for inspection, spectra, averages, waveforms,
  and sample exports.
- Embedded application artwork and Linux desktop launcher integration.
- Portable Linux folder and AppImage packages with bundled dependencies,
  license notices, complete application/dependency sources, and checksums.
- GitHub CI builds for Release, Debug, and ASAN/UBSAN configurations,
  with downloadable artifacts and test reports.
- Pinned CI actions and packaging downloads, verified runtime checksums, and
  offline package smoke checks on Ubuntu and Fedora.
- Core and GUI integration tests, 167 independent NumPy/SciPy numerical checks,
  parser stress tests, sanitizer procedures, and sustained-use test tools.
- Installation, analysis, architecture, testing, and benchmark documentation.
  Recorded test environments and coverage are detailed in
  [Validation](docs/VALIDATION.md).
