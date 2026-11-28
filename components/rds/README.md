# Broadcast RDS decoder

This standalone C module consumes the real FM multiplex at 240 kHz, before stereo decoding or audio de-emphasis. It has no GUI, audio device, network or third-party decoder dependency. The caller owns the decoder, calls `rds_sample` for each sample, and reads a copy of the current result with `rds_snapshot`. Call `rds_reset` at a tuning discontinuity.

The receiver mixes the 57 kHz subcarrier to complex baseband. Eight staggered biphase timing hypotheses produce differential bit decisions independently of the stereo pilot. Two adjacent checkwords in the proper sequence select one decoding phase. Four consecutive missing blocks release synchronization. The RDS indicator requires three aligned valid blocks and expires after half a second of multiplex samples without a valid block. The GUI independently times out missing worker reports.

PI confirmation requires two separate checkword-valid PI observations on the selected phase within half a second. A contrary PI starts a new candidate. Block C′ can repeat the PI when a valid block B declares a version-B group. No bit correction is performed. Unconfirmed candidates never appear as identified stations. Reacquisition starts a new sequence of observations.

PS segments from groups 0A/0B require matching repeats. Groups 2A and 2B supply RadioText, displayed from segment zero to the first gap or carriage return. Text is associated with the confirmed PI through the group's own valid A and B blocks. Changes to PI, RadioText A/B or format clear the relevant assembly. A short fade preserves the last confirmed identification. WBFM live retunes use the SDR's accepted-byte boundary and a new report generation to discard old identification and queued IQ.

The implementation and synthetic fixtures were written for this repository from the published protocol. Relevant references are IEC 62106-1 (modulation and block coding), IEC 62106-2 (group semantics) and IEC 62106-4 (basic character set). The [NRSC specification](https://www.nrscstandards.org/standards-and-guidelines/documents/archive/nrsc-4-1998.pdf) also describes the classical block offsets and differential biphase coding. External MPX recordings used for comparison are not bundled.

Run `make test-rds` for signal-level protocol tests. `make test-wbfm` also exercises the radio worker, including its monitor packets and stations on either side of a tuning boundary.
