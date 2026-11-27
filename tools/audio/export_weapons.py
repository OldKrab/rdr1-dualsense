#!/usr/bin/env python3
"""Find RDR1's own weapon sounds in audio_d11generic.rpf, decode them to WAV and write a mapping JSON.

Sources (all read-only):
  audio_d11generic.rpf  config/game.dat (+ dlc*_game.dat)   weapon audio objects WEAPONS_*: shot, dry fire, echo,
                                                           rapport, indoor ... (by name hash)
                        config/sounds.dat (+ dlc*_sounds.dat) sound trees down to SimpleSounds (bank + wave id)
                        sfx/**.awc                          the waves (MS-ADPCM RIFF inside AWC)
  animationres.rpf      the weapon prop clip dictionaries (e.g. pistol_cat.was) name the mechanics sounds that their
                        animation events play (REVOLVER_COCK_FIRE_MASTER, REPEATER_LEVER_WIN_OUT_MASTER, ...)
  content.rpf           the game's init script + DLC init scripts: weapon enum string -> audio object + prop clip set
                        (copied into WEAPONS below)

Usage: export_weapons.py [OUTDIR]      default extract/audio
       writes OUTDIR/weapons_audio.json and OUTDIR/wav/<bank>/<SOUND>_<WAVEID>.wav
"""
import json
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import rdr1audio as ra  # noqa: E402
from rpf6 import RPF6  # noqa: E402

OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join('extract', 'audio')
ANIM_RPF = os.path.join(ra.GAME_DIR, 'game', 'animationres.rpf')
ARCHIVE = 'game/audio_d11generic.rpf'

# enum id, label, weapon enum string (init script), audio game object, prop clip dictionary (animationres)
WEAPONS = [
    (0, 'Volcanic pistol', 'PISTOL_Volcanic', 'WEAPONS_PISTOL_VOLCANIC', 'pistol_vol'),
    (1, 'Semi-auto pistol', 'PISTOL_SemiAuto', 'WEAPONS_PISTOL_SEMIAUTO', 'pistol_sauto'),
    (2, 'High Power pistol', 'PISTOL_HighPower', 'WEAPONS_PISTOL_HIGHPOWER', 'pistol_hip'),
    (3, 'Mauser pistol', 'PISTOL_Mauser', 'WEAPONS_PISTOL_MAUSER', 'pistol_maus'),
    (4, 'Cattleman revolver', 'REVOLVER_Cattleman', 'WEAPONS_REVOLVER_CATTLEMAN', 'pistol_cat'),
    (5, 'Schofield revolver', 'REVOLVER_Schofield', 'WEAPONS_REVOLVER_SCHOFIELD', 'pistol_sho'),
    (6, 'Double-action revolver', 'REVOLVER_DoubleAction', 'WEAPONS_REVOLVER_DOUBLEACTION', 'pistol_dbl'),
    (7, 'LeMat revolver', 'REVOLVER_LeMat', 'WEAPONS_REVOLVER_LEMAT', 'pistol_lem'),
    (8, 'Carbine repeater', 'REPEATER_Carbine', 'WEAPONS_REPEATER_CARBINE', 'rifle_lvr'),
    (9, 'Winchester repeater', 'REPEATER_Winchester', 'WEAPONS_REPEATER_WINCHESTER', 'rifle_lvr'),
    (10, 'Henry repeater', 'REPEATER_Henry', 'WEAPONS_REPEATER_HENRY', 'rifle_lvr'),
    (11, 'Evans repeater', 'REPEATER_Evans', 'WEAPONS_REPEATER_EVANS', 'rifle_lvr'),
    (12, 'Springfield rifle', 'RIFLE_Springfield', 'WEAPONS_RIFLE_SPRINGFIELD', 'rifle_trp'),
    (13, 'Bolt action rifle', 'RIFLE_BoltAction', 'WEAPONS_RIFLE_BOLTACTION', 'rifle_bltstrip'),
    (14, 'Buffalo rifle', 'RIFLE_Buffalo', 'WEAPONS_RIFLE_BUFFALO', 'rifle_buf'),
    (15, 'Sawed-off shotgun', 'SHOTGUN_SawedOff', 'WEAPONS_SHOTGUN_SAWEDOFFSHOTGUN', 'rifle_brk'),
    (16, 'Double-barrel shotgun', 'SHOTGUN_DoubleBarrel', 'WEAPONS_SHOTGUN_DOUBLEBARREL', 'rifle_brk'),
    (17, 'Pump shotgun', 'SHOTGUN_PumpAction', 'WEAPONS_SHOTGUN_PUMPACTION', 'rifle_pmp'),
    (18, 'Semi-auto shotgun', 'SHOTGUN_SemiAuto', 'WEAPONS_SHOTGUN_SEMIAUTO', 'rifle_sauto'),
    (19, 'Rolling block rifle', 'SNIPERRIFLE_RollingBlock', 'WEAPONS_SNIPERRIFLE_ROLLINGBLOCK', 'rifle_blk'),
    (20, 'Carcano rifle', 'SNIPERRIFLE_Carcano', 'WEAPONS_SNIPERRIFLE_CARCANO', 'rifle_bltstrip'),
    (21, 'Lasso', 'LASSO_lasso', 'WEAPONS_LASSO', None),
    (22, 'Knife', 'MELEE_Knife', 'WEAPONS_MELEE_KNIFE', None),
    (23, 'Fire bottle', 'THROWN_FireBottle', None, None),
    (24, 'Dynamite', 'THROWN_Dynamite', None, None),
    (25, 'Throwing knives', 'THROWN_ThrowingKnife', None, None),
    (26, 'Gatling gun', 'TURRET_Gatling', 'WEAPONS_TURRET_GATLING', None),
    (27, 'Browning gun', 'TURRET_Browning', 'WEAPONS_TURRET_BROWNING', None),
    (28, 'Cannon', 'DEFAULT_Cannon', 'WEAPONS_TURRET_CANNON', 'cannon'),
    (29, 'Tomahawk', 'THROWN_Tomahawk', 'WEAPONS_MELEE_TOMAHAWK', None),
    (30, 'Bow', 'BOW_Shortbow', None, None),
    (31, 'Explosive rifle', 'RIFLE_Antitank', 'WEAPONS_RIFLE_ANTITANK', 'rifle_bltstrip'),
    (33, 'Torch', 'MELEE_TORCH', None, None),
    (34, 'Blunderbuss', 'SHOTGUN_Blunderbuss', 'WEAPONS_RIFLE_BLUNDERBUSS', 'rifle_bld'),
    (35, 'Holy water', 'THROWN_HolyWater', None, None),
    (36, 'Zombie bait', 'THROWN_ZombieBait', None, None),
    (37, 'Zombie boom bait', 'THROWN_ZombieBoomBait', None, None),
]

