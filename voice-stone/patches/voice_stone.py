"""voice-stone: STONE, a fifths pad through a gritty tape delay locked to the tempo (M7,
with an M4 side that sends the tempo). A voice-map engine on the platform's voice map."""
import os

from perkons import m4host, m7host
from perkons.patch import PatchError

TARGET = 'v1.3.0'
SUMMARY = 'STONE synth voice for voice-map: fifths pad, tempo-locked tape delay'

MOD = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC_M7 = os.path.join(MOD, 'src', 'm7')
SRC_M4 = os.path.join(MOD, 'src', 'm4')
NAME = 'stone'


def apply(p, arg=None):
    """arg: the voice slot (engine number, 5-16) it's installed in; none: the next free one."""
    vm = p.shared.setdefault('voice_map', {'engines': {}})
    if NAME in vm['engines']:
        raise PatchError(f'voice-map engine name {NAME} already taken')
    vm['engines'][NAME] = {'sources': [os.path.join(SRC_M7, 'stone.c')], 'include_dirs': [SRC_M7],
                           'build': 'pk_st_build', 'slot': int(arg) if arg else None}

    def needs_voice_map():
        if not p.shared['voice_map'].get('m7'):
            raise PatchError('voice-stone is a voice-map engine: build it together with voice_map')
    p.on_finish(needs_voice_map)            # before the M7 host links (it needs the engine)
    m7host.host(p).message('stone-tempo', 'pk_st_tempo')

    h = m4host.host(p)
    h.add([os.path.join(SRC_M4, 'stone_m4.c')], [SRC_M4])
    h.redirect_call('main.call_key_poll', 'pk_st_poll', 'main loop: STONE sends the tempo')
