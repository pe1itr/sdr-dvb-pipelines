# AM-ATV

Select **Mode → AM-ATV** and tune the video carrier. **TV standard** selects PAL B/G or SECAM D/K. Both use a 625-line, 50-field/s raster with negative AM vestigial-sideband video. **FM sound carrier** selects mono sound at +5.5, +6.0 or +6.5 MHz. PAL initially selects +5.5 MHz and SECAM D/K selects +6.5 MHz. Each standard remembers its own selection. Under **Video detection**, **Envelope** (default) detects the IQ magnitude. **Synchronous** tracks the picture-carrier phase and uses the in-phase video, reverting to envelope detection while acquiring the carrier. **Hybrid** takes line and field timing from the envelope at all times. It uses synchronous video while the picture carrier is locked and envelope video during acquisition or a fade. The controls work during reception. Changing either setting reacquires the picture.

For a first colour and sound test, use 16 or 20 MS/s and leave **BW** off. The receiver applies its VSB channel filter automatically. Use **BW** to enable the additional DX filter around the video carrier. The bracket keys adjust its width and preserve its on/off state. The sound channel needs usable IQ bandwidth on both sides of the tuned carrier totalling at least twice the selected offset plus 500 kHz. A narrow filter can therefore leave a picture while disabling sound. The M key mutes playback. Above 10 MS/s, **Frame stacking** averages 1–30 fields (default 6) for both the internal and HDMI displays.

## Development

From the repository root, build the standalone receiver with `make build/amatv_worker`. It reads interleaved IQ from standard input and writes a field header and 640 × 288 RGB32 pixels per field to standard output. Sound goes to the default SDL device. For example, to replay 16 MS/s signed 16-bit IQ with SECAM D/K and +6.5 MHz sound:

```sh
build/amatv_worker 16000000 16000000 s16 6500000 secam < capture.iq > fields.bin
```

The arguments are sample rate, usable IQ bandwidth, input format (`s16` or `u8`), sound offset in Hz, colour system (`pal` or `secam`), and an optional detector (`envelope`, `synchronous` or `hybrid`). The application invokes the same worker through `--decoder-worker=amatv`. The module owns its VSB filter, envelope detector, sound selection and playback, and SECAM colour decoder. It reuses the analog raster, PAL colour decoder, channel convolution, FM sound demodulation, and field display interface. The FM-ATV worker is a separate entry point.

SECAM colour identification uses the line reference carriers. The decoder discriminates the alternating FM colour signals, applies low-frequency de-emphasis and combines colour differences one line apart. Signals providing only vertical-interval identification have not been validated. The subcarrier frequencies and nominal deviations follow [ITU-R BT.470](https://www.itu.int/rec/R-REC-BT.470/en).

Run `make test-amatv` for generated VSB IQ, colour and sync checks, and sound frequency checks on SDL's disk backend. The test uses Python and NumPy. To run the same regression through the application binary, use `python3 components/amatv/tests/reception.py build/linrad_dvb`.