# Gun audio object (game.dat type 1/2, 104/120 bytes): byte offset of each sound reference -> role
GUN_FIELDS = [(16, 'shot'), (8, 'dry_fire'), (40, 'rapport'), (36, 'echo')]
MELEE_FIELDS = [(8, 'hit_face'), (12, 'hit_body'), (16, 'swing'), (32, 'withdraw')]

# Extra roots per weapon (no gun object, or sounds played by script/particle effects), role -> sound root
EXTRA = {
    21: [('throw', 'LASSO_ACTIONS_THROW_MASTER'), ('rope_pull', 'LASSO_ACTIONS_PULL_MASTER')],
    23: [('throw', 'MOLOTOV_THROW_MASTER'), ('fuse', 'MOLOTOV_FUSE_IGNITE_MULTI'),
         ('explosion', 'MOLOTOV_BLAST_MASTER'), ('explosion', 'MOLOTOV_EXPLOSION_MASTER')],   # PTX_EXP_FIRE_BOTTLE
    24: [('throw', 'DYNAMITE_THROW_MASTER'), ('fuse', 'PTX_SCRIPT_DYNAMITE_FUSE'), ('fuse', 'MATCH_STRIKE_MASTER'),
         ('explosion', 'DYNAMITE_EXPLOSION_DIRT_MASTER'), ('explosion', 'DYNAMITE_EXPLOSION_MASTER')],  # PTX_EXP_DYNAMITE_*
    25: [('throw', 'KNIFE_THROW_MASTER'), ('impact', 'THROWING_KNIFE_FLESH_LITE_MASTER')],
    26: [('turret_move', 'GATLING_GUN_LEVELLING_MASTER'), ('shells', 'GATLING_SHELLS_DEFAULT_MASTER')],
    28: [],
    29: [('impact', 'TOMAHAWK_DIRT_MULTI'), ('draw', 'TOMAHAWK_HOLSTER_DRAW_MASTER')],
    31: [('explosion', 'DYNAMITE_EXPLOSION_DIRT_MASTER'),        # PTX_WEAP_ANTITANK_IMPACT (dlc3_mode_game.dat)
         ('explosion_alt', 'ANTI_TANK_EXPLOSION_DIRT_MASTER'),
         ('bolt_open', 'ANTITANK_BOLT_OPEN1_MASTER'), ('bolt_open', 'ANTITANK_BOLT_OPEN2_MASTER'),
         ('bolt_close', 'ANTITANK_BOLT_CLOSE1_MASTER'), ('bolt_close', 'ANTITANK_BOLT_CLOSE2_MASTER')],
    33: [('swing', 'ZOMBIE_TORCH_MASTER'), ('swing', 'PLAYER_TORCH_SWIPE'), ('move', 'ZOMBIE_TORCH_MOVEMENT_MASTER')],
    35: [('explosion', 'ZOMBIE_HOLY_WATER_EXPLOSION_MASTER')],    # PTX_EXP_ZOMBIE_HOLYWATER
    36: [('explosion', 'ZOMBIE_BAIT_MASTER')],                     # PTX_EXP_SNAKE_OIL
    37: [('explosion', 'ZOMBIE_BAIT_MASTER'), ('explosion', 'DYNAMITE_EXPLOSION_DIRT_MASTER')],
}

