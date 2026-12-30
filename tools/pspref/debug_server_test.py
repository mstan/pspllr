# SPDX-License-Identifier: GPL-3.0-only
"""Plays the panel's protocol and TCP.md against the shipped debug server, without the emulator.

RECOMP_QA_PANEL names a recomp-qa-panel checkout to run its own client too. PSPLLR_DEBUG_SERVER_ROOT
replaces the folder that holds headless/, to try a changed copy of the sources."""
from pathlib import Path
import hashlib
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import unittest
import zlib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
RUNTIME = Path(os.environ.get('PSPLLR_DEBUG_SERVER_ROOT') or HERE / 'runtime')
DIAGNOSTICS = ROOT / 'external/recomp-diagnostics-core'
MODS = ROOT / 'external/recomp-mod-core'
PATCH = HERE / 'runtime/patches/0012-review-listener.patch'
# Headers whose contents the contract stands in for.
STAND_INS = ('Core/PspllrWideScene.h', 'Core/HLE/sceDisplay.h', 'Core/HW/Display.h', 'Core/MIPS/MIPS.h', 'Core/MemMap.h', 'GPU/GPU.h')
GAMEPLAY = {'kind': 'gameplay', 'mode': 'default'}


def review_turn():
    """The lines the runtime patch adds to the main loop."""
    added = [line[1:] for line in PATCH.read_text(encoding='utf-8').splitlines() if line.startswith('+')]
    first = next(i for i, line in enumerate(added) if 'const auto reviewed' in line)
    return '\n'.join(added[first:added.index('#endif', first)]) + '\n'


def read_png(path):
    data = Path(path).read_bytes()
    assert data[:8] == b'\x89PNG\r\n\x1a\n'
    at, body, size = 8, b'', None
    while at < len(data):
        length, kind = struct.unpack('>I4s', data[at:at + 8])
        chunk = data[at + 8:at + 8 + length]
        assert struct.unpack('>I', data[at + 8 + length:at + 12 + length])[0] == zlib.crc32(kind + chunk)
        if kind == b'IHDR': size = struct.unpack('>II', chunk[:8])
        if kind == b'IDAT': body += chunk
        at += 12 + length
    return size, zlib.decompress(body)


