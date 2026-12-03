#!/usr/bin/env python3
"""Generate, seal, build and install the complete pinned XnAP source SDK."""
import argparse
import hashlib
import json
import pathlib
import re
import subprocess


def digest(data):
    return hashlib.sha256(data).hexdigest()


def run(command, log, cwd=None):
    with log.open('w') as stream:
        subprocess.run([str(x) for x in command], cwd=cwd, stdout=stream,
                       stderr=subprocess.STDOUT, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', type=pathlib.Path, required=True)
    parser.add_argument('--asn1-root', type=pathlib.Path, required=True)
    parser.add_argument('--work', type=pathlib.Path, required=True)
    parser.add_argument('--prefix', type=pathlib.Path, required=True)
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--source-revision')
    parser.add_argument('--jobs', type=int, default=1)
    args = parser.parse_args()
    if args.jobs != 1:
        raise ValueError('only serial builds are supported')
    repo, root = args.repo.resolve(), args.asn1_root.resolve()
    work, prefix = args.work.resolve(), args.prefix.resolve()
    if prefix.exists() and any(prefix.iterdir()):
        raise ValueError('installation prefix must be new or empty')
    work.mkdir(parents=True, exist_ok=False)
    source = json.loads((repo / 'tools/xnap-readiness/source-manifest.json').read_text())
    for item in source['modules']:
        path = (root / item['path']).resolve()
        if not path.is_relative_to(root):
            raise ValueError('schema path escapes root')
        data = path.read_bytes()
        blob = hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest()
        if digest(data) != item['sha256'] or blob != item['git_blob']:
            raise ValueError('frozen schema mismatch: ' + item['path'])
    modules, messages = work / 'modules.txt', work / 'messages.txt'
    modules.write_text(''.join(x['path'] + '\n' for x in source['modules']))
    # Every message that the elementary procedures of XnAP-PDU-Descriptions carry.
    text = re.sub(r'--.*?(?:--|$)', '', (root / 'xn/asn1/XnAP-PDU-Descriptions.asn').read_text(), flags=re.M)
    names = re.findall(r'\b(?:INITIATING MESSAGE|(?:UN)?SUCCESSFUL OUTCOME)\s+([A-Z][\w-]*)', text)
    if len(names) != 89 or len(set(names)) != 89:
        raise ValueError('unexpected XnAP message inventory')
    messages.write_text(''.join(name + '\n' for name in names))
    generated, build = work / 'generated', work / 'build'
    generated.mkdir()
    run([repo / 'tools/asn1typed_ngap_dispatch', modules, root, messages, generated, "--xnap"],
        work / 'generation.log')
    manifest = json.loads((generated / 'manifest.json').read_text())
    if manifest['message_count'] != 89 or len(manifest['schema']['procedures']) != 52:
        raise ValueError('frozen SDK registry closure mismatch')
    run(['python3', repo / 'tools/ngap-dispatch/seal_sdk.py', '--repo', repo,
         '--generated', generated, '--version', '0.4.0', '--profile', 'xnap'] + (['--source-revision', args.source_revision] if args.source_revision else []), work / 'seal.log')
    run([args.cmake, '-S', generated, '-B', build,
         '-DNRFORGE_SOURCE_ROOT=' + str(repo), '-DCMAKE_INSTALL_PREFIX=' + str(prefix),
         '-DCMAKE_BUILD_TYPE=',
         '-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld -Wl,--threads=1',
         '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
         '-DCMAKE_CXX_FLAGS=-O0 -g0 --param=ggc-min-expand=5 --param=ggc-min-heapsize=16384 -Wall -Wextra -Werror -pedantic-errors -Wconversion -Wsign-conversion'],
        work / 'configure.log')
    run([args.cmake, '--build', build, '--parallel', args.jobs], work / 'build.log')
    run([args.cmake, '--install', build], work / 'install.log')
    record = {
        'status': 'BUILT_AND_INSTALLED_CONSUMER_VERIFICATION_PENDING',
        'source_authority': source,
        'registry': {'message_count': 89, 'procedure_count': 52},
        'sdk_provenance': json.loads((generated / 'sdk-provenance.json').read_text()),
        'installed_files': {str(p.relative_to(prefix)): digest(p.read_bytes())
                            for p in sorted(prefix.rglob('*')) if p.is_file()},
        'compile_commands_sha256': digest((build / 'compile_commands.json').read_bytes()),
    }
    (work / 'build-summary.json').write_text(json.dumps(record, indent=2) + '\n')
    print('PASS complete SDK build/install; consumer verification still required')


if __name__ == '__main__':
    main()
