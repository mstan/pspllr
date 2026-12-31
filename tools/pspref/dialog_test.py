# SPDX-License-Identifier: GPL-3.0-only
"""The save-data, message and other system dialogs: buttons, results, wording and the picture.

Compiles the shipped sources with dialog_driver.cpp, without the emulator or a title. The contract
tests also cut the button handling out of the donor's dialogs and out of ours, and play both
the same way. See dialog_harness.py and osk_test.py for the settings.
"""
import hashlib
import re
import subprocess
import unittest

from dialog_harness import DialogTest, HERE, SOURCES, runtime_source

# Stands in for the runtime, so it lives with the tests.
CONTRACT = HERE.parents[1] / 'tests/pspref/dialog_contract.cpp'

JAPANESE, ENGLISH, FRENCH, GERMAN, RUSSIAN, KOREAN, CHINESE_T, CHINESE_S = 0, 1, 2, 4, 8, 9, 10, 11
LANGUAGES = range(12)
(NONE, SAVE_LIST, SAVE_ASK, SAVE_OVER, SAVING, SAVED, LOAD_LIST, LOAD_ASK, LOADING, LOADED, LOAD_NOTHING,
 DELETE_LIST, DELETE_ASK, DELETING, DELETED, DELETE_NOTHING, SAVE_FAILED, LOAD_FAILED, DELETE_FAILED) = SCREENS = range(19)
LOAD, SAVE, LIST_LOAD, LIST_SAVE, LIST_DELETE, LIST_ALL_DELETE, DELETE = MODES = 2, 3, 4, 5, 6, 7, 10
OK, CANCELLED, NO_DATA, NOTHING_TO_DELETE = 0, 1, 0x80110307, 0x80110347
LISTS = SAVE_LIST, LOAD_LIST, DELETE_LIST
ASKS = SAVE_ASK, SAVE_OVER, LOAD_ASK, DELETE_ASK
WAITS = SAVING, LOADING, DELETING


def function(source, signature):
    """The text of a function definition, from its signature to its closing brace."""
    start = source.index(signature)
    depth, at = 0, source.index('{', start)
    while True:
        depth += {'{': 1, '}': -1}.get(source[at], 0)
        at += 1
        if not depth:
            return source[start:at] + '\n'