class Game:
    """One process with the server in it, and one connection."""

    def __init__(self, test, name, case=None, listen=True, **settings):
        self.test, self.folder = test, test.work / name
        self.folder.mkdir()
        self.endpoint = self.folder / 'endpoint.json'
        environment = {key: value for key, value in os.environ.items() if not key.startswith(('RECOMP_REVIEW_', 'CONTRACT_'))}
        environment.update(dict(CONTRACT_BUILD='build-1', CONTRACT_PLANS='plans-1'), **settings)
        environment['PATH'] = str(Path(test.compiler).parent) + os.pathsep + environment['PATH']
        if listen: environment.update(RECOMP_REVIEW_ENDPOINT_FILE=str(self.endpoint), RECOMP_REVIEW_SESSION=name)
        if case is not None: environment['RECOMP_REVIEW_CASE'] = json.dumps(case)
        self.process = subprocess.Popen([str(test.program)], env=environment, stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding='utf-8')
        test.addCleanup(self.stop)
        self.number, self.stream, self.known = 0, None, None

    def stop(self):
        if self.stream: self.stream.close()
        self.process.kill()
        self.process.communicate()

    def discover(self):
        try: return json.loads(self.endpoint.read_text())
        except OSError: return None  # Not there yet, or still held by a scanner.

    def connect(self):
        if not self.known: self.known = self.test.until(self.discover)
        connection = socket.create_connection(('127.0.0.1', self.known['port']), timeout=2)  # The panel's own limit.
        stream = connection.makefile('rwb')
        connection.close()
        return stream

    def line(self, text, stream=None):
        if stream is None:
            if not self.stream: self.stream = self.connect()
            stream = self.stream
        stream.write(text if isinstance(text, bytes) else text.encode() + b'\n')
        stream.flush()
        return json.loads(stream.readline())

    def panel(self, command, **arguments):
        self.number += 1
        reply = self.line(json.dumps(dict(id=self.number, cmd=command, args=arguments)))
        self.test.assertEqual(reply['id'], self.number)
        return reply

    def tool(self, command, **arguments):
        self.number += 1
        reply = self.line(json.dumps(dict(id=self.number, cmd=command, **arguments)))
        self.test.assertEqual(reply['id'], self.number)
        return reply

    def good(self, reply):
        self.test.assertTrue(reply['ok'], reply)
        return reply

    def prepare(self, **arguments):
        return self.panel('prepare', case='scene', mode='default', args=arguments)

    def wait(self, **expected):
        def reached():
            status = self.good(self.panel('status'))
            return status if all(status[key] == value for key, value in expected.items()) else None
        return self.test.until(reached)

    def saved(self):
        return self.test.until(lambda: (lambda data: data if data['state'] in ('done', 'failed') else None)(self.good(self.tool('state_status'))['data']))

    def rows(self):
        """frame -> (cycle, registers) of everything the ring still holds."""
        status = self.good(self.tool('frame_ring'))['data']
        self.test.assertEqual(status['dropped'], 0)
        rows, at = {}, status['first']
        while at < status['next']:
            data = self.good(self.tool('frame_ring', sequence_start=at, sequence_end=status['next'], limit=1000))['data']
            for sequence, cycle, frame, _, cpu in data['rows']:
                self.test.assertEqual(sequence, at)
                rows[frame], at = (cycle, cpu), at + 1
        return rows

    def close(self):
        self.good(self.panel('quit'))
        return self.end()

    def end(self, code=0):
        output, self.errors = self.process.communicate(timeout=10)
        self.test.assertEqual(self.process.returncode, code, self.errors)
        return json.loads(output) if output.strip() else None


class DebugServerTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if os.name != 'nt': raise unittest.SkipTest('The contract program uses the Windows host paths')
        cls.compiler = os.environ.get('PSPLLR_OSK_CXX') or shutil.which('g++') or 'C:/msys64/mingw64/bin/g++.exe'
        temporary = tempfile.TemporaryDirectory(prefix='pspllr-debug-server-', ignore_cleanup_errors=True)
        cls.addClassCleanup(temporary.cleanup)
        cls.build = Path(temporary.name)
        for name in STAND_INS:
            (cls.build / name).parent.mkdir(parents=True, exist_ok=True)
            (cls.build / name).write_text('#pragma once\n')
        (cls.build / 'review_turn.inc').write_text(review_turn())
        environment = dict(os.environ, PATH=str(Path(cls.compiler).parent) + os.pathsep + os.environ['PATH'])
        include = [f'-I{folder}' for folder in (cls.build, RUNTIME, HERE / 'runtime', DIAGNOSTICS / 'include', MODS / 'include', MODS / 'src',
                                                ROOT / 'external/recomp-presentation-core/include')]
        def compile(*arguments): return subprocess.run([str(cls.compiler), *map(str, arguments)], env=environment, capture_output=True, text=True)
        objects = []
        for source, options in ((DIAGNOSTICS / 'src/diagnostics_server.c', ['-xc']), (MODS / 'src/rmod_sha256.c', ['-xc']),
                                (RUNTIME / 'headless/PspllrDebugServer.cpp', ['-std=c++17', '-Wall', '-Wextra', '-DPSPLLR_REVIEW=1']),
                                (ROOT / 'tests/pspref/debug_server_contract.cpp', ['-std=c++17', '-Wall', '-Wextra', '-Wno-unused-function', '-DPSPLLR_REVIEW=1'])):
            objects.append(cls.build / (source.stem + '.o'))
            done = compile(*options, '-O1', *include, '-c', source, '-o', objects[-1])
            own = [line for line in done.stderr.splitlines() if 'warning:' in line and 'headless' in line.replace('\\', '/').split(':', 2)[1]]
            if done.returncode or own: raise AssertionError(done.stderr)
        cls.program = cls.build / 'contract.exe'
        done = compile(*objects, '-o', cls.program, '-lws2_32')
        if done.returncode: raise AssertionError(done.stderr)
        cls.refused = compile('-std=c++17', *include, '-fsyntax-only', RUNTIME / 'headless/PspllrDebugServer.cpp')

    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix='pspllr-debug-session-', ignore_cleanup_errors=True)
        self.addCleanup(temporary.cleanup)
        self.work = Path(temporary.name)

    def until(self, probe, seconds=10):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            value = probe()
            if value: return value
            time.sleep(.005)
        self.fail('nothing happened in time')

    def make_state(self, name='door', frame=120, scene=None, **settings):
        """A state written at a frame of an uninterrupted run, and that run's frames."""
        path = self.work / f'{name}.state'
        game = Game(self, f'make-{name}', **settings)
        self.assertEqual(game.good(game.tool('save_state', path=str(path), scene=scene or name, at_frame=frame))['data']['state'], 'scheduled')
        self.assertEqual(game.saved()['state'], 'done')
        self.until(lambda: game.good(game.panel('status'))['frame'] > frame + 200)
        rows = game.rows()
        game.close()
        return path, rows

    # ---- Without a panel

    def test_nothing_listens_and_nothing_changes_without_a_review_session(self):
        plain = Game(self, 'plain', listen=False, CONTRACT_FRAMES='400', CONTRACT_PRESS='1')
        expected = plain.end()
        self.assertFalse(plain.endpoint.exists())
        self.assertEqual(plain.errors, '')
        idle = Game(self, 'idle', CONTRACT_FRAMES='400', CONTRACT_PRESS='1')
        self.assertEqual(idle.end(), expected)
        # Neither does watching, capturing or a pause.
        watched = Game(self, 'watched', CONTRACT_FRAMES='400')
        watched.good(watched.panel('pause'))
        for i in range(3): watched.good(watched.panel('capture', path=str(self.work / f'{i}.png')))
        watched.good(watched.panel('resume'))
        for _ in range(20): watched.good(watched.tool('screenshot', path=str(self.work / 'running.png')))
        self.assertEqual(watched.end(), Game(self, 'plain-2', listen=False, CONTRACT_FRAMES='400').end())

    def test_a_player_build_cannot_compile_the_server(self):
        self.assertNotEqual(self.refused.returncode, 0)
        self.assertIn('developer builds only', self.refused.stderr)

    def test_a_developer_build_is_never_packaged(self):
        from native_package import package
        output, build = self.work / 'app', self.work / 'build'
        output.mkdir(); build.mkdir()
        for purpose, option in (('developer', 'ON'), ('player', 'ON'), ('developer', 'OFF'), (None, 'OFF')):
            (output / 'build.json').write_text(json.dumps(dict(profile='release', preset='native', purpose=purpose)))
            (build / 'CMakeCache.txt').write_text(f'CMAKE_BUILD_TYPE:STRING=Release\nPSPLLR_REVIEW:BOOL={option}\n')
            with self.assertRaisesRegex(ValueError, 'debug server'):
                package(self.work / 'x.zip', output, build, ROOT, None, self.work)

    def test_a_session_that_cannot_listen_fails(self):
        game = Game(self, 'broken-case', case=[1])
        game.end(1)
        self.assertIn('review case', game.errors)
        self.assertFalse(game.endpoint.exists())

    # ---- The panel

    def test_fresh_start(self):
        game = Game(self, 'fresh', case=dict(GAMEPLAY, case='scene', args={}), CONTRACT_PRESS='1')
        hello = game.good(game.panel('hello'))
        self.assertEqual((hello['protocol'], hello['engine'], hello['pid'], hello['session']), (1, 'pspllr', game.process.pid, 'fresh'))
        self.assertEqual(game.known, dict(protocol=1, pid=game.process.pid, port=game.known['port'], session='fresh', engine='pspllr'))
        self.assertEqual(hello['capabilities'], dict(run_control=True, capture=True, prepare='in_process', restart='relaunch_owner_play', capture_views=['presented']))
        self.assertEqual({key: hello['build'][key] for key in ('build', 'target', 'input')}, dict(build='build-1', target='contract-title', input='0123'))
        starting = game.good(game.panel('status'))
        self.assertEqual({key: starting[key] for key in ('phase', 'scene', 'paused', 'frame')}, dict(phase='starting', scene='none', paused=True, frame=0))
        game.good(game.prepare())
        ready = game.good(game.panel('status'))
        self.assertEqual((ready['phase'], ready['scene'], ready['paused'], ready['frame']), ('ready', 'cold_start', True, 0))
        game.good(game.panel('resume'))
        running = game.wait(phase='running')
        self.assertEqual((running['input'], running['paused']), ('live', False))
        self.until(lambda: game.good(game.panel('status'))['frame'] > 60)
        refused = game.prepare()
        self.assertIn('needs a restart', refused['error'])
        result = game.close()
        self.assertEqual((result['pad'], result['host_frame']), (0, 1))

    def test_pause_holds_the_guest_and_resume_goes_on(self):
        game = Game(self, 'pause', CONTRACT_PRESS='1')
        self.until(lambda: game.good(game.panel('status'))['frame'] > 30)
        self.assertEqual(game.good(game.panel('status'))['input'], 'scripted')
        game.good(game.panel('pause'))
        held = game.good(game.panel('status'))
        time.sleep(.1)
        self.assertEqual(game.good(game.panel('status')), dict(held, id=game.number))
        self.assertEqual((held['phase'], held['paused']), ('paused', True))
        picture = self.work / 'Bild \u00e4.png'
        reply = game.good(game.panel('capture', path=str(picture), view='presented'))
        self.assertEqual((reply['path'], reply['captures']), (str(picture), {'presented': str(picture)}))
        size, body = read_png(picture)
        frame, shown = held['frame'], held['frame'] & ~1  # The title shows a new picture every second frame.
        self.assertEqual(size, (8, 4))
        self.assertEqual(body, (b'\0' + bytes((shown >> 16 & 255, shown >> 8 & 255, shown & 255)) * 8) * 4)
        for wrong in (dict(path='picture.png'), dict(path=str(self.work / 'x.bmp')), dict(path=str(self.work / 'none/x.png')), dict(path=str(picture), view='game')):
            self.assertFalse(game.panel('capture', **wrong)['ok'])
        game.good(game.panel('resume'))
        self.assertEqual(game.good(game.panel('status'))['input'], 'live')
        self.until(lambda: game.good(game.panel('status'))['frame'] > frame + 10)
        self.assertEqual(game.close()['pad'], 0)

    def test_a_disconnect_changes_nothing(self):
        game = Game(self, 'disconnect')
        first = game.connect()
        self.assertTrue(game.line('{"id":1,"cmd":"pause","args":{}}', first)['ok'])
        first.close()
        self.assertTrue(game.good(game.panel('status'))['paused'])
        second = game.connect()  # A tool beside the panel.
        self.assertTrue(game.line('{"id":1,"cmd":"ping"}', second)['ok'])
        game.good(game.panel('resume'))
        game.stream.close(); game.stream = None
        second.close()
        self.assertFalse(game.wait(phase='running')['paused'])
        game.close()

    def test_a_prepared_scene_continues_like_the_uninterrupted_run(self):
        path, rows = self.make_state()
        identity = json.loads(Path(str(path) + '.json').read_text())
        self.assertEqual((identity['schema'], identity['build'], identity['input'], identity['scene'], identity['bytes'], identity['sha256']),
            ('pspllr.prepared-state.v1', 'build-1', '0123', 'door', path.stat().st_size, hashlib.sha256(path.read_bytes()).hexdigest()))
        self.assertIn('plans-1', identity['selection'])
        case = dict(GAMEPLAY, case='scene', args={'state': str(path)})
        game = Game(self, 'restored', case=case)
        self.assertEqual(game.good(game.panel('hello'))['capabilities']['restart'], 'reprepare')
        for turn in range(2):  # On open, and again as the panel's Restart.
            game.good(game.prepare(state=str(path), scene='door'))
            pending = game.good(game.panel('status'))
            self.assertTrue(pending['scene'] == 'pending' or pending['phase'] == 'ready', pending)
            ready = game.wait(phase='ready')
            self.assertEqual((ready['scene'], ready['paused']), ('restored', True))
            self.assertTrue(identity['frame'] <= ready['frame'] < identity['frame'] + 60)
            game.good(game.panel('resume'))
            self.until(lambda: game.good(game.panel('status'))['frame'] > identity['frame'] + 100)
        again = game.rows()
        shared = [frame for frame in again if frame in rows]
        self.assertGreater(len(shared), 100)
        self.assertEqual({frame: again[frame] for frame in shared}, {frame: rows[frame] for frame in shared})
        self.assertEqual(rows[identity['frame']][0], identity['cycle'])
        game.close()

    def picture(self, game):
        path = self.work / 'held.png'
        game.good(game.panel('capture', path=str(path)))
        return int.from_bytes(read_png(path)[1][1:4], 'big')

    def test_a_scene_is_restored_only_when_its_own_picture_shows(self):
        path, _ = self.make_state()
        frame = json.loads(Path(str(path) + '.json').read_text())['frame']
        case = dict(GAMEPLAY, case='scene', args={'state': str(path)})
        for memory in ('', '1'):
            for old in range(6):
                with self.subTest(memory=memory, old=old):
                    game = Game(self, f'old-{memory}-{old}', case=case, CONTRACT_OLD=str(old), CONTRACT_MEMORY=memory)
                    for turn in range(2):
                        game.good(game.prepare(state=str(path)))
                        while True:
                            status = game.good(game.panel('status'))
                            if status['phase'] != 'preparing': break
                            self.assertEqual(status['scene'], 'pending')
                        self.assertEqual((status['phase'], status['scene'], status['paused']), ('ready', 'restored', True))
                        shown = self.picture(game)
                        self.assertTrue(frame + 2 * old < shown <= status['frame'], (hex(shown), status))  # Neither old nor half drawn.
                        self.assertEqual(shown, status['frame'] & ~1)
                        self.assertEqual(game.good(game.tool('state_status'))['data']['state'], 'done')
                    game.close()

    def test_a_scene_that_never_draws_itself_is_not_restored(self):
        path, _ = self.make_state()
        frame = json.loads(Path(str(path) + '.json').read_text())['frame']
        for memory in ('', '1'):
            game = Game(self, 'dead' + memory, case=dict(GAMEPLAY, case='scene', args={'state': str(path)}), CONTRACT_OLD='100', CONTRACT_MEMORY=memory)
            game.good(game.prepare(state=str(path)))
            seen = []
            while not seen or seen[-1]['phase'] == 'preparing': seen.append(game.good(game.panel('status')))
            self.assertNotIn('restored', {status['scene'] for status in seen})
            self.assertEqual((seen[-1]['phase'], seen[-1]['scene'], seen[-1]['paused'], seen[-1]['frame']), ('paused', 'failed', True, frame + 60))
            self.assertEqual(game.good(game.tool('state_status'))['data']['message'], 'no fresh picture within 60 vblanks')
            self.assertEqual(game.good(game.tool('state_status'))['data']['state'], 'failed')
            game.good(game.panel('resume'))  # The title itself is whole.
            game.wait(phase='running')
            game.close()
            self.assertIn('no fresh picture', game.errors)

    def test_the_state_of_the_current_selection_is_taken(self):
        first, _ = self.make_state('first', scene='door')
        second, _ = self.make_state('second', frame=140, scene='door', CONTRACT_PLANS='')
        both = [str(first), str(second)]
        for name, settings, frame in (('first', {}, 120), ('second', dict(CONTRACT_PLANS=''), 140)):
            for order in (both, both[::-1]):
                game = Game(self, f'take-{name}-{order is both}', case=dict(GAMEPLAY, case='scene', args={'states': order}), **settings)
                game.good(game.prepare(states=order, scene='door'))
                game.wait(phase='ready')
                loaded = game.good(game.tool('state_status'))['data']
                self.assertEqual(Path(loaded['path']), first if name == 'first' else second)
                self.assertGreaterEqual(game.good(game.panel('status'))['frame'], frame)
                game.close()
        game = Game(self, 'take-none', case=dict(GAMEPLAY, case='scene', args={'states': both}), CONTRACT_PLANS='third')
        for message, arguments in (('another selection', dict(states=both)), ('not both', dict(states=both, state=both[0])), ('a list of 1 to 16', dict(states=[])),
                                   ('a list of 1 to 16', dict(states=both[0])), ('absolute paths', dict(states=[both[0], 'door.state'])), ('expected a string', dict(states=[7]))):
            self.assertIn(message, game.prepare(**arguments)['error'])
        game.close()

    def test_a_state_of_something_else_is_refused_before_loading(self):
        path, _ = self.make_state()
        sidecar = Path(str(path) + '.json')
        good = json.loads(sidecar.read_text())
        case = dict(GAMEPLAY, case='scene', args={'state': str(path)})
        for name, settings, message in (('build', dict(CONTRACT_BUILD='build-2'), 'another build'), ('plans', dict(CONTRACT_PLANS=''), 'another selection')):
            game = Game(self, 'other-' + name, case=case, **settings)
            self.assertIn(message, game.prepare(state=str(path))['error'])
            game.good(game.panel('pause'))  # What the panel does next.
            status = game.good(game.panel('status'))
            self.assertEqual((status['phase'], status['frame']), ('paused', 0))
            game.close()
        game = Game(self, 'refusals', case=case)
        def refused(message, **arguments): self.assertIn(message, game.prepare(**arguments)['error'])
        refused('unknown prepare setting: slot', state=str(path), slot=2)
        refused('absolute', state='door.state')
        refused('expected a string', state=7)
        refused('holds the scene "door"', state=str(path), scene='boss')
        refused('needs prepare.state', scene='door')
        refused('no identity file', state=str(self.work / 'none.state'))
        for change, message in ((dict(input='4567'), 'another input'), (dict(schema='v0'), 'another schema'), (dict(sha256='0' * 64), 'not the file'), (dict(frame=None), 'incomplete')):
            sidecar.write_text(json.dumps(dict(good, **change)))
            refused(message, state=str(path))
        sidecar.write_text('{')
        refused('invalid', state=str(path))
        sidecar.write_text(json.dumps(good))
        path.write_bytes(path.read_bytes()[:-1] + b'x')
        refused('not the file', state=str(path))
        self.assertEqual(game.good(game.panel('status'))['frame'], 0)
        game.close()

    def test_a_failed_load_stays_paused_until_a_good_one(self):
        path, _ = self.make_state()
        damaged = self.work / 'damaged.state'
        damaged.write_bytes(b'short')
        identity = json.loads(Path(str(path) + '.json').read_text())
        Path(str(damaged) + '.json').write_text(json.dumps(dict(identity, sha256=hashlib.sha256(b'short').hexdigest())))
        game = Game(self, 'damaged', case=dict(GAMEPLAY, case='scene', args={'state': str(damaged)}))
        game.good(game.prepare(state=str(damaged)))
        self.assertFalse(game.panel('resume')['ok'] and game.good(game.panel('status'))['scene'] != 'failed')
        failed = game.wait(scene='failed')
        self.assertEqual((failed['phase'], failed['paused']), ('paused', True))
        self.assertEqual(game.good(game.tool('state_status'))['data']['message'], 'the state is damaged')
        self.assertIn('restart', game.panel('resume')['error'])
        self.assertEqual(game.tool('save_state', path=str(self.work / 'x.state'), scene='x')['error']['code'], 'unavailable')
        game.good(game.prepare(state=str(path)))
        game.wait(phase='ready', scene='restored')
        game.good(game.panel('resume'))
        game.close()

    # ---- TCP.md

    def test_one_server_speaks_both_documents(self):
        game = Game(self, 'both')
        self.assertEqual(game.good(game.tool('ping'))['data'], dict(server='pspllr', version=1))
        commands = game.good(game.tool('capabilities'))['data']['commands']
        self.assertEqual(commands, sorted(['hello', 'status', 'prepare', 'pause', 'resume', 'capture', 'quit', 'ping', 'capabilities',
                                           'runtime_identity', 'screenshot', 'save_state', 'state_status', 'frame_ring']))
        self.assertEqual(game.good(game.tool('runtime_identity'))['data'], game.good(game.panel('hello'))['build'])
        shot = game.good(game.tool('screenshot', path=str(self.work / 'tool.png')))['data']
        self.assertEqual((shot['width'], shot['height'], shot['format']), (8, 4, 'png'))
        self.assertGreater(shot['cycle'], 0)
        for command, arguments, code in (('read_memory', {}, 'unknown_command'), ('screenshot', {}, 'invalid_argument'), ('screenshot', dict(path='x.png'), 'unavailable'),
                ('save_state', dict(path='x', scene='x'), 'invalid_argument'), ('save_state', dict(path=str(self.work / 'y'), scene=''), 'invalid_argument'),
                ('save_state', dict(path=str(self.work / 'y'), scene='y', at_frame=0), 'invalid_argument'), ('save_state', dict(path=str(self.work / 'tool.png'), scene='y'), 'exists'),
                ('frame_ring', dict(sequence_start=0, limit=0), 'invalid_argument'), ('frame_ring', dict(sequence_start=0, limit=5000), 'invalid_argument'),
                ('frame_ring', dict(sequence_start=-1), 'invalid_argument')):
            reply = game.tool(command, **arguments)
            self.assertEqual((reply['ok'], reply.get('error', {}).get('code')), (False, code), (command, arguments, reply))
        self.assertEqual(game.panel('read_memory')['error'], 'unsupported review command')
        window = game.good(game.tool('frame_ring', sequence_start=3, sequence_end=9, limit=4))['data']
        self.assertEqual(([row[0] for row in window['rows']], window['truncated'], window['before_retention']), ([3, 4, 5, 6], True, False))
        self.assertTrue(game.line('{"id":-5,"cmd":"quit"}')['ok'])  # quit belongs to both.
        game.end()

    def test_a_second_state_waits_for_the_first(self):
        game = Game(self, 'busy')
        first = self.work / 'first.state'
        game.good(game.tool('save_state', path=str(first), scene='a', at_frame=1000000))
        self.assertEqual(game.tool('save_state', path=str(self.work / 'b.state'), scene='b')['error']['code'], 'busy')
        self.assertIn('still to be written', game.prepare(state=str(first))['error'])
        game.close()
        self.assertFalse(first.exists())

    def test_malformed_requests_are_answered_and_change_nothing(self):
        game = Game(self, 'malformed')
        for text in ('nonsense', '[]', '{}', '{"id":1}', '{"cmd":"ping"}', '{"id":1,"id":2,"cmd":"quit","args":{}}', '{"id":"1","cmd":"quit","args":{}}', '{"id":1.5,"cmd":"ping"}',
                     '{"id":1,"cmd":"quit","args":[]}', '{"id":1,"cmd":7}', '{"id":1,"cmd":"qu\\u0000it","args":{}}', '{"id":1,"cmd":"ping"} x', b'{"id":1,"cmd":"\xff"}\n'):
            self.assertFalse(game.line(text)['ok'], text)
        self.assertEqual(game.line('  {"id":3,"cmd":"ping"}  \r'), dict(id=3, ok=True, data=dict(server='pspllr', version=1)))
        stream = game.connect()  # A request in pieces.
        for part in (b'{"id":4,', b'"cmd":"pi', b'ng"}'):
            stream.write(part); stream.flush(); time.sleep(.02)
        self.assertTrue(game.line('', stream)['ok'])
        stream.close()
        self.assertEqual(game.good(game.panel('status'))['phase'], 'running')
        game.close()

    # ---- Controllers

    def test_controllers(self):
        def ask(*arguments, **settings):
            environment = {key: value for key, value in os.environ.items() if not key.startswith('RECOMP_REVIEW_')}
            environment.update(CONTRACT_FRAMES='1', PATH=str(Path(self.compiler).parent) + os.pathsep + os.environ['PATH'], **settings)
            return subprocess.run([str(self.program), *arguments], env=environment, capture_output=True, encoding='utf-8')
        listed = ask('--review-controllers')
        self.assertEqual(listed.returncode, 0)
        devices = json.loads(listed.stdout)
        self.assertEqual(devices, [dict(id='keyboard', name='Keyboard'), dict(id='sdl:030000|\\\\?\\hid#pad', name='Pad "one"'), dict(id='xinput:1', name='Controller')])
        chosen = [json.loads(ask(RECOMP_REVIEW_CONTROLLER=device['id']).stdout) for device in devices]
        self.assertEqual([(one['source'], one['slot'], one['path']) for one in chosen], [(1, 0, ''), (4, 0, '\\\\?\\hid#pad'), (2, 1, '')])
        self.assertEqual(json.loads(ask().stdout)['source'], 0)
        for wrong in ('xinput:4', 'xinput:', 'sdl:|x', 'sdl:030000|', 'sdl:zz|x', 'Keyboard'):
            self.assertEqual(ask(RECOMP_REVIEW_CONTROLLER=wrong).returncode, 2, wrong)

    # ---- The panel's own code

    def test_the_panels_own_client(self):
        checkout = os.environ.get('RECOMP_QA_PANEL')
        if not checkout: self.skipTest('RECOMP_QA_PANEL names no checkout')
        sys.path.insert(0, checkout)
        self.addCleanup(sys.path.remove, checkout)
        from recomp_qa_panel import protocol
        path, _ = self.make_state()
        game = Game(self, 'client', case=dict(GAMEPLAY, case='scene', args={'state': str(path)}))
        info = self.until(lambda: protocol.read_endpoint_file(str(game.endpoint)))
        client = protocol.ReviewClient(info['port'])
        self.addCleanup(client.close)
        self.assertEqual(protocol.parse_capabilities(client.request('hello')), dict(run_control=True, capture=True, prepare='in_process', restart='reprepare', capture_views=['presented']))
        client.request('prepare', case='scene', mode='default', args={'state': str(path)})
        self.until(lambda: client.request('status')['phase'] == 'ready')
        client.request('capture', path=str(self.work / 'client.png'))
        client.request('resume')
        self.assertEqual(client.request('status')['input'], 'live')
        with self.assertRaisesRegex(protocol.ProtocolError, 'needs a restart'): client.request('prepare', case='scene', mode='default', args={})
        client.request('quit')
        game.end()


if __name__ == '__main__':
    unittest.main()
