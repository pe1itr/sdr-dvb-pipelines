# FM-ATV

Select an IQ input, tune the analog television carrier, choose **Mode → FM-ATV** and start reception. The embedded panel and the selected HDMI monitor display the same 4:3 picture. The receiver defaults to the FM0 detector and uses adaptive horizontal and vertical synchronization, PAL de-emphasis and automatic colour-burst detection. Each decoded PAL field supplies 640 × 288 pixels. The internal panel reports sync and burst lock.

Select `fm0` (phase differences, default), `fm1` (eight-point FFT) or `fm2` (experimental hybrid) with `PUT /control/fmatv/fmdetector/{mode}` before or during reception. Service info displays the active video detector. `GET /status` reports the selection in `fmatv_fmdetector`.

FM2 time-aligns direct phase differences with an eight-point FFT estimate delayed by four samples. It passes direct measurements unchanged when the two estimates differ by less than 30% of peak deviation. For larger differences it progressively favours the FFT, using it alone at 110% and above. This targets noise spikes while preserving fast changes such as the PAL colour burst. These thresholds are experimental. The method uses more CPU than FM0. Run `make test-fmatv-hybrid` to check response to noisy signals and continuity across block boundaries.

All three video detectors use a separate FFT sync channel up to 3.2 MHz wide. It adapts the line threshold using sync tips and back porches, corrects the line period to keep the PAL burst gate aligned, and checks both edges of the broad sync group across fields. After lock it rejects off-phase pulses for up to 100 ms after the last confirmation. Run `make test-fmatv-sync` and `make test-fmatv-colour` to check recovery, timing and RGB output.

On selection, HackRF, B210, Lime and Pluto inputs configured below 12 MS/s switch to 20 MS/s for colour. The video IF uses up to 18 MHz of the available bandwidth. The PAL decoder enables colour at 12 MS/s or more with at least 10 MHz of video IF. Narrower inputs show monochrome. The supported IQ rate is 5–64 MS/s, subject to the SDR limits. Configure the carrier frequency and RF gain in Input. The same decoder accepts IQ recordings via Play file.

Above **10 MS/s**, click **Frame stacking** beside the spectrum bandwidth control to average the last 1–30 PAL fields on the internal and HDMI displays. Set the count in **Mode** or press **−** and **+** in the main window (default 6). At 50 fields/s, 15 fields cover 300 ms. At 15 or more buffered fields, the display estimates per-pixel luminance variance. Pixels with sample variance at or below 1500 (8-bit luma squared) retain their exact rolling RGB average. Only less stable pixels can receive a luminance correction from nearby reliable pixels with at most half their variance. In moving regions the filter favours the newest two fields for those unstable pixels. Some trailing or extra noise can remain. Click again to return to live video. The same switch is available via `PUT /control/fmatv/framestack/on` and `PUT /control/fmatv/framestack/off`.

**Service info** shows grey for an inactive detector, blue while monitoring and green for detection. The 6 MHz FM and 6.552 MHz NICAM carrier indicators require at least 14 MS/s and 14 MHz of video IF. The 7.02, 7.22, 7.38 and 7.56 MHz carriers require 16 MS/s and 16 MHz. NICAM turns green after the receiver locks to valid NICAM frames. The frame stacking indicator turns green once the selected number of fields is buffered.

Line and raster frequencies are measured from horizontal and vertical sync. Video SNR is measured on synchronized PAL lines. A dash means the measurement is unavailable. The frame counter counts received PAL fields since playback started.

## Implementation

The reference receiver sources under `analog/` come from the [atv-receiver-analog product](https://github.com/pe1itr/atv-receiver-analog/tree/e51bb5a/src). Consult that project for receiver development. The worker adapts Linrad s16/u8 streams to its video and alignment paths and forwards decoded fields with their current detector states and PAL measurements. GTK and HDMI share the same field buffer. FM-ATV currently provides video only.
