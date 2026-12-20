# FM-ATV

Select an IQ input, tune the analog television carrier, choose **Mode → FM-ATV** and start reception. The embedded panel and the selected HDMI monitor display the same 4:3 picture. The receiver defaults to the FM0 detector and uses adaptive horizontal and vertical synchronization, PAL de-emphasis and automatic colour-burst detection. Each decoded PAL field supplies 640 × 288 pixels. The internal panel reports sync and burst lock.

Select `fm0` (phase differences, default), `fm1` (eight-point FFT) or `fm2` (experimental hybrid) with `PUT /control/fmatv/fmdetector/{mode}` before or during reception. Service info displays the active video detector. `GET /status` reports the selection in `fmatv_fmdetector`.

FM2 time-aligns direct phase differences with an eight-point FFT estimate delayed by four samples. It passes direct measurements unchanged when the two estimates differ by less than 30% of peak deviation. For larger differences it progressively favours the FFT, using it alone at 110% and above. This targets noise spikes while preserving fast changes such as the PAL colour burst. These thresholds are experimental. The method uses more CPU than FM0. Run `make test-fmatv-hybrid` to check response to noisy signals and continuity across block boundaries.

All three video detectors use a separate FFT sync channel up to 3.2 MHz wide. It adapts the line threshold using sync tips and back porches, corrects the line period to keep the PAL burst gate aligned, and checks both edges of the broad sync group across fields. After lock it rejects off-phase pulses for up to 100 ms after the last confirmation. Run `make test-fmatv-sync` and `make test-fmatv-colour` to check recovery, timing and RGB output.

On selection, HackRF, B210, Lime and Pluto inputs configured below 12 MS/s switch to 20 MS/s for colour. The video IF uses up to 18 MHz of the available bandwidth. The PAL decoder enables colour at 12 MS/s or more with at least 10 MHz of video IF. Narrower inputs show monochrome. The supported IQ rate is 5–64 MS/s, subject to the SDR limits. Configure the carrier frequency and RF gain in Input. The same decoder accepts IQ recordings via Play file.

Above **10 MS/s**, click **Frame stacking** beside the spectrum bandwidth control to average the last 1–30 PAL fields on the internal and HDMI displays. Set the count in **Mode** or press **−** and **+** in the main window (default 6). At 50 fields/s, 15 fields cover 300 ms. At 15 or more buffered fields, the display estimates per-pixel luminance variance. Pixels with sample variance at or below 1500 (8-bit luma squared) retain their exact rolling RGB average. Only less stable pixels can receive a luminance correction from nearby reliable pixels with at most half their variance. In moving regions the filter favours the newest two fields for those unstable pixels. Some trailing or extra noise can remain. Click again to return to live video. The same switch is available via `PUT /control/fmatv/framestack/on` and `PUT /control/fmatv/framestack/off`.

## Speaker output

Choose **Mode → Audio** before or during FM-ATV reception. Press **W** to save the selected audio source with the receiver settings for the next start. Press **M** to mute or unmute. The default is 6 MHz mono. Switching sources briefly restarts PAL acquisition. There is no automatic fallback.

| Mode | Left | Right |
| --- | --- | --- |
| 6.00 MHz mono | 6.00 MHz | 6.00 MHz |
| NICAM 6.552 MHz | NICAM left | NICAM right |
| Stereo 1 | 7.02 MHz | 7.22 MHz |
| Stereo 2 | 7.38 MHz | 7.56 MHz |
| Off | Silent | Silent |

All sound subcarriers, including NICAM, use full-rate FM0 after the video IF filter and before video de-emphasis. This keeps detection and playback independent of the FM0/FM1/FM2 picture setting. FM0 shares its demodulated samples with the picture. FM1 and FM2 require an extra demodulation pass when audio monitoring is enabled.

The selected audio uses the default output at 48 kHz. Mono requires carrier lock. Selecting NICAM enables continuous decoding and mutes invalid frames. The analog stereo pairs play independently of the indicator lamps, so missing carriers can produce noise. For both stereo pairs use e.g. 20 MS/s, centred tuning and at least 16 MHz video IF. The GUI reserves 5% of the IQ rate and a narrower IQ filter further limits the IF.

