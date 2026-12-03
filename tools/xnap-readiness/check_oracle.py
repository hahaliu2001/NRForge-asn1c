#!/usr/bin/env python3
"""Independent wire witnesses for the installed XnAP SDK.

pycrate, compiled from the same six frozen modules, encodes every message with
its mandatory IEs and then with each further known IE, in two value profiles.
The SDK decodes each PDU into its typed body and must encode the same octets.
This is a finite profile, not exhaustive values or interoperability.
"""
import argparse
import collections
import copy
import hashlib
import importlib.metadata
import importlib.util
import json
from pathlib import Path
import subprocess
import sys

sys.dont_write_bytecode = True
REPO = Path(__file__).resolve().parents[2]
ROLES = (('InitiatingMessage', 'initiatingMessage'), ('SuccessfulOutcome', 'successfulOutcome'),
         ('UnsuccessfulOutcome', 'unsuccessfulOutcome'))
DRIVER = r'''#include <nrforge/xnap/xnap.hpp>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
int main(int argc, char** argv) {
    if(argc != 2) return 2;
    std::ifstream input(argv[1]);
    std::string name, hex;
    nrforge::aper::Limits limits;
    std::size_t cases = 0, failures = 0;
    while(input >> name >> hex) {
        ++cases;
        std::vector<std::byte> wire;
        for(std::size_t i = 0; i + 1 < hex.size(); i += 2)
            wire.push_back(static_cast<std::byte>(std::stoul(hex.substr(i, 2), nullptr, 16)));
        const auto decoded = nrforge::xnap::decode_xnap_pdu(wire, limits);
        if(!decoded || !decoded.value().message_info()) {
            ++failures;
            std::cout << name << " decode failed";
            if(!decoded) std::cout << " code " << static_cast<int>(decoded.error().code) << " bit " << decoded.error().bit_offset;
            std::cout << '\n';
            continue;
        }
        const auto encoded = nrforge::xnap::encode_xnap_pdu(decoded.value(), limits);
        if(!encoded || encoded.value().octets != wire) {
            ++failures;
            std::cout << name << (encoded ? " octets differ" : " encode failed") << '\n';
        }
    }
    std::cout << "cases " << cases << " failures " << failures << '\n';
    return failures || !cases ? 1 : 0;
}
'''


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def compile_native(schema_root, work):
    if importlib.metadata.version('pycrate') != '0.7.11':
        raise ValueError('pinned pycrate 0.7.11 required')
    from pycrate_asn1c.asnproc import compile_text
    from pycrate_asn1c.generator import PycrateGenerator
    texts = []
    for row in json.loads((REPO/'tools/xnap-readiness/source-manifest.json').read_text())['modules']:
        data = (schema_root/row['path']).read_bytes()
        if hashlib.sha256(data).hexdigest() != row['sha256']:
            raise ValueError('frozen XnAP module mismatch: '+row['path'])
        texts.append(data.decode())
    compile_text(texts)
    path = work/'native_oracle.py'
    PycrateGenerator(str(path))
    return load('xnap_native_oracle', path)


def variants(shared, message):
    """Yield (name, value): the mandatory IEs, then one further known IE each."""
    for mode in ('low', 'contrast'):
        value = shared.Builder(mode).value(message, shared.label(message))
        yield mode+'-mandatory', value
        for container, descriptor in message._cont.items():
            if descriptor.TYPE != 'SEQUENCE OF' or shared.table_open(descriptor._cont) is None:
                continue
            for row in shared.rows(shared.table_open(descriptor._cont)[1]):
                if any(entry.get('id') == row.get('id') for entry in value.get(container, [])):
                    continue
                item = shared.Builder(mode).value(descriptor._cont, container, table_row=row)
                changed = copy.deepcopy(value)
                changed.setdefault(container, []).append(item)
                yield mode+'-row-'+str(row['id']), changed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('schema-root', 'prefix', 'work', 'output'):
        parser.add_argument('--'+key, type=Path, required=True)
    args = parser.parse_args()
    work = args.work.resolve()
    work.mkdir(parents=True, exist_ok=False)
    shared = load('xnap_native_values', REPO/'tools/full-pdu-qualification/native_values.py')
    native = compile_native(args.schema_root.resolve(), work)
    pdu = native.XnAP_PDU_Descriptions.XnAP_PDU
    table = native.XnAP_PDU_Descriptions.XNAP_ELEMENTARY_PROCEDURES.get_val()
    lines, messages, unbuilt = [], collections.Counter(), []
    for procedure in list(table.root)+list(table.ext or []):
        for role, root in ROLES:
            if role not in procedure:
                continue
            message = procedure[role]
            label = shared.label(message)
            for name, value in variants(shared, message):
                try:
                    pdu.set_val((root, dict(procedureCode=procedure['procedureCode'],
                                            criticality=procedure['criticality'], value=(label, value))))
                    wire = pdu.to_aper()
                except Exception as error:
                    unbuilt.append(dict(message=label, case=name, error=str(error)))
                    continue
                messages[label] += 1
                lines.append(label+':'+name+' '+wire.hex()+'\n')
    vectors = work/'vectors.txt'
    vectors.write_text(''.join(lines))
    (work/'driver.cpp').write_text(DRIVER)
    driver = work/'driver'
    subprocess.run(['g++', '-std=c++20', '-O0', '-g0', '-Wall', '-Wextra', '-Werror',
                    '-I'+str(args.prefix.resolve()/'include'), str(work/'driver.cpp'),
                    str(args.prefix.resolve()/'lib/libnrforge_xnap.a'), '-fuse-ld=lld', '-Wl,--threads=1',
                    '-o', str(driver)], check=True)
    result = subprocess.run([str(driver), str(vectors)], capture_output=True, text=True)
    print(result.stdout, end='')
    if result.returncode or len(messages) != 89 or unbuilt:
        raise ValueError('XnAP wire witnesses: %d messages, %d cases not built by the oracle' % (len(messages), len(unbuilt)))
    args.output.write_text(json.dumps(dict(status='PASS_FINITE_ORACLE_WITNESSES', messages=len(messages),
        cases=len(lines), vectors_sha256=hashlib.sha256(vectors.read_bytes()).hexdigest(),
        limitations='mandatory IEs plus one further known IE at a time, two value profiles'), indent=2)+'\n')


if __name__ == '__main__':
    main()
