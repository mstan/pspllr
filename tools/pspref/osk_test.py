# SPDX-License-Identifier: GPL-3.0-only
"""The on-screen keyboard: pages, editing, conversion, what the title reads, and the picture.

Compiles the shipped sources with osk_driver.cpp, without the emulator or a title, and
plays it with button presses. Fetches the pinned fonts and dictionary on first use. Set PSPLLR_OSK_CXX to pick a compiler, PSPLLR_RUNTIME_SOURCE
for a runtime source tree (default: the pinned export in the build cache) and
PSPLLR_OSK_PICTURES to keep the rendered pages.
"""
import hashlib
import json
import unittest

from dialog_harness import DialogTest, HERE

NOTICES = HERE / 'runtime/assets/osk'
# Input types and languages of the sceUtility interface.
DIGIT, SYMBOL, LOWER, UPPER = 1, 2, 4, 8
FW_DIGIT, HIRAGANA, HALF_KATAKANA, KATAKANA, KANJI = 0x100, 0x1000, 0x2000, 0x4000, 0x8000
HANGUL, URL = 0x40000, 0x80000
JAPANESE, ENGLISH, FRENCH, GERMAN, RUSSIAN, KOREAN, CHINESE = 0, 1, 2, 4, 8, 9, 10
(M_HIRAGANA, M_KATAKANA, M_WIDE_LATIN, M_WIDE_DIGIT, M_LATIN, M_ACCENT, M_DIGIT, M_RUSSIAN, M_WEB,
 M_FULL_LATIN, M_FULL_KOREAN, M_FULL_RUSSIAN) = range(12)
VARIANT, NEW_LINE, SHIFT, CAPS, HELP, UP, DOWN = 10, 11, 12, 13, 9, 5, 6


