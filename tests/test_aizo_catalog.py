import hashlib
import json
from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[1]


class AizoCatalogTests(unittest.TestCase):
    def test_development_images(self):
        catalog = json.loads((ROOT / 'projects/aizo-tm21/catalog.json').read_text())
        self.assertEqual(catalog['schema'], 1)
        entries = catalog['glasses']['Aizo Ring']
        self.assertEqual([entry['revision'] for entry in entries], [133, 132])
        folder = ROOT / 'firmware/aizo-tm21'
        files = json.loads((folder / 'manifest.json').read_text())['files']
        for revision, blocks in [(131, 169), (132, 162), (133, 162)]:
            name = f'aizo-tm21-glassly-cfw-{revision}.fot'
            data = (folder / name).read_bytes()
            self.assertEqual(len(data), 512 * blocks)
            self.assertEqual(files[name]['size'], len(data))
            self.assertEqual(files[name]['sha256'], hashlib.sha256(data).hexdigest())
        for entry, source, target in zip(entries, ('1.3.2', '1.3.1'), ('1.3.3', '1.3.2')):
            self.assertEqual(entry['id'], 'glassly-cfw')
            self.assertNotIn('channels', entry)
            self.assertEqual(entry['installsOn'], ['=' + source])
            self.assertEqual(entry['version'], target)
            name = f"aizo-tm21-glassly-cfw-{entry['revision']}.fot"
            self.assertEqual(entry['file'], dict(name=name, size=files[name]['size'], sha256=files[name]['sha256']))

    def test_the_app_list_offers_the_newest_build_and_the_vendor_package(self):
        offers = json.loads((ROOT / 'firmware/catalog.json').read_text())['glasses']['Aizo Ring']
        files = json.loads((ROOT / 'firmware/aizo-tm21/manifest.json').read_text())['files']
        self.assertEqual([(offer['id'], offer.get('revision')) for offer in offers], [('glassly-cfw', 133), ('stock', None)])
        for offer in offers:
            self.assertEqual((offer['version'], offer['installsOn']), ('4.17.06', ['=4.17.06']))
            pin = files[offer['file']['name']]
            self.assertEqual(offer['file'], dict(offer['file'], size=pin['size'], sha256=pin['sha256']))
