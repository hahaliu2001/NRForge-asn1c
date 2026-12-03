# XnAP — TS 38.423 V18.9.0

Six modules, in normative order, extracted from ETSI TS 138 423 V18.9.0 in
`hahaliu2001/NRForge-RAN` (`src/xn/asn1`, commit `b6f69c10`). `source-manifest.json`
records their byte lengths and SHA-256; `xnap-rel18.modules` is the module order
for the generator. No schema is copied into this repository.

The profile has 52 elementary procedures and 89 messages (the pinned count of
the dispatch check). The library is built by `tools/xnap-sdk/build.py`.

- `check_dispatch.py`: the typed slot of each message in the public outer PDU API
  (empty IE container, criticality, truncation, trailing octets), as for F1AP and
  E1AP.
- `check_oracle.py`: pycrate 0.7.11, compiled from the same modules, encodes every
  message with its mandatory IEs and then with one further known IE at a time, in
  two value profiles (1002 PDUs). The SDK must decode each and encode the same
  octets.

Both are finite profiles. They do not prove all values, and no other gNB was used.