class Osk(DialogTest):
    DRIVER, PARTS = 'osk_driver.cpp', ('PspllrDialog.cpp', 'PspllrOskDraw.cpp')

    def open(self, ui=JAPANESE, field=0, mask=0, limit=12, text='', lines=1):
        self.do(f'open {ui} {field} {mask:x} {lines} {limit} {text}')

    @property
    def state(self):
        return json.loads(self.ask('state'))

    def text(self):
        return self.state['text']

    def places(self):
        return [tuple(map(int, key.split(','))) for key in self.ask('places').split()]

    def output(self, length):
        return [int(unit, 16) for unit in self.ask(f'output {length}').split()]

    def to(self, mode):
        for _ in range(12):
            if self.state['mode'] == mode:
                return
            self.do('press mode')
        self.fail(f'mode {mode} is not offered')

    # ---- What the title reads

    def test_accept_and_buffer(self):
        # Rules read from the 6.61 keyboard module; see runtime/README.md.
        self.open(limit=12)
        self.do('type はせを', 'press enter')
        self.assertFalse(self.state['done'], 'the first Enter only settles the text')
        self.do('press enter')
        state = self.state
        self.assertTrue(state['done'])
        self.assertEqual(state['result'], 2)
        self.assertEqual(self.output(0x80), [0x306f, 0x305b, 0x3092, 0])
        self.assertEqual(self.output(3), [0x306f, 0x305b, 0], 'cut inside the buffer, terminated')
        self.assertEqual(self.output(1), [0])
        self.assertEqual(self.output(0), [0])

    def test_unchanged_text_is_still_accepted(self):
        self.open(text='ハセヲ')
        self.do('press enter')
        self.assertEqual((self.state['done'], self.state['result']), (1, 2))
        self.assertEqual(self.output(0x80), [0x30cf, 0x30bb, 0x30f2, 0])

    def test_cancel(self):
        self.open(text='もと')
        self.do('type あ', 'press cancel')
        self.assertEqual((self.text(), self.state['asking']), ('もと', 0), 'first drops the unsettled text')
        self.do('press cancel')
        self.assertEqual(self.state['asking'], 1)
        self.do('press cancel')
        self.assertEqual((self.state['asking'], self.state['done']), (0, 0), 'No returns to the keyboard')
        self.do('press cancel push')
        self.assertEqual((self.state['done'], self.state['result']), (1, 1))
        self.assertEqual(self.output(0x80), [0])
        self.do('press push enter')
        self.assertEqual(self.text(), '', 'a finished keyboard takes no more input')

    # ---- Pages and masks

    def test_pages_of_each_language(self):
        expected = {
            JAPANESE: [M_HIRAGANA, M_KATAKANA, M_WIDE_LATIN, M_WIDE_DIGIT, M_LATIN, M_DIGIT, M_WEB, M_FULL_LATIN],
            ENGLISH: [M_LATIN, M_ACCENT, M_DIGIT, M_WEB, M_FULL_LATIN],
            RUSSIAN: [M_RUSSIAN, M_LATIN, M_DIGIT, M_WEB, M_FULL_RUSSIAN, M_FULL_LATIN],
            KOREAN: [M_FULL_KOREAN, M_LATIN, M_DIGIT, M_WEB, M_FULL_LATIN],
            CHINESE: [M_LATIN, M_DIGIT, M_WEB, M_FULL_LATIN],
        }
        for language, modes in expected.items():
            self.open(ui=language)
            self.assertEqual(self.state['modes'], modes, language)
            self.open(ui=ENGLISH, field=language + 1)
            self.assertEqual(self.state['modes'], modes, 'the field names the language')

    def test_masks(self):
        digits = '0123456789'
        for language in (JAPANESE, ENGLISH, RUSSIAN, KOREAN):
            self.open(ui=language, mask=DIGIT)
            self.assertEqual(self.state['modes'], [M_DIGIT])
            self.assertEqual(sorted(self.ask('keys')[:10]), list(digits))
            self.open(ui=language, mask=HIRAGANA)
            self.assertEqual(self.state['modes'], [M_HIRAGANA])
            self.assertFalse([c for c in self.ask('keys') if not ('ぁ' <= c <= 'ゖ' or c == 'ー')])
            self.open(ui=language, mask=UPPER)
            self.assertFalse([c for c in self.ask('keys') if c.lower() == c])
        self.open(mask=HIRAGANA)
        self.do('press space')
        self.assertEqual(self.text(), '', 'a space is a symbol')
        self.open(mask=LOWER)
        self.do('type a')
        self.do(f'key {VARIANT}')
        self.assertEqual(self.text(), 'a', 'no capital in a lower case field')

    def test_every_mask_leaves_a_way_to_type(self):
        for bit in range(20):
            for language in range(12):
                self.open(ui=language, mask=1 << bit)
                self.assertTrue(self.state['modes'])
                self.assertTrue(self.ask('keys'), (bit, language))
        self.open(mask=0x80000000)
        self.assertTrue(self.ask('keys'))
        self.open(ui=99, field=77)
        self.assertEqual(self.state['modes'][0], M_LATIN)

    def test_url_field(self):
        self.open(ui=ENGLISH, mask=URL, limit=40)
        self.to(M_WEB)
        self.do('type')
        self.do('press push push r', 'press right push')
        self.assertEqual(self.text(), '.nethttps://')
        self.assertNotIn(' ', self.ask('keys'))

    # ---- Editing

    def test_multi_tap(self):
        self.open()
        self.do('press push push')
        self.assertEqual(self.text(), 'い')
        self.do('press r push')
        self.assertEqual(self.text(), 'いあ')
        self.open()
        self.do('type ああんぱっょ')
        self.assertEqual(self.text(), 'ああんぱっょ')

    def test_limit(self):
        self.open(limit=2)
        self.do('type あい', 'press r right push push')
        self.assertEqual(self.text(), 'あい')
        self.open(limit=0)
        self.do('press push space')
        self.assertEqual(self.text(), '')
        self.open(limit=3, text='あいうえお')
        self.assertEqual(self.text(), 'あいう')
        self.open(ui=ENGLISH, limit=6)
        self.to(M_WEB)
        self.do('press right push')
        self.assertEqual(self.text(), 'www.', 'only the entry that fits')

    def test_cursor_and_erase(self):
        self.open(text='abc')
        self.do('press l l erase')
        self.assertEqual((self.text(), self.state['cursor']), ('bc', 0))
        self.do('press erase l')
        self.assertEqual((self.text(), self.state['cursor']), ('bc', 0))
        self.do('press r r r')
        self.assertEqual(self.state['cursor'], 2)

    def test_lines(self):
        self.open(lines=3, limit=40, text='abcd|ef')
        self.do(f'key {UP}')
        self.assertEqual(self.state['cursor'], 2)
        self.do(f'key {DOWN}')
        self.assertEqual(self.state['cursor'], 7)
        self.do(f'key {NEW_LINE}')
        self.assertEqual(self.text(), 'abcd|ef|')
        self.open(lines=1, text='abcd')
        self.do(f'key {NEW_LINE}')
        self.assertEqual(self.text(), 'abcd', 'one line only')

    def test_variants(self):
        for before, after in ('はば', 'ばぱ', 'ぱは', 'つっ', 'っづ', 'づつ', 'かが', 'ゃや', 'aA', 'éÉ', 'ёЁ', 'дД', 'ａＡ'):
            self.open(text=before)
            self.do(f'key {VARIANT}')
            self.assertEqual(self.text(), after)

    def test_full_page(self):
        self.open(ui=ENGLISH, limit=20)
        self.to(M_FULL_LATIN)
        self.do(f'key {SHIFT}', 'type Q', 'type w', f'key {SHIFT}', 'type @', 'type 2')
        self.assertEqual(self.text(), 'Qw@2')
        self.open(ui=ENGLISH, limit=20)
        self.to(M_FULL_LATIN)
        self.do(f'key {CAPS}', 'type QW1;', f'key {SHIFT}', 'type q', 'type W')
        self.assertEqual(self.text(), 'QW1;qW', 'caps turns letters only')
        # Shift alone reaches everything a computer's keyboard types.
        typed = set(self.ask('keys'))
        self.assertEqual({chr(c) for c in range(33, 127)} - typed, set())

    def test_hangul(self):
        self.open(ui=KOREAN, limit=3)
        self.do('type ㅎㅏㄴㄱㅡㄹ')
        self.assertEqual(self.text(), '한글')
        self.do('press erase')
        self.assertEqual(self.text(), '한그')
        self.open(ui=KOREAN, limit=1)
        self.do('type ㄱㅏㄱㅏ')
        self.assertEqual(self.text(), '각', 'splitting needs room for a second syllable')

    # ---- Conversion

    def test_convert(self):
        self.open(limit=20)
        self.do('type はるか', 'press space')
        phrases = self.state['phrases']
        self.assertEqual([p['reading'] for p in phrases], ['はるか'])
        self.assertIn('遥', phrases[0]['choices'])
        self.assertIn('はるか', phrases[0]['choices'])
        self.assertIn('ハルカ', phrases[0]['choices'])
        first, second = phrases[0]['choices'][:2]
        self.assertEqual(self.text(), first)
        self.do('press space')
        self.assertEqual((self.text(), self.state['listing']), (first, 1), 'the second press lists')
        self.do('press space')
        self.assertEqual(self.text(), second)
        self.do('press left push')
        self.assertEqual((self.text(), self.state['start'], self.state['phrases']), (first, 1, []))
        self.do('press enter')
        self.assertTrue(self.state['done'])

    def test_convert_phrases(self):
        self.open(limit=30)
        self.do('type わたしのなまえ', 'press space')
        state = self.state
        self.assertEqual(state['text'], '私の名前')
        self.assertEqual([p['reading'] for p in state['phrases']], ['わたしの', 'なまえ'])
        self.assertEqual(''.join(p['reading'] for p in state['phrases']), 'わたしのなまえ')
        length = len(state['phrases'][0]['reading'])
        self.do('press l')
        self.assertEqual(len(self.state['phrases'][0]['reading']), length - 1)
        self.do('press r r')
        self.assertEqual(len(self.state['phrases'][0]['reading']), length + 1)
        self.do('press cancel')
        self.assertEqual((self.text(), self.state['phrases']), ('わたしのなまえ', []))
        self.do('press cancel')
        self.assertEqual(self.text(), '')
        self.open(limit=30)
        self.do('type うごく', 'press space')
        self.assertEqual(self.text(), '動く', 'an inflected ending')
        for kana, written in (('あたらしい', '新しい'), ('たべました', '食べました'), ('かった', '買った'), ('やまだたろう', '山田太郎')):
            self.open(limit=30)
            self.do('type ' + kana, 'press space')
            state = self.state
            self.assertIn(written, [state['text']] + [c for p in state['phrases'] for c in p['choices']], kana)

    def test_convert_keeps_to_the_field(self):
        # The first two forms of this reading (再従兄弟, 再従姉妹) are longer than the reading.
        self.open(limit=4)
        self.do('type はとこ', 'press space')
        self.assertEqual(self.text(), '再従兄弟')
        self.open(limit=3)
        self.do('type はとこ', 'press space')
        self.assertLessEqual(len(self.text()), 3)
        seen = {}
        for button in ('space', 'left'):
            for _ in range(12):
                self.do('press ' + button)
                self.assertLessEqual(len(self.text()), 3)
                seen.setdefault(button, set()).add(self.text())
        self.assertEqual(seen['space'], {'鳩子', 'はとこ', 'ハトコ'})
        self.assertEqual(seen['left'], seen['space'], 'neither way stops at a form that does not fit')
        for name, arguments in (('kana field', dict(mask=HIRAGANA | KATAKANA | FW_DIGIT)), ('English console', dict(ui=ENGLISH, field=JAPANESE + 1))):
            self.open(**arguments)
            self.do('type は', 'press space')
            self.assertEqual(self.state['phrases'], [], name)
        self.open(mask=KANJI | HIRAGANA)
        self.do('type はるか', 'press space')
        choices = self.state['phrases'][0]['choices']
        self.assertNotIn('ハルカ', choices)
        self.assertIn('遥', choices)
        self.open()
        self.do('words 0', 'type は', 'press space', 'words 1')
        self.assertEqual(self.text(), 'は\u3000', 'without a dictionary Triangle is a space')

    def test_saved_state(self):
        self.open(limit=30)
        self.do('type わたしのなまえ', 'press space space space')
        before = self.state
        self.do('reload')
        self.assertEqual(self.state, before)
        self.do('words 0', 'reload')
        self.assertEqual((self.text(), self.state['phrases']), ('わたしのなまえ', []))
        self.do('words 1')

    def test_any_buttons(self):
        # A fixed pseudo-random walk over everything; the invariants the title depends on hold.
        buttons = 'up down left right push push push push cancel erase space space enter mode l r'.split()
        seed = 1
        for language in range(12):
            for mask in (0, HIRAGANA | KANJI, LOWER | DIGIT, HANGUL, URL, 0xfffff):
                self.open(ui=language, mask=mask, limit=5, lines=2)
                for _ in range(30):
                    presses = []
                    for _ in range(10):
                        seed = seed * 1103515245 + 12345 & 0x7fffffff
                        presses.append(buttons[seed >> 16 & 15])
                    self.do('press ' + ' '.join(presses), 'reload')
                    state = self.state
                    self.assertLessEqual(len(state['text']), 5)
                    self.assertTrue(0 <= state['start'] <= state['cursor'] <= len(state['text']))
                    self.assertEqual(self.output(6)[-1], 0)
                    if state['done']:
                        break

    # ---- The picture

    def test_every_key_has_a_glyph(self):
        for language in range(12):
            self.open(ui=language)
            self.assertEqual(self.ask('missing'), '')

    def test_layout_and_colours(self):
        self.open()
        self.do('title ')
        _, pixel = self.draw('layout-ja')
        # Positions, sizes and colours measured in Sony's printed captures (runtime/README.md).
        self.assertEqual(self.places(), [
            *((x, 46, 72, 30) for x in (43, 120, 197)),
            *((x, 82, 34, 30) for x in (23, 62, 100, 139, 177, 216)),
            *((x, y, 72, 30) for y in (118, 154, 190, 226) for x in (43, 120, 197))])
        self.near(pixel(470, 20), (149, 178, 175), 2)
        for x in (125, 200):
            self.near(pixel(x, 57), (166, 206, 57), 12)
        self.near(pixel(20, 57), (179, 228, 236), 12)
        self.near(pixel(62, 74), (149, 186, 229), 12)
        for x in (43, 120, 197):
            self.near(pixel(x, 166), (246, 243, 248), 12)
            self.near(pixel(x - 24, 151), (199, 206, 215), 12)
        for x, shade in ((247, (217, 224, 230)), (284, (228, 228, 233)), (364, (240, 240, 240)), (450, (249, 249, 249))):
            self.near(pixel(x, 90), shade, 6)
        self.near(pixel(300, 242), (255, 255, 255), 30)
        self.assertLess(sum(pixel(20, 126)), sum(pixel(20, 162)) - 60, 'the focused key is darker')

    def ink(self, pixel, box, dark=True):
        # The box of what stands out from the most common tone in it.
        points = [(x, y) for y in range(box[1], box[3]) for x in range(box[0], box[2])]
        tone = {at: sum(pixel(*at)) for at in points}
        ground = sorted(tone.values())[len(points) // 2]
        peak = min(tone.values()) if dark else max(tone.values())
        hit = [at for at in points if abs(tone[at] - peak) < abs(tone[at] - ground)]
        return min(x for x, _ in hit), min(y for _, y in hit), max(x for x, _ in hit) + 1, max(y for _, y in hit) + 1

    def test_marks_stand_where_the_manual_shows_them(self):
        self.open(ui=ENGLISH, text='PLAY')
        self.do('title ', 'cross 1', 'press up right')
        self.addCleanup(self.do, 'cross 0')
        _, pixel = self.draw('marks')
        # Edges at half strength in the capture on page 20 of the PSP-E1000 manual.
        for name, box, dark, wanted in (
                ('triangle', (9, 33, 24, 46), False, (11.6, 34.1, 21.6, 43.0)), ('circle', (163, 33, 177, 46), False, (165.0, 34.0, 174.0, 43.1)),
                ('START', (85, 33, 121, 46), False, (87.0, 34.0, 118.0, 45.0)), ('L', (9, 69, 24, 84), False, (11.0, 70.9, 22.1, 82.1)),
                ('square', (163, 69, 176, 83), False, (165.1, 70.9, 174.0, 80.0)), ('left', (25, 79, 38, 94), True, (27.9, 81.6, 35.8, 92.0)),
                ('up', (61, 81, 77, 94), True, (64.0, 84.0, 73.8, 92.6)), ('right', (141, 79, 153, 94), True, (143.1, 81.6, 150.5, 91.5)),
                ('delete', (174, 80, 192, 94), True, (176.6, 82.2, 190.0, 92.9)), ('?', (219, 80, 231, 94), True, (222.1, 82.0, 229.1, 93.0)),
                ('SELECT', (355, 254, 400, 269), False, (359.4, 256.0, 395.6, 268.0)), ('mode', (402, 252, 439, 272), False, (404.9, 253.9, 436.1, 270.0))):
            for got, edge in zip(self.ink(pixel, box, dark), wanted):
                self.assertLess(abs(got - edge), 1.7, (name, self.ink(pixel, box, dark), wanted))

    def test_voiced_marks_stand_where_the_manual_shows_them(self):
        self.open()
        self.do('title ', 'press up right')
        _, pixel = self.draw('layout-ja')
        # Centres measured in the capture on page 26 of the PSP-3000 manual.
        for left, right, wanted in ((43, 54, (48.8, 227.9)), (55, 63, (59.2, 228.3))):
            tone = {(x, y): sum(pixel(x, y)) for y in range(222, 232) for x in range(left, right)}
            ground = sorted(tone.values())[len(tone) * 2 // 3]
            ink = {at: max(0, ground - value - 24) for at, value in tone.items()}
            for axis in (0, 1):
                centre = sum(at[axis] * weight for at, weight in ink.items()) / sum(ink.values()) + 0.5
                self.assertLess(abs(centre - wanted[axis]), 1.2, (left, axis, centre))

    def test_mode_marks(self):
        # Page 21 of the PSP-E1000 manual: a 0, accented a 0, an empty box and 0, URL 0. Page 26 of
        # the PSP-3000 manual: the kana and an empty box. The full-width pages follow the narrow ones.
        for language, boxes in ((ENGLISH, {4: (1, 1), 5: (1, 1), 6: (0, 1), 8: (1, 1)}), (JAPANESE, {0: (1, 0), 1: (1, 0), 2: (1, 1), 3: (0, 1)})):
            self.open(ui=language)
            self.do('title ')
            for mode, wanted in boxes.items():
                self.to(mode)
                _, pixel = self.draw(f'mode-{language}-{mode}')
                got = tuple(int(any(min(pixel(x, y)) > 225 for x in range(left, left + 11) for y in range(256, 267))) for left in (408, 423))
                self.assertEqual(got, wanted, (language, mode))
                self.assertLess(max(min(pixel(419, y)) for y in range(257, 268)), 225, 'the mark stays in its own box')

    def test_full_page_has_its_own_grid(self):
        # The small keys' columns go on below the text field, down to the lower rule.
        columns = (23, 62, 100, 139, 177, 216, 257, 296, 335, 375, 414, 453)
        for language in (ENGLISH, RUSSIAN, KOREAN):
            self.open(ui=language)
            for mode in self.state['modes']:
                if mode < M_FULL_LATIN:
                    continue
                self.to(mode)
                keys = self.places()[9:]
                self.assertEqual(keys, [(columns[i % 12], 114 + 27 * (i // 12), 34, 22) for i in range(47)] +
                                 [(43, 222, 72, 22), (120, 222, 72, 22), (276, 222, 230, 22), (434, 222, 72, 22)])

    def test_mark_pads(self):
        # First what the key shows, then the order chosen for this keyboard.
        self.open(ui=ENGLISH, limit=60)
        self.do('type .')
        for wanted in '@,?!':
            self.do('press push')
            self.assertEqual(self.text(), wanted)
        self.open(ui=ENGLISH, limit=60)
        self.do('type /')
        for wanted in '=+*_':
            self.do('press push')
            self.assertEqual(self.text(), wanted)

    def test_pages_draw(self):
        seen = {}
        for language in range(12):
            self.open(ui=language, limit=60)
            self.do('title Name|')
            for mode in self.state['modes']:
                self.to(mode)
                pixels, _ = self.draw(f'page-{language}-{mode}')
                digest = hashlib.sha256(pixels).hexdigest()
                if language < CHINESE:  # which shows the English wording
                    self.assertNotIn(digest, seen, (language, mode))
                seen[digest] = language, mode
                again, _ = self.draw(f'page-{language}-{mode}')
                self.assertEqual(pixels, again, 'the same state gives the same picture')
        self.open(limit=60, lines=9, text='あいうえおかきくけこさしすせそたちつてとなにぬねのはひふへほ|まみ|むめも|やゆよ|わ')
        self.draw('long')
        self.do('type はるか', 'press space space')
        self.draw('choices')
        self.do('press cancel cancel', f'key {HELP}')
        self.draw('help')
        self.do('press cancel cancel')
        self.assertEqual(self.state['asking'], 1)
        self.draw('question')

    def test_other_memory_stays_out_of_the_picture(self):
        # Masks are filtered, so a sample at an edge also reads the texel after it.
        self.addCleanup(self.do, 'after 1')
        for ui in (JAPANESE, ENGLISH, KOREAN):
            self.open(ui=ui, limit=60, text='あア漢W한' * 12, lines=9)
            self.do('title プレイヤー名編集|gjpq')
            for mode in self.state['modes']:
                self.to(mode)
                for scale in (1, 2, 3, 4):
                    pictures = set()
                    for value in (0, 1):
                        self.do(f'after {value}')
                        pictures.add(self.draw(f'memory-{value}', scale)[0])
                    self.assertEqual(len(pictures), 1, (ui, mode, scale))

    def test_wording_follows_the_console(self):
        pictures = []
        for ui, field in ((JAPANESE, ENGLISH), (ENGLISH, ENGLISH), (GERMAN, ENGLISH)):
            self.open(ui=ui, field=field + 1)
            self.do('title ')
            self.assertEqual(self.state['modes'][0], M_LATIN)
            pictures.append(self.draw(f'wording-{ui}')[0])
        self.assertEqual(len(set(pictures)), 3)

    def test_text_shows(self):
        self.open(ui=ENGLISH)
        _, empty = self.draw('field-empty', frame=40)
        self.do('type abc', 'press enter')
        _, full = self.draw('field-abc', frame=40)
        area = [(x, y) for x in range(247, 275) for y in range(38, 56)]
        self.assertGreater(sum(sum(full(*at)) < sum(empty(*at)) - 120 for at in area), 60)

    # ---- What ships

    def test_assets(self):
        # Digests are in docs/licenses/README.md too.
        listing = (HERE.parents[1] / 'docs/licenses/README.md').read_text(encoding='utf-8')
        self.assertEqual(len(self.assets), 3)
        for name, path in self.assets.items():
            self.assertIn(hashlib.sha256(path.read_bytes()).hexdigest(), listing, name)
        for name in ('LICENSE-BIZUDPGothic.txt', 'LICENSE-NanumGothic.txt'):
            self.assertIn('SIL OPEN FONT LICENSE Version 1.1', (NOTICES / name).read_text(encoding='utf-8'))
        self.assertIn('GNU GENERAL PUBLIC LICENSE', (NOTICES / 'LICENSE-skk-ja.txt').read_text(encoding='utf-8'))


if __name__ == '__main__':
    unittest.main()