# mechanics sound root (from the prop clip dictionaries) -> role
MECH_ROLES = [
    (r'^(REVOLVER|RIFLE)_COCK(_FIRE)?_MASTER$|^SHOTGUN_COCK_DBLE_MASTER$|^PISTOL_COCK_MASTER$', 'cock'),
    (r'^REVOLVER_CHAMBER_OUT_MASTER$', 'cylinder_open'),
    (r'^REVOLVER_CHAMBER_IN_MASTER$', 'cylinder_close'),
    (r'^REVOLVER_TOPBREAK_MASTER$|^SHOTGUN_BREAK_MASTER$', 'break_open'),
    (r'^RIFLE_TRAP_OPEN\d_MASTER$', 'breech_open'),
    (r'^REPEATER_LEVER_WIN_OUT_MASTER$', 'lever_open'),
    (r'^REPEATER_LEVER_WIN_IN_MASTER$', 'lever_close'),
    (r'BOLT_OPEN\d_MASTER$', 'bolt_open'),
    (r'BOLT_CLOSE\d_MASTER$', 'bolt_close'),
    (r'^SHOTGUN_PUMP1_\w+_MASTER$', 'pump_back'),
    (r'^SHOTGUN_PUMP2_\w+_MASTER$', 'pump_forward'),
    (r'^PISTOL_ACTION1_HIPWR_MASTER$', 'slide_back'),
    (r'^PISTOL_ACTION2_HIPWR_MASTER$', 'slide_forward'),
    (r'^PISTOL_RELEASE(_SHORT)?_MASTER$|^PISTOL_MAUSER_PST_MASTER$', 'slide_release'),
    (r'^PISTOL_MAG_INSERT_MASTER$', 'mag_in'),
    (r'^PISTOL_MAG_EJECT_MASTER$', 'mag_out'),
    (r'^(REVOLVER|RIFLE)_INSERT_BULLET(_LOUD)?_MASTER$', 'reload_round'),
    (r'^SHOTGUN_SHELL(1|2|_DBLE)_INSERT_MASTER$', 'reload_shell'),
    (r'^RIFLE_STRIP_INSERT_MASTER$', 'stripper_clip'),
    (r'BLUNDERBUSS_PLUNGER', 'ramrod'),
    (r'^CANNON_FOLEY_BALL_LOAD', 'reload_round'),
    (r'^CANNON_FOLEY_LATCH_OPEN', 'breech_open'),
    (r'^CANNON_FOLEY_LATCH_CLOSE', 'breech_close'),
    (r'^CANNON_RECOIL', 'recoil'),
]


def mech_role(name):
    for rx, role in MECH_ROLES:
        if re.search(rx, name):
            return role
    return None


