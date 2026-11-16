"""Validate ESP-IDF 6.1 and record the SDK revision used for a build."""
import argparse
import json
import re
import subprocess
from pathlib import Path

# Historical SDK baseline used by the published board/installation contract.
LOCK = json.loads(Path(__file__).with_name('sdk-lock.json').read_text())


def verify_sdk(path):
    path = Path(path).resolve()
    version_file = path / 'tools/cmake/version.cmake'
    fields = dict(re.findall(
        r'^set\(IDF_VERSION_(MAJOR|MINOR)\s+(\d+)\)', version_file.read_text(), re.MULTILINE
    ))
    if fields != {'MAJOR': '6', 'MINOR': '1'}:
        raise ValueError('Activate ESP-IDF release/v6.1')
    revision = subprocess.check_output(
        ['git', '-C', str(path), 'rev-parse', '--verify', 'HEAD^{commit}'], text=True
    ).strip()
    subprocess.run(['git', '-C', str(path), 'diff', '--quiet', 'HEAD', '--'], check=True)
    return revision


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('idf_path', type=Path)
    args = parser.parse_args()
    print(verify_sdk(args.idf_path))