class Dialog(DialogTest):
    DRIVER, PARTS = 'dialog_driver.cpp', ('PspllrDialog.cpp', 'PspllrSave.cpp', 'PspllrMessage.cpp', 'PspllrSystem.cpp')

    def step(self, screen, mode, buttons='', yes=1, selected=0, count=1, exists=1):
        pressed = ' '.join('1' if name in buttons.split() else '0' for name in ('enter', 'back', 'left', 'right'))
        after, at, choice, start, finish, result, keep = eval(self.ask(f'step {screen} {selected} {yes} {pressed} {mode} {count} {exists}'), {})
        return dict(screen=after, selected=at, yes=choice, start=start, finish=finish, result=None if result < 0 else result, keep=keep)

    def goes(self, answer, screen, start=0, result=None, finish=0, keep=0):
        self.assertEqual((answer['screen'], answer['start'], answer['result'], answer['finish'], answer['keep']), (screen, start, result, finish or int(result is not None), keep))

    # ---- What the buttons do

    def test_saving(self):
        self.goes(self.step(SAVE_LIST, LIST_SAVE, 'enter', exists=0), SAVING, start=1)
        asked = self.step(SAVE_LIST, LIST_SAVE, 'enter')
        self.goes(asked, SAVE_OVER)
        self.assertEqual(asked['yes'], 0, 'replacing data starts on no')
        self.goes(self.step(SAVE_LIST, LIST_SAVE, 'back'), SAVE_LIST, result=CANCELLED)
        self.goes(self.step(SAVE_ASK, SAVE, 'enter'), SAVING, start=1)
        self.goes(self.step(SAVE_ASK, SAVE, 'enter', yes=0), SAVE_ASK, result=CANCELLED)
        for mode, screen, result in ((SAVE, SAVE_OVER, CANCELLED), (LIST_SAVE, SAVE_LIST, None)):
            self.goes(self.step(SAVE_OVER, mode, 'enter', yes=0), screen, result=result)
            self.goes(self.step(SAVE_OVER, mode, 'back'), screen, result=result)
            self.goes(self.step(SAVE_OVER, mode, 'enter'), SAVING, start=1)
            self.goes(self.step(SAVED, mode, 'enter'), SAVED)
            self.goes(self.step(SAVED, mode, 'back'), SAVED, result=OK, keep=1)
        self.goes(self.step(SAVE_FAILED, SAVE, 'back'), SAVE_FAILED, result=CANCELLED)
        self.goes(self.step(SAVE_FAILED, LIST_SAVE, 'back'), SAVE_LIST)

    def test_loading(self):
        self.goes(self.step(LOAD_LIST, LIST_LOAD, 'enter'), LOADING, start=1)
        self.goes(self.step(LOAD_LIST, LIST_LOAD, 'back'), LOAD_LIST, result=CANCELLED)
        self.goes(self.step(LOAD_ASK, LOAD, 'enter'), LOADING, start=1)
        self.goes(self.step(LOAD_ASK, LOAD, 'enter', yes=0), LOAD_ASK, result=CANCELLED)
        for button in ('enter', 'back'):
            self.goes(self.step(LOADED, LOAD, button), LOADED, result=OK, keep=1)
        # The code of a failed load stays the result.
        self.goes(self.step(LOAD_FAILED, LOAD, 'back'), LOAD_FAILED, finish=1)
        self.goes(self.step(LOAD_FAILED, LIST_LOAD, 'back'), LOAD_LIST)
        self.goes(self.step(LOAD_NOTHING, LIST_LOAD, 'enter'), LOAD_NOTHING)
        self.goes(self.step(LOAD_NOTHING, LIST_LOAD, 'back'), LOAD_NOTHING, result=NO_DATA)

    def test_deleting(self):
        for mode in (LIST_DELETE, LIST_ALL_DELETE):
            asked = self.step(DELETE_LIST, mode, 'enter')
            self.goes(asked, DELETE_ASK)
            self.assertEqual(asked['yes'], 0, 'deleting starts on no')
            self.goes(self.step(DELETE_ASK, mode, 'back'), DELETE_LIST)
            self.goes(self.step(DELETE_FAILED, mode, 'back'), DELETE_LIST)
            after = self.step(DELETED, mode, 'back', selected=3, count=3)
            self.goes(after, DELETE_LIST)
            self.assertEqual(after['selected'], 2, 'the last entry is gone')
        self.goes(self.step(DELETE_ASK, DELETE, 'enter'), DELETING, start=1)
        self.goes(self.step(DELETE_ASK, DELETE, 'enter', yes=0), DELETE_ASK, result=CANCELLED)
        self.goes(self.step(DELETE_FAILED, DELETE, 'back'), DELETE_FAILED, finish=1)
        self.goes(self.step(DELETED, LIST_DELETE, 'back', count=0), DELETE_NOTHING)
        self.goes(self.step(DELETE_NOTHING, LIST_DELETE, 'back'), DELETE_NOTHING, result=NOTHING_TO_DELETE)

    def test_answers(self):
        for screen in ASKS:
            for mode in MODES:
                self.assertEqual(self.step(screen, mode, 'left', yes=0)['yes'], 1)
                self.assertEqual(self.step(screen, mode, 'right', yes=1)['yes'], 0)
                self.assertEqual(self.step(screen, mode, 'left', yes=1)['yes'], 1)
                # A direction counts before the button pressed with it.
                self.assertEqual(self.step(screen, mode, 'left enter', yes=0)['start'], 1)

    def test_waiting_takes_no_buttons(self):
        for screen in WAITS:
            for mode in MODES:
                self.assertEqual(self.step(screen, mode, 'enter back left right'), dict(screen=screen, selected=0, yes=1, start=0, finish=0, result=None, keep=0))

    # ---- The same contract as the donor's dialogs

    @classmethod
    def contract(cls):
        """Builds the play twice, around the donor's code and around ours."""
        if hasattr(cls, 'plays'):
            return cls.plays
        read = lambda path: path.read_bytes().replace(b'\r\n', b'\n').decode('utf-8')
        donor, ours = cls.work / 'donor', cls.work / 'ours'
        names = [f'Core/Dialog/{name}' for name in ('PSPSaveDialog.cpp', 'PSPSaveDialog.h', 'PSPMsgDialog.cpp', 'PSPMsgDialog.h', 'SavedataParam.h', 'PSPDialog.cpp', 'PSPDialog.h')] + ['Core/HLE/sceCtrl.h', 'Core/HLE/ErrorCodes.h']
        for folder in (donor, ours):
            for name in names:
                (folder / name).parent.mkdir(parents=True, exist_ok=True)
                (folder / name).write_bytes(read(runtime_source() / name).encode('utf-8'))
        patch = cls.work / '0010.patch'
        patch.write_bytes(read(HERE / 'runtime/patches/0010-owned-save-dialog.patch').encode('utf-8'))
        subprocess.run(['git', 'init', '-q', str(ours)], check=True)
        subprocess.run(['git', 'apply', '--whitespace=nowarn', '--include=Core/Dialog/*', str(patch)], cwd=ours, check=True)
        cls.sources = {folder.name: {name.split('/')[-1]: read(folder / name) for name in names} for folder in (donor, ours)}
        cls.plays = {}
        for who, text in cls.sources.items():
            save, save_h, message, message_h = (text[name] for name in ('PSPSaveDialog.cpp', 'PSPSaveDialog.h', 'PSPMsgDialog.cpp', 'PSPMsgDialog.h'))
            block = lambda source, start, end='};\n': source[source.index(start):source.index(end, source.index(start)) + len(end)]
            errors = re.findall(r'^\t(SCE_(?:ERROR_)?UTILITY_\w+\s*= 0x\w+,)', text['ErrorCodes.h'], re.M) + re.findall(r'^\t(SCE_KERNEL_ERROR_BAD_ARGUMENT\s*= 0x\w+,)', text['ErrorCodes.h'], re.M)
            cuts = {
                'types': block(text['SavedataParam.h'], 'enum SceUtilitySavedataType') + 'enum : u32 { ' + ' '.join(errors) + ' };\n'
                    + '\n'.join(re.findall(r'^#define CTRL_(?:UP|DOWN|LEFT|RIGHT|CIRCLE|CROSS) .*$', text['sceCtrl.h'], re.M)) + '\n'
                    + '\n'.join(re.findall(r'^#define SCE_UTILITY_DIALOG_RESULT_.*$', text['PSPDialog.h'], re.M)) + '\n',
                'base': ''.join(function(text['PSPDialog.cpp'], f'{kind} PSPDialog::{name}(') for kind, name in (('void', 'UpdateCommon'), ('void', 'UpdateButtons'), ('bool', 'IsFadingOut'),
                    ('bool', 'IsButtonPressed'), ('bool', 'IsButtonHeld'), ('void', 'StartFade'), ('void', 'UpdateFade'), ('void', 'FinishFadeOut'))),
                'save_members': block(save_h, '	enum DisplayState {'),
                'message_members': '	void FormatErrorCode(uint32_t code);\n' + block(message_h, '	enum Flags {'),
            }
            message_types = message_h[message_h.index('#define SCE_UTILITY_MSGDIALOG_OPTION_ERRORSOUND'):message_h.index('class PSPMsgDialog')]
            handled = 'int PSPMsgDialog::Init(', 'int PSPMsgDialog::Update(', 'int PSPMsgDialog::Abort('
            if who == 'donor':
                cuts['save_members'] += block(save_h, '	enum DialogBanner {', '	};\n') + '	void DisplaySaveList(bool canMove = true);\n	void DisplayMessage(std::string_view text, bool hasYesNo = false);\n	void DisplayBanner(int) {}\n	void DisplaySaveIcon(bool) {}\n	void DisplaySaveDataInfo1() {}\n	void DisplaySaveDataInfo2(bool = false) {}\n'
                cuts['save'] = 'static const float FONT_SCALE = 0.55f;\n' + ''.join(function(save, name) for name in ('void PSPSaveDialog::DisplaySaveList(', 'void PSPSaveDialog::DisplayMessage(', 'int PSPSaveDialog::Update('))
                cuts['message_members'] += '	void DisplayMessage(const std::string &text, bool hasYesNo = false, bool hasOK = false);\n'
                cuts['message'] = message_types + 'void PSPMsgDialog::FormatErrorCode(uint32_t) {}\n' + ''.join(function(message, name) for name in ('void PSPMsgDialog::DisplayMessage(', *handled))
            else:
                cuts['save_members'] += '	void MoveInList();\n	void DrawScreen(PspllrSave::Screen) {}\n	void TakeButtons();\n'
                cuts['save'] = ''.join(function(save, name) for name in ('void PSPSaveDialog::MoveInList(', 'void PSPSaveDialog::TakeButtons(', 'int PSPSaveDialog::Update('))
                cuts['message_members'] += '	void DrawMessage() {}\n	void TakeDirections();\n'
                cuts['message'] = message_types + ''.join(function(message, name) for name in ('void PSPMsgDialog::FormatErrorCode(', 'void PSPMsgDialog::TakeDirections(', *handled))
            cuts['message_types'], cuts['message'] = message_types, cuts['message'][len(message_types):]
            for name, cut in cuts.items():
                (cls.work / who / f'cut_{name}.inc').write_text(cut, encoding='utf-8', newline='\n')
            cls.plays[who] = cls.compile(f'contract-{who}', CONTRACT, *(SOURCES / part for part in cls.PARTS), options=('-I', str(cls.work / who), '-Wno-unused'))
        return cls.plays

    def played(self, *arguments):
        both = [subprocess.run([str(program), *arguments], capture_output=True, encoding='utf-8', env=self.environment, check=True).stdout.splitlines() for program in self.contract().values()]
        self.assertEqual(len(both[0]), len(both[1]))
        for donor, ours in zip(*both):
            self.assertEqual(donor, ours)
        return both[0]

    def test_every_screen_answers_like_the_donor(self):
        lines = [list(map(int, line.split()[:4])) for line in self.played('steps')]
        self.assertEqual(len(lines), 18 * 7)
        self.assertTrue(all(cases == lines[0][2] for _, _, cases, _ in lines))
        self.assertGreater(lines[0][2], 20000)
        for screen in SCREENS[1:]:
            changes = sum(moved for at, _, _, moved in lines if at == screen)
            # A played stick answers on the second update, so waiting screens stay.
            self.assertEqual(changes == 0, screen in WAITS + (SAVED, LOADED, LOAD_NOTHING, DELETE_NOTHING), screen)

    def test_whole_dialogs_run_like_the_donor(self):
        results, screens = self.played('save')[-1][len('results '):].split(' screens ')
        self.assertTrue(all(int(n) > 100 for n in results.split()[:3]), results)
        self.assertTrue(all(int(n) > 100 for n in screens.split()[1:]), screens)

    def test_messages_run_like_the_donor(self):
        results = self.played('message')[-1].split()[1:5]
        self.assertTrue(all(int(n) > 100 for n in results), results)

    def test_the_rest_of_the_dialogs_is_the_donors(self):
        self.contract()
        donor, ours = (self.sources[who]['PSPSaveDialog.cpp'] for who in ('donor', 'ours'))
        for name in ('std::string PSPSaveDialog::GetSelectedSaveDirName(', 'void PSPSaveDialog::ExecuteNotVisibleIOAction(', 'static u32 NoMemstickResult(', 'void PSPSaveDialog::StartIOThread(',
                     'bool PSPSaveDialog::FinishIO(', 'int PSPSaveDialog::Shutdown('):
            self.assertEqual(function(donor, name), function(ours, name), name)
        # Our own members start afresh with every dialog, and a state carries them.
        members = lambda who: set(re.findall(r'^\t[\w:<>]+ (\w+)(?: = [^;]+)?;', self.sources[who]['PSPSaveDialog.h'], re.M))
        added = members('ours') - members('donor')
        self.assertEqual(added, {'ioError_', 'frame_'})
        opened, stated = (function(ours, name) for name in ('int PSPSaveDialog::Init(', 'void PSPSaveDialog::DoState('))
        for member in sorted(added):
            self.assertEqual(opened.count(f'\t{member} = 0;\n'), 1, member)
            opened = opened.replace(f'\t{member} = 0;\n', '')
            self.assertEqual(stated.count(f'\t\tDo(p, {member});\n'), 1, member)
            self.assertEqual(stated.count(f'\t\t{member} = 0;\n'), 1, member)
        self.assertEqual(function(donor, 'int PSPSaveDialog::Init('), opened)
        ending = stated.index('\tif (s >= 7) {')
        kept = stated[:ending] + '}\n'
        kept = kept.replace("\t// Version 7 keeps what our screens show besides: why a save failed, and the animation's place.\n", '').replace('"PSPSaveDialog", 1, 7)', '"PSPSaveDialog", 1, 6)')
        self.assertEqual(function(donor, 'void PSPSaveDialog::DoState('), kept)
        kept = function(ours, 'void PSPSaveDialog::ExecuteIOAction(').replace('ioError_ = ioParam_.Save(&ioRequest_, ioSaveDirName_);\n\t\tioDisplay_ = ioError_ == 0 ?', 'ioDisplay_ = ioParam_.Save(&ioRequest_, ioSaveDirName_) == 0 ?')
        self.assertEqual(function(donor, 'void PSPSaveDialog::ExecuteIOAction('), kept)
        donor, ours = (self.sources[who]['PSPMsgDialog.cpp'] for who in ('donor', 'ours'))
        for name in ('int PSPMsgDialog::Init(', 'int PSPMsgDialog::Abort(', 'int PSPMsgDialog::Shutdown(', 'void PSPMsgDialog::DoState('):
            self.assertEqual(function(donor, name), function(ours, name), name)

    def test_numbers_match_the_interface(self):
        self.contract()
        state = self.sources['donor']['PSPSaveDialog.h']
        names = re.findall(r'DS_\w+', state[state.index('enum DisplayState {'):state.index('};', state.index('enum DisplayState {'))])
        self.assertEqual(names, ['DS_NONE', 'DS_SAVE_LIST_CHOICE', 'DS_SAVE_CONFIRM', 'DS_SAVE_CONFIRM_OVERWRITE', 'DS_SAVE_SAVING', 'DS_SAVE_DONE', 'DS_LOAD_LIST_CHOICE', 'DS_LOAD_CONFIRM', 'DS_LOAD_LOADING',
            'DS_LOAD_DONE', 'DS_LOAD_NODATA', 'DS_DELETE_LIST_CHOICE', 'DS_DELETE_CONFIRM', 'DS_DELETE_DELETING', 'DS_DELETE_DONE', 'DS_DELETE_NODATA', 'DS_SAVE_FAILED', 'DS_LOAD_FAILED', 'DS_DELETE_FAILED'])
        modes = dict(re.findall(r'SCE_UTILITY_SAVEDATA_TYPE_(\w+)\s*= (\d+)', self.sources['donor']['SavedataParam.h']))
        self.assertEqual([int(modes[name]) for name in ('LOAD', 'SAVE', 'LISTLOAD', 'LISTSAVE', 'LISTDELETE', 'LISTALLDELETE', 'DELETE')], list(MODES))
        codes = dict(re.findall(r'SCE_UTILITY_SAVEDATA_ERROR_(\w+)\s*= (0x\w+)', self.sources['donor']['ErrorCodes.h']))
        for name, code in codes.items():
            reason = 1 if name.endswith('DATA_BROKEN') else 2 if re.search('_(NO_MS|EJECT_MS|NO_MEMSTICK)$', name) else 3 if re.search('_(MS_NOSPACE|MEMSTICK_FULL)$', name) else 4 if name.endswith('MS_PROTECTED') else 5 if name.endswith('NO_DATA') else 0
            self.assertEqual(self.ask(f'reason {code}'), str(reason), name)

    # ---- Wording

    def words(self, language):
        return self.ask(f'words {language}').split('\t')[:-1]

    def test_wording(self):
        english = self.words(ENGLISH)
        for language in LANGUAGES:
            words = self.words(language)
            self.assertEqual(self.ask(f'missing {language}'), '', language)
            self.assertEqual(len(words), len(english))
            self.assertEqual([i for i, word in enumerate(words) if not word], [19], 'only an unknown reason is empty')
            # Chinese has no wording of its own; the packaged fonts lack simplified Chinese.
            self.assertEqual(words == english, language in (ENGLISH, CHINESE_T, CHINESE_S), language)
            for text in words[6:19] + words[20:25]:
                for line in text.split('|'):
                    self.assertLessEqual(float(self.ask(f'width 13.6 {line}')), 256, line)
            for text in words[-2:]:
                self.assertLessEqual(float(self.ask(f'width 12.4 {text}')), 60 / 0.85, text)
        self.assertEqual(self.words(99), english)

    def test_dates(self):
        for order, half, text in ((0, 0, '2017/2/12  0:02'), (1, 0, '2/12/2017  0:02'), (2, 1, '12/2/2017  12:02 AM')):
            self.assertEqual(self.ask(f'date 2017 2 12 0 2 {order} {half}'), text)
        self.assertEqual(self.ask('date 2014 1 14 22 24 0 1'), '2014/1/14  10:24 PM')
        # The captures show no hour below ten; it is written like their months and days, without a zero.
        self.assertEqual(self.ask('date 2014 1 14 7 41 0 0'), '2014/1/14  7:41')
        self.assertEqual(self.ask('date 2014 1 14 19 5 0 1'), '2014/1/14  7:05 PM')
        self.assertEqual(self.ask('date 2014 1 14 12 0 0 1'), '2014/1/14  12:00 PM')

    def test_error_texts(self):
        self.assertEqual(self.ask(f'error 80110306 {ENGLISH}'), 'The data is damaged.|(80110306)')
        self.assertEqual(self.ask(f'error 80020001 {ENGLISH}'), 'Something went wrong.|(80020001)')
        self.assertNotEqual(self.ask(f'error 80110306 {JAPANESE}'), self.ask(f'error 80110306 {ENGLISH}'))

    # ---- The picture

    def fill(self, language=JAPANESE, cross=0):
        picture = self.work / 'icon.ppm'
        # Four flat quarters, 144x80.
        rows = [b''.join(bytes(color) * 72 for color in pair) for pair in (((200, 30, 30), (30, 200, 30)), ((30, 30, 200), (220, 220, 40)))]
        picture.write_bytes(b'P6\n144 80\n255\n' + rows[0] * 40 + rows[1] * 40)
        self.do('behind FFFFFFFF', 'fade 255', f'language {language}', f'cross {cross}', f'slots {picture.as_posix()} {picture.as_posix()} new', 'title Title', 'save-title Saved', 'detail One|Two', 'time 2014 1 14 22 24 0 1', 'size 416', 'why 0')

    def at(self, screen, selected=0, yes=1):
        self.do(f'at {screen} {selected} {yes}')

    @staticmethod
    def bright(pixel, x0, y0, x1, y1):
        return sum(min(pixel(x, y)) > 200 for y in range(y0, y1) for x in range(x0, x1))

    def test_list_layout(self):
        # Positions and levels from captures of the console's own dialog.
        self.fill()
        self.at(LOAD_LIST)
        _, pixel = self.draw('save-list')
        self.near(pixel(300, 60), (104, 104, 104), 2)
        self.near(pixel(300, 10), (124, 124, 124), 6)
        self.near(pixel(15, 10), (255, 255, 255), 2)
        for x, y, color in ((40, 110, (200, 30, 30)), (150, 110, (30, 200, 30)), (40, 160, (30, 30, 200)), (150, 160, (220, 220, 40))):
            self.near(pixel(x, y), color, 2)
        self.near(pixel(70, 200), (200, 30, 30), 2)
        self.near(pixel(400, 135), (255, 255, 255), 2)
        self.assertLess(sum(pixel(20, 136)), 280, 'the chosen entry has a dark halo')
        for box in ((180, 118, 300, 134), (180, 138, 400, 153), (175, 162, 300, 178), (175, 184, 300, 200)):
            self.assertGreater(self.bright(pixel, *box), 20, box)

    def test_text_sits_where_the_captures_have_it(self):
        # Left, top and bottom of the lit pixels in the captures of PPSSPP's issues 11711 (list) and
        # 9632 (question), measured in the windows given.
        self.fill(ENGLISH, cross=1)
        self.do('behind 80808080', 'title Trails in the Sky', 'save-title Trails in the Sky - Save Data', "detail Prologue ~A Father's Love, A New Beginning~|x|x|x|x|x")
        self.at(LOAD_LIST)
        _, listed = self.draw('save-list-measured')
        self.fill(JAPANESE)
        self.do('behind 80808080', 'save-title システムデータ', 'time 2017 2 12 12 2 1 0', 'size 224')
        self.at(SAVE_OVER, yes=0)
        _, asked = self.draw('save-question-measured')
        for name, pixel, window, wanted in (
                ('heading', listed, (26, 2, 110, 21), (32, 5, 15)), ('title', listed, (176, 116, 330, 134), (181, 120, 132)),
                ('date and size', listed, (176, 138, 400, 155), (181, 142, 150)), ('save title', listed, (172, 162, 400, 180), (176, 165, 176)),
                ('detail', listed, (172, 186, 410, 199), (176, 189, 198)), ('second line', listed, (172, 200, 260, 213), (176, 203, 212)),
                ('more', listed, (172, 243, 192, 252), (177, 248, 249)), ('cross', listed, (180, 252, 196, 270), (184, 256, 265)),
                ('enter', listed, (197, 252, 245, 270), (199, 256, 264)), ('circle', listed, (258, 252, 274, 270), (261, 255, 266)),
                ('back', listed, (275, 252, 315, 270), (277, 256, 264)), ('yes', asked, (280, 144, 322, 162), (287, 148, 158)),
                ('panel title', asked, (3, 199, 100, 216), (6, 202, 212)), ('panel date', asked, (3, 217, 150, 232), (6, 220, 228)),
                ('panel size', asked, (3, 234, 70, 250), (6, 237, 245))):
            x0, y0, x1, y1 = window
            lit = [(x, y) for y in range(y0, y1) for x in range(x0, x1) if sum(pixel(x, y)) > 3 * 190]
            self.assertTrue(lit, name)
            got = min(x for x, _ in lit), min(y for _, y in lit), max(y for _, y in lit)
            self.assertTrue(all(abs(a - b) <= 1 for a, b in zip(got, wanted)), f'{name}: {got} instead of {wanted}')

    def test_question_layout(self):
        self.fill()
        self.at(SAVE_OVER, yes=0)
        _, no = self.draw('save-question-no')
        self.near(no(230, 97), (240, 240, 240), 20)
        self.near(no(230, 174), (240, 240, 240), 20)
        self.assertGreater(self.bright(no, 230, 112, 440, 126), 60)
        self.at(SAVE_OVER, yes=1)
        _, yes = self.draw('save-question-yes')
        corner = lambda pixel, x: sum(pixel(x, 146))
        self.assertGreater(corner(no, 352), corner(yes, 352) + 90)
        self.assertGreater(corner(yes, 281), corner(no, 281) + 90)

    def test_prompts_follow_the_confirm_button(self):
        prompts = {}
        for cross in (0, 1):
            self.fill(cross=cross)
            for screen in (LOAD_LIST, LOADED):
                self.at(screen)
                pixels, pixel = self.draw(f'save-prompts-{cross}-{screen}')
                prompts[cross, screen] = [self.bright(pixel, x0, 252, x1, 270) for x0, x1 in ((180, 258), (258, 340))]
        for cross in (0, 1):
            self.assertTrue(all(n > 40 for n in prompts[cross, LOAD_LIST]))
        # Only going back is offered here: cross in Japan, circle elsewhere.
        self.assertTrue(prompts[0, LOADED][0] > 40 and prompts[0, LOADED][1] == 0)
        self.assertTrue(prompts[1, LOADED][1] > 40 and prompts[1, LOADED][0] == 0)
        self.at(LOADING)
        _, pixel = self.draw('save-prompts-none')
        self.assertEqual(self.bright(pixel, 180, 252, 340, 270), 0)

    def test_every_screen_draws(self):
        for language in LANGUAGES:
            self.fill(language)
            seen = {}
            for screen in SCREENS[1:]:
                self.at(screen)
                pixels, _ = self.draw(f'save-{language}-{screen}')
                digest = hashlib.sha256(pixels).hexdigest()
                self.assertNotIn(digest, seen, (language, screen))
                seen[digest] = screen
                self.assertEqual(pixels, self.draw(f'save-{language}-{screen}')[0], 'the same state gives the same picture')
        self.fill(ENGLISH)
        self.at(LOADING)
        self.assertNotEqual(self.draw('save-busy-0', frame=0)[0], self.draw('save-busy-1', frame=5)[0], 'the mark turns')
        self.at(LOAD_FAILED)
        plain = self.draw('save-why-0')[0]
        self.do('why 1')
        self.assertNotEqual(plain, self.draw('save-why-1')[0])

    def test_entries_without_a_picture(self):
        self.fill(ENGLISH)
        self.do('slots empty broken new')
        pictures = set()
        for selected in range(3):
            self.at(SAVE_LIST, selected)
            pictures.add(self.draw(f'save-entry-{selected}')[0])
        self.assertEqual(len(pictures), 3)
        # A flat box up to its edges, with a sign in the middle: no frame, shade or other picture.
        for slot in ('new', 'broken'):
            self.do(f'slots {slot}')
            self.at(SAVE_LIST)
            _, pixel = self.draw(f'save-box-{slot}')
            self.assertEqual({pixel(x, y) for x in range(26, 170) for y in range(96, 176) if not (80 <= x < 116 and 118 <= y < 154)}, {(54, 54, 54)}, slot)
            self.assertGreater(self.bright(pixel, 80, 118, 116, 154), 100, slot)
        # No entry at all, and one outside the list, still draw the rest of the screen.
        self.do('slots')
        for selected in (-1, 0, 5):
            for screen in SCREENS[1:]:
                self.at(screen, selected)
                self.draw('save-entry-missing')

    def test_long_texts_stay_inside(self):
        self.fill()
        self.at(LOAD_LIST)
        base = self.draw('save-short')[0]
        self.do('title ' + 'とても長いタイトル' * 12, 'save-title ' + 'W' * 120, 'detail ' + '|'.join(['長い説明の文章がここに入ります。' * 6] * 6))
        pixels, pixel = self.draw('save-long')
        self.assertNotEqual(base, pixels)
        self.assertEqual(self.bright(pixel, 174, 256, 180, 270) + self.bright(pixel, 345, 256, 480, 270), 0, 'the detail stops above the prompts')
        self.assertEqual(self.bright(pixel, 476, 160, 480, 260), 0)
        self.do('slots' + ' new' * 200)
        self.at(SAVE_LIST, 100)
        self.draw('save-many')

    def test_fade(self):
        self.fill()
        self.do('fade 0')
        for screen in SCREENS[1:]:
            self.at(screen)
            self.assertEqual(set(self.draw('save-faded')[0]), {255}, 'nothing shows at the start of the fade')
        self.do('message Text', 'ask 1 1 1 1 1 0')
        self.assertEqual(set(self.draw('message-faded', command='draw-message')[0]), {255})

    def test_other_memory_stays_out_of_the_picture(self):
        self.addCleanup(self.do, 'after 1')
        self.fill()
        self.do('message 途中でやめますか？|gjpqW', 'ask 1 0 0 1 1 0')
        for scale in (1, 2, 3, 4):
            for screen, command in ((LOAD_LIST, 'draw'), (SAVE_OVER, 'draw'), (LOADING, 'draw'), (NONE, 'draw-message')):
                self.at(screen)
                pictures = set()
                for value in (0, 1):
                    self.do(f'after {value}')
                    pictures.add(self.draw('save-memory', scale, command=command)[0])
                self.assertEqual(len(pictures), 1, (screen, scale))

    # ---- Network, sign-in, web page, data install

    def whole(self):
        """The donor's dialogs, and the same files after every runtime patch, for a game and for the menu."""
        if not hasattr(Dialog, 'trees'):
            from native_source import check_patch_orders
            Dialog.trees = check_patch_orders(runtime_source(), HERE / 'runtime/patches', self.work / 'orders')
        return Dialog.trees

    def test_the_four_dialogs_do_what_the_donors_do(self):
        picture = re.compile(r'view[.;]|View view|DrawSystem\(|Screen::|PPGe|(?:Start|End)Draw\(|DisplayMessage2\(|DisplayButtons\(|Draw(?:Banner|Indicator|Logo)\(|GetI18NCategory|textStyle|buttonStyle|WRAP_WIDTH|BtnImage|FONT_SCALE'
                             r'|std::string (?:message|channel)\(?|channel = "Automatic"|channel = std::to_string|iWlanAdhocChannel|const int confirmBtn|^float bar|^fadeValue = 255;|^#include|^//|^/\*')
        kept = lambda text: [line for line in (line.strip() for line in text.replace('\r\n', '\n').split('\n')) if line and not picture.search(line)]
        for order, tree in self.whole().items():
            for name in ('Netconf', 'NpSignin', 'HtmlViewer', 'GamedataInstall'):
                path = f'Core/Dialog/PSP{name}Dialog.cpp'
                donor, ours = (runtime_source() / path).read_bytes().decode('utf-8').replace('\r\n', '\n'), tree[path].decode('utf-8')
                for drawing in ('DrawBanner', 'DrawIndicator', 'DrawLogo'):
                    if f'void PSP{name}Dialog::{drawing}(' in donor:
                        donor = donor.replace(function(donor, f'void PSP{name}Dialog::{drawing}('), '')
                donor, ours = kept(donor), kept(ours)
                if name == 'HtmlViewer':
                    # The words there are chosen by the one condition the picture now takes.
                    at = donor.index('if (hasUrl) {')
                    self.assertEqual(donor[at:at + 5], ['if (hasUrl) {', '} else {', '}', 'if (canOpen) {', '}'])
                    del donor[at:at + 5]
                elif name == 'Netconf':
                    at = donor.index('if (state == PSP_NET_APCTL_STATE_GOT_IP || state == PSP_NET_APCTL_STATE_GETTING_IP) {')
                    self.assertEqual(donor[at + 1:at + 3], ['} else {', '}'])
                    del donor[at:at + 3]
                    donor.remove('if (request.netAction == NETCONF_JOIN_ADHOC)')
                self.assertEqual(donor, ours, (order, name))

    def test_no_dialog_uses_the_donors_atlas(self):
        for order, tree in self.whole().items():
            for path in sorted((runtime_source() / 'Core/Dialog').glob('*.cpp')):
                text = tree.get(f'Core/Dialog/{path.name}', path.read_bytes()).decode('utf-8')
                self.assertNotRegex(text, r'PPGe(?:DrawText|DrawTextWrapped|MeasureText|Draw4Patch)\b|ImageID\(', path.name)
            self.assertNotRegex(tree['CMakeLists.txt'].decode('utf-8'), 'assets/[a-z]*_atlas')
            self.assertNotIn(b'LoadZIM(', tree['Core/Util/PPGeDraw.cpp'], order)

    def test_a_japanese_session_writes_the_year_first(self):
        for tree in self.whole().values():
            text = tree['headless/Headless.cpp'].decode('utf-8')
            unset, read, chosen = (text.index(part) for part in ('g_Config.iDateFormat = -1;', 'g_Config.LoadAppendedConfig(false)', 'g_Config.iLanguage == PSP_SYSTEMPARAM_LANGUAGE_JAPANESE ? PSP_SYSTEMPARAM_DATE_FORMAT_YYYYMMDD : PSP_SYSTEMPARAM_DATE_FORMAT_DDMMYYYY;'))
            self.assertLess(unset, read)
            self.assertLess(read, chosen)

    WLAN_OFF, JOINING, ADDRESSING, ADHOC, FAILED, SIGNING_IN, WAITING, PAGE, NO_PAGE, INSTALLING = range(10)

    def system(self, screen, channel=0, leave=0, opens=0, percent=0, first=0, code=0, name='system', frame=0):
        self.do(f'system {screen} {channel} {leave} {opens} {percent} {first} {code:x}')
        return self.draw(name, command='draw-system', frame=frame)

    def test_system_wording(self):
        english = self.ask(f'system-words {ENGLISH}').split('\t')
        for language in LANGUAGES:
            words = self.ask(f'system-words {language}').split('\t')
            self.assertEqual(len(words), len(english))
            self.assertTrue(all(words[:-1]))
            self.assertEqual(words == english, language in (ENGLISH, CHINESE_T, CHINESE_S), language)
            self.assertEqual([word.count('|') for word in words], [word.count('|') for word in english], language)
            self.assertEqual(self.ask(f'missing {language}'), '', language)

    def test_system_screens(self):
        self.do('behind FFFFFFFF', 'fade 255', 'cross 0', 'connection PSPLLR', 'ssid Home network', 'page https://example.com/')
        for language in LANGUAGES:
            self.do(f'language {language}')
            seen = {self.system(screen, code=0x80410B80, name=f'system-{screen}-{language}')[0] for screen in range(10)}
            self.assertEqual(len(seen), 10, language)
        self.do('language 1')
        # What can be pressed, by what is there to see at the bottom.
        bottom = lambda pixels, left, right: {pixels[(y * 480 + x) * 3:(y * 480 + x) * 3 + 3] for y in range(250, 270) for x in range(left, right)}
        empty = lambda pixels, left, right: len(bottom(pixels, left, right)) == 1
        self.assertTrue(empty(self.system(self.ADHOC)[0], 0, 480))
        self.do('cross 1')
        for screen, leave in ((self.WLAN_OFF, 0), (self.JOINING, 0), (self.ADDRESSING, 0), (self.ADHOC, 1), (self.FAILED, 0), (self.SIGNING_IN, 0), (self.WAITING, 0)):
            pixels = self.system(screen, leave=leave)[0]
            self.assertTrue(empty(pixels, 0, 255) and not empty(pixels, 255, 480), screen)
        self.do('cross 0')
        for screen in (self.WLAN_OFF, self.JOINING, self.FAILED):
            pixels = self.system(screen)[0]
            self.assertTrue(empty(pixels, 330, 480) and not empty(pixels, 170, 255), screen)
        for cross in (0, 1):  # a page has the same buttons in every title
            self.do(f'cross {cross}')
            pixels = self.system(self.PAGE, opens=1)[0]
            self.assertFalse(empty(pixels, 170, 320) or empty(pixels, 322, 480))
            for screen in (self.PAGE, self.NO_PAGE):
                pixels = self.system(screen)[0]
                self.assertTrue(empty(pixels, 0, 320) and not empty(pixels, 322, 480))

    def test_system_details(self):
        self.do('behind FF000000', 'fade 255', 'cross 0', 'language 1', 'connection A', 'ssid B')
        first = self.system(self.JOINING)[0]
        self.assertNotEqual(first, self.system(self.JOINING, frame=5)[0])  # the mark turns
        self.do('ssid C')
        self.assertNotEqual(first, self.system(self.JOINING)[0])
        self.assertNotEqual(self.system(self.ADHOC)[0], self.system(self.ADHOC, channel=6)[0])
        self.assertNotEqual(self.system(self.FAILED, code=1)[0], self.system(self.FAILED, code=2)[0])
        _, pixel = self.system(self.INSTALLING, percent=50)
        self.near(pixel(100, 136), (224, 224, 224), 2)
        self.near(pixel(400, 136), (112, 112, 112), 2)
        # An address of any length can be read to its end.
        self.do('page https://example.com/')
        self.assertEqual((self.system(self.PAGE), self.ask('system-scroll'))[1], '0')
        self.do('page https://example.com/' + 'way/' * 150)
        self.system(self.PAGE, opens=1, name='system-long')
        last = int(self.ask('system-scroll'))
        self.assertGreater(last, 2)
        self.assertEqual(len({self.system(self.PAGE, opens=1, first=first, name=f'system-long-{first}')[0] for first in range(last + 1)}), last + 1)
        self.do('connection ' + 'W' * 63, 'ssid ' + 'W' * 32)
        pixels = self.system(self.JOINING, name='system-wide')[0]
        self.assertEqual({pixels[(y * 480 + x) * 3:(y * 480 + x) * 3 + 3] for y in range(30, 240) for x in (*range(0, 38), *range(442, 480))}, {pixels[(240 * 480) * 3:(240 * 480) * 3 + 3]})
        self.do('fade 0')
        self.assertEqual(set(self.system(self.JOINING)[0]), {0})

    def test_message(self):
        self.do('behind FFFFFFFF', 'fade 255', 'cross 0', f'language {ENGLISH}', 'names ')
        self.do('message Do you want to stop here?', 'ask 1 0 1 1 1 0')
        yes, pixel = self.draw('message-yes', command='draw-message')
        # What the donor's authors measured on a console for a white screen.
        self.near(pixel(20, 60), (168, 173, 189), 30)
        self.do('ask 1 0 0 1 1 0')
        no = self.draw('message-no', command='draw-message')[0]
        self.do('ask 0 1 1 1 1 0')
        ok = self.draw('message-ok', command='draw-message')[0]
        self.do('ask 0 0 1 0 1 0')
        plain, pixel = self.draw('message-plain', command='draw-message')
        self.assertEqual(self.bright(pixel, 258, 252, 340, 270), 0, 'nothing to decide')
        self.do('names Go on|Stop', 'ask 1 0 1 1 1 0')
        named = self.draw('message-named', command='draw-message')[0]
        self.do('names ')
        self.assertEqual(len({yes, no, ok, plain, named}), 5)
        self.assertEqual(self.ask('scroll'), '0')
        self.do('message ' + '|'.join(f'Line {i}' for i in range(20)))
        self.assertEqual(self.ask('scroll'), '12')
        seen = set()
        for first in (0, 6, 12, 40):
            self.do(f'ask 0 0 1 0 1 {first}')
            seen.add(self.draw(f'message-long-{first}', command='draw-message')[0])
        self.assertEqual(len(seen), 3, 'it stops at the end')


if __name__ == '__main__':
    unittest.main()
