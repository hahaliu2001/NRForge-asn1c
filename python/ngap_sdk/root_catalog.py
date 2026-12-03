"""Current NGAP standalone root contract. The explicit CONTAINING scope plus the handover containers."""
import re

VERSION = "0.4.0"
ROOTS = {'handover_command': 'HandoverCommandTransfer',
 'handover_preparation_unsuccessful': 'HandoverPreparationUnsuccessfulTransfer',
 'handover_request_acknowledge': 'HandoverRequestAcknowledgeTransfer',
 'handover_required': 'HandoverRequiredTransfer',
 'handover_resource_allocation_unsuccessful': 'HandoverResourceAllocationUnsuccessfulTransfer',
 'modify_confirm': 'PDUSessionResourceModifyConfirmTransfer',
 'modify_indication': 'PDUSessionResourceModifyIndicationTransfer',
 'modify_indication_unsuccessful': 'PDUSessionResourceModifyIndicationUnsuccessfulTransfer',
 'modify_request': 'PDUSessionResourceModifyRequestTransfer',
 'modify_response': 'PDUSessionResourceModifyResponseTransfer',
 'modify_unsuccessful': 'PDUSessionResourceModifyUnsuccessfulTransfer',
 'notify_released': 'PDUSessionResourceNotifyReleasedTransfer',
 'notify': 'PDUSessionResourceNotifyTransfer',
 'release_command': 'PDUSessionResourceReleaseCommandTransfer',
 'release_response': 'PDUSessionResourceReleaseResponseTransfer',
 'setup_request': 'PDUSessionResourceSetupRequestTransfer',
 'setup_response': 'PDUSessionResourceSetupResponseTransfer',
 'setup_unsuccessful': 'PDUSessionResourceSetupUnsuccessfulTransfer',
 'path_switch_request_acknowledge': 'PathSwitchRequestAcknowledgeTransfer',
 'path_switch_request_setup_failed': 'PathSwitchRequestSetupFailedTransfer',
 'path_switch_request': 'PathSwitchRequestTransfer',
 'path_switch_request_unsuccessful': 'PathSwitchRequestUnsuccessfulTransfer',
 'secondary_rat_data_usage_report': 'SecondaryRATDataUsageReportTransfer',
 'ue_context_resume_request': 'UEContextResumeRequestTransfer',
 'ue_context_resume_response': 'UEContextResumeResponseTransfer',
 'ue_context_suspend_request': 'UEContextSuspendRequestTransfer',
 # The handover containers of TS 38.413 9.3.1.20/21/29 are carried in plain
 # OCTET STRINGs, without an explicit CONTAINING constraint. So is the last
 # visited NG-RAN cell of XnAP (TS 38.423 9.2.3.64).
 'source_to_target_container': 'SourceNGRANNode-ToTargetNGRANNode-TransparentContainer',
 'target_to_source_container': 'TargetNGRANNode-ToSourceNGRANNode-TransparentContainer',
 'target_to_source_failure_container': 'TargetNGRANNode-ToSourceNGRANNode-FailureTransparentContainer',
 'last_visited_ngran_cell_information': 'LastVisitedNGRANCellInformation'}
CONTAINERS = frozenset(name for name in ROOTS.values()
                       if name.endswith("TransparentContainer") or name.startswith("LastVisited"))
LEGACY_ROOTS = {k: ROOTS[k] for k in ("setup_request", "setup_response", "release_command", "release_response")}

def cpp_type(name):
    # Same tokenizer as libasn1typed/asn1typed_name.c; module and type are
    # tokenized independently by the IOC renderer before concatenation.
    tokens = re.findall(r"[A-Z]+(?=[A-Z][a-z]|[0-9]|$)|[A-Z]?[a-z]+|[0-9]+", name)
    if "".join(tokens) != name.replace("-", ""):
        raise ValueError("unsafe ASN.1 root name")
    return "NgapIEs" + "".join(t[0].upper()+t[1:].lower() for t in tokens)
