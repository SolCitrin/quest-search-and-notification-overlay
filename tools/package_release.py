"""Builds the single release download (1.1.0 rc8 onward): one zip with a FOMOD installer.

Layout inside the zip:
  Core/...                              always installed (the built package from tools/Build.ps1: DLL, INI, licences,
                                        the seven view files)
  TweenMenu Overhaul - Replace/...      option: our quests.json (replaces TMO's Quests entry)
  TweenMenu Overhaul - Add/...          option: our qsno_questsearch.json (a separate QUEST SEARCH entry)
  UI mod - Prisma UI/..., UI mod - Magelight UI/...   1.9.0 option: one small INI that names the UI mod
  fomod/info.xml, fomod/ModuleConfig.xml
  README.txt                            what it is, requirements, installing by hand
No source code goes in. Nothing is overwritten: the zip must not exist yet.

Usage: python -I tools/package_release.py [version]   (default 1.9.1)
A test version ("1.9.0-magelight3") makes a zip to try the installer with: texts of 1.9.0, and the test package's files, its
extra scripts included. Never publish that one (tools/release_check.py refuses it).
"""
import hashlib
import pathlib
import sys
import zipfile
import xml.dom.minidom

version = sys.argv[1] if len(sys.argv) > 1 else '1.9.1'
project = pathlib.Path(__file__).resolve().parent.parent
core = project / 'dist' / f'Quest Search and Notification Overlay {version}'
addons = project / 'addons' / 'tweenmenu-overhaul'
test = '-' in version
packaging = project / 'packaging' / version.split('-')[0]
out = project / 'release' / version / f'Quest Search and Notification Overlay {version}.zip'

core_files = ['SKSE/Plugins/QuestSearchOverlay.dll', 'SKSE/Plugins/QuestSearchOverlay.ini',
              'SKSE/Plugins/QuestSearchOverlay_GatherQuests.txt',  # 1.7.0-test11
              'SKSE/Plugins/QuestSearchOverlay-LICENSE.txt', 'SKSE/Plugins/QuestSearchOverlay-THIRD-PARTY.txt'] + \
             [f'PrismaUI/views/QuestSearchOverlay/{f}' for f in
              ('index.html', 'overlay.css', 'overlay.js', 'boxes.css', 'boxes.js', 'looks.js', 'thanks.txt')]
if test:
    core_files += [p.relative_to(core).as_posix() for p in sorted((core / 'Scripts').rglob('*')) if p.is_file()]

entries = []  # (path in zip, source file)
for f in core_files:
    entries.append(('Core/' + f, core / f))
entries.append(('TweenMenu Overhaul - Replace/interface/tweenoptions/quests.json',
                addons / 'Replace' / 'interface' / 'tweenoptions' / 'quests.json'))
entries.append(('TweenMenu Overhaul - Add/interface/tweenoptions/qsno_questsearch.json',
                addons / 'Add' / 'interface' / 'tweenoptions' / 'qsno_questsearch.json'))
for mod in ('Prisma UI', 'Magelight UI'):  # 1.9.0
    entries.append((f'UI mod - {mod}/SKSE/Plugins/QuestSearchOverlay_UIMod.ini', packaging / 'uimod' / mod / 'QuestSearchOverlay_UIMod.ini'))
entries.append(('fomod/info.xml', packaging / 'fomod' / 'info.xml'))
entries.append(('fomod/ModuleConfig.xml', packaging / 'fomod' / 'ModuleConfig.xml'))
entries.append(('README.txt', packaging / 'README.txt'))

missing = [str(src) for _, src in entries if not src.is_file()]
if missing:
    sys.exit('Missing source files:\n  ' + '\n  '.join(missing))
extra = [p for p in core.rglob('*') if p.is_file() and p.relative_to(core).as_posix() not in core_files]
if extra:
    sys.exit('The core package holds files this script does not ship: ' + ', '.join(str(p) for p in extra))
if out.exists():
    sys.exit(f'Release zip exists, not overwriting: {out}')

for name in ('fomod/info.xml', 'fomod/ModuleConfig.xml'):
    xml.dom.minidom.parse(str(dict(entries)[name]))  # must parse

out.parent.mkdir(parents=True, exist_ok=True)
with zipfile.ZipFile(out, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for name, src in entries:
        z.write(src, name)

# Verify: reopen, compare every entry with its source, parse the XML from the zip.
with zipfile.ZipFile(out) as z:
    bad = z.testzip()
    if bad:
        sys.exit(f'Corrupt entry in the zip: {bad}')
    names = z.namelist()
    assert names == [n for n, _ in entries], 'zip entries differ from the plan'
    for name, src in entries:
        data = z.read(name)
        if data != src.read_bytes():
            sys.exit(f'Entry differs from its source: {name}')
        print(f'{hashlib.sha256(data).hexdigest().upper()}  {len(data):>7}  {name}')
    for name in ('fomod/info.xml', 'fomod/ModuleConfig.xml'):
        xml.dom.minidom.parseString(z.read(name))
print(f'ZIP SHA256 {hashlib.sha256(out.read_bytes()).hexdigest().upper()}  {out.stat().st_size} bytes  {out}')
print('PASS: zip opens, every entry matches its source, the XML parses')