def layer_of(name):
    n = name.upper()
    if 'PUNCH' in n:
        return 'punch'
    if 'LOW_END' in n:
        return 'low_end'
    if 'HAMMER' in n or 'DRY_FIRE' in n:
        return 'hammer'
    if re.search(r'DIST(ANT)?[_.]', n):
        return 'distant'
    if re.search(r'(_LEFT|_L|\.L)(_\d+)?$', n) or '_LEFT_' in n:
        return 'L'
    if re.search(r'(_RIGHT|_R|\.R)(_\d+)?$', n) or '_RIGHT_' in n:
        return 'R'
    if any(x in n for x in ('_ADD', 'SWTNR', 'SWEETNER', 'SWEETENER', 'KRAGJORGENSON')):
        return 'sweetener'
    if any(x in n for x in ('RELEASE', 'ACTION', 'SLIDE')):
        return 'action'
    return 'body'


def anim_sounds(anim, dicts, sounds):
    """sound roots named by each prop clip dictionary"""
    files = {e.path.rsplit('/', 1)[-1][:-4].lower(): e for e in anim.files() if e.path.endswith('.was')}
    rx = re.compile(rb'[A-Z0-9_]{6,}')
    out = {}
    for d in dicts:
        e = files.get(d.lower())
        if e is None:
            out[d] = []
            continue
        names = []
        for mt in rx.finditer(anim.read(e)):
            s = mt.group(0).decode()
            if s in sounds and s not in names:
                names.append(s)
        out[d] = names
    return out


