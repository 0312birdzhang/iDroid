# SPDX-License-Identifier: GPL-3.0-or-later
"""Run on Sailfish with a private session bus and no real Quick Share transfers."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def mock():
    import dbus.service
    import json
    from dbus.mainloop.glib import DBusGMainLoop
    from gi.repository import GLib
    DBusGMainLoop(set_as_default=True)
    name = 'org.sailfishos.QuickShare'

    class Mock(dbus.service.Object):
        count = 0
        cancelled = False

        @dbus.service.method(name, in_signature='', out_signature='s')
        def GetStatus(self):
            return json.dumps(dict(ready=True, discovering=False, peers=[dict(name='Mock', id='test')]))

        @dbus.service.method(name, in_signature='ss', out_signature='s')
        def Send(self, path, peer):
            assert path == ('/mock/a' if self.count == 0 else '/mock/b') and peer == 'test'
            self.count += 1
            return str(self.count)

        @dbus.service.method(name, in_signature='s', out_signature='')
        def Cancel(self, job):
            assert str(job) == '3'
            self.cancelled = True

        @dbus.service.method(name, in_signature='s', out_signature='s')
        def GetJob(self, job):
            state = ['finished', 'failed', 'canceled' if self.cancelled else 'running', 'finished'][int(job)-1]
            return json.dumps(dict(state=state, error='Mock failure' if state == 'failed' else '', pin='1234'))

    service = Mock(dbus.service.BusName(name, bus=dbus.SessionBus(), do_not_queue=True), '/org/sailfishos/QuickShare')
    print('ready', flush=True)
    GLib.MainLoop().run()


if __name__ == '__main__':
    if len(sys.argv) == 2 and sys.argv[1] == '--mock':
        mock()
        sys.exit()
    if len(sys.argv) == 2 and sys.argv[1] == '--session':
        server = subprocess.Popen(['python3', __file__, '--mock'], stdout=subprocess.PIPE)
        try:
            assert server.stdout.readline().strip() == b'ready'
            r = subprocess.run(['qmlscene', 'Test.qml'], timeout=14, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            for line in r.stdout.decode(errors='replace').splitlines():
                if 'qml:' in line or '.qml:' in line:
                    print(line)
            assert r.returncode == 0 and b'IFISH_SHARE_PASS' in r.stdout
        finally:
            server.terminate()
            server.wait(timeout=3)
        sys.exit()
    with tempfile.TemporaryDirectory(prefix='ifish-quickshare-') as tmp:
        folder = Path(tmp)
        for name in ('QuickShare.qml', 'Cover.qml'):
            folder.joinpath(name).write_bytes(Path(__file__).parents[1].joinpath(name).read_bytes())
        folder.joinpath('Test.qml').write_bytes(Path(__file__).with_name('QuickShareTest.qml').read_bytes())
        env = dict(os.environ, HOME=tmp, XDG_CONFIG_HOME=tmp, XDG_CACHE_HOME=tmp, QT_QPA_PLATFORM='wayland',
                   QT_LOGGING_TO_CONSOLE='1', QT_FORCE_STDERR_LOGGING='1', QT_LOGGING_RULES='qml.debug=true')
        subprocess.run(['dbus-run-session', '--', 'python3', str(Path(__file__).resolve()), '--session'],
                       cwd=tmp, env=env, check=True)
