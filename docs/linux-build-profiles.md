# Linux-buildprofielen en Intel N150

Bouw de native versie op de machine waarop de ontvanger gaat draaien. In de eerste kolom staan de Make-instellingen. Dezelfde selectie werkt via `tools/build.sh --profile native --lto`.

| Selectie | Standaardmap | Compilerbeleid voor C/C++ |
|---|---|---|
| `PROFILE=default` | `build` | Bestaande instellingen. C op O2, C++ en DVB-T-kern op O3. Op x86 kiest de DVB-S2-helper tijdens bouwen zijn ISA. |
| `PROFILE=portable` | `build-portable` | Dezelfde optimalisatieniveaus en de baseline van de doelcompiler. Op x86-64 gebruikt DVB-S2 een baseline-helper met een afzonderlijke AVX2-helper. |
| `PROFILE=native` | `build-native` | O3, `-march=native -mtune=native` voor de C/C++-code. Op x86-64 is impliciete floating-pointcontractie uitgeschakeld. |
| Extra `LTO=1` | suffix `-lto` | `-flto` bij compileren en linken. De Rust FEC-bibliotheek gebruikt haar eigen bestaande Cargo-releaseprofiel op opt-level 3. |

`make PROFILE=native build-config` toont de doelarchitectuur, host-SIMD, door de doelcompiler ingeschakelde SIMD, vlaggen en uitzonderingen. Een gemengde C/C++-linkproef controleert ook de LTO-plugin. Globale targetmacro’s beschrijven de baseline van de binary. Afzonderlijke kernels kunnen tijdens uitvoering extra instructies gebruiken. Bij cross-compilatie hoort het portable profiel bij de doelcompiler en diens sysroot. Gebruik voor distributie een compiler met de bedoelde ISA-baseline en bijpassende systeembibliotheken. Eigen `CFLAGS`, `CXXFLAGS` en `LDPC_NATIVE` kunnen die keuze veranderen.

Op een vers uitgepakt project op de N150 gebruikt deze bouwopdracht de helperpaden uit de meegeleverde voorbeeld-INI:

```sh
bash tools/build.sh --install-deps --profile native --build-dir build -j 4
cp -n linrad-dvb.example.ini linrad-dvb.ini
./build/linrad_dvb --config linrad-dvb.ini
```

Gebruik bij apart vergelijken de drie standaard profielmappen. Wie een eigen `BUILD_DIR` kiest, gebruikt een verse map per profiel, compiler en set vlaggen. De voorbeeld-INI verwijst voor `[paths] sdr`, `linrad` en `iq_file` naar `build/`. Kies in een aparte test-INI de overeenkomstige profielmap als de volledige keten daarmee moet draaien.

## DSP en threads

De eerdere build gebruikte FFTW3f met gemeten FFT-plannen voor het IQ-filter. DVB-T2 had al eigen runtime-dispatch voor AVX2/FMA, een generiek pad en op ARM specifieke NEON-kernels. Op de N150 rapporteert Linux vier fysieke cores met vier logische CPU’s, SSE4.1/4.2, AVX, AVX2, FMA en AVX-VNNI. Er is geen handgeschreven VNNI-kernel toegevoegd. De bestaande LDPC- en complexe-floatberekeningen vragen andere bewerkingen dan een integer-dotproduct.

Op de Ryzen-referentie vectoriseert GCC in de native configuratie de complexe vermenigvuldiging van frequentiebins en het schalen van float-IQ met 32-byte vectoren. De SSE2-conversies en FFTW-plannen blijven in gebruik. De vectorisatie is reproduceerbaar met:

```sh
cc -O3 -march=native -mtune=native -ffp-contract=off -fopt-info-vec-optimized -c src/iq_bandfilter.c -o /tmp/iq-bandfilter.o
```

De frequentiebinvermenigvuldiging is een kandidaat voor een VOLK-kernel. VOLK was op de meetmachine niet geïnstalleerd. De huidige lus is al gevectoriseerd en een vervanging zou zowel de afronding als de verwerkingstijd opnieuw moeten valideren. De eigen DVB-T2-FFT heeft eveneens bestaande numerieke regressies. FFTW wordt gebruikt in de paden die er al op zijn ingericht.

Globale fast-math is ongeschikt voor de bestaande invoercontrole. Met GCC 15.3.1 gaf de productie-functie `iq_bandfilter_valid(INFINITY, 0)` bij O3 nul terug en bij O3 plus `-ffast-math` één. Voor native x86 bewaart `-ffp-contract=off` de afzonderlijke afrondingen bij gewone vermenigvuldiging en optelling. Expliciete FMA-intrinsics blijven bruikbaar in de bedoelde kernels. De klokcorrectie heeft aanvullend `-mno-fma` op haar vertaaleenheid vanwege haar expliciete non-FMA AVX2-functie.

De DVB-T2-pools tellen op Linux fysieke cores binnen het CPU-affiniteitsmasker via `thread_siblings_list`. De aanroepende thread werkt mee. Vier beschikbare N150-cores geven daardoor drie helpers per automatisch aangemaakte pool. De bovengrens is acht helpers. De bestaande big-coreselectie geldt voor de decodepool. Bij ontbrekende sysfs-topologie dient het aantal toegestane logische CPU’s als terugval. `DECT2_THREADS` overschrijft de automatische keuze. Deze instelling begrenst de helpers per pool. Ook de frontend, speler en overige ontvangerthreads kosten CPU-tijd. `-j 4` bepaalt alleen hoeveel bouwtaken parallel lopen.

## Metingen en regressies

