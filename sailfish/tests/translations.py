# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the shipped catalogs against strings extracted by Qt Linguist."""
from pathlib import Path
import re
import subprocess
import tempfile
import xml.etree.ElementTree as ET


panel = Path(__file__).resolve().parents[1]


def messages(path):
    for context in ET.parse(path).iter('context'):
        name = context.findtext('name')
        for message in context.iter('message'):
            yield (name, message.findtext('source')), message.find('translation')


with tempfile.TemporaryDirectory() as tmp:
    template = Path(tmp, 'source.ts')
    sources = sorted(panel.glob('*.cpp')) + sorted(panel.glob('*.qml'))
    subprocess.run(['lupdate', *sources, '-locations', 'none', '-ts', template], check=True)
    expected = dict(messages(template))
    assert expected and ('Setup', 'About') in expected
    catalogs = list((panel / 'translations').glob('ifish_*.ts'))
    assert catalogs
    for catalog in catalogs:
        actual = dict(messages(catalog))
        assert actual.keys() == expected.keys(), (catalog, actual.keys() ^ expected.keys())
        for key, translation in actual.items():
            assert translation is not None and translation.text and not translation.get('type'), (catalog, key)
            assert sorted(re.findall(r'%\d+', key[1])) == sorted(re.findall(r'%\d+', translation.text)), (catalog, key)
        subprocess.run(['lrelease', '-nounfinished', catalog, '-qm', Path(tmp, catalog.stem + '.qm')], check=True)
        print(f'{catalog.name}: {len(actual)} messages')
