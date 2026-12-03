# Unified ASN1 SDK 0.4.0 — Owner Acceptance

- Owner decision: **ACCEPTED**, 2026-12-03 (America/Los_Angeles).
- Independent review: **PASS**, see [the review](unified-sdk-0.4.0-independent-review.md).
- Source revision: `1cfa0ace422bb77506e20ee6a17fcf38fe2808f2`, one production run without recovery.
- Candidate SHA256: `663c92c725070f6b4a3668207616a37c7a1b8b4a7d648df3b3af4e7f647e6e0e`.
- Acceptance JSON as used for the publication: [unified-sdk-0.4.0-acceptance.json](unified-sdk-0.4.0-acceptance.json).
- Published: [`asn1-sdk-v0.4.0`](https://github.com/hahaliu2001/NRForge-asn1c/releases/tag/asn1-sdk-v0.4.0), 2026-12-03.

The acceptance applies to the finite qualification documented in the candidate
and the review. It is not a claim of full protocol coverage.

## Open points for a later version

- The Python wheel limits standalone roots to 4096 octets, also the new handover
  containers (`python/ngap_sdk/module.cpp`). The C++ interface has no such limit.
- `tools/xnap-readiness/check_oracle.py` does not cover CHOICE extension
  encodings; the reviewer tested `AreaScopeOfMDT-NR.choice-extension` separately.
- `resume_ngap.py`, `resume_rrc.py` and `recover_wheel.py` still name 0.3.0 and
  cannot resume an interrupted 0.4.0 production.

Consumer migration is recorded by each consumer. SDK 0.3.0 is not retired.
