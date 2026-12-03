#ifndef NRFORGE_XNAP_PDU_HPP
#define NRFORGE_XNAP_PDU_HPP
#define NRFORGE_PDU_PROFILE xnap
#define NRFORGE_PDU_ROOT_COUNT 3
#define NRFORGE_PDU_EXTENSIBLE true
#define NRFORGE_PDU_REGISTRY xnap_registry_state
#define NRFORGE_PDU_MAKE make_xnap_pdu
#define NRFORGE_PDU_ENCODE encode_xnap_pdu
#define NRFORGE_PDU_DECODE decode_xnap_pdu
#include "pdu_declarations.inc"
#undef NRFORGE_PDU_PROFILE
#undef NRFORGE_PDU_ROOT_COUNT
#undef NRFORGE_PDU_EXTENSIBLE
#undef NRFORGE_PDU_REGISTRY
#undef NRFORGE_PDU_MAKE
#undef NRFORGE_PDU_ENCODE
#undef NRFORGE_PDU_DECODE
#endif
