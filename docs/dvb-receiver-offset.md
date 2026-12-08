# DVB-S en DVB-S2 bij een DC-piek in het spectrum

Sommige SDR’s laten een sterke piek zien bij 0 Hz in het IQ-spectrum, precies
op de middenfrequentie van de ontvanger. Valt een smal DVB-S- of DVB-S2-signaal
over die piek, dan kan de constellatie vervormen en kan de decoder moeilijker
lock krijgen of meer pakketfouten maken.

**Bij een contestsignaal tot en met 125 ksym/s is +200 kHz een goed startpunt.**

1. Stop de ontvangst en open **Input / SDR**. Vul bij **DVB receiver offset (kHz)**
   de waarde **200** in.
2. Controleer de berekende DVB-ontvangstfrequentie. Voor een station op
   **1280,000 MHz** zonder externe converter hoort het SDR-midden bij deze
   offset op **1279,800 MHz** te staan.
3. Start de ontvangst. In het spectrum en de waterval staat het gewenste signaal
   nu 200 kHz rechts van het SDR-midden. De DC-piek blijft in het midden.
   De software schuift het gekozen kanaal digitaal naar 0 Hz voor de demodulator.
   Beoordeel het resultaat aan de constellatie, MER en goede en foute FEC-pakketten.

Kies een IQ-samplerate waarbij het hele kanaal op die offset binnen de bruikbare
SDR-band past. Bij 125 ksym/s en 35% roll-off is het kanaal ongeveer 169 kHz
breed. De dichtstbijzijnde kanaalrand ligt bij +200 kHz dus ongeveer 116 kHz
van de DC-piek. Bij een bredere storing of een hogere symbolrate kun je vanuit
het spectrum een andere offset kiezen. Met **W** bewaar je de instelling.
