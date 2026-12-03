#!/usr/bin/env python3
"""Seal freshly generated SDK inputs before configuring CMake.

Hashes are reproducibility/consistency evidence, not a signature or a replacement
for the accepted finite interoperability profile. No build-time paths are shipped
in installed package metadata.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def digest(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def write_transfer_link_checks(generated, transfers):
    """Keep each standalone codec in its own translation unit."""
    if transfers is None:
        return '', ''
    directory = generated/'sdk-transfer-checks'
    directory.mkdir()
    declarations, calls, sources = [], [], []
    for stem, entry in sorted(transfers['roots'].items()):
        if not re.fullmatch(r'[a-z][a-z0-9_]*', stem):
            raise ValueError('Unsafe Transfer check stem')
        symbol = 'nrforge_sdk_transfer_check_'+stem
        (directory/(stem+'.cpp')).write_text(
            '#include <'+entry['headers'][0]+'>\n'
            'void '+symbol+'() {\n'
            '    (void)::'+entry['namespace']+'::'+entry['encode']+'('
            +entry['cpp_type']+'{}, ::nrforge::aper::Limits{});\n}\n')
        declarations.append('void '+symbol+'();')
        calls.append('    '+symbol+'();')
        sources.append('  "${CMAKE_CURRENT_SOURCE_DIR}/sdk-transfer-checks/'+stem+'.cpp"')
    (generated/'sdk-transfer-checks.cmake').write_text(
        'set(NRFORGE_TRANSFER_CHECK_SOURCES\n'+'\n'.join(sources)+'\n)\n')
    return '\n'.join(declarations)+'\n', '\n'.join(calls)+'\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', type=Path, required=True)
    parser.add_argument('--generated', type=Path, required=True)
    parser.add_argument('--version', default='0.1.0')
    parser.add_argument('--source-revision', help='Exact git archive source commit, supplied by the snapshot runner')
    parser.add_argument('--profile', choices=('ngap', 'f1ap', 'e1ap', 'xnap'), default='ngap')
    args = parser.parse_args()
    if args.version not in ('0.1.0', '0.2.0', '0.4.0') or (args.version == '0.2.0' and args.profile != 'ngap'):
        raise ValueError('unsupported protocol SDK version')
    repo, generated = args.repo.resolve(), args.generated.resolve()
    profile = args.profile
    core_header = profile + "_pdu.hpp" if profile != "ngap" else "pdu.hpp"
    core_source = profile + "_pdu.cpp" if profile != "ngap" else "pdu.cpp"
    sealed_names = {'sdk-lock.cmake', 'sdk-provenance.json', 'sdk_version.hpp',
                    'sdk_identity.cpp', 'sdk_link_check.cpp', 'sdk-public',
                    'sdk-transfer-checks.cmake', 'sdk-transfer-checks'}
    if any((generated / name).exists() for name in sealed_names):
        raise ValueError('SDK is already sealed; regenerate in a new empty directory')
    manifest = json.loads((generated / 'manifest.json').read_text())
    if not all(manifest.get(key) is True for key in ('parser_deleted', 'deterministic')):
        raise ValueError('missing successful owned/deterministic generation evidence')
    if manifest.get('parse') != 'PASS' or manifest.get('fix') != 'PASS':
        raise ValueError('missing parse/fix success')
    authority_path = repo / ('tools/' + profile + '-readiness/source-manifest.json' if profile != 'ngap' else 'tools/n11-envelope-qualification/source-manifest.json')
    authority = json.loads(authority_path.read_text())
    release = authority.get('release', authority.get('standard'))
    if manifest['schema']['pdu_type'] != {'xnap': 'XnAP'}.get(profile, profile.upper()) + '-PDU':
        raise ValueError('protocol identity mismatch')
    if manifest['message_count'] != {'ngap': 131, 'f1ap': 158, 'e1ap': 72, 'xnap': 89}[profile] or len(manifest['schema']['procedures']) != {'ngap': 81, 'f1ap': 94, 'e1ap': 40, 'xnap': 52}[profile]:
        raise ValueError('incomplete frozen protocol registry')
    root = Path(manifest['source_inputs']['asn1_root']).resolve()
    module_paths = [row['path'] for row in authority['modules']]
    selected = Path(manifest['source_inputs']['module_list']).read_text().splitlines()
    selected = [line.strip() for line in selected if line.strip() and not line.lstrip().startswith('#')]
    if sorted(selected) != sorted(module_paths):
        raise ValueError('generation module list differs from pinned schema authority')
    schema_files = {}
    for row in authority['modules']:
        path = (root / row['path']).resolve()
        if not path.is_relative_to(root) or sha(path) != row['sha256']:
            raise ValueError('schema source hash mismatch: ' + row['path'])
        schema_files[row['path']] = row['sha256']
    messages = manifest['messages']
    if len(messages) != manifest['message_count'] or len({(m['role'], m['code']) for m in messages}) != len(messages):
        raise ValueError('duplicate or incomplete message manifest')
    expected = {(role, row['code']) for row in manifest['schema']['procedures']
                for role, present in enumerate(row['payload_present']) if present}
    if {(m['role'], m['code']) for m in messages} != expected:
        raise ValueError('manifest is not complete procedure slot closure')
    for message in messages:
        for key in ('public_header', 'types_header', 'mapping_header', 'codec_header', 'adapter'):
            path = (generated / message[key]).resolve()
            if not path.is_relative_to(generated) or not path.is_file():
                raise ValueError('missing or escaped generated input')
    transfers = None
    if args.profile == 'ngap' and args.version in ('0.2.0', '0.4.0'):
        transfers = json.loads((generated/'transfer-manifest.json').read_text())
        import sys
        sys.path.insert(0, str(repo/'python/ngap_sdk'))
        from root_catalog import ROOTS, LEGACY_ROOTS, cpp_type
        names = ROOTS if args.version == '0.4.0' else LEGACY_ROOTS
        if transfers['version'] != args.version or set(transfers['roots']) != set(names) or transfers['source_authority'] != authority:
            raise ValueError('Incomplete or mismatched Transfer closure')
        for stem, name in names.items():
            row = transfers['roots'][stem]
            namespace = 'nrforge::ngap::transfers::'+stem
            if row['message'] != name or row['namespace'] != namespace or row['cpp_type'].lstrip(':') != namespace+'::'+cpp_type(name):
                raise ValueError('Unexpected Transfer root identity')
            expected_headers = {f'transfers/{stem}/{name}' for name in ('root.hpp', 'root_types.hpp', 'root_mapping.hpp', 'root_codec.hpp')}
            if set(row['headers']) != expected_headers:
                raise ValueError('Unexpected Transfer public file closure')
    paths = [repo/'tools/ngap-transfer-sdk/prepare.py', repo/'python/ngap_sdk/root_catalog.py'] + [*sorted((repo / 'libaper').glob('*.hpp')),
             repo / 'libaper/runtime.cpp', repo / 'libngap' / core_header, repo / 'libngap' / core_source,
             repo / 'libngap/pdu_declarations.inc', repo / 'libngap/pdu_implementation.inc',
             *sorted((repo / 'libasn1typed').glob('asn1typed*.c')),
             *sorted((repo / 'libasn1typed').glob('asn1typed*.h')),
             repo / 'tools/developer_tree.c', repo / 'tools/developer_tree.h',
             repo / 'tools/ngap-dispatch/generate.c', Path(__file__).resolve(), authority_path,
             *sorted((repo / 'cmake').glob('*'))]
    source_hashes = {str(p.relative_to(repo)): sha(p) for p in paths if p.is_file()}
    generated_hashes = {str(p.relative_to(generated)): sha(p) for p in sorted(generated.rglob('*')) if p.is_file()}
    for relative in [*source_hashes, *generated_hashes]:
        if not re.fullmatch(r'[A-Za-z0-9_./-]+', relative):
            raise ValueError('unsafe SDK relative path: ' + relative)
    schema_sha = digest({'release': release, 'modules': schema_files,
                         'schema': manifest['schema'], 'registry': manifest['registry']})
    runtime_sha = digest({name: value for name, value in source_hashes.items() if name.startswith('libaper/')})
    # Baseline revision plus content fingerprints describe modified source honestly.
    revision = args.source_revision or subprocess.check_output(['git', '-C', str(repo), 'rev-parse', 'HEAD'], text=True).strip()
    if not re.fullmatch(r'[0-9a-f]{40}', revision):
        raise ValueError('Invalid source commit identity')
    # The raw manifest is checked by the lock, but build-input locations must
    # not change SDK identity when identical content is generated elsewhere.
    logical_manifest = {key: value for key, value in manifest.items() if key != 'source_inputs'}
    logical_generated_hashes = dict(generated_hashes)
    logical_generated_hashes['manifest.json'] = digest(logical_manifest)
    fingerprint = digest({'version': args.version, 'source_hashes': source_hashes,
                          'generated_hashes': logical_generated_hashes, 'schema_sha256': schema_sha})
    identity = {'version': args.version, 'fingerprint': fingerprint, 'schema_sha256': schema_sha,
                'runtime_sha256': runtime_sha, 'source_revision': revision}
    header = '''#ifndef NRFORGE_NGAP_SDK_VERSION_HPP
#define NRFORGE_NGAP_SDK_VERSION_HPP
#include <string_view>
namespace nrforge::ngap {
struct SdkIdentity {
    std::string_view version, fingerprint, schema_sha256, runtime_sha256, source_revision;
};
const SdkIdentity& sdk_identity() noexcept;
inline constexpr SdkIdentity header_sdk_identity{
'''
    header += ',\n'.join('    ' + json.dumps(identity[key]) for key in identity)
    header = header.replace('NRFORGE_NGAP', 'NRFORGE_' + profile.upper()).replace('nrforge::ngap', 'nrforge::' + profile)
    symbol = 'sdk_require_' + fingerprint
    header += '\n};\nnamespace detail {\nvoid ' + symbol + '() noexcept;\n'
    header += 'inline const bool sdk_header_library_guard = [] { ' + symbol + '(); return true; }();\n}\n}\n#endif\n'
    (generated / 'sdk_version.hpp').write_text(header)
    (generated / 'sdk_identity.cpp').write_text('#include "sdk_version.hpp"\nnamespace nrforge::' + profile + ' {\n'
        'const SdkIdentity& sdk_identity() noexcept { return header_sdk_identity; }\n'
        'namespace detail { void ' + symbol + '() noexcept {} }\n}\n')
    transfer_declarations, transfer_checks = write_transfer_link_checks(generated, transfers)
    (generated / 'sdk_link_check.cpp').write_text(
        '#include <' + core_header + '>\n#include <sdk_version.hpp>\n' + transfer_declarations +
        'int main() {\n' + transfer_checks +
        '    const auto& registry = ::nrforge::' + profile + '::' + profile + '_registry_state();\n'
        f'    if(!registry || registry.value().message_count() != {len(messages)}U) return 1;\n'
        '    const auto& actual = ::nrforge::' + profile + '::sdk_identity();\n'
        '    const auto& header = ::nrforge::' + profile + '::header_sdk_identity;\n'
        '    return actual.fingerprint == header.fingerprint &&\n'
        '           actual.schema_sha256 == header.schema_sha256 &&\n'
        '           actual.runtime_sha256 == header.runtime_sha256 ? 0 : 2;\n}\n')
    # Every installed entry point participates in the fingerprint link guard,
    # including direct runtime/core/types includes without the umbrella header.
    public = generated / 'sdk-public'
    (public / 'messages').mkdir(parents=True)
    public_inputs = [(repo / 'libngap' / core_header, core_header),
                     (repo / 'libngap/pdu_declarations.inc', 'pdu_declarations.inc'),
                     (repo / 'libaper/runtime.hpp', 'runtime.hpp'),
                     (repo / 'libaper/sequence_extensions.hpp', 'sequence_extensions.hpp'),
                     (generated / (profile + '.hpp'), profile + '.hpp')]
    for message in messages:
        public_inputs.extend((generated / message[key], message[key])
                             for key in ('public_header', 'types_header'))
    if transfers is not None:
        for entry in transfers['roots'].values():
            public_inputs.extend((generated/name, name) for name in entry['headers'])
    # Fully qualify installed internal includes so both protocols can share a TU
    # regardless of imported-target include-directory order. Keep legacy direct
    # NGAP entry points while exposing the unambiguous nrforge/<protocol> paths.
    local_headers = {relative for _, relative in public_inputs} | {'sdk_version.hpp'}
    for path, relative in public_inputs:
        def installed_include(match):
            name = match.group(1)
            candidate = name if name in local_headers else str(Path(relative).parent / name)
            if candidate in local_headers:
                return '#include <nrforge/' + profile + '/' + candidate + '>'
            return match.group(0)
        contents = re.sub(r'#include [<"]([^>"]+)[>"]', installed_include, path.read_text())
        (public / relative).parent.mkdir(parents=True, exist_ok=True)
        (public / relative).write_text('#include <nrforge/' + profile + '/sdk_version.hpp>\n' + contents)
    (public / 'sdk_version.hpp').write_text(header)
    provenance = {**identity, 'schema_release': release, 'source_hashes': source_hashes,
                  'generated_inputs': generated_hashes, 'schema_files': schema_files,
                  'source_revision_kind': 'baseline revision; source_hashes identify exact build content',
                  'qualification_scope': ('generated ' if profile == 'xnap' else 'finite accepted ') + profile.upper() + ' profile; not exhaustive values or live interoperability'}
    if transfers is not None:
        provenance['transfer_roots'] = transfers['roots']
    (generated / 'sdk-provenance.json').write_text(json.dumps(provenance, indent=2, sort_keys=True) + '\n')
    generated_hashes.update({name: sha(generated / name) for name in sealed_names
                             if name not in {'sdk-lock.cmake', 'sdk-public', 'sdk-transfer-checks'}
                             and (generated/name).is_file()})
    generated_hashes.update({str(path.relative_to(generated)): sha(path)
                             for path in sorted(public.rglob('*')) if path.is_file()})
    generated_hashes.update({str(path.relative_to(generated)): sha(path)
                             for path in sorted((generated/'sdk-transfer-checks').rglob('*')) if path.is_file()})
    lock = ['# Generated immutable SDK consistency lock. Regenerate rather than editing.']
    for key, value in [('NRFORGE_SDK_VERSION', args.version), ('NRFORGE_SDK_FINGERPRINT', fingerprint),
                       ('NRFORGE_SCHEMA_SHA256', schema_sha), ('NRFORGE_RUNTIME_SHA256', runtime_sha)]:
        lock.append(f'set({key} "{value}")')
    for scope, hashes in [('SOURCE', source_hashes), ('GENERATED', generated_hashes)]:
        lock.append(f'set(NRFORGE_{scope}_HASHES')
        lock.extend(f'  "{name}|{value}"' for name, value in sorted(hashes.items()))
        lock.append(')')
    (generated / 'sdk-lock.cmake').write_text('\n'.join(lock) + '\n')
    print(json.dumps(identity, sort_keys=True))


if __name__ == '__main__':
    main()