`python3 dev/bench_build_profiles.py` vergelijkt de drie buildvarianten met dezelfde deterministische s16-IQ-invoer, FFTW, 10 MS/s, 8 MHz bandbreedte en 30 miljoen samples per meting. Zes herhalingen wisselen de startvolgorde af. De gerapporteerde tijd sluit FFT-planning uit en omvat de blokkopie en filtering. Voer de proef uit zonder gelijktijdige ontvanger of andere benchmark.

| Ontwikkelhost, GCC 15.3.1, FFTW 3.3.10 | Portable | Native | Native + LTO |
|---|---:|---:|---:|
| Ryzen 7 5800H, mediane verwerkingstijd | 264,33 ms | 241,62 ms | 238,73 ms |
| Minder tijd ten opzichte van portable | — | 8,6% | 9,7% |

De extra 1,2% tussen native en native + LTO is klein ten opzichte van de spreiding. LTO is daarom optioneel. Dit zijn componentmetingen op de Ryzen. Voor realtime ontvangerwinst op de N150 moeten op dezelfde opname of bij gelijke ontvangstinstellingen ook IQ-verlies, FEC-verlies en TS-doorvoer worden vergeleken. [Ruwe Ryzen-metingen](../benchmarks/linux-build-profiles-2026-12-10.json)

Portable, native en native+LTO zijn op de Linux-ontwikkelhost gebouwd. Alle drie leveren bij 1.834.765 klokcorrectiesamples dezelfde hash `2e5c26d1d11d65f3` op het generieke en AVX2-pad en slagen voor de pipelinetest. De portable kloktest levert onder QEMU met de CPU-modellen Conroe en Nehalem zonder AVX dezelfde hash. Alle drie decoderen de 8K- en 32K-regressies met respectievelijk 38.192 en 83.475 inhoudelijk gecontroleerde TS-pakketten. De geautomatiseerde ODROID-buildhelpertests controleren ook de ARM-configuratie. Een fysieke ARM64-run is niet uitgevoerd.

## Intel-video op de N150

Op Debian 13.8 met GCC 14.2.0 gebruikt de GPU de i915-kerneldriver en iHD 25.2.3. `vainfo --display drm --device /dev/dri/renderD128` werkte na het verlenen van lees- en schrijftoegang voor de sessie via groep `render`. VAAPI rapporteert onder meer MPEG-2-, H.264- en HEVC-decodering en low-power H.264- en HEVC-encoding. De H.264-proef codeerde en decodeerde alle 50 testframes van 640×360 bij 25 fps, met nul gemelde framedrops. Dit is een functionele codecproef. [Intel Media Driver](https://github.com/intel/media-driver)

```bash
set -o pipefail
ffmpeg -v error -vaapi_device /dev/dri/renderD128 -f lavfi -i testsrc2=s=640x360:r=25 \
  -frames:v 50 -vf 'format=nv12,hwupload' -c:v h264_vaapi -low_power 1 -qp 25 -f h264 - |
  ffmpeg -v error -hwaccel vaapi -hwaccel_device /dev/dri/renderD128 -hwaccel_output_format vaapi \
    -f h264 -i - -progress pipe:1 -f null -
```

De ingebouwde VLC-speler vraagt softwaredecodering en levert pixels via callbacks aan GTK. De externe GPU-knop vraagt CUDA. Voor Intel-decodering is de bestaande custom renderer een ingang voor bijvoorbeeld mpv met `--hwdec=vaapi {input}`; controleer bij echte weergave de gekozen decoder en video-output. De SRT-repeater gebruikt softwarefilters voor deinterlacing, schalen, beeldverhouding, padding en fps, gevolgd door libx264. Een VAAPI-encoder zou na die filters NV12-upload vereisen. Overstappen op GPU-videofilters vergt een aparte controle van interlacing en beeldverhouding. Voor productie zijn ook rate-control, GOP, bitrate, latency en een beschikbare softwareterugval van belang. De codecproeven staan los van DVB-demodulatie en LDPC. [FFmpeg-hardwareopties](https://ffmpeg.org/ffmpeg.html)

Quick Sync werkte op dezelfde N150 via FFmpeg met `--enable-libvpl`, de VPL-dispatcher en de Intel GPU-runtime uit `libmfx-gen1.2`. De eerste proef zonder die runtime stopte bij sessie-initialisatie met MFX -9. Vervolgens weigerde de encoder de met `-global_quality 25` gekozen rate-controlmodus. Met `-q:v 25` (CQP) zijn alle 50 frames gecodeerd en gedecodeerd, met nul duplicaten en nul gemelde framedrops. Voor SRT is een aparte bitratebegrensde proef nodig. De laatste FFmpeg-voortgangsregels uit deze korte controles meten geen bruikbaar snelheidsverschil tussen VAAPI en QSV. [Debian GPU-runtime](https://packages.debian.org/trixie/libmfx-gen1.2) · [FFmpeg QSV-rate-control](https://ffmpeg.org/ffmpeg-codecs.html#Ratecontrol-Method)

```bash
set -o pipefail
device=(-init_hw_device vaapi=va:/dev/dri/renderD128 -init_hw_device qsv=qs@va)
ffmpeg -v error "${device[@]}" -filter_hw_device qs -f lavfi -i testsrc2=s=640x360:r=25 \
  -frames:v 50 -vf 'format=nv12,hwupload=extra_hw_frames=32' -c:v h264_qsv -low_power 1 -q:v 25 -f h264 - |
  ffmpeg -v error "${device[@]}" -hwaccel qsv -hwaccel_device qs -c:v h264_qsv \
    -f h264 -i - -progress pipe:1 -f null -
```
