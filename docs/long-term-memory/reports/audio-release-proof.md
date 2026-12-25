# Audio release uncertainty and quarantine proof

[Durable ledger](../../../.uai/long-term-memory.uai)

## Implemented contract

The existing PCM port distinguishes known finished/failed (release confirmed) from uncertain release. `PcmAlert` propagates a failed abort as `ToneState::uncertain` (including direct mute cancellation), latches fault, rejects future start and reports persistent uncertainty. Unknown PCM offer enums cannot advance the sample cursor; they trigger checked abort, as do unknown drain enums. A confirmed abort reports a definite failure; an unconfirmed abort reports uncertainty. `AlertQueue` quarantines on uncertain or unknown tone poll results or failed cancellation, clears all pending alerts, rejects new local and network alerts, and performs no further audio port calls. No automatic replay, reset, or hardware recovery. Confirmed failed tone still permits an independent next queued alert. The queue only knows a contract; false start must still mean no lease was acquired. The eight-item FIFO, separate timer sound, explicit mute, screen-off and Saver policies remain unchanged; audio quarantine is not a network or countdown gate. No physical codec, rail, I2S, sample timing or release guarantee.

## Research and limitations

Revisited R03-S008 scheduling and R05-S015 power-state guard matrix: independent audio and radio actors are an intended architecture, not demonstrated physical operation. Reject automatic power gating or sleep/ship assumptions after uncertain audio ownership. Existing requirement to preserve RX/timers/sound under screen-off/Saver still applies, subject to explicit mute and safe fault isolation. No new research promotion, figure or primary-source review. A future physical owner must distinguish partial start from confirmed no-lease, prove release or separately authorized recovery and measure notification latency. The queue's failure count is not audibility proof. Actual native compilation and hardware acceptance remain blocked. See [queue](../../../firmware/boards/lilygo/tlora-pager-lr1121/app/alert_queue.hpp), PCM generator `audio/pcm_alert.hpp` (replaced in v0.1.246, see [sounds](../architecture/sounds-and-typing.md#implemented-contract)) and [test](../../../firmware/tests/test_pager_io.cpp).

## Validation

Targeted host regression exercises uncertain offer/drain release, unknown enums, confirmed abort, mute cancellation and no replay. Initial strict GCC test fixture warning corrected and rerun passed. Full regression evidence is recorded in [execution inventory](evidence/README.md); distinguish host results from target and physical proof.
