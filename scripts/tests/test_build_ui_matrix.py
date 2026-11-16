"""Check release matrix evidence and packaged inputs without a firmware build."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest
from zipfile import ZipFile

from test_contracts import image, table_binary

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
from build_ui_matrix import collect_receipts, verify_packages
from layout import FACTORY_GROWTH_RESERVE, layout_id, partition_csv
from package_ui_licenses import package_sidecars, stored_payload


ROW = {'board': 'guition-jc4827w543', 'language': 'zh-CN', 'theme': 'light', 'flash_mb': 4}


def digest(data):
    return hashlib.sha256(data).hexdigest()


class MatrixPackageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.fixture = Path(directory.name)
        factory = cls.fixture / 'factory'
        factory.mkdir()
        app = bytes(image()) + stored_payload(ROOT)
        cls.app = app
        csv = partition_csv(ROW['flash_mb'])
        (cls.fixture / 'partitions.csv').write_text(csv)
        (cls.fixture / 'base-source-partitions.csv').write_text(csv)
        (cls.fixture / 'build.json').write_text('{}')
        factory_size = next(int(line.split(',')[4], 0) for line in csv.splitlines()
                            if line.startswith('factory,'))
        flash = bytearray(b'\xff' * (ROW['flash_mb'] << 20))
        table = table_binary(csv)
        flash[0x8000:0x8000 + len(table)] = table
        flash[0x20000:0x20000 + len(app)] = app
        source_offset = 0x1000
        ota = bytes(source_offset) + app
        identity = {'target': 'esp32s3', 'supported_boards': [ROW['board']],
                    'language': ROW['language'], 'theme': ROW['theme']}
        (cls.fixture / 'base.bin').write_bytes(ota)
        (cls.fixture / 'base.json').write_text(json.dumps({
            **identity, 'size': len(ota), 'sha256': digest(ota),
            'install': {'app': {'source_offset': source_offset, 'image_size': len(app), 'sha256': digest(app)}},
        }))
        (factory / 'factory.bin').write_bytes(app)
        (factory / 'full.bin').write_bytes(flash)
        (factory / 'recovery.json').write_text(json.dumps({
            **identity, 'size': len(flash), 'sha256': digest(flash),
            'factory_size': factory_size, 'layout_id': layout_id(csv),
            'recovery': {'full_image': True, 'flash_offset': 0, 'flash_size': len(flash)},
        }))
        package_sidecars(ROOT, cls.fixture)

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.folder = Path(directory.name)
        for path in self.fixture.glob('*.zip'):
            (self.folder / path.name).write_bytes(path.read_bytes())

    def rewrite(self, package, member, transform):
        path = self.folder / f'{package}-with-licenses.zip'
        with ZipFile(path) as archive:
            members = {name: archive.read(name) for name in archive.namelist()}
        changed = transform(members[member])
        with ZipFile(path, 'w') as archive:
            for name, value in members.items():
                if name != member or changed is not None:
                    archive.writestr(name, changed if name == member else value)

    def test_verifies_identity_distinct_images_and_licenses(self):
        result = verify_packages(self.folder, ROW, 'esp32s3')
        self.assertEqual(result['app_sha256'], digest(self.app))
        self.assertEqual(result['image_bytes'], len(self.app))
        self.assertNotEqual(result['base_sha256'], result['recovery_sha256'])
        self.assertEqual(result['licenses_sha256'], digest(stored_payload(ROOT)))

    def test_rejects_wrong_board_language_theme_or_chip(self):
        for name, value in (('board', 'guition-jc4827w543-ext-amp'), ('language', 'en'), ('theme', 'mono')):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'metadata'):
                verify_packages(self.folder, {**ROW, name: value}, 'esp32s3')
        with self.assertRaisesRegex(ValueError, 'metadata'):
            verify_packages(self.folder, ROW, 'esp32c6')

    def test_rejects_bad_image_digest_and_missing_license(self):
        self.rewrite('factory', 'THIRD_PARTY_NOTICES.txt', lambda _: None)
        with self.assertRaisesRegex(KeyError, 'THIRD_PARTY_NOTICES'):
            verify_packages(self.folder, ROW, 'esp32s3')
        self.rewrite('base', 'base.bin', lambda data: data + b'extra')
        with self.assertRaisesRegex(ValueError, 'image size or digest'):
            verify_packages(self.folder, ROW, 'esp32s3')

    def test_rejects_invalid_full_recovery_metadata(self):
        for change in ({'full_image': False}, {'flash_offset': 0x20000}, {'flash_size': (4 << 20) - 1}):
            with self.subTest(change=change):
                def replace_contract(raw):
                    metadata = json.loads(raw)
                    metadata['recovery'] = {'full_image': True, 'flash_offset': 0, 'flash_size': 4 << 20, **change}
                    return json.dumps(metadata)

                self.rewrite('factory', 'recovery.json', replace_contract)
                with self.assertRaisesRegex(ValueError, 'complete recovery'):
                    verify_packages(self.folder, ROW, 'esp32s3')


class MatrixReceiptTests(unittest.TestCase):
    def test_report_rejects_duplicates_other_identity_stale_source_and_missing_reserve(self):
        row = {**ROW, 'board': 'bread-compact-wifi-s3cam-st7789-240x240-4key', 'flash_mb': 16}
        source = digest(b'source')
        good = {**row, 'source_sha256': source, 'status': 'passed', 'image_bytes': 20,
                'factory_free_bytes': FACTORY_GROWTH_RESERVE, 'sdk_commit': 'a' * 40}
        for name in ('app', 'base', 'recovery', 'licenses'):
            good[f'{name}_sha256'] = digest(name.encode())
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            first = folder / 'a'
            first.mkdir()
            (first / 'verification.json').write_text(json.dumps(good))
            rows = [row, {**row, 'theme': 'dark'}]
            for name, change, reason in (
                    ('b', {}, 'duplicate receipt'),
                    ('c', {'theme': 'dark', 'source_sha256': digest(b'old')}, 'source fingerprint'),
                    ('d', {'theme': 'dark', 'factory_free_bytes': FACTORY_GROWTH_RESERVE - 1}, 'size, reserve'),
                    ('e', {'board': 'different-board'}, 'unexpected build'),
                    ('f', {'theme': 'dark', 'sdk_commit': 'b' * 40}, 'Mixed ESP-IDF')):
                path = folder / name
                path.mkdir()
                (path / 'verification.json').write_text(json.dumps({**good, **change}))
            report = collect_receipts(rows, folder, source)
            self.assertEqual((report['passed'], report['expected']), (1, 2))
            self.assertEqual(report['missing'], [f"{row['board']}/{row['language']}/dark"])
            self.assertEqual(len(report['failures']), 5)
            for error, expected in zip(report['failures'], ('duplicate receipt', 'source fingerprint',
                                                           'size, reserve', 'unexpected build', 'Mixed ESP-IDF')):
                self.assertIn(expected, error['error'])
