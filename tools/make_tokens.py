"""Builds data/tokens.tsv, the list of every MTG token that the board carries, from Scryfall.

Run:  python tools/make_tokens.py
Needs internet. One line per token, tab separated:
  kind  colors  name  type_line  power/toughness  text   (a newline in the text is written as \n)
Scryfall's terms ask for a clear User-Agent and no more than about 10 requests a second.
"""
import json
import os
import re
import sys
import time
import urllib.parse
import urllib.request

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(root, 'data', 'tokens.tsv')
QUERY = '(layout:token or layout:double_faced_token or layout:emblem) -is:funny'


def fetch(url):
    request = urllib.request.Request(url, headers={
        'User-Agent': 'MTGLifeTracker/1.0 (open source life counter)', 'Accept': 'application/json'})
    with urllib.request.urlopen(request, timeout=30) as reply:
        return json.load(reply)


def kind_of(type_line):
    t = type_line.lower()
    if 'emblem' in t:
        return 'Emblem'
    if 'creature' in t:
        return 'Creature'
    if 'artifact' in t:
        return 'Artifact'
    if 'enchantment' in t:
        return 'Enchantment'
    return 'Other'


def clean(text):
    # Keep it plain: the printer font has no fancy characters.
    for a, b in (('\u2014', '-'), ('\u2013', '-'), ('\u2212', '-'), ('\u2022', '*'), ('\u2019', "'"),
                 ('\u2018', "'"), ('\u201c', '"'), ('\u201d', '"'), ('\u00e9', 'e'), ('\u00fb', 'u'),
                 ('\u00e0', 'a'), ('\u00e1', 'a'), ('\u00ed', 'i'), ('\u00f6', 'o'), ('\u2026', '...')):
        text = text.replace(a, b)
    text = text.replace('\t', ' ')
    return ''.join(c if 32 <= ord(c) < 127 or c == '\n' else '?' for c in text)


url = 'https://api.scryfall.com/cards/search?' + urllib.parse.urlencode(
    {'q': QUERY, 'unique': 'cards', 'order': 'name'})
cards = []
while url:
    page = fetch(url)
    cards += page['data']
    url = page.get('next_page')
    time.sleep(0.12)

# Most "Card" results are art, bios and checklists. Keep the game aids players really use.
KEEP_CARDS = {"City's Blessing", 'Day', 'Day Vs. Night', 'Energy Reserve', 'Foretell', 'On an Adventure',
              'Plot', 'Radiation', 'Roll for Initiative', 'Start Your Engines!', 'The Monarch'}
SKIP_TYPES = ('boss', 'event', 'stickers')

rows, seen = [], set()
for card in cards:
    faces = card.get('card_faces') or [card]
    face = faces[0]   # a double-faced token prints as its front
    name = clean(face.get('name') or card['name'])
    type_line = clean(face.get('type_line') or card.get('type_line', ''))
    text = clean((face.get('oracle_text') or '').strip())
    pt = ''
    if face.get('power') is not None:
        pt = '%s/%s' % (face['power'], face.get('toughness'))
    colors = ''.join(face.get('colors') or card.get('colors') or [])
    colors = ''.join(c for c in 'WUBRG' if c in colors)
    if type_line == 'Card' and name not in KEEP_CARDS:
        continue
    if type_line.lower().split(' ')[0] in SKIP_TYPES:
        continue
    row = (kind_of(type_line), colors, name, type_line, pt, text.replace('\n', '\\n'))
    if row in seen:
        continue
    seen.add(row)
    rows.append(row)

order = {'Creature': 0, 'Artifact': 1, 'Enchantment': 2, 'Emblem': 3, 'Other': 4}
rows.sort(key=lambda r: (order[r[0]], r[2].lower(), r[1], r[4], r[5]))
os.makedirs(os.path.dirname(OUT), exist_ok=True)
with open(OUT, 'w', encoding='ascii', newline='\n') as f:
    for r in rows:
        f.write('\t'.join(r) + '\n')

print(len(rows), 'tokens,', os.path.getsize(OUT), 'bytes')
from collections import Counter
print(Counter(r[0] for r in rows))
print(Counter((r[0], r[1] if len(r[1]) < 2 else 'multi' if r[1] else 'colorless') for r in rows).most_common(30))
longest = max(rows, key=lambda r: len(r[5]))
print('longest text', len(longest[5]), longest[2])
