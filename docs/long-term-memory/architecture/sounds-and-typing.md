# Sounds, vibration and typing on the Pager

What makes a device be heard and felt, and how the Pager's 31 keys type everything printed on them. Built in v0.1.246; tested on the host and in target builds, **not on a device yet**. Back: [architecture](../../../.uai/architecture.uai), [ledger](../../../.uai/long-term-memory.uai).

## Implemented contract

- The app asks for a chime (`App::take_chime`), it never plays one. A chime is asked for by a private message, a channel message, a pairing code to compare, a finished pairing, a tag that was read, and by the Pager's countdown.
- `app/device_sounds.hpp` joins app, settings, player and motor; both devices call it on every pass of the main loop, screen on or off, Energy Saver or not ([Totem](../../../.uai/totem.uai): sounds go on).
- Nothing waits. One pass does at most eight codec registers (about 5 ms on the 100 kHz bus) and fills the 128 ms sound buffer.
- Speaker and motor are switched on for a chime and off after it. Any failure costs that chime, switches everything off that can still be switched, and never stops the device. After three failures in a row they rest for five minutes or until the user changes the setting; the Sound row says "not working".
- Off is off: volume 0 or mute asks for nothing. Messages arrive and light the screen all the same.
- The same chime asked for twice before it starts plays once; pairing comes before messages; a channel sounds at most every 30 seconds and does not vibrate.

## Files

| Part | File | Notes |
| --- | --- | --- |
| Notes to samples | [`sound/chime.hpp`](../../../firmware/core/include/meshable/sound/chime.hpp) | Integers only, 16 kHz mono, bell envelope, 850 to 1760 Hz; five volume steps of about 5 dB |
| Playing | [`sound/player.hpp`](../../../firmware/core/include/meshable/sound/player.hpp) | `Speaker` port: open, write what fits, close; after a chime as much silence as the buffer holds, so the last note is heard |
| Sound chip | [`sound/es8311.hpp`](../../../firmware/core/include/meshable/sound/es8311.hpp) | Register steps to switch playback on and off |
| Motor | [`sound/vibration.hpp`](../../../firmware/core/include/meshable/sound/vibration.hpp) | DRV2605L in real-time mode: strength and length are ours, not the chip's effect library |
| Outputs | [`idf_speaker.hpp`](../../../firmware/native-idf/main/idf_speaker.hpp) | ESP-IDF I2S, shared by both devices; the Pager adds chip and amplifier |
| Keys | [`input/key_events.hpp`](../../../firmware/boards/lilygo/tlora-pager-lr1121/input/key_events.hpp) | Symbols, capitals, space bar |
| Website | [`sounds.js`](../../../backend/app/static/sounds.js) | The same arithmetic in the browser; the same fingerprints in both test suites |

## Hardware facts and where they come from

| Fact | Source |
| --- | --- |
| T-Deck Plus speaker: I2S BCK 7, WS 5, DOUT 6, no master clock, amplifier without a switch | LilyGO T-Deck, examples/SimpleTone and utilities.h |
| Pager: MCLK 10, BCK 11, WS 18, DOUT 45; ES8311 at 0x18; amplifier on expander P0.1, motor driver on P0.0, DRV2605 at 0x5A | LilyGoLib 7217cf1b, variants/lilygo_tlora_pager/pins_arduino.h and LilyGo_LoRa_Pager.cpp |
| ES8311 registers | es8311.c in LilyGoLib (Espressif, Apache-2.0). Our steps and that compiled source leave the same registers from 2,000 random starting states, on and off (2026-12-24) |
| DRV2605L registers: ordinary motor, open loop | SensorLib 93d109d, HapticDriver_DRV2605.cpp |
| Symbols on the Pager's keys | LilyGoLib symbol_map and Meshtastic 566e23b TLoraPagerKeyboard.cpp agree on all 26 |
| ALT is the orange key on the left; Space + key gives symbols and CAP + key capitals in LilyGO's firmware | LilyGoLib docs/lilygo-t-lora-pager.md |

## Typing

Only while the screen takes text (chat, first name, channel name, SD notes): ALT held with a key gives its symbol, and the ALT shortcuts step aside, except ALT+Space (screen off). The space bar held for 250 ms and then a key does the same; pressed quickly one after the other they are a space and a letter, so fast typing does not produce symbols. CAPS tapped: one capital (cursor `^`); twice: until tapped again (`^^`); held: capitals while held. Everywhere else ALT and CAPS keep their old meaning, and ALT tapped alone is always Back.

## Settings record

Volume and mute existed. Vibration off is a new bit in the same 16-byte record, set only when it is off: a record nobody changed is byte for byte the one v0.1.245 wrote. An older version that finds the bit falls back to its defaults.

## Not known until a device says so

How loud 60% is; whether the amplifier clicks when it is switched; whether the motor is an ordinary one, as LilyGO's code assumes, or a resonant one (then it is weak or silent); whether the printed symbols match everywhere; what a chime costs on a nearly empty battery.