**Service info** shows grey for an inactive detector, blue while monitoring and green for detection. The 6 MHz FM and 6.552 MHz NICAM carrier indicators require at least 14 MS/s and 14 MHz of video IF. The 7.02, 7.22, 7.38 and 7.56 MHz carriers require 16 MS/s and 16 MHz. NICAM turns green after the receiver locks to valid NICAM frames. The frame stacking indicator turns green once the selected number of fields is buffered.

Line and raster frequencies are measured from horizontal and vertical sync. Video SNR is measured on synchronized PAL lines. A dash means the measurement is unavailable. The frame counter counts received PAL fields since playback started.

**RF SNR** in Service info estimates the ratio of signal to noise in the selected video IF before FM detection. It uses the second and fourth moments of the IQ envelope over 250 ms, assuming constant-envelope FM and circular Gaussian noise. A dash indicates an unresolved estimate. Compare readings at a fixed IF width. Filtering, amplitude distortion, DC leakage, multipath, interference or clipping can bias the estimate. The existing signal meter shows total power. Run `make test-fmatv-rf-snr` to check known simulated SNRs at two gains.

When NICAM is selected, the lamp shows the percentage of valid frames among those checked over roughly 250 ms, once at least 100 frames have been examined. Missing frames before synchronisation are outside this percentage. The lamp colour separately indicates frame lock. For FM-ATV, `/status` reports `decoder.rf_snr_db`, `video_snr_db`, `lf_deviation_hz`, `audio_source`, `nicam_enabled`, `nicam_locked` and `nicam_valid_percent`. Measurements become null when no field has arrived for 500 ms.

Video SNR measures noise on the PAL back porch after de-emphasis. It cannot predict NICAM frame errors at 6.552 MHz. For FM-ATV the NICAM matched filter uses a roll-off of 0.7, a compromise for transmitters using 1.0 or 0.4. A symmetric correction in the FM-ATV matched filter compensates part of the attenuation at the edges of the NICAM channel. Direct NICAM reception retains its own settings.

To check FM0 with noisy PAL bars, FM sound and both NICAM roll-offs, run `python3 tests/fmatv_nicam.py build/linrad_dvb ../atv-transmitter-analog/build/atv-tx` with NumPy and SciPy installed. The offline test checks stereo tone recovery and silence with NICAM absent.

## Automatic FM deviation indication

Tune a PAL station and watch **FM deviation** in **Service info** during ordinary reception. Green **OK**, orange **LOW** and red **HIGH** compare estimated low-frequency video swing against a fixed reference. A grey dash means the estimate is unavailable. No test card is required.

The reference is 1.40 MHz peak-to-peak from [G8MNY, Setting FM Levels, CQ-TV 181, p. 13](https://batc.org.uk/wp-content/uploads/cq-tv181.pdf#page=13). The indicator uses a ±10% margin (1.26–1.54 MHz) as a practical guide.

The estimate assumes matched PAL pre-emphasis and sync depth of 30% of full video. It averages sync-to-blank differences after de-emphasis and removes the filter's 11 dB DC gain. Weak or unstable sync, filtering, clipping and different transmitter emphasis can bias readings. This indication cannot verify peak excursions, occupied bandwidth or regulatory compliance.

FM sound subcarriers can remain on. The reading covers the video component only. Run `make test-fmatv-colour` for synthetic moving-picture comparisons with zero, one and five FM sound subcarriers. Stronger injection or a narrow receive filter may affect the estimate.

## Implementation

The reference receiver sources under `analog/` come from the [atv-receiver-analog product](https://github.com/pe1itr/atv-receiver-analog/tree/e51bb5a/src). Consult that project for receiver development. The worker adapts Linrad s16/u8 streams to its video and alignment paths and forwards decoded fields with their current detector states and PAL measurements. GTK and HDMI share the same field buffer.
