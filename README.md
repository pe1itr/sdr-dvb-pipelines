# Linrad DVB

Linrad DVB receives amateur and broadcast television, digital radio, broadcast FM and stereo audio links. The GTK interface puts the spectrum, waterfall and received picture side by side for tuning and weak-signal DX.

- [Purpose](#purpose)
- [Features](#features)
  - [Video Modes](#video-modes)
  - [Audio Modes](#audio-modes)
- [Weak-signal and DX reception](#weak-signal-and-dx-reception)
- [Buttons and everyday controls](#buttons-and-everyday-controls)
- [Tested computers and practical limits](#tested-computers-and-practical-limits)
- [Build and run](#build-and-run)

Linrad DVB is developed by **Rob Hardenberg / PE1ITR**. His work includes
the application and user interface, direct SDR control, the DVB-T receiver,
the DAB/DAB+ receiver developed from his dab-monitor project, TSscatterFix,
the analog ATV receivers described below, and the experimental DVB-T bonding library and receiver merger.
He also integrates and extends the upstream DVB-S/S2 and DVB-T2 decoders,
with receiver recovery fixes, CPU and GPU optimizations, telemetry and
Windows support. The origins of those decoder cores remain credited below.

The name comes from the project's beginnings as an add-on to
[Linrad](https://www.sm5bsz.com/linuxdsp/linrad.htm), the SDR receiver by
Leif Åsbrink / SM5BSZ. Linrad initially served as the SDR frontend: it
controlled the radio hardware and sent IQ samples over the network to
linrad_dvb for decoding. The project has since grown into a standalone
receiver with direct SDR support. Rob has retained the name both as a link
to those beginnings and out of personal appreciation for Linrad, a program
he enjoys using. Linrad UDP input remains supported.
The AFEDRI network control follows the AFEDRI protocol and Linrad's
implementation; the signal meter also takes inspiration from Linrad.

| Component | Origin | Development by Rob Hardenberg / PE1ITR |
| --- | --- | --- |
| Application | Rob Hardenberg / PE1ITR | Interface, hardware control and receiver integration |
| DVB-T | [rbdvbt](components/dvbt/README.md) · PE1ITR | Receiver development and integration |
| DVB-T2 | [OnAir](https://github.com/adswill/OnAir) · adswill and contributors | Integration, recovery fixes and CPU optimizations |
| DVB-T2 GPU LDPC | OnAir · Direct3D 11 and Vulkan | GPU integration and an optimized Vulkan kernel |
| DVB-S/S2 | [LeanSDR / LeanDVB](https://github.com/pabr/leansdr) · pabr | Integration, telemetry and FEC improvements |
| DVB-S2 CPU LDPC | Ahmet Inan / xdsopl, adapted by [pabr](https://github.com/pabr/xdsopl-LDPC-pabr) | SIMD selection, batching and worker management |
| DVB-S2 GPU LDPC | OnAir LDPC code, tables and Vulkan backend; locally optimized kernel | Optional S2 helper, soft-bit conversion, original-input CPU fallback/retry, tests and measurements |
| DVB-T bonding | [dvb-channel-bonding](components/bonding/README.md) · PE1ITR, component 1.6.0 | Bonding library, receiver merger, partner control and integration |
| AM-ATV | [Linrad DVB AM-ATV module](components/amatv/README.md) and shared analog receiver code | PAL and SECAM D/K VSB video, selectable mono FM sound and frame stacking |
| FM-ATV | [atv-receiver-analog](https://github.com/pe1itr/atv-receiver-analog/tree/e51bb5a) · PE1ITR | PAL video, detector monitoring and frame stacking |
| FM-ATV FM1 detector and sync | Linrad `fmfix()` method · Leif Åsbrink / SM5BSZ | Eight-point FFT phase detector in FM1, the FM2 reference and the shared sync channel. [Detector source](components/fmatv/analog/dsp.c) |
| WBFM Splatterkiller | [Linrad FM interference suppression](https://sm5bsz.com/lir/fm/fmqrm.htm) · Leif Åsbrink / SM5BSZ | Rob Hardenberg / PE1ITR developed an automatic, two-sided Splatterkiller for WBFM. It detects and suppresses stronger adjacent stations above and below the listening frequency. His earlier FM-DX setup used two linked Linrad receivers. [PE1ITR’s FM-DX experiment](https://pe1itr.com/fmdx/splatter-killer-for-wideband-fm.htm) |
| DAB/DAB+ | [dab-monitor](components/dab/ORIGIN) · PE1ITR | Receiver, audio, data services and DX recovery |
| TSscatterFix | [TSscatterFix](components/tsscatterfix/README.md) · PE1ITR | Image recovery and application integration |

OnAir, by Kristijonas Adomaitis (adswill) and contributors, supplies the
complete DVB-T2 IQ-to-TS receiver core and the original GPU LDPC implementations.
This project integrates and extends that work. DVB-S/S2 reception uses
pabr's LeanSDR, including acquisition corrections by Ondřej OK1CDJ; the
separate LDPC helper originates with Ahmet Inan (xdsopl), adapted by pabr.
The P1 tables imported through OnAir also credit gr-dvbt2 by Ron Economos / W6RZ.
DAB uses OnAir's generic resampler, libsamplerate and FAAD2 for AAC audio.
The optional S2 GPU path reuses the OnAir-derived LDPC implementation; the S2
helper and CPU fallback are local additions. It is not a new independently
written LDPC decoder. Reference implementations and research influences are
listed separately in the [credits](docs/credits.md).

Bundled code retains its original author and license notices. See
[licenses and acknowledgements](docs/credits.md) for component licenses and
dependencies, and the [DVB-T2 provenance record](components/dvbt2/UPSTREAM.json)
for the imported OnAir revision and local changes.

Linux is the main development platform; a native Windows x64 package is also available, with the
[DVB-T2 performance limitations described below](#dvb-t2-on-windows).

This is the main development repository for **linrad_dvb**, the **DVB-T receiver
(rbdvbt)** and **TSscatterFix**, with DAB reception in its own [component](components/dab/README.md). Their source code, integration, tests and future
development are maintained together here.

![Linrad DVB receiving an 8 MHz DVB-T2 multiplex, with spectrum, constellation, service information and live video](docs/images/linrad-dvb-dvbt2.png)

*DVB-T2 reception at 570 MHz. Screenshot from an actual receive session.*

## Purpose

The main aim is to help amateur television DXers receive, identify and document
weak or intermittent stations. A short opening may yield a service name,
a few usable picture fragments or a DAB transmitter identification even when
continuous sound and video are not possible. The application brings those
observations, decoding controls and a reception log into one receiver window.

Linrad DVB turns raw radio samples (IQ) into analog or digital television and DAB+ radio.
It tunes a supported SDR, or accepts samples from Linrad or an IQ recording.
For DVB, it synchronizes and decodes the signal into an MPEG transport stream. You can watch
the received programme in the same window while checking signal strength,
spectrum, constellation and decoder errors. In DAB mode, it identifies the
ensemble and services, plays a selected DAB+ station and displays transmitted
text and MOT slideshow images. DAB+ audio requires FAAD2 support; legacy
DAB/MP2 audio is not decoded.

Use DVB-S/S2 and narrowband DVB-T for amateur digital television and weak-signal
experiments; use DVB-T2 for supported 8 MHz broadcast multiplexes. You can also
save a reception, replay it later, or forward the decoded stream to another
player. TSscatterFix provides a separate image-recovery view for incomplete
receptions. A manual reception log records stations and confirmed DAB TII codes,
with editing and ADIF export. Your saved station locator also supports distance
and antenna-bearing calculations. Headless mode is designed for DATV repeater installations,
where the receiver runs without a graphical interface.

```text
SDR / Linrad UDP / IQ file -> DVB decoder -> television, recording or network output
                          -> AM-ATV or FM-ATV decoder -> analog picture on screen or HDMI
                          -> DAB decoder -> DAB+ audio, text, slideshow and ensemble/TII info
BATC Knucker (ARM Linux) -> DVB-T transport stream -> television, recording or network output
```

## Videos

- [Watch video 1 on YouTube](https://youtu.be/F3bMFZxpWrI)
- [Watch video 2 on YouTube](https://youtu.be/3F3bCIXOU2w)

## Features

- Receive IQ from Linrad over UDP, a supported SDR, or a recorded IQ file.
- Live spectrum, waterfall, constellation and decoder status, with an adjustable
  IQ bandpass filter, receiver/converter offsets and PNG screenshots.
- Built-in DVB decoders, with parallel CPU LDPC for DVB-S2 and DVB-T2,
  optional experimental GPU LDPC for DVB-T2, and Linux GPU LDPC for PI6EHV DVB-S2.
- Experimental DVB-T bonding: detect two related 40 kHz channels in one IQ input
  and merge their MPEG-TS streams; shared and separate video/audio modes.
- Embedded VLC playback, service selection, EIT programme information and teletext.
- Switch live DVB video to external FFplay with NVIDIA CUDA decoding and Vulkan rendering.
- TSscatterFix image recovery from incomplete transport streams.
- IQ and MPEG-TS recording, IQ replay, UDP transport-stream output and SRT output.
- Parallel audio monitoring in USB, FM or FM-DATA, TCI and optional PCM UDP output.
- Editable CSV reception log: UTC time, RF frequency, service/provider, mode,
  decoder settings and DAB TII, with selected/all ADIF export as reception (SWL) records.
- My Station callsign/locator settings and a Maidenhead distance/bearing calculator.
- Headless operation and command-line pipeline inspection for automated receiver setups.

### Video Modes

The **Mode** selector lists the following seven television modes. Both analog ATV modes accept live IQ or a recording.

#### DVB-S

Receive QPSK television by setting the symbol rate and FEC to match the transmitter. Continuous acquisition with Viterbi decoding is the default for signals that may appear only briefly. Recovered MPEG transport stream packets feed the player, recorder or network output.

#### DVB-S2

Select the transmitter's symbol rate, constellation and FEC. The decoder uses soft-decision LDPC by default. Up to 333 ksym/s it searches continuously and processes one frame at a time. At higher rates it can batch frames for throughput. [Acquisition and LDPC settings](#dvb-ss2-short-openings-and-low-symbol-rates)

![Linrad DVB receiving DVB-S2 at 1291 MHz and 5 Msym/s](docs/images/linrad-dvb-dvbs2.png)

#### DVB-T

The built-in receiver decodes 2K QPSK OFDM for narrowband amateur television, including 40 kHz channels, and also supports 1 and 2 MHz bandwidths. Local pilot correction helps with frequency-selective fading. Experimental bonding can combine two related 40 kHz channels from one IQ input. On Linux, an RTL2832 hardware frontend can receive 6, 7 or 8 MHz multiplexes. [Pilot correction](#dvb-t-local-pilot-correction) · [Channel bonding](#experimental-dvb-t-bonding) · [Hardware inputs](#hardware-inputs-and-receive-modes)

#### DVB-T2

DVB-T2 supports the implemented **8 MHz broadcast modes**, with 8–20 MS/s IQ
input; 10 MS/s is a starting point. A B210-compatible receiver was also tested
at 9,142,857 samples/s, close to the native 64/7 MHz DVB-T2 rate, while retaining
8 MHz channel bandwidth. The device must actually support the selected rate.
MISO, inter-frame time interleaving and type-2/sub-sliced PLPs are not supported. [DVB-T2 component](components/dvbt2/README.md)

#### FM-ATV

Tune the wideband FM carrier, select **Mode → FM-ATV** and start reception. Use 20 MS/s as a starting point for PAL colour. **FM0** (default) uses phase differences for video. **FM1** uses an eight-point FFT. Experimental **FM2** uses that FFT estimate to suppress unusually large phase jumps in the direct detector. All three use a separate sync channel with adaptive line timing and vertical pulse detection across PAL fields. The internal screen and selected HDMI output show the same 4:3 PAL picture. Under the internal picture, the UTC timestamp appears alongside the callsign and locator configured in **Log → My Station**.

**Service info** shows the current FM detector, sync, colour burst and audio indicators, video SNR, line and raster frequencies, and a received-field counter. A grey lamp means the detector is inactive, blue means it is listening, and green means it has detected a signal. In FM-ATV mode the receiver extracts the **6.552 MHz NICAM sound subcarrier** from the demodulated television signal while you stay tuned to the wideband FM television carrier. Playback in FM-ATV mode is video only. The NICAM lamp turns green when the decoder receives valid frames. Changing **BW** during reception updates the detectors as the available bandwidth crosses their thresholds. The [FM-ATV component guide](components/fmatv/README.md) lists the sample-rate and bandwidth requirements for each indicator.

Above 10 MS/s, **Frame stacking** averages 1–30 PAL fields (default 6). Set the count in **Mode** or press **−** and **+** during reception. Service info shows the current and target counts. From 15 buffered fields, the display selectively filters noisy pixels and favours recent fields in moving areas. Receiver Control can toggle stacking and select **FM0** (default), **FM1** or **FM2** during reception.

#### AM-ATV

Tune to the **video carrier** of the vestigial-sideband AM signal (C3F) and select **Mode → AM-ATV**. Choose **PAL B/G** or **SECAM D/K** and set the mono FM sound carrier to **+5.5**, **+6.0** or **+6.5 MHz**. Start with 16 or 20 MS/s and leave **BW** off for colour and sound. The VSB channel filter is automatic. **BW** adds a narrower filter around the video carrier for DX. **Frame stacking** averages the selected 1–30 fields (default 6) on the internal 4:3 display and HDMI above 10 MS/s. The standalone worker and replay tests are described in the [AM-ATV component guide](components/amatv/README.md).

Under **Mode → AM-ATV → Video detection**, **Envelope** (default) recovers the picture from the signal amplitude. **Synchronous** follows the phase of the video carrier and falls back to envelope detection while acquiring it. Choose **Hybrid** when Envelope holds a rolling picture steady but Synchronous reveals more detail. Hybrid always takes line and field timing from Envelope and uses synchronous video whenever the carrier is locked.

On one 28.43-second off-air PAL recording at 12 MS/s, Envelope and Hybrid each held sync on 1,414 of 1,421 fields. Hybrid also confirmed PAL burst on 693 of those fields, compared with 516 for Envelope. Synchronous alone held sync on 20 fields. These figures describe one weak signal.

![Linrad DVB receiving the PE1ITR PAL test card on 434.750 MHz in AM-ATV mode](docs/images/linrad-dvb-am-atv.png)

#### AVM

Under **Mode → Video Modes → AVM**, choose **VU80, VU160, VU250, SH10, SH20 or SH40** for QPSK. For an 8PSK transmission choose **SH10-8PSK, SH20-8PSK or SH40-8PSK**. The number after VU or SH gives the occupied bandwidth in kHz. The menu lists the lowest tested SNR at which at least 90% of frames decoded in white noise, with narrower profiles first within each group. AVM’s reference curves give about 1 dB for SH QPSK, 2 dB for VU QPSK and 4 dB for SH 8PSK. [AVM reference measurements](https://github.com/m0dts/avm/blob/c917d54/avm/mer_thresholds.json) Credit for the AVM modem goes to **M0DTS**. [M0DTS’s AVM project on GitHub](https://github.com/m0dts/avm)

Set **Mode → Tune shift (kHz)** before starting reception to select a channel above (+) or below (−) the IQ center. For example, with SH10 at 48 kS/s, set the SDR center 12 kHz below the signal and enter **+12 kHz**. This places the SDR DC peak outside the 10 kHz channel. The **AVM tuning waterfall** beside Received video shows the channel before decoder lock. New rows appear at the top. The two vertical lines mark the channel edges around the current tune shift. SH10, SH20 and SH40 display search spans of 80, 160 and 320 kHz respectively. To cover each full span at zero tune shift, use IQ rates of at least 96, 192 and 384 kS/s respectively and disable the IQ filter. VU80, VU160 and VU250 use the main waterfall alone. Only the captured IQ band contains measurements. The waterfall starts at +12 dB unless a level is saved. The **Brightness** arrows adjust it in 3 dB steps. Press **W** to save the level. Point at the middle of a station to read its offset and the corresponding **Tune shift** setting. Reference IQ rates are 1 MS/s for VU and 48, 96 and 192 kS/s for SH10, SH20 and SH40 respectively.

Service Info shows signal sync and fragment CRC activity, the received station ID (tentative or CRC-confirmed), text message, audio profile, video format, fragment and byte totals, and a separate Last fragment section with sequence number, CRC status, frequency offset, BER, EVM, estimated MER in dB (from the reported EVM), and deep-fade percentage. The receiver plays WVT8 wavelet pictures and Opus or Codec2 3200 speech in the embedded player. Select an external player in Output if desired. The playback worker converts the pictures to MPEG-2 video, passes Opus through and converts Codec2 speech to Opus in a local MPEG transport stream. Audio-only and video-only transmissions also work.

The build uses the sibling `../avm-component` checkout and AVM 1.1.9 (`c917d54`) in `~/repoc/avm`. Set `AVM_COMPONENT_DIR` and `AVM_SOURCE_DIR` to use other locations. Playback requires the FFmpeg development libraries (libavcodec, libavformat and libavutil), libopus development files and libcodec2. With both sources present, `make` builds `avm_worker` alongside the receiver. For an existing worker elsewhere, set `avm` in the INI's `[paths]` section. For headless service monitoring use `--standard AVM --avm-submode SH10 --renderer embedded --run`. Choose `--renderer mpegts` to save a playable stream to a new file at the configured output path. To extract raw fragments directly, run `build/avm_worker 48000 s16 SH10 < input.iq > fragments.bin`.

### Audio Modes

#### DAB/DAB+

Tune to a Band III channel or enter a frequency, then choose a DAB+ station from the ensemble. The receiver shows dynamic text, MOT slideshow images and ensemble and country information, and can log confirmed transmitter IDs (TII). DAB+ audio playback requires FAAD2. Legacy DAB services using MP2 are listed without audio playback. Normal, weak-signal/DX and aircraft-scatter profiles are available, along with an optional fixed-IF mixer for the B210. [DAB reception](#dab-reception)

#### WBFM-CCIR

Select WBFM-CCIR for broadcast FM stereo with a 19 kHz pilot tone. When the station transmits RDS, Service Info shows the programme identification code (PI), station name (PS) and RadioText.
The [Splatterkiller](docs/usage.md#splatterkiller-voor-wbfm-omroepontvangst) automatically detects and suppresses interference from stronger FM stations on either side of the tuned frequency.

#### WBFM-OIRT

Select WBFM-OIRT for FM stations using polar stereo with a 31.25 kHz subcarrier. This mode also displays PI, PS and RadioText when the station transmits RDS.

#### NICAM-728

This mode receives stereo audio over a direct NICAM link between transmitter and receiver.
It is compatible with the NICAM-728 standard. The studio link uses the 11 additional-data bits in each NICAM frame for optional metadata. During an RDS RadioText message, the transmitter alternates between two types of frames. A station ID frame (AD10 = 0) carries one ASCII character of the eight-character station ID and its position. A RadioText frame (AD10 = 1, AD9–8 = 0) carries one byte of the UECP RadioText message in AD0–7.

**Output → RTP en UECP** lets you configure the UECP destination. When UECP output is enabled, the receiver forwards changed RadioText to that destination.

The same decoder can also pick up NICAM audio from the 6.552 MHz subcarrier in a demodulated video multiplex.

#### digiNICAM

**PE1PZN** developed the PzN digital audio modes and deserves full credit for them. I fully support his work and added digiNICAM reception to Linrad DVB so I could tune in to stations using these modes myself. [PE1PZN’s guide to the PzN modes](https://pe1pzn.nl/nicam7020/)

**Audio Modes → digiNICAM** receives a PzN stereo link. Choose **Auto**, or select QPSK at 80, 112, 192 or 256 kbit/s per channel, or DX (4GFSK) at 80, 112 or 192. Tune an IQ input to the carrier. For a detected QPSK signal the constellation shows measured, carrier-corrected symbols before the symbol decision. For DX (4GFSK) the same plot shows trellis soft bits, MSB horizontally and LSB vertically. Positive values favor 1 and negative values favor 0. Service info shows the selected and detected submode, frame sync, audio CRC, the station ID once all eight character positions have been received, the frame counter and the two received header data bytes in hexadecimal. Playback uses the local audio device and supports the same mute and RTP/Opus output as NICAM-728. The native decoder uses 32 kHz stereo internally.

Service Info shows MER to one decimal in all digiNICAM modes once frame sync is present and a 4096-symbol block is complete. For QPSK the receiver measures the corrected symbols against four diagonal points, estimating their common axis amplitude from the block. For DX it compares the equalized discriminator levels against the four ideal 4GFSK levels. Loss of frame sync clears the reading. The reported comparison of four PzN 192 QPSK constellation blocks at 436 MHz found a maximum difference of 0.53 dB from PlutoSky digiNICAM V2.14 readings taken shortly afterwards. The firmware averaging window is unknown.

V2.14 InfoData appears in Service Info, including full RadioText, broadcast clock, programme type, Music/Speech, TA and logo fragment progress. A completed JPEG appears between the signal meter and the VU meter. The status endpoint exposes these fields in the `diginicam` array and provides a `logo_url` for the completed image. digiNICAM uses the same UECP output as NICAM-728 and sends the station ID as PS along with changed RadioText.

The mode PE1PZN calls **NICAM B/G** on his website is compatible with this receiver’s [NICAM-728 mode](#nicam-728). This receiver does not implement **NICAM I**.

![Linrad DVB receiving digiNICAM at 1285 MHz](docs/images/linrad-dvb-diginicam.png)

## Weak-signal and DX reception

These options serve different purposes: acquiring a signal, recovering usable
data during a short opening, inspecting reception quality, and recording the
result. A visible constellation alone does not mean the programme is decodable.

### DVB-S/S2: short openings and low symbol rates

**Mode** exposes the DVB-S2 error-correction method, worker count, acquisition
mode and processing mode. **Soft-decision LDPC** is the default; **Bit-flipping**
is also available. The automatic settings follow the selected symbol rate:

| DVB-S2 symbol rate | Automatic acquisition | Automatic LDPC processing |
| --- | --- | --- |
| Up to and including 333 ksym/s | Continuous search | Low latency: one frame at a time |
| Above 333 ksym/s | Normal search | Throughput: batches of up to 32 frames |

Continuous search keeps looking for frames after unsuccessful acquisition;
low latency avoids waiting for a batch during a short signal opening. The
default is one LDPC worker; 1–8 are selectable. More workers are not always
faster, and these DVB-S2 controls do not configure the DVB-T2 worker pool.
DVB-S uses continuous acquisition and high-quality processing by default.
See [decoder measurements](docs/decoders.md) for the weak-recording comparisons,
including the 125 ksym/s DL4FBN reception tests. They are evidence for those
signals, not a universal sensitivity gain in dB.

On Linux, **Mode → Use GPU for DVB-S2 LDPC (experimental)** optionally moves
LDPC for **8PSK 3/4 normal frames (MODCOD 14, PI6EHV)** to the GPU. It is off by
default, requires soft-decision LDPC and takes effect at the next reception
start. GPU selection uses one executor; the saved CPU worker selection is
retained for CPU mode. Other frame types, an unavailable/failed GPU and frames
without valid GPU parity use the production CPU decoder. BCH stays on CPU.
The log identifies the GPU and reports GPU/CPU frame counts. Windows S2 GPU
support is not enabled. GPU video playback is a separate choice.

In two original-rate replays of the same 49-second PI6EHV recording on Linux
Ryzen 7 5800H / RTX 3050, decoder-plus-helper CPU time fell from a median
**46.44 s to 21.43 s (54% less)** with byte-identical TS and BBFRAME output.
This frees about half a CPU core over that source duration; it does not mean
54% less load across the whole machine. The full unpaced chain was slower
with GPU initialization included: **14.54 s versus 12.71 s on CPU**. The GPU
uses FP32 normalized min-sum rather than the production CPU's int8 corrected
min-sum; matching data on this recording does not establish equal sensitivity
under all conditions. Live reception and simultaneous video playback require
separate validation. See the [measurements](benchmarks/dvbs2-gpu-2026-11-16.json)
and [investigation](docs/dvbs2-gpu-pi6ehv-investigation-20261109.txt).

**D margin** in Service info shows reception reserve relative to a modulation/FEC
reference. DVB-S/S2 uses MER. The DVB-T 2K QPSK software decoder uses SNR
derived from constellation error and the Gaussian-channel reference for the selected FEC. Red is below 0 dB, orange is
0–2 dB and green is at least 2 dB. It is an aid to tuning, not a calibrated
guarantee of picture or audio; unsupported or unavailable values show `—`.

The built-in DVB-S QPSK Viterbi decoder selects a kernel at startup. For FEC
1/2, 3/4, 5/6 and 7/8 it prefers AVX2, then SSE2, with a generic fallback.
FEC 2/3 uses SSE2 when available and appears as `4/6` in the startup log.

DVB-S2 soft-decision decoding uses a separate LDPC helper. Portable Linux
x86-64 builds select the available AVX2 or SSE4.1 helper at startup, with a
generic fallback. An SSE4.1 CPU can therefore use SIMD even for one frame per
batch. Run `build/ldpc_tool --version` to check the selected SIMD widths.
See [DVB decoder settings](docs/decoders.md).

Service info retains CFO and IQ levels across brief telemetry gaps. The DVB-S2
constellation display retains points between monitor updates.

### Moon tracking for EME reception

Open **Log → Astronomical data**. Set your receiving locator under **Log → My Station**,
enter the DX station's locator, then select
**Apply full Doppler to DX grid at reception start**. Press **W** to save.
The tracker uses the nominal tuned receive frequency, including any converter LO and
receiver offset. IQ replay takes its center frequency from the recording metadata.
Leave the SDR on a fixed center with the whole echo channel inside its usable band.
For Linrad UDP, enter the actual RF center in Input. Include the converter LO in
the SDR configuration when using an external converter.

The station table shows geometric azimuth, elevation, distance to the lunar centre
in kilometres and one-way Doppler for RX and DX. The total is the signed sum
of the two Doppler contributions. Below it are the predicted echo RF, the applied mixer and the
decoder's measured frequency error when locked. A positive predicted shift
places the echo above the transmitter frequency. The IQ source mixes down by
`TX RF + predicted Doppler − IQ center RF` before channel filtering, buffering
and demodulation. Tracking takes over digital channel selection for that run.
The spectrum and full-band IQ recorder still see the fixed input band.
Tracking is available for software DVB reception and defaults to off.
Stop reception to change tracker settings. The DVB-T pilot correction has its
own switch in **Mode**.

Predictions use Astronomy Engine v2.1.19, the Moon's centre and station positions
at sea level. Live sources use host UTC at block reception. IQ replay uses capture
UTC plus the sample index, including after playback stalls or scheduled starts.
New recordings store `capture_start_unix_us` for the first block. Other recordings
can supply an ISO 8601 `recorded_at_utc` with a timezone in their JSON sidecar.
For older Linrad recordings the UTC in the filename approximates the first sample.
For a file without sample UTC, the astronomical window uses current UTC to show
both Moon positions and the predicted Doppler at the nominal receive frequency.
This is a display prediction. Applying correction to replay requires sample UTC,
a continuous recording, a known sample rate and its RF center.

For propagation simulations, PySim should write the UTC instant represented by
the **first output IQ sample** to the top-level `simulation_start_utc` in the
sidecar, e.g. **echo.iq.json** next to **echo.iq**. Example for 35 kHz DVB-T:

```json
{
  "simulation_start_utc": "2027-02-17T16:09:00.000000Z",
  "sample_rate_hz": 175000,
  "center_frequency_hz": 1299000000,
  "format": "cs16_le",
  "standard": "DVB-T",
  "bandwidth_hz": 35000
}
```

Write the actual output format, IQ center RF and sample rate. Both the
astronomical display and the mixer use `simulation_start_utc + n / sample_rate_hz`
for zero-based sample index `n`. This time takes precedence over recording
timestamps. Include a timezone (prefer `Z`), with up to six fractional digits
for microseconds. For a cropped or split file, advance its timestamp to the
first sample retained in that file.

### DVB-T local pilot correction

During acquisition it aligns Viterbi output to the OFDM symbol phase and
reduces wideband search work when timing correlation is weak.

For the built-in DVB-T 2K QPSK receiver, **Mode → Local pilot correction**
estimates the channel between nearby continual and scattered pilots in each
OFDM symbol. It corrects the phase of each data carrier and reduces the weight
of deeply faded carriers in the Viterbi decoder. Try it when reflections cause
frequency-selective fading. The option defaults to off and takes effect at
the next start. Press **W** to save it. The worker flag is
`--local-pilot-correction`.

### Experimental DVB-T bonding

The integrated receiver merger uses PE1ITR's **dvb-channel-bonding 1.6.0**
component. It discovers the partner channel from received announcements and
runs two DVB-T decoders on the same IQ input. The transmitter selects shared
transport with XOR protection or separate video/audio lanes; the receiver
recognizes the mode and merges the received streams before normal playback,
recording and network output. Separate lanes do not provide XOR repair.

**Mode → Disable automatic DVB-T bonding** keeps standalone reception active
while still detecting announcements; the Bonding indicator can then join
manually. The default recovery buffer is eight seconds. This is a local
experimental transport, not a claim of standardized DVB channel bonding or
guaranteed recovery. See [receiver operation and limitations](docs/dvbt-bonding.md)
and the [three recorded trials](docs/dvbt-bonding-drie-proeven-20261115.md).
The component is **GPL-3.0-only**, Copyright 2026 Rob Hardenberg / PE1ITR;
its [source record](components/bonding/ORIGIN) pins the licensing commit and
[LICENSE](components/bonding/LICENSE) contains the full terms.

### TSscatterFix: recovering pictures from incomplete reception

Enable **TSscatterFix** to reconstruct images from a parallel copy of the
received transport stream, particularly for repeated/static DATV test pictures.
Its recovery and candidate-ranking code can make fragments useful when the
normal video player cannot show a complete picture. The recovery panel shows
the result and estimated progress; **R** clears accumulated reconstruction.
It does not turn an incomplete reception into guaranteed continuous television.
The original stream to the player, recording and UDP output stays unchanged.
See the [TSscatterFix component](components/tsscatterfix/README.md).

### DAB: weak stations and aircraft scatter

Choose a profile under **Mode → DAB reception**:

| Profile | What it adds |
| --- | --- |
| **Normal** | Continuous DAB+ audio with independent ensemble/FIC and TII analysis. |
| **Weak signal / DX** | Extra phase-reference searches for timing/frequency/inversion and accumulation of CRC-validated identity fragments across captures. |
| **Aircraft scatter** | The weak/DX options plus temporal ranking and six overlapping 2.5-second analysis windows within each eight-second capture, to inspect short openings. |

The deeper DX analysis is separate from continuous audio decoding. It may
identify a station or transmitter without producing listenable audio; choosing
a DX profile does not apply all of its fallback processing to the audio path.
These profiles require more processing time. **Capture** is the progress of an
eight-second analysis capture, not receiver buffer occupancy.

**TII** lists transmitter codes, confidence and confirmation status. Confirmed
observations can be logged; ambiguous candidates remain identifiable as such.
See [DAB reception](#dab-reception) and the [DAB component](components/dab/README.md).

### Finding and preserving a weak signal

Use spectrum/waterfall and the signal-history meter to follow fading and short
openings. The **BW** IQ filter can suppress out-of-channel signals, but must
remain wide enough for the selected modulation. It cannot undo overload that
already happened in the radio. **USB**, **FM** and **FM-DATA** provide a separate
audio monitor while the digital receiver continues. **Record IQ** preserves a
reception for later replay; **P** captures the screen and **Log** records the
identified station. Compare fresh error-counter increments, not just lifetime
totals or the size of a constellation.

For DVB-S, DVB-S2, DVB-T and digiNICAM, the frequency display and arrow keys tune the IQ
center. Set **Mode → Tune shift (kHz)** while stopped to place the demodulator
elsewhere in that spectrum. For example, an IQ center of 1285.000 MHz and a
shift of +500 kHz put the demodulator at 1285.500 MHz. The vertical marker in
the spectrum and waterfall shows the shift, and both BW filter edges follow it.
The GUI rejects a shift that would put the channel or enabled BW filter outside
the usable IQ band. Press **W** to save `tune_shift_hz` in the active mode's
`[dvbs]`, `[dvbs2]`, `[dvbt]` or `[diginicam]` INI section. DVB-T2 tunes at the IQ center.

## Buttons and everyday controls

The top row selects the input, decoder and output. Controls in the spectrum
row open analysis tools or switch live functions. Mode-specific controls appear
only where applicable; hover over a control for its tooltip.

| Button or control | Function |
| --- | --- |
| **Input** | Select the SDR, Linrad UDP or an IQ file; configure sample rate, device arguments, gain-related options, tuning step and converter LO. Stop reception to change hardware settings. |
| **Mode → Tune shift (kHz)** | DVB-S, DVB-S2, DVB-T and digiNICAM each remember a signed shift from the IQ center. The demodulator and IQ bandwidth filter follow the marker in the spectrum and waterfall. Change the shift while stopped. |
| **Receive frequency (MHz)** | Click the displayed frequency to enter a receive frequency in MHz while reception continues; press Enter or Tune. Accepts a decimal point or comma and sets the IQ center including converter LO. Direct SDR input only. DAB switches to Free frequency for values outside the channel list. |
| **Mode** | Select DVB-S/S2/T/T2, DAB, AM-ATV or FM-ATV. Set symbol rate/channel bandwidth, modulation, FEC and guard interval where applicable; choose DVB-S2 acquisition/CPU/GPU LDPC, DVB-T bonding, DVB-T2 PLP/GPU LDPC, or DAB channel/profile. |
| **Output → Program Map Table (PMT)** | View the streams in each program. |
| **Output → Status endpoint…** | Configure the HTTP status endpoint. |
| **Output → Renderer** | Choose embedded or external video, a TS file, UDP or SRT output; configure the additional UDP copy. |
| **Output → RTP en UECP** | Send WBFM, NICAM, digiNICAM or DAB+ audio via RTP/Opus and WBFM, NICAM or digiNICAM metadata via UECP. Each output has its own destination. |
| **Presets** | Store and label up to ten receiver configurations. Recall them with the buttons below the constellation, arranged in five rows of two. |
| **Start SDR / Stop SDR** | Start or stop reception. The label changes for Linrad input and IQ-file playback. |
| **Record IQ** | Start/stop raw sample recording during live reception, with metadata for replay. This is different from saving decoded MPEG-TS through Renderer. |
| **BW** | Enable/bypass the IQ channel filter. The bracket keys adjust its width; DVB-T2 requires the full 8 MHz channel. |
| **Splatterkiller** | Toggle PE1ITR’s automatic, two-sided suppression of stronger adjacent FM stations. Inspired by SM5BSZ’s Linrad experiment, it checks above and below the tuned WBFM station while keeping the listening frequency fixed. [WBFM operating guide](docs/usage.md#splatterkiller-voor-wbfm-omroepontvangst) |
| **TSscatterFix** | Enable/disable separate picture reconstruction during DVB reception and show/hide its panel. |
| **Programs / DAB station list** | Click a DVB programme to switch the embedded player, or a DAB+ station to switch audio. Programs occupies the reconstruction-panel position when TSscatterFix is off. External DVB players select their own programme. |
| **EIT** | Toggle the programme details window. On HDMI, opening the window also shows the Nu / Straks overlay and its programme progress line. Closing the window hides the overlay. IQ replay uses the recorded sample time. |
| **Teletext** | Open broadcast teletext; enter a page or use **Vorige**, **Volgende**, **Index (100)** and **Reveal**. The button turns green when the service announces teletext. While waiting for the selected page, the counter shows the latest incoming page number. Received pages open from memory and refresh on reception. Use the coloured Fastext links beneath the page to follow broadcast destinations. |
| **TII** | In DAB, inspect transmitter IDs and log confirmed observations. Green indicates codes in the latest capture; **✓ Logged** marks an already logged ensemble/code combination. |
| **USB / FM / FM-DATA** | Toggle the parallel 3 kHz USB, 12.5 kHz FM or 20 kHz flat-audio FM-DATA monitor. Here USB means upper sideband. Only one monitor mode is active at a time. |
| **TCI** | Configure the monitor's TCI connection, audio output and optional PCM UDP stream. |
| **Log** beside FM-DATA | Capture the current service/ensemble in the reception editor; **Save reception** writes it to the log. |
| **Log** in the top menu | Open **RX log**, **My Station**, **Bearing** or **Application log**. |
| **Extern op GPU / Terug in venster** | Switch DVB playback between external NVIDIA FFplay and embedded VLC while reception continues. This accelerates video playback, not radio demodulation or LDPC. |
| **◀ / ▶** in DAB | Previous/next Band III channel, or the configured tuning step in Free frequency mode. |
| Spectrum/waterfall arrow buttons | Adjust the displayed noise-floor level and vertical range; these do not change SDR gain. |
| Signal-meter arrow buttons | Adjust level range, trace position and averaging/time scale. |
| **Help → Operating guide** | Receiver controls, keyboard shortcuts and command-line reference. |
| **Help → About** | Version, build details, credits and licenses. |

### Timed IQ playback with MSHV

Select a recording under **Input → IQ file**. Playback starts immediately by default.
For a recording aligned to a decoder time slot, enable **Start playback on the next whole minute**
and click **Play file**. The button shows an orange countdown. Click it again to cancel,
or wait for it to turn green when playback starts.

Enable **USB** for upper-sideband audio, or launch `linrad_dvb --usb` to enable the
monitor and TCI server when the window opens. In MSHV select **TCI Client RX1** and
**TCI Client Input**. The default server is `127.0.0.1`, port `40031`. Linrad DVB
sends mono receive audio even when MSHV requests two channels, so you can keep
your two-channel, int16 setting when switching servers.

Open **TCI** (**Alt+T**) to adjust **TCI audio output (dB)** during reception.
The range is −60 to 0 dB, with 0 dB as the default. This control adjusts the
level sent to TCI clients. Press **W** in the main window to save it.

### Keyboard shortcuts

With the main receiver window focused:

| Key or action | Function |
| --- | --- |
| **← / →** | Tune a direct SDR; move through DAB channels, or tune by step in Free frequency mode. With Linrad input, tune in Linrad. |
| **↑ / ↓** | Increase/decrease SDR gain. HackRF shows and adjusts LNA/VGA separately according to the policy below. |
| **[ / ]** | Narrow/widen the IQ filter within the receive mode's limits. |
| **U / F / D** | Toggle USB / FM / FM-DATA monitoring. |
| Click the spectrum | Tune the active audio monitor to the clicked frequency. |
| **Page Up / Page Down** | Tune the audio monitor down/up: 100 Hz for USB, 2.5 kHz for FM/FM-DATA. |
| **M** | Mute/unmute speaker audio; TCI audio continues. |
| **R** | Reset TSscatterFix reconstruction. |
| **Q** | Quit Linrad DVB. |
| **P** | Save a PNG screenshot of the whole main window. |
| **W** | Save receiver settings, including spectrum/waterfall settings. |
| **Alt+I / Alt+M / Alt+R / Alt+T / Alt+L / Alt+A** | Open Input / Mode / Renderer / TCI / Application log / About. |

For **HackRF**, the gain arrows first raise LNA from 0 to 40 dB in 8 dB
steps while VGA stays at 12 dB. Only then does VGA rise in 2 dB steps, up to
24 dB. **Input → RF amplifier (AMP)** independently offers Auto / Off / On;
Auto enables AMP when LNA reaches 40 dB. Older aggregate-gain configurations
start the new policy at LNA 32/VGA 12; **W** saves that migration. This avoids
the driver's earlier abrupt redistribution between LNA and VGA.

## Hardware inputs and receive modes

Input profiles cover HackRF One, USRP B210, RFspace SDR-IQ, AFEDRI Net,
RTL-SDR, FUNcube Pro+, LimeSDR Mini v1.x/v2, SDRplay RSP1A/RSP1B/RSP2, Airspy R2 and
Airspy HF+ Dual Port (VHF), and Pluto / PlutoSky RX1 via native libiio. Available receive modes depend on the device's
frequency range and sample rate; some integrations still need live hardware
validation. See [receiver setup and test status](docs/receivers.md).

Pluto and SDRplay now feed signed 16-bit IQ into the input pipeline directly.
Pluto converts its native samples to s16, and SDRplay requests CS16 from
SoapySDR. This avoids a float round trip on the full input stream.
For Pluto, set **IIO buffer (complex samples)** in the input settings or
`iio_buffer_samples` under `[pluto]` in the INI (default 65536).

On Linux with libusb-1.0, select **Input → MT Express (Serit FTS-4334)** to
tune the receiver directly. Set the frequency in kHz (144000–2450000),
antenna input, DVB-S or DVB-S2, symbol rate and modulation/FEC. Click the MHz display during reception to retune, or use the left and
right arrow keys for 1 kHz steps. An AFC search width of zero selects the
automatic range. Symbol rates up to and including 125 ksym/s select the
41.25 MHz demodulator clock automatically. Higher rates use 135 MHz.
The MT signal meter estimates broadband RF input before lock by interpolating
AGC1 and AGC2 against the MiniTioune indication in [G8GKQ’s BATC measurements](https://wiki.batc.org.uk/MiniTiouner_Power_Level_Indication).
The indicated range is −94 to −26 dBm; absolute calibration depends on the module and setup. The LNA gain display estimates the selected input gain from its
coarse and fine gain readbacks. Under Carrier recovery, select the phase
detectors for loops 1 and 2 (defaults Costas and Native).
Advanced carrier loop and lock threshold controls use raw
register codes, with −1 restoring the measured defaults. LNB power stays off.
**Scan spectrum and waterfall with second tuner** is enabled by default in the MT
input settings. Toggle it during reception to start or stop scanning. Each sweep
samples 61 frequencies in 1 MHz steps across ±30 MHz around the receive frequency on the same
antenna input. Each point measures relative power through the second tuner’s
5 MHz baseband low-pass filter (roughly 10 MHz full RF bandwidth). Adjacent
points overlap substantially, so narrow carriers appear broadened. Gray cells
indicate missing measurements. Press **W** to save the setting.
The independent USB worker supplies the transport stream to the player and
service selector and sends measured constellation points to the decoder view.
MER is estimated from the errors of 256 received symbols. D margin subtracts
the reference threshold for the detected modulation, FEC and frame length.
See the [MT Express implementation and sources](components/mt_express/README.md)
for register references and the origin of both meter scales.

On Linux, **Input → RTL-SDR (DVB-T hardware)** uses the kernel DVB driver
and the RTL2832 demodulator. Select the frontend by serial, enter the receive
frequency in kHz, and choose **6, 7 or 8 MHz** in Mode. FFT defaults to auto
(2K or 8K). Input also offers explicit modulation, code rate and guard interval.
The complete multiplex feeds Service Info, playback, recording and network output.
The receiver keeps waiting through loss of lock. The ordinary **RTL-SDR** input
uses IQ for software decoding and narrowband reception. Hardware DVB-T2
requires a different demodulator.

List frontends with `build/rtl_dvbt_rx --list-devices`. For example,
`build/linrad_dvb --source rtl_dvbt --rtlsdr-serial 1007 --sr 8000000`
opens the GUI with that frontend. The initial frequency is 436.100 MHz.

On Raspberry Pi (ARM Linux), the **BATC Knucker** demodulates DVB-T in hardware
and supplies an MPEG transport stream. Obtain `CombiTunerExpress` separately
from BATC's Ryde repository. It requires a 32-bit ARM (armhf) runtime, including
on 64-bit Raspberry Pi OS. Select **Input → BATC Knucker**, enter the full path
to the executable and press **W** to save it. Set the receive frequency in kHz
and choose the channel bandwidth under **Mode** (for example, 333 kHz).
The receiver detects the constellation, FEC and guard interval automatically.
See the [Knucker setup guide for the download and supported bandwidths](components/knucker/README.md).

The [native Windows package](docs/windows.md) includes DVB and DAB+ reception.
B210-compatible Kintex-7, HackRF and RTL-SDR have been used in native Windows
live checks; that does not validate every listed radio/driver combination.
Direct FUNcube Pro+, LimeSDR Mini and Pluto / PlutoSky RX1 are also implemented,
with their hardware-specific validation limits listed in the Windows notes.

DAB audio supports Mode I DAB+ with EEP-A/B protection; legacy DAB/MP2 and UEP
are not implemented. See [decoder details](docs/decoders.md) and [DAB limitations](components/dab/README.md).

## Tested computers and practical limits

The table summarizes reception on the tested computers. The Ryzen DVB-T2 measurements
date from **9 November 2026**.

| Computer/platform | Testing performed | What the results establish |
| --- | --- | --- |
| **Linux x86-64, AMD Ryzen 7 5800H — 8 physical cores / 16 logical processors** | Main development/build machine; recorded-IQ DVB-S/S2/T/T2 tests, live 8 MHz DVB-T2 with B210-compatible Kintex-7 and HackRF, and live DAB+ with RTL-SDR/B210. | B210 live intervals sustained about 19,400 TS packets/s with very few bad blocks. HackRF also approached that throughput after the LNA-first gain change, though losses remained in its measured interval. |
| **Native Windows x64, AMD Ryzen 5 5500H — 4 physical cores / 8 logical processors** | Live DVB-T2 with B210-compatible Kintex-7 and HackRF; RTL-SDR DVB-T/DVB-S and DAB+, plus B210 DAB+. GPU video rendering was also tried. | DAB+ comparisons had intervals without measured audio/IQ losses. Heavy DVB-T2 reception remained variable, with hardware overflows, decoder/FEC losses or jerky playback in several runs. |
| **Debian 13, Intel N150 — 4 physical cores / 4 logical processors** | Live Pluto DVB-S/S2, DVB-T reception and Intel hardware video tests. | Pluto sustained 14 MS/s with DVB-S at 333 ksym/s. At 10 MS/s IQ, DVB-S and DVB-S2 both decoded 2 Msym/s QPSK 3/4. [N150 measurements](#intel-n150-live-reception-and-video) |
| **Linux, Intel Core i5 (2012)** | Live Pluto reception at 1280 MHz on 8 December 2026. DVB-S QPSK, 125 ksym/s, FEC 2/3, continuous search. The startup log confirmed the SSE2 Viterbi kernel. | Over 33.8 s the decoder input kept up with the SDR at 4.00 MS/s. The SDR output queue reported zero dropped samples. The decoder delivered 2,487 TS packets and counted 964 uncorrectable packets (28% of good plus bad FEC packets). |
| **ODROID-XU4 and ODROID-N2** | Headless reception of low-bitrate DVB-S, DVB-S2 and DVB-T signals on both boards. | Both can serve as the receiver in a low-bitrate DATV repeater. |

The Windows test computer has fewer physical cores than the Linux machine.
These runs therefore **do not isolate an operating-system performance difference**.
Sample rates, gain, worker settings, radio and RF conditions also differed;
no precise CPU-speed ratio or universal reception limit follows from them.

Windows executables also undergo software tests **under Wine on the Linux
5800H**. Those tests check correctness and integration; they are not native
Windows radio/performance measurements. For a headless repeater configuration with RTL-SDR input
and SRT output, see the [headless setup guide](docs/headless.md).

### Intel N150 live reception and video

The 11 December 2026 Pluto tests used an IQ center of 1285.000 MHz. The table
shows changes in counters between endpoint snapshots. IQ rates are complex
samples per second, and symbol rates describe the received signal. All rows
used QPSK 3/4 and a +500 kHz tune shift except the indicated zero-shift run.

| Signal and receiver configuration | IQ rate | Interval | TS packets written | Good / bad FEC |
| --- | ---: | ---: | ---: | ---: |
| DVB-S, 333 ksym/s | 10 MS/s | 61.47 s | 18,823 | 18,823 / 0 |
| DVB-S, 333 ksym/s, before integer IQ input | 12 MS/s requested | 120.67 s | 11,105 | 11,120 / 1,441 |
| DVB-S, 333 ksym/s, integer IQ input | 12 MS/s | 134.19 s | 41,062 | 41,062 / 0 |
| DVB-S, 333 ksym/s, integer IQ input | 14 MS/s | 120.83 s | 36,977 | 36,977 / 0 |
| DVB-S, 2 Msym/s, before the AVX2 Viterbi update | 10 MS/s | 20.04 s | 329 | 359 / 1,887 |
| DVB-S, 2 Msym/s, AVX2 Viterbi | 10 MS/s | 32.23 s | 59,310 | 59,310 / 0 |
| DVB-S2, 2 Msym/s, zero shift | 10 MS/s | 36.58 s | 70,725 | 2,201 / 0 |
| DVB-S2, 2 Msym/s, +500 kHz shift | 10 MS/s | 40.72 s | 78,533 | 2,444 / 0 |

DVB-S counts FEC packets and DVB-S2 counts FEC frames. With integer IQ input
the standalone Pluto test also held 12 MS/s after startup, with zero IQ writer
drops. At 14 MS/s the live receiver reported full lock in all 25 snapshots,
and RX and decoder input both averaged 14.00 MS/s. The operator also tried
16 MS/s and observed interruptions. The next saved snapshot was taken after
returning to 10 MS/s, so the loss at 16 MS/s was not quantified.

At 2 Msym/s before the DVB-S Viterbi update, `top -H` showed the single
LeanSDR thread at 99–100% of one logical CPU. Pluto delivered 10 MS/s while
the decoder accepted about 4.1 MS/s and the writer queue filled. With AVX2
the decoder kept up at 10 MS/s, with zero writer drops and **2.768 Mbit/s**
of TS. These runs establish the change in throughput. A matched post-update
thread CPU measurement is unavailable.

On DVB-S2 the +500 kHz shift reduced the reported carrier offset from
+495.9 kHz to −3.98 kHz. TS throughput was 2.908 Mbit/s at zero shift and
2.901 Mbit/s with the shift. Both intervals had full lock at both endpoints.
The operator also reported good DVB-T reception at **2 MHz channel bandwidth**;
no packet-error counts were recorded for that observation.

On Debian 13.8 the Intel GPU completed separate FFmpeg H.264 encode/decode
tests with VAAPI and Quick Sync. Each test processed all 50 frames at 640×360,
25 fps, with zero reported drops. The build guide records the CPU instruction
sets, i915/iHD and VPL setup, and the commands used. [N150 build and Intel video tests](docs/linux-build-profiles.md)

### DVB-S live reception on the 2012 Intel Core i5

The 2012 Core i5 sustained the full 4.00 MS/s Pluto input with continuous
search enabled. The operator observed higher decoder CPU usage in this mode.
LeanDVB checks alternative synchronizations every block with continuous search
and once every 32 blocks with normal search. The SDR output queue peaked at
16.4 ms of its 508 ms capacity. The endpoint provided no process CPU percentage,
and the live test did not measure a scalar-to-SSE2 speedup on this i5.

### Separate offline DVB-S benchmark on the Ryzen 7 5800H

On the Ryzen 7 5800H, the scalar and SSE2 decoders processed the same synthetic
125 ksym/s QPSK IQ at FEC 2/3. Each time below is the mean of two complete
decoder runs on 8 December 2026. Within each search mode, both kernels produced
byte-identical transport streams.

| Search mode | Scalar | SSE2 | Speedup on Ryzen 7 5800H |
| --- | ---: | ---: | ---: |
| Normal | 0.77 s | 0.19 s | 4.1× |
| Continuous | 5.88 s | 0.79 s | 7.4× |

### DVB-T2 on Windows

**8 MHz DVB-T2 is demanding, and smooth, loss-free reception is not yet
established on the tested Ryzen 5 5500H Windows system.** A constellation or
high SNR can coexist with damaged or missing data and interrupted video.
CPU remains the default for demodulation and LDPC/BCH error correction.
**Mode → Use GPU for DVB-T2 LDPC (experimental)** separately enables optional
Direct3D 11 LDPC with CPU fallback; signalling, demodulation and BCH remain on
CPU. This implementation does not establish loss-free native Windows
reception. **Extern op GPU** controls video playback independently. The Linux
DVB-S2 GPU option described above is not enabled on Windows.

The GPU renderer made the picture substantially more watchable in the user's
Windows tests. One measured interval reached about 18,800 TS packets/s with
no new decoder-IQ or FEC-frame drops, while SDR hardware-overflow indications
remained. Other intervals were worse. This is useful reception, but not proof
that the underlying sample-loss problem is solved. See the saved
[Windows reception baseline](benchmarks/dvbt2-sdr-receive-2026-11-09.json).

The tested B210 setup used its own board-specific FPGA/firmware images and
`type=b200`. Using 9,142,857 samples/s, the AVX2 clock-correction path and four
background FEC helpers improved some measured intervals. The
`DECT2_THREADS=4` setting means four helpers plus the participating PLP thread;
it is not a four-core CPU limit. These are tested configurations, not a
universal prescription. See [Windows setup and profiling](docs/windows.md).

Check fresh counters separately: SDR hardware overflows, SDR output-queue
drops, decoder `input_dropped` and `fec_frames_dropped` describe different
loss points. The DVB-T2 "bad BCH" total also includes blocks skipped by the
decoder's recovery policy, so it is not solely a count of attempted BCH failures.
More processing headroom can help, but the remaining Windows loss cause has
not been pinned down to CPU capacity, USB transport, a driver or a single bug.
Avoid running decoder benchmarks alongside a live receiver when comparing it.

## Playback and reception logging

For GPU video playback, select **Output → Renderer → Embedded player** and click
**Extern op GPU** below **Received video** during reception. **Terug in venster**
or closing FFplay returns to embedded VLC while reception continues. This needs
FFplay with CUDA and Vulkan/libplacebo support; see the
[GPU player instructions](docs/usage.md#tijdens-ontvangst-overschakelen-naar-de-nvidia-speler).
DAB uses its own audio player and MOT slideshow.

Click **Log**, directly beside **FM-DATA**, while receiving to capture the current
digital service. Review the service and provider names (together identifying the
station), then click **Save reception**. The timestamp and tuning are captured
when the dialog opens. Nothing is logged automatically. The default file is `reception-log.csv`
beside the configuration file; override it with `[logging] file=/path/to/log.csv`.
Existing entries are preserved, and each saved entry is flushed and closed.
Frequency includes converter LO and digital receiver offset. With Linrad input,
check the manually configured frequency; it can be corrected in the log dialog.
IQ replay is marked `source=file`, with the current logging time.
The CSV `tii` field holds DAB transmitter identifiers and stays empty for DVB.
In DAB mode the main Log button captures the ensemble. Open **TII** in
the spectrum button row and use the **Log** button beside a confirmed code to capture that
transmitter, its ensemble, RF frequency and observation time. Candidates and
ambiguous codes remain visible but cannot be logged as confirmed detections.
The TII button turns green when the latest capture contains codes. The popup
aligns code, confidence, hits, detection status and log history in columns.
**✓ Logged** matches the ensemble name and TII against the saved reception log;
**New** identifies combinations not yet saved. Cancelling the editor does not
mark a transmitter as logged. **Country** in Service info uses the received
ensemble ECC and EId country bits; its tooltip shows both identifiers.

Open **Log → My Station** to enter **My Callsign** and **My Locator**, then click
**Save**. These settings are remembered across restarts and copied into new
receptions (including DAB TII entries). Both fields are optional; locators may
contain 2, 4, 6 or 8 characters. Each saved reception keeps its own station data,
even if you later change My Station. Older CSV logs remain readable and are
upgraded on the next save, leaving unknown station fields empty. Use the RX log
editor to fill those fields for older receptions when needed.

Open **Log → Bearing** and enter a destination Maidenhead locator to calculate
antenna direction from the saved **My Locator**. Results update as you type:
distance rounded to whole kilometres and initial bearing rounded to whole
degrees (0–359°, clockwise from true north: 0° north, 90° east). The short-path
calculation uses locator centres and a spherical Earth, so distances are approximate.
Locators of 2, 4, 6 or 8 characters are accepted, including lowercase input.

Open **Log → RX log** in the top menu to view and sort saved receptions, including
while the receiver is stopped. Choose **Add Manual** next to **Edit selected** to add
a reception by hand. The current UTC time, frequency, mode, symbol rate or bandwidth, and configured FEC
are prefilled and editable. Use
**His Callsign**, **His Locator**, **His report**, **His serial**, **My report** and **My serial**
for contest exchanges. In Add Manual, the middle column holds the other station’s
details, ATV contestcode and direction. The right column holds your station’s
details. Outside a contest, serials can be entered manually or left empty.
Use **Log → My Station** to set your callsign, locator and contact email, then
**Log → Contests** to prepare a participation. Choose a calendar edition or enter
its name, type and UTC period manually. Enter a four-digit transmitted code for
each band you will use. **Load calendar** is optional and uses curl in the
background. Participations are saved beside the CSV in `<logfile>.contests.ini`.
A new ATV QSO suggests the unique matching edition by time and band. Choose the
edition explicitly if periods overlap. Each edition starts at 001 on each band.
The editor suggests a serial only in an empty **My serial** field. Changing the
contest or band preserves an entered number, including its leading zeros.
The record stores the transmitted code, serial and station details used.
Double-click a row or choose **Edit selected** to
correct reception data, ATV points and direction. Enter the four digits received
during the contest in **ATV contestcode**, or leave it empty. Leading zeros are
preserved in the log and in the ADIF `SRX_STRING` field.
Edits replace that record atomically and reject stale edits if it changed on disk.
Select rows with Ctrl/Shift and use **Export
selected ADIF**, or **Export all ADIF** to save the entire list as an `.adi` file.
This follows the selected/all export workflow in [MSHV](https://lz2hv.org/node/10).
**Log → Application log** opens the pipeline/debug log (also available with Alt+L).

Ordinary reception exports use `SWL=Y`. All exports use UTC `QSO_DATE`/`TIME_ON` and MHz
`FREQ`/`FREQ_RX`. My Callsign exports as `STATION_CALLSIGN`, and My Locator as
`MY_GRIDSQUARE`, using the values saved in each reception. DVB uses `MODE=ATV`; the precise DVB standard, service, provider,
TII, source and full timestamp are retained in `APP_LINRADDVB_*` fields.
No callsign is inferred from a service name. Loggers requiring `CALL` may reject
broadcast reception records. ADI requires ASCII: readable names are transliterated,
with lossless UTF-8/base64 originals in `*_UTF8_B64` application fields when needed;
the CSV keeps the original UTF-8. See the [ADIF specification](https://adif.org.uk/318/ADIF_318.htm).
Symbol rate (DVB-S/S2), bandwidth (DVB-T/T2) and FEC are captured in the logbook
and included in the ADIF `COMMENT`, rather than additional ADIF fields. FEC uses
fresh decoder telemetry when locked, otherwise the configured value (`auto` for DVB-T2).
The optional contest fields export as `APP_VERON_ATV_POINTS` and
`APP_VERON_ATV_DIRECTION` (`ONE-WAY` / `TWO-WAY`), matching the existing
contestrobot ATV spreadsheet-to-ADIF converter. Empty fields are omitted.
Use **Link contest QSOs** in the RX log to review historical ATV rows in the
chosen period and bands. Linking keeps their existing serials. **Export contest
ADIF** reviews one participation by band and flags incomplete exchanges. The
VERON spreadsheet profile writes the operator contact address to `EMAIL`, uses
`CONTEST_ID=VERON_ATV` for ATV and DATV, and applies the V6 workbook band factors
and B-report thresholds when the points field is empty. Explicit points take
precedence. Contest exports preserve the logged exchange direction.

## IQ channel filter

The optional BW filter suppresses signals outside the selected channel before
the decoder. DAB and DVB share the same 8193-tap filter, with a fixed delay of
4096 samples and no sample-rate change. FFT plans are measured once before
reception, including when initially bypassed, so live enabling does not pause
the SDR for planning. On x86-64, SSE2 converts and rounds batches of samples;
other architectures retain scalar conversion. Filter coefficients and bandwidth
are unchanged. Bypass remains bit-exact and retains history for live enabling.

On the Ryzen 7 5800H, a 1.778112 MHz filter at 20 MS/s took a median **0.236 s
per second of IQ**, down from **1.044 s** (three runs, random s16 input, 65536-sample
blocks). Initial planning took about 0.7 s. These are standalone filter timings;
SDR/USB, decoding and display costs are additional. See the
[benchmark results](benchmarks/bandfilter-2026-11-06.json) and
[reproducible benchmark](dev/bench_bandfilter.c). A different FFT plan may change
rounding by one integer sample count; response, delay and strong-adjacent-signal
rejection are checked by `make test-bandfilter test-iq-shift`.

## DAB reception

Select **Mode → DAB**, then a Band III channel. The display shows, for example,
`12C · 227.360000 MHz`; **← / →** and the on-screen arrow buttons move one
channel at a time without restarting the SDR or worker. Sample rates follow the
selected hardware: **4096000 samples/s for B210** is the default when a lower
rate was configured; **2048000 for RTL-SDR** is supported. Wider rates such as
**8, 10 or 20 MS/s**, including non-integer multiples of 2.048 MS/s, are accepted
within the SDR's limits. The full sampled band remains visible in the spectrum;
only the decoder input is reduced to 2.048 MS/s. The connected device must
accept the requested rate; a coerced rate is reported instead of silently used.
Direct reception tunes the channel RF frequency. IQ replay and Linrad input
must already contain the selected channel; their channel labels do not retune
an external source.

The constellation and Service info panels keep their existing positions.
Service info shows the ensemble, station, Sync/FIC/Audio/Ensemble locks,
SNR, CP correlation, CFO, IQ levels, MER and FIC/audio counters. FIC counters
refer to the most recent DX capture. **TII** occupies the button row;
TSscatterFix, EIT and Teletext are hidden in DAB mode. The first discovered
DAB+ station starts automatically; click another station to switch.
Transmitted MOT slides replace the video panel and dynamic text appears
beneath the image. **M** mutes audio. No substitute station image is fabricated
when no slideshow is broadcast. DAB uses its own audio output; the DVB MPEG-TS
renderer and TSscatterFix do not apply.

DAB diagnostics are available through the receiver’s HTTP `/status` endpoint
(see below), without extra rows in the main window. The application receives
worker snapshots through a pipe and keeps them in memory; it does not write a
status JSON file. These include **IQ queue / IQ peak** in milliseconds
(2000 ms capacity), **Audio queue / Audio peak** in encoded frames (64-frame
capacity), **Audio drops**, **ALSA underruns**, **DX drops** and the last **DX time**
in milliseconds. Peaks and loss counters reset on channel change, and persist
across station changes. IQ drops count discarded radio IQ blocks; DX drops count
complete pending identification captures replaced under load. ALSA underruns
count playback EPIPE errors before recovery, including possible resume-after-mute
events; they are unavailable with audio output disabled. DAB playback requests a
300 ms device buffer to absorb burst delivery of decoded superframes, at the
cost of additional audio latency.

The endpoint also reports `rejected_superframe_candidates` (failed sliding
synchronization candidates, not a count of missing audio frames),
`damaged_audio_units` (audio CRC failures), `aac_decode_errors` (FAAD2 errors)
and `concealed_audio_frames` (access units replaced by a short fade to silence).
These counters also reset on channel change. They distinguish received or
decoded audio damage from output underruns; `dropped_audio` only counts overflow
of the encoded audio queue. Queue values exclude
work in progress, source/USB buffers and the sound device's playback buffer.
Unavailable measurements are omitted or null; check `telemetry_fresh` and
`telemetry_age_ms` before treating a snapshot as live.
The **Capture** percentage remains the progress of the eight-second identification
recording for short signal openings/scatter, not a queue-fill measurement.
Its length and analysis frequency are unchanged; compare DX time with the
8000 ms capture interval when checking whether analysis keeps up.

**Normal**, **Weak signal / DX** and **Aircraft scatter** profiles are available.
The latter two reuse dab-monitor's PRS fallback and partial FIC accumulation;
aircraft scatter also enables temporal ranking and subscans. TII decoding runs
on eight-second captures, separately from continuous station audio. See the
[DAB component](components/dab/README.md) for processing details and limitations.

For the B210 Kintex-7 external mixer, Mode also offers **fixed IF**, receive-port
selection and a separate **conducted LO output** switch/port. Both mixer and LO
output default to off. With 53 MHz IF and channel 12D, the requested LO is
176.072 MHz. The LO port connects to the mixer LO input; receive and LO cannot
use the same physical connector. The measured dab-monitor clock/tone settings
and startup conditioning are preserved. Hardware validation of this integration
is still required; the software tests use IQ recordings and UHD mocks.

For DAB outside the Band III channel grid, open **Mode**, check **Free
frequency**, and enter the frequency in MHz. Uncheck it to use the channel
list again. During reception, left/right tunes by the SDR tuning step in free
mode. The receiver's hardware range and DAB sample-rate requirements still apply.

### Network diagnostics

Open **Output → Status endpoint…** to switch the endpoint on or off immediately,
for any receiver mode. Set the listen address to `0.0.0.0` for access from other
computers, or `127.0.0.1` for local access. The default port is `8877`. Switch the
endpoint off before changing its address or port. Close the dialog and press
**W** in the main window to save the setting for the next start.

Enable network diagnostics on Linux or Windows with:

```sh
linrad_dvb --status-bind 0.0.0.0 --status-port 8877
```

Choose **Output → Network information…** to see the receiver’s endpoint addresses on the desktop and on active HDMI output. Closing the window also hides the HDMI overlay.

Open `http://RECEIVER-IP:8877/docs` for the offline API reference. Expand a route to see parameters, examples and responses. Import `/openapi.json` into Swagger UI or an API client.

Read `http://RECEIVER-IP:8877/status` in a browser, with `curl`, or from PowerShell:

```powershell
Invoke-RestMethod http://RECEIVER-IP:8877/status | ConvertTo-Json -Depth 12
```

Alternatively configure `[status]` with `enabled=true`, `bind=0.0.0.0` and
`port=8877`. Without configuration the endpoint is disabled; the default bind
address is `127.0.0.1`. `--status-port 0` disables a saved setting. On Windows,
allow the chosen TCP port through the firewall for the private network.
The endpoint uses plain HTTP on a trusted LAN. The desktop receiver accepts
control commands when **Allow remote receiver control** is checked in that same
dialog (or `control=true` in `[status]`). Anyone who can reach the port can then
operate the receiver. In headless mode the endpoint serves diagnostics only.

Send an HTTP `PUT` with an empty body to one of these paths.

| Path | Action |
| --- | --- |
| `/control/hdmi/1`, `/control/hdmi/2`, `/control/hdmi/off` | Open fullscreen DVB playback on the selected display (numbered from 1), or close it. Use the embedded player and select the HDMI audio device in the operating system. The receiver remembers the display at startup. White text on blue shows **No Signal**, **Init** during acquisition, and **Locked** until decoded pictures arrive. Read `hdmi_monitor` and `hdmi_state` in `/status`. |
| `/control/monitor/usb`, `/control/monitor/fm`, `/control/monitor/fm-data`, `/control/monitor/off` | Start or switch the parallel monitor for TCI-only audio, or stop it. DVB playback continues on HDMI. Tune through TCI. Read `monitor_mode` and `monitor_speaker_muted` in `/status`. |
| `/control/monitor/squelch/on`, `/control/monitor/squelch/off` | Enable or disable automatic squelch for voice FM. Defaults to off. Read the session setting in `monitor_fm_squelch_enabled`. |
| `/control/network-info/on`, `/control/network-info/off` | Show or hide the endpoint addresses on the desktop and active HDMI output. Read `network_info_visible` in `/status`. |
| `/control/osd/left`, `/control/osd/right`, `/control/osd/off` | Show or hide the HDMI information panel. Read `hdmi_osd` in `/status`. |
| `/control/start`, `/control/stop` | Start or stop reception using the current settings. |
| `/control/record/start`, `/control/record/stop` | Start or finish a full-band IQ recording during live reception. Poll `/status` for `iq_recording` and `iq_record_pending`. |
| `/control/frequency/144600000` | Tune the requested RF frequency in whole Hz. In DAB mode you can also use a Band III channel, e.g. `/control/frequency/5A`. Supports live tuning on inputs that support it in the GUI. |
| `/control/write` | Save the current settings to the active INI, equivalent to pressing **W**. |
| `/control/program/101` | During DVB reception with the embedded player, watch a program using its service ID. Read `programs` (ID, name and provider) and `selected_program` from `/status`. |
| `/control/fmatv/framestack/on`, `/control/fmatv/framestack/off` | Toggle stacking above 10 MS/s. A number from 1 to 30 instead of `on` or `off` sets the field count independently. Read `fmatv_framestack_enabled` and `fmatv_framestack_fields` in `/status`. |
| `/control/wbfm/fmdetector/{mode}` | Select `fm0` (phase difference, default) or `fm1` (eight-point FFT) in WBFM-CCIR or WBFM-OIRT, including during reception. Both modes share the **FM detector** setting in **Mode**. Read `wbfm_fmdetector` in `/status`. |
| `/control/fmatv/fmdetector/{mode}` | Select `fm0` (default), `fm1` or experimental hybrid `fm2` before or during FM-ATV reception. Read `fmatv_fmdetector` in `/status`. |
| `/control/tsscatterfix/on`, `/control/tsscatterfix/off` | Operate the TSscatterFix button. While enabled, the lower-right HDMI inset shows recovery progress until the recovered image is available. Read `tsscatterfix_enabled` in `/status`. |
| `/control/eit/on`, `/control/eit/off`, `/control/eit/toggle` | Open, close or toggle the desktop EIT window and the programme overlay on active HDMI output, just like the EIT button. Read `eit_overlay_enabled` in `/status`. |
| `/control/teletext/on`, `/control/teletext/off` | Show or hide the current page on the active HDMI output, or in the desktop Teletext window when HDMI is off. HDMI keeps playing audio. Closing it preserves the page selection. Read `teletext_visible` in `/status` for the current window state. |
| `/control/teletext/color/red` | Follow the current page’s red, green, yellow or blue Fastext link. Pages without color links can use the first four distinct page references in a dotted index as local shortcuts. Read `teletext_color_links` in `/status` for available colors and page numbers. |
| `/control/teletext/101` | Open page 100–899 on HDMI or in the desktop Teletext window during DVB reception. Poll `/status` for `teletext_page` and `teletext_page_received`. |
| `/control/preset/2` | Recall saved slot 1–10. An active receiver stops before loading the preset. Send start to resume. |
| `/control/mode/dvb-t` | Select DVB-T, DVB-T2, DVB-S, DVB-S2 or DAB while stopped. Mode names are case-insensitive. |
| `/control/rate/250000` | Set DVB-T bandwidth in Hz or DVB-S/S2 symbol rate in symbols/s while stopped. |
| `/control/gpu-ldpc/on`, `/control/gpu-ldpc/off` | Set the GPU LDPC preference for the current DVB-S2 or DVB-T2 mode while stopped. It applies at the next start. DVB-S2 GPU requires the Linux embedded soft-decision decoder. Read the preference from `configured_gpu_ldpc` in `/status`. |
| `/control/constellation/8psk` | Select QPSK or 8PSK in DVB-S2 while stopped. Names are case-insensitive. Read `configured_constellation` and `configured_fec` from `/status` after switching. |
| `/control/fec/1/2` | Select a FEC offered by the current mode and constellation while stopped. |

For DVB-S, DVB-S2 and DVB-T, `GET /status` reports `iq_center_hz`,
`tune_shift_hz` and `demod_frequency_hz`. The demodulator frequency is the
IQ center plus the signed shift. Set the shift in the Mode menu while stopped.

For example, `curl -X PUT http://RECEIVER-IP:8877/control/start` starts the
receiver. Commands return JSON. HTTP 200 acknowledges the command. For a 202
response, poll `GET /status` until `state` is `stopped` before the next command.
Errors include an `error` field. HTTP 400 indicates an invalid value, 403 disabled
control, 404 a missing command or preset, and 409 a conflicting receiver state
or a failed start/tune. Read `state` and `message` for subsequent pipeline events.
Status also includes `control_enabled`, `standard`, `rate`, `configured_fec`,
`configured_frequency_hz`, `active_preset` (0 for none), and `presets` with
each slot's number, label and saved flag. Press **W** to persist session settings.

The versioned JSON response contains `state`, `message`, `exit_code`, source,
standard, stage activity, `telemetry_age_ms`, `telemetry_fresh` and `recent_log`
(the latest 64 KiB of pipeline messages and worker stderr). DAB measurements,
including its `error` field, are under `dab`; DVB measurements and error counters
are under `decoder`. Missing snapshots are null. A stopped or stale snapshot is
marked `telemetry_fresh=false`; HTTP 200 means the status was retrieved, not that
reception is healthy. The endpoint stays available when reception stops or fails
in the GUI, until the application closes. With `--run`, it ends when the receiver
process exits. Errors before application startup remain on stderr.

#### Read received ATV Mosaic messages

With the status endpoint enabled, open `GET /dsmcc/messages` to read ATV Mosaic
messages received in the past hour, in reception order. This also works with
DSM-CC UDP output switched off. Each entry contains the original `message`,
its transport stream `pid`, the reception time `received_unix_ms` and a `cursor`.

Save the response’s `latest_cursor` after processing the entries. On the next
poll, use it as the value of `after` in `GET /dsmcc/messages?after=<cursor>`.
If the response reports `gap: true`, the receiver returns all retained entries
and you may have missed earlier messages. Messages expire one hour after first
reception. Stopping reception clears the history.

#### Select a program in a DVB transport stream

During DVB reception, use the **Programs** list in the GUI or select a service
through the HTTP endpoint. For HTTP playback control, choose the embedded player
in **Renderer** and enable **Allow remote receiver control**.

On the Linux receiver, list the discovered programs and the current playback
selection with `curl` and `jq`:

```sh
curl --noproxy '*' -s http://127.0.0.1:8877/status | jq '{programs, selected_program}'
```

Choose the `id` next to the desired program name. For example, if its ID is
`101`, switch to it while reception continues:

```sh
curl --noproxy '*' -X PUT http://127.0.0.1:8877/control/program/101
```

Run the first command again to confirm that `selected_program` is `101`.
Switching also selects that service for Teletext and program information.

#### DVB-T reception quality

For a headless repeater or the GUI, poll `GET /status` for numbers and
`GET /constellation` for the latest equalized QPSK points. Both routes describe
the primary DVB-T channel. With bonding this is the anchor. The separate
Python multichannel launcher has its own process topology and no HTTP server.

* `decoder.snr_db` estimates quality from the mean squared distance to the
  nearest ideal QPSK symbol after equalization. Higher values mean tighter
  clusters. `decoder.pilot_lock` reports pilot coherence. `decoder.mer_db`
  is null for DVB-T. Use the window below for trends during fading.
* `dvbt_health` contains the most recently completed decoder interval (normally
  about five seconds). `window_seconds` gives its actual duration.
  `snr_db_min/avg` and `pilot_lock_min/avg` are the minimum and mean of **chunk**
  estimates. They are null in a window with zero chunks. `weak_pilot_symbols`,
  `symbols` and `phase_repairs` count individual OFDM symbols. A phase repair
  records a correction attempt by the pilot phase tracker.
* `frontend_discontinuities` counts failed continuity checks,
  `low_pilot_drops` counts chunks withheld from decoding for weak pilots, and
  `fifo_drop_symbols` counts symbols discarded from the decoder queue.
  `iq_dropped_samples_total` and `iq_producer_waits_total` are cumulative
  decoder input-ring counters since worker start. A producer wait is a
  backpressure event. SDR hardware overflow counts belong to the SDR.
* `outer_state` and `outer_acquire_pending` give the last outer decoder state
  and pending acquisition bytes observed in that window. `rs_corrected`,
  `rs_uncorrectable`, `written_packets`, `cc_errors`, `transport_errors`
  and `sync_bad` are counts within the same window. Compare them with pilot
  quality to see whether the delivered transport stream is affected.
* `/constellation` returns up to 768 finite `[I,Q]` pairs under `points`.
  Plot both axes on the same scale. Ideal QPSK coordinates are ±0.707 on each
  axis. The response includes `configured_frequency_hz`, `standard`,
  `supported`, `received_unix_ms`, `age_ms` and `fresh`. Before the first
  frame the array is empty and the times are null. Other modes report
  `supported=false`.
* Each window and constellation frame has its own host receipt timestamp.
  Polling twice can return the same frame. `fresh` requires a running receiver
  and an age under two seconds for points, ten seconds for a completed health
  window. Check it before using a retained measurement. `dvbt_health` is null
  until the first window arrives.

Slow clients have a three-second deadline; at most sixteen connections are kept
open. Requests never wait for new IQ or decoder data. The standalone `dab_worker`
retains its legacy file output for existing scripts; `--status-stdout` selects the
same newline-delimited JSON stream used by the application. Slideshow and tuning
control files are separate from status and remain in use.

## Build and run

The complete application builds on Linux. You need:

- A C compiler, a C++20 compiler, Make, Bash, `pkg-config` and Rust/Cargo 1.70+.
- Development libraries for GTK 3, GLib, json-c, single-precision FFTW3,
  SoapySDR, UHD, ALSA, libsamplerate, libopus, libVLC 3, libzvbi and FFmpeg
  (`libavcodec`, `libavformat`, `libavutil`, `libswscale`).
- For DAB+ audio and slideshow: FAAD2 development files (`pkg-config faad2`).
  Our source-built libdxdabsdr handles Mode-I demodulation and EEP-A/B transport;
  FAAD2 decodes AAC. Without FAAD2/ALSA, FIC/TII decoding remains available.
- VLC codec plugins for playback and the drivers/firmware for your SDR.
  Native LimeSDR Mini support additionally requires LimeSuite at build time.

All decoder sources and Rust dependencies are included. No neighbouring
repositories or separately installed LeanDVB executable are needed for the
built-in decoders.

On Linux, DVB-T2 uses the physical core count when sizing its default worker pool. Linux supports portable and host-tuned builds. Run `bash tools/build.sh --profile native -j 4` on the target machine or use `--profile portable` for distribution within the same architecture. Add `--lto` to test C/C++ link-time optimization. Build directories, receiver configuration, measured timings and Intel video tests are described in [Linux build profiles](docs/linux-build-profiles.md).

From the repository root, run `bash tools/build.sh --help` for options and
first-install examples. To check, build and start the application:

```sh
bash tools/build.sh --check
bash tools/build.sh -j 4
cp -n linrad-dvb.example.ini linrad-dvb.ini
./build/linrad_dvb
```

On Linux Mint, Debian and Ubuntu, run `bash tools/build.sh --install-deps -j 4`
from the extracted source directory to install the required build packages and
build. Run the script as your normal user. For a 64-bit Ubuntu/Debian ODROID-N2
or N2+, use `bash tools/build_odroid_n2.sh --install-deps` for the board settings.

The build helper checks headers and link dependencies before building. For
FM-ATV it checks SDL2 and single-precision FFTW (`fftw3f`). On Debian, Ubuntu
and Mint, the helper also checks for `vlc-plugin-base`, which supplies runtime
plugins for the embedded VLC player. For playback, install the full VLC player
with `sudo apt-get install vlc`. The helper includes `vlc` when you run
`--install-deps`. With
`--check`, missing dependencies are reported with package commands for the
detected distribution (APT, DNF, Zypper or Pacman). Missing
optional drivers produce warnings. Select your receiver in **Input**, choose the
standard and parameters in **Mode**, then press **Start SDR**. Press **W** to
save settings to your local configuration. With Linrad input, tune the radio in
Linrad and match its UDP port, sample rate and IQ format.

An additional [DVB-T2 example](linrad-dvbt2-eindhoven.example.ini) contains the
570 MHz / 8 MHz settings used for reception in Eindhoven. Copy it to a local
configuration in the repository root and adjust the hardware settings:

```sh
cp -n linrad-dvbt2-eindhoven.example.ini linrad-dvbt2-eindhoven.ini
./build/linrad_dvb -c linrad-dvbt2-eindhoven.ini
```

Configuration paths containing `/` are relative to the configuration file.
Keep the example copies in the repository root so `build/` resolves correctly.

## Documentation

The detailed operating and development notes are mostly in Dutch.

- [Operation, playback, recording and audio](docs/usage.md)
- [Receiver inputs and hardware setup](docs/receivers.md)
- [Headless reception, SRT and ODROID-N2](docs/headless.md)
- [Decoder implementation and measurements](docs/decoders.md)
- [Component development](components/README.md)
- [Licenses and acknowledgements](docs/credits.md)

To inspect a pipeline without opening a receiver:

```sh
./build/linrad_dvb --print-pipeline --standard DVB-S2 --sr 125000 --fec 1/2
```

Use `--headless` to run without the GUI, and `--help` for command-line options.
The compiled `linrad_udp_to_stdout`, `sdr_to_stdout` and `iq_file_to_stdout`
programs in `build/` supply IQ to the application and can also be used directly.

## Repository layout

| Path | Contents |
| --- | --- |
| `src/` | Application, GTK interface, hardware inputs and component adapters |
| `components/` | Maintained DVB-T, DVB-T2, DAB and TSscatterFix components |
| `third_party/` | Bundled LeanSDR and LDPC sources, licenses and provenance |
| `tests/` | Regression tests, fixtures and hardware simulators |
| `tools/` | Linux/ODROID-N2 build scripts and Windows cross-build/dependency tools |
| `dev/` | Source packaging, test fixtures and decoder experiments |
| `benchmarks/` | Decoder and IQ-filter measurement reports |
| `docs/` | Detailed documentation and the README screenshot |
| `*.example.ini`, `direwolf-pcm.conf` | Example receiver and audio configurations |

The retired shell pipeline and its Python input helpers are no longer shipped.
Local settings, recordings, builds, logs and other screenshots are excluded by
`.gitignore`. The application and its tests do not depend on those retired files.
Repository paths in published benchmark reports are relative to the repository root;
`../` identifies optional neighbouring research checkouts. The referenced local
IQ recordings are not included and are not needed to build the application.

## Development and source packages

The application version is stored in `VERSION` (initially `0.1.0-dev`). Both
Linux and Windows builds embed that version, the full Git commit and a
`clean`/`dirty` source marker. **About** shows these details at the top,
with a link to the commit and the compilation date/time. They are also
available without a display or INI file via `linrad_dvb --version`, and in
the HTTP `/status` response's `build` object.

For a GitHub release, update `VERSION` (for example to `0.1.0`), commit the
release changes, tag that commit `v0.1.0`, then build from the clean checkout.
The resulting build ID is `0.1.0+g<12-character-commit>`. Uncommitted changes,
including untracked files, append `-dirty`; the displayed commit then identifies
the base revision, not all local changes. Builds from a source ZIP without Git
retain `VERSION` but explicitly report an unknown commit/source state.
The metadata is refreshed automatically on each build invocation, including
after a checkout or commit; an unchanged header does not force recompilation.
Compilation timestamps use the compiler's local time and are not unique IDs
or binary checksums. The Windows ZIP filename remains
`dist/linrad_dvb-windows-x64.zip`.

```sh
make test        # full regression suite
make package     # build and copy component licenses into build/
make dist        # create dist/linrad_dvb-source.zip
```

Building uses Bash and Make; Python is only needed for development utilities,
source packaging and tests. Tests require Python with NumPy; media tests also use FFmpeg with libx264/libx265.
GUI checks use `broadwayd` when available. Tests use synthetic data and local
simulators; they do not replace reception checks with real signals.

An experimental [native Windows x64 package](docs/windows.md) can also be built
with `tools/build-windows.py` and `dev/package_windows.py`. It bundles its DLLs
and plugins and does not require WSL. See the Windows notes for input support
and validation limits.

The source ZIP includes documentation, the screenshot, tests, decoder sources
and licenses. It uses the current files on disk, including uncommitted changes,
and builds without Git. It excludes local settings, recordings, build output,
the retired workflow and Git history.

## License and credits

Linrad DVB and its DVB-T receiver are licensed under **GNU GPL version 3 only
(`GPL-3.0-only`)**. Copyright (c) 2026 Rob Hardenberg / PE1ITR.
See [LICENSE](LICENSE) for the full terms and [NOTICE](NOTICE) for the scope.
These terms permit use, modification and redistribution, including
commercially, with the applicable notices and corresponding source. The
DVB-T bonding component developed by PE1ITR is also explicitly GPL-3.0-only.

Bundled components retain their own licenses and author notices. The earlier
MIT notice for project-owned code is preserved in
[MIT-legacy.txt](docs/licenses/MIT-legacy.txt); permissions already granted for
earlier releases remain in effect.

The bonding source owner added GPL-3.0-only notices and the full license in
commit `89100be`; the receiver imports that exact version. See its
[source record](components/bonding/ORIGIN) and [license](components/bonding/LICENSE).

Thanks to the authors and contributors of LeanSDR / LeanDVB, xdsopl LDPC,
OnAir, gr-dvbt2, Linrad and the SDR, media and GUI libraries used here. Full attribution,
component licenses and source provenance are in
[licenses and acknowledgements](docs/credits.md).

### Analog receiver origins and references

The AM-ATV worker, VSB filter, picture-carrier tracker, Hybrid detector routing and SECAM colour decoder were developed in this repository. AM-ATV shares the raster timing, PAL colour decoder, FM sound demodulation and field display with the FM-ATV integration. The television parameters follow the conventional analog systems described in ITU-R BT.470. [AM-ATV source and replay tests](components/amatv/) · [ITU-R BT.470](https://www.itu.int/rec/R-REC-BT.470/en)

FM-ATV integrates Rob Hardenberg’s **atv-receiver-analog**. Its FM video de-emphasis follows the historical ITU-R F.405-1 characteristic. FM1 follows the eight-point phase detection method in Leif Åsbrink’s Linrad `fmfix()`, also used by the shared sync channel. The NICAM monitor incorporates a decoder from PE1ITR’s separate Apache-2.0 NICAM project. [Source provenance and notices](docs/credits.md#analog-television) · [ITU-R F.405-1](https://www.itu.int/rec/R-REC-F.405/en)
