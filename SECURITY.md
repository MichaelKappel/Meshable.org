# Security policy

Meshable OS is an intentionally public pre-alpha development project, not a production-secure firmware release. Its experimental firmware for the LILYGO T-LoRa Pager and T-Deck Plus is built by the website's own host and installed from https://meshable.org/install; nobody outside the project has reviewed its security. Do not rely on it where a mistake can hurt somebody.

What to know before you trust it:

- Private messages between contacts are sealed; what a channel shares can be read by everyone who has its key. When and how much somebody sends can be seen by anyone who listens.
- Keys, contacts and messages are **not encrypted** in the device or on a microSD card. Whoever holds the device or the card can read them and be you. A card works in any Meshable device; that is on purpose.
- A SenseCAP T1000-E as a tracker keeps its routes in the clear, too, and shows them to any computer it is connected to.
- The firmware images are checked by hash, not signed.

Report suspected vulnerabilities privately to the repository owner through an approved private channel. Do not disclose credentials, keys, personal message contents, exploitable live endpoints or user state in public issues. Include affected version, environment, reproduction with synthetic data, expected behavior and possible impact. No public security reporting service or response-time commitment is assumed.

Do not test live installations or physical hardware that are not yours. No firmware is official or approved: each version is experimental. Keep private admin storage, environment files, signing keys and real SD state outside the checkout. A host test, candidate review or signature is not hardware approval.

The Linux PKI fixture diagnostic uses intentionally public deterministic identities. Never use fixture inputs as actual credentials or treat test sender labels as real peer identity. The receive-only fixture path has no production cryptographic or RF authority. [Fixture proof](docs/long-term-memory/reports/mt-pki-fixture-ingress-proof.md#implemented-contract).

The public fixture replay file is an unkeyed, append-only integrity log for trusted private host directories, not encrypted storage, peer authentication or anti-rollback. Never use real credentials or packets; valid-prefix truncation and older backups can bypass restart replay checks. [Replay proof](docs/long-term-memory/reports/persistent-pki-fixture-replay-proof.md#implemented-contract).

Optional one-use diagnostic URLs are narrowly scoped bearer credentials, not administrator sessions. Keep `admin-access.txt` and any `.access-*` temporary state outside every served root and checkout. They contain sensitive runtime data even though the scope is read-only. Host-level query/request-target log redaction, no caching, HTTPS and rate limits must be verified before enabling; the code cannot guarantee intermediary behavior. No actual token should enter evidence, source or permanent memory. Review DEPLOY.md. A recognized prefetch request is denied, but an ordinary GET from a scanner may still consume a link. Use owner rotation/revocation and disable the feature if protection is uncertain.
