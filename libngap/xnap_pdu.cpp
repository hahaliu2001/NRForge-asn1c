#include "xnap_pdu.hpp"
#define NRFORGE_PDU_PROFILE xnap
#define NRFORGE_PDU_ROOT_COUNT 3
#define NRFORGE_PDU_EXTENSIBLE true
#define NRFORGE_PDU_REGISTRY xnap_registry_state
#define NRFORGE_PDU_ENCODE encode_xnap_pdu
#define NRFORGE_PDU_DECODE decode_xnap_pdu
#include "pdu_implementation.inc"
#undef NRFORGE_PDU_PROFILE
#undef NRFORGE_PDU_ROOT_COUNT
#undef NRFORGE_PDU_EXTENSIBLE
#undef NRFORGE_PDU_REGISTRY
#undef NRFORGE_PDU_ENCODE
#undef NRFORGE_PDU_DECODE