class Exporter:
    def __init__(self):
        self.arc = ra.AudioArchive()
        self.m = self.arc.meta()
        self.written = {}
        self.alt_paths = self._dup_banks()

    def _dup_banks(self):
        """identical copies of DLC banks under other folders"""
        by_name = {}
        for p in self.arc.banks():
            by_name.setdefault(p.rsplit('/', 1)[-1], []).append(p)
        return {p: [q for q in ps if q != p] for ps in by_name.values() if len(ps) > 1 for p in ps}

    def items(self, root, role, extra=None):
        out = []
        if root not in self.m.sounds:
            return out
        for path, sname, bank, wid in self.m.walk(root):
            pick = next((n for n, t in reversed(path[:-1]) if t == 14), None)
            it = self.wave_item(sname, bank, wid)
            it.update({'role': role, 'layer': layer_of(sname), 'root': root, 'pick_group': pick,
                       'tree': '/'.join(n for n, _ in path)})
            if extra:
                it.update(extra)
            out.append(it)
        return out

    def wave_item(self, sname, bank, wid):
        path = self.arc.bank_path(bank)
        it = {'archive': ARCHIVE, 'path': path, 'bank': bank, 'entry': '0x%08X' % wid, 'sound': sname}
        if self.alt_paths.get(path):
            it['alt_paths'] = self.alt_paths[path]
        a = self.arc.awc(bank)
        if a is None or wid not in a.streams:
            it['missing'] = True
            return it
        s = a.streams[wid]
        f = s.format() or {}
        riff = s.chunk(0x55)
        it.update({'codec': f.get('codec'), 'rate': f.get('rate'), 'samples': f.get('samples'),
                   'seconds': round(f.get('samples', 0) / max(1, f.get('rate', 1)), 3),
                   'riff_rate': struct.unpack_from('<I', riff, 24)[0] if riff and riff[:4] == b'RIFF' else None})
        key = (bank.upper(), wid)
        if key not in self.written:
            rel = 'wav/%s/%s_%08X.wav' % (ra.safe(bank.replace('\\', '/').lower()).replace('_', '_'), ra.safe(sname), wid)
            rel = rel.replace('\\', '/')
            dst = os.path.join(OUT, *rel.split('/'))
            rate, ch, pcm = a.decode(wid)
            ra.write_wav(dst, rate, ch, pcm)
            self.written[key] = rel
        it['wav'] = self.written[key]
        return it

    def run(self):
        anim = RPF6(ANIM_RPF)
        dicts = sorted({w[4] for w in WEAPONS if w[4]})
        mech = anim_sounds(anim, dicts, set(self.m.sounds))
        result = {
            '_doc': [
                'RDR1 PC (D11 port) weapon sounds, from audio_d11generic.rpf. Generated by tools/audio/export_weapons.py.',
                'entry = AWC stream id (joaat(wave name) & 0x1FFFFFFF) inside the bank file "path" of "archive".',
                'role: shot (player/near layers of the WEAPONS_* object, field +16), dry_fire (+8), rapport (+40, '
                'crack/tail), echo (+36, environment tail), mechanics from the weapon prop animation events '
                '(cock, lever_open/close, bolt_open/close, pump_back/forward, slide_*, mag_in, cylinder_*, break_open, '
                'reload_round/shell, stripper_clip, ramrod), explosion/throw/fuse for thrown weapons.',
                'layer: L/R = stereo halves of one recording, punch = separate low-end layer, hammer = mechanical '
                'click layered into the shot, sweetener/action/low_end/body/distant = other layers by name.',
                'pick_group: waves with the same value are random alternatives (RandomizedSound); different groups '
                'and layers inside one role play together (MultitrackSound).',
                'rate = AWC format rate (what the engine plays); riff_rate = rate in the embedded RIFF header.',
            ],
            'archive': ARCHIVE,
            'weapons': {},
        }
        for wid, label, enum, gobj, clips in WEAPONS:
            entry = {'name': label, 'enum': enum, 'game_object': gobj, 'prop_clips': clips, 'sounds': []}
            b = self.m.game.get(gobj) if gobj else None
            if b is not None:
                refs = dict(self.m.refs(gobj))
                if b[0] in (1, 2) and len(b) >= 100:
                    bank = self.m.bank_by_hash.get(struct.unpack_from('<I', b, 96)[0])
                    entry['weapon_bank'] = bank
                    entry['weapon_bank_path'] = self.arc.bank_path(bank) if bank else None
                    fields = GUN_FIELDS
                elif b[0] == 3:
                    fields = MELEE_FIELDS
                else:
                    fields = GUN_FIELDS
                seen = set()
                for off, role in fields:
                    r = refs.get(off)
                    if r and r != 'NULL_SOUND' and r not in seen:
                        seen.add(r)
                        entry['sounds'] += self.items(r, role)
                entry['object_fields'] = {str(o): r for o, r in sorted(refs.items()) if r != 'NULL_SOUND'}
            if clips:
                for root in mech.get(clips, []):
                    role = mech_role(root)
                    if role:
                        entry['sounds'] += self.items(root, role, {'source': 'animationres.rpf %s.was' % clips})
            for role, root in EXTRA.get(wid, []):
                entry['sounds'] += self.items(root, role)
            if wid == 18:   # the semi-auto shotgun's own bank: in the bank, not referenced by any sound object
                a = self.arc.awc('WEAPONS\\BASE_SHOTGUN_SHOTGUN_SEMIAUTO')
                for sid, nm in ((0x105DA2BC, 'STATIC_WEAPONS_SHOTGUN_SEMIAUTO_LEFT'),
                                (0x018E856E, 'STATIC_WEAPONS_SHOTGUN_SEMIAUTO_RIGHT')):
                    if a and sid in a.streams:
                        it = self.wave_item(nm, 'WEAPONS\\BASE_SHOTGUN_SHOTGUN_SEMIAUTO', sid)
                        it.update({'role': 'shot_unused', 'layer': layer_of(nm), 'root': None, 'pick_group': None,
                                   'tree': 'unreferenced in sounds.dat'})
                        entry['sounds'].append(it)
            if wid == 30:
                entry['note'] = 'BOW_Shortbow has no audio of its own: the init script gives it WEAPONS_REPEATER_CARBINE.'
                entry['sounds'] += [dict(x, role='shot') for x in self.items('SHOT_REPEATER_CARBINE_MASTER', 'shot')]
            result['weapons'][str(wid)] = entry
        os.makedirs(OUT, exist_ok=True)
        dst = os.path.join(OUT, 'weapons_audio.json')
        with open(dst, 'w') as f:
            json.dump(result, f, indent=1)
        n = sum(len(w['sounds']) for w in result['weapons'].values())
        print('%s: %d weapons, %d sound refs, %d unique waves written' % (dst, len(result['weapons']), n,
                                                                          len(self.written)))
        return result


if __name__ == '__main__':
    Exporter().run()
